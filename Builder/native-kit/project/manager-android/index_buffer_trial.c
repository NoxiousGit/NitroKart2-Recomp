#include "index_buffer_trial.h"
#include "track_resources.h"

#include <EGL/egl.h>
#include <GLES/glext.h>
#include <android/log.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { targets = 2, scratch_limit = 4 * 1024 * 1024 };

typedef struct {
    PFNGLGENFRAMEBUFFERSOESPROC gen_fb;
    PFNGLDELETEFRAMEBUFFERSOESPROC delete_fb;
    PFNGLBINDFRAMEBUFFEROESPROC bind_fb;
    PFNGLGENRENDERBUFFERSOESPROC gen_rb;
    PFNGLDELETERENDERBUFFERSOESPROC delete_rb;
    PFNGLBINDRENDERBUFFEROESPROC bind_rb;
    PFNGLRENDERBUFFERSTORAGEOESPROC storage;
    PFNGLFRAMEBUFFERRENDERBUFFEROESPROC attach;
    PFNGLFRAMEBUFFERTEXTURE2DOESPROC attach_texture;
    PFNGLCHECKFRAMEBUFFERSTATUSOESPROC status;
    PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVOESPROC attachment;
    PFNGLGETRENDERBUFFERPARAMETERIVOESPROC parameter;
} FramebufferApi;

struct Nk2IndexTrial {
    unsigned mode, requested_mode, race_frame, attempts, executed, frame_elements, frame_compact;
    unsigned samples, trial_start, depth_clears, first_count, first_last;
    unsigned before_timer, before_timer_compact;
    uint64_t pair_wall_ns[2], pair_cpu_ns[2];
    uint64_t input_bytes, output_bytes;
    // Sparse set. A previous mapping is valid only if the current dense list
    // points back to its key. No whole-table clearing is needed between draws.
    uint16_t dense_id[65536], source_id[65536];
    uint8_t *scratch;
    size_t scratch_size;
    FramebufferApi gl;
    GLuint fb[targets], color[targets], depth[targets];
    GLint live, width, height;
    uint32_t *pixels;
    bool comparing, after_present, logged_draw;
};

static bool end_inconclusive(Nk2IndexTrial *t, const char *reason) {
    __android_log_print(ANDROID_LOG_WARN,"NK2Manager","index_trial_inconclusive=%s race_frame=%u passed=%u",
                        reason,t->race_frame,t->samples);
    t->mode=0;
    t->comparing=false;
    return true;
}

static uint64_t clock_ns(clockid_t clock) {
    struct timespec now;
    if (clock_gettime(clock,&now)!=0) return 0;
    return (uint64_t)now.tv_sec*1000000000u+now.tv_nsec;
}

Nk2IndexTrial *nk2_index_trial_create(unsigned mode) {
    if (mode!=NK2_INDEX_COMPARE && mode!=NK2_INDEX_TIMED && mode!=NK2_INDEX_QUALIFIED) return NULL;
    Nk2IndexTrial *trial=calloc(1,sizeof *trial);
    if (trial) {
        trial->requested_mode=mode;
    }
    return trial;
}

static bool setup_api(FramebufferApi *gl) {
#define LOAD(field, type, suffix) \
    gl->field=(type)eglGetProcAddress("gl" suffix "OES"); if (!gl->field) return false
    LOAD(gen_fb,PFNGLGENFRAMEBUFFERSOESPROC,"GenFramebuffers");
    LOAD(delete_fb,PFNGLDELETEFRAMEBUFFERSOESPROC,"DeleteFramebuffers");
    LOAD(bind_fb,PFNGLBINDFRAMEBUFFEROESPROC,"BindFramebuffer");
    LOAD(gen_rb,PFNGLGENRENDERBUFFERSOESPROC,"GenRenderbuffers");
    LOAD(delete_rb,PFNGLDELETERENDERBUFFERSOESPROC,"DeleteRenderbuffers");
    LOAD(bind_rb,PFNGLBINDRENDERBUFFEROESPROC,"BindRenderbuffer");
    LOAD(storage,PFNGLRENDERBUFFERSTORAGEOESPROC,"RenderbufferStorage");
    LOAD(attach,PFNGLFRAMEBUFFERRENDERBUFFEROESPROC,"FramebufferRenderbuffer");
    LOAD(attach_texture,PFNGLFRAMEBUFFERTEXTURE2DOESPROC,"FramebufferTexture2D");
    LOAD(status,PFNGLCHECKFRAMEBUFFERSTATUSOESPROC,"CheckFramebufferStatus");
    LOAD(attachment,PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVOESPROC,"GetFramebufferAttachmentParameteriv");
    LOAD(parameter,PFNGLGETRENDERBUFFERPARAMETERIVOESPROC,"GetRenderbufferParameteriv");
#undef LOAD
    return true;
}

