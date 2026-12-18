#include "application_state.h"
#include "index_buffer_trial.h"
#include "fuse_startup.h"
#include "pvrtc_atc_cache.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int nk2_display_aot(ApplicationState *state);
unsigned nk2_probe_gpu_formats(void);
bool nk4_fbo_resize_drawable(const Nk4Fbo *fbo, GLsizei old_width, GLsizei old_height,
                             GLsizei width, GLsizei height);

typedef struct Nk2Display {
    JNIEnv *env;
    jbyteArray pixels;
    uint32_t *readback;
    bool diagnostics, observe_race, race_pilot;
    bool probe_gpu_formats, periodic_frame_evidence;
    Nk2AtcCache *atc;
    unsigned atc_formats;
#ifdef NK2_HD
    Nk2AtcCache *hd_standard, *hd_personal;
#endif
#ifdef NK2_RASTER_HD
    Nk2AtcCache *hd_ui;
#endif
#ifdef NK2_RASTER_3
    Nk2AtcCache *hd_terrain, *hd_models, *hd_hud, *hd_results;
#endif
    bool modern;
    unsigned requested_hz;
    bool profile_presentation, profile_race_phases, compare_image, evidence_images;
    bool fast_presentation, tried_fast_presentation, presenter_initialized;
    EGLImageKHR presentation_image;
    PFNEGLDESTROYIMAGEKHRPROC destroy_presentation_image;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC import_presentation_image;
    PFNEGLCREATESYNCKHRPROC create_fence;
    PFNEGLDESTROYSYNCKHRPROC destroy_fence;
    PFNEGLWAITSYNCKHRPROC wait_fence;
    PFNEGLCLIENTWAITSYNCKHRPROC wait_fence_client;
    GLuint presentation_texture;
    uint64_t presentation_ns[6];
    unsigned measured_frames;
    EGLint window_width, window_height;
    jint viewport[4];
    bool viewport_valid, viewport_has_bars;
    jmethodID presentation_rect;
    jobject activity;
    jmethodID poll, capture, acceleration, multiplayer_status;
#ifdef NK2_GRAPHICS_OPTIONS
    jmethodID graphics_values, graphics_language, graphics_change, graphics_apply_extent;
#endif
    bool touch_latency;
#ifdef NK2_PLAY_AUDIO
    jmethodID capture_audio, media_focus;
#endif
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    EGLConfig config;
    EGLContext presenter;
#ifdef NK2_ACTIVITY_LIFECYCLE
    bool lifecycle;
    EGLSurface pbuffer;
    jint generation;
    jmethodID get_surface, generation_id, finish_present, wait_surface;
#endif
    EGLint width, height;
    EGLint drawable_height, wide_requested;
    int raster_scale;
    jmethodID hud_cutout;
    Nk4Fbo *fbo;
    uint32_t view, layer, screen, sensor, delegate, context_object, thread, number, dictionary;
    bool drawable_configured, opaque, multitouch, attached;
    double sensor_interval;
    uint32_t framebuffer_status, clear_mask;
} Display;

int64_t nk2_poll_touch(Nk2Display *d) {
    jlong event=(*d->env)->CallLongMethod(d->env,d->activity,d->poll);
    return (*d->env)->ExceptionCheck(d->env) ? -1 : event;
}

bool nk2_touch_latency(Nk2Display *d) { return d->touch_latency; }

bool nk2_multiplayer_status(Nk2Display *d) {
    (*d->env)->CallVoidMethod(d->env,d->activity,d->multiplayer_status);
    return !(*d->env)->ExceptionCheck(d->env);
}

#ifdef NK2_GRAPHICS_OPTIONS
unsigned nk2_graphics_settings(Nk2Display *d) {
    return (unsigned)(*d->env)->CallIntMethod(d->env,d->activity,d->graphics_values);
}

unsigned nk2_graphics_language(Nk2Display *d) {
    return (unsigned)(*d->env)->CallIntMethod(d->env,d->activity,d->graphics_language);
}

void nk2_change_graphics_setting(Nk2Display *d, bool rate, bool from_race) {
    jint values=(*d->env)->CallIntMethod(d->env,d->activity,d->graphics_change,(jboolean)rate,(jboolean)from_race);
    if (!(*d->env)->ExceptionCheck(d->env) && rate) d->requested_hz=(values&2) ? 120 : 60;
}

void nk2_apply_graphics_extent(Nk2Display *d) {
    (*d->env)->CallVoidMethod(d->env,d->activity,d->graphics_apply_extent);
}
#endif

bool nk2_frame_diagnostics(Nk2Display *d) {
    return d->diagnostics;
}

bool nk2_presentation_profile(Nk2Display *d) { return d->profile_presentation; }
bool nk2_race_phase_profile(Nk2Display *d) { return d->profile_race_phases; }

bool nk2_periodic_frame_evidence(Nk2Display *d) { return d->periodic_frame_evidence; }

bool nk2_texture_profile(Nk2Display *d) { return d->probe_gpu_formats; }
int nk2_raster_scale(Nk2Display *d) { return d->raster_scale; }
#ifdef NK2_RASTER_HD
bool nk2_display_submit_sprite(Nk2Display *d,uint32_t width,uint32_t height,uint32_t type,const void *pixels,
                               bool base_only) {
    Nk2AtcCache *tables[]={d->hd_ui,
#ifdef NK2_RASTER_3
                          d->hd_hud,d->hd_results,
#endif
    };
    return nk2_hd_submit_sprite(tables,sizeof tables/sizeof *tables,width,height,type,pixels,base_only);
}
#endif

Nk2AtcResult nk2_display_submit_atc(Nk2Display *d,const uint32_t words[8],const void *pixels,
                                   Nk2TextureFallback fallback,void *owner) {
#ifdef NK2_HD
    if (d->hd_standard || d->hd_personal) {
        if (!words[1] && !nk2_atc_flush(d->atc,fallback,owner)) return NK2_ATC_ERROR;
        Nk2AtcResult hd=nk2_atc_submit(d->hd_standard,d->atc_formats,words,pixels,fallback,owner);
        if (hd!=NK2_ATC_BYPASS) return hd;
        hd=nk2_atc_submit(d->hd_personal,d->atc_formats,words,pixels,fallback,owner);
        if (hd!=NK2_ATC_BYPASS) return hd;
#ifdef NK2_RASTER_3
        hd=nk2_atc_submit(d->hd_terrain,d->atc_formats,words,pixels,fallback,owner);
        if (hd!=NK2_ATC_BYPASS) return hd;
        hd=nk2_atc_submit(d->hd_models,d->atc_formats,words,pixels,fallback,owner);
        if (hd!=NK2_ATC_BYPASS) return hd;
#endif
    }
#endif
    return nk2_atc_submit(d->atc,d->atc_formats,words,pixels,fallback,owner);
}

