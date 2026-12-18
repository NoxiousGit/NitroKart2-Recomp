// Diagnostic on three real race frames. The original presentation is restored before swap.
typedef struct {
    EGLImageKHR image;
    PFNEGLDESTROYIMAGEKHRPROC destroy;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC target;
} PresentationComparison;

static void export_color_image(Display *d,PresentationComparison *trial) {
    const char *extensions=eglQueryString(d->display,EGL_EXTENSIONS);
    if (!extensions || !strstr(extensions,"EGL_KHR_gl_renderbuffer_image")) return;
    PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVOESPROC attachment=
        (PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVOESPROC)eglGetProcAddress("glGetFramebufferAttachmentParameterivOES");
    PFNEGLCREATEIMAGEKHRPROC create=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    trial->destroy=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    trial->target=(PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!attachment || !create || !trial->destroy || !trial->target) return;
    GLint type=0, name=0;
    attachment(GL_FRAMEBUFFER_OES,GL_COLOR_ATTACHMENT0_OES,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE_OES,&type);
    if (glGetError()!=GL_NO_ERROR || type!=GL_RENDERBUFFER_OES) return;
    attachment(GL_FRAMEBUFFER_OES,GL_COLOR_ATTACHMENT0_OES,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME_OES,&name);
    if (glGetError()!=GL_NO_ERROR || !name) return;
    const EGLint attrs[]={EGL_IMAGE_PRESERVED_KHR,EGL_TRUE,EGL_NONE};
    glFinish();
    trial->image=create(d->display,d->context,EGL_GL_RENDERBUFFER_KHR,(EGLClientBuffer)(uintptr_t)name,attrs);
}

static void release_color_image(Display *d,PresentationComparison *trial) {
    if (trial->image) trial->destroy(d->display,trial->image);
}

static void compare_window_pixels(Display *d,PresentationComparison *trial,unsigned frame,unsigned relative) {
    EGLint w=0,h=0;
    const char *status="export";
    GLuint texture=0;
    uint32_t *reference=NULL,*comparison=NULL;
    size_t count=0, differences=0, nonuniform=0;
    uint32_t fingerprint=2166136261u;
    if (!trial->image) goto done;
    status="dimensions";
    if (!eglQuerySurface(d->display,d->surface,EGL_WIDTH,&w) ||
        !eglQuerySurface(d->display,d->surface,EGL_HEIGHT,&h) || w<1 || h<1 ||
        (uint64_t)w*h>SIZE_MAX/sizeof *reference) goto done;
    count=(size_t)w*h;
    reference=malloc(count*sizeof *reference);
    comparison=malloc(count*sizeof *comparison);
    status="allocation";
    if (!reference || !comparison) goto done;
    glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,reference);
    status="reference";
    if (glGetError()!=GL_NO_ERROR) goto done;
    glGenTextures(1,&texture);
    status="import";
    if (!texture) goto done;
    glBindTexture(GL_TEXTURE_2D,texture);
    trial->target(GL_TEXTURE_2D,trial->image);
    if (glGetError()!=GL_NO_ERROR) goto done;
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,comparison);
    status="read";
    if (glGetError()!=GL_NO_ERROR) goto done;
    for (size_t i=0;i<count;i++) {
        fingerprint=(fingerprint^reference[i])*16777619u;
        nonuniform+=reference[i]!=reference[0];
        differences+=reference[i]!=comparison[i];
    }
    status=nonuniform && !differences ? "match" : "different";
done:
    if (texture) {
        glFinish();
        glBindTexture(GL_TEXTURE_2D,0);
        glDeleteTextures(1,&texture);
        glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    }
    free(comparison);
    free(reference);
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "presentation_compare=%u relative=%u status=%s window=%dx%d pixels=%zu nonuniform=%zu differences=%zu fingerprint=%08x",
        frame,relative,status,w,h,count,nonuniform,differences,fingerprint);
}
