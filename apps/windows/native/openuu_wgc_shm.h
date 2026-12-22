#pragma once

#include <windows.h>
#include <stddef.h>
#include <stdint.h>

// Seqlock shared memory protocol between SYSTEM `--service-host` (consumer / creator)
// and interactive user-session `--wgc-helper` (producer / WGC capturer).
// Inspired by WorkMate's LockScreenCaptureShared.h, inverted for OpenUU's SYSTEM host model.

#define OPENUU_WGC_SHM_MAGIC     0x4F555747u // 'OUWG'
#define OPENUU_WGC_SHM_VERSION   1u
#define OPENUU_WGC_MAX_W         3840u
#define OPENUU_WGC_MAX_H         2160u
#define OPENUU_WGC_MAX_BYTES     (OPENUU_WGC_MAX_W * OPENUU_WGC_MAX_H * 4u)

#pragma pack(push, 1)
struct OpenUUWgcShmHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t maxBytes;
    volatile LONG captureRequested;   // 1 = parent wants WGC frames (Default desktop); 0 = standby (Winlogon/UAC/idle)
    volatile LONG stopRequested;      // 1 = parent asks helper to exit cleanly
    volatile LONGLONG lastRequestTick;// GetTickCount64() heartbeat from SYSTEM parent
    volatile LONGLONG helperAliveTick;// GetTickCount64() heartbeat from user-mode WGC helper
    volatile LONG helperState;        // 0 = starting, 1 = active WGC, 2 = standby/secure-desktop, 3 = recovering
    volatile LONG frameSeq;           // odd = writer active, even (>0) = complete frame ready
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint8_t pixels[1];
};
#pragma pack(pop)

inline DWORD OpenUUWgcShmTotalSize() {
    return static_cast<DWORD>(offsetof(OpenUUWgcShmHeader, pixels) + OPENUU_WGC_MAX_BYTES);
}
