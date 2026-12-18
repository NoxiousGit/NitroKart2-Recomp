#include <EGL/egl.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <android/log.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "pvrtc_atc_cache.h"

typedef struct {
    const char *name;
    GLenum format;
    unsigned block_bytes;
    uint8_t base[16], mip[16];
    uint8_t base_color, mip_color, alpha;
} ProbeFormat;

static const ProbeFormat formats[] = {
    {"ATC_RGB", 0x8c92, 8, {0xff,0x7f,0xff,0xff}, {0}, 255,0,255},
    {"ATC_RGBA_EXPLICIT", 0x8c93, 16, {0x88,0x88,0x88,0x88,0x88,0x88,0x88,0x88,0xff,0x7f,0xff,0xff},
                                     {0x88,0x88,0x88,0x88,0x88,0x88,0x88,0x88}, 255,0,136},
    {"ATC_RGBA_INTERPOLATED", 0x87ee, 16, {128,128,0,0,0,0,0,0,0xff,0x7f,0xff,0xff},
                                         {128,128}, 255,0,128},
    {"ETC1_RGB", 0x8d64, 8, {0x88,0x88,0x88}, {0}, 138,2,255},
    {"ETC2_RGB", 0x9274, 8, {0x88,0x88,0x88}, {0}, 138,2,255},
    {"ETC2_RGBA", 0x9278, 16, {128,0,0,0,0,0,0,0,0x88,0x88,0x88}, {128}, 138,2,128},
    {"ASTC_RGBA_4x4", 0x93b0, 16, {0xfc,0xfd,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0x80,0x80},
                                  {0xfc,0xfd,0xff,0xff,0xff,0xff,0xff,0xff,0,0,0,0,0,0,0x80,0x80}, 255,0,128},
    {"RGBA8", GL_RGBA, 0, {255,255,255,128}, {0,0,0,128}, 255,0,128},
};

static unsigned upload_level(const ProbeFormat *format, unsigned level) {
    unsigned side = 8 >> level;
    unsigned texels = side * side;
    uint8_t bytes[8 * 8 * 4];
    const uint8_t *sample = level ? format->mip : format->base;
    if (format->block_bytes) {
        unsigned blocks = side == 8 ? 4 : 1;
        for (unsigned i = 0; i < blocks; ++i) memcpy(bytes + i * format->block_bytes, sample, format->block_bytes);
        glCompressedTexImage2D(GL_TEXTURE_2D, level, format->format, side, side, 0,
                               blocks * format->block_bytes, bytes);
    } else {
        for (unsigned i = 0; i < texels; ++i) memcpy(bytes + i * 4, sample, 4);
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, side, side, 0, GL_RGBA, GL_UNSIGNED_BYTE, bytes);
    }
    return glGetError();
}

static unsigned draw_sample(unsigned side, uint8_t pixel[4]) {
    glViewport(0, 0, side, side);
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    return glGetError();
}

static bool color_matches(const uint8_t pixel[4], uint8_t gray, uint8_t alpha) {
    return abs(pixel[0] - gray) <= 2 && abs(pixel[1] - gray) <= 2 && abs(pixel[2] - gray) <= 2 &&
           abs(pixel[3] - alpha) <= 1;
}