static bool setup_targets(Nk2IndexTrial *t) {
    FramebufferApi *g=&t->gl;
    if (!setup_api(g)) return false;
    GLint previous_rb=0, previous_texture=0, formats[2]={0};
    glGetIntegerv(GL_RENDERBUFFER_BINDING_OES,&previous_rb);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&previous_texture);
    bool ok=true;
    for (unsigned i=0;i<2;++i) {
        GLenum point=i==0 ? GL_COLOR_ATTACHMENT0_OES : GL_DEPTH_ATTACHMENT_OES;
        GLint type=0, object=0, width=0, height=0;
        g->attachment(GL_FRAMEBUFFER_OES,point,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE_OES,&type);
        g->attachment(GL_FRAMEBUFFER_OES,point,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME_OES,&object);
        if (type!=GL_RENDERBUFFER_OES || !object) {ok=false; break;}
        g->bind_rb(GL_RENDERBUFFER_OES,(GLuint)object);
        g->parameter(GL_RENDERBUFFER_OES,GL_RENDERBUFFER_INTERNAL_FORMAT_OES,&formats[i]);
        g->parameter(GL_RENDERBUFFER_OES,GL_RENDERBUFFER_WIDTH_OES,&width);
        g->parameter(GL_RENDERBUFFER_OES,GL_RENDERBUFFER_HEIGHT_OES,&height);
        if (!i) {t->width=width; t->height=height;}
        if (width!=t->width || height!=t->height || width!=320 || height!=480) {ok=false; break;}
    }
    // The original color surface is explicitly GL_RGBA8_OES in
    // nk4_fbo_drawable_storage. RGBA/UNSIGNED_BYTE preserves all four channels.
    if (ok && formats[0]!=GL_RGBA8_OES) ok=false;
    if (ok) {
        g->gen_fb(targets,t->fb);
        glGenTextures(targets,t->color);
        g->gen_rb(targets,t->depth);
        for (unsigned i=0;i<targets;++i) {
            g->bind_fb(GL_FRAMEBUFFER_OES,t->fb[i]);
            glBindTexture(GL_TEXTURE_2D,t->color[i]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,t->width,t->height,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
            g->attach_texture(GL_FRAMEBUFFER_OES,GL_COLOR_ATTACHMENT0_OES,GL_TEXTURE_2D,t->color[i],0);
            g->bind_rb(GL_RENDERBUFFER_OES,t->depth[i]);
            g->storage(GL_RENDERBUFFER_OES,(GLenum)formats[1],t->width,t->height);
            g->attach(GL_FRAMEBUFFER_OES,GL_DEPTH_ATTACHMENT_OES,GL_RENDERBUFFER_OES,t->depth[i]);
            if (g->status(GL_FRAMEBUFFER_OES)!=GL_FRAMEBUFFER_COMPLETE_OES) {ok=false; break;}
        }
        t->pixels=malloc(3*(size_t)t->width*t->height*sizeof *t->pixels);
        ok=ok && t->pixels;
    }
    glBindTexture(GL_TEXTURE_2D,(GLuint)previous_texture);
    g->bind_rb(GL_RENDERBUFFER_OES,(GLuint)previous_rb);
    g->bind_fb(GL_FRAMEBUFFER_OES,(GLuint)t->live);
    GLenum error=glGetError();
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","index_trial_fbo=%u color=%x depth=%x size=%dx%d error=%x",
                        ok,formats[0],formats[1],t->width,t->height,error);
    return ok && error==GL_NO_ERROR;
}

