#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <d3d11_4.h>
#include <dxgi.h>
#include <sddl.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include "openuu_win_media.h"
#include "openuu_win_media_internal.h"
#include "openuu_wgc_shm.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace winrt;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;

using openuu_media_internal::compute_bgra_fast_hash;
using openuu_media_internal::query_physical_screen_size;
using openuu_media_internal::resample_bgra_area_bilinear;
using openuu_media_internal::sync_current_thread_to_input_desktop_impl;

namespace {

std::wstring utf8_to_wide(const char *s) {
    if (!s || !*s) return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (needed <= 1) return L"";
    std::wstring out(static_cast<size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), needed);
    return out;
}

bool is_valid_sid_string_ascii(const char *s) {
    if (!s || !*s) return false;
    if (s[0] != 'S' || s[1] != '-') return false;
    for (const char *p = s + 2; *p; ++p) {
        if (!((*p >= '0' && *p <= '9') || *p == '-')) return false;
    }
    return true;
}

bool is_secure_desktop_active() {
    HDESK hDesk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!hDesk) {
        // ERROR_ACCESS_DENIED => Winlogon / UAC secure desktop is active
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    wchar_t name[64] = {};
    DWORD needed = 0;
    BOOL ok = GetUserObjectInformationW(hDesk, UOI_NAME, name, sizeof(name), &needed);
    CloseDesktop(hDesk);
    if (ok && name[0] != L'\0' && _wcsicmp(name, L"Default") != 0) {
        return true;
    }
    return false;
}

bool is_current_process_system() {
    static int s_isSystem = -1;
    if (s_isSystem != -1) return s_isSystem == 1;

    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        s_isSystem = 0;
        return false;
    }
    DWORD size = 0;
    GetTokenInformation(hToken, TokenUser, nullptr, 0, &size);
    if (size == 0) {
        CloseHandle(hToken);
        s_isSystem = 0;
        return false;
    }
    std::vector<BYTE> buffer(size);
    auto *pUser = reinterpret_cast<PTOKEN_USER>(buffer.data());
    if (!GetTokenInformation(hToken, TokenUser, pUser, size, &size)) {
        CloseHandle(hToken);
        s_isSystem = 0;
        return false;
    }
    PSID pSystemSid = nullptr;
    SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
    BOOL ok = AllocateAndInitializeSid(
        &ntAuth, 1, SECURITY_LOCAL_SYSTEM_RID, 0, 0, 0, 0, 0, 0, 0, &pSystemSid);
    BOOL isSys = FALSE;
    if (ok && pSystemSid) {
        isSys = EqualSid(pUser->User.Sid, pSystemSid);
        FreeSid(pSystemSid);
    }
    CloseHandle(hToken);
    s_isSystem = isSys ? 1 : 0;
    return isSys != FALSE;
}

// ============================================================================
// Reusable Pure GDI Desktop Capturer (used on Winlogon/UAC & brief startup gap)
// Does NOT draw cursor (aligned with IsCursorCaptureEnabled(false) & HoverCursorSync).
// ============================================================================
class GdiDesktopCapturer {
public:
    ~GdiDesktopCapturer() { release(); }

    void release() {
        if (memDC_) {
            if (oldObj_) {
                SelectObject(memDC_, oldObj_);
                oldObj_ = nullptr;
            }
            DeleteDC(memDC_);
            memDC_ = nullptr;
        }
        if (dib_) {
            DeleteObject(dib_);
            dib_ = nullptr;
        }
        dibBits_ = nullptr;
        dibW_ = 0;
        dibH_ = 0;
    }

    int32_t grab(
        int32_t dstW,
        int32_t dstH,
        uint8_t *outBgra,
        int32_t targetStride,
        uint64_t *outHash,
        int32_t *outSrcW,
        int32_t *outSrcH
    ) {
        HDC screenDC = GetDC(nullptr);
        if (!screenDC) return -2;

        int32_t scrW = 0, scrH = 0;
        query_physical_screen_size(&scrW, &scrH);

        if (!memDC_ || !dib_ || !dibBits_ || dibW_ != scrW || dibH_ != scrH) {
            release();
            BITMAPINFO bmi = {};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = scrW;
            bmi.bmiHeader.biHeight = -scrH; // Top-down BGRA32
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            memDC_ = CreateCompatibleDC(screenDC);
            dib_ = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
            if (memDC_ && dib_ && dibBits_) {
                oldObj_ = SelectObject(memDC_, dib_);
                dibW_ = scrW;
                dibH_ = scrH;
            } else {
                release();
                ReleaseDC(nullptr, screenDC);
                return -3;
            }
        }

        BOOL bltOk = BitBlt(memDC_, 0, 0, scrW, scrH, screenDC, 0, 0, SRCCOPY | CAPTUREBLT);
        DWORD bltErr = bltOk ? ERROR_SUCCESS : GetLastError();
        ReleaseDC(nullptr, screenDC);

        if (!bltOk) {
            // Re-create DIB/DC on next attempt if desktop switch invalidated the compatible DC.
            release();
            return (bltErr == ERROR_ACCESS_DENIED) ? -10 : -4;
        }

        GdiFlush();
        resample_bgra_area_bilinear(
            static_cast<const uint8_t *>(dibBits_),
            scrW * 4,
            scrW,
            scrH,
            outBgra,
            targetStride,
            dstW,
            dstH
        );
        if (outHash) {
            *outHash = compute_bgra_fast_hash(outBgra, dstW, dstH, targetStride);
        }
        if (outSrcW) *outSrcW = scrW;
        if (outSrcH) *outSrcH = scrH;
        return 1;
    }

private:
    HDC memDC_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldObj_ = nullptr;
    void *dibBits_ = nullptr;
    int32_t dibW_ = 0;
    int32_t dibH_ = 0;
};

// ============================================================================
// Windows.Graphics.Capture (WGC) Primary Monitor Capturer
// Follows WorkMate WgcCapturer.cpp & AGENTS.md thread-safety / D3D11 red lines:
//  - Zero DuplicateOutput / IDXGIOutputDuplication calls
//  - ID3D11Multithread::SetMultithreadProtected(TRUE)
//  - IsCursorCaptureEnabled(false), IsBorderRequired(false)
//  - FrameArrived only performs fast GPU-to-GPU CopyResource (never stalls pool)
//  - Closed callback only sets atomic flags (never destroys COM on WinRT thread)
//  - Managed recovery thread with clean join() on stop (never TerminateThread/detach)
// ============================================================================
class WgcMonitorCapturer {
public:
    WgcMonitorCapturer() {
        frameReadyEvent_ = CreateEventW(nullptr, FALSE /* auto-reset */, FALSE, nullptr);
    }

