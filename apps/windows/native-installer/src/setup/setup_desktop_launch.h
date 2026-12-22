#pragma once

#include <windows.h>
#include <string>

namespace openuu::setup {

HRESULT LaunchFromDesktop(const std::wstring& executable, const std::wstring& arguments,
                          const std::wstring& directory);

}  // namespace openuu::setup