bool nk2_index_trial_frame(Nk2IndexTrial *t, unsigned race_frame) {
    if (!t->mode) return true;
    t->race_frame=race_frame;
    t->after_present=false;
    t->before_timer=t->frame_elements;
    t->before_timer_compact=t->frame_compact;
    if (race_frame%60==0 && t->attempts) {
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "index_trial_window=%u mode=%u calls=%u compact=%u first_count=%u first_last=%u source_attribute_span=%llu packed_bytes=%llu",
            race_frame,t->mode,t->attempts,t->executed,t->first_count,t->first_last,(unsigned long long)t->input_bytes,
            (unsigned long long)t->output_bytes);
        t->attempts=t->executed=0;
        t->first_count=t->first_last=0;
        t->input_bytes=t->output_bytes=0;
    }
    if (race_frame==1) {
        GLint array_binding=0, elements=0;
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array_binding);
        glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&elements);
        if (array_binding || elements) return end_inconclusive(t,"client_buffers");
    }
    static const unsigned starts[]={10,40,80};
    if (t->mode!=NK2_INDEX_COMPARE || t->samples>=3 || race_frame<starts[t->samples]) return true;
    if (t->comparing) return true;
    t->frame_elements=t->frame_compact=0;
    memset(t->pair_wall_ns,0,sizeof t->pair_wall_ns);
    memset(t->pair_cpu_ns,0,sizeof t->pair_cpu_ns);
    t->before_timer=t->before_timer_compact=0;
    t->logged_draw=false;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES,&t->live);
    if (!t->live || (!t->pixels && !setup_targets(t))) return end_inconclusive(t,"framebuffer");
    GLint previous_texture=0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&previous_texture);
    GLboolean depth_mask, scissor=glIsEnabled(GL_SCISSOR_TEST);
    GLfloat depth_clear;
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_mask);
    glGetFloatv(GL_DEPTH_CLEAR_VALUE,&depth_clear);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearDepthf(1);
    const size_t bytes=(size_t)t->width*t->height*sizeof *t->pixels;
    glReadPixels(0,0,t->width,t->height,GL_RGBA,GL_UNSIGNED_BYTE,t->pixels);
    bool identical=true;
    for (unsigned i=0;i<targets;++i) {
        t->gl.bind_fb(GL_FRAMEBUFFER_OES,(GLuint)t->live);
        glBindTexture(GL_TEXTURE_2D,t->color[i]);
        glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,0,0,t->width,t->height);
        t->gl.bind_fb(GL_FRAMEBUFFER_OES,t->fb[i]);
        glClear(GL_DEPTH_BUFFER_BIT);
        uint32_t *copy=t->pixels+(size_t)(i+1)*t->width*t->height;
        glReadPixels(0,0,t->width,t->height,GL_RGBA,GL_UNSIGNED_BYTE,copy);
        if (memcmp(t->pixels,copy,bytes)) identical=false;
    }
    glBindTexture(GL_TEXTURE_2D,(GLuint)previous_texture);
    t->gl.bind_fb(GL_FRAMEBUFFER_OES,(GLuint)t->live);
    glClearDepthf(depth_clear);
    glDepthMask(depth_mask);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    t->trial_start=race_frame;
    t->depth_clears=0;
    t->comparing=true;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","index_trial_seed=%u pixels=%u identical=%u",
                        race_frame,(unsigned)(bytes/4),identical);
    GLenum error=glGetError();
    return (identical && error==GL_NO_ERROR) || end_inconclusive(t,"color_seed");
}

void nk2_index_trial_end_race(Nk2IndexTrial *t) {
    t->race_frame=0;
    t->mode=0;
    t->comparing=t->logged_draw=false;
    t->samples=t->attempts=t->executed=t->first_count=t->first_last=0;
    t->input_bytes=t->output_bytes=0;
}

void nk2_index_trial_begin_race(Nk2IndexTrial *t, uint32_t track_key) {
    bool qualified_only=t->requested_mode==NK2_INDEX_QUALIFIED;
    const Nk2TrackResource *track=nk2_track_for_key(track_key);
    t->mode=qualified_only ? (track && track->compact_vertices ? NK2_INDEX_TIMED : 0) : t->requested_mode;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","index_trial_track=%s pvfs=%08x qualified_only=%u enabled=%u",
                        track ? track->name : "unqualified",track_key,qualified_only,t->mode!=0);
}

void nk2_index_trial_menu(Nk2IndexTrial *t) {
    if (t->requested_mode==NK2_INDEX_QUALIFIED) nk2_index_trial_end_race(t);
}

void nk2_index_trial_resume(Nk2IndexTrial *t, uint32_t track_key) {
    if (t->requested_mode==NK2_INDEX_QUALIFIED) nk2_index_trial_begin_race(t,track_key);
}

void nk2_index_trial_clear(Nk2IndexTrial *t, GLbitfield mask) {
    if (!t->comparing) return;
    if (mask&GL_DEPTH_BUFFER_BIT) ++t->depth_clears;
    for (unsigned i=0;i<targets;++i) {
        t->gl.bind_fb(GL_FRAMEBUFFER_OES,t->fb[i]);
        glClear(mask);
    }
    t->gl.bind_fb(GL_FRAMEBUFFER_OES,(GLuint)t->live);
}

