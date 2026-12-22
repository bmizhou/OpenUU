#pragma once

#include <stdint.h>
#include <string>

namespace openuu_media_internal {

uint64_t compute_bgra_fast_hash(const uint8_t *bgra, int width, int height, int stride);

void query_physical_screen_size(int32_t *out_w, int32_t *out_h);

void resample_bgra_area_bilinear(
    const uint8_t *src_bgra,
    int32_t src_stride,
    int32_t src_w,
    int32_t src_h,
    uint8_t *dst_bgra,
    int32_t dst_stride,
    int32_t dst_w,
    int32_t dst_h
);

int32_t sync_current_thread_to_input_desktop_impl(std::wstring *out_name);

} // namespace openuu_media_internal
