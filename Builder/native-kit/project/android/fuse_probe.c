#include "fuse_audio.h"

#include <EGL/egl.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <jni.h>
#include <stdio.h>
#include <string.h>

static void put(uint8_t *bytes, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) bytes[i] = (uint8_t)(value >> (i * 8));
}

static void put_stereo_format(uint8_t *bytes) {
    const uint32_t asbd[] = {0, 0x40e58880, 0x6c70636d, 12, 4, 1, 4, 2, 16, 0};
    for (unsigned i = 0; i < sizeof asbd / sizeof *asbd; ++i) put(bytes + 4 * i, asbd[i]);
}

static bool system_services(Nk2GuestMemory *memory, jlong expected_ms) {
    const uint32_t base = memory->base;
    const Nk2Service clock = nk2_import_lookup("CoreFoundation", "_CFAbsoluteTimeGetCurrent");
    if (clock == NK2_NO_SERVICE || nk2_import_lookup("Foundation", "_CFAbsoluteTimeGetCurrent")) return false;
    Nk2GuestCall call = {0};
    if (nk2_call_import(memory, &call, clock) != NK2_OK) return false;
    const uint64_t bits = call.r[0] | ((uint64_t)call.r[1] << 32);
    double seconds;
    memcpy(&seconds, &bits, sizeof seconds);
    const double delta = seconds + 978307200.0 - (double)expected_ms / 1000.0;
    if (!(delta >= -2 && delta <= 10)) return false;

    call = (Nk2GuestCall){{base, 0, 0, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_GETTIMEOFDAY) != NK2_OK || call.r[0] ||
        nk2_read_le32(memory->bytes + 4) >= 1000000) return false;
    memcpy(memory->bytes, "Fuse", 5);
    call = (Nk2GuestCall){{base + 8, base, 5, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_MEMCPY) != NK2_OK || memcmp(memory->bytes + 8, "Fuse", 5))
        return false;
    call = (Nk2GuestCall){{base + 9, base + 8, 5, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_MEMMOVE) != NK2_OK || memcmp(memory->bytes + 9, "Fuse", 5))
        return false;
    call = (Nk2GuestCall){{base + 9, base, 5, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_MEMCMP) != NK2_OK || call.r[0]) return false;
    call = (Nk2GuestCall){{base + 9, 's', 5, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_MEMCHR) != NK2_OK || call.r[0] != base + 11) return false;
    call.r[0] = base + 9;
    if (nk2_call_import(memory, &call, NK2_STRLEN) != NK2_OK || call.r[0] != 4) return false;
    call = (Nk2GuestCall){{base + 9, 42, 2, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_MEMSET) != NK2_OK || memcmp(memory->bytes + 9, "**se", 5))
        return false;
    call.r[0] = base + (uint32_t)memory->size - 1;
    return nk2_call_import(memory, &call, NK2_MEMSET) == NK2_GUEST_RANGE &&
           nk2_call_import(memory, &call, NK2_NO_SERVICE) == NK2_UNKNOWN_IMPORT;
}