    ~WgcMonitorCapturer() {
        stop();
        destroyDevice();
        if (frameReadyEvent_) {
            CloseHandle(frameReadyEvent_);
            frameReadyEvent_ = nullptr;
        }
    }

    bool start() {
        stop();
        stopRecovery_.store(false);
        recovering_.store(false);
        needRecover_.store(false);
        inStandby_.store(false);
        everReceivedFrame_.store(false);
        sessionStartTick_.store(GetTickCount64());
        lastFrameTick_.store(GetTickCount64());

        if (!ensureDevice()) {
            stop();
            return false;
        }

        if (!is_current_process_system() && is_secure_desktop_active()) {
            running_.store(true);
            inStandby_.store(true);
            return true;
        }

        bool ok = false;
        {
            std::lock_guard<std::mutex> lock(sessionMutex_);
            ok = setupSessionLocked();
        }
        if (ok) {
            running_.store(true);
            return true;
        }

        if (!is_current_process_system() && is_secure_desktop_active()) {
            running_.store(true);
            inStandby_.store(true);
            return true;
        }

        // Still allow start in recovering mode so transient startup failures self-heal.
        running_.store(true);
        needRecover_.store(true);
        return true;
    }

    void stop() {
        running_.store(false);
        stopRecovery_.store(true);
        needRecover_.store(false);
        inStandby_.store(false);
        if (frameReadyEvent_) SetEvent(frameReadyEvent_);

        std::thread rt;
        {
            std::lock_guard<std::mutex> lock(recoveryThreadMutex_);
            rt = std::move(recoveryThread_);
        }
        if (rt.joinable()) {
            if (rt.get_id() != std::this_thread::get_id()) {
                rt.join();
            }
        }
        recovering_.store(false);

        {
            std::lock_guard<std::mutex> lock(sessionMutex_);
            cleanupSessionResourcesLocked();
        }
    }

    void enterStandby() {
        if (!inStandby_.exchange(true)) {
            std::lock_guard<std::mutex> lock(sessionMutex_);
            cleanupSessionResourcesLocked();
        }
    }

    bool isInStandby() const { return inStandby_.load(); }
    bool isRecovering() const { return recovering_.load(); }
    HANDLE frameReadyEvent() const { return frameReadyEvent_; }

    void checkHealthAndRecover() {
        if (!running_.load() || recovering_.load() || stopRecovery_.load()) return;

        // Fast secure-desktop check for non-SYSTEM processes
        if (!is_current_process_system() && is_secure_desktop_active()) {
            if (!inStandby_.load() || captureSession_ || framePool_ || captureItem_) {
                inStandby_.store(true);
                std::lock_guard<std::mutex> lock(sessionMutex_);
                cleanupSessionResourcesLocked();
            }
            return;
        }

        if (inStandby_.load()) {
            inStandby_.store(false);
            triggerRecover();
            return;
        }

        if (needRecover_.exchange(false)) {
            triggerRecover();
            return;
        }

        // Check D3D11 device health (TDR / GPU reset / display mode switch)
        {
            std::lock_guard<std::mutex> lock(gpuMutex_);
            if (!d3dDevice_ || d3dDevice_->GetDeviceRemovedReason() != S_OK) {
                triggerRecover();
                return;
            }
        }

        // If session has never delivered Frame #1 after 2.5s, schedule recovery.
        // Once Frame #1 has arrived, a healthy static desktop legitimately produces 0 frames
        // (with IsCursorCaptureEnabled(false)), so we do NOT spuriously restart WGC!
        const ULONGLONG now = GetTickCount64();
        if (!everReceivedFrame_.load() && (now - sessionStartTick_.load() >= 2500)) {
            triggerRecover();
            return;
        }

        // If session resources were torn down without standby, recover.
        if (!captureSession_) {
            triggerRecover();
        }
    }

    // Grab latest frame scaled into caller's BGRA buffer.
    // Returns:
    //   1  = frame written to outBgra
    //   0  = unchanged (no new WGC frame since lastConsumedSeq and !forceReuse)
    //  -10 = secure desktop active (standby)
    //  <0  = error
    int32_t grabToBgra(
        int32_t dstW,
        int32_t dstH,
        uint8_t *outBgra,
        int32_t targetStride,
        uint64_t *outHash,
        uint64_t &lastConsumedSeq,
        bool forceReuse,
        int32_t *outSrcW,
        int32_t *outSrcH
    ) {
        checkHealthAndRecover();
        if (inStandby_.load()) {
            return -10;
        }

        uint64_t curSeq = gpuFrameSeq_.load(std::memory_order_acquire);
        if (curSeq == lastConsumedSeq && !forceReuse) {
            if (frameReadyEvent_) {
                WaitForSingleObject(frameReadyEvent_, 16);
            }
            checkHealthAndRecover();
            if (inStandby_.load()) {
                return -10;
            }
            curSeq = gpuFrameSeq_.load(std::memory_order_acquire);
            if (curSeq == lastConsumedSeq) {
                return 0;
            }
        }

        if (curSeq == 0) {
            return 0;
        }

        std::lock_guard<std::mutex> lock(gpuMutex_);
        if (!d3dDevice_ || !d3dContext_ || !latestGpuTex_ || latestGpuW_ == 0 || latestGpuH_ == 0) {
            return 0;
        }

        if (stagedSeq_ != curSeq || !stagingTex_ || stagingW_ != latestGpuW_ || stagingH_ != latestGpuH_) {
            if (!ensureStagingTexLocked(latestGpuW_, latestGpuH_)) {
                return -2;
            }
            d3dContext_->CopyResource(stagingTex_, latestGpuTex_);
            stagedSeq_ = curSeq;
        }

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        HRESULT hr = d3dContext_->Map(stagingTex_, 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(hr) || !mapped.pData) {
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
                needRecover_.store(true);
            }
            return -3;
        }

