#include "fuse_startup.h"
#include "fuse_phase3_internal.h"

#include <EGL/egl.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <stdlib.h>
#ifdef NK2_DEPTH24_DIAGNOSTIC
#include <android/log.h>
#endif

struct Nk4Fbo {
    EGLContext owner;
    PFNGLGENFRAMEBUFFERSOESPROC gen_framebuffers;
    PFNGLDELETEFRAMEBUFFERSOESPROC delete_framebuffers;
    PFNGLGENRENDERBUFFERSOESPROC gen_renderbuffers;
    PFNGLDELETERENDERBUFFERSOESPROC delete_renderbuffers;
    PFNGLBINDFRAMEBUFFEROESPROC bind_framebuffer;
    PFNGLBINDRENDERBUFFEROESPROC bind_renderbuffer;
    PFNGLRENDERBUFFERSTORAGEOESPROC storage;
    PFNGLFRAMEBUFFERRENDERBUFFEROESPROC attach;
    PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVOESPROC attachment;
    PFNGLGETRENDERBUFFERPARAMETERIVOESPROC parameter;
    PFNGLCHECKFRAMEBUFFERSTATUSOESPROC status;
};

static bool enabled(void) {
    const char *list = (const char *)glGetString(GL_EXTENSIONS);
    const char feature[] = "GL_OES_framebuffer_object";
    if (!list) return false;
    for (const char *found = list; (found = strstr(found, feature)); found += sizeof feature - 1) {
        if ((found == list || found[-1] == ' ') &&
            (found[sizeof feature - 1] == ' ' || found[sizeof feature - 1] == '\0')) return true;
    }
    return false;
}

Nk4Fbo *nk4_fbo_create(void) {
    EGLContext owner = eglGetCurrentContext();
    if (owner == EGL_NO_CONTEXT || !enabled()) return NULL;
    Nk4Fbo *fbo = malloc(sizeof *fbo);
    if (!fbo) return NULL;
    fbo->owner = owner;
#define LOAD(field, type, function) \
    fbo->field = (type)eglGetProcAddress(#function); \
    if (!fbo->field) { free(fbo); return NULL; }
    LOAD(gen_framebuffers, PFNGLGENFRAMEBUFFERSOESPROC, glGenFramebuffersOES);
    LOAD(delete_framebuffers, PFNGLDELETEFRAMEBUFFERSOESPROC, glDeleteFramebuffersOES);
    LOAD(gen_renderbuffers, PFNGLGENRENDERBUFFERSOESPROC, glGenRenderbuffersOES);
    LOAD(delete_renderbuffers, PFNGLDELETERENDERBUFFERSOESPROC, glDeleteRenderbuffersOES);
    LOAD(bind_framebuffer, PFNGLBINDFRAMEBUFFEROESPROC, glBindFramebufferOES);
    LOAD(bind_renderbuffer, PFNGLBINDRENDERBUFFEROESPROC, glBindRenderbufferOES);
    LOAD(storage, PFNGLRENDERBUFFERSTORAGEOESPROC, glRenderbufferStorageOES);
    LOAD(attach, PFNGLFRAMEBUFFERRENDERBUFFEROESPROC, glFramebufferRenderbufferOES);
    LOAD(attachment, PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVOESPROC, glGetFramebufferAttachmentParameterivOES);
    LOAD(parameter, PFNGLGETRENDERBUFFERPARAMETERIVOESPROC, glGetRenderbufferParameterivOES);
    LOAD(status, PFNGLCHECKFRAMEBUFFERSTATUSOESPROC, glCheckFramebufferStatusOES);
#undef LOAD
    return fbo;
}

void nk4_fbo_destroy(Nk4Fbo *fbo) { free(fbo); }

bool nk4_fbo_resize_drawable(const Nk4Fbo *fbo, GLsizei old_width, GLsizei old_height,
                             GLsizei width, GLsizei height) {
    if (!fbo || fbo->owner!=eglGetCurrentContext()) return false;
    const GLenum slots[]={GL_COLOR_ATTACHMENT0_OES,GL_DEPTH_ATTACHMENT_OES};
    GLint objects[2]={0}, formats[2]={0}, saved=0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING_OES,&saved);
    bool ok=true;
    for (unsigned i=0;i<2;++i) {
        GLint type=0,w=0,h=0;
        fbo->attachment(GL_FRAMEBUFFER_OES,slots[i],GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE_OES,&type);
        if (type!=GL_RENDERBUFFER_OES) { ok=false; break; }
        fbo->attachment(GL_FRAMEBUFFER_OES,slots[i],GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME_OES,&objects[i]);
        fbo->bind_renderbuffer(GL_RENDERBUFFER_OES,objects[i]);
        fbo->parameter(GL_RENDERBUFFER_OES,GL_RENDERBUFFER_INTERNAL_FORMAT_OES,&formats[i]);
        fbo->parameter(GL_RENDERBUFFER_OES,GL_RENDERBUFFER_WIDTH_OES,&w);
        fbo->parameter(GL_RENDERBUFFER_OES,GL_RENDERBUFFER_HEIGHT_OES,&h);
        if (!objects[i] || !formats[i] || w!=old_width || h!=old_height) { ok=false; break; }
    }
    if (ok && glGetError()==GL_NO_ERROR) {
        for (unsigned i=0;i<2;++i) {
            fbo->bind_renderbuffer(GL_RENDERBUFFER_OES,objects[i]);
            fbo->storage(GL_RENDERBUFFER_OES,formats[i],width,height);
        }
        ok=glGetError()==GL_NO_ERROR && fbo->status(GL_FRAMEBUFFER_OES)==GL_FRAMEBUFFER_COMPLETE_OES;
        if (!ok) for (unsigned i=0;i<2;++i) {
            fbo->bind_renderbuffer(GL_RENDERBUFFER_OES,objects[i]);
            fbo->storage(GL_RENDERBUFFER_OES,formats[i],old_width,old_height);
        }
    }
    fbo->bind_renderbuffer(GL_RENDERBUFFER_OES,saved);
    return glGetError()==GL_NO_ERROR && ok;
}