bool nk2_display_flush_atc(Nk2Display *d,Nk2TextureFallback fallback,void *owner) {
#ifdef NK2_HD
    if (!nk2_atc_flush(d->hd_standard,fallback,owner) || !nk2_atc_flush(d->hd_personal,fallback,owner))
        return false;
#ifdef NK2_RASTER_3
    if (!nk2_atc_flush(d->hd_terrain,fallback,owner) || !nk2_atc_flush(d->hd_models,fallback,owner)) return false;
#endif
#endif
    return nk2_atc_flush(d->atc,fallback,owner);
}

unsigned nk2_presentation_hz(Nk2Display *d) { return d->requested_hz; }

int nk2_drawable_height(Nk2Display *d) { return d->drawable_height; }

#ifdef NK2_HUD_25
void nk2_release_menu_texture_pages(Nk2Display *d) {
    size_t bytes=nk2_hd_release_payload_pages(d->hd_ui);
    if (bytes)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","hd_menu_payload_advised=%zu",bytes);
}

void nk2_hud_cutout_sides(Nk2Display *d,int *left,int *right) {
    jint insets=d->hud_cutout ? (*d->env)->CallIntMethod(d->env,d->activity,d->hud_cutout) : 0;
    unsigned l=(uint32_t)insets>>16, r=(uint32_t)insets&0xffff;
    *left=l<(unsigned)d->drawable_height/4 ? (int)l : 0;
    *right=r<(unsigned)d->drawable_height/4 ? (int)r : 0;
}
#endif

int nk2_hud_cutout_inset(Nk2Display *d) {
#ifdef NK2_HUD_25
    int left,right;
    nk2_hud_cutout_sides(d,&left,&right);
    return left>right ? left : right;
#else
    if (!d->hud_cutout) return 0;
    jint inset=(*d->env)->CallIntMethod(d->env,d->activity,d->hud_cutout);
    return inset>0 && inset<d->drawable_height/4 ? inset : 0;
#endif
}

static int legacy_drawable_origin(const Nk2Display *d) {
    return (d->drawable_height-d->height)/2;
}

bool nk2_observe_race(Nk2Display *d) {
    return d->observe_race;
}

bool nk2_race_pilot(Nk2Display *d) {
    return d->race_pilot;
}

unsigned nk2_index_buffer_mode(Nk2Display *d) {
#ifdef NK2_INTERACTIVE
    jclass cls=(*d->env)->GetObjectClass(d->env,d->activity);
    jmethodID option=(*d->env)->GetMethodID(d->env,cls,"indexBufferTrial","()I");
    jint requested=option ? (*d->env)->CallIntMethod(d->env,d->activity,option) : -1;
#ifdef NK2_COMPACT_VERTICES
    if (requested==-1) return NK2_INDEX_QUALIFIED;
#endif
    return requested==1 || requested==2 ? (unsigned)requested : 0;
#else
    (void)d;
    return 0;
#endif
}

static uint64_t display_clock(void);

#if defined(NK2_FAULT_TRACE) || defined(NK2_TUNNEL_WITNESS)
int nk2_fault_trace_option(Nk2Display *d,const char *name) {
    JNIEnv *env=d->env;
    jclass cls=(*env)->GetObjectClass(env,d->activity);
    jmethodID option=(*env)->GetMethodID(env,cls,name,"()I");
    int value=option ? (*env)->CallIntMethod(env,d->activity,option) : 0;
    (*env)->DeleteLocalRef(env,cls);
    return value;
}
#endif

#ifdef NK2_FAULT_TRACE
bool nk2_save_fault_frame(Nk2Display *d,unsigned frame,unsigned skip) {
    JNIEnv *env=d->env;
    jclass cls=(*env)->GetObjectClass(env,d->activity);
    jmethodID save=(*env)->GetMethodID(env,cls,"captureFaultFrame","([BIII)V");
    size_t bytes=(size_t)d->width*d->drawable_height*4;
    uint8_t *rgba=malloc(bytes);
    jbyteArray pixels=save && rgba ? (*env)->NewByteArray(env,(jsize)bytes) : NULL;
    if (pixels) {
        glReadPixels(0,0,d->width,d->drawable_height,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
        (*env)->SetByteArrayRegion(env,pixels,0,(jsize)bytes,(const jbyte *)rgba);
        if (!(*env)->ExceptionCheck(env))
            (*env)->CallVoidMethod(env,d->activity,save,pixels,(jint)d->drawable_height,(jint)frame,(jint)skip);
        (*env)->DeleteLocalRef(env,pixels);
    }
    free(rgba);
    (*env)->DeleteLocalRef(env,cls);
    return pixels && !(*env)->ExceptionCheck(env);
}
#endif

#if defined(NK2_FAULT_TRACE) || defined(NK2_TUNNEL_WITNESS)
bool nk2_save_fault_draw(Nk2Display *d,const void *data,size_t length,unsigned frame,unsigned ordinal) {
    JNIEnv *env=d->env;
    jclass cls=(*env)->GetObjectClass(env,d->activity);
    jmethodID save=(*env)->GetMethodID(env,cls,"captureFaultDraw","([BII)V");
    jbyteArray bytes=save ? (*env)->NewByteArray(env,(jsize)length) : NULL;
    if (bytes) {
        (*env)->SetByteArrayRegion(env,bytes,0,(jsize)length,data);
        if (!(*env)->ExceptionCheck(env))
            (*env)->CallVoidMethod(env,d->activity,save,bytes,(jint)frame,(jint)ordinal);
        (*env)->DeleteLocalRef(env,bytes);
    }
    (*env)->DeleteLocalRef(env,cls);
    return bytes && !(*env)->ExceptionCheck(env);
}
#endif

bool nk2_save_menu(Nk2Display *d, uint32_t entry) {
    if (!d->evidence_images) {
        if (d->profile_presentation)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","evidence_png=%d saved=0",(int32_t)entry);
        return true;
    }
    if (!d->readback) return false;
#if defined(NK2_RASTER_HD)
    if (d->raster_scale>1) {
        JNIEnv *env=d->env;
        jclass cls=(*env)->GetObjectClass(env,d->activity);
        jmethodID capture=(*env)->GetMethodID(env,cls,"captureHdMenu","([BIII)V");
        const int width=d->width*d->raster_scale, height=d->height*d->raster_scale;
        size_t offset=(size_t)legacy_drawable_origin(d)*d->raster_scale*width;
        jbyteArray pixels=capture ? (*env)->NewByteArray(env,width*height*4) : NULL;
        if (pixels) {
            (*env)->SetByteArrayRegion(env,pixels,0,width*height*4,(const jbyte *)(d->readback+offset));
            if (!(*env)->ExceptionCheck(env))
                (*env)->CallVoidMethod(env,d->activity,capture,pixels,width,height,(jint)entry);
            (*env)->DeleteLocalRef(env,pixels);
        }
        (*env)->DeleteLocalRef(env,cls);
        return pixels && !(*env)->ExceptionCheck(env);
    }
#endif
    uint64_t started=d->profile_presentation ? display_clock() : 0;
    size_t offset=(size_t)legacy_drawable_origin(d)*d->width;
    (*d->env)->SetByteArrayRegion(d->env,d->pixels,0,d->width*d->height*4,(const jbyte *)(d->readback+offset));
    if ((*d->env)->ExceptionCheck(d->env)) return false;
    (*d->env)->CallVoidMethod(d->env,d->activity,d->capture,d->pixels,(jint)entry);
    bool ok=!(*d->env)->ExceptionCheck(d->env);
    if (d->profile_presentation)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","evidence_png=%d saved=%u elapsed_us=%llu",
                            (int32_t)entry,(unsigned)ok,(unsigned long long)((display_clock()-started)/1000));
    return ok;
}