        resample_bgra_area_bilinear(
            static_cast<const uint8_t *>(mapped.pData),
            static_cast<int32_t>(mapped.RowPitch),
            static_cast<int32_t>(stagingW_),
            static_cast<int32_t>(stagingH_),
            outBgra,
            targetStride,
            dstW,
            dstH
        );
        d3dContext_->Unmap(stagingTex_, 0);

        lastConsumedSeq = curSeq;
        if (outSrcW) *outSrcW = static_cast<int32_t>(stagingW_);
        if (outSrcH) *outSrcH = static_cast<int32_t>(stagingH_);
        if (outHash) {
            *outHash = compute_bgra_fast_hash(outBgra, dstW, dstH, targetStride);
        }
        return 1;
    }

    // Grab latest frame and write directly into Seqlock SHM (for `--wgc-helper`).
    // Returns 1 if a new frame was written into SHM, 0 if unchanged, -10 if in standby.
    int32_t grabToShm(OpenUUWgcShmHeader *shm, HANDLE hShmReadyEvent, uint64_t &lastConsumedSeq) {
        if (!shm) return -1;
        checkHealthAndRecover();
        if (inStandby_.load()) {
            return -10;
        }

        uint64_t curSeq = gpuFrameSeq_.load(std::memory_order_acquire);
        if (curSeq == lastConsumedSeq) {
            if (frameReadyEvent_) {
                WaitForSingleObject(frameReadyEvent_, 16);
            }
            checkHealthAndRecover();
            if (inStandby_.load()) {
                return -10;
            }
            curSeq = gpuFrameSeq_.load(std::memory_order_acquire);
            if (curSeq == lastConsumedSeq) {
                return 0;
            }
        }
        if (curSeq == 0) return 0;

        std::lock_guard<std::mutex> lock(gpuMutex_);
        if (!d3dDevice_ || !d3dContext_ || !latestGpuTex_ || latestGpuW_ == 0 || latestGpuH_ == 0) {
            return 0;
        }

        if (stagedSeq_ != curSeq || !stagingTex_ || stagingW_ != latestGpuW_ || stagingH_ != latestGpuH_) {
            if (!ensureStagingTexLocked(latestGpuW_, latestGpuH_)) {
                return -2;
            }
            d3dContext_->CopyResource(stagingTex_, latestGpuTex_);
            stagedSeq_ = curSeq;
        }

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        HRESULT hr = d3dContext_->Map(stagingTex_, 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(hr) || !mapped.pData) {
            if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
                needRecover_.store(true);
            }
            return -3;
        }

        uint32_t outW = stagingW_;
        uint32_t outH = stagingH_;
        bool needDownscale = (outW > OPENUU_WGC_MAX_W || outH > OPENUU_WGC_MAX_H);
        if (needDownscale) {
            double sx = static_cast<double>(OPENUU_WGC_MAX_W) / outW;
            double sy = static_cast<double>(OPENUU_WGC_MAX_H) / outH;
            double s = std::min(sx, sy);
            outW = std::max<uint32_t>(2u, static_cast<uint32_t>(outW * s) & ~1u);
            outH = std::max<uint32_t>(2u, static_cast<uint32_t>(outH * s) & ~1u);
        }
        const uint32_t outStride = outW * 4u;
        const size_t totalBytes = static_cast<size_t>(outH) * outStride;
        if (totalBytes > shm->maxBytes) {
            d3dContext_->Unmap(stagingTex_, 0);
            return -4;
        }

        // Seqlock write: odd = writing, even = complete frame ready
        LONG seq = shm->frameSeq;
        if (seq & 1) seq++;
        InterlockedExchange(&shm->frameSeq, seq + 1);
        MemoryBarrier();

        shm->width = outW;
        shm->height = outH;
        shm->stride = outStride;

        const auto *srcBase = static_cast<const uint8_t *>(mapped.pData);
        if (!needDownscale) {
            const size_t rowBytes = static_cast<size_t>(outW) * 4u;
            for (uint32_t y = 0; y < outH; ++y) {
                std::memcpy(
                    shm->pixels + static_cast<size_t>(y) * outStride,
                    srcBase + static_cast<size_t>(y) * mapped.RowPitch,
                    rowBytes
                );
            }
        } else {
            resample_bgra_area_bilinear(
                srcBase,
                static_cast<int32_t>(mapped.RowPitch),
                static_cast<int32_t>(stagingW_),
                static_cast<int32_t>(stagingH_),
                shm->pixels,
                static_cast<int32_t>(outStride),
                static_cast<int32_t>(outW),
                static_cast<int32_t>(outH)
            );
        }

        MemoryBarrier();
        InterlockedExchange(&shm->frameSeq, seq + 2);

        d3dContext_->Unmap(stagingTex_, 0);
        lastConsumedSeq = curSeq;
        if (hShmReadyEvent) {
            SetEvent(hShmReadyEvent);
        }
        return 1;
    }

