#pragma once

#include <string>

namespace openuu::setup {

bool EnsureShortcut(const std::wstring& lnk, const std::wstring& target, const std::wstring& args,
                    const std::wstring& workdir, const std::wstring& description, std::wstring& error);

}  // namespace openuu::setup
