#include "fuse_startup.h"
#include "fuse_startup_input.h"
#include "fuse_phase3_internal.h"

#include <EGL/egl.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <stdlib.h>

enum { BASE = 0x1000, SELECTOR = 0x1100, RESULT = 0x1200, STACK = 0x1300, PATH = 0x1400,
       DELEGATE = 0x1800, LAUNCH_ENTRY = 0x201 };

typedef struct {
    Nk4Startup *startup;
    const char *root;
    uint8_t *arena;
    unsigned width, height;
} Launch;

static uint8_t *at(const Launch *launch, uint32_t address) { return launch->arena + address - BASE; }

static Nk2Status message(const Launch *launch, const char *name, uint32_t receiver,
                         uint32_t arg1, uint32_t arg2, uint32_t *out) {
    memcpy(at(launch, SELECTOR), name, strlen(name) + 1);
    Nk2GuestCall frame = {{receiver, SELECTOR, arg1, arg2}, STACK};
    const Nk2Status status = nk4_objc(launch->startup, "_objc_msgSend", &frame);
    if (status == NK2_OK && out) *out = frame.r[0];
    return status;
}

static bool application(const Launch *launch, uint32_t app) {
    Nk4Startup *s = launch->startup;
    uint32_t obj, screen, pool, window, view, bundle, path;
    if (message(launch, "sharedApplication", nk4_class(s, NK4_APPLICATION), 0, 0, &obj) != NK2_OK ||
        obj != app || message(launch, "delegate", app, 0, 0, &obj) != NK2_OK || obj != DELEGATE)
        return false;
    if (message(launch, "alloc", nk4_class(s, NK4_POOL), 0, 0, &pool) != NK2_OK ||
        message(launch, "init", pool, 0, 0, &obj) != NK2_OK || obj != pool) return false;
    if (message(launch, "mainScreen", nk4_class(s, NK4_SCREEN), 0, 0, &screen) != NK2_OK) return false;
    memcpy(at(launch, SELECTOR), "bounds", sizeof "bounds");
    Nk2GuestCall frame = {{RESULT, screen, SELECTOR, 0}, STACK};
    if (nk4_objc(s, "_objc_msgSend_stret", &frame) != NK2_OK) return false;
    float bounds[4];
    memcpy(bounds, at(launch, RESULT), sizeof bounds);
    if (bounds[0] || bounds[1] || bounds[2] != (float)launch->width ||
        bounds[3] != (float)launch->height) return false;
    memcpy(at(launch, STACK), at(launch, RESULT) + 8, 8);
    if (message(launch, "alloc", nk4_class(s, NK4_WINDOW), 0, 0, &window) != NK2_OK ||
        message(launch, "alloc", nk4_class(s, NK4_VIEW), 0, 0, &view) != NK2_OK ||
        message(launch, "initWithFrame:", window, 0, 0, NULL) != NK2_OK ||
        message(launch, "initWithFrame:", view, 0, 0, NULL) != NK2_OK ||
        message(launch, "makeKeyAndVisible", window, 0, 0, NULL) != NK2_UNSUPPORTED ||
        message(launch, "addSubview:", window, view, 0, NULL) != NK2_OK ||
        message(launch, "makeKeyAndVisible", window, 0, 0, NULL) != NK2_OK) return false;
    if (message(launch, "mainBundle", nk4_class(s, NK4_BUNDLE), 0, 0, &bundle) != NK2_OK ||
        message(launch, "resourcePath", bundle, 0, 0, &path) != NK2_OK) return false;
    nk3_put_word(at(launch, STACK), 4);
    if (message(launch, "getCString:maxLength:encoding:", path, PATH, 1, &obj) != NK2_OK || obj ||
        message(launch, "getCString:maxLength:encoding:", path, PATH, 512, &obj) != NK2_OK || obj != 1 ||
        strcmp((const char *)at(launch, PATH), launch->root)) return false;
    return message(launch, "drain", pool, 0, 0, NULL) == NK2_OK &&
           nk4_has_visible_window(s);
}

