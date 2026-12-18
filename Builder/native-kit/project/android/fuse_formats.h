#ifndef NK2_FUSE_FORMATS_H
#define NK2_FUSE_FORMATS_H

#include "fuse_compat.h"

typedef struct {
    const uint8_t *bytes;
    size_t size;
    uint32_t entries;
} Nk2Vfs;

typedef struct {
    uint32_t offset, id, size;
} Nk2VfsEntry;

typedef struct {
    uint32_t width, height, type, flags, mipmaps, data_bytes, surfaces;
    size_t trailing_bytes;
} Nk2Pvr2;

typedef struct {
    double sample_rate;
    uint32_t format, flags, bytes_per_packet, frames_per_packet, bytes_per_frame;
    uint32_t channels, bits_per_channel, reserved;
} Nk2AudioFormat;

typedef struct {
    uint32_t data, capacity, size, frames;
} Nk2AudioBuffer;

bool nk2_open_vfs(const uint8_t *bytes, size_t size, Nk2Vfs *result);
bool nk2_get_vfs_entry(const Nk2Vfs *vfs, uint32_t index, Nk2VfsEntry *result);
bool nk2_read_pvr2(const uint8_t *bytes, size_t size, Nk2Pvr2 *result);
Nk2Status nk2_read_audio_format(const Nk2GuestMemory *memory, uint32_t address, Nk2AudioFormat *result);
bool nk2_is_pcm16(const Nk2AudioFormat *format);
Nk2Status nk2_read_pcm_buffer(const Nk2GuestMemory *memory, uint32_t address,
                            const Nk2AudioFormat *format, Nk2AudioBuffer *result);
Nk2Status nk2_read_waveout_buffer(const Nk2GuestMemory *memory, uint32_t address,
                                 const Nk2AudioFormat *format, Nk2AudioBuffer *result);

#endif
