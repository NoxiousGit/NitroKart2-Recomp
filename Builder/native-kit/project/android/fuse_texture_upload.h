#ifndef NK2_FUSE_TEXTURE_UPLOAD_H
#define NK2_FUSE_TEXTURE_UPLOAD_H

#include "fuse_compat.h"

typedef struct Nk2PvrtcUploader Nk2PvrtcUploader;

typedef struct {
    uint64_t cache_hits;
    uint64_t software_decodes;
    uint64_t reused_rgba_bytes;
    uint64_t evictions;
    size_t retained_bytes;
    unsigned retained_entries;
} Nk2PvrtcStats;

// Own one uploader per guest graphics session and use it on the graphics thread.
// A NULL uploader preserves the uncached upload path.
Nk2PvrtcUploader *nk2_pvrtc_uploader_create(void);
void nk2_pvrtc_uploader_destroy(Nk2PvrtcUploader *uploader);
Nk2Status nk2_pvrtc_uploader_upload(Nk2PvrtcUploader *uploader, const uint32_t words[8], const void *data);
bool nk2_pvrtc_uploader_stats(const Nk2PvrtcUploader *uploader, Nk2PvrtcStats *stats);

#endif