#ifdef NK2_PLAY_AUDIO
bool nk2_audio_loading_trial(Nk2Display *d) {
    JNIEnv *env=d->env;
    jclass cls=(*env)->GetObjectClass(env,d->activity);
    jmethodID get=(*env)->GetMethodID(env,cls,"audioLoadingTrial","()Z");
    return get && (*env)->CallBooleanMethod(env,d->activity,get);
}

bool nk2_set_media_focus(Nk2Display *d,bool active) {
    jboolean result=(*d->env)->CallBooleanMethod(d->env,d->activity,d->media_focus,(jboolean)active);
    return !(*d->env)->ExceptionCheck(d->env) && result==JNI_TRUE;
}

bool nk2_save_audio(Nk2Display *d, const uint8_t *wave, size_t size, bool race) {
    JNIEnv *env=d->env;
    jbyteArray bytes=(*env)->NewByteArray(env,(jsize)size);
    jboolean saved=JNI_FALSE;
    if (bytes) {
        (*env)->SetByteArrayRegion(env,bytes,0,(jsize)size,(const jbyte *)wave);
        if (!(*env)->ExceptionCheck(env))
            saved=(*env)->CallBooleanMethod(env,d->activity,d->capture_audio,bytes,(jboolean)race);
        (*env)->DeleteLocalRef(env,bytes);
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        return false;
    }
    return saved==JNI_TRUE;
}
#endif

bool nk2_acceleration(Nk2Display *d,uint32_t axes[3]) {
    jintArray sample=(jintArray)(*d->env)->CallObjectMethod(d->env,d->activity,d->acceleration);
    if (!sample) return false;
    jint values[3];
    (*d->env)->GetIntArrayRegion(d->env,sample,0,3,values);
    (*d->env)->DeleteLocalRef(d->env,sample);
    if ((*d->env)->ExceptionCheck(d->env)) return false;
    memcpy(axes,values,sizeof values);
    return true;
}

static bool open_surface(Display *d, ANativeWindow *window) {
    EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 1, EGL_NONE};
    EGLConfig config;
    EGLint count, format;
    d->display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    int width=320,height=480;
#ifdef NK2_MENU
    width=480; height=320;
#endif
#ifdef NK2_ACTIVITY_LIFECYCLE
    if (d->lifecycle) attrs[3]|=EGL_PBUFFER_BIT;
#endif
    if (!eglInitialize(d->display, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API) ||
        !eglChooseConfig(d->display, attrs, &config, 1, &count) || !count) return false;
    d->config = config;
    d->context = eglCreateContext(d->display, config, EGL_NO_CONTEXT, version);
    d->width=320; d->height=480; d->drawable_height=d->height;
#ifdef NK2_ACTIVITY_LIFECYCLE
    if (d->lifecycle) {
        const EGLint dimensions[]={EGL_WIDTH,1,EGL_HEIGHT,1,EGL_NONE};
        d->pbuffer=eglCreatePbufferSurface(d->display,config,dimensions);
        return d->pbuffer && d->context;
    }
#endif
    if (!window || !eglGetConfigAttrib(d->display, config, EGL_NATIVE_VISUAL_ID, &format) ||
        ANativeWindow_setBuffersGeometry(window,d->modern?0:width,d->modern?0:height,format)) return false;
    d->surface = eglCreateWindowSurface(d->display, config, window, NULL);
    EGLint w=0,h=0;
    return d->surface && d->context && eglQuerySurface(d->display,d->surface,EGL_WIDTH,&w) &&
           eglQuerySurface(d->display,d->surface,EGL_HEIGHT,&h) && (d->modern ? w>=3 && h>=2 : w==width && h==height);
}

static bool bind_guest(Display *d) {
    EGLSurface target=d->surface;
#ifdef NK2_ACTIVITY_LIFECYCLE
    if (d->lifecycle) target=d->pbuffer;
#endif
    return eglMakeCurrent(d->display,target,target,d->context);
}

#ifdef NK2_ACTIVITY_LIFECYCLE
#include "activity_surface.inc"
#endif

static uint64_t display_clock(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}

#include "presentation_image_comparison.inc"

