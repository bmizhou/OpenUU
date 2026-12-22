#pragma once
// Append-only UTF-8 setup log (%TEMP%\OpenUU-Setup-<timestamp>.log by default).

#include <string>

namespace openuu::setup {

void LogOpen(const std::wstring& path);
const std::wstring& LogPath();
void Log(const std::wstring& line);

}  // namespace openuu::setup