static bool formats(Nk2GuestMemory *memory) {
    uint8_t *const bytes = memory->bytes;
    const uint32_t base = memory->base;
    put(bytes, 17);
    put(bytes + 4, 23);
    Nk2GuestCall call = {{base, 31, 37, 0}, 0};
    Nk2Message message;
    if (nk2_decode_objc(memory, &call, NK2_OBJC_SUPER2, 0, &message) != NK2_OK ||
        message.receiver != 17 || message.current_class != 23 || message.selector != 31 ||
        message.first_argument_word != 2) return false;
    if (nk2_decode_objc(memory, &call, NK2_OBJC_STRET, 16, &message) != NK2_OK ||
        message.result_address != base || message.receiver != 31 || message.selector != 37 ||
        message.first_argument_word != 3) return false;
    if (nk2_decode_objc(memory, &call, NK2_OBJC_SEND, 0, &message) != NK2_OK ||
        message.receiver != base || message.selector != 31 || message.first_argument_word != 2)
        return false;

    put_stereo_format(bytes);
    put(bytes + 40, 32);
    put(bytes + 44, base + 56);
    put(bytes + 48, 24);
    Nk2AudioFormat format;
    Nk2AudioBuffer buffer;
    if (nk2_read_audio_format(memory, base, &format) != NK2_OK || format.sample_rate != 44100 ||
        nk2_read_pcm_buffer(memory, base + 40, &format, &buffer) != NK2_OK || buffer.frames != 6)
        return false;
    put(bytes + 48, 23);
    if (nk2_read_pcm_buffer(memory, base + 40, &format, &buffer) != NK2_UNSUPPORTED) return false;

    memset(bytes, 0, memory->size);
    memcpy(bytes, "FUFS", 4);
    put(bytes + 8, 1);
    put(bytes + 12, 24);
    put(bytes + 16, 7);
    put(bytes + 20, 85);
    put(bytes + 24, 52);
    put(bytes + 28, 8);
    put(bytes + 32, 8);
    put(bytes + 40, 0x19);
    put(bytes + 44, 32);
    memcpy(bytes + 68, "PVR!", 4);
    put(bytes + 72, 1);
    Nk2Vfs archive;
    Nk2VfsEntry entry;
    Nk2Pvr2 texture;
    if (!nk2_open_vfs(bytes, 109, &archive) || !nk2_get_vfs_entry(&archive, 0, &entry) ||
        entry.id != 7 || !nk2_read_pvr2(bytes + entry.offset, entry.size, &texture) ||
        texture.type != 0x19 || texture.width != 8 || texture.height != 8 ||
        texture.data_bytes != 32 || texture.trailing_bytes != 1) return false;
    return !nk2_open_vfs(bytes, 108, &archive) && !nk2_read_pvr2(bytes + entry.offset, 83, &texture);
}

static bool texture_readback(Nk2GuestMemory *memory, uint32_t type, uint32_t width,
                             uint32_t colors, unsigned channel) {
    put(memory->bytes, 8);
    put(memory->bytes + 4, 0);
    put(memory->bytes + 8, 32);
    put(memory->bytes + 12, memory->base + 17);
    for (unsigned i = 0; i < 4; ++i) {
        put(memory->bytes + 17 + i * 8, 0);
        put(memory->bytes + 21 + i * 8, colors);
    }
    Nk2GuestCall call = {{GL_TEXTURE_2D, 0, type, width}, memory->base};
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
    const Nk2Status status = nk2_call_import(memory, &call, NK2_GL_COMPRESSED_TEX_IMAGE_2D);
    if (status != NK2_OK || glGetError() != GL_NO_ERROR) {
        glDeleteTextures(1, &texture);
        return false;
    }
    const GLshort vertices[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    const GLshort coords[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glClearColorx(0, 0, 1 << 16, 1 << 16);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_TEXTURE_2D);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(2, GL_SHORT, 0, vertices);
    glTexCoordPointer(2, GL_SHORT, 0, coords);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    uint8_t pixel[4] = {0};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    GLint alignment = 0;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisable(GL_TEXTURE_2D);
    glDeleteTextures(1, &texture);
    return glGetError() == GL_NO_ERROR && alignment == 8 && pixel[channel] == 255 &&
           !pixel[1 - channel] && !pixel[2] && pixel[3] == 255;
}

static const char *test_gles(void *opaque) {
    Nk2GuestMemory *memory = opaque;
    Nk2GuestCall call = {{0, 0, 2, 2}, 0};
    if (nk2_call_import(memory, &call, NK2_GL_VIEWPORT) != NK2_OK) return "failure:viewport";
    call = (Nk2GuestCall){{1, 1, 1, 1}, 0};
    if (nk2_call_import(memory, &call, NK2_GL_COLOR_MASK) != NK2_OK) return "failure:color-mask";
    call = (Nk2GuestCall){{GL_LEQUAL, 0, 0, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_GL_DEPTH_FUNC) != NK2_OK) return "failure:depth";
    call = (Nk2GuestCall){{GL_FOG_DENSITY, 1 << 15, 0, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_GL_FOG) != NK2_OK) return "failure:fog-scalar";
    memset(memory->bytes, 0, 48);
    put(memory->bytes + 12, 1 << 16);
    call = (Nk2GuestCall){{GL_FOG_COLOR, memory->base, 0, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_GL_FOG_VECTOR) != NK2_OK) return "failure:fog-vector";
    call = (Nk2GuestCall){{1 << 16, 1 << 16, 0, 0}, 0};
    if (nk2_call_import(memory, &call, NK2_GL_POLYGON_OFFSET) != NK2_OK) return "failure:polygon-offset";
    call = (Nk2GuestCall){{1 << 16, 0, 0, 1 << 16}, 0};
    if (nk2_call_import(memory, &call, NK2_GL_CLEAR_COLOR) != NK2_OK) return "failure:clear-color";
    call.r[0] = GL_COLOR_BUFFER_BIT;
    if (nk2_call_import(memory, &call, NK2_GL_CLEAR) != NK2_OK) return "failure:clear";
    uint8_t pixel[4] = {0};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    if (nk2_call_import(memory, &call, NK2_GL_GET_ERROR) != NK2_OK || call.r[0] ||
        pixel[0] != 255 || pixel[1] || pixel[2] || pixel[3] != 255) return "failure:readback";

    if (!texture_readback(memory, GL_COMPRESSED_RGB_PVRTC_4BPPV1_IMG, 8, 0xfc00fc00, 0))
        return "failure:pvrtc4-readback";
    if (!texture_readback(memory, GL_COMPRESSED_RGBA_PVRTC_2BPPV1_IMG, 16, 0x83e083e0, 1))
        return "failure:pvrtc2-readback";
    return nk2_gles_has_pvrtc() ? "ok;pvrtc=hardware" : "ok;pvrtc=software";
}

const char *nk2_probe_with_es1(void *opaque, const char *(*probe)(void *)) {
    const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    const EGLint extent[] = {EGL_WIDTH, 2, EGL_HEIGHT, 2, EGL_NONE};
    const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 1, EGL_NONE};
    const EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL)) return "unavailable:egl";
    EGLConfig config;
    EGLint count = 0;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    const char *status = "unavailable:gles1";
    if (eglBindAPI(EGL_OPENGL_ES_API) && eglChooseConfig(display, attributes, &config, 1, &count) && count) {
        surface = eglCreatePbufferSurface(display, config, extent);
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
        if (surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT &&
            eglMakeCurrent(display, surface, surface, context)) {
            status = probe(opaque);
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
    }
    if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
    if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
    // The Android default display may be shared with other threads in the activity.
    eglReleaseThread();
    return status;
}

