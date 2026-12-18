#include "fuse_pvrtc.h"
#include "../third_party/powervr/PVRTDecompress.h"

#include <algorithm>
#include <new>

bool nk2_decode_pvrtc(const void *compressed, size_t size, bool two_bpp,
                      uint32_t width, uint32_t height, uint8_t *rgba) {
    if (!compressed || !rgba || !width || !height || (width & (width - 1)) || (height & (height - 1))) return false;
    const uint64_t padded_pixels = uint64_t(std::max(width, two_bpp ? 16u : 8u)) * std::max(height, 8u);
    if (padded_pixels > UINT32_MAX || size != padded_pixels / (two_bpp ? 4 : 2)) return false;
    try {
        return pvr::PVRTDecompressPVRTC(compressed, two_bpp, width, height, rgba) == size;
    } catch (const std::bad_alloc &) {
        return false;
    }
}