static void try_fast_presentation(Display *d) {
    d->tried_fast_presentation=true;
    const char *extensions=eglQueryString(d->display,EGL_EXTENSIONS);
    if (!extensions || !strstr(extensions,"EGL_KHR_fence_sync") || !strstr(extensions,"EGL_KHR_wait_sync")) return;
    d->create_fence=(PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
    d->destroy_fence=(PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
    d->wait_fence=(PFNEGLWAITSYNCKHRPROC)eglGetProcAddress("eglWaitSyncKHR");
    d->wait_fence_client=(PFNEGLCLIENTWAITSYNCKHRPROC)eglGetProcAddress("eglClientWaitSyncKHR");
    if (!d->create_fence || !d->destroy_fence || !d->wait_fence || !d->wait_fence_client) return;
    PresentationComparison trial={0};
    export_color_image(d,&trial);
    d->presentation_image=trial.image;
    d->destroy_presentation_image=trial.destroy;
    d->import_presentation_image=trial.target;
}

static EGLSyncKHR queue_presentation_fence(Display *d) {
    EGLSyncKHR fence=d->create_fence(d->display,EGL_SYNC_FENCE_KHR,NULL);
    if (fence) glFlush();
    else glFinish();
    return fence;
}

static bool await_presentation_fence(Display *d,EGLSyncKHR fence) {
    if (!fence) return true;
#ifdef NK2_DRAW_METER
    extern void nk2_meter_fence(uint64_t,uint64_t);
    struct timespec stamp;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID,&stamp);
    uint64_t cpu=(uint64_t)stamp.tv_sec*1000000000+stamp.tv_nsec, wall=display_clock();
#endif
    bool ok=d->wait_fence(d->display,fence,0)==EGL_TRUE;
    if (!ok) ok=d->wait_fence_client(d->display,fence,0,EGL_FOREVER_KHR)==EGL_CONDITION_SATISFIED_KHR;
    ok=d->destroy_fence(d->display,fence) && ok;
#ifdef NK2_DRAW_METER
    nk2_meter_fence(cpu,wall);
#endif
    return ok;
}

static bool present_game_buffer(Nk2Display *d, uint32_t *variation, unsigned frame, unsigned race_start) {
    if (eglGetCurrentContext()!=d->context || d->width!=320 || d->height!=480) return false;
    if (d->fast_presentation && !d->tried_fast_presentation) try_fast_presentation(d);
    bool direct=d->presentation_image!=EGL_NO_IMAGE_KHR;
    int physical_width=d->width*d->raster_scale, physical_height=d->drawable_height*d->raster_scale;
    size_t count=(size_t)physical_width*d->height*d->raster_scale;
    size_t offset=(size_t)legacy_drawable_origin(d)*d->raster_scale*physical_width;
    uint64_t stamp[7];
    if (d->profile_presentation) stamp[0]=display_clock();
    if (!direct || variation || d->diagnostics || d->evidence_images) {
        if (!d->readback) d->readback=malloc((size_t)physical_width*physical_height*sizeof *d->readback);
        if (!d->readback) return false;
        glReadPixels(0,0,physical_width,physical_height,GL_RGBA,GL_UNSIGNED_BYTE,d->readback);
    }
    if (d->profile_presentation) stamp[1]=display_clock();
    if (variation) *variation=0;
    bool ok=glGetError()==GL_NO_ERROR;
    if (ok && variation) {
        const uint32_t *center=d->readback+offset;
        for (size_t i=1;i<count;i++) *variation+=(center[i]!=center[0]);
    }
    if (ok && d->diagnostics) {
        (*d->env)->SetByteArrayRegion(d->env,d->pixels,0,(jsize)(count*4),(const jbyte *)(d->readback+offset));
        ok=!(*d->env)->ExceptionCheck(d->env);
    }
    const EGLint version[]={EGL_CONTEXT_CLIENT_VERSION,1,EGL_NONE};
    if (!d->presenter && ok) d->presenter=eglCreateContext(d->display,d->config,EGL_NO_CONTEXT,version);
    if (!ok || !d->presenter) return false;
    unsigned elapsed=race_start ? frame-race_start : 0;
    bool compare=d->compare_image && (elapsed==11 || elapsed==41 || elapsed==71);
    PresentationComparison comparison={0};
    if (compare) export_color_image(d,&comparison);
    EGLSyncKHR producer=direct ? queue_presentation_fence(d) : EGL_NO_SYNC_KHR;
    if (!eglMakeCurrent(d->display,d->surface,d->surface,d->presenter)) {
        if (producer) d->destroy_fence(d->display,producer);
        release_color_image(d,&comparison);
        return false;
    }
    if (direct && !await_presentation_fence(d,producer)) return false;
    if (direct && !d->presentation_texture) {
        glGenTextures(1,&d->presentation_texture);
        glBindTexture(GL_TEXTURE_2D,d->presentation_texture);
        d->import_presentation_image(GL_TEXTURE_2D,d->presentation_image);
        if (!d->presentation_texture || glGetError()!=GL_NO_ERROR) {
            glBindTexture(GL_TEXTURE_2D,0);
            if (d->presentation_texture) glDeleteTextures(1,&d->presentation_texture);
            d->presentation_texture=0;
            d->destroy_presentation_image(d->display,d->presentation_image);
            d->presentation_image=EGL_NO_IMAGE_KHR;
            return bind_guest(d) && present_game_buffer(d,variation,frame,race_start);
        }
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","presentation_path=egl_image_fenced");
    } else glBindTexture(GL_TEXTURE_2D,d->presentation_texture);
    if (!d->presenter_initialized) glClearColor(0,0,0,1);
    // The guest keeps its FBO, matrices and client arrays in the owner context.
    if (d->profile_presentation) stamp[2]=display_clock();
    // Copy only its completed color attachment onto the Android window.
    static const GLshort vertices[]={-1,-1,1,-1,-1,1,1,1};
#ifdef NK2_MENU
    static const GLfloat uv[]={0,1,0,0,1,1,1,0};
    if (d->modern) {
        EGLint w=d->window_width,h=d->window_height;
#ifdef NK2_ACTIVITY_LIFECYCLE
        if (!d->lifecycle)
#endif
        {
            if (!eglQuerySurface(d->display,d->surface,EGL_WIDTH,&w) ||
                !eglQuerySurface(d->display,d->surface,EGL_HEIGHT,&h)) {
                release_color_image(d,&comparison);
                return false;
            }
            if (w!=d->window_width || h!=d->window_height) d->viewport_valid=false;
        }
        if (w<3 || h<2) { release_color_image(d,&comparison); return false; }
        if (!d->viewport_valid) {
            if (d->drawable_height>d->height) {
                GLint wide_width=h*d->drawable_height/d->width;
                GLint wide_height=w*d->width/d->drawable_height;
                if (wide_width>w) wide_width=w;
                else wide_height=h;
                d->viewport[0]=(w-wide_width)/2;
                d->viewport[1]=(h-wide_height)/2;
                d->viewport[2]=wide_width;
                d->viewport[3]=wide_height;
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_presentation=%dx%d on=%dx%d",wide_width,wide_height,w,h);
            } else {
                jintArray rect=(*d->env)->CallObjectMethod(d->env,d->activity,d->presentation_rect,(jint)w,(jint)h);
                if (!rect || (*d->env)->ExceptionCheck(d->env)) { release_color_image(d,&comparison); return false; }
                (*d->env)->GetIntArrayRegion(d->env,rect,0,4,d->viewport);
                (*d->env)->DeleteLocalRef(d->env,rect);
                if ((*d->env)->ExceptionCheck(d->env)) { release_color_image(d,&comparison); return false; }
                d->viewport[1]=h-d->viewport[1]-d->viewport[3];
            }
            glViewport(d->viewport[0],d->viewport[1],d->viewport[2],d->viewport[3]);
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","presentation_surface=%dx%d viewport=%d,%d,%d,%d guest_fbo=%dx%d",
                                w,h,d->viewport[0],d->viewport[1],d->viewport[2],d->viewport[3],d->width,d->drawable_height);
            d->window_width=w;
            d->window_height=h;
            d->viewport_has_bars=d->viewport[2]!=w || d->viewport[3]!=h;
            d->viewport_valid=true;
        }
        if (d->viewport_has_bars) glClear(GL_COLOR_BUFFER_BIT);
    } else if (!d->presenter_initialized) glViewport(0,0,d->height,d->width);
#else
    static const GLfloat uv[]={0,0,1,0,0,1,1,1};
    if (!d->presenter_initialized) glViewport(0,0,d->width,d->height);
#endif
    if (!d->presenter_initialized) {
        GLint filter=GL_NEAREST;
#ifdef NK2_RASTER_3
        // The native window is typically slightly larger than the 3x drawable.
        // Interpolate only that final scale, never the historical presentation.
        if (d->raster_scale==3) filter=GL_LINEAR;
#endif
        glEnable(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glVertexPointer(2,GL_SHORT,0,vertices);
        glTexCoordPointer(2,GL_FLOAT,0,uv);
        d->presenter_initialized=true;
    }
    if (!direct) glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,physical_width,physical_height,0,GL_RGBA,GL_UNSIGNED_BYTE,d->readback);
    if (d->profile_presentation) stamp[3]=display_clock();
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    if (d->profile_presentation) stamp[4]=display_clock();
    ok=glGetError()==GL_NO_ERROR;
    if (compare) {
        if (ok) compare_window_pixels(d,&comparison,frame,elapsed);
        release_color_image(d,&comparison);
    }
    EGLSyncKHR consumer=ok && direct ? queue_presentation_fence(d) : EGL_NO_SYNC_KHR;
    ok=ok && eglSwapBuffers(d->display,d->surface);
    if (d->profile_presentation) stamp[5]=display_clock();
    ok=bind_guest(d) && ok;
    if (direct) ok=await_presentation_fence(d,consumer) && ok;
    if (ok && d->profile_presentation) {
        stamp[6]=display_clock();
        for (unsigned i=0;i<6;++i) d->presentation_ns[i]+=stamp[i+1]-stamp[i];
        if (++d->measured_frames==120) {
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "presentation_cost=%u frames=120 read_us=%llu inspect_and_switch_us=%llu viewport_and_upload_us=%llu draw_us=%llu swap_us=%llu restore_us=%llu",
                frame,(unsigned long long)(d->presentation_ns[0]/1000),(unsigned long long)(d->presentation_ns[1]/1000),
                (unsigned long long)(d->presentation_ns[2]/1000),(unsigned long long)(d->presentation_ns[3]/1000),
                (unsigned long long)(d->presentation_ns[4]/1000),(unsigned long long)(d->presentation_ns[5]/1000));
            memset(d->presentation_ns,0,sizeof d->presentation_ns);
            d->measured_frames=0;
        }
    }
    return ok;
}