private:
    void releaseTexturesLocked() {
        if (stagingTex_) {
            stagingTex_->Release();
            stagingTex_ = nullptr;
        }
        if (latestGpuTex_) {
            latestGpuTex_->Release();
            latestGpuTex_ = nullptr;
        }
        latestGpuW_ = 0;
        latestGpuH_ = 0;
        stagingW_ = 0;
        stagingH_ = 0;
        stagedSeq_ = 0;
    }

    void destroyDevice() {
        winrtDevice_ = nullptr;
        std::lock_guard<std::mutex> lock(gpuMutex_);
        releaseTexturesLocked();
        if (d3dContext_) {
            d3dContext_->Release();
            d3dContext_ = nullptr;
        }
        if (d3dDevice_) {
            d3dDevice_->Release();
            d3dDevice_ = nullptr;
        }
    }

    bool ensureDevice() {
        try {
            init_apartment(apartment_type::multi_threaded);
        } catch (...) {}

        {
            std::lock_guard<std::mutex> lock(gpuMutex_);
            if (d3dDevice_ && d3dContext_ && winrtDevice_ && d3dDevice_->GetDeviceRemovedReason() == S_OK) {
                return true;
            }
        }

        destroyDevice();

        D3D_FEATURE_LEVEL featureLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1
        };
        D3D_FEATURE_LEVEL actualLevel = D3D_FEATURE_LEVEL_11_0;
        ID3D11Device *newDev = nullptr;
        ID3D11DeviceContext *newCtx = nullptr;
        HRESULT hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            featureLevels,
            ARRAYSIZE(featureLevels),
            D3D11_SDK_VERSION,
            &newDev,
            &actualLevel,
            &newCtx
        );
        if (FAILED(hr) || !newDev || !newCtx) {
            if (newCtx) { newCtx->Release(); newCtx = nullptr; }
            if (newDev) { newDev->Release(); newDev = nullptr; }
            hr = D3D11CreateDevice(
                nullptr,
                D3D_DRIVER_TYPE_WARP,
                nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                featureLevels,
                ARRAYSIZE(featureLevels),
                D3D11_SDK_VERSION,
                &newDev,
                &actualLevel,
                &newCtx
            );
        }
        if (FAILED(hr) || !newDev || !newCtx) {
            if (newCtx) newCtx->Release();
            if (newDev) newDev->Release();
            return false;
        }

        // Required by WorkMate AGENTS.md Red Line 2: D3D11 context accessed by both WinRT FrameArrived and reader.
        com_ptr<ID3D11Multithread> multithread;
        if (SUCCEEDED(newDev->QueryInterface(IID_PPV_ARGS(&multithread))) && multithread) {
            multithread->SetMultithreadProtected(TRUE);
        }

        com_ptr<IDXGIDevice> dxgiDevice;
        if (FAILED(newDev->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) || !dxgiDevice) {
            newCtx->Release();
            newDev->Release();
            return false;
        }

        IDirect3DDevice newWinrtDev{ nullptr };
        hr = CreateDirect3D11DeviceFromDXGIDevice(
            dxgiDevice.get(),
            reinterpret_cast<::IInspectable **>(put_abi(newWinrtDev))
        );
        if (FAILED(hr) || !newWinrtDev) {
            newCtx->Release();
            newDev->Release();
            return false;
        }

        std::lock_guard<std::mutex> lock(gpuMutex_);
        d3dDevice_ = newDev;
        d3dContext_ = newCtx;
        winrtDevice_ = newWinrtDev;
        return true;
    }

    bool ensureLatestGpuTexLocked(uint32_t w, uint32_t h) {
        if (latestGpuTex_ && latestGpuW_ == w && latestGpuH_ == h) return true;
        if (latestGpuTex_) {
            latestGpuTex_->Release();
            latestGpuTex_ = nullptr;
        }
        latestGpuW_ = 0;
        latestGpuH_ = 0;
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = 0;
        if (FAILED(d3dDevice_->CreateTexture2D(&desc, nullptr, &latestGpuTex_)) || !latestGpuTex_) {
            return false;
        }
        latestGpuW_ = w;
        latestGpuH_ = h;
        return true;
    }

    bool ensureStagingTexLocked(uint32_t w, uint32_t h) {
        if (stagingTex_ && stagingW_ == w && stagingH_ == h) return true;
        if (stagingTex_) {
            stagingTex_->Release();
            stagingTex_ = nullptr;
        }
        stagingW_ = 0;
        stagingH_ = 0;
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(d3dDevice_->CreateTexture2D(&desc, nullptr, &stagingTex_)) || !stagingTex_) {
            return false;
        }
        stagingW_ = w;
        stagingH_ = h;
        return true;
    }

    // Must be called with sessionMutex_ held.
    void cleanupSessionResourcesLocked() {
        if (captureSession_) {
            try { captureSession_.Close(); } catch (...) {}
            captureSession_ = nullptr;
        }
        if (framePool_) {
            try {
                framePool_.FrameArrived(frameArrivedToken_);
                framePool_.Close();
            } catch (...) {}
            framePool_ = nullptr;
        }
        if (captureItem_) {
            try { captureItem_.Closed(itemClosedToken_); } catch (...) {}
            captureItem_ = nullptr;
        }
    }

    // Must be called with sessionMutex_ held.
    bool setupSessionLocked() {
        try {
            cleanupSessionResourcesLocked();

            HMONITOR hMon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
            if (!hMon) return false;

            auto factory = get_activation_factory<GraphicsCaptureItem>();
            auto interop = factory.as<IGraphicsCaptureItemInterop>();

            GraphicsCaptureItem newItem{ nullptr };
            HRESULT hr = interop->CreateForMonitor(hMon, guid_of<GraphicsCaptureItem>(), put_abi(newItem));
            if (FAILED(hr) || !newItem) {
                return false;
            }
            captureItem_ = newItem;
            currentW_ = captureItem_.Size().Width;
            currentH_ = captureItem_.Size().Height;

            // Closed callback: ONLY set atomic flags and wake waiters; never destroy COM objects here.
            itemClosedToken_ = captureItem_.Closed([this](GraphicsCaptureItem const &, winrt::Windows::Foundation::IInspectable const &) {
                if (!running_.load() || stopRecovery_.load()) return;
                if (!is_current_process_system() && is_secure_desktop_active()) {
                    inStandby_.store(true);
                } else {
                    needRecover_.store(true);
                }
                if (frameReadyEvent_) SetEvent(frameReadyEvent_);
            });

            framePool_ = Direct3D11CaptureFramePool::CreateFreeThreaded(
                winrtDevice_,
                DirectXPixelFormat::B8G8R8A8UIntNormalized,
                2,
                captureItem_.Size()
            );

            frameArrivedToken_ = framePool_.FrameArrived([this](Direct3D11CaptureFramePool const &sender, winrt::Windows::Foundation::IInspectable const &) {
                if (!running_.load() || recovering_.load() || inStandby_.load() || stopRecovery_.load()) return;

                auto frame = sender.TryGetNextFrame();
                if (!frame) return;

                lastFrameTick_.store(GetTickCount64());

                // Handle dynamic display resolution / DPI change across lock/unlock or mode switches.
                auto contentSize = frame.ContentSize();
                if (contentSize.Width > 0 && contentSize.Height > 0 &&
                    (contentSize.Width != currentW_ || contentSize.Height != currentH_)) {
                    currentW_ = contentSize.Width;
                    currentH_ = contentSize.Height;
                    try {
                        sender.Recreate(
                            winrtDevice_,
                            DirectXPixelFormat::B8G8R8A8UIntNormalized,
                            2,
                            contentSize
                        );
                    } catch (...) {
                        needRecover_.store(true);
                        if (frameReadyEvent_) SetEvent(frameReadyEvent_);
                        return;
                    }
                }

                auto surface = frame.Surface();
                if (!surface) return;
                auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
                com_ptr<ID3D11Texture2D> texture;
                if (FAILED(access->GetInterface(IID_PPV_ARGS(&texture))) || !texture) {
                    return;
                }

                D3D11_TEXTURE2D_DESC srcDesc = {};
                texture->GetDesc(&srcDesc);
                if (srcDesc.Width == 0 || srcDesc.Height == 0 || srcDesc.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
                    return;
                }

                bool updated = false;
                {
                    std::lock_guard<std::mutex> lock(gpuMutex_);
                    if (running_.load() && !recovering_.load() && !inStandby_.load() && !stopRecovery_.load() &&
                        d3dDevice_ && d3dContext_) {
                        if (ensureLatestGpuTexLocked(srcDesc.Width, srcDesc.Height)) {
                            d3dContext_->CopyResource(latestGpuTex_, texture.get());
                            updated = true;
                        }
                    }
                }
                if (updated) {
                    everReceivedFrame_.store(true);
                    gpuFrameSeq_.fetch_add(1, std::memory_order_release);
                    if (frameReadyEvent_) SetEvent(frameReadyEvent_);
                }
            });

            captureSession_ = framePool_.CreateCaptureSession(captureItem_);
            // Always disable cursor capture (OpenUU renders cursor via HoverCursorSync)
            captureSession_.IsCursorCaptureEnabled(false);
            // Disable yellow capture border on Windows 11 (safe no-op catch on Win10)
            try {
                captureSession_.IsBorderRequired(false);
            } catch (...) {}

            if (stopRecovery_.load()) {
                cleanupSessionResourcesLocked();
                return false;
            }

            everReceivedFrame_.store(false);
            sessionStartTick_.store(GetTickCount64());
            lastFrameTick_.store(GetTickCount64());
            captureSession_.StartCapture();
            inStandby_.store(false);
            return true;
        } catch (...) {
            cleanupSessionResourcesLocked();
            return false;
        }
    }

    struct RecoveryGuard {
        std::atomic<bool> &flag;
        explicit RecoveryGuard(std::atomic<bool> &f) : flag(f) { flag.store(true); }
        ~RecoveryGuard() { flag.store(false); }
    };

    void doAsyncRecovery() {
        RecoveryGuard guard(recovering_);
        try {
            init_apartment(apartment_type::multi_threaded);
        } catch (...) {}

        if (!running_.load() || stopRecovery_.load()) return;

        {
            std::lock_guard<std::mutex> lock(sessionMutex_);
            cleanupSessionResourcesLocked();
        }
        Sleep(25);

        if (!running_.load() || stopRecovery_.load()) return;

        if (!is_current_process_system() && is_secure_desktop_active()) {
            inStandby_.store(true);
            return;
        }

        if (!ensureDevice()) {
            return;
        }

        std::lock_guard<std::mutex> lock(sessionMutex_);
        if (!running_.load() || stopRecovery_.load()) return;

        if (setupSessionLocked()) {
            inStandby_.store(false);
        } else if (!is_current_process_system() && is_secure_desktop_active()) {
            inStandby_.store(true);
        }
    }

    void triggerRecover() {
        if (!running_.load() || stopRecovery_.load()) return;
        const ULONGLONG now = GetTickCount64();
        if (now - lastRecoverLaunchTick_.load() < 300) return;

        bool expected = false;
        if (!recovering_.compare_exchange_strong(expected, true)) return;
        lastRecoverLaunchTick_.store(now);

        std::thread oldThread;
        {
            std::lock_guard<std::mutex> lock(recoveryThreadMutex_);
            if (!running_.load() || stopRecovery_.load()) {
                recovering_.store(false);
                return;
            }
            oldThread = std::move(recoveryThread_);
        }

        if (oldThread.joinable()) {
            if (oldThread.get_id() != std::this_thread::get_id()) {
                oldThread.join();
            } else {
                oldThread.detach();
            }
        }

        {
            std::lock_guard<std::mutex> lock(recoveryThreadMutex_);
            if (!running_.load() || stopRecovery_.load()) {
                recovering_.store(false);
                return;
            }
            recoveryThread_ = std::thread([this]() {
                doAsyncRecovery();
            });
        }
    }

    ID3D11Device *d3dDevice_ = nullptr;
    ID3D11DeviceContext *d3dContext_ = nullptr;
    IDirect3DDevice winrtDevice_{ nullptr };
    ID3D11Texture2D *latestGpuTex_ = nullptr;
    ID3D11Texture2D *stagingTex_ = nullptr;
    uint32_t latestGpuW_ = 0;
    uint32_t latestGpuH_ = 0;
    uint32_t stagingW_ = 0;
    uint32_t stagingH_ = 0;
    uint64_t stagedSeq_ = 0;

    GraphicsCaptureItem captureItem_{ nullptr };
    Direct3D11CaptureFramePool framePool_{ nullptr };
    GraphicsCaptureSession captureSession_{ nullptr };
    winrt::event_token frameArrivedToken_{};
    winrt::event_token itemClosedToken_{};
    int32_t currentW_ = 0;
    int32_t currentH_ = 0;

    HANDLE frameReadyEvent_ = nullptr;
    std::mutex gpuMutex_;
    std::mutex sessionMutex_;
    std::mutex recoveryThreadMutex_;
    std::thread recoveryThread_;

    std::atomic<bool> running_{ false };
    std::atomic<bool> recovering_{ false };
    std::atomic<bool> stopRecovery_{ false };
    std::atomic<bool> needRecover_{ false };
    std::atomic<bool> inStandby_{ false };
    std::atomic<bool> everReceivedFrame_{ false };
    std::atomic<uint64_t> gpuFrameSeq_{ 0 };
    std::atomic<ULONGLONG> sessionStartTick_{ 0 };
    std::atomic<ULONGLONG> lastFrameTick_{ 0 };
    std::atomic<ULONGLONG> lastRecoverLaunchTick_{ 0 };
};

} // namespace

