#pragma once
// Closing running OpenUU processes and services before files are replaced or removed.

#include <string>
#include <vector>

namespace openuu::setup {

bool CloseOpenUUForUpdate(const std::vector<std::wstring>& dirs, bool touch_service);
bool WaitUntilImageGone(const wchar_t* image, const std::vector<std::wstring>& dirs, unsigned timeout_ms);

}  // namespace openuu::setup