bool nk2_present_game_buffer(Nk2Display *d, uint32_t *variation, unsigned frame, unsigned race_start) {
#ifdef NK2_ACTIVITY_LIFECYCLE
    if (d->lifecycle) {
        JNIEnv *env=d->env;
        jobject surface=(*env)->CallObjectMethod(env,d->activity,d->get_surface);
        if (!surface) {
            if (variation) *variation=0;
            return !(*env)->ExceptionCheck(env);
        }
        bool ok=select_window(d,surface) && present_game_buffer(d,variation,frame,race_start);
        (*env)->DeleteLocalRef(env,surface);
        (*env)->CallVoidMethod(env,d->activity,d->finish_present);
        return ok && !(*env)->ExceptionCheck(env);
    }
#endif
    return present_game_buffer(d,variation,frame,race_start);
}

static uint8_t *stack(ApplicationState *s, uint32_t addr, unsigned len) {
    unsigned off = addr - 0xfffff000u;
    return off <= 4096 - len ? s->bytes + 0x2000 + off : NULL;
}

static uint32_t object(Nk3Runtime *rt, uint32_t *handle, uint32_t cls, unsigned size) {
    if (!*handle) {
        *handle = nk3_alloc(rt, size);
        uint8_t *data = *handle ? nk2_guest_span(&rt->memory, *handle, size) : NULL;
        if (!data) return 0;
        memset(data, 0, size);
        nk3_put_word(data, cls);
    }
    return *handle;
}

static bool message(Display *d, ApplicationState *s, Nk3Runtime *rt, const char *symbol) {
    uint32_t *r = s->r;
    uint32_t receiver = r[0];
    if (!strcmp(symbol, "_objc_msgSend_stret")) {
        uint8_t *out = stack(s, receiver, 16);
        if (!out || !d->screen || r[1] != d->screen || r[2] != 0x19cb29) return false;
        float bounds[4] = {0, 0, d->width, d->height};
        memcpy(out, bounds, sizeof bounds);
        return true;
    }
    if (!strcmp(symbol, "_objc_msgSendSuper2")) {
        uint8_t *super = stack(s, receiver, 8);
        float frame[4];
        uint8_t *tail = stack(s, r[13], 8);
        if (!super || !tail || r[1] != 0x19cb1a || nk2_read_le32(super) != d->view ||
            nk2_read_le32(super + 4) != 0x1d2d9c) return false;
        memcpy(frame, r+2, 8);
        memcpy(frame+2, tail, 8);
        r[0] = d->view;
        return frame[0] == 0 && frame[1] == 0 && frame[2] == d->width && frame[3] == d->height;
    }
    if (!receiver) return false;
    switch (r[1]) {
    case 0x19cb30: // +[UIScreen mainScreen]
        return receiver == nk2_image_word(s, 0x1d2f84) && (r[0] = object(rt, &d->screen, receiver, 8));
    case 0x19cb66: // alloc
        if (receiver == 0x1d2d9c) return (r[0] = object(rt, &d->view, receiver, 72)) != 0;
        return receiver == nk2_image_word(s, 0x1d2f9c) && (r[0] = object(rt, &d->context_object, receiver, 8));
    case 0x19cb1a: case 0x19c47d: // original initWithFrame: / createFramebuffer
        if (receiver != d->view) return false;
        r[15] = r[1] == 0x19cb1a ? 0x13128c : 0x13178c;
        return true;
    case 0x19c633:
        return receiver == nk2_image_word(s, 0x1d2f90) && (r[0] = object(rt, &d->sensor, receiver, 8));
    case 0x19c620:
        memcpy(&d->sensor_interval, r+2, sizeof(double));
        return receiver == d->sensor && d->sensor_interval > 0;
    case 0x19b664:
        d->delegate = r[2];
        return receiver == d->sensor && d->delegate == d->view;
    case 0x19c582: return receiver == d->view && (r[0] = object(rt, &d->layer, 0, 8));
    case 0x19c614:
        d->opaque = r[2] != 0;
        return receiver == d->layer;
    case 0x19c604:
        return receiver == nk2_image_word(s, 0x1d2f98) && !r[2] && (r[0] = object(rt, &d->number, receiver, 8));
    case 0x19c5e6: {
        const uint8_t *args = stack(s, r[13], 12);
        return receiver == nk2_image_word(s, 0x1d2f94) && r[2] == d->number && r[3] == nk2_bound_object(s, rt, 0x1c71e4) && args &&
               nk2_read_le32(args) == nk2_bound_object(s, rt, 0x1c71e8) && nk2_read_le32(args+4) == nk2_bound_object(s, rt, 0x1c71ec) &&
               !nk2_read_le32(args+8) && (r[0] = object(rt, &d->dictionary, receiver, 8));
    }
    case 0x19c5cf:
        d->drawable_configured = receiver == d->layer && r[2] == d->dictionary && d->dictionary;
        return d->drawable_configured;
    case 0x19c5c2: return receiver == d->context_object && r[2] == 1 && d->context;
    case 0x19c5af:
        if (receiver != nk2_image_word(s, 0x1d2f9c) || r[2] != d->context_object ||
            !bind_guest(d)) return false;
        if (!d->fbo) {
            if (d->probe_gpu_formats || d->atc) d->atc_formats=nk2_probe_gpu_formats();
            d->fbo = nk4_fbo_create();
        }
        return (r[0] = d->fbo != NULL) != 0;
    case 0x19c528:
        if (receiver != d->context_object || r[2] != GL_RENDERBUFFER_OES || r[3] != d->layer ||
            !d->drawable_configured) return false;
        return (r[0] = nk4_fbo_drawable_storage(d->fbo, d->width, d->height)) != 0;
    case 0x19c596:
        d->multitouch = r[2] != 0;
        return receiver == d->view;
    case 0x19c588: return receiver == nk2_image_word(s, 0x1d2fa0) && (r[0] = object(rt, &d->thread, receiver, 8));
    case 0x19c649:
        d->attached = receiver == nk2_image_word(s, 0x1d6930) && r[2] == d->view;
        return d->attached;
    default: return false;
    }
}