// ============================================================================
// Unified Desktop Capturer Handle (User-mode WGC OR SYSTEM Dual-State SHM + GDI)
// ============================================================================
struct OpenUUDesktopCapturer {
    bool useShmBridge = false;
    int32_t screenW = 0;
    int32_t screenH = 0;
    int32_t lastDstW = 0;
    int32_t lastDstH = 0;
    bool forceInitialFrame = true;

    // Mode 1: In-process WGC (when running as normal user)
    WgcMonitorCapturer *wgc = nullptr;
    uint64_t lastWgcSeq = 0;

    // Mode 2: SYSTEM dual-state (SHM reader for Default desktop + pure GDI for Winlogon/UAC)
    std::mutex shmMutex;
    HANDLE hShmMap = nullptr;
    HANDLE hShmReadyEvent = nullptr;
    OpenUUWgcShmHeader *shm = nullptr;
    LONG lastShmSeq = 0;
    std::vector<uint8_t> shmReadScratch;
    GdiDesktopCapturer gdi;
    ULONGLONG lastDesktopCheckTick = 0;
    ULONGLONG enteredDefaultTick = 0;
    bool onSecureDesktop = false;

    void detachShmLocked() {
        if (shm) {
            if (shm->magic == OPENUU_WGC_SHM_MAGIC) {
                InterlockedExchange(&shm->captureRequested, 0);
                InterlockedExchange(&shm->stopRequested, 1);
            }
            UnmapViewOfFile(shm);
            shm = nullptr;
        }
        if (hShmReadyEvent) {
            SetEvent(hShmReadyEvent);
            CloseHandle(hShmReadyEvent);
            hShmReadyEvent = nullptr;
        }
        if (hShmMap) {
            CloseHandle(hShmMap);
            hShmMap = nullptr;
        }
        lastShmSeq = 0;
    }

