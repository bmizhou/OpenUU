// OpenUU setup bootstrapper: wizard (setup_ui) or silent install engine.

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>

#include "setup_common.h"
#include "setup_desktop_launch.h"
#include "setup_engine.h"
#include "setup_log.h"
#include "setup_options.h"
#include "setup_payload.h"
#include "setup_strings.h"
#include "setup_ui.h"
#include "setup_uninstall.h"
#include "../common/os_version.h"

using namespace openuu::setup;

namespace {

std::wstring SelfPath() {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (n == 0) return {};
        if (n < path.size()) { path.resize(n); return path; }
        path.resize(path.size() * 2);
    }
}

std::wstring TempPath() {
    wchar_t buffer[MAX_PATH + 1];
    const DWORD n = GetTempPathW(MAX_PATH + 1, buffer);
    std::wstring p(buffer, n);
    while (!p.empty() && p.back() == L'\\') p.pop_back();
    return p;
}

std::wstring DefaultLogPath() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[64];
    swprintf_s(name, L"\\OpenUU-Setup-%04u%02u%02u-%02u%02u%02u.log", t.wYear, t.wMonth, t.wDay, t.wHour,
               t.wMinute, t.wSecond);
    return TempPath() + name;
}

void ShowError(const Options& o, const std::wstring& text) {
    if (o.very_silent || o.suppress_msgboxes) return;
    MessageBoxW(nullptr, text.c_str(), L"OpenUU Setup", MB_OK | MB_ICONERROR);
}

void LaunchOpenUU(const std::wstring& app, const wchar_t* args) {
    const std::wstring exe = app + L"\\OpenUU.exe";
    const HRESULT result = LaunchFromDesktop(exe, args, app);
    if (SUCCEEDED(result)) {
        Log(L"Requested desktop-user launch: " + Quote(exe) + L" " + args);
    } else {
        Log(L"Desktop-user launch failed: " + std::to_wstring(static_cast<unsigned long>(result)));
        ShellExecuteW(nullptr, L"open", exe.c_str(), args, app.c_str(), SW_SHOWNORMAL);
    }
}

int RunElevated(const Options& o, const std::wstring& self, std::wstring& app_dir, bool& launch) {
    const std::wstring result_file = TempPath() + L"\\OpenUU-Setup-" + std::to_wstring(GetCurrentProcessId()) + L".result";
    DeleteFileW(result_file.c_str());
    std::wstring args = o.raw + L" /OPENUU-ELEVATED /LOG=" + Quote(LogPath()) + L" /RESULTFILE=" + Quote(result_file);
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        const DWORD e = GetLastError();
        Log(L"Elevation failed: " + Win32Error(e));
        return e == ERROR_CANCELLED ? kExitCancelledBefore : kExitPrepareFailed;
    }
    WaitForSingleObject(sei.hProcess, INFINITE);
    DWORD code = kExitPrepareFailed;
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    std::string data;
    if (ReadWholeFile(result_file, data)) {
        const auto nl = data.find('\n');
        app_dir = Utf8ToWide(data.substr(0, nl));
        launch = nl != std::string::npos && data.compare(nl + 1, 6, "launch") == 0;
    }
    DeleteFileW(result_file.c_str());
    return static_cast<int>(code);
}

int RunUninstaller(const Options& o, const std::wstring& self) {
    const Lang lang = DetectLanguage(o.lang.c_str());
    UninstallRequest request;
    request.options = o;
    request.app_dir = ParentDir(self);
    request.cleanup_data = !o.silent;
    if (!IsOpenUUInstallDir(request.app_dir)) {
        Log(L"Not an OpenUU installation: " + request.app_dir);
        ShowError(o, L"OpenUU was not found in " + request.app_dir + L".");
        return kExitPrepareFailed;
    }
    if (!o.test && !IsProcessElevated() && !o.elevated_child) {
        std::wstring unused;
        bool launch = false;
        const int code = RunElevated(o, self, unused, launch);
        Log(L"Elevated uninstaller exited with " + std::to_wstring(code));
        return code;
    }
    SetCurrentDirectoryW(TempPath().c_str());
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int code = kExitOk;
    bool self_delete = false;
    if (!o.silent) {
        const WizardOutcome w = RunUninstallWizard(self, request, lang);
        code = w.exit_code;
        self_delete = w.self_delete && code == kExitOk;
    } else {
        const UninstallResult r = RunUninstall(request, {});
        code = r.exit_code;
        self_delete = r.schedule_self_delete && code == kExitOk;
        if (code != kExitOk) ShowError(o, r.error);
    }
    CoUninitialize();
    if (self_delete) ScheduleSelfDelete(self, request.app_dir);
    Log(L"Exit code " + std::to_wstring(code));
    return code;
}

DWORD WindowsBuild() {
    const uint32_t build = openuu::os::TrueWindowsBuild();
    return build ? build : 0xFFFFFFFF;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    const Options o = ParseOptions(GetCommandLineW());
    LogOpen(o.log.empty() ? DefaultLogPath() : o.log);
    Log(L"OpenUU setup: " + o.raw);
    const std::wstring self = SelfPath();

    const size_t slash = self.find_last_of(L'\\');
    const std::wstring self_name = slash == std::wstring::npos ? self : self.substr(slash + 1);
    if (o.uninstall || EqualsNoCase(self_name, L"uninstall.exe")) return RunUninstaller(o, self);

    Payload payload;
    std::wstring error;
    if (!payload.Open(self, error)) {
        Log(L"Payload: " + error);
        ShowError(o, L"The setup file is damaged or incomplete. Please download it again.\n\n" + error);
        return kExitPrepareFailed;
    }

    const DWORD build = WindowsBuild();
    if (payload.Info().min_windows_build && build < payload.Info().min_windows_build) {
        Log(L"Windows build " + std::to_wstring(build) + L" < required " + std::to_wstring(payload.Info().min_windows_build));
        ShowError(o, L"This version of OpenUU requires Windows 10 or later.");
        return kExitPrepareFailed;
    }

    const bool needs_elevation = !o.test && !IsProcessElevated();
    if (needs_elevation && !o.elevated_child) {
        std::wstring app_dir;
        bool launch = false;
        const int code = RunElevated(o, self, app_dir, launch);
        Log(L"Elevated setup exited with " + std::to_wstring(code));
        return code;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const InstallRequest request = ResolveDefaults(o);
    InstallResult result;
    bool launch = false;
    if (!o.silent) {
        const WizardOutcome w = RunWizard(payload, self, request, DetectLanguage(o.lang.c_str()));
        result.exit_code = w.exit_code;
        result.app_dir = w.app_dir;
        launch = w.launch;
        if (launch && o.test) { Log(L"Test install: not starting OpenUU"); launch = false; }
    } else {
        result = RunInstall(payload, self, request, {});
        if (result.exit_code != kExitOk && result.exit_code != kExitCancelledBefore) ShowError(o, result.error);
    }
    if (!o.result_file.empty() && result.exit_code == kExitOk) {
        const std::string data = WideToUtf8(result.app_dir) + (launch ? "\nlaunch" : "\n");
        WriteWholeFile(o.result_file, data.data(), data.size());
    }
    if (!o.test && result.exit_code == kExitOk && launch) {
        LaunchOpenUU(result.app_dir, L"");
    }
    CoUninitialize();
    Log(L"Exit code " + std::to_wstring(result.exit_code));
    return result.exit_code;
}
