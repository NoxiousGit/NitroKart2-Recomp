static bool configure_lifecycle(Display *d,jclass cls) {
    JNIEnv *env=d->env;
    jmethodID begin=(*env)->GetMethodID(env,cls,"beginActivityLifecycle","(Z)Z");
    if (!begin) return false;
#ifdef NK2_PAUSE_MENU
    const jboolean qualified=JNI_TRUE;
#else
    const jboolean qualified=JNI_FALSE;
#endif
    d->lifecycle=(*env)->CallBooleanMethod(env,d->activity,begin,qualified);
    if ((*env)->ExceptionCheck(env)) return false;
    if (!d->lifecycle) return true;
    d->get_surface=(*env)->GetMethodID(env,cls,"acquirePresentationSurface","()Landroid/view/Surface;");
    d->generation_id=(*env)->GetMethodID(env,cls,"presentationGeneration","()I");
    d->finish_present=(*env)->GetMethodID(env,cls,"finishPresentation","()V");
    d->wait_surface=(*env)->GetMethodID(env,cls,"waitForActiveSurface","()Z");
    return d->get_surface && d->generation_id && d->finish_present && d->wait_surface;
}

static bool release_window(Display *d) {
    if (d->surface && !eglDestroySurface(d->display,d->surface)) return false;
    d->surface=EGL_NO_SURFACE;
    return true;
}

static bool select_window(Display *d,jobject surface) {
    JNIEnv *env=d->env;
    jint generation=(*env)->CallIntMethod(env,d->activity,d->generation_id);
    if ((*env)->ExceptionCheck(env)) return false;
    if (d->surface && d->generation==generation) return true;
    if (!release_window(d)) return false;
    ANativeWindow *window=ANativeWindow_fromSurface(env,surface);
    if (!window) return false;
    EGLint format,w=0,h=0;
    if (eglGetConfigAttrib(d->display,d->config,EGL_NATIVE_VISUAL_ID,&format) &&
        !ANativeWindow_setBuffersGeometry(window,d->modern?0:d->height,d->modern?0:d->width,format))
        d->surface=eglCreateWindowSurface(d->display,d->config,window,NULL);
    ANativeWindow_release(window);
    if (!d->surface || !eglQuerySurface(d->display,d->surface,EGL_WIDTH,&w) ||
        !eglQuerySurface(d->display,d->surface,EGL_HEIGHT,&h) ||
        (d->modern ? w<3 || h<2 : w!=d->height || h!=d->width)) return false;
    d->generation=generation;
    d->window_width=w;
    d->window_height=h;
    d->viewport_valid=false;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","activity_window=%d dimensions=%dx%d",generation,w,h);
    return true;
}

bool nk2_wait_active_surface(Nk2Display *d,unsigned frame) {
    if (!d->lifecycle || eglGetCurrentContext()!=d->context || !release_window(d)) return false;
    GLint before=0,after=0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES,&before);
    if (!before || glGetError()!=GL_NO_ERROR) return false;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","activity_suspended=%u guest_fbo=%d",frame,before);
    jboolean active=(*d->env)->CallBooleanMethod(d->env,d->activity,d->wait_surface);
    if (!active || (*d->env)->ExceptionCheck(d->env) || eglGetCurrentContext()!=d->context) return false;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES,&after);
    return before==after && glGetError()==GL_NO_ERROR;
}