    ~OpenUUDesktopCapturer() {
        if (wgc) {
            wgc->stop();
            delete wgc;
            wgc = nullptr;
        }
        {
            std::lock_guard<std::mutex> lock(shmMutex);
            detachShmLocked();
        }
        gdi.release();
    }
};

extern "C" {

OPENUU_MEDIA_API OpenUUDesktopCapturer *openuu_desktop_capturer_create(
    int32_t use_shm_bridge,
    int32_t *out_screen_w,
    int32_t *out_screen_h
) {
    auto *cap = new OpenUUDesktopCapturer();
    cap->useShmBridge = (use_shm_bridge != 0) || is_current_process_system();
    query_physical_screen_size(&cap->screenW, &cap->screenH);

    if (!cap->useShmBridge) {
        cap->wgc = new WgcMonitorCapturer();
        cap->wgc->start();
    } else {
        std::wstring deskName;
        int32_t deskRc = sync_current_thread_to_input_desktop_impl(&deskName);
        cap->lastDesktopCheckTick = GetTickCount64();
        cap->onSecureDesktop = (deskRc == -5) || (!deskName.empty() && _wcsicmp(deskName.c_str(), L"Default") != 0);
        cap->enteredDefaultTick = cap->onSecureDesktop ? 0 : cap->lastDesktopCheckTick;
    }

    if (out_screen_w) *out_screen_w = cap->screenW;
    if (out_screen_h) *out_screen_h = cap->screenH;
    return cap;
}

OPENUU_MEDIA_API int32_t openuu_desktop_capturer_attach_shm(
    OpenUUDesktopCapturer *cap,
    const char *shm_name_utf8,
    const char *user_sid_utf8
) {
    if (!cap || !cap->useShmBridge) return -1;

    std::lock_guard<std::mutex> lock(cap->shmMutex);
    cap->detachShmLocked();

    if (!shm_name_utf8 || !*shm_name_utf8) {
        return 0; // Cleanly detached
    }

    std::wstring shmNameW = utf8_to_wide(shm_name_utf8);
    if (shmNameW.empty()) return -2;
    std::wstring eventNameW = shmNameW + L"_Ready";

    // Build hardened DACL granting access ONLY to LocalSystem and the active logged-in user SID.
    std::wstring sddl = L"D:(A;;GA;;;SY)";
    if (is_valid_sid_string_ascii(user_sid_utf8)) {
        sddl += L"(A;;GA;;;";
        sddl += utf8_to_wide(user_sid_utf8);
        sddl += L")";
    } else {
        sddl += L"(A;;GA;;;BA)";
    }

    PSECURITY_DESCRIPTOR pSd = nullptr;
    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;
    SECURITY_ATTRIBUTES *pSa = nullptr;
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &pSd, nullptr) && pSd) {
        sa.lpSecurityDescriptor = pSd;
        pSa = &sa;
    }

    HANDLE hMap = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        pSa,
        PAGE_READWRITE,
        0,
        OpenUUWgcShmTotalSize(),
        shmNameW.c_str()
    );
    HANDLE hEv = CreateEventW(pSa, FALSE /* auto-reset */, FALSE, eventNameW.c_str());

    if (pSd) {
        LocalFree(pSd);
    }

    if (!hMap || !hEv) {
        if (hEv) CloseHandle(hEv);
        if (hMap) CloseHandle(hMap);
        return -3;
    }

    auto *view = reinterpret_cast<OpenUUWgcShmHeader *>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, 0));
    if (!view) {
        CloseHandle(hEv);
        CloseHandle(hMap);
        return -4;
    }

    const ULONGLONG now = GetTickCount64();
    view->magic = OPENUU_WGC_SHM_MAGIC;
    view->version = OPENUU_WGC_SHM_VERSION;
    view->maxBytes = OPENUU_WGC_MAX_BYTES;
    view->captureRequested = cap->onSecureDesktop ? 0 : 1;
    view->stopRequested = 0;
    view->lastRequestTick = static_cast<LONGLONG>(now);
    view->helperAliveTick = 0;
    view->helperState = 0;
    view->frameSeq = 0;
    view->width = 0;
    view->height = 0;
    view->stride = 0;

    cap->hShmMap = hMap;
    cap->hShmReadyEvent = hEv;
    cap->shm = view;
    cap->lastShmSeq = 0;
    cap->forceInitialFrame = true;
    return 0;
}

OPENUU_MEDIA_API void openuu_desktop_capturer_destroy(OpenUUDesktopCapturer *cap) {
    delete cap;
}