bool nk4_fbo_drawable_storage(const Nk4Fbo *fbo, unsigned width, unsigned height) {
    if (!fbo || fbo->owner != eglGetCurrentContext() ||
        !width || !height || width > INT32_MAX || height > INT32_MAX) return false;
    GLint renderbuffer = 0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING_OES, &renderbuffer);
    if (glGetError() != GL_NO_ERROR || !renderbuffer) return false;
    fbo->storage(GL_RENDERBUFFER_OES, GL_RGBA8_OES, (GLsizei)width, (GLsizei)height);
    return glGetError() == GL_NO_ERROR;
}

static Nk2Status names(const Nk4Fbo *fbo, const Nk2GuestMemory *memory, const uint32_t *r,
                       bool generate, bool renderbuffer) {
    if (r[0] > INT32_MAX) return NK2_UNSUPPORTED;
    if (!r[0]) return NK2_OK;
    const size_t size = (size_t)r[0] * sizeof(GLuint);
    uint8_t *guest = nk2_guest_span(memory, r[1], size);
    if (!guest) return NK2_GUEST_RANGE;
    GLuint *objects = calloc(r[0], sizeof *objects);
    if (!objects) return NK2_HOST_FAILURE;
    if (generate) {
        if (renderbuffer) fbo->gen_renderbuffers((GLsizei)r[0], objects);
        else fbo->gen_framebuffers((GLsizei)r[0], objects);
        for (uint32_t i = 0; i < r[0]; ++i) nk3_put_word(guest + 4u * i, objects[i]);
    } else {
        for (uint32_t i = 0; i < r[0]; ++i) objects[i] = nk2_read_le32(guest + 4u * i);
        if (renderbuffer) fbo->delete_renderbuffers((GLsizei)r[0], objects);
        else fbo->delete_framebuffers((GLsizei)r[0], objects);
    }
    free(objects);
    return NK2_OK;
}

Nk2Status nk4_fbo_dispatch(const Nk4Fbo *fbo, const Nk2GuestMemory *memory,
                          const char *symbol, Nk2GuestCall *frame) {
    if (!fbo || fbo->owner != eglGetCurrentContext()) return NK2_UNSUPPORTED;
    if (!symbol || !frame) return NK2_UNSUPPORTED;
    uint32_t *r = frame->r;
    if (!strcmp(symbol, "_glGenFramebuffersOES")) return names(fbo, memory, r, true, false);
    if (!strcmp(symbol, "_glDeleteFramebuffersOES")) return names(fbo, memory, r, false, false);
    if (!strcmp(symbol, "_glGenRenderbuffersOES")) return names(fbo, memory, r, true, true);
    if (!strcmp(symbol, "_glDeleteRenderbuffersOES")) return names(fbo, memory, r, false, true);
    if (!strcmp(symbol, "_glBindFramebufferOES")) fbo->bind_framebuffer(r[0], r[1]);
    else if (!strcmp(symbol, "_glBindRenderbufferOES")) fbo->bind_renderbuffer(r[0], r[1]);
    else if (!strcmp(symbol, "_glRenderbufferStorageOES")) {
#ifdef NK2_DEPTH24_DIAGNOSTIC
        if (r[1]==GL_DEPTH_COMPONENT16_OES) {
            fbo->storage(r[0],GL_DEPTH_COMPONENT24_OES,(GLsizei)r[2],(GLsizei)r[3]);
            GLenum error=glGetError();
            GLint actual=0;
            if (error==GL_NO_ERROR) fbo->parameter(r[0],GL_RENDERBUFFER_INTERNAL_FORMAT_OES,&actual);
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","depth_probe requested=24 actual=%x error=%x",actual,error);
            if (error==GL_NO_ERROR && actual==GL_DEPTH_COMPONENT24_OES) return NK2_OK;
        }
#endif
        fbo->storage(r[0], r[1], (GLsizei)r[2], (GLsizei)r[3]);
    }
    else if (!strcmp(symbol, "_glFramebufferRenderbufferOES")) fbo->attach(r[0], r[1], r[2], r[3]);
    else if (!strcmp(symbol, "_glCheckFramebufferStatusOES")) r[0] = fbo->status(r[0]);
    else if (!strcmp(symbol, "_glGetRenderbufferParameterivOES")) {
        uint8_t *guest = nk2_guest_span(memory, r[2], 4);
        if (!guest) return NK2_GUEST_RANGE;
        GLint value = (GLint)nk2_read_le32(guest);
        fbo->parameter(r[0], r[1], &value);
        nk3_put_word(guest, (uint32_t)value);
    } else {
        return NK2_UNKNOWN_IMPORT;
    }
    return NK2_OK;
}
