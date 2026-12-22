// os_version.h — the real Windows build number, immune to compatibility layers.
#pragma once

#include <windows.h>
#include <cstdint>

namespace openuu::os {

inline uint32_t ReportedWindowsBuild() noexcept {
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto fn = ntdll ? reinterpret_cast<RtlGetVersionFn>(
        reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion"))) : nullptr;
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    return fn && fn(&info) == 0 ? info.dwBuildNumber : 0;
}

inline uint32_t TrueWindowsBuild() noexcept {
    uint32_t build = 0;
    using NumbersFn = void(WINAPI*)(DWORD*, DWORD*, DWORD*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto numbers = ntdll ? reinterpret_cast<NumbersFn>(
        reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetNtVersionNumbers"))) : nullptr;
    if (numbers) {
        DWORD major = 0, minor = 0, raw = 0;
        numbers(&major, &minor, &raw);
        build = raw & 0xFFFF;
    }
    const auto* shared = reinterpret_cast<const volatile uint8_t*>(static_cast<uintptr_t>(0x7FFE0000));
    const uint32_t shared_major = *reinterpret_cast<const volatile ULONG*>(shared + 0x26C);
    if (shared_major >= 10) {
        const uint32_t shared_build = *reinterpret_cast<const volatile ULONG*>(shared + 0x260) & 0xFFFF;
        if (shared_build > build) build = shared_build;
    }
    const uint32_t reported = ReportedWindowsBuild();
    return reported > build ? reported : build;
}

}  // namespace openuu::os