OPENUU_MEDIA_API int32_t openuu_desktop_capturer_grab_bgra(
    OpenUUDesktopCapturer *cap,
    int32_t dst_width,
    int32_t dst_height,
    uint8_t *out_bgra,
    int32_t out_stride,
    uint64_t *out_frame_hash
) {
    if (!cap || !out_bgra || dst_width < 2 || dst_height < 2) return -1;
    const int targetStride = out_stride >= dst_width * 4 ? out_stride : (dst_width * 4);

    if (dst_width != cap->lastDstW || dst_height != cap->lastDstH) {
        cap->forceInitialFrame = true;
    }

    // ------------------------------------------------------------------------
    // Path A: Normal User-Mode In-Process WGC (CreateForMonitor)
    // ------------------------------------------------------------------------
    if (!cap->useShmBridge) {
        if (!cap->wgc) return -2;
        int32_t srcW = 0, srcH = 0;
        int32_t rc = cap->wgc->grabToBgra(
            dst_width,
            dst_height,
            out_bgra,
            targetStride,
            out_frame_hash,
            cap->lastWgcSeq,
            cap->forceInitialFrame,
            &srcW,
            &srcH
        );
        if (rc == 1) {
            cap->forceInitialFrame = false;
            cap->lastDstW = dst_width;
            cap->lastDstH = dst_height;
            if (srcW > 0 && srcH > 0) {
                cap->screenW = srcW;
                cap->screenH = srcH;
            }
        }
        return rc;
    }

    // ------------------------------------------------------------------------
    // Path B: SYSTEM Dual-State (Default -> User WGC SHM | Winlogon/UAC -> Pure GDI)
    // ------------------------------------------------------------------------
    const ULONGLONG nowTick = GetTickCount64();

    // Fast 25ms desktop state detection (aligned with WorkMate)
    if (nowTick - cap->lastDesktopCheckTick >= 25) {
        cap->lastDesktopCheckTick = nowTick;
        std::wstring deskName;
        int32_t deskRc = sync_current_thread_to_input_desktop_impl(&deskName);
        bool nowSecure = (deskRc == -5) || (!deskName.empty() && _wcsicmp(deskName.c_str(), L"Default") != 0);
        if (nowSecure != cap->onSecureDesktop) {
            cap->onSecureDesktop = nowSecure;
            cap->forceInitialFrame = true;
            if (!nowSecure) {
                cap->enteredDefaultTick = nowTick;
                cap->lastShmSeq = 0;
            } else {
                // Force GDI DC recreation on desktop transition
                cap->gdi.release();
            }
        }
    }

    // State 2: Secure Desktop (Winlogon / UAC / Screen-saver) -> Pure GDI BitBlt under SYSTEM
    if (cap->onSecureDesktop) {
        {
            std::lock_guard<std::mutex> lock(cap->shmMutex);
            if (cap->shm && cap->shm->magic == OPENUU_WGC_SHM_MAGIC) {
                InterlockedExchange(&cap->shm->captureRequested, 0);
                InterlockedExchange64(&cap->shm->lastRequestTick, static_cast<LONGLONG>(nowTick));
            }
        }
        int32_t srcW = 0, srcH = 0;
        int32_t rc = cap->gdi.grab(dst_width, dst_height, out_bgra, targetStride, out_frame_hash, &srcW, &srcH);
        if (rc == 1) {
            cap->forceInitialFrame = false;
            cap->lastDstW = dst_width;
            cap->lastDstH = dst_height;
            if (srcW > 0 && srcH > 0) {
                cap->screenW = srcW;
                cap->screenH = srcH;
            }
        }
        return rc;
    }

    // State 1: Normal Default Desktop -> Read from user-mode WGC helper via Seqlock SHM
    bool tryShm = false;
    bool helperHealthy = false;
    HANDLE waitEv = nullptr;
    {
        std::lock_guard<std::mutex> lock(cap->shmMutex);
        if (cap->shm && cap->shm->magic == OPENUU_WGC_SHM_MAGIC) {
            tryShm = true;
            InterlockedExchange(&cap->shm->captureRequested, 1);
            InterlockedExchange64(&cap->shm->lastRequestTick, static_cast<LONGLONG>(nowTick));
            LONGLONG aliveTick = cap->shm->helperAliveTick;
            helperHealthy = (aliveTick > 0) && (nowTick >= static_cast<ULONGLONG>(aliveTick)) &&
                            (nowTick - static_cast<ULONGLONG>(aliveTick) < 3000);
            waitEv = cap->hShmReadyEvent;
        }
    }

    if (tryShm) {
        auto tryReadShmOnce = [&](bool allowReuse) -> int32_t {
            std::lock_guard<std::mutex> lock(cap->shmMutex);
            if (!cap->shm || cap->shm->magic != OPENUU_WGC_SHM_MAGIC) return -1;

            for (int attempt = 0; attempt < 2; ++attempt) {
                LONG seq1 = cap->shm->frameSeq;
                MemoryBarrier();
                if (seq1 <= 0) return -2; // No WGC frame produced yet
                if (seq1 & 1) {
                    // Writer currently active; brief spin/yield
                    SwitchToThread();
                    continue;
                }
                if (seq1 == cap->lastShmSeq && !allowReuse) {
                    return 0; // Unchanged
                }

                uint32_t w = cap->shm->width;
                uint32_t h = cap->shm->height;
                uint32_t stride = cap->shm->stride;
                if (w < 2 || h < 2 || stride < w * 4u || static_cast<uint64_t>(h) * stride > cap->shm->maxBytes) {
                    return -2;
                }

                const size_t needBytes = static_cast<size_t>(h) * stride;
                if (cap->shmReadScratch.size() < needBytes) {
                    cap->shmReadScratch.resize(needBytes);
                }
                std::memcpy(cap->shmReadScratch.data(), cap->shm->pixels, needBytes);
                MemoryBarrier();
                LONG seq2 = cap->shm->frameSeq;
                if (seq1 == seq2) {
                    resample_bgra_area_bilinear(
                        cap->shmReadScratch.data(),
                        static_cast<int32_t>(stride),
                        static_cast<int32_t>(w),
                        static_cast<int32_t>(h),
                        out_bgra,
                        targetStride,
                        dst_width,
                        dst_height
                    );
                    if (out_frame_hash) {
                        *out_frame_hash = compute_bgra_fast_hash(out_bgra, dst_width, dst_height, targetStride);
                    }
                    cap->lastShmSeq = seq1;
                    cap->forceInitialFrame = false;
                    cap->lastDstW = dst_width;
                    cap->lastDstH = dst_height;
                    cap->screenW = static_cast<int32_t>(w);
                    cap->screenH = static_cast<int32_t>(h);
                    cap->gdi.release();
                    return 1;
                }
            }
            return 0;
        };

        int32_t shmRc = tryReadShmOnce(cap->forceInitialFrame);
        if (shmRc == 1) return 1;

        if (shmRc == 0 && !cap->forceInitialFrame && helperHealthy) {
            if (waitEv) {
                DWORD wr = WaitForSingleObject(waitEv, 16);
                if (wr == WAIT_OBJECT_0) {
                    int32_t rc2 = tryReadShmOnce(false);
                    if (rc2 == 1) return 1;
                }
            }
            return 0; // Healthy WGC stream, desktop static
        }

        if (shmRc == -2 && helperHealthy && (nowTick - cap->enteredDefaultTick < 300)) {
            // Helper just started or resumed after unlock; give it a brief moment for Frame #1.
            if (waitEv) {
                if (WaitForSingleObject(waitEv, 16) == WAIT_OBJECT_0) {
                    int32_t rc2 = tryReadShmOnce(true);
                    if (rc2 == 1) return 1;
                }
            }
        }
    }

    // Brief transition bridge via pure GDI BitBlt (never DuplicateOutput) while no user is logged in
    // or while `--wgc-helper` is starting/restarting after unlock.
    int32_t srcW = 0, srcH = 0;
    int32_t gdiRc = cap->gdi.grab(dst_width, dst_height, out_bgra, targetStride, out_frame_hash, &srcW, &srcH);
    if (gdiRc == 1) {
        cap->forceInitialFrame = false;
        cap->lastDstW = dst_width;
        cap->lastDstH = dst_height;
        if (srcW > 0 && srcH > 0) {
            cap->screenW = srcW;
            cap->screenH = srcH;
        }
    }
    return gdiRc;
}

