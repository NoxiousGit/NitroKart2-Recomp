#include "fuse_pvrtc.h"
#include "fuse_texture_upload.h"

#include <EGL/egl.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <stdlib.h>
#include <string.h>

enum {
    PVRTC_CACHE_BYTES = 4 * 1024 * 1024,
    PVRTC_CACHE_ENTRY_BYTES = 512 * 1024,
    PVRTC_CACHE_ENTRIES = 256,
};

typedef struct PvrtcEntry {
    struct PvrtcEntry *newer, *older;
    uint64_t prefix;
    uint32_t format, width, height, source_size;
    size_t allocation;
    uint8_t bytes[]; // Immutable compressed bytes followed by their decoded RGBA8 pixels.
} PvrtcEntry;

struct Nk2PvrtcUploader {
    PvrtcEntry *newest, *oldest;
    EGLContext context;
    GLint max_texture_size;
    bool native_pvrtc;
    Nk2PvrtcStats stats;
};

static bool has_extension(const char *extensions, const char *name) {
    if (!extensions) return false;
    const size_t length = strlen(name);
    for (const char *start = extensions; (start = strstr(start, name)); start += length) {
        if ((start == extensions || start[-1] == ' ') &&
            (start[length] == ' ' || start[length] == '\0')) return true;
    }
    return false;
}

static bool power_of_two(uint32_t value) {
    return value && !(value & (value - 1));
}

bool nk2_gles_has_pvrtc(void) {
    return has_extension((const char *)glGetString(GL_EXTENSIONS), "GL_IMG_texture_compression_pvrtc");
}

Nk2PvrtcUploader *nk2_pvrtc_uploader_create(void) {
    return calloc(1, sizeof(Nk2PvrtcUploader));
}

void nk2_pvrtc_uploader_destroy(Nk2PvrtcUploader *uploader) {
    if (!uploader) return;
    PvrtcEntry *entry = uploader->newest;
    while (entry) {
        PvrtcEntry *older = entry->older;
        free(entry);
        entry = older;
    }
    free(uploader);
}

bool nk2_pvrtc_uploader_stats(const Nk2PvrtcUploader *uploader, Nk2PvrtcStats *stats) {
    if (!uploader || !stats) return false;
    *stats = uploader->stats;
    return true;
}

static void unlink_entry(Nk2PvrtcUploader *uploader, PvrtcEntry *entry) {
    if (entry->newer) entry->newer->older = entry->older;
    else uploader->newest = entry->older;
    if (entry->older) entry->older->newer = entry->newer;
    else uploader->oldest = entry->newer;
}

static void link_newest(Nk2PvrtcUploader *uploader, PvrtcEntry *entry) {
    entry->newer = NULL;
    entry->older = uploader->newest;
    if (entry->older) entry->older->newer = entry;
    else uploader->oldest = entry;
    uploader->newest = entry;
}

static PvrtcEntry *find_decoded(Nk2PvrtcUploader *uploader, const uint32_t w[8], const void *data, uint64_t prefix) {
    for (PvrtcEntry *entry = uploader->newest; entry; entry = entry->older) {
        if (entry->prefix != prefix || entry->format != w[2] || entry->width != w[3] ||
            entry->height != w[4] || entry->source_size != w[6] || memcmp(entry->bytes, data, w[6])) continue;
        if (entry != uploader->newest) {
            unlink_entry(uploader, entry);
            link_newest(uploader, entry);
        }
        return entry;
    }
    return NULL;
}

static PvrtcEntry *reserve_entry(Nk2PvrtcUploader *uploader, size_t allocation) {
    while (uploader->stats.retained_bytes + allocation + sizeof(*uploader) > PVRTC_CACHE_BYTES ||
           uploader->stats.retained_entries >= PVRTC_CACHE_ENTRIES) {
        PvrtcEntry *expired = uploader->oldest;
        unlink_entry(uploader, expired);
        uploader->stats.retained_bytes -= expired->allocation;
        --uploader->stats.retained_entries;
        ++uploader->stats.evictions;
        free(expired);
    }
    return malloc(allocation);
}