void nk2_index_trial_arrays(Nk2IndexTrial *t, GLenum mode, GLint first, GLsizei count) {
    if (!t->comparing) return;
    for (unsigned i=0;i<targets;++i) {
        t->gl.bind_fb(GL_FRAMEBUFFER_OES,t->fb[i]);
        glDrawArrays(mode,first,count);
    }
    t->gl.bind_fb(GL_FRAMEBUFFER_OES,(GLuint)t->live);
}

static void set_array(unsigned slot, const Nk2ClientArray *array, GLsizei stride, const uint8_t *ptr) {
    if (slot==0) glVertexPointer(array->components,array->type,stride,ptr);
    else if (slot==1) glColorPointer(array->components,array->type,stride,ptr);
    else if (slot==10) glNormalPointer(array->type,stride,ptr);
    else {
        glClientActiveTexture(GL_TEXTURE0+slot-2);
        glTexCoordPointer(array->components,array->type,stride,ptr);
    }
}

static bool reserve_packed_draw(Nk2IndexTrial *trial, size_t size) {
    if (trial->scratch_size>=size) return true;
    size_t capacity=(size+4095u)&~(size_t)4095;
    uint8_t *scratch=realloc(trial->scratch,capacity);
    if (!scratch) return false;
    trial->scratch=scratch;
    trial->scratch_size=capacity;
    return true;
}

static bool compact_draw(Nk2IndexTrial *t, GLenum mode, GLsizei count, GLenum type,
                         const uint8_t *indices, unsigned last, const Nk2ClientArray arrays[11],
                         unsigned client_unit) {
    // Dense client arrays already have a small fetch interval. Unusual large
    // draws keep the original path, including when the optional allocation fails.
    if (!count || last+1u<=(unsigned)count) return false;
    unsigned index_size=type==GL_UNSIGNED_BYTE?1u:2u;
    size_t index_bytes=(size_t)count*index_size;
    if (index_bytes>scratch_limit || !reserve_packed_draw(t,index_bytes)) return false;
    unsigned unique=0;
    for (GLsizei j=0;j<count;++j) {
        unsigned idx=indices[j*index_size] | (index_size==2?(unsigned)indices[j*2+1]<<8:0u);
        unsigned dense=t->dense_id[idx];
        if (dense>=unique || t->source_id[dense]!=idx) {
            dense=unique;
            t->dense_id[idx]=(uint16_t)dense;
            t->source_id[unique++]=(uint16_t)idx;
        }
        t->scratch[j*index_size]=(uint8_t)dense;
        if (index_size==2) t->scratch[j*2+1]=(uint8_t)(dense>>8);
    }
    size_t size=index_bytes, offsets[11]={0};
    uint64_t original_bytes=0;
    for (unsigned i=0;i<11;++i) if (!i || arrays[i].enabled) {
        size=(size+15u)&~(size_t)15;
        offsets[i]=size;
        size+=(size_t)unique*arrays[i].width;
        original_bytes+=(uint64_t)last*arrays[i].stride+arrays[i].width;
    }
    if (size>scratch_limit || !reserve_packed_draw(t,size)) return false;
    for (unsigned i=0;i<11;++i) if (!i || arrays[i].enabled) {
        const Nk2ClientArray *a=&arrays[i];
        uint8_t *packed=t->scratch+offsets[i];
        for (unsigned v=0;v<unique;++v) {
            memcpy(packed+v*a->width,a->source+(size_t)t->source_id[v]*a->stride,a->width);
        }
        set_array(i,a,0,packed);
    }
    glClientActiveTexture(GL_TEXTURE0+client_unit);
    glDrawElements(mode,count,type,t->scratch);
    for (unsigned i=0;i<11;++i) if (!i || arrays[i].enabled)
        set_array(i,&arrays[i],arrays[i].input_stride,arrays[i].source);
    glClientActiveTexture(GL_TEXTURE0+client_unit);
    if (!t->executed) {t->first_count=(unsigned)count; t->first_last=last;}
    ++t->executed;
    t->input_bytes+=original_bytes;
    t->output_bytes+=size;
    return true;
}

