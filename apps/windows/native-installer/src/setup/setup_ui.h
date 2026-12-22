#pragma once
// Direct2D/DirectWrite wizard UI for OpenUU Setup and Uninstall.

#include "setup_engine.h"
#include "setup_payload.h"
#include "setup_strings.h"

#include <string>

namespace openuu::setup {

struct WizardOutcome {
    int exit_code = kExitCancelledBefore;
    bool launch = false;
    std::wstring app_dir;
    bool self_delete = false;
};

WizardOutcome RunWizard(Payload& payload, const std::wstring& self_path, InstallRequest request, Lang lang);
struct UninstallRequest;
WizardOutcome RunUninstallWizard(const std::wstring& self_path, const UninstallRequest& request, Lang lang);

}  // namespace openuu::setup
