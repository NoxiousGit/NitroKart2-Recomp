#define _POSIX_C_SOURCE 200809L
#include "fuse_phase3_internal.h"
#include "display_geometry.h"
#include "ifuse_frame_timer.h"

#include <GLES/gl.h>
#include <jni.h>
#include <math.h>
#include <stdlib.h>
#include <time.h>

const char *nk2_probe_with_es1(void *opaque, const char *(*probe)(void *));

enum { ARENA = 0x1000, OBJECT = 0x1010, STACK = 0x1100, STRUCTURE = 0x1200, AUDIO_CALLBACK = 0x221 };
#define SYSTEM "libSystem.B.dylib"
#define OBJC "libobjc.A.dylib"
#define AUDIO "AudioToolbox"

typedef struct {
    uint8_t *bytes;
    uint32_t queue, buffer;
    unsigned callbacks;
} Probe;

static Nk2Status invoke(void *opaque, uint32_t entry, Nk2GuestCall *call) {
    Probe *probe = opaque;
    if (entry == AUDIO_CALLBACK) {
        if (call->r[0] != 73 || call->r[1] != probe->queue || call->r[2] != probe->buffer) return NK2_UNSUPPORTED;
        ++probe->callbacks;
    } else if (entry == 0x203 && call->r[0] == STRUCTURE && call->r[1] == OBJECT) {
        nk3_put_word(probe->bytes + STRUCTURE - ARENA, 42);
    } else if ((entry == 0x201 || entry == 0x205) && call->r[0] == OBJECT) {
        call->r[0] = entry;
    } else {
        return NK2_UNSUPPORTED;
    }
    return NK2_OK;
}

static bool objc(Nk3Runtime *runtime, uint8_t *bytes) {
    static const Nk3Method root[] = {{1, 0x201, 0}, {2, 0x203, 4}};
    static const Nk3Method child[] = {{1, 0x205, 0}};
    static const Nk3Class classes[] = {{0x500, 0, root, 2}, {0x504, 0x500, child, 1}};
    nk3_set_objc_classes(runtime, classes, 2);
    nk3_put_word(bytes + OBJECT - ARENA, 0x504);
    nk3_put_word(bytes + STACK - ARENA, OBJECT);
    nk3_put_word(bytes + STACK - ARENA + 4, 0x504);
    Nk2GuestCall call = {{OBJECT, 1, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, OBJC, "_objc_msgSend") != NK2_OK || call.r[0] != 0x205) return false;
    call = (Nk2GuestCall){{STACK, 1, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, OBJC, "_objc_msgSendSuper2") != NK2_OK || call.r[0] != 0x201) return false;
    call = (Nk2GuestCall){{STRUCTURE, OBJECT, 2, 0}, 0};
    if (nk3_dispatch(runtime, &call, OBJC, "_objc_msgSend_stret") != NK2_OK ||
        nk2_read_le32(bytes + STRUCTURE - ARENA) != 42) return false;
    call = (Nk2GuestCall){{OBJECT, 99, 0, 0}, 0};
    return nk3_dispatch(runtime, &call, OBJC, "_objc_msgSend") == NK2_UNSUPPORTED;
}

static bool files(Nk3Runtime *runtime, uint8_t *bytes) {
    Nk2GuestCall call = {{48, 0, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, SYSTEM, "_malloc") != NK2_OK || !call.r[0]) return false;
    const uint32_t scratch = call.r[0];
    call.r[0] = 64;
    if (nk3_dispatch(runtime, &call, SYSTEM, "_malloc") != NK2_OK || !call.r[0] || scratch == call.r[0])
        return false;
    uint32_t second = call.r[0];
    call.r[0] = scratch;
    if (nk3_dispatch(runtime, &call, SYSTEM, "_free") != NK2_OK) return false;
    call.r[0] = 48;
    if (nk3_dispatch(runtime, &call, SYSTEM, "_malloc") != NK2_OK || call.r[0] != scratch) return false;
    memcpy(bytes, "runtime.fufs", sizeof "runtime.fufs");
    call = (Nk2GuestCall){{ARENA, 0, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, SYSTEM, "_open") != NK2_OK || call.r[0] == UINT32_MAX) return false;
    uint32_t fd = call.r[0];
    call = (Nk2GuestCall){{fd, 4, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, SYSTEM, "_lseek") != NK2_OK || call.r[0] != 4 || call.r[1]) return false;
    call = (Nk2GuestCall){{fd, scratch, 8, 0}, 0};
    if (nk3_dispatch(runtime, &call, SYSTEM, "_read") != NK2_OK || call.r[0] != 8 ||
        nk2_read_le32(bytes + scratch - ARENA + 4) != 1) return false;
    call = (Nk2GuestCall){{fd, 0, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, SYSTEM, "_close") != NK2_OK || call.r[0]) return false;
    memcpy(bytes, "../runtime.fufs", sizeof "../runtime.fufs");
    call.r[0] = ARENA;
    if (nk3_dispatch(runtime, &call, SYSTEM, "_open") != NK2_OK || call.r[0] != UINT32_MAX) return false;
    call.r[0] = scratch;
    if (nk3_dispatch(runtime, &call, SYSTEM, "_free") != NK2_OK ||
        nk3_dispatch(runtime, &call, SYSTEM, "_free") != NK2_GUEST_RANGE) return false;
    call.r[0] = second;
    return nk3_dispatch(runtime, &call, SYSTEM, "_free") == NK2_OK;
}