static const char *service(uint32_t address) {
    switch (address) {
#include "display_imports.inc"
    default: return NULL;
    }
}

bool nk2_frame_message(Nk2Display *d, ApplicationState *s, Nk3Runtime *rt) {
    if (s->r[1]==0x19c54a) return s->r[0]==d->context_object && s->r[2]==GL_RENDERBUFFER_OES;
    if (s->r[1]==0x19c4a1 && s->r[0]==d->view) {
        s->r[15]=0x131620;
        return true;
    }
    if (s->r[1]!=0x19c588 && s->r[1]!=0x19c5af) return false;
    return message(d,s,rt,"_objc_msgSend");
}

static int execute(Display *d, ApplicationState *s, Nk3Runtime *rt) {
    for (unsigned steps = 0; steps < 96; ++steps) {
        int result = nk2_display_aot(s);
        uint32_t *r = s->r;
        if (result) return -101;
        if (r[15] == 0x44bc) {
            GLint viewport[4];
            glGetIntegerv(GL_VIEWPORT, viewport);
            const uint8_t *manager = nk2_guest_span(&rt->memory, nk2_image_word(s, 0x1d39c4), 32);
            if (!manager || !r[0] || r[0] != nk2_read_le32(manager + 28) || !d->attached ||
                !d->opaque || !d->multitouch || !d->delegate || d->framebuffer_status != GL_FRAMEBUFFER_COMPLETE_OES ||
                viewport[0] || viewport[1] || viewport[2] != d->width || viewport[3] != d->height ||
                glGetError() != GL_NO_ERROR) return -102;
            __android_log_print(ANDROID_LOG_INFO, "NK2Manager", "pc=44bc viewport=%dx%d fbo=%x clear=%x",
                                viewport[2], viewport[3], d->framebuffer_status, d->clear_mask);
            return 0;
        }
        const char *name = service(r[15]);
        if (!name) return -103;
        r[15] = r[14];
        if (!strncmp(name, "_objc_", 6)) {
            if (!message(d, s, rt, name)) return -104;
        } else if (!strcmp(name, "_malloc")) {
            if (r[0] != 28 || !(r[0] = nk3_alloc(rt, 32))) return -105;
        } else if (!strcmp(name, "_glClear")) {
            glClear(r[0]);
            d->clear_mask = r[0];
        } else if (!strcmp(name, "_glViewport")) {
            glViewport(r[0], r[1], r[2], r[3]);
        } else {
            Nk2GuestCall call = {.sp = r[13]};
            memcpy(call.r, r, sizeof call.r);
            if (nk4_fbo_dispatch(d->fbo, &rt->memory, name, &call) != NK2_OK) return -106;
            memcpy(r, call.r, sizeof call.r);
            if (!strcmp(name, "_glCheckFramebufferStatusOES")) d->framebuffer_status = r[0];
        }
        if (d->fbo && glGetError() != GL_NO_ERROR) return -107;
    }
    return -108;
}