static Nk2Status launch_delegate(void *opaque, uint32_t entry, Nk2GuestCall *frame) {
    Launch *launch = opaque;
    if (entry != LAUNCH_ENTRY || frame->r[0] != DELEGATE || frame->r[1] != SELECTOR ||
        frame->sp != STACK) return NK2_UNSUPPORTED;
    return application(launch, frame->r[2]) ? NK2_OK : NK2_HOST_FAILURE;
}

static bool fbo_call(const Nk4Fbo *fbo, const Nk2GuestMemory *memory, const char *name,
                     uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t *out) {
    Nk2GuestCall frame = {{a, b, c, d}, 0};
    if (nk4_fbo_dispatch(fbo, memory, name, &frame) != NK2_OK || glGetError() != GL_NO_ERROR) return false;
    if (out) *out = frame.r[0];
    return true;
}

static void color_clear(uint32_t rgba) {
    glClearColor((float)(rgba >> 24) / 255, (float)((rgba >> 16) & 255) / 255,
                 (float)((rgba >> 8) & 255) / 255, (float)(rgba & 255) / 255);
    glClear(GL_COLOR_BUFFER_BIT);
}

static bool render(const Nk4Fbo *fbo, const Nk2GuestMemory *m, unsigned width, unsigned height, uint32_t rgba) {
    const uint32_t frame_slot = RESULT, render_slot = RESULT + 4, parameter = RESULT + 8;
    uint32_t shape;
    if (!fbo_call(fbo, m, "_glGenFramebuffersOES", 1, frame_slot, 0, 0, NULL) ||
        !fbo_call(fbo, m, "_glGenRenderbuffersOES", 1, render_slot, 0, 0, NULL)) return false;
    const uint32_t framebuffer = nk2_read_le32(nk2_guest_span(m, frame_slot, 4));
    const uint32_t renderbuffer = nk2_read_le32(nk2_guest_span(m, render_slot, 4));
    if (!framebuffer || !renderbuffer ||
        !fbo_call(fbo, m, "_glBindFramebufferOES", GL_FRAMEBUFFER_OES, framebuffer, 0, 0, NULL) ||
        !fbo_call(fbo, m, "_glBindRenderbufferOES", GL_RENDERBUFFER_OES, renderbuffer, 0, 0, NULL) ||
        !fbo_call(fbo, m, "_glRenderbufferStorageOES", GL_RENDERBUFFER_OES, GL_RGBA4_OES, width, height, NULL) ||
        !fbo_call(fbo, m, "_glGetRenderbufferParameterivOES", GL_RENDERBUFFER_OES,
                  GL_RENDERBUFFER_WIDTH_OES, parameter, 0, NULL) ||
        nk2_read_le32(nk2_guest_span(m, parameter, 4)) != width ||
        !fbo_call(fbo, m, "_glFramebufferRenderbufferOES", GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES,
                  GL_RENDERBUFFER_OES, renderbuffer, NULL) ||
        !fbo_call(fbo, m, "_glCheckFramebufferStatusOES", GL_FRAMEBUFFER_OES, 0, 0, 0, &shape) ||
        shape != GL_FRAMEBUFFER_COMPLETE_OES) return false;
    color_clear(rgba);
    uint8_t pixel[4] = {0};
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    if (glGetError() != GL_NO_ERROR) return false;
    for (unsigned i = 0; i < 4; ++i) {
        if (pixel[i] != (uint8_t)(rgba >> (24 - 8 * i))) return false;
    }
    return fbo_call(fbo, m, "_glBindFramebufferOES", GL_FRAMEBUFFER_OES, 0, 0, 0, NULL) &&
           fbo_call(fbo, m, "_glDeleteFramebuffersOES", 1, frame_slot, 0, 0, NULL) &&
           fbo_call(fbo, m, "_glDeleteRenderbuffersOES", 1, render_slot, 0, 0, NULL);
}

