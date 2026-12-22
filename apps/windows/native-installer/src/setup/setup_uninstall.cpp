#include "setup_uninstall.h"

#include "setup_common.h"
#include "setup_engine.h"
#include "setup_log.h"
#include "setup_process.h"
#include "setup_registry.h"
#include "setup_service.h"

#include <windows.h>
#include <knownfolders.h>

#include <algorithm>

namespace openuu::setup {
namespace {

std::vector<std::wstring> ReadFileManifest(const std::wstring& app) {
    std::vector<std::wstring> files;
    std::string data;
    if (!ReadWholeFile(app + L"\\" + kFileManifestName, data)) return files;
    size_t start = 0;
    while (start < data.size()) {
        size_t end = data.find('\n', start);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::wstring rel = Utf8ToWide(line);
        if (!rel.empty() && rel.find(L"..") == std::wstring::npos && rel.find(L':') == std::wstring::npos &&
            rel[0] != L'\\' && rel[0] != L'/')
            files.push_back(rel);
        start = end + 1;
    }
    return files;
}

bool DeleteInstalledFile(const std::wstring& path, bool& reboot_needed) {
    SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (DeleteFileW(path.c_str())) return true;
    const DWORD e = GetLastError();
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return true;
    if (MoveFileExW(path.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT)) {
        reboot_needed = true;
        Log(L"In use, deleted at restart: " + path);
        return true;
    }
    Log(L"Could not delete " + path + L": " + Win32Error(e));
    return false;
}

void DeleteShortcut(const std::wstring& lnk) {
    if (DeleteFileW(lnk.c_str())) Log(L"Removed shortcut " + lnk);
}

void CleanupOpenUUUserData() {
    const std::wstring roaming_dir = KnownFolder(FOLDERID_RoamingAppData) + L"\\OpenUU";
    const std::wstring local_dir = KnownFolder(FOLDERID_LocalAppData) + L"\\OpenUU";
    const std::wstring progdata_dir = KnownFolder(FOLDERID_ProgramData) + L"\\OpenUU";
    RemoveTree(roaming_dir);
    RemoveTree(local_dir);
    RemoveTree(progdata_dir);
    Log(L"Removed OpenUU settings and local data");
}

}  // namespace

bool WriteFileManifest(const std::wstring& app_dir, const std::vector<std::wstring>& files) {
    std::string data;
    for (const auto& f : files) data += WideToUtf8(f) + "\r\n";
    return WriteWholeFile(app_dir + L"\\" + kFileManifestName, data.data(), data.size());
}

bool IsOpenUUInstallDir(const std::wstring& app_dir) {
    return FileExists(app_dir + L"\\OpenUU.exe") || FileExists(app_dir + L"\\" + kFileManifestName);
}

bool BackgroundServiceInstalled() { return ServiceExists(kServiceName); }

UninstallResult RunUninstall(const UninstallRequest& req, const UninstallCallbacks& cb) {
    const Options& o = req.options;
    const bool real = !o.test;
    const bool upgrade = o.openuu_upgrade;
    const std::wstring app = NormalizeDir(req.app_dir);
    UninstallResult result;
    auto progress = [&](int percent, const std::wstring& item) {
        if (cb.progress) cb.progress(percent, item);
    };
    Log(L"Uninstalling OpenUU from " + app + (upgrade ? L" (upgrade, keeping data)" : L"") +
        (o.test ? L" (test mode)" : L"") + (req.cleanup_data ? L"; removing user data" : L""));
    if (app.size() < 4 || !IsOpenUUInstallDir(app)) {
        result.exit_code = kExitPrepareFailed;
        result.nothing_changed = true;
        result.error = L"This folder does not contain an OpenUU installation: " + app;
        Log(result.error);
        return result;
    }

    progress(5, L"OpenUU.exe");
    const std::vector<std::wstring> dirs{app};
    CloseOpenUUForUpdate(dirs, real);

    progress(15, kServiceName);
    if (real && !upgrade && ServiceExists(kServiceName)) {
        if (FileExists(app + L"\\OpenUU.exe")) {
            RunProcess(app + L"\\OpenUU.exe", L"--uninstall-service", true, app);
        }
        const DWORD del = DeleteRegisteredService(kServiceName);
        Log(L"Delete OpenUUService: " + std::to_wstring(del));
        WaitUntilServiceGone(kServiceName, 10000);
    }

    std::vector<std::wstring> files = ReadFileManifest(app);
    const std::wstring self_name = L"uninstall.exe";
    size_t index = 0;
    for (const auto& rel : files) {
        ++index;
        if (EqualsNoCase(rel, self_name.c_str())) { result.schedule_self_delete = true; continue; }
        progress(20 + static_cast<int>(55 * index / std::max<size_t>(1, files.size())), rel);
        DeleteInstalledFile(app + L"\\" + rel, result.reboot_needed);
    }
    DeleteFileW((app + L"\\" + kFileManifestName).c_str());

    std::vector<std::wstring> subdirs;
    for (const auto& rel : files)
        for (size_t p = rel.find(L'\\'); p != std::wstring::npos; p = rel.find(L'\\', p + 1))
            subdirs.push_back(rel.substr(0, p));
    std::sort(subdirs.begin(), subdirs.end(), [](const std::wstring& a, const std::wstring& b) {
        return a.size() > b.size();
    });
    for (const auto& d : subdirs) RemoveDirectoryW((app + L"\\" + d).c_str());
    RemoveTree(app + L"\\.openuu-setup");
    if (!result.schedule_self_delete && FileExists(app + L"\\uninstall.exe")) result.schedule_self_delete = true;

    progress(80, L"Start menu");
    const std::wstring group = KnownFolder(real ? FOLDERID_CommonPrograms : FOLDERID_Programs) +
                               (real ? L"\\OpenUU" : L"\\OpenUU Test");
    for (const wchar_t* name : {L"\\OpenUU.lnk", L"\\卸载 OpenUU.lnk", L"\\解除安裝 OpenUU.lnk", L"\\Uninstall OpenUU.lnk"})
        DeleteShortcut(group + name);
    RemoveDirectoryW(group.c_str());
    DeleteShortcut(KnownFolder(real ? FOLDERID_PublicDesktop : FOLDERID_Desktop) +
                   (real ? L"\\OpenUU.lnk" : L"\\OpenUU Test.lnk"));

    progress(88, L"Registry");
    const wchar_t* keys[2] = {real ? kUninstallKey : kTestUninstallKey, real ? kLegacyInnoUninstallKey : nullptr};
    const RegLocation views[] = {{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}, {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY},
                                 {HKEY_CURRENT_USER, KEY_WOW64_64KEY}, {HKEY_CURRENT_USER, KEY_WOW64_32KEY}};
    for (const wchar_t* key : keys) {
        if (!key) continue;
        for (const auto& where : views) {
            auto dir = ReadString(where.root, where.view, key, L"InstallLocation");
            if (!dir || !SameDirectory(NormalizeDir(*dir), app)) continue;
            const LSTATUS s = RegDeleteKeyExW(where.root, key, where.view, 0);
            Log(L"Uninstall entry removed: " + std::to_wstring(s));
        }
    }

    if (real && !upgrade) {
        DeleteValue(HKEY_CURRENT_USER, 0, kRunKey, L"OpenUU");
        if (req.cleanup_data) {
            progress(94, L"User data");
            CleanupOpenUUUserData();
        }
    }

    progress(100, L"");
    result.exit_code = kExitOk;
    Log(L"Uninstall finished" + std::wstring(result.reboot_needed ? L" (restart needed for locked files)" : L""));
    return result;
}

void ScheduleSelfDelete(const std::wstring& self_path, const std::wstring& app_dir) {
    const std::wstring system = KnownFolder(FOLDERID_System);
    const std::wstring cmd = system + L"\\cmd.exe";
    const std::wstring wait = L"ping -n 3 127.0.0.1 >nul";
    std::wstring args = L"/d /c \"" + wait + L" & del /f /q " + Quote(self_path) + L" & " + wait + L" & del /f /q " +
                        Quote(self_path) + L" & rd " + Quote(app_dir) + L"\"";
    std::wstring line = Quote(cmd) + L" " + args;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(cmd.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                       system.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Log(L"Scheduled removal of " + self_path);
    } else {
        Log(L"Could not schedule removal of the uninstaller: " + Win32Error(GetLastError()));
    }
}

}  // namespace openuu::setup