static bool strings(Nk3Runtime *runtime, uint8_t *bytes) {
    memcpy(bytes, "aabcab", 7);
    memcpy(bytes + 8, "ab", 3);
    static const struct { const char *name; uint32_t argument, result; } cases[] = {
        {"_strcmp", ARENA, 0}, {"_strchr", 'b', ARENA + 2}, {"_strrchr", 'b', ARENA + 5},
        {"_strspn", ARENA + 8, 3}, {"_strcspn", ARENA + 8, 0}, {"_strstr", ARENA + 8, ARENA + 1},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        Nk2GuestCall call = {{ARENA, cases[i].argument, 0, 0}, 0};
        if (nk3_dispatch(runtime, &call, SYSTEM, cases[i].name) != NK2_OK || call.r[0] != cases[i].result)
            return false;
    }
    Nk2GuestCall bad = {{ARENA, ARENA - 1, 0, 0}, 0};
    return nk3_dispatch(runtime, &bad, SYSTEM, "_strstr") == NK2_GUEST_RANGE;
}

static bool audio(Nk3Runtime *runtime, Probe *probe) {
    const uint32_t asbd[] = {0, 0x40e58880, 0x6c70636d, 12, 4, 1, 4, 2, 16, 0};
    for (unsigned i = 0; i < sizeof asbd / sizeof *asbd; ++i) nk3_put_word(probe->bytes + 4 * i, asbd[i]);
    uint8_t *stack = probe->bytes + STACK - ARENA;
    memset(stack, 0, 12);
    nk3_put_word(stack + 8, STRUCTURE);
    Nk2GuestCall call = {{ARENA, AUDIO_CALLBACK, 73, 0}, STACK};
    if (nk3_dispatch(runtime, &call, AUDIO, "_AudioQueueNewOutput") != NK2_OK) return false;
    probe->queue = nk2_read_le32(probe->bytes + STRUCTURE - ARENA);
    const int32_t burst = AAudioStream_getFramesPerBurst(runtime->queue.pcm.stream);
    const int32_t buffering = AAudioStream_getBufferSizeInFrames(runtime->queue.pcm.stream);
    if (burst < 1 || burst > 16384 || buffering < 1 || buffering > 32768) return false;
    const uint32_t frames = (uint32_t)(buffering > 2 * burst ? buffering : 2 * burst);
    const uint32_t capacity = frames * 4;
    call = (Nk2GuestCall){{probe->queue, capacity, STRUCTURE, 0}, 0};
    if (nk3_dispatch(runtime, &call, AUDIO, "_AudioQueueAllocateBuffer") != NK2_OK) return false;
    probe->buffer = nk2_read_le32(probe->bytes + STRUCTURE - ARENA);
    uint8_t *header = probe->bytes + probe->buffer - ARENA;
    nk3_put_word(header + 8, capacity);
    memset(probe->bytes + nk2_read_le32(header + 4) - ARENA, 0, capacity);
    call = (Nk2GuestCall){{probe->queue, probe->buffer, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, AUDIO, "_AudioQueueEnqueueBuffer") != NK2_OK) return false;
    call = (Nk2GuestCall){{probe->queue, 0, 0, 0}, 0};
    if (nk3_dispatch(runtime, &call, AUDIO, "_AudioQueueStart") != NK2_OK) return false;
    const struct timespec delay = {0, 5000000};
    for (unsigned i = 0; i < 120 && !probe->callbacks; ++i) {
        if (nk3_pump_audio(runtime) != NK2_OK) return false;
        nanosleep(&delay, NULL);
    }
    call = (Nk2GuestCall){{probe->queue, 1, 0, 0}, 0};
    if (probe->callbacks != 1 || nk3_dispatch(runtime, &call, AUDIO, "_AudioQueueStop") != NK2_OK) return false;
    call.r[0] = probe->queue;
    return nk3_dispatch(runtime, &call, AUDIO, "_AudioQueueDispose") == NK2_OK;
}

