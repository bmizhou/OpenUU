#pragma once
// Uninstall-entry and preference registry access.

#include "setup_options.h"

#include <windows.h>

#include <optional>
#include <string>

namespace openuu::setup {

struct RegLocation {
    HKEY root = nullptr;
    REGSAM view = 0;
    bool machine() const { return root == HKEY_LOCAL_MACHINE; }
};

struct PreviousInstall {
    RegLocation where;
    std::wstring dir;
    std::wstring uninstall_string;
    std::optional<Tasks> tasks;
};

std::optional<PreviousInstall> FindPreviousInstall(const wchar_t* key);

struct UninstallEntry {
    std::wstring dir, version, uninstaller, tasks;
    std::wstring uninstall_args;
    uint64_t estimated_kb = 0;
};

bool WriteUninstallEntry(const RegLocation& where, const wchar_t* key, const UninstallEntry& e, std::wstring& error);

std::optional<std::wstring> ReadString(HKEY root, REGSAM view, const wchar_t* key, const wchar_t* value);
bool WriteString(HKEY root, REGSAM view, const wchar_t* key, const wchar_t* value, const std::wstring& data);
bool DeleteValue(HKEY root, REGSAM view, const wchar_t* key, const wchar_t* value);

}  // namespace openuu::setup
