#ifndef NK2_FUSE_PVRTC_H
#define NK2_FUSE_PVRTC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool nk2_decode_pvrtc(const void *compressed, size_t size, bool two_bpp,
                      uint32_t width, uint32_t height, uint8_t *rgba);

#ifdef __cplusplus
}
#endif

#endif
