#include "setup_engine.h"

#include "setup_common.h"
#include "setup_log.h"
#include "setup_process.h"
#include "setup_registry.h"
#include "setup_shortcut.h"
#include "setup_transaction.h"
#include "setup_uninstall.h"

#include <windows.h>
#include <knownfolders.h>

#include <algorithm>

namespace openuu::setup {
namespace {

constexpr wchar_t kUninstallerName[] = L"uninstall.exe";

bool WriteUninstaller(const std::wstring& self, uint64_t stub_size, const std::wstring& dest, std::wstring& error) {
    HANDLE in = CreateFileW(self.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (in == INVALID_HANDLE_VALUE) { error = L"Cannot read setup image: " + Win32Error(GetLastError()); return false; }
    std::string image(static_cast<size_t>(stub_size), '\0');
    DWORD read = 0;
    const bool ok = ReadFile(in, image.data(), static_cast<DWORD>(image.size()), &read, nullptr) && read == image.size();
    CloseHandle(in);
    if (!ok) { error = L"Cannot read setup image"; return false; }
    if (!WriteWholeFile(dest, image.data(), image.size())) {
        error = L"Cannot write " + dest + L": " + Win32Error(GetLastError());
        return false;
    }
    return true;
}

bool FlushTree(const std::wstring& root, const std::vector<std::wstring>& files, std::wstring& error) {
    for (const auto& rel : files) {
        const std::wstring p = root + L"\\" + rel;
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE || !FlushFileBuffers(h)) {
            error = L"Cannot flush " + p + L": " + Win32Error(GetLastError());
            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
            return false;
        }
        CloseHandle(h);
    }
    return true;
}

bool NestedInstallDirectories(const std::wstring& a, const std::wstring& b) {
    if (SameDirectory(a, b)) return false;
    return PathInDirectories(a + L"\\_", {b}) || PathInDirectories(b + L"\\_", {a});
}

struct Ctx {
    const InstallRequest& req;
    const EngineCallbacks& cb;
    void Phase(Phase p, const std::wstring& s) const {
        Log(s);
        if (cb.phase) cb.phase(p, s);
    }
};

InstallResult Fail(int code, std::wstring error) {
    Log(L"FAILED (" + std::to_wstring(code) + L"): " + error);
    InstallResult r;
    r.exit_code = code;
    r.error = std::move(error);
    return r;
}

}  // namespace

bool FileExists(const std::wstring& p) {
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

InstallRequest ResolveDefaults(const Options& options) {
    InstallRequest r;
    r.options = options;
    const auto previous = FindPreviousInstall(options.test ? kTestUninstallKey : kUninstallKey);
    if (!options.dir.empty()) {
        r.app_dir = NormalizeDir(ExpandEnv(options.dir));
    } else if (previous && FileExists(previous->dir + L"\\OpenUU.exe")) {
        r.app_dir = previous->dir;
        Log(L"Reusing registered OpenUU directory: " + r.app_dir);
    } else {
        r.app_dir = KnownFolder(FOLDERID_ProgramFiles) + (options.test ? L"\\OpenUU Test" : L"\\OpenUU");
    }
    if (previous && FileExists(previous->dir + L"\\OpenUU.exe")) {
        r.upgrade = true;
        const wchar_t* verKey = options.test ? kTestUninstallKey : kUninstallKey;
        r.previous_version = ReadString(previous->where.root, previous->where.view, verKey, L"DisplayVersion")
                                 .value_or(ReadString(previous->where.root, previous->where.view,
                                                      kLegacyInnoUninstallKey, L"DisplayVersion")
                                               .value_or(L""));
    }
    if (previous && previous->tasks) r.tasks = *previous->tasks;
    if (options.tasks) ApplyTaskList(*options.tasks, r.tasks, true);
    if (options.merge_tasks) ApplyTaskList(*options.merge_tasks, r.tasks, false);
    return r;
}

InstallResult RunInstall(Payload& payload, const std::wstring& self_path, const InstallRequest& req,
                         const EngineCallbacks& cb) {
    const Ctx ctx{req, cb};
    const Options& o = req.options;
    const std::wstring app = NormalizeDir(req.app_dir);
    const bool real = !o.test;
    const wchar_t* uninstall_key = real ? kUninstallKey : kTestUninstallKey;

    ctx.Phase(Phase::Preparing, L"Installing OpenUU " +
              std::wstring(payload.Info().version.begin(), payload.Info().version.end()) +
              L" to " + app + (o.test ? L" (test mode)" : L""));
    Log(L"Tasks: " + FormatTaskList(req.tasks));
    if (app.size() < 4 || app[1] != L':') return Fail(kExitPrepareFailed, L"Invalid installation directory: " + app);

    const auto previous = FindPreviousInstall(uninstall_key);
    const bool in_place = previous && SameDirectory(previous->dir, app) && FileExists(previous->dir + L"\\OpenUU.exe");
    if (previous && real && NestedInstallDirectories(previous->dir, app))
        return Fail(kExitPrepareFailed, L"The old and new installation directories must not contain each other.");

    CreateDirs(app);
    FileTransaction tx(app);
    std::wstring error;
    if (!tx.Begin(error)) return Fail(kExitPrepareFailed, error);

    ctx.Phase(Phase::Extracting, L"Extracting files");
    const ULONGLONG t0 = GetTickCount64();
    bool cancelled = false;
    const ProgressCallback progress = [&](const ExtractProgress& p) {
        if (cb.progress && !cb.progress(p)) { cancelled = true; return false; }
        return true;
    };
    if (!payload.ExtractTo(tx.StagingDir(), progress, error)) {
        tx.Abort();
        if (cancelled) return Fail(kExitCancelledDuring, L"Cancelled.");
        return Fail(kExitPrepareFailed, L"Extraction failed: " + error);
    }

    std::vector<std::wstring> files;
    uint64_t total_bytes = 0;
    for (const auto& f : payload.Info().files) {
        files.push_back(f.path);
        total_bytes += f.size;
    }
    if (!WriteUninstaller(self_path, payload.Info().payload_offset, tx.StagingDir() + L"\\" + kUninstallerName, error)) {
        tx.Abort();
        return Fail(kExitPrepareFailed, error);
    }
    files.push_back(kUninstallerName);
    total_bytes += payload.Info().payload_offset;

    if (!WriteFileManifest(tx.StagingDir(), files)) {
        tx.Abort();
        return Fail(kExitPrepareFailed, L"Cannot stage installed-file list.");
    }
    files.push_back(kFileManifestName);
    if (!FlushTree(tx.StagingDir(), files, error)) {
        tx.Abort();
        return Fail(kExitPrepareFailed, error);
    }
    Log(L"Extracted and flushed " + std::to_wstring(files.size()) + L" files in " +
        std::to_wstring(GetTickCount64() - t0) + L" ms");

    std::vector<std::wstring> dirs{app};
    if (previous && !SameDirectory(previous->dir, app)) dirs.push_back(previous->dir);

    ctx.Phase(Phase::Closing, L"Closing OpenUU");
    if (!CloseOpenUUForUpdate(dirs, real)) {
        Log(L"Some OpenUU processes may remain; proceeding to file lock check");
    }

    for (;;) {
        const auto locks = InspectReplacementLocks(app, files);
        if (locks.Ready()) break;
        Log(L"Replacement preflight:\n" + DescribeReplacementLocks(locks));
        if (locks.error != ERROR_SUCCESS) {
            tx.Abort();
            return Fail(kExitPrepareFailed, L"Installation file preflight failed (Win32 " +
                        std::to_wstring(locks.error) + L").\n" + DescribeReplacementLocks(locks));
        }
        if (!cb.locked || !cb.locked(locks)) {
            tx.Abort();
            return Fail(kExitPrepareFailed, L"Installation files are in use. Close the programs using them and retry.\n" +
                        DescribeReplacementLocks(locks));
        }
    }
    if (cancelled) { tx.Abort(); return Fail(kExitCancelledDuring, L"Cancelled."); }

    ctx.Phase(Phase::Replacing, L"Replacing files");
    if (!tx.Commit(files, error)) return Fail(kExitFatalInstall, error);
    tx.Finish();

    if (previous && !in_place && real) {
        Log(L"Removing previous installation in " + previous->dir);
        UninstallRequest removal;
        removal.app_dir = previous->dir;
        removal.options = o;
        removal.options.openuu_upgrade = true;
        const auto removed = RunUninstall(removal, {});
        if (removed.exit_code == kExitOk && removed.schedule_self_delete) {
            DeleteFileW((previous->dir + L"\\uninstall.exe").c_str());
            RemoveDirectoryW(previous->dir.c_str());
        }
    }

    ctx.Phase(Phase::Registering, L"Registering OpenUU");
    InstallResult result;
    result.app_dir = app;

    UninstallEntry entry;
    entry.dir = app;
    entry.version.assign(payload.Info().version.begin(), payload.Info().version.end());
    entry.uninstaller = app + L"\\" + kUninstallerName;
    if (o.test) entry.uninstall_args = L" /OPENUUTEST";
    entry.tasks = FormatTaskList(req.tasks);
    entry.estimated_kb = total_bytes / 1024;
    const RegLocation where = real ? RegLocation{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}
                                   : RegLocation{HKEY_CURRENT_USER, KEY_WOW64_64KEY};
    if (!WriteUninstallEntry(where, uninstall_key, entry, error)) return Fail(kExitFatalInstall, error);

    const std::wstring group = KnownFolder(real ? FOLDERID_CommonPrograms : FOLDERID_Programs) +
                               (real ? L"\\OpenUU" : L"\\OpenUU Test");
    const bool chinese = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
    result.start_shortcut = EnsureShortcut(group + L"\\OpenUU.lnk", app + L"\\OpenUU.exe", L"", app, L"OpenUU", error);
    if (!result.start_shortcut) Log(L"Shortcut: " + error);

    const std::wstring uninstall_lnk = group + (chinese ? L"\\卸载 OpenUU.lnk" : L"\\Uninstall OpenUU.lnk");
    DeleteFileW(uninstall_lnk.c_str());
    if (!EnsureShortcut(uninstall_lnk, entry.uninstaller, o.test ? L"/OPENUUTEST" : L"", app, L"", error))
        Log(L"Shortcut: " + error);

    const std::wstring desktop = KnownFolder(real ? FOLDERID_PublicDesktop : FOLDERID_Desktop);
    const std::wstring desktop_link = desktop + (real ? L"\\OpenUU.lnk" : L"\\OpenUU Test.lnk");
    if (req.tasks.desktop_icon || GetFileAttributesW(desktop_link.c_str()) != INVALID_FILE_ATTRIBUTES) {
        result.desktop_shortcut = EnsureShortcut(desktop_link, app + L"\\OpenUU.exe", L"", app, L"OpenUU", error);
        if (!result.desktop_shortcut) Log(L"Shortcut: " + error);
    }

    if (real) {
        // Install/update and start OpenUUService (handles lock-screen GDI + user WGC dual-state capture).
        const std::wstring appdata = KnownFolder(FOLDERID_RoamingAppData);
        std::wstring svc_args = L"--install-service";
        if (!appdata.empty()) {
            svc_args += L" --migrate-from " + Quote(appdata + L"\\OpenUU");
        }
        const RunResult reg_svc = RunProcess(app + L"\\OpenUU.exe", svc_args, true, app);
        Log(L"Install OpenUUService: started=" + std::to_wstring(reg_svc.started ? 1 : 0) +
            L" code=" + std::to_wstring(reg_svc.exit_code));
    }

    result.exit_code = kExitOk;
    ctx.Phase(Phase::Done, L"Done, exit code " + std::to_wstring(result.exit_code));
    return result;
}

}  // namespace openuu::setup