static const char *audio(void) {
    enum { AUDIO_BASE = 0x2000, BUFFER_HEADER = 40, PCM_OFFSET = 56, FRAMES = 256 };
    _Alignas(2) uint8_t bytes[PCM_OFFSET + FRAMES * 4] = {0};
    const Nk2GuestMemory memory = {bytes, sizeof bytes, AUDIO_BASE};
    put_stereo_format(bytes);
    put(bytes + BUFFER_HEADER, FRAMES * 4);
    put(bytes + BUFFER_HEADER + 4, AUDIO_BASE + PCM_OFFSET);
    put(bytes + BUFFER_HEADER + 8, FRAMES * 4);
    Nk2AudioFormat format;
    if (nk2_read_audio_format(&memory, AUDIO_BASE, &format) != NK2_OK) return "failure:format";
    Nk2PcmOutput output = {0};
    if (nk2_audio_open(&output, &format) != NK2_OK) return "unavailable:open";
    const char *result = "failure:write";
    aaudio_result_t written = 0;
    if (nk2_audio_start(&output) == AAUDIO_OK &&
        nk2_audio_write(&output, &memory, AUDIO_BASE + BUFFER_HEADER, 100000000, &written) == NK2_OK) {
        result = written == FRAMES ? "pcm-256-frames" : "failure:partial-write";
    }
    return nk2_audio_close(&output) == AAUDIO_OK ? result : "failure:close";
}

JNIEXPORT jstring JNICALL Java_org_nitrokart2_recomp_MainActivity_probeFuseCompat(
    JNIEnv *env, jclass owner, jlong expected_ms) {
    (void)owner;
    uint8_t bytes[128] = {0};
    Nk2GuestMemory memory = {bytes, sizeof bytes, 0x1000};
    if (!system_services(&memory, expected_ms)) return (*env)->NewStringUTF(env, "failure:system");
    if (!formats(&memory)) return (*env)->NewStringUTF(env, "failure:formats");
    const char *gl = nk2_probe_with_es1(&memory, test_gles);
    char status[120];
    snprintf(status, sizeof status, "%s;audio=%s", gl, audio());
    return (*env)->NewStringUTF(env, status);
}
