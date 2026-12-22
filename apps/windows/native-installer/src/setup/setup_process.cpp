#include "setup_process.h"

#include "setup_common.h"
#include "setup_log.h"
#include "setup_service.h"

#include <windows.h>
#include <tlhelp32.h>

namespace openuu::setup {
namespace {

struct ProcessEntry {
    DWORD pid;
    std::wstring path;
};

std::wstring ProcessPath(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t buffer[1024];
    DWORD size = 1024;
    std::wstring path;
    if (QueryFullProcessImageNameW(process, 0, buffer, &size)) path.assign(buffer, size);
    CloseHandle(process);
    return path;
}

bool FindProcesses(const wchar_t* image, const std::vector<std::wstring>& dirs, std::vector<ProcessEntry>& out,
                   bool unknown_inside) {
    out.clear();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{sizeof(e)};
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (e.th32ProcessID == GetCurrentProcessId()) continue;
        if (CompareStringOrdinal(e.szExeFile, -1, image, -1, TRUE) != CSTR_EQUAL) continue;
        auto path = ProcessPath(e.th32ProcessID);
        if (path.empty() ? unknown_inside : PathInDirectories(path, dirs)) out.push_back({e.th32ProcessID, path});
    }
    CloseHandle(snap);
    return true;
}

bool EndProcess(DWORD pid) {
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid);
    if (!process) return GetLastError() == ERROR_INVALID_PARAMETER;
    if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) TerminateProcess(process, 0);
    const bool gone = WaitForSingleObject(process, 5000) == WAIT_OBJECT_0;
    CloseHandle(process);
    return gone;
}

void SignalNamedEvent(const wchar_t* name) {
    HANDLE hEv = OpenEventW(EVENT_MODIFY_STATE, FALSE, name);
    if (hEv) {
        SetEvent(hEv);
        CloseHandle(hEv);
        Log(std::wstring(L"Signaled ") + name);
    }
}

}  // namespace

bool WaitUntilImageGone(const wchar_t* image, const std::vector<std::wstring>& dirs, unsigned timeout_ms) {
    std::vector<ProcessEntry> list;
    for (unsigned waited = 0;; waited += 250) {
        if (FindProcesses(image, dirs, list, false) && list.empty()) return true;
        if (waited >= timeout_ms) return false;
        Sleep(250);
    }
}

bool CloseOpenUUForUpdate(const std::vector<std::wstring>& dirs, bool touch_service) {
    std::wstring joined;
    for (const auto& d : dirs) joined += (joined.empty() ? L"" : L"|") + d;
    Log(L"Closing OpenUU running from: " + joined);

    if (touch_service) {
        const DWORD r = StopService(kServiceName, 15000);
        Log(L"Stop OpenUUService: " + std::to_wstring(r));
    }

    SignalNamedEvent(L"Global\\OpenUU.ServiceHost.Stop.v1");
    SignalNamedEvent(L"Local\\OpenUU.TakeoverExit.v1");

    // Give service-host, wgc-helper, and interactive GUI a brief moment to exit cleanly.
    Sleep(500);

    bool ok = true;
    for (const wchar_t* image : {L"OpenUU.exe"}) {
        std::vector<ProcessEntry> list;
        if (!FindProcesses(image, dirs, list, false)) {
            Log(std::wstring(L"Could not enumerate ") + image);
            ok = false;
            continue;
        }
        for (const auto& p : list) {
            const bool ended = EndProcess(p.pid);
            Log(std::wstring(L"Ended ") + image + L" pid " + std::to_wstring(p.pid) + L": " + std::to_wstring(ended));
            if (!ended) ok = false;
        }
        if (!WaitUntilImageGone(image, dirs, 5000)) ok = false;
    }
    return ok;
}

}  // namespace openuu::setup
