#pragma once
// Command line accepted by the OpenUU setup:
//   /SP- /SILENT /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /LOG[=file]
//   /DIR="..." /TASKS="desktopicon,!desktopicon" /MERGETASKS="..." /LANG=..
//   /OPENUUTEST (isolated test install), /UNINSTALL, /OPENUUUPGRADE=1

#include <optional>
#include <string>

namespace openuu::setup {

struct Tasks {
    bool desktop_icon = true;
};

struct Options {
    bool silent = false;
    bool very_silent = false;
    bool suppress_msgboxes = false;
    bool openuu_upgrade = false;   // /OPENUUUPGRADE=1 (uninstaller)
    bool uninstall = false;
    bool test = false;             // /OPENUUTEST
    bool elevated_child = false;   // internal: /OPENUU-ELEVATED
    std::wstring dir;              // /DIR
    std::wstring log;              // /LOG[=file]
    bool log_requested = false;
    std::wstring lang;
    std::wstring result_file;      // internal: /RESULTFILE
    std::optional<std::wstring> tasks;
    std::optional<std::wstring> merge_tasks;
    std::wstring raw;
};

Options ParseOptions(const wchar_t* command_line);
void ApplyTaskList(const std::wstring& list, Tasks& tasks, bool replace);
std::wstring FormatTaskList(const Tasks& tasks);

}  // namespace openuu::setup
