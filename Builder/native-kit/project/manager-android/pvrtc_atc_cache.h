#ifndef NK2_PVRTC_ATC_CACHE_H
#define NK2_PVRTC_ATC_CACHE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Nk2AtcCache Nk2AtcCache;
enum { NK2_ATC_RGB_PASSED=1, NK2_ATC_RGBA_PASSED=2, NK2_ETC1_PASSED=4, NK2_ATC_EXPLICIT_PASSED=8 };
typedef enum { NK2_ATC_BYPASS, NK2_ATC_QUEUED, NK2_ATC_HANDLED, NK2_ATC_ERROR } Nk2AtcResult;
typedef bool (*Nk2TextureFallback)(void *owner, const uint32_t words[8], const void *pixels);

Nk2AtcCache *nk2_atc_open(const char *path);
Nk2AtcCache *nk2_hd_open(const char *path);
void nk2_atc_close(Nk2AtcCache *cache);
Nk2AtcResult nk2_atc_submit(Nk2AtcCache *cache, unsigned formats, const uint32_t words[8], const void *pixels,
                           Nk2TextureFallback fallback, void *owner);
bool nk2_atc_flush(Nk2AtcCache *cache, Nk2TextureFallback fallback, void *owner);
#ifdef NK2_RASTER_HD
bool nk2_hd_submit_sprite(Nk2AtcCache *const *tables,size_t count,uint32_t width,uint32_t height,uint32_t type,
                          const void *pixels,bool base_only);
#ifdef NK2_HUD_25
size_t nk2_hd_release_payload_pages(Nk2AtcCache *cache);
#endif
#endif

#endif