// This is called only when the game's EGL context is first bound, before its drawable exists.
unsigned nk2_probe_gpu_formats(void) {
    PFNGLGENFRAMEBUFFERSOESPROC gen = (PFNGLGENFRAMEBUFFERSOESPROC)eglGetProcAddress("glGenFramebuffersOES");
    PFNGLBINDFRAMEBUFFEROESPROC bind = (PFNGLBINDFRAMEBUFFEROESPROC)eglGetProcAddress("glBindFramebufferOES");
    PFNGLFRAMEBUFFERTEXTURE2DOESPROC attach = (PFNGLFRAMEBUFFERTEXTURE2DOESPROC)eglGetProcAddress("glFramebufferTexture2DOES");
    PFNGLCHECKFRAMEBUFFERSTATUSOESPROC check = (PFNGLCHECKFRAMEBUFFERSTATUSOESPROC)eglGetProcAddress("glCheckFramebufferStatusOES");
    PFNGLDELETEFRAMEBUFFERSOESPROC destroy = (PFNGLDELETEFRAMEBUFFERSOESPROC)eglGetProcAddress("glDeleteFramebuffersOES");
    if (!gen || !bind || !attach || !check || !destroy) {
        __android_log_print(ANDROID_LOG_WARN, "NK2Manager", "gpu_probe_fbo_unavailable");
        return 0;
    }
    unsigned qualified=0;
    GLint viewport[4];
    glGetIntegerv(GL_VIEWPORT, viewport);
    __android_log_print(ANDROID_LOG_INFO, "NK2Manager", "gpu_probe_version=%s renderer=%s",
                        (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER));
    GLuint target = 0, fbo = 0;
    glGenTextures(1, &target);
    glBindTexture(GL_TEXTURE_2D, target);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 8, 8, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    gen(1, &fbo);
    bind(GL_FRAMEBUFFER_OES, fbo);
    attach(GL_FRAMEBUFFER_OES, GL_COLOR_ATTACHMENT0_OES, GL_TEXTURE_2D, target, 0);
    GLenum status = check(GL_FRAMEBUFFER_OES), setup_error = glGetError();
    if (setup_error != GL_NO_ERROR || status != GL_FRAMEBUFFER_COMPLETE_OES) {
        __android_log_print(ANDROID_LOG_WARN, "NK2Manager", "gpu_probe_fbo=%x error=%x", status, setup_error);
    } else {
        static const GLshort positions[] = {-1,-1,1,-1,-1,1,1,1};
        static const GLshort uv[] = {0,0,1,0,0,1,1,1};
        glClearColor(1, 0, 1, 1);
        glDisable(GL_DITHER);
        glEnable(GL_TEXTURE_2D);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(2, GL_SHORT, 0, positions);
        glTexCoordPointer(2, GL_SHORT, 0, uv);
        for (unsigned i = 0; i < sizeof formats / sizeof formats[0]; ++i) {
            const ProbeFormat *format = &formats[i];
            GLuint texture = 0;
            glGenTextures(1, &texture);
            glBindTexture(GL_TEXTURE_2D, texture);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            GLenum level_error[4];
            for (unsigned level = 0; level < 4; ++level) level_error[level] = upload_level(format, level);
            uint8_t base[4] = {0}, mip[4] = {0};
            GLenum draw_error = 0, mip_error = 0;
            bool uploaded = !(level_error[0] || level_error[1] || level_error[2] || level_error[3]);
            if (uploaded) {
                draw_error = draw_sample(8, base);
                mip_error = draw_sample(1, mip);
            }
            bool passed = uploaded && !draw_error && !mip_error && color_matches(base, format->base_color, format->alpha) &&
                          color_matches(mip, format->mip_color, format->alpha);
            if (passed && format->format==0x8c92) qualified|=NK2_ATC_RGB_PASSED;
            if (passed && format->format==0x87ee) qualified|=NK2_ATC_RGBA_PASSED;
            if (passed && format->format==0x8c93) qualified|=NK2_ATC_EXPLICIT_PASSED;
            if (passed && format->format==0x8d64) qualified|=NK2_ETC1_PASSED;
            __android_log_print(ANDROID_LOG_INFO, "NK2Manager",
                "gpu_probe=%s passed=%d uploads=%x,%x,%x,%x draw=%x,%x base=%u,%u,%u,%u mip=%u,%u,%u,%u",
                format->name, passed, level_error[0], level_error[1], level_error[2], level_error[3], draw_error, mip_error,
                base[0],base[1],base[2],base[3],mip[0],mip[1],mip[2],mip[3]);
            glDeleteTextures(1, &texture);
        }
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(4, GL_FLOAT, 0, NULL);
        glTexCoordPointer(4, GL_FLOAT, 0, NULL);
        glEnable(GL_DITHER);
        glDisable(GL_TEXTURE_2D);
        glClearColor(0, 0, 0, 0);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    bind(GL_FRAMEBUFFER_OES, 0);
    destroy(1, &fbo);
    glDeleteTextures(1, &target);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    GLenum final_error = glGetError();
    if (final_error) __android_log_print(ANDROID_LOG_WARN, "NK2Manager", "gpu_probe_cleanup_error=%x", final_error);
    return final_error ? 0 : qualified;
}
