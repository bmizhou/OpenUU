#pragma once
// Minimal Service Control Manager helpers for the OpenUUService service.

#include <windows.h>

#include <string>

namespace openuu::setup {

bool ServiceExists(const wchar_t* name);
DWORD ReadServiceStatus(const wchar_t* name, SERVICE_STATUS_PROCESS& status);
DWORD StopService(const wchar_t* name, unsigned timeout_ms);
DWORD DeleteRegisteredService(const wchar_t* name);
bool WaitUntilServiceGone(const wchar_t* name, unsigned timeout_ms);
std::wstring ServiceBinaryPath(const wchar_t* name);

}  // namespace openuu::setup