// ============================================================================
// User-Mode WGC Helper Process Main Loop (`OpenUU.exe --wgc-helper`)
// ============================================================================
OPENUU_MEDIA_API int32_t openuu_wgc_helper_run(
    const char *shm_name_utf8,
    uint32_t parent_pid
) {
    if (!shm_name_utf8 || !*shm_name_utf8) return 1;

    try {
        init_apartment(apartment_type::multi_threaded);
    } catch (...) {}

    std::wstring shmNameW = utf8_to_wide(shm_name_utf8);
    std::wstring eventNameW = shmNameW + L"_Ready";

    HANDLE hParent = nullptr;
    if (parent_pid != 0) {
        hParent = OpenProcess(SYNCHRONIZE, FALSE, parent_pid);
    }

    HANDLE hMap = nullptr;
    HANDLE hReadyEvent = nullptr;
    OpenUUWgcShmHeader *shm = nullptr;

    // Retry briefly in case parent just created the mapping
    for (int i = 0; i < 40 && !shm; ++i) {
        if (hParent && WaitForSingleObject(hParent, 0) == WAIT_OBJECT_0) break;
        hMap = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, shmNameW.c_str());
        if (hMap) {
            shm = reinterpret_cast<OpenUUWgcShmHeader *>(
                MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, 0));
            if (!shm || shm->magic != OPENUU_WGC_SHM_MAGIC) {
                if (shm) { UnmapViewOfFile(shm); shm = nullptr; }
                CloseHandle(hMap);
                hMap = nullptr;
            }
        }
        if (!shm) Sleep(25);
    }

    if (!shm) {
        if (hParent) CloseHandle(hParent);
        return 2;
    }

    hReadyEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, eventNameW.c_str());

    WgcMonitorCapturer wgc;
    bool wgcStarted = false;
    uint64_t lastConsumedSeq = 0;
    ULONGLONG lastWriteTick = 0;

    while (true) {
        if (shm->stopRequested != 0) break;
        if (GetSystemMetrics(SM_SHUTTINGDOWN)) break;
        if (hParent && WaitForSingleObject(hParent, 0) == WAIT_OBJECT_0) break;

        const ULONGLONG now = GetTickCount64();
        InterlockedExchange64(&shm->helperAliveTick, static_cast<LONGLONG>(now));

        // Exit gracefully if parent has stopped sending heartbeats for >15s
        LONGLONG reqTick = shm->lastRequestTick;
        if (reqTick > 0 && now > static_cast<ULONGLONG>(reqTick) && (now - static_cast<ULONGLONG>(reqTick) > 15000)) {
            break;
        }

        const bool wantCapture = (shm->captureRequested != 0) && !is_secure_desktop_active();
        if (!wantCapture) {
            InterlockedExchange(&shm->helperState, 2); // standby
            if (wgcStarted) {
                wgc.enterStandby();
            }
            // Clear frameSeq on standby so resume waits for a fresh post-unlock WGC frame
            if (shm->frameSeq != 0 && (shm->frameSeq & 1) == 0) {
                InterlockedExchange(&shm->frameSeq, 0);
            }
            Sleep(25);
            continue;
        }

        if (!wgcStarted) {
            wgc.start();
            wgcStarted = true;
            lastConsumedSeq = 0;
        }

        // Pace SHM writes to at most ~60 FPS to avoid wasting CPU/memory bandwidth on 144Hz+ displays
        if (lastWriteTick != 0 && now - lastWriteTick < 14) {
            Sleep(1);
        }

        InterlockedExchange(&shm->helperState, wgc.isRecovering() ? 3 : 1);
        int32_t rc = wgc.grabToShm(shm, hReadyEvent, lastConsumedSeq);
        if (rc == 1) {
            lastWriteTick = GetTickCount64();
        } else if (rc == -10) {
            InterlockedExchange(&shm->helperState, 2);
            Sleep(25);
        } else if (rc < 0) {
            Sleep(15);
        }
    }

    if (wgcStarted) {
        wgc.stop();
    }
    if (hReadyEvent) CloseHandle(hReadyEvent);
    if (shm) UnmapViewOfFile(shm);
    if (hMap) CloseHandle(hMap);
    if (hParent) CloseHandle(hParent);
    return 0;
}

} // extern "C"