int nk2_create_display(JNIEnv *env, jobject activity, jobject surface, ApplicationState *s, Nk3Runtime *rt,
                       jbyteArray cells, uint32_t *clear_mask, int executable, const char *directory, const char *catalog, uint32_t head,
                       int archive, jbyteArray pixels) {
    if (!surface || !pixels || (*env)->GetArrayLength(env,pixels)!=320*480*4) return -98;
#ifdef NK2_COLD_START
    if (cells) return -98;
#else
    uint32_t records[45][3];
    if (!cells || (*env)->GetArrayLength(env, cells) != sizeof records) return -98;
    (*env)->GetByteArrayRegion(env, cells, 0, sizeof records, (jbyte *)records);
    if ((*env)->ExceptionCheck(env)) return -98;
    for (unsigned i = 0; i < 45; ++i) {
        unsigned off = records[i][0], len = records[i][1];
        if ((len != 1 && len != 4) || off > ram_size - len) return -98;
        memcpy(s->bytes + off, records[i]+2, len);
    }
#endif
    Display d = {.env=env,.pixels=pixels,.activity=activity,.evidence_images=true,.periodic_frame_evidence=true,.raster_scale=1};
#ifdef NK2_INTERACTIVE
    jclass cls=(*env)->GetObjectClass(env,activity);
    jmethodID diagnostics=(*env)->GetMethodID(env,cls,"frameDiagnostics","()Z");
    if (!diagnostics) return -98;
    d.diagnostics=(*env)->CallBooleanMethod(env,activity,diagnostics);
    jmethodID gpu_probe=(*env)->GetMethodID(env,cls,"gpuFormatProbe","()Z");
    jmethodID atc_path=(*env)->GetMethodID(env,cls,"textureCachePath","()Ljava/lang/String;");
    jmethodID periodic=(*env)->GetMethodID(env,cls,"periodicFrameEvidence","()Z");
    d.multiplayer_status=(*env)->GetMethodID(env,cls,"showMultiplayerStatus","()V");
    if (!gpu_probe || !atc_path || !periodic || !d.multiplayer_status) return -98;
    d.probe_gpu_formats=(*env)->CallBooleanMethod(env,activity,gpu_probe);
    d.periodic_frame_evidence=(*env)->CallBooleanMethod(env,activity,periodic);
    if ((*env)->ExceptionCheck(env)) return -98;
    jmethodID modern=(*env)->GetMethodID(env,cls,"modernDisplay","()Z");
    jmethodID hz=(*env)->GetMethodID(env,cls,"presentationHz","()I");
    if (!modern || !hz) return -98;
    d.modern=(*env)->CallBooleanMethod(env,activity,modern);
    if (d.modern) {
        d.presentation_rect=(*env)->GetMethodID(env,cls,"presentationRect","(II)[I");
        jmethodID wide_extent=(*env)->GetMethodID(env,cls,"wideExtent","()I");
        if (!d.presentation_rect || !wide_extent) return -98;
        d.wide_requested=(*env)->CallIntMethod(env,activity,wide_extent);
    }
    d.requested_hz=(unsigned)(*env)->CallIntMethod(env,activity,hz);
#ifdef NK2_COLD_START
    jmethodID evidence=(*env)->GetMethodID(env,cls,"captureEvidenceImages","()Z");
    if (!evidence) return -98;
    d.evidence_images=(*env)->CallBooleanMethod(env,activity,evidence);
#endif
    jmethodID comparison=(*env)->GetMethodID(env,cls,"comparePresentationImage","()Z");
    if (!comparison) return -98;
    d.compare_image=(*env)->CallBooleanMethod(env,activity,comparison);
    jmethodID fast=(*env)->GetMethodID(env,cls,"fastPresentation","()Z");
    if (!fast) return -98;
    d.fast_presentation=!d.compare_image && (*env)->CallBooleanMethod(env,activity,fast);
    jmethodID costs=(*env)->GetMethodID(env,cls,"presentationProfile","()Z");
    jmethodID race_costs=(*env)->GetMethodID(env,cls,"racePhaseProfile","()Z");
    if (!costs || !race_costs) return -98;
    d.profile_presentation=(*env)->CallBooleanMethod(env,activity,costs);
    d.profile_race_phases=(*env)->CallBooleanMethod(env,activity,race_costs);
    if ((*env)->ExceptionCheck(env) || (d.requested_hz && d.requested_hz!=60 && d.requested_hz!=120)) return -98;
    jmethodID observation=(*env)->GetMethodID(env,cls,"observeRace","()Z");
    if (!observation) return -98;
    d.observe_race=(*env)->CallBooleanMethod(env,activity,observation);
    if ((*env)->ExceptionCheck(env)) return -98;
    jmethodID pilot=(*env)->GetMethodID(env,cls,"racePilot","()Z");
    if (!pilot) return -98;
    d.race_pilot=(*env)->CallBooleanMethod(env,activity,pilot);
    if ((*env)->ExceptionCheck(env)) return -98;
    d.poll=(*env)->GetMethodID(env,cls,"pollTouch","()J");
#ifdef NK2_GRAPHICS_OPTIONS
    d.graphics_values=(*env)->GetMethodID(env,cls,"graphicsSettings","()I");
    d.graphics_language=(*env)->GetMethodID(env,cls,"graphicsLanguage","()I");
    d.graphics_change=(*env)->GetMethodID(env,cls,"changeGraphicsSetting","(ZZ)I");
    d.graphics_apply_extent=(*env)->GetMethodID(env,cls,"applyGraphicsExtent","()V");
    if (!d.graphics_values || !d.graphics_language || !d.graphics_change || !d.graphics_apply_extent) return -98;
#endif
    jmethodID latency=(*env)->GetMethodID(env,cls,"touchLatency","()Z");
    if (!latency) return -98;
    d.touch_latency=(*env)->CallBooleanMethod(env,activity,latency);
    if ((*env)->ExceptionCheck(env)) return -98;
    d.capture=(*env)->GetMethodID(env,cls,"captureMenu","([BI)V");
#ifdef NK2_PLAY_AUDIO
    d.capture_audio=(*env)->GetMethodID(env,cls,"captureAudio","([BZ)Z");
    d.media_focus=(*env)->GetMethodID(env,cls,"setMediaFocus","(Z)Z");
    if (!d.capture_audio || !d.media_focus) return -98;
#endif
    d.acceleration=(*env)->GetMethodID(env,cls,"readAcceleration","()[I");
    if (!d.poll || !d.capture || !d.acceleration) return -98;
#ifdef NK2_ACTIVITY_LIFECYCLE
    if (!configure_lifecycle(&d,cls)) return -98;
#endif
#endif
#ifndef NK2_INTERACTIVE
    d.diagnostics=true;
#endif
    ANativeWindow *window=NULL;
#ifdef NK2_INTERACTIVE
    jstring atc_file=(jstring)(*env)->CallObjectMethod(env,activity,atc_path);
    if ((*env)->ExceptionCheck(env)) return -98;
    if (atc_file) {
        const char *path=(*env)->GetStringUTFChars(env,atc_file,NULL);
        if (path) {
            d.atc=nk2_atc_open(path);
            (*env)->ReleaseStringUTFChars(env,atc_file,path);
        }
        (*env)->DeleteLocalRef(env,atc_file);
        if ((*env)->ExceptionCheck(env)) return -98;
    }
#ifdef NK2_HD
    jmethodID hd_path=(*env)->GetMethodID(env,cls,"hdTexturePath","(Z)Ljava/lang/String;");
    for (int personal=0;hd_path && personal<2;++personal) {
        jstring file=(jstring)(*env)->CallObjectMethod(env,activity,hd_path,(jboolean)personal);
        if ((*env)->ExceptionCheck(env)) break;
        if (!file) continue;
        const char *path=(*env)->GetStringUTFChars(env,file,NULL);
        if (path) {
            Nk2AtcCache *hd=nk2_hd_open(path);
            if (personal) d.hd_personal=hd;
            else d.hd_standard=hd;
            (*env)->ReleaseStringUTFChars(env,file,path);
        }
        (*env)->DeleteLocalRef(env,file);
    }
#ifdef NK2_RASTER_HD
    if (!(*env)->ExceptionCheck(env) && d.hd_personal) {
        const char *methods[]={"hdSpritePath",
#ifdef NK2_RASTER_3
                               "hdTerrainPath","hdModelTexturePath","hdHudPath","hdResultsPath",
#endif
        };
        Nk2AtcCache **tables[]={&d.hd_ui,
#ifdef NK2_RASTER_3
                               &d.hd_terrain,&d.hd_models,&d.hd_hud,&d.hd_results,
#endif
        };
        for (size_t i=0;i<sizeof methods/sizeof *methods;++i) {
            jmethodID method=(*env)->GetMethodID(env,cls,methods[i],"()Ljava/lang/String;");
            jstring file=method ? (jstring)(*env)->CallObjectMethod(env,activity,method) : NULL;
            if ((*env)->ExceptionCheck(env)) break;
            if (file) {
                const char *path=(*env)->GetStringUTFChars(env,file,NULL);
                if (path) {
                    *tables[i]=nk2_hd_open(path);
                    (*env)->ReleaseStringUTFChars(env,file,path);
                }
                (*env)->DeleteLocalRef(env,file);
                if ((*env)->ExceptionCheck(env)) break;
            }
        }
    }
#endif
    if ((*env)->ExceptionCheck(env)) {
#ifdef NK2_RASTER_HD
        nk2_atc_close(d.hd_ui);
#endif
#ifdef NK2_RASTER_3
        nk2_atc_close(d.hd_terrain);
        nk2_atc_close(d.hd_models);
        nk2_atc_close(d.hd_hud);
        nk2_atc_close(d.hd_results);
#endif
        nk2_atc_close(d.hd_standard);
        nk2_atc_close(d.hd_personal);
        nk2_atc_close(d.atc);
        return -98;
    }
#endif
#endif
#ifdef NK2_ACTIVITY_LIFECYCLE
    if (!d.lifecycle)
#endif
        window=ANativeWindow_fromSurface(env, surface);
    int result = open_surface(&d, window) ? execute(&d, s, rt) : -99;
    if (!result && d.wide_requested>d.height && d.wide_requested<=1024 &&
        nk4_fbo_resize_drawable(d.fbo,d.width,d.height,d.width,d.wide_requested)) {
        d.drawable_height=d.wide_requested;
        jmethodID logical_width=(*env)->GetMethodID(env,cls,"setLogicalDisplayWidth","(I)V");
#ifdef NK2_HUD_25
        const char *hud_cutout_method="hudCutoutSides";
#else
        const char *hud_cutout_method="hudCutoutInset";
#endif
        d.hud_cutout=logical_width ? (*env)->GetMethodID(env,cls,hud_cutout_method,"()I") : NULL;
        if (!logical_width || !d.hud_cutout) result=-98;
        else {
            (*env)->CallVoidMethod(env,activity,logical_width,(jint)d.drawable_height);
            if ((*env)->ExceptionCheck(env)) result=-98;
        }
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_drawable=%dx%d logical_width=%d",
                            d.width,d.drawable_height,d.drawable_height);
    }
