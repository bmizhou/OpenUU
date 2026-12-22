#pragma once
// Install engine for OpenUU setup.

#include "setup_common.h"
#include "setup_options.h"
#include "setup_payload.h"
#include "setup_file_locks.h"

#include <functional>
#include <string>

namespace openuu::setup {

enum class Phase { Preparing, Extracting, Closing, Replacing, Registering, Done };

struct EngineCallbacks {
    std::function<void(Phase, const std::wstring& status)> phase;
    std::function<bool(const ExtractProgress&)> progress;
    std::function<bool(const FileLockReport&)> locked;
};

struct InstallRequest {
    Options options;
    Tasks tasks;
    std::wstring app_dir;
    bool upgrade = false;
    std::wstring previous_version;
};

struct InstallResult {
    int exit_code = 0;
    std::wstring error;
    std::wstring app_dir;
    bool desktop_shortcut = false;
    bool start_shortcut = false;
};

InstallRequest ResolveDefaults(const Options& options);
bool FileExists(const std::wstring& path);
InstallResult RunInstall(Payload& payload, const std::wstring& self_path, const InstallRequest& request,
                         const EngineCallbacks& callbacks);

}  // namespace openuu::setup