static const uint8_t *decode_for_upload(Nk2PvrtcUploader *uploader, const uint32_t w[8], const void *data,
                                        bool two_bpp, bool rgb, size_t size, uint8_t **temporary) {
    const size_t allocation = sizeof(PvrtcEntry) + w[6] + size;
    PvrtcEntry *entry = NULL;
    uint64_t prefix = 0;
    if (uploader && allocation <= PVRTC_CACHE_ENTRY_BYTES) {
        // Every valid PVRTC level has at least four blocks. Confirm any prefix match byte for byte.
        memcpy(&prefix, data, sizeof(prefix));
        entry = find_decoded(uploader, w, data, prefix);
        if (entry) {
            ++uploader->stats.cache_hits;
            uploader->stats.reused_rgba_bytes += size;
            return entry->bytes + w[6];
        }
        entry = reserve_entry(uploader, allocation);
    }

    uint8_t *rgba = entry ? entry->bytes + w[6] : malloc(size);
    if (!rgba) return NULL;
    if (!nk2_decode_pvrtc(data, w[6], two_bpp, w[3], w[4], rgba)) {
        free(entry ? (void *)entry : rgba);
        return NULL;
    }
    if (rgb) {
        for (size_t i = 3; i < size; i += 4) rgba[i] = 255;
    }
    if (uploader) ++uploader->stats.software_decodes;
    if (entry) {
        entry->prefix = prefix;
        entry->format = w[2];
        entry->width = w[3];
        entry->height = w[4];
        entry->source_size = w[6];
        entry->allocation = allocation;
        memcpy(entry->bytes, data, w[6]);
        link_newest(uploader, entry);
        uploader->stats.retained_bytes += allocation;
        ++uploader->stats.retained_entries;
    } else {
        *temporary = rgba;
    }
    return rgba;
}

static Nk2Status upload_decoded(Nk2PvrtcUploader *uploader, const uint32_t w[8], const void *data,
                                bool two_bpp, bool rgb, GLint max_texture_size) {
    const uint64_t pixels = (uint64_t)w[3] * w[4];
    const uint64_t max_decoded_pixels = UINT64_C(16) * 1024 * 1024;
    if (max_texture_size < 1 || w[3] > (uint32_t)max_texture_size ||
        w[4] > (uint32_t)max_texture_size || pixels > max_decoded_pixels) return NK2_UNSUPPORTED;
    uint8_t *temporary = NULL;
    const uint8_t *rgba = decode_for_upload(uploader, w, data, two_bpp, rgb, (size_t)pixels * 4, &temporary);
    if (!rgba) return NK2_HOST_FAILURE;
    GLint unpack_alignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &unpack_alignment);
    // Each RGBA8 row is aligned for all legal values except one texel at alignment 8.
    const bool needs_alignment = unpack_alignment == 8 && w[3] == 1 && w[4] > 1;
    if (needs_alignment) glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(w[0], (GLint)w[1], GL_RGBA, (GLsizei)w[3], (GLsizei)w[4], 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, rgba);
    if (needs_alignment) glPixelStorei(GL_UNPACK_ALIGNMENT, unpack_alignment);
    free(temporary);
    return NK2_OK;
}