#ifdef NK2_RASTER_HD
    if (!result && (d.hd_standard || d.hd_personal) && d.fast_presentation && !d.diagnostics
#ifdef NK2_FAULT_TRACE
        && !nk2_fault_trace_option(&d,"hdRasterNative")
#endif
        ) {
        int requested=2;
#ifdef NK2_RASTER_3
        requested=3;
#ifdef NK2_FAULT_TRACE
        if (nk2_fault_trace_option(&d,"hdRasterDouble")) requested=2;
#endif
#endif
        for (int scale=requested;scale>=2;--scale) {
            const int sw=d.width*scale, sh=d.drawable_height*scale;
            if (!nk4_fbo_resize_drawable(d.fbo,d.width,d.drawable_height,sw,sh)) continue;
            try_fast_presentation(&d);
            if (!d.presentation_image) {
                if (nk4_fbo_resize_drawable(d.fbo,sw,sh,d.width,d.drawable_height)) continue;
                result=-107;
                break;
            }
            d.raster_scale=scale;
            GLint viewport[4],scissor[4];
            glGetIntegerv(GL_VIEWPORT,viewport);
            glGetIntegerv(GL_SCISSOR_BOX,scissor);
            glViewport(viewport[0]*scale,viewport[1]*scale,viewport[2]*scale,viewport[3]*scale);
            glScissor(scissor[0]*scale,scissor[1]*scale,scissor[2]*scale,scissor[3]*scale);
            break;
        }
    }
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","hd_raster scale=%d render=%dx%d standard=%d personal=%d",
        d.raster_scale,d.width*d.raster_scale,d.drawable_height*d.raster_scale,d.hd_standard!=NULL,d.hd_personal!=NULL);
#endif
    if (result) __android_log_print(ANDROID_LOG_ERROR, "NK2Manager",
        "display=%d pc=%x lr=%x r0=%x r1=%x", result, s->r[15], s->r[14], s->r[0], s->r[1]);
    *clear_mask = d.clear_mask;
    if (!result && d.clear_mask == GL_COLOR_BUFFER_BIT)
        result = nk2_construct_context(s,rt,&d,executable,directory,catalog,head,archive);
    free(d.readback);
#ifdef NK2_HD
    nk2_atc_close(d.hd_standard);
    nk2_atc_close(d.hd_personal);
#endif
#ifdef NK2_RASTER_HD
    nk2_atc_close(d.hd_ui);
#endif
#ifdef NK2_RASTER_3
    nk2_atc_close(d.hd_terrain);
    nk2_atc_close(d.hd_models);
    nk2_atc_close(d.hd_hud);
    nk2_atc_close(d.hd_results);
#endif
    nk2_atc_close(d.atc);
    nk4_fbo_destroy(d.fbo);
    if (d.display) {
        eglMakeCurrent(d.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (d.presenter) eglDestroyContext(d.display,d.presenter);
        if (d.presentation_image) d.destroy_presentation_image(d.display,d.presentation_image);
        if (d.context) eglDestroyContext(d.display, d.context);
        if (d.surface) eglDestroySurface(d.display, d.surface);
#ifdef NK2_ACTIVITY_LIFECYCLE
        if (d.pbuffer) eglDestroySurface(d.display,d.pbuffer);
#endif
        eglTerminate(d.display);
    }
    if (window) ANativeWindow_release(window);
    return result;
}

JNIEXPORT jboolean JNICALL Java_org_nitrokart2_manager_ManagerActivity_runsCold(JNIEnv *env, jclass cls) {
    (void)env;
    (void)cls;
    return nk2_cold_inputs ? JNI_TRUE : JNI_FALSE;
}
