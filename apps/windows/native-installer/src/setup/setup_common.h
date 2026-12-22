#pragma once
// Shared helpers for the OpenUU setup bootstrapper.

#include <windows.h>
#include <shlobj.h>

#include <cstdint>
#include <string>
#include <vector>

namespace openuu::setup {

inline constexpr wchar_t kUninstallKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{7D5D28B8-88F0-4E19-9A62-6D18F8B41A2E}";
inline constexpr wchar_t kLegacyInnoUninstallKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{7D5D28B8-88F0-4E19-9A62-6D18F8B41A2E}_is1";
inline constexpr wchar_t kTestUninstallKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\OpenUUSetupTest";
inline constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr wchar_t kServiceName[] = L"OpenUUService";

enum ExitCode : int {
    kExitOk = 0,
    kExitFailed = 1,
    kExitCancelledBefore = 2,
    kExitFatalInstall = 4,
    kExitCancelledDuring = 5,
    kExitPrepareFailed = 7,
};

std::wstring Win32Error(DWORD code);
std::wstring NormalizeDir(std::wstring path);
bool EqualsNoCase(const std::wstring& a, const wchar_t* b);
bool SameDirectory(const std::wstring& a, const std::wstring& b);
bool PathInDirectories(const std::wstring& path, const std::vector<std::wstring>& dirs);
std::wstring KnownFolder(REFKNOWNFOLDERID id);
std::wstring ExpandEnv(const std::wstring& text);
std::wstring Quote(const std::wstring& s);

struct RunResult {
    bool started = false;
    DWORD exit_code = 0xFFFFFFFF;
};
RunResult RunProcess(const std::wstring& exe, const std::wstring& args, bool wait,
                     const std::wstring& cwd = {});

bool IsProcessElevated();

std::wstring ParentDir(const std::wstring& path);
bool CreateDirs(const std::wstring& dir);
bool ReadWholeFile(const std::wstring& path, std::string& data);
bool WriteWholeFile(const std::wstring& path, const void* data, size_t size);
void RemoveTree(const std::wstring& dir);
std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);

}  // namespace openuu::setup
