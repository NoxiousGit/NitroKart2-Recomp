// Match framebuffer pixels to the projected mesh while retaining the color
// immediately before and after the original draw and at the end of the frame.
enum { crate_scan_side=32, crate_scan_max=8, crate_scan_bytes=crate_scan_side*crate_scan_side*4 };

typedef struct {
    GLint rect[4];
    unsigned family, texture, count;
    float xy[72][2];
    uint8_t rgba[5][crate_scan_bytes];
} Nk2CrateSample;

typedef struct Nk2CrateScan {
    unsigned count, completed, saved, matched_mip6, introduced_purple, removed_purple;
    bool summary;
    Nk2CrateSample samples[crate_scan_max];
} Nk2CrateScan;

static void crate_transform(const GLfloat matrix[16],const GLfloat in[4],GLfloat out[4]) {
    for (unsigned row=0;row<4;++row)
        out[row]=matrix[row]*in[0]+matrix[row+4]*in[1]+matrix[row+8]*in[2]+matrix[row+12]*in[3];
}

static Nk2CrateSample *begin_crate_scan(Context *c,const uint32_t *r,const uint8_t *indices) {
    if (!c->crate_scan_id || !c->texture_profile || !c->race_started_at || c->loaded_track!=0x1d9685a8 ||
        c->scan_distance<16*65536 || c->scan_distance>22*65536 || c->scan_lap!=1 ||
        r[0]!=GL_TRIANGLES || !r[1] || r[1]>72) return NULL;
    GLuint texture=(GLuint)texture_2d_binding();
    if (!texture) return NULL;
    unsigned family=0;
    while (family<4 && c->crate_textures[family]!=texture) ++family;
    if (family>=4) return NULL;
    if (!c->crate_scan) c->crate_scan=calloc(1,sizeof *c->crate_scan);
    Nk2CrateScan *scan=c->crate_scan;
    if (!scan || scan->count>=crate_scan_max) return NULL;
    Nk2CrateSample *sample=&scan->samples[scan->count];
    GLfloat modelview[16],projection[16];
    GLint viewport[4];
    glGetFloatv(GL_MODELVIEW_MATRIX,modelview);
    glGetFloatv(GL_PROJECTION_MATRIX,projection);
    glGetIntegerv(GL_VIEWPORT,viewport);
    GLint min_x=viewport[2],min_y=viewport[3],max_x=0,max_y=0;
    unsigned size=r[2]==GL_UNSIGNED_BYTE ? 1 : 2;
    for (unsigned i=0;i<r[1];++i) {
        unsigned index=indices[i*size];
        if (size==2) index|=(unsigned)indices[i*size+1]<<8;
        GLfloat vertex[4]={0,0,0,1},eye[4],clip[4];
        trace_array(&c->arrays[0],index,4,vertex);
        crate_transform(modelview,vertex,eye);
        crate_transform(projection,eye,clip);
        if (clip[3]<1.f || clip[0]<-clip[3] || clip[0]>clip[3] ||
            clip[1]<-clip[3] || clip[1]>clip[3]) return NULL;
        float x=viewport[0]+viewport[2]*(clip[0]/clip[3]+1.f)*0.5f;
        float y=viewport[1]+viewport[3]*(clip[1]/clip[3]+1.f)*0.5f;
        sample->xy[i][0]=x;
        sample->xy[i][1]=y;
        if ((GLint)x<min_x) min_x=(GLint)x;
        if ((GLint)y<min_y) min_y=(GLint)y;
        if ((GLint)x>max_x) max_x=(GLint)x;
        if ((GLint)y>max_y) max_y=(GLint)y;
    }
    GLint width=max_x-min_x+3,height=max_y-min_y+3;
    if (width>crate_scan_side || height>crate_scan_side || min_x<1 || min_y<1 ||
        max_x>=viewport[2]-1 || max_y>=viewport[3]-1) return NULL;
    sample->family=family;
    sample->texture=texture;
    sample->count=r[1];
    memset(sample->rgba[3],0,sizeof sample->rgba[3]);
    memset(sample->rgba[4],0,sizeof sample->rgba[4]);
    sample->rect[0]=min_x-1;
    sample->rect[1]=min_y-1;
    sample->rect[2]=width;
    sample->rect[3]=height;
    glReadPixels(min_x-1,min_y-1,width,height,GL_RGBA,GL_UNSIGNED_BYTE,sample->rgba[0]);
    ++scan->count;
    return sample;
}

static void read_crate_crop(const Nk2CrateSample *sample,uint8_t *target) {
    const GLint *rect=sample->rect;
    glReadPixels(rect[0],rect[1],rect[2],rect[3],GL_RGBA,GL_UNSIGNED_BYTE,target);
}