Nk2Status nk2_pvrtc_uploader_upload(Nk2PvrtcUploader *uploader, const uint32_t w[8], const void *data) {
    uint32_t min_width;
    unsigned divisor;
    switch (w[2]) {
    case GL_COMPRESSED_RGB_PVRTC_4BPPV1_IMG:
    case GL_COMPRESSED_RGBA_PVRTC_4BPPV1_IMG:
        min_width = 8;
        divisor = 2;
        break;
    case GL_COMPRESSED_RGB_PVRTC_2BPPV1_IMG:
    case GL_COMPRESSED_RGBA_PVRTC_2BPPV1_IMG:
        min_width = 16;
        divisor = 4;
        break;
    default:
        return NK2_UNSUPPORTED;
    }
    if (w[0] != GL_TEXTURE_2D || w[1] > INT32_MAX || w[3] > INT32_MAX || w[4] > INT32_MAX ||
        !power_of_two(w[3]) || !power_of_two(w[4]) || w[5] || w[6] > INT32_MAX)
        return NK2_UNSUPPORTED;
    const uint64_t width = w[3] < min_width ? min_width : w[3];
    const uint64_t height = w[4] < 8 ? 8 : w[4];
    if (width * height / divisor != w[6]) return NK2_UNSUPPORTED;
    if (!data) return NK2_GUEST_RANGE;
    bool native;
    GLint max_texture_size = 0;
    if (uploader) {
        const EGLContext context = eglGetCurrentContext();
        if (context == EGL_NO_CONTEXT) return NK2_UNSUPPORTED;
        if (context != uploader->context) {
            uploader->context = context;
            uploader->native_pvrtc = nk2_gles_has_pvrtc();
            uploader->max_texture_size = 0;
            if (!uploader->native_pvrtc) glGetIntegerv(GL_MAX_TEXTURE_SIZE, &uploader->max_texture_size);
        }
        native = uploader->native_pvrtc;
        max_texture_size = uploader->max_texture_size;
    } else {
        native = nk2_gles_has_pvrtc();
        if (!native) glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_texture_size);
    }
    if (!native) {
        const bool rgb = w[2] == GL_COMPRESSED_RGB_PVRTC_4BPPV1_IMG ||
                         w[2] == GL_COMPRESSED_RGB_PVRTC_2BPPV1_IMG;
        return upload_decoded(uploader, w, data, divisor == 4, rgb, max_texture_size);
    }
    glCompressedTexImage2D(w[0], (GLint)w[1], w[2], (GLsizei)w[3], (GLsizei)w[4], 0,
                           (GLsizei)w[6], data);
    return NK2_OK;
}

Nk2Status nk2_upload_pvrtc(const uint32_t w[8], const void *data) {
    return nk2_pvrtc_uploader_upload(NULL, w, data);
}

static Nk2Status compressed_texture(const Nk2GuestMemory *memory, const Nk2GuestCall *call) {
    uint32_t w[8];
    if (!nk2_read_call_words(memory, call, w, 8)) return NK2_GUEST_RANGE;
    return nk2_upload_pvrtc(w,nk2_guest_span(memory,w[7],w[6]));
}

static Nk2Status fog_vector(const Nk2GuestMemory *memory, const Nk2GuestCall *call) {
    const GLenum parameter = call->r[0];
    unsigned count;
    switch (parameter) {
    case GL_FOG_COLOR: count = 4; break;
    case GL_FOG_MODE: case GL_FOG_DENSITY: case GL_FOG_START: case GL_FOG_END: count = 1; break;
    default: return NK2_UNSUPPORTED;
    }
    const uint8_t *values = nk2_guest_span(memory, call->r[1], count * 4);
    if (!values) return NK2_GUEST_RANGE;
    GLfixed copied[4];
    for (unsigned i = 0; i < count; ++i) copied[i] = (GLfixed)nk2_read_le32(values + i * 4);
    glFogxv(parameter, copied);
    return NK2_OK;
}

Nk2Status nk2_call_graphics(const Nk2GuestMemory *memory, Nk2GuestCall *call, Nk2Service service) {
    if (eglGetCurrentContext() == EGL_NO_CONTEXT) return NK2_UNSUPPORTED;
    const uint32_t *r = call->r;
    switch (service) {
    case NK2_GL_CLEAR: glClear(r[0]); break;
    case NK2_GL_CLEAR_COLOR: glClearColorx((GLfixed)r[0], (GLfixed)r[1], (GLfixed)r[2], (GLfixed)r[3]); break;
    case NK2_GL_COLOR_MASK: glColorMask((GLboolean)r[0], (GLboolean)r[1], (GLboolean)r[2], (GLboolean)r[3]); break;
    case NK2_GL_DEPTH_FUNC: glDepthFunc(r[0]); break;
    case NK2_GL_FOG: glFogx(r[0], (GLfixed)r[1]); break;
    case NK2_GL_FOG_VECTOR: return fog_vector(memory, call);
    case NK2_GL_GET_ERROR: call->r[0] = glGetError(); break;
    case NK2_GL_POLYGON_OFFSET: glPolygonOffsetx((GLfixed)r[0], (GLfixed)r[1]); break;
    case NK2_GL_VIEWPORT: glViewport((GLint)r[0], (GLint)r[1], (GLsizei)r[2], (GLsizei)r[3]); break;
    case NK2_GL_COMPRESSED_TEX_IMAGE_2D: return compressed_texture(memory, call);
    default: return NK2_UNKNOWN_IMPORT;
    }
    return NK2_OK;
}
