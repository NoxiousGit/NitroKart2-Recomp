#include "fuse_formats.h"

#include <math.h>
#include <string.h>

enum { VFS_RECORD_SIZE = 12, PVR2_HEADER_SIZE = 52 };

static Nk2VfsEntry vfs_entry(const uint8_t *record) {
    return (Nk2VfsEntry){nk2_read_le32(record), nk2_read_le32(record + 4), nk2_read_le32(record + 8)};
}

bool nk2_open_vfs(const uint8_t *bytes, size_t size, Nk2Vfs *result) {
    if (!bytes || !result || size < VFS_RECORD_SIZE || memcmp(bytes, "FUFS", 4)) return false;
    const uint32_t count = nk2_read_le32(bytes + 8);
    if (!count || count > (size - VFS_RECORD_SIZE) / VFS_RECORD_SIZE) return false;
    size_t end = VFS_RECORD_SIZE + (size_t)count * VFS_RECORD_SIZE;
    const uint8_t *record = bytes + VFS_RECORD_SIZE;
    for (uint32_t i = 0; i < count; ++i, record += VFS_RECORD_SIZE) {
        const Nk2VfsEntry entry = vfs_entry(record);
        if (entry.offset != end || entry.size > size - end) return false;
        end += entry.size;
    }
    if (end != size) return false;
    *result = (Nk2Vfs){bytes, size, count};
    return true;
}

bool nk2_get_vfs_entry(const Nk2Vfs *vfs, uint32_t index, Nk2VfsEntry *result) {
    if (!vfs || !vfs->bytes || !result || index >= vfs->entries ||
        vfs->size < 2 * VFS_RECORD_SIZE || index >= (vfs->size - VFS_RECORD_SIZE) / VFS_RECORD_SIZE)
        return false;
    Nk2VfsEntry entry = vfs_entry(vfs->bytes + VFS_RECORD_SIZE + (size_t)index * VFS_RECORD_SIZE);
    if (entry.offset > vfs->size || entry.size > vfs->size - entry.offset) return false;
    *result = entry;
    return true;
}

bool nk2_read_pvr2(const uint8_t *bytes, size_t size, Nk2Pvr2 *result) {
    if (!bytes || !result || size < PVR2_HEADER_SIZE || nk2_read_le32(bytes) != PVR2_HEADER_SIZE ||
        memcmp(bytes + 44, "PVR!", 4)) return false;
    Nk2Pvr2 header = {
        .height = nk2_read_le32(bytes + 4),
        .width = nk2_read_le32(bytes + 8),
        .mipmaps = nk2_read_le32(bytes + 12),
        .flags = nk2_read_le32(bytes + 16),
        .data_bytes = nk2_read_le32(bytes + 20),
        .surfaces = nk2_read_le32(bytes + 48),
    };
    if (!header.width || !header.height || !header.data_bytes ||
        header.data_bytes > size - PVR2_HEADER_SIZE) return false;
    header.type = header.flags & 0xff;
    header.trailing_bytes = size - PVR2_HEADER_SIZE - header.data_bytes;
    *result = header;
    return true;
}

Nk2Status nk2_read_audio_format(const Nk2GuestMemory *memory, uint32_t address, Nk2AudioFormat *result) {
    if (!result) return NK2_UNSUPPORTED;
    const uint8_t *data = nk2_guest_span(memory, address, 40);
    if (!data) return NK2_GUEST_RANGE;
    const uint64_t rate_bits = nk2_read_le32(data) | ((uint64_t)nk2_read_le32(data + 4) << 32);
    Nk2AudioFormat format;
    memcpy(&format.sample_rate, &rate_bits, sizeof rate_bits);
    format.format = nk2_read_le32(data + 8);
    format.flags = nk2_read_le32(data + 12);
    format.bytes_per_packet = nk2_read_le32(data + 16);
    format.frames_per_packet = nk2_read_le32(data + 20);
    format.bytes_per_frame = nk2_read_le32(data + 24);
    format.channels = nk2_read_le32(data + 28);
    format.bits_per_channel = nk2_read_le32(data + 32);
    format.reserved = nk2_read_le32(data + 36);
    if (!isfinite(format.sample_rate) || format.sample_rate <= 0 || !format.channels ||
        format.reserved) return NK2_UNSUPPORTED;
    *result = format;
    return NK2_OK;
}

bool nk2_is_pcm16(const Nk2AudioFormat *format) {
    // Linear PCM, signed packed little-endian 16-bit, mono or stereo, one frame per packet.
    return format && format->format == UINT32_C(0x6c70636d) && format->flags == 12 &&
           (format->channels == 1 || format->channels == 2) && format->bits_per_channel == 16 &&
           format->frames_per_packet == 1 && format->bytes_per_frame == 2 * format->channels &&
           format->bytes_per_packet == format->bytes_per_frame;
}

static Nk2Status read_pcm_buffer(const Nk2GuestMemory *memory, uint32_t address,
                                const Nk2AudioFormat *format, Nk2AudioBuffer *result, bool require_aligned_size) {
    if (!result || !nk2_is_pcm16(format)) return NK2_UNSUPPORTED;
    const uint8_t *fields = nk2_guest_span(memory, address, 12);
    if (!fields) return NK2_GUEST_RANGE;
    Nk2AudioBuffer buffer = {
        .capacity = nk2_read_le32(fields),
        .data = nk2_read_le32(fields + 4),
        .size = nk2_read_le32(fields + 8),
    };
    if (buffer.size > buffer.capacity || (require_aligned_size && buffer.size % format->bytes_per_frame))
        return NK2_UNSUPPORTED;
    if (!nk2_guest_span(memory, buffer.data, buffer.capacity)) return NK2_GUEST_RANGE;
    buffer.frames = buffer.size / format->bytes_per_frame;
    *result = buffer;
    return NK2_OK;
}

Nk2Status nk2_read_pcm_buffer(const Nk2GuestMemory *memory, uint32_t address,
                             const Nk2AudioFormat *format, Nk2AudioBuffer *result) {
    return read_pcm_buffer(memory, address, format, result, true);
}

Nk2Status nk2_read_waveout_buffer(const Nk2GuestMemory *memory, uint32_t address,
                                 const Nk2AudioFormat *format, Nk2AudioBuffer *result) {
    // AQBufferCallback fills capacity / 4 bytes (4410 for a 17640-byte stereo buffer).
    // Like the original WaveOut bridge, submit only the whole PCM frames of this buffer.
    return read_pcm_buffer(memory, address, format, result, false);
}