static void trial_crate_scan(Context *c,Nk2CrateSample *sample,const uint32_t *r,const uint8_t *indices) {
    if (glIsEnabled(GL_BLEND) || glIsEnabled(GL_ALPHA_TEST) || glIsEnabled(GL_FOG)) return;
    GLint wrap_s=0,wrap_t=0,min=0,mag=0,environment=0;
    GLboolean depth_write=0;
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,&wrap_s);
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,&wrap_t);
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&min);
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&mag);
    glGetTexEnviv(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,&environment);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    glDepthMask(GL_FALSE);
    if (!c->crate_marker) {
        glGenTextures(1,&c->crate_marker);
        glBindTexture(GL_TEXTURE_2D,c->crate_marker);
        uint8_t colors[64*32*4];
        for (unsigned level=0;level<7;++level) {
            unsigned width=64u>>level,height=level<6 ? 32u>>level : 1u;
            for (unsigned i=0;i<width*height;++i) {
                colors[i*4]=31+level*32;
                colors[i*4+1]=0;
                colors[i*4+2]=0;
                colors[i*4+3]=255;
            }
            glTexImage2D(GL_TEXTURE_2D,level,GL_RGBA,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,colors);
        }
    }
    glBindTexture(GL_TEXTURE_2D,c->crate_marker);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap_s);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap_t);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,mag);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_REPLACE);
    glDrawElements(r[0],r[1],r[2],indices);
    read_crate_crop(sample,sample->rgba[3]);
    glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,environment);
    glBindTexture(GL_TEXTURE_2D,sample->texture);
    if (c->crate_sampler_trial==2) {
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glDrawElements(r[0],r[1],r[2],indices);
        read_crate_crop(sample,sample->rgba[4]);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap_s);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap_t);
    }
#ifdef NK2_GRAPHICS_086
    if (c->crate_sampler_trial==3 && c->crate_guest_tail_ready[sample->family] && c->crate_scan->saved<6) {
        unsigned slots=sample->rect[2]*sample->rect[3];
        bool mip6=false;
        for (unsigned i=0;i<slots;++i) {
            const uint8_t *p=sample->rgba[3]+i*4;
            mip6|=p[0]==223 && !p[1] && !p[2];
        }
        if (mip6) {
            glTexSubImage2D(GL_TEXTURE_2D,6,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,c->crate_guest_tail[sample->family]);
            glDrawElements(r[0],r[1],r[2],indices);
            read_crate_crop(sample,sample->rgba[4]);
            glTexSubImage2D(GL_TEXTURE_2D,6,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,crate_mip_tails[sample->family].last_texel);
        }
    }
#endif
    glDepthMask(depth_write);
}

static void end_crate_scan(Context *c,Nk2CrateSample *sample) {
    read_crate_crop(sample,sample->rgba[1]);
    ++c->crate_scan->completed;
}

static bool crate_saturated_purple(const uint8_t *p) {
    return p[2]>=100 && p[2]>p[1]+45 && p[0]>p[1]+20;
}

static void present_crate_scan(Context *c) {
    Nk2CrateScan *scan=c->crate_scan;
    if (!scan) return;
    if (c->scan_distance>22*65536 && !scan->summary) {
        scan->summary=true;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "crate_scan trials=%u draws=%u mip6_pixels=%u purple=%u removed=%u saved=%u",
            c->crate_sampler_trial,scan->completed,scan->matched_mip6,scan->introduced_purple,scan->removed_purple,scan->saved);
    }
    if (!scan->count) return;
    unsigned count=scan->count;
    scan->count=0;
    for (unsigned i=0;i<count;++i) {
        Nk2CrateSample *sample=&scan->samples[i];
        read_crate_crop(sample,sample->rgba[2]);
        unsigned slots=sample->rect[2]*sample->rect[3];
        unsigned changed_to_purple=0,purple_later=0,mip_bits=0,alternate_purple=0,removed=0;
        for (unsigned slot=0;slot<slots;++slot) {
            const uint8_t *before=sample->rgba[0]+slot*4,*after=sample->rgba[1]+slot*4,*final=sample->rgba[2]+slot*4;
            bool crate_changed=memcmp(before,after,3)!=0;
            const uint8_t *marker=sample->rgba[3]+slot*4;
            bool mip6=marker[0]==223 && !marker[1] && !marker[2];
            if (crate_changed && mip6) ++scan->matched_mip6;
            bool alt=crate_saturated_purple(sample->rgba[4]+slot*4);
            if (c->crate_sampler_trial==3 && mip6 && alt && crate_changed && !crate_saturated_purple(after)) ++removed;
            if (crate_changed && crate_saturated_purple(after)) {
                ++changed_to_purple;
                if (marker[0]>=31 && marker[0]<=223 && (marker[0]-31)%32==0 && !marker[1] && !marker[2])
                    mip_bits|=1u<<((marker[0]-31)/32);
                if (alt) ++alternate_purple;
            }
            if (crate_changed && !crate_saturated_purple(after) && crate_saturated_purple(final)) ++purple_later;
        }
        scan->introduced_purple+=changed_to_purple;
        scan->removed_purple+=removed;
        if ((!changed_to_purple && !purple_later && !removed) || scan->saved>=6) continue;
        if (!scan->saved) nk2_save_fault_frame(c->display,c->frame,c->crate_scan_id);
        bool saved=nk2_save_fault_draw(c->display,sample,sizeof *sample,c->frame,c->crate_scan_id*10+i);
        ++scan->saved;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "crate_hit frame=%u q16=%d texture=%u family=%u rect=%d,%d,%d,%d at_draw=%u later=%u file=%u saved=%u completed=%u mips=%x alternate_purple=%u removed=%u trial=%u",
            c->frame,c->scan_distance,sample->texture,sample->family,sample->rect[0],sample->rect[1],
            sample->rect[2],sample->rect[3],changed_to_purple,purple_later,c->crate_scan_id*10+i,saved,scan->completed,
            mip_bits,alternate_purple,removed,c->crate_sampler_trial);
    }
}