static const char *launch_window(ANativeWindow *window, const char *root, JNIEnv *env, jclass type) {
    const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 1, EGL_NONE};
    const EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL)) return "failure:egl";
    EGLConfig config;
    EGLint count = 0, native_format = 0;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    Nk3Runtime *runtime = NULL;
    Nk4Fbo *fbo = NULL;
    Launch launch = {.root = root};
    const char *status = "failure:config";
    if (!eglBindAPI(EGL_OPENGL_ES_API) || !eglChooseConfig(display, attributes, &config, 1, &count) ||
        !count || !eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &native_format)) goto finish;
    status = "failure:surface";
    if (ANativeWindow_setBuffersGeometry(window, 0, 0, native_format)) goto finish;
    surface = eglCreateWindowSurface(display, config, window, NULL);
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT ||
        !eglMakeCurrent(display, surface, surface, context)) goto finish;
    EGLint width, height;
    if (!eglQuerySurface(display, surface, EGL_WIDTH, &width) || !eglQuerySurface(display, surface, EGL_HEIGHT, &height) ||
        width <= 0 || height <= 0) goto finish;
    launch.width = (unsigned)width;
    launch.height = (unsigned)height;
    status = "failure:application";
    const size_t size = 0x24000;
    launch.arena = calloc(1, size);
    const Nk2GuestMemory memory = {launch.arena, size, BASE};
    runtime = nk3_create(memory, 0x20000, root, launch_delegate, &launch);
    if (!runtime) goto finish;
    launch.startup = nk4_startup_create(runtime, root, launch.width, launch.height);
    if (!launch.startup) goto finish;
    memcpy(at(&launch, SELECTOR), "applicationDidFinishLaunching:", sizeof "applicationDidFinishLaunching:");
    if (nk4_boot_application(launch.startup, DELEGATE, LAUNCH_ENTRY, SELECTOR, STACK) != NK2_OK) goto finish;
    status = "failure:resources";
    jmethodID resolve = (*env)->GetStaticMethodID(env, type, "resolveColor", "(Ljava/lang/String;)I");
    if (!resolve) goto finish;
    jstring resources = (*env)->NewStringUTF(env, (const char *)at(&launch, PATH));
    if (!resources) goto finish;
    const uint32_t rgba = (uint32_t)(*env)->CallStaticIntMethod(env, type, resolve, resources);
    (*env)->DeleteLocalRef(env, resources);
    if ((*env)->ExceptionCheck(env)) goto finish;
    status = "failure:fbo";
    fbo = nk4_fbo_create();
    if (!fbo || !render(fbo, &memory, launch.width, launch.height, rgba)) goto finish;
    status = "failure:present";
    color_clear(rgba);
    if (glGetError() == GL_NO_ERROR && eglSwapBuffers(display, surface))
        status = nk4_probe_input_route() ? "ok" : "failure:input-route";
finish:
    nk4_fbo_destroy(fbo);
    nk4_startup_destroy(launch.startup);
    nk3_destroy(runtime);
    free(launch.arena);
    if (eglGetCurrentContext() == context && context != EGL_NO_CONTEXT)
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
    if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
    eglReleaseThread();
    return status;
}

JNIEXPORT jstring JNICALL Java_org_nitrokart2_recomp_Phase4Window_render(
    JNIEnv *env, jclass owner, jobject surface, jstring directory) {
    ANativeWindow *window = ANativeWindow_fromSurface(env, surface);
    if (!window) return (*env)->NewStringUTF(env, "failure:native-window");
    const char *path = (*env)->GetStringUTFChars(env, directory, NULL);
    if (!path) {
        ANativeWindow_release(window);
        return NULL;
    }
    const char *status = launch_window(window, path, env, owner);
    (*env)->ReleaseStringUTFChars(env, directory, path);
    ANativeWindow_release(window);
    return (*env)->ExceptionCheck(env) ? NULL : (*env)->NewStringUTF(env, status);
}