bool nk2_index_trial_elements(Nk2IndexTrial *t, GLenum mode, GLsizei count, GLenum type,
                              const uint8_t *bytes, unsigned last, uint32_t caller, const Nk2ClientArray arrays[11],
                              unsigned client_unit) {
    if (!t->race_frame || !t->mode) { glDrawElements(mode,count,type,bytes); return true; }
    ++t->attempts;
    if (!t->logged_draw && (t->comparing || t->mode==NK2_INDEX_TIMED) && count>0 && last+1u>(unsigned)count) {
        GLint fb=0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING_OES,&fb);
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "index_trial_geometry=%u after_present=%u game_fbo=%d comparison_source=%d lr=%x count=%d last=%u",
            t->race_frame,t->after_present,fb,t->live,caller,count,last);
        t->logged_draw=true;
    }
    if (t->mode==NK2_INDEX_TIMED) {
        if (!compact_draw(t,mode,count,type,bytes,last,arrays,client_unit)) glDrawElements(mode,count,type,bytes);
        return true;
    }
    if (!t->comparing) {glDrawElements(mode,count,type,bytes); return true;}
    ++t->frame_elements;
    // Both submissions see the same guest vertices, matrices, textures and
    // indices in one simulation instant. Balance which driver call runs first.
    for (unsigned pass=0;pass<2;++pass) {
        unsigned variant=(pass+t->attempts+t->samples)&1u;
        t->gl.bind_fb(GL_FRAMEBUFFER_OES,t->fb[variant]);
        uint64_t wall=clock_ns(CLOCK_MONOTONIC), cpu=clock_ns(CLOCK_THREAD_CPUTIME_ID);
        if (variant && compact_draw(t,mode,count,type,bytes,last,arrays,client_unit)) ++t->frame_compact;
        else glDrawElements(mode,count,type,bytes);
        t->pair_cpu_ns[variant]+=clock_ns(CLOCK_THREAD_CPUTIME_ID)-cpu;
        t->pair_wall_ns[variant]+=clock_ns(CLOCK_MONOTONIC)-wall;
    }
    t->gl.bind_fb(GL_FRAMEBUFFER_OES,(GLuint)t->live);
    glDrawElements(mode,count,type,bytes);
    return true;
}

bool nk2_index_trial_present(Nk2IndexTrial *t) {
    t->after_present=true;
    if (!t->comparing) return true;
    size_t count=(size_t)t->width*t->height;
    for (unsigned i=0;i<3;++i) {
        GLuint fb=i<2 ? t->fb[i] : (GLuint)t->live;
        t->gl.bind_fb(GL_FRAMEBUFFER_OES,fb);
        glReadPixels(0,0,t->width,t->height,GL_RGBA,GL_UNSIGNED_BYTE,t->pixels+i*count);
    }
    unsigned different=0, live_different=0, varied=0;
    for (size_t i=0;i<count;++i) {
        different+=t->pixels[i]!=t->pixels[i+count];
        live_different+=t->pixels[i]!=t->pixels[i+2*count];
        varied+=t->pixels[i]!=t->pixels[0];
    }
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "index_trial_check=%u pixels=%u indexed=%u compact=%u varied=%u candidate_diff=%u live_diff=%u depth_clears=%u previous_timer_draws=%u previous_timer_compact=%u",
        t->race_frame,(unsigned)count,t->frame_elements,t->frame_compact,varied,different,live_different,t->depth_clears,
        t->before_timer,t->before_timer_compact);
    GLenum error=glGetError();
    if (different || error!=GL_NO_ERROR) return end_inconclusive(t,"pixel_difference_or_gl_error");
    if (t->frame_compact && varied && !live_different) {
        ++t->samples;
        t->comparing=false;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","index_trial_pass=%u race_frame=%u",t->samples,t->race_frame);
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "index_trial_pair=%u indexed=%u compact=%u stock_wall_us=%llu packed_wall_us=%llu stock_cpu_us=%llu packed_cpu_us=%llu",
            t->race_frame,t->frame_elements,t->frame_compact,
            (unsigned long long)(t->pair_wall_ns[0]/1000),(unsigned long long)(t->pair_wall_ns[1]/1000),
            (unsigned long long)(t->pair_cpu_ns[0]/1000),(unsigned long long)(t->pair_cpu_ns[1]/1000));
    } else if (t->race_frame-t->trial_start>=12) return end_inconclusive(t,"no_matching_geometry");
    // The original timer presents after the HUD and renders the next 3D scene
    // before returning. Those draws belong to the next presented image.
    t->frame_elements=t->frame_compact=0;
    memset(t->pair_cpu_ns,0,sizeof t->pair_cpu_ns);
    memset(t->pair_wall_ns,0,sizeof t->pair_wall_ns);
    return true;
}

void nk2_index_trial_destroy(Nk2IndexTrial *t) {
    if (!t) return;
    free(t->scratch);
    if (t->gl.delete_fb) t->gl.delete_fb(targets,t->fb);
    if (t->gl.delete_rb) t->gl.delete_rb(targets,t->depth);
    if (t->color[0] || t->color[1]) glDeleteTextures(targets,t->color);
    free(t->pixels);
    free(t);
}