static const char *gles(void *opaque) {
    Nk3Runtime *runtime = opaque;
    static const struct { const char *name; uint32_t args[4]; } calls[] = {
        {"_glMatrixMode", {GL_MODELVIEW}}, {"_glLoadIdentity", {0}}, {"_glPushMatrix", {0}},
        {"_glTranslatex", {16384, 32768, 0}}, {"_glScalex", {65536, 65536, 65536}},
        {"_glRotatex", {0, 0, 0, 65536}}, {"_glPopMatrix", {0}},
        {"_glActiveTexture", {GL_TEXTURE0}}, {"_glClientActiveTexture", {GL_TEXTURE0}},
        {"_glBindTexture", {GL_TEXTURE_2D, 0}}, {"_glTexParameteri", {GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST}},
        {"_glTexParameterx", {GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST}}, {"_glBlendFunc", {GL_ONE, GL_ZERO}},
        {"_glAlphaFuncx", {GL_ALWAYS, 0}}, {"_glColor4x", {65536, 0, 0, 65536}}, {"_glCullFace", {GL_BACK}},
        {"_glDepthMask", {GL_TRUE}}, {"_glDepthRangex", {0, 65536}}, {"_glFrontFace", {GL_CCW}},
        {"_glHint", {GL_PERSPECTIVE_CORRECTION_HINT, GL_NICEST}}, {"_glMaterialx", {GL_FRONT_AND_BACK, GL_SHININESS, 0}},
        {"_glScissor", {0, 0, 2, 2}}, {"_glShadeModel", {GL_FLAT}},
        {"_glEnable", {GL_BLEND}}, {"_glDisable", {GL_BLEND}},
        {"_glEnableClientState", {GL_VERTEX_ARRAY}}, {"_glDisableClientState", {GL_VERTEX_ARRAY}},
    };
    for (unsigned i = 0; i < sizeof calls / sizeof *calls; ++i) {
        Nk2GuestCall call = {0};
        memcpy(call.r, calls[i].args, sizeof call.r);
        if (nk3_dispatch(runtime, &call, "OpenGLES", calls[i].name) != NK2_OK || glGetError() != GL_NO_ERROR)
            return calls[i].name;
    }
    GLfloat matrix[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, matrix);
    return !matrix[12] && !matrix[13] && matrix[15] == 1.0f ? "ok" : "failure:matrix";
}

JNIEXPORT jstring JNICALL Java_org_nitrokart2_recomp_MainActivity_probePhase3(
    JNIEnv *env, jclass owner, jstring path) {
    (void)owner;
    const char *root = (*env)->GetStringUTFChars(env, path, NULL);
    if (!root) return NULL;
    const size_t size = 0x48000;
    uint8_t *bytes = calloc(1, size);
    Probe probe = {.bytes = bytes};
    Nk3Runtime *runtime = nk3_create((Nk2GuestMemory){bytes, size, ARENA}, 0x20000, root, invoke, &probe);
    (*env)->ReleaseStringUTFChars(env, path, root);
    const char *status = "failure:create";
    if (runtime) {
        if (!objc(runtime, bytes)) status = "failure:objc";
        else if (!files(runtime, bytes)) status = "failure:files";
        else if (!strings(runtime, bytes)) status = "failure:strings";
        else if (!audio(runtime, &probe)) status = "failure:audio-callback";
        else status = nk2_probe_with_es1(runtime, gles);
        nk3_destroy(runtime);
    }
    free(bytes);
    return (*env)->NewStringUTF(env, status);
}

static bool program_probe_timer(int fd, int64_t period) {
    return fd == 0 && period >= 0;
}

JNIEXPORT jlong JNICALL Java_org_nitrokart2_recomp_MainActivity_phase3FramePeriod(
    JNIEnv *env, jclass owner, jlong current, jboolean foreground, jboolean focused, jboolean ready) {
    (void)env;
    (void)owner;
    int64_t period = current;
    if (!frame_timer_sync(0, &period, frame_period_ns(1.0 / 60, false),
                          foreground, focused, ready, program_probe_timer)) return -1;
    return period;
}

JNIEXPORT jboolean JNICALL Java_org_nitrokart2_recomp_MainActivity_phase3Touch(
    JNIEnv *env, jclass owner, jint width, jint height, jfloat x, jfloat y) {
    (void)env;
    (void)owner;
    if (width <= 0 || height <= 0 || !isfinite(x) || !isfinite(y)) return JNI_FALSE;
    DisplayRect content = display_content_rect(width, height, (DisplayInsets){0}, width, height, false);
    PresentationViewport view = display_viewport(content, width, height, height, false);
    if (!view.width || !view.height) return JNI_FALSE;
    float point[2], position[2];
    display_touch_point(view, height, width, height, height, x, y, point, position);
    return isfinite(point[0]) && isfinite(point[1]) && position[0] >= 0 && position[0] <= 1 &&
           position[1] >= 0 && position[1] <= 1 ? JNI_TRUE : JNI_FALSE;
}
