#pragma once
// Uninstaller for OpenUU.

#include "setup_options.h"

#include <functional>
#include <string>
#include <vector>

namespace openuu::setup {

inline constexpr wchar_t kFileManifestName[] = L".openuu-files";

struct UninstallRequest {
    Options options;
    std::wstring app_dir;
    bool cleanup_data = false;
};

struct UninstallCallbacks {
    std::function<void(int percent, const std::wstring& item)> progress;
};

struct UninstallResult {
    int exit_code = 0;
    std::wstring error;
    bool reboot_needed = false;
    bool schedule_self_delete = false;
    bool nothing_changed = false;
};

bool IsOpenUUInstallDir(const std::wstring& app_dir);
bool BackgroundServiceInstalled();
UninstallResult RunUninstall(const UninstallRequest& request, const UninstallCallbacks& callbacks);
void ScheduleSelfDelete(const std::wstring& self_path, const std::wstring& app_dir);
bool WriteFileManifest(const std::wstring& app_dir, const std::vector<std::wstring>& files);

}  // namespace openuu::setup
