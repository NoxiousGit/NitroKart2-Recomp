#define _POSIX_C_SOURCE 200809L
#include "application_state.h"
#include "index_buffer_trial.h"
#include "track_resources.h"
#include "frame_profile.h"
#include "fuse_texture_upload.h"
#include <android/log.h>
#include <EGL/egl.h>
#include <GLES/gl.h>
#include <GLES/glext.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#ifdef NK2_TUNNEL_WITNESS
#include <stdatomic.h>
#include <stddef.h>
#endif
#include <stdlib.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <time.h>

uint8_t nk2_context_text[0x1c6000];
extern unsigned nk2_context_fault[3];
int nk2_context_aot(ApplicationState *);
int nk2_engine_aot(ApplicationState *);
extern unsigned nk2_engine_fault[3];
int nk2_config_aot(ApplicationState *);
extern unsigned nk2_config_fault[3];
int nk2_frontend_aot(ApplicationState *);
extern unsigned nk2_frontend_fault[3];
int nk2_boot_aot(ApplicationState *);
int nk2_thumb_aot(ApplicationState *);
#ifdef NK2_INTERACTIVE
int nk2_play_thumb_aot(ApplicationState *);
static _Thread_local bool wide_carousel_host_boundary;
#ifdef NK2_CAROUSEL_OPACITY
#include "carousel_opacity.h"
#endif

int nk2_frame_host_boundary(uint32_t pc,uint32_t lr) {
    return lr==0xa080 || lr==0x22044 || lr==0x82be8 || pc==0x8bde4 || pc==0x1188c || pc==0x210f0 || pc==0xd3160 ||
           (lr==0x79768 && pc==0xa288) ||
           (lr==0x6db2c && pc==0x6d4bc && wide_carousel_host_boundary);
}
#endif
int nk2_finish_aot(ApplicationState *);
int nk2_frame_aot(ApplicationState *);
extern unsigned nk2_frame_fault[3];
extern unsigned nk2_boot_fault[3];
static pthread_mutex_t context_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    ApplicationState *state;
    Nk3Runtime *runtime;
    Nk2Display *display;
#ifdef NK2_GRAPHICS_OPTIONS
    struct {
        uint32_t screen, scratch, args[3], stack[10];
        unsigned row;
        bool from_pause;
    } options;
#endif
    int directory, archive, files[16];
    const char *catalog;
    bool locale_menu_font;
    uint32_t track_offsets[NK2_TRACK_COUNT], loaded_track;
    const Nk2TrackResource *pending_track;
    uint32_t head;
    uint32_t session_listener, session_user;
    bool ambient;
#ifdef NK2_PLAY_AUDIO
    uint32_t audio_loop, audio_timer, timer_callback, timer_user, queue_callbacks;
    uint32_t enqueued, first_signal, audio_mix_seen;
    uint32_t audio_generation, callbacks_at_start;
    uint64_t audio_assets[2][64];
    unsigned audio_asset_count[2];
    uint8_t *wave;
    unsigned wave_bytes, wave_start;
    bool wave_done, race_audio;
    double audio_fire, audio_interval;
    bool audio_timer_active, session_active, media_category;
    struct {
        bool trial, observed, in_callback;
        uint32_t stack, generation, extra_callbacks, menu, first_present;
        int xruns;
        int64_t last_pump, max_gap;
        unsigned copies;
    } loading_audio;
#endif
    uint32_t mutex_address, uploads;
    bool mutex_locked;
    uint32_t frame, draws, presentations, last_presented_frame, delegate, selector, timer, varied_pixels;
    Nk2ClientArray arrays[11];
    unsigned client_unit;
    Nk2IndexTrial *index_trial;
    Nk2PvrtcUploader *texture_uploader;
    bool texture_chain_pending;
#ifdef NK2_GRAPHICS_086
    GLuint ground_textures[64];
    GLuint tropy_mask,juiced_clock_frame;
#endif
#if defined(NK2_GRAPHICS_086) || defined(NK2_FAULT_TRACE)
    GLuint crate_textures[4];
#endif
#ifdef NK2_GRAPHICS_086
    unsigned ground_texture_count;
#endif
    bool visible, first_visible, dialog;
    uint32_t menu_started, race_started_at;
#ifdef NK2_TUNNEL_WITNESS
    struct Nk2TunnelWitness *tunnel_witness;
    uint32_t tunnel_engine;
    unsigned tunnel_witness_id;
#endif
#ifdef NK2_FAULT_TRACE
    unsigned draw_trace_frame, draw_trace_skip, draw_trace_texture, draw_trace_ordinal, draw_trace_present;
    unsigned graphics_burst, graphics_burst_count, graphics_burst_saved;
    unsigned graphics_burst_last, clock_mask_pending;
    bool draw_trace_blue, draw_trace_purple, legacy_ground_filter, legacy_clock_mask;
    int32_t draw_trace_distance, scan_distance;
    unsigned scan_lap, scan_id;
    struct Nk2TunnelScan *tunnel_scan;
    unsigned crate_scan_id, crate_sampler_trial;
    GLuint crate_marker;
    uint8_t crate_guest_tail[4][4];
    bool crate_guest_tail_ready[4];
    struct Nk2CrateScan *crate_scan;
    int graphics_pilot_offset;
    unsigned clock_mask_samples;
    unsigned crate_draw_samples[4];
    bool audio_trace;
    uint32_t trace_audio_generation;
    int trace_xruns;
    int64_t trace_last_pump;
#endif
    bool diagnostics, inspect_pixels, observe_race, periodic_frames, texture_profile;
#ifdef NK2_HUD_24
    GLuint hd_font_names[16];
    unsigned hd_font_count;
    GLuint start_glow_texture;
#endif
#ifdef NK2_HUD_25
    bool rendered_time_effect;
#endif
#ifdef NK2_HUD_RANK_TRIAL
    GLuint race_rank_texture;
    GLuint race_portraits[20], race_portrait_bubbles[2];
    uint32_t portrait_bubble_frame;
    uint64_t portrait_bubble_draw;
    bool portrait_scale_logged;
    bool race_rank_logged;
#endif
    struct {
        uint32_t owner, cart, type, lifetime, revolutions, remaining, tick, frame;
        int32_t before, current, presented;
        bool ready;
    } masks[8];
    uint32_t mask_fraction, mask_tick, mask_clock;
    unsigned mask_samples, mask_changes;
    unsigned collectible_samples;
    struct {
        uint32_t owner, tick, frame;
        int32_t previous, current;
        bool ready;
    } wheel_angles[2][8];
    unsigned wheel_samples, effect_cover_samples;
    struct {
        uint32_t owner, clip, tick, frame, size, layout;
        uint8_t previous[4096], current[4096];
        bool ready;
    } rider_poses[8];
    uint32_t pose_owner, pose_clip, pose_scratch;
    unsigned pose_samples;
    struct {
        uint32_t owner, emitter, tick, frame, count, channels;
        uint32_t previous[160], current[160];
        bool ready;
    } crate_particles[16];
    uint32_t crate_scratch, crate_effect_samples;
    unsigned crate_samples;
    unsigned texture_draw_frame, texture_draw_samples;
#ifdef NK2_RASTER_3
    unsigned texture_menu_frame, texture_menu_id;
#ifdef NK2_FAULT_TRACE
    bool capture_sprite_uploads;
#endif
#endif
    struct {
        int extent;
        bool reported_logical_width, reported_checker;
        uint32_t carousel[8];
        uint32_t cup_scroll;
        unsigned cup_pointer, cup_y;
        bool adjust_carousel_fade[8];
        unsigned carousel_count, paint_reports;
        unsigned reported_selection;
#ifdef NK2_HUD_25
        uint32_t item_button;
        int item_anchor;
#endif
#ifdef NK2_CAROUSEL_OPACITY
        unsigned opaque_menu;
        uint32_t icon;
        Nk2CardPaint card;
        bool recolor;
        GLfixed original_color[4], card_color[4];
#ifdef NK2_FAULT_TRACE
        unsigned probe, probe_menu, probe_frame, probe_order;
        int32_t probe_offset;
        GLuint probe_flags[16];
        unsigned probe_flag_count;
#endif
#endif
    } wide;
    struct {
        GLfixed matrix[16];
        GLint viewport[4], scissor[4], clip;
        unsigned target_present, calls, states;
    } projection_sample;
    int64_t gl_check_ns;
    unsigned gl_checks;
    struct {
        uint64_t indices, scan_ns, driver_ns, driver_cpu_ns, sample_ns, prefix_bytes, span_bytes, slowest_ns;
        unsigned calls, consecutive, reused, too_large, max_count, slow_count, slow_first, slow_last;
    } index_stats;
    struct IndexSample { uint32_t address, size; uint8_t *copy; } index_samples[256];
    int64_t interval_ns;
    pthread_mutex_t guest_mutex;
} Context;

static uint8_t *span(Context *c, uint32_t addr, unsigned len, bool readonly) {
    if (c->runtime->memory.size > ram_size && len <= 65536 && addr-0xffff0000u <= 65536-len)
        return c->state->bytes+c->runtime->memory.size+(addr-0xffff0000u);
    if (len <= 4096 && addr - 0xfffff000u <= 4096-len)
        return c->state->bytes + 0x2000 + (addr - 0xfffff000u);
    if (len <= 65536 && addr - 0x1c7000u <= 65536-len)
        return c->state->bytes + 0x5000 + (addr - 0x1c7000u);
    if (readonly && len <= sizeof nk2_context_text && addr - 0x1000u <= sizeof nk2_context_text-len)
        return nk2_context_text + (addr - 0x1000u);
    return nk2_guest_span(&c->runtime->memory, addr, len);
}

#ifdef NK2_GRAPHICS_OPTIONS
#include "graphics_options.inc"
#endif

static bool string_at(Context *c, uint32_t addr, char *out, unsigned capacity) {
    for (unsigned i=0; i<capacity && addr <= UINT32_MAX-i; ++i) {
        const uint8_t *p = span(c, addr+i, 1, true);
        if (!p) return false;
        out[i] = (char)*p;
        if (!*p) return true;
    }
    return false;
}

static const char *import_name(uint32_t pc) {
    switch (pc) {
#include "context_imports.inc"
    default: return NULL;
    }
}

static bool path_string(Context *c, const char *name, uint32_t *r) {
    char input[512], left[512], right[512], joined[1024];
    if (!strcmp(name, "_getenv")) {
        if (!string_at(c, r[0], input, sizeof input)) return false;
        if (!strcmp(input, "FUSEAPPPATH")) r[0] = ram_base + 0x1000;
        else if (!strcmp(input, "FUSEAPP_SAVEPATH")) r[0] = ram_base + 0x1040;
        else return false;
        return true;
    }
    if (!string_at(c, r[1], input, sizeof input)) return false;
    const char *value = input;
    bool format = !strcmp(name, "_sprintf");
    if (format) {
        if (strcmp(input,"%s%s") || !string_at(c,r[2],left,sizeof left) ||
            !string_at(c,r[3],right,sizeof right)) return false;
        int count = snprintf(joined, sizeof joined, "%s%s", left, right);
        if (count < 0 || (size_t)count >= sizeof joined) return false;
        value = joined;
    }
    size_t length = strlen(value);
    uint8_t *out = span(c,r[0],length+1,false);
    if (!out) return false;
    memcpy(out,value,length+1);
    if (format) r[0] = length;
    return true;
}

// Resolve each component under the current save slot, without following symlinks.
// A missing parent is an ordinary guest filesystem error.
static bool save_parent(int root, char **leaf, int *parent) {
    char *base=*leaf;
    *parent=-1;
    int dir=dup(root);
    if (dir<0) return false;
    for (;;) {
        char *next=strchr(base,'/');
        if (next) *next=0;
        if (!*base || !strcmp(base,".") || !strcmp(base,"..")) { close(dir); return false; }
        if (!next) break;
        int child=openat(dir,base,O_DIRECTORY|O_RDONLY|O_NOFOLLOW|O_CLOEXEC);
        close(dir);
        if (child<0) return true;
        dir=child;
        base=next+1;
    }
    *parent=dir;
    *leaf=base;
    return true;
}

static bool file_service(Context *c, const char *name, uint32_t *r) {
    if (!strcmp(name,"_open") || !strcmp(name,"_mkdir")) {
        char path[512];
        if (!string_at(c,r[0],path,sizeof path)) return false;
        bool directory=!strcmp(name,"_mkdir");
        uint32_t flags = r[1];
        r[0] = UINT32_MAX;
        if (!directory && !strncmp(path,"/bundle/",8) && flags == 0) {
            const char *override=NULL;
            char font_path[512];
            if (c->catalog && c->catalog[0]) {
                if (!strcmp(path,"/bundle/data/lang/lang.bin")) override=c->catalog;
                else if (!strcasecmp(path,"/bundle/data/fonts/font_menu.fnt") ||
                         !strcasecmp(path,"/bundle/data/fonts/font_plain.fnt") ||
                         !strcasecmp(path,"/bundle/data/fonts/font_tiny.fnt") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Menu/help_gyro_controls.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Menu/help_touch_controls.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Menu/LegalSplash.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Menu/MainMenuTop.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Menu/MainMenuBottom.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Menu/TextContainer.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Menu/StatsAndCartFrame.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Hud/position_st.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Hud/position_nd.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Hud/position_rd.png") ||
                         !strcasecmp(path,"/bundle/data/Graphics/Hud/position_th.png") ||
                         !strcasecmp(path,"/bundle/data/System/database.xml")) {
                    const char *parent=strrchr(c->catalog,'/');
                    if (parent && (size_t)(parent-c->catalog)<sizeof font_path-32) {
                        snprintf(font_path,sizeof font_path,"%.*s/%s",(int)(parent-c->catalog),c->catalog,strrchr(path,'/')+1);
                        override=font_path;
                    }
                }
            }
            if (override) {
                for (unsigned slot=0;slot<16;++slot) if (c->files[slot]<0) {
                    int fd=open(override,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
                    if (fd>=0) {
                        c->files[slot]=fd;
                        r[0]=slot+4;
                        if (override==c->catalog) __android_log_print(ANDROID_LOG_INFO,"NK2Manager","locale_catalog_open=1");
                        else {
                            const char *member=strrchr(path,'/')+1;
                            if (!strcmp(member,"font_menu.fnt")) c->locale_menu_font=true;
                            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","locale_resource_open=%s",member);
                        }
                    }
                    break;
                }
            }
            const char *extension=strrchr(path,'.');
            if (extension && !strcasecmp(extension,".trk")) c->loaded_track=0;
            return true;
        }
        const char *documents = nk2_cold_inputs ? "/Documents/" : "/docs/";
        size_t prefix = strlen(documents);
        if (directory && !strncmp(path,documents,prefix-1) &&
            (!path[prefix-1] || !strcmp(path+prefix-1,"/"))) return true;
        if (strncmp(path,documents,prefix)) return false;
        char *base = path+prefix;
        bool save_root = !*base;
        if (strchr(base,'\\') || (save_root && (directory || flags))) return false;
        if (directory) {
            size_t length=strlen(base);
            if (base[length-1]=='/') base[length-1]=0;
            int dir;
            if (!save_parent(c->directory,&base,&dir)) return false;
            if (dir>=0) {
                r[0]=(uint32_t)mkdirat(dir,base,0700);
                if (c->observe_race || c->diagnostics)
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","save_mkdir=%s result=%d frame=%u",
                                        base,(int32_t)r[0],c->frame);
                close(dir);
            }
            return true;
        }
        int mode = O_NOFOLLOW | O_CLOEXEC;
        switch (flags) {
        case 0: mode |= O_RDONLY; break;
        case 513: mode |= O_CREAT|O_WRONLY; break;
        case 1537: mode |= O_CREAT|O_WRONLY|O_TRUNC; break;
        default: return false;
        }
        for (unsigned i=0; i<16; ++i) if (c->files[i] < 0) {
            int fd;
            if (save_root) {
                // PFile can open the Documents directory itself in read-only mode.
                fd = openat(c->directory,".",mode|O_DIRECTORY);
            } else {
                int dir;
                if (!save_parent(c->directory,&base,&dir)) return false;
                if (dir<0) return true;
                fd = openat(dir,base,mode,0600);
                close(dir);
            }
            if (fd >= 0) { c->files[i] = fd; r[0] = i+4; }
            break;
        }
        return true;
    }
    unsigned slot = r[0] - 4;
    bool volume = r[0]==3;
    if (!volume && (slot >= 16 || c->files[slot] < 0)) return false;
    int fd = volume ? c->archive : c->files[slot];
    if (fd < 0) return false;
    if (!strcmp(name,"_lseek")) {
        int64_t offset = (int64_t)(int32_t)r[2]*INT64_C(4294967296)+r[1];
        if (r[3]>SEEK_END) return false;
        uint64_t pos = (uint64_t)lseek(fd,offset,(int)r[3]);
        if (volume) {
            c->pending_track=NULL;
            if (pos && pos<=UINT32_MAX) {
                for (unsigned i=0;i<NK2_TRACK_COUNT;++i) if (pos==c->track_offsets[i]) {
                    c->pending_track=&nk2_tracks[i];
                    break;
                }
            }
        }
        r[0]=(uint32_t)pos;
        r[1]=(uint32_t)(pos>>32);
        return true;
    }
    if (!strcmp(name,"_close")) {
        if (volume) c->archive = -1; else c->files[slot] = -1;
        r[0] = close(fd);
        return true;
    }
    if (!strcmp(name,"_fstat")) {
        struct stat st;
        uint8_t *out = span(c,r[1],108,false);
        if (!out || r[14] != 0x12d9d0) return false;
        r[0] = fstat(fd,&st);
        if (!r[0]) {
            int64_t bytes = st.st_size;
            memset(out,0,108);
            memcpy(out+60,&bytes,sizeof bytes);
        }
        return true;
    }
    bool writing = !strcmp(name,"_write");
    if ((writing && volume) || (!writing && strcmp(name,"_read"))) return false;
    uint8_t *buffer = span(c,r[1],r[2],writing);
    if (!buffer) return false;
    ssize_t count;
    do { count = writing ? write(fd,buffer,r[2]) : read(fd,buffer,r[2]); } while (count < 0 && errno==EINTR);
    if (volume && c->pending_track) {
        const Nk2TrackResource *track=c->pending_track;
        c->loaded_track=count>=4 && nk2_read_le32(buffer)==track->first_word ? track->key : 0;
        if (c->loaded_track && (c->observe_race || c->diagnostics))
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","course_resource_read=%s pvfs=%08x",track->name,track->key);
        c->pending_track=NULL;
    }
    r[0] = (uint32_t)count;
    return true;
}

#ifdef NK2_PLAY_AUDIO
#include "play_audio_services.inc"
#endif
static bool audio_service(Context *c, const char *name, uint32_t *r) {
    Nk3Runtime *rt = c->runtime;
    if (!strcmp(name,"_AudioSessionInitialize")) {
        if (r[0] || r[1] || !r[2] || c->session_listener) return false;
        c->session_listener = r[2];
        c->session_user = r[3];
        r[0] = 0;
        return true;
    }
    if (!strcmp(name,"_AudioSessionSetProperty")) {
        const uint8_t *val = span(c,r[2],4,true);
        if (!val || !c->session_listener || r[0]!=0x61636174 || r[1]!=4) return false;
        uint32_t category=nk2_read_le32(val);
#ifdef NK2_PLAY_AUDIO
        if (category!=0x616d6269 && category!=0x6d656469) return false;
        c->media_category=category==0x6d656469;
        if (!nk2_set_media_focus(c->display,c->media_category && c->session_active)) {
            r[0]=0x21696e74;  // '!int', session activation denied by another application.
            return true;
        }
#else
        if (category!=0x616d6269) return false;
#endif
        if (rt->queue.pcm.stream) {
            if (AAudioStream_getSharingMode(rt->queue.pcm.stream)!=AAUDIO_SHARING_MODE_SHARED) return false;
        } else if (!c->ambient) {
            // A subsequent Start sets the category before AudioRestart recreates its disposed queue.
            return false;
        }
        c->ambient = true;
        r[0] = 0;
        return true;
    }
    const uint32_t scratch_addr = ram_base+0x15000;
    uint8_t *scratch = span(c,scratch_addr,104,false);
    Nk2GuestCall call = {{r[0],r[1],r[2],r[3]}, scratch_addr};
    Nk3Service op;
    uint32_t target;
    if (!scratch) return false;
#ifdef NK2_PLAY_AUDIO
    if (strcmp(name,"_AudioQueueNewOutput") && strcmp(name,"_AudioQueueAllocateBuffer"))
        return play_audio_service(c,name,r);
#endif
    if (!strcmp(name,"_AudioQueueNewOutput")) {
        const uint8_t *extra = span(c,r[13],12,true);
        const uint8_t *format = span(c,r[0],36,true);
        if (!extra || !format) return false;
        target = nk2_read_le32(extra+8);
        memcpy(scratch,extra,8);
        nk3_put_word(scratch+8,scratch_addr+32);
        memcpy(scratch+64,format,36);
        nk3_put_word(scratch+100,0);
        call.r[0] = scratch_addr+64;
        op = NK3_QUEUE_NEW;
    } else if (!strcmp(name,"_AudioQueueAllocateBuffer")) {
        target = r[2];
        call.r[2] = scratch_addr+32;
        op = NK3_QUEUE_ALLOC;
    } else return false;
    uint8_t *out = span(c,target,4,false);
    if (!out || nk3_audio_call(rt,&call,op)!=NK2_OK) return false;
    memcpy(out,scratch+32,4);
    r[0] = call.r[0];
    return true;
}

static bool service(Context *c, const char *name, uint32_t *r) {
    if (!strcmp(name,"_pthread_mutex_lock") || !strcmp(name,"_pthread_mutex_unlock")) {
        if (!span(c,r[0],44,false) || (c->mutex_address && c->mutex_address!=r[0])) return false;
        c->mutex_address = r[0];
        bool lock = !strcmp(name,"_pthread_mutex_lock");
        if (c->mutex_locked==lock) return false;
        int rc = lock ? pthread_mutex_trylock(&c->guest_mutex) : pthread_mutex_unlock(&c->guest_mutex);
        if (rc) return false;
        c->mutex_locked = lock;
        r[0]=0;
        return true;
    }
    if (!strcmp(name,"_strtod")) {
        char input[1024], *end;
        if (!string_at(c,r[0],input,sizeof input)) return false;
        double value = strtod(input,&end);
        if (r[1]) {
            uint8_t *p = span(c,r[1],4,false);
            if (!p) return false;
            nk3_put_word(p,r[0]+(uint32_t)(end-input));
        }
        memcpy(r,&value,sizeof value);
        return true;
    }
    if (!strcmp(name,"___divdi3")) {
        int64_t a,b,quotient;
        memcpy(&a,r,8);
        memcpy(&b,r+2,8);
        if (!b) return false;
        quotient = (a==INT64_MIN && b==-1) ? INT64_MIN : a/b;
        memcpy(r,&quotient,8);
        return true;
    }
    if (!strcmp(name,"___udivsi3") || !strcmp(name,"___divsi3")) {
        if (!r[1]) return false;
        if (!strcmp(name,"___udivsi3")) r[0] /= r[1];
        else r[0]=(uint32_t)((int64_t)(int32_t)r[0]/(int32_t)r[1]);
        return true;
    }
    if (!strncmp(name,"_Audio",6)) return audio_service(c,name,r);
#ifdef NK2_PLAY_AUDIO
    if (!strncmp(name,"_CF",3)) return play_audio_service(c,name,r);
#endif
    if (!strcmp(name,"_time")) {
        time_t seconds=time(NULL);
        uint32_t result=seconds<INT32_MIN || seconds>INT32_MAX ? UINT32_MAX : (uint32_t)seconds;
        if (r[0]) {
            uint8_t *out=span(c,r[0],4,false);
            if (!out) return false;
            nk3_put_word(out,result);
        }
        r[0]=result;
        return true;
    }
    if (!strcmp(name,"_gettimeofday")) {
        struct timeval tv;
        uint8_t *out = span(c,r[0],8,false);
        if (!out || r[1] || gettimeofday(&tv,NULL)) return false;
        nk3_put_word(out,(uint32_t)tv.tv_sec);
        nk3_put_word(out+4,(uint32_t)tv.tv_usec);
        r[0] = 0;
        return true;
    }
    if (!strcmp(name,"_getenv") || !strcmp(name,"_strcpy") || !strcmp(name,"_sprintf"))
        return path_string(c,name,r);
    if (!strcmp(name,"__Unwind_SjLj_Register") || !strcmp(name,"__Unwind_SjLj_Unregister")) {
        uint8_t *frame = span(c,r[0],44,false);
        if (!frame || nk2_read_le32(frame+24) != nk2_image_word(c->state, 0x1c7038)) return false;
        if (!strcmp(name,"__Unwind_SjLj_Register")) {
            if (r[0] == c->head) return false;
            nk3_put_word(frame,c->head);
            c->head = r[0];
        } else {
            if (c->head != r[0]) return false;
            c->head = nk2_read_le32(frame);
        }
        return true;
    }
    if (!strcmp(name,"_malloc")) {
        if (r[0] > UINT32_MAX-15) return false;
        uint32_t size = r[0];
        r[0] = nk3_alloc(c->runtime,(size+15)&~15u);
        if (!r[0]) {
            const uint8_t *caller = span(c,r[13]+4,4,true);
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","allocation=%u top=%x capacity=%zx caller=%x",
                                size,c->runtime->heap_top,c->runtime->memory.size,caller?nk2_read_le32(caller):0);
        }
        return r[0]!=0;
    }
    if (!strcmp(name,"_free")) return nk3_free(c->runtime,r[0]);
    if (!strcmp(name,"___modsi3")) {
        if (!r[1]) return false;
        r[0]=(uint32_t)((int64_t)(int32_t)r[0] % (int32_t)r[1]);
        return true;
    }
    if (!strcmp(name,"___umodsi3")) {
        if (!r[1]) return false;
        r[0] %= r[1];
        return true;
    }
    if (!strcmp(name,"_memset") || !strcmp(name,"_memcpy")) {
        uint8_t *dest = span(c,r[0],r[2],false);
        if (!dest) return false;
        if (!strcmp(name,"_memset")) memset(dest,r[1],r[2]);
        else {
            const uint8_t *src = span(c,r[1],r[2],true);
            if (!src) return false;
            memmove(dest,src,r[2]);
        }
        return true;
    }
    if (!strcmp(name,"_socket") && r[0]==2 && r[1]==2 && r[2]==0) {
        /* Darwin AF_INET/SOCK_DGRAM. The offline APK has no INTERNET permission. */
        int fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
        if (fd>=0) {
            close(fd);
            return false; /* No guest networking backend for a permitted socket yet. */
        }
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","network_socket_errno=%d lr=%x",errno,r[14]);
        r[0]=UINT32_MAX;
        return true;
    }
    if (r[0]==UINT32_MAX && (!strcmp(name,"_ioctl") || !strcmp(name,"_close"))) {
        errno=EBADF;
        return true; /* The guest already has the POSIX error return in r0. */
    }
    return file_service(c,name,r);
}

static const char *engine_import(uint32_t pc) {
    switch (pc) {
#include "engine_imports.inc"
    default: return NULL;
    }
}

static int64_t monotonic_ns(void);

static unsigned sample_indices(Context *c, const uint8_t *data, uint32_t guest, unsigned count,
                               unsigned width, unsigned last) {
    unsigned bytes=count*width;
    unsigned low=last;
    ++c->index_stats.calls;
    c->index_stats.indices+=count;
    if (count>c->index_stats.max_count) c->index_stats.max_count=count;
    if (count) {
        unsigned first=data[0] | (width==2 ? (unsigned)data[1]<<8 : 0);
        bool consecutive=true;
        low=first;
        for (unsigned j=1;j<count;++j) {
            unsigned index=data[j*width] | (width==2 ? (unsigned)data[j*width+1]<<8 : 0);
            if (index<low) low=index;
            if (index!=first+j) consecutive=false;
        }
        c->index_stats.consecutive+=consecutive;
        for (unsigned i=0;i<11;++i) if (!i || c->arrays[i].enabled) {
            c->index_stats.prefix_bytes+=(uint64_t)low*c->arrays[i].stride;
            c->index_stats.span_bytes+=(uint64_t)(last-low)*c->arrays[i].stride+c->arrays[i].width;
        }
    }
    // These samples quantify exact byte reuse. Nothing draws from the samples.
    if (!bytes || bytes>8192) { ++c->index_stats.too_large; return low; }
    struct IndexSample *slot=&c->index_samples[((guest>>3)^(guest>>11)^bytes)&255];
    if (slot->copy && slot->address==guest && slot->size==bytes && !memcmp(slot->copy,data,bytes)) {
        ++c->index_stats.reused;
        return low;
    }
    if (slot->size!=bytes || !slot->copy) {
        uint8_t *copy=realloc(slot->copy,bytes);
        if (!copy) return low;
        slot->copy=copy;
    }
    memcpy(slot->copy,data,bytes);
    slot->address=guest;
    slot->size=bytes;
    return low;
}

// Sample one original race frame during frame diagnostics. The Android window
// is drawn in a different context; these values belong to the guest draw.
static void observe_draw_projection(Context *c,uint32_t caller) {
    GLfixed matrix[16];
    GLint viewport[4],scissor[4];
    GLint clip=glIsEnabled(GL_SCISSOR_TEST);
    glGetFixedv(GL_PROJECTION_MATRIX,matrix);
    glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_SCISSOR_BOX,scissor);
    unsigned call=++c->projection_sample.calls;
    if (call>1 && clip==c->projection_sample.clip &&
        !memcmp(matrix,c->projection_sample.matrix,sizeof matrix) &&
        !memcmp(viewport,c->projection_sample.viewport,sizeof viewport) &&
        !memcmp(scissor,c->projection_sample.scissor,sizeof scissor)) return;
    ++c->projection_sample.states;
    c->projection_sample.clip=clip;
    memcpy(c->projection_sample.matrix,matrix,sizeof matrix);
    memcpy(c->projection_sample.viewport,viewport,sizeof viewport);
    memcpy(c->projection_sample.scissor,scissor,sizeof scissor);
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "projection_sample=%u draw=%u lr=%x viewport=%d,%d,%d,%d scissor=%d,%d,%d,%d enabled=%d "
        "matrix=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
        c->projection_sample.target_present,call,caller,viewport[0],viewport[1],viewport[2],viewport[3],
        scissor[0],scissor[1],scissor[2],scissor[3],clip,
        matrix[0],matrix[1],matrix[2],matrix[3],matrix[4],matrix[5],matrix[6],matrix[7],
        matrix[8],matrix[9],matrix[10],matrix[11],matrix[12],matrix[13],matrix[14],matrix[15]);
}

#ifdef NK2_INTERACTIVE
static void report_wide_projection(Context *c,const uint32_t *r) {
    if (c->wide.extent<=480) return;
    bool checker=r[14]==0x82be8;
    if (checker && c->wide.reported_checker) return;
    const uint8_t *projection=span(c,r[13]+(checker ? 196 : 20),64,true);
    if (!projection || nk2_read_le32(projection+44)!=UINT32_C(0xffff0000) || nk2_read_le32(projection+60)) return;
    if (checker) c->wide.reported_checker=true;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_native_projection=%s logical=%dx320 x=%d y=%d",
                        checker ? "menu" : "race",c->wide.extent,
                        (int32_t)nk2_read_le32(projection),(int32_t)nk2_read_le32(projection+20));
}

static bool decoded_texture(void *owner,const uint32_t words[8],const void *pixels) {
    Context *c=owner;
    return nk2_pvrtc_uploader_upload(c->texture_uploader,words,pixels)==NK2_OK;
}

static bool flush_texture_chain(Context *c) {
    if (!c->texture_chain_pending) return true;
    c->texture_chain_pending=false;
    return nk2_display_flush_atc(c->display,decoded_texture,c);
}

#ifdef NK2_GRAPHICS_086
#include "ground_sampler.inc"
#include "clock_mask.inc"
#include "crate_mip_tail.inc"
#ifdef NK2_FAULT_TRACE
static void crate_upload_witness(Context *c,const uint8_t *pixels,size_t length,
                                 unsigned level,unsigned width,unsigned height,GLenum format,GLenum type) {
    if (!c->texture_profile || !pixels) return;
    GLuint bound=(GLuint)texture_2d_binding();
    for (unsigned i=0;i<4;++i) if (bound && c->crate_textures[i]==bound) {
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "crate_mip family=%u texture=%u level=%u size=%ux%u format=%x type=%x bytes=%zu hash=%016llx frame=%u",
            i,bound,level,width,height,format,type,length,(unsigned long long)texture_payload_hash(pixels,length),c->frame);
    }
}

static void crate_draw_witness(Context *c,const uint32_t *r) {
    if (!c->texture_profile || !c->race_started_at || (c->frame-c->race_started_at)%30 ||
        r[1]>72 || !c->arrays[2].enabled) return;
    GLuint bound=(GLuint)texture_2d_binding();
    if (!bound) return;
    for (unsigned i=0;i<4;++i) if (c->crate_textures[i]==bound && c->crate_draw_samples[i]<80) {
        GLfixed model[16],tint[4],fog[4],threshold=0;
        GLint minification=0,magnification=0,wrap_s=0,wrap_t=0,environment=0,active=0,secondary=0;
        glGetFixedv(GL_MODELVIEW_MATRIX,model);
        glGetFixedv(GL_CURRENT_COLOR,tint);
        glGetFixedv(GL_FOG_COLOR,fog);
        glGetFixedv(GL_ALPHA_TEST_REF,&threshold);
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&minification);
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&magnification);
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,&wrap_s);
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,&wrap_t);
        glGetTexEnviv(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,&environment);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glActiveTexture(GL_TEXTURE1);
        if (glIsEnabled(GL_TEXTURE_2D)) glGetIntegerv(GL_TEXTURE_BINDING_2D,&secondary);
        glActiveTexture(active);
        ++c->crate_draw_samples[i];
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "crate_draw family=%u frame=%u texture=%u lr=%x depth_q16=%d min=%x mag=%x wrap=%x,%x env=%x unit=%x second=%d tint=%d,%d,%d,%d alpha_test=%d threshold=%d blending=%d fog=%d fog_rgb=%d,%d,%d",
            i,c->frame,bound,r[14],model[14],minification,magnification,wrap_s,wrap_t,environment,active,secondary,
            tint[0],tint[1],tint[2],tint[3],glIsEnabled(GL_ALPHA_TEST),threshold,glIsEnabled(GL_BLEND),
            glIsEnabled(GL_FOG),fog[0],fog[1],fog[2]);
        return;
    }
}
#endif
#endif

#ifdef NK2_HUD_24
static void forget_hd_font(Context *c,GLuint name) {
    for (unsigned i=0;i<c->hd_font_count;++i) if (c->hd_font_names[i]==name) {
        c->hd_font_names[i]=c->hd_font_names[--c->hd_font_count];
        return;
    }
}

static bool draw_start_glow(Context *c,const uint32_t *r,const void *indices) {
    if (!indices || r[0]!=GL_TRIANGLES || r[1]!=42 || r[14]!=0x10b938 || !c->start_glow_texture ||
        c->start_glow_texture!=(GLuint)texture_2d_binding() || !glIsEnabled(GL_DEPTH_TEST)) return false;
    // These seven translucent quads form the light bloom rather than the
    // lenses or casing. Compose the bloom without clipping it against the lamp.
    GLint depth_function=GL_LESS;
    GLboolean depth_write=GL_TRUE;
    glGetIntegerv(GL_DEPTH_FUNC,&depth_function);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    glDepthFunc(GL_ALWAYS);
    glDepthMask(GL_FALSE);
    glDrawElements(r[0],r[1],r[2],indices);
    glDepthMask(depth_write);
    glDepthFunc(depth_function);
    if (c->texture_profile && c->frame%60==0)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","start_glow_overlay=%u frame=%u",c->start_glow_texture,c->frame);
    return true;
}

static bool hd_font_is_bound(Context *c) {
    if (!c->hd_font_count) return false;
    GLuint name=(GLuint)texture_2d_binding();
    for (unsigned i=0;i<c->hd_font_count;++i) if (c->hd_font_names[i]==name) return true;
    return false;
}
#endif

#ifdef NK2_HUD_RANK_TRIAL
static void track_race_portrait(Context *c,GLuint texture,uint64_t hash) {
    // Selectors from the original HUD CharacterFaces and faceicon backgrounds.
    static const uint64_t portraits[]={
        0x01863e7e5efb99c7,0x09064d3b73be5345,0x0d25f46000e6f596,
        0x1368a87bacead702,0x14d094c97ea27bdb,0x1bff2a716f6a0fbd,
        0x263630761e8f62db,0x28528c2ca059e21c,0x3149e1bbb9ce47ff,
        0x34aa0578a2d867f4,0x3934c8da5d62f976,0x56ec862a49376bdd,
        0xa0363fdf5822f915,0xaa763c0d292e61cd,0xb1c301587364fdb3,
        0xc4f2f3358bcc0355,0xd39c5a670eb448ae,0xd54975e7772648fd,
    };
    for (unsigned i=0;i<sizeof c->race_portraits/sizeof *c->race_portraits;++i)
        if (c->race_portraits[i]==texture) c->race_portraits[i]=0;
    for (unsigned i=0;i<2;++i)
        if (c->race_portrait_bubbles[i]==texture) c->race_portrait_bubbles[i]=0;
    if (!texture) return;
    if (hash==UINT64_C(0x4718ee213dc27855)) c->race_portrait_bubbles[0]=texture;
    if (hash==UINT64_C(0xd52c646b2477f57c)) c->race_portrait_bubbles[1]=texture;
    for (unsigned i=0;i<sizeof portraits/sizeof *portraits;++i)
        if (hash==portraits[i]) c->race_portraits[i]=texture;
}

static bool draw_larger_race_portrait(Context *c,const uint32_t *r,uint64_t last) {
    const Nk2ClientArray *vertex=&c->arrays[0];
    if (!c->race_started_at || r[14]!=0x10bb60 || r[0]!=GL_TRIANGLE_FAN ||
        r[1]!=0 || r[2]!=4 || last!=3 || vertex->type!=GL_FIXED ||
        (vertex->components!=2 && vertex->components!=3)) return false;
    GLuint bound=(GLuint)texture_2d_binding();
    if (!bound) return false;
    if (bound==c->race_portrait_bubbles[0] || bound==c->race_portrait_bubbles[1]) {
        c->portrait_bubble_frame=c->frame;
        c->portrait_bubble_draw=c->draws;
        return false;
    }
    if (c->portrait_bubble_frame!=c->frame || c->portrait_bubble_draw+1!=c->draws) return false;
    bool portrait=false;
    for (unsigned i=0;i<sizeof c->race_portraits/sizeof *c->race_portraits;++i)
        if (c->race_portraits[i]==bound) { portrait=true; break; }
    if (!portrait) return false;
    GLfixed quad[4][3]={{0}};
    for (unsigned i=0;i<4;++i)
        memcpy(quad[i],vertex->source+i*vertex->stride,vertex->components*sizeof(GLfixed));
    for (unsigned axis=0;axis<2;++axis) {
        int64_t lo=quad[0][axis],hi=lo;
        for (unsigned i=1;i<4;++i) {
            if (quad[i][axis]<lo) lo=quad[i][axis];
            if (quad[i][axis]>hi) hi=quad[i][axis];
        }
        if (hi<=lo || lo<INT32_MIN/2 || hi>INT32_MAX/2) return false;
        int64_t center=(lo+hi)/2;
        for (unsigned i=0;i<4;++i) quad[i][axis]=center+3*(quad[i][axis]-center)/2;
    }
    glVertexPointer(vertex->components,GL_FIXED,sizeof quad[0],quad);
    glDrawArrays(r[0],r[1],r[2]);
    glVertexPointer(vertex->components,vertex->type,vertex->input_stride,vertex->source);
    if (!c->portrait_scale_logged) {
        c->portrait_scale_logged=true;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_portrait_scale=1.5 frame=%u texture=%u",c->frame,bound);
    }
    return true;
}

static bool draw_larger_race_rank(Context *c,const uint32_t *r,const void *indices,uint64_t last) {
    const Nk2ClientArray *vertex=&c->arrays[0];
    if (!c->race_started_at || !c->race_rank_texture || !indices || last!=3 ||
        c->wide.extent<=480 || nk2_raster_scale(c->display)<=1 ||
        r[14]!=0x10b938 || r[0]!=GL_TRIANGLES || r[1]!=6 ||
        vertex->type!=GL_FIXED || vertex->components!=2 ||
        c->race_rank_texture!=(GLuint)texture_2d_binding()) return false;

    GLfixed quad[4][2];
    for (unsigned i=0;i<4;++i)
        memcpy(quad[i],vertex->source+i*vertex->stride,sizeof quad[i]);
    GLfixed left=quad[0][0],right=left,top=quad[0][1],bottom=top;
    for (unsigned i=1;i<4;++i) {
        if (quad[i][0]<left) left=quad[i][0];
        if (quad[i][0]>right) right=quad[i][0];
        if (quad[i][1]>top) top=quad[i][1];
        if (quad[i][1]<bottom) bottom=quad[i][1];
    }
    // The font emits normalized, y-up coordinates. Limit the adjustment to
    // the upper-left race quad. UVs and the other arrays stay bound.
    if (left< -65536 || right> -42598 || top>65536 || bottom<32768 ||
        right<=left || top<=bottom) return false;
    GLfixed anchor_x=left+(right-left)/3;
    for (unsigned i=0;i<4;++i) {
        quad[i][0]=anchor_x+(quad[i][0]-anchor_x)*13/10;
        quad[i][1]=top+(quad[i][1]-top)*13/10;
    }

    // UILabel clips to the old glyph box. The enlarged quad stays inside
    // the HUD. Restore the guest clip and vertex pointer after this draw.
    GLboolean clipped=glIsEnabled(GL_SCISSOR_TEST);
    if (clipped) glDisable(GL_SCISSOR_TEST);
    glVertexPointer(2,GL_FIXED,0,quad);
    glDrawElements(r[0],r[1],r[2],indices);
    glVertexPointer(vertex->components,vertex->type,vertex->input_stride,vertex->source);
    if (clipped) glEnable(GL_SCISSOR_TEST);
    if (!c->race_rank_logged) {
        c->race_rank_logged=true;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "rank_hud_trial=130 frame=%u quad=%g,%g,%g,%g transformed=%g,%g,%g,%g",
            c->frame,left/65536.0,top/65536.0,right/65536.0,bottom/65536.0,
            (anchor_x+(left-anchor_x)*13/10)/65536.0,top/65536.0,
            (anchor_x+(right-anchor_x)*13/10)/65536.0,(top+(bottom-top)*13/10)/65536.0);
    }
    return true;
}
#endif

static void audit_texture_draw(Context *c,const uint32_t *r,bool indexed) {
    unsigned frame=c->frame-c->race_started_at;
    bool race_sample=c->race_started_at && (frame==89 || frame==90 || frame==360 || frame==720 || frame==1080);
#ifdef NK2_RASTER_3
    bool menu_sample=c->texture_menu_frame==c->frame && c->texture_menu_id;
    if (!race_sample && !menu_sample) return;
    if (menu_sample && c->texture_draw_frame!=c->frame)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","texture_menu=%u frame=%u",c->texture_menu_id,c->frame);
    if (menu_sample) frame=0;
#else
    if (!race_sample) return;
#endif
    if (c->texture_draw_frame!=c->frame) {
        c->texture_draw_frame=c->frame;
        c->texture_draw_samples=0;
    }
#ifdef NK2_RASTER_HD
    if (c->texture_draw_samples>=512) return;
#else
    if (c->texture_draw_samples>=40) return;
#endif
    GLint active=0, binding[2]={0}, min[2]={0}, mag[2]={0};
    GLboolean enabled[2];
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    for (unsigned i=0;i<2;++i) {
        glActiveTexture(GL_TEXTURE0+i);
        enabled[i]=glIsEnabled(GL_TEXTURE_2D);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding[i]);
        if (enabled[i] && binding[i]) {
            glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&min[i]);
            glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&mag[i]);
        }
    }
    glActiveTexture((GLenum)active);
    unsigned sample=++c->texture_draw_samples;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "texture_draw relative_frame=%u sample=%u caller=%x mode=%x count=%u texture=%d,%d enabled=%u,%u min=%x,%x mag=%x,%x vertex=%x uv=%x,%x normals=%u lighting=%u",
        frame,sample,r[14],r[0],indexed ? r[1] : r[2],binding[0],binding[1],enabled[0],enabled[1],
        min[0],min[1],mag[0],mag[1],c->arrays[0].ptr,c->arrays[2].ptr,c->arrays[3].ptr,
        c->arrays[10].enabled,glIsEnabled(GL_LIGHTING));
}

#ifdef NK2_FAULT_TRACE
// The guest color attachment is portrait. These bounds cover the upper strip of
// the landscape road and both sandy shoulders, excluding the HUD.
enum { trace_x=174, trace_y=146, trace_width=63, trace_height=456 };
static int trace_left(const Context *c) { return c->draw_trace_blue ? 10 : trace_x; }
static _Thread_local uint8_t trace_before[trace_width*trace_height*4];
static _Thread_local uint8_t trace_after[trace_width*trace_height*4];

typedef struct {
    GLint count, rect[4], viewport[4], color_array, fog, lighting, shade, env, draw;
    GLfloat projection[16], modelview[16], depth[2];
} Nk2DrawTraceHeader;

static void trace_array(const Nk2ClientArray *array,unsigned index,GLint count,GLfloat *output) {
    const uint8_t *data=array->source+(size_t)index*array->stride;
    for (GLint i=0;i<array->components && i<count;++i) {
        if (array->type==GL_FIXED) output[i]=(int32_t)nk2_read_le32(data+4*i)/65536.f;
        else if (array->type==GL_UNSIGNED_BYTE) output[i]=data[i]/255.f;
        else output[i]=(int8_t)data[i];
    }
}

static void trace_geometry(Context *c,const uint32_t *r,const uint8_t *indices,
                           const GLfloat projection[16],const GLfloat modelview[16]) {
    if (r[0]!=GL_TRIANGLES || r[1]>16384) return;
    Nk2DrawTraceHeader header={
        .count=r[1], .rect={trace_left(c),trace_y,trace_width,trace_height},
        .color_array=c->arrays[1].enabled, .fog=glIsEnabled(GL_FOG),
        .lighting=glIsEnabled(GL_LIGHTING), .draw=c->draw_trace_ordinal
    };
    glGetIntegerv(GL_VIEWPORT,header.viewport);
    glGetIntegerv(GL_SHADE_MODEL,&header.shade);
    glGetTexEnviv(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,&header.env);
    glGetFloatv(GL_DEPTH_RANGE,header.depth);
    memcpy(header.projection,projection,sizeof header.projection);
    memcpy(header.modelview,modelview,sizeof header.modelview);
    size_t bytes=sizeof header+2*sizeof trace_before+r[1]*11*sizeof(GLfloat);
    uint8_t *dump=malloc(bytes);
    if (!dump) return;
    memcpy(dump,&header,sizeof header);
    memcpy(dump+sizeof header,trace_before,sizeof trace_before);
    memcpy(dump+sizeof header+sizeof trace_before,trace_after,sizeof trace_after);
    GLfloat *vertices=(GLfloat *)(dump+sizeof header+2*sizeof trace_before);
    GLfloat color[4];
    glGetFloatv(GL_CURRENT_COLOR,color);
    unsigned size=r[2]==GL_UNSIGNED_BYTE ? 1 : 2;
    for (unsigned i=0;i<r[1];++i) {
        unsigned index=indices[i*size];
        if (size==2) index|=(unsigned)indices[i*size+1]<<8;
        GLfloat *out=vertices+i*11;
        GLfloat vertex[11]={0,0,0,1,0,0,0,1,1,1,1};
        memcpy(out,vertex,sizeof vertex);
        out[6]=index;
        memcpy(out+7,color,sizeof color);
        trace_array(&c->arrays[0],index,4,out);
        if (c->arrays[2].enabled) trace_array(&c->arrays[2],index,2,out+4);
        if (c->arrays[1].enabled) trace_array(&c->arrays[1],index,4,out+7);
    }
    if (!nk2_save_fault_draw(c->display,dump,bytes,c->draw_trace_frame,c->draw_trace_ordinal))
        __android_log_print(ANDROID_LOG_WARN,"NK2Manager","strip_geometry_save_failed=%u",c->draw_trace_ordinal);
    free(dump);
}

static bool trace_black(const uint8_t *pixel) {
    return pixel[0]<48 && pixel[1]<48 && pixel[2]<48;
}

static bool trace_blue(const uint8_t *pixel) {
    return pixel[2]>=112 && pixel[1]>=108 && pixel[1]>pixel[0]+36 && pixel[2]>pixel[0]+44;
}

static bool trace_purple(const uint8_t *pixel) {
    return pixel[2]>=72 && pixel[0]>pixel[1]+18 && pixel[2]>pixel[1]+18;
}

#include "tunnel_scan.inc"
#include "crate_scan.inc"

static void trace_draw(Context *c,const uint32_t *r,const uint8_t *indices) {
    glReadPixels(trace_left(c),trace_y,trace_width,trace_height,GL_RGBA,GL_UNSIGNED_BYTE,trace_after);
    unsigned darker=0, lighter=0, changed=0;
    unsigned xmin=trace_width,ymin=trace_height,xmax=0,ymax=0;
    bool (*matches)(const uint8_t *)=c->draw_trace_purple ? trace_purple :
        c->draw_trace_blue ? trace_blue : trace_black;
    for (unsigned y=0;y<trace_height;++y) for (unsigned x=0;x<trace_width;++x) {
        unsigned at=4*(y*trace_width+x);
        if (!memcmp(trace_before+at,trace_after+at,3)) continue;
        ++changed;
        bool before=matches(trace_before+at);
        bool after=matches(trace_after+at);
        if (before==after) continue;
        if (after) ++darker;
        else ++lighter;
        if (x<xmin) xmin=x;
        if (y<ymin) ymin=y;
        if (x>xmax) xmax=x;
        if (y>ymax) ymax=y;
    }
    if (!darker && !lighter && c->draw_trace_ordinal!=c->draw_trace_skip && !c->draw_trace_texture) return;
    GLint depth_func=0,texture[2]={0},active=0,src=0,dst=0,min[2]={0},cull=0,winding=0;
    GLfloat factor=0,units=0,projection[16],modelview[16];
    GLboolean write=GL_FALSE,enabled[2];
    glGetBooleanv(GL_DEPTH_WRITEMASK,&write);
    glGetIntegerv(GL_DEPTH_FUNC,&depth_func);
    glGetIntegerv(GL_CULL_FACE_MODE,&cull);
    glGetIntegerv(GL_FRONT_FACE,&winding);
    glGetIntegerv(GL_BLEND_SRC,&src);
    glGetIntegerv(GL_BLEND_DST,&dst);
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR,&factor);
    glGetFloatv(GL_POLYGON_OFFSET_UNITS,&units);
    glGetFloatv(GL_PROJECTION_MATRIX,projection);
    glGetFloatv(GL_MODELVIEW_MATRIX,modelview);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    for (unsigned i=0;i<2;++i) {
        glActiveTexture(GL_TEXTURE0+i);
        enabled[i]=glIsEnabled(GL_TEXTURE_2D);
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture[i]);
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&min[i]);
    }
    glActiveTexture(active);
    if (indices && c->draw_trace_texture && texture[0]==(GLint)c->draw_trace_texture)
        trace_geometry(c,r,indices,projection,modelview);
    if (!darker && !lighter && c->draw_trace_ordinal!=c->draw_trace_skip) return;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "strip_draw=%u frame=%u lr=%x indexed=%d mode=%x count=%u data=%x vertex=%x uv=%x,%x "
        "dark=%u light=%u changed=%u bounds=%u,%u,%u,%u depth=%d,%d,%x polygon=%d,%.5f,%.5f "
        "blend=%d,%x,%x alpha_test=%d cull=%d,%x,%x scissor=%d texture=%d,%d enabled=%d,%d min=%x,%x "
        "projection=%.8f,%.8f,%.8f,%.8f modelpos=%.5f,%.5f,%.5f skip=%u",
        c->draw_trace_ordinal,c->frame,r[14],indices!=NULL,r[0],indices?r[1]:r[2],indices?r[3]:r[1],
        c->arrays[0].ptr,c->arrays[2].ptr,c->arrays[3].ptr,darker,lighter,changed,
        trace_left(c)+xmin,trace_y+ymin,trace_left(c)+xmax,trace_y+ymax,glIsEnabled(GL_DEPTH_TEST),write,depth_func,
        glIsEnabled(GL_POLYGON_OFFSET_FILL),factor,units,glIsEnabled(GL_BLEND),src,dst,glIsEnabled(GL_ALPHA_TEST),
        glIsEnabled(GL_CULL_FACE),cull,winding,glIsEnabled(GL_SCISSOR_TEST),
        texture[0],texture[1],enabled[0],enabled[1],min[0],min[1],
        projection[0],projection[5],projection[10],projection[14],modelview[12],modelview[13],modelview[14],
        c->draw_trace_skip);
}
#endif
#endif

#include "tunnel_witness.inc"

#ifdef NK2_CAROUSEL_OPACITY
static uint32_t card_blit_image(Context *c,const uint32_t *r) {
    if (!c->wide.icon || r[14]!=0x10ab54) return 0;
    uint32_t frame=r[7], image=0;
    const uint32_t returns[]={0xf9c00,0xfa390,0x70c4};
    for (unsigned i=0;i<sizeof returns/sizeof *returns;++i) {
        const uint8_t *record=span(c,frame,8,true);
        if (!record || nk2_read_le32(record+4)!=returns[i]) return 0;
        if (i==2) {
            // The rectangle blitter saved UIImage::render's r4 (this).
            const uint8_t *saved=frame>=12 ? span(c,frame-12,4,true) : NULL;
            if (!saved) return 0;
            image=nk2_read_le32(saved);
        }
        frame=nk2_read_le32(record);
    }
    const uint8_t *record=frame>=12 ? span(c,frame-12,20,true) : NULL;
    if (!record || nk2_read_le32(record)!=c->wide.icon) return 0;
    uint32_t caller=nk2_read_le32(record+16);
    if ((caller==0x6d528 && image==c->wide.icon+104) ||
        (caller==0x6d53c && image==c->wide.icon+228)) return image;
    return 0;
}

static void prepare_carousel_color(Context *c,const uint32_t *r) {
    c->wide.recolor=false;
#ifdef NK2_FAULT_TRACE
    if (c->wide.probe==1) return;
#endif
    Nk2CardPaint paint=c->wide.card;
    if (paint.shade==0x10000 || !paint.visibility || !r[3]) return;
    uint32_t image=card_blit_image(c,r);
    const uint8_t *base=image ? span(c,image,0x5c,true) : NULL;
    uint32_t intrinsic=base ? nk2_read_le32(base+0x58) : UINT32_MAX;
    if (intrinsic>0x10000) return;
    for (unsigned i=0;i<3;++i) c->wide.card_color[i]=nk2_card_scale(r[i],paint.shade);
    c->wide.card_color[3]=nk2_card_scale(intrinsic,paint.visibility);
    memcpy(c->wide.original_color,r,sizeof c->wide.original_color);
    c->wide.recolor=true;
}

static bool apply_carousel_color(Context *c,const uint32_t *r) {
    if (!c->wide.opaque_menu || !c->wide.recolor || r[14]!=0x10bb60) return false;
    const uint8_t *frame=span(c,r[7],8,true);
    if (!frame || nk2_read_le32(frame+4)!=0xfa20c) return false;
    const GLfixed *rgba=c->wide.card_color;
    glColor4x(rgba[0],rgba[1],rgba[2],rgba[3]);
    c->wide.recolor=false;
    return true;
}

#ifdef NK2_FAULT_TRACE
static void probe_carousel_draw(Context *c,const uint32_t *r,bool corrected) {
    if (!c->wide.probe || !c->wide.probe_menu || c->frame%24) return;
    if (c->wide.probe_frame!=c->frame) {
        c->wide.probe_frame=c->frame;
        c->wide.probe_order=0;
    }
    ++c->wide.probe_order;
    uint32_t frame=r[7];
    const char *layer=NULL;
    for (unsigned depth=0;depth<12 && !layer;++depth) {
        const uint8_t *record=span(c,frame,8,true);
        if (!record) break;
        uint32_t caller=nk2_read_le32(record+4);
        if (caller==0x825fc || caller==0x82618) layer="flag";
        if (caller==0x6d528 || caller==0x6d53c) layer="card";
        frame=nk2_read_le32(record);
    }
    if (!layer && c->wide.probe_order>2) return;
    GLint src=0,dst=0,filter=0,env=0,texture=0,depth_func=0;
    GLfixed rgba[4]={0},alpha_ref=0;
    GLboolean depth_write=0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
    for (unsigned i=0;!layer && i<sizeof c->wide.probe_flags/sizeof *c->wide.probe_flags;++i)
        if (texture && c->wide.probe_flags[i]==(GLuint)texture) layer="flag";
    if (!layer) layer="background";
    glGetIntegerv(GL_BLEND_SRC,&src);
    glGetIntegerv(GL_BLEND_DST,&dst);
    glGetIntegerv(GL_DEPTH_FUNC,&depth_func);
    glGetTexEnviv(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,&env);
    glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,&filter);
    glGetFixedv(GL_CURRENT_COLOR,rgba);
    glGetFixedv(GL_ALPHA_TEST_REF,&alpha_ref);
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "carousel_layer menu=%u frame=%u order=%u layer=%s texture=%d min=%x env=%x blend=%d,%x,%x depth=%d,%d,%x alpha_test=%d,%d rgba=%d,%d,%d,%d offset_q16=%d corrected=%d",
        c->wide.probe_menu,c->frame,c->wide.probe_order,layer,texture,filter,env,glIsEnabled(GL_BLEND),
        src,dst,glIsEnabled(GL_DEPTH_TEST),depth_write,depth_func,glIsEnabled(GL_ALPHA_TEST),alpha_ref,
        rgba[0],rgba[1],rgba[2],rgba[3],c->wide.probe_offset,corrected);
}
#endif
#endif

static bool graphics(Context *c, const char *name, uint32_t *r) {
#ifdef NK2_INTERACTIVE
    if (c->texture_chain_pending && r[14]==0x10a2c4 && !strcmp(name,"_glGetError")) {
        // The original GLES wrapper checks each mip. Keep the real error query
        // while the verified source levels wait for an atomic texture upload.
        GLenum error=glGetError();
        if (error && !flush_texture_chain(c)) return false;
        r[0]=error;
        return true;
    }
    if (c->texture_chain_pending && strcmp(name,"_glCompressedTexImage2D") &&
        strcmp(name,"_glTexParameteri") && strcmp(name,"_glTexParameterx")) {
        // Sampler parameters don't inspect or change the texels of a pending chain.
        if (c->texture_profile)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","atc_chain_barrier=%s caller=%x",name,r[14]);
        if (!flush_texture_chain(c)) return false;
    }
#endif
    if (!strcmp(name,"_glGenTextures")) {
        uint8_t *out = span(c,r[1],4,false);
        if (!out || r[0]!=1) return false;
        GLuint id = 0;
        glGenTextures(1,&id);
        nk3_put_word(out,id);
#if defined(NK2_CAROUSEL_OPACITY) && defined(NK2_FAULT_TRACE)
        if (c->wide.probe) {
            const unsigned cap=sizeof c->wide.probe_flags/sizeof *c->wide.probe_flags;
            for (unsigned i=0;i<cap;++i)
                if (c->wide.probe_flags[i]==id) c->wide.probe_flags[i]=0;
            const uint8_t *frame=r[14]==0x10a90c ? span(c,r[7],8,true) : NULL;
            if (frame && nk2_read_le32(frame+4)==0x827bc)
                c->wide.probe_flags[c->wide.probe_flag_count++%cap]=id;
        }
#endif
    } else if (!strcmp(name,"_glDeleteTextures")) {
        if (r[0]!=1) return false;
        const uint8_t *p=span(c,r[1],4,true);
        if (!p) return false;
        GLuint id=nk2_read_le32(p);
#ifdef NK2_HUD_RANK_TRIAL
        if (id==c->race_rank_texture) c->race_rank_texture=0;
        track_race_portrait(c,id,0);
#endif
#ifdef NK2_HUD_24
        forget_hd_font(c,id);
        if (id==c->start_glow_texture) c->start_glow_texture=0;
#endif
#ifdef NK2_GRAPHICS_086
        forget_ground_texture(c,id);
        forget_crate_texture(c,id);
#endif
#ifdef NK2_TUNNEL_WITNESS
        tunnel_delete(c,id);
#endif
        glDeleteTextures(1,&id);
        if (c->texture_profile)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","texture_deleted=%u frame=%u",id,c->frame);
    } else if (!strcmp(name,"_glBindTexture")) {
#ifdef NK2_TUNNEL_WITNESS
        tunnel_bind(c,r[0],r[1]);
#endif
        glBindTexture(r[0],r[1]);
    } else if (!strcmp(name,"_glTexImage2D")) {
        const uint8_t *extra = span(c,r[13],20,true);
        if (!extra || r[0]!=GL_TEXTURE_2D || r[1]>INT32_MAX || !r[3] || r[3]>INT32_MAX) return false;
        uint32_t height = nk2_read_le32(extra);
        GLenum type=nk2_read_le32(extra+12);
        GLenum fmt=nk2_read_le32(extra+8);
        unsigned bytes=0;
        if (type==GL_UNSIGNED_BYTE) {
            switch (fmt) {
            case GL_RGBA: bytes=4; break;
            case GL_RGB: bytes=3; break;
            case GL_LUMINANCE_ALPHA: bytes=2; break;
            case GL_LUMINANCE: case GL_ALPHA: bytes=1; break;
            }
        } else if ((fmt==GL_RGBA && (type==GL_UNSIGNED_SHORT_4_4_4_4 || type==GL_UNSIGNED_SHORT_5_5_5_1)) ||
                   (fmt==GL_RGB && type==GL_UNSIGNED_SHORT_5_6_5)) bytes=2;
        if (!bytes || !height || height>INT32_MAX || nk2_read_le32(extra+4) || fmt!=r[2]) return false;
        GLint alignment=0;
        glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
        if (alignment!=1 && alignment!=2 && alignment!=4 && alignment!=8) return false;
        uint64_t row=(uint64_t)r[3]*bytes;
        if (row>UINT32_MAX) return false;
        uint64_t stride=(row+alignment-1)&~(uint64_t)(alignment-1);
        uint64_t length=stride*(height-1)+row;
        if (length>UINT32_MAX) return false;
        uint32_t addr=nk2_read_le32(extra+16);
        const uint8_t *pixels=addr?span(c,addr,(uint32_t)length,true):NULL;
        if (addr && !pixels) return false;
#ifdef NK2_HUD_RANK_TRIAL
        if (!r[1] && r[14]==0x10a310 && r[3]==64 && height==64 &&
            fmt==GL_RGBA && type==GL_UNSIGNED_BYTE && pixels)
            track_race_portrait(c,(GLuint)texture_2d_binding(),texture_payload_hash(pixels,(size_t)length));
        if (!r[1] && r[14]==0x10a310 && r[3]==128 && height==256 &&
            type==GL_UNSIGNED_SHORT_4_4_4_4 && pixels &&
            texture_payload_hash(pixels,(size_t)length)==UINT64_C(0x53efee330ade4a3a))
            c->race_rank_texture=(GLuint)texture_2d_binding();
#endif
#if defined(NK2_RASTER_HD) && (defined(NK2_FAULT_TRACE) || defined(NK2_HUD_24))
        if (!r[1] && pixels && c->texture_profile) {
            unsigned texture=(unsigned)texture_2d_binding();
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "rgba_texture=%016llx size=%ux%u format=%x type=%x source_bytes=%llu texture=%d caller=%x",
                (unsigned long long)texture_payload_hash(pixels,(size_t)length),r[3],height,fmt,type,
                (unsigned long long)length,texture,r[14]);
#if defined(NK2_RASTER_3) && defined(NK2_FAULT_TRACE)
            if (c->capture_sprite_uploads && texture && texture<=512 && stride==row &&
                r[14]==0x10a310 && fmt==GL_RGBA && length<=4*1024*1024 &&
                (type==GL_UNSIGNED_BYTE || type==GL_UNSIGNED_SHORT_4_4_4_4) &&
                !nk2_save_fault_draw(c->display,pixels,(size_t)length,22091,texture))
                return false;
#endif
        }
#endif
#ifdef NK2_GRAPHICS_086
#ifdef NK2_FAULT_TRACE
        const uint8_t *guest_pixels=pixels;
#endif
        if (!r[1] || r[1]==6) {
            GLuint name=(GLuint)texture_2d_binding();
            pixels=crate_mip_tail(c,name,pixels,(size_t)length,r[1],r[3],height,fmt,type);
            if (!r[1]) forget_ground_texture(c,name);
#ifdef NK2_HUD_24
            if (!r[1]) forget_hd_font(c,name);
            if (!r[1] && name==c->start_glow_texture) c->start_glow_texture=0;
#endif
        }
#ifdef NK2_FAULT_TRACE
        if (c->crate_sampler_trial==3 && pixels!=guest_pixels) {
            for (unsigned i=0;i<sizeof crate_mip_tails/sizeof *crate_mip_tails;++i) {
                if (pixels!=crate_mip_tails[i].last_texel) continue;
                memcpy(c->crate_guest_tail[i],guest_pixels,4);
                c->crate_guest_tail_ready[i]=true;
            }
        }
        crate_upload_witness(c,pixels,(size_t)length,r[1],r[3],height,fmt,type);
#endif
#endif
#ifdef NK2_RASTER_HD
        bool base_only=false;
#ifdef NK2_HUD_25
        // Only use a single level for a page whose filter we can track.
        base_only=type==GL_UNSIGNED_SHORT_4_4_4_4 &&
                   c->hd_font_count<sizeof c->hd_font_names/sizeof *c->hd_font_names;
#endif
        if (!r[1] && fmt==GL_RGBA && stride==row && r[14]==0x10a310 &&
            nk2_display_submit_sprite(c->display,r[3],height,type,pixels,base_only)) {
#ifdef NK2_HUD_24
            // The guest's RGBA4444 font pages request GL_NEAREST for their
            // original bitmap. A successful HD replacement has isolated ink.
            if (type==GL_UNSIGNED_SHORT_4_4_4_4 && c->hd_font_count<sizeof c->hd_font_names/sizeof *c->hd_font_names) {
                c->hd_font_names[c->hd_font_count++]=(GLuint)texture_2d_binding();
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            }
#endif
            ++c->uploads;
            return true;
        }
#endif
        glTexImage2D(GL_TEXTURE_2D,r[1],fmt,r[3],height,0,fmt,type,pixels);
        ++c->uploads;
    } else if (!strcmp(name,"_glCompressedTexImage2D")) {
        const uint8_t *args=span(c,r[13],16,true);
        if (!args || r[0]!=GL_TEXTURE_2D) return false;
        uint32_t h=nk2_read_le32(args), len=nk2_read_le32(args+8);
        const uint8_t *data=span(c,nk2_read_le32(args+12),len,true);
        if (!data) return false;
#ifdef NK2_HUD_24
        if (!r[1] && c->hd_font_count) forget_hd_font(c,(GLuint)texture_2d_binding());
#endif
        if (r[2]==GL_PALETTE4_RGB5_A1_OES) {
#ifdef NK2_INTERACTIVE
            if (!flush_texture_chain(c)) return false;
#endif
            if (r[1] || !r[3] || !h || nk2_read_le32(args+4) || len!=32+((uint64_t)r[3]*h+1)/2) return false;
#ifdef NK2_GRAPHICS_086
            GLuint name=(GLuint)texture_2d_binding();
            forget_ground_texture(c,name);
            forget_crate_texture(c,name);
#ifdef NK2_HUD_24
            if (name==c->start_glow_texture) c->start_glow_texture=0;
#endif
#endif
            glCompressedTexImage2D(r[0],0,r[2],r[3],h,0,len,data);
        } else {
#ifdef NK2_INTERACTIVE
            uint32_t words[8]={r[0],r[1],r[2],r[3],h,nk2_read_le32(args+4),len,nk2_read_le32(args+12)};
            int64_t started=c->texture_profile ? monotonic_ns() : 0;
            Nk2AtcResult atc=nk2_display_submit_atc(c->display,words,data,decoded_texture,c);
            c->texture_chain_pending=atc==NK2_ATC_QUEUED;
            if (atc==NK2_ATC_ERROR || (atc==NK2_ATC_BYPASS && !decoded_texture(c,words,data))) return false;
#ifdef NK2_GRAPHICS_086
            uint64_t payload=(!r[1] || c->texture_profile) ? texture_payload_hash(data,len) : 0;
            if (!r[1]) {
                GLuint name=(GLuint)texture_2d_binding();
#ifdef NK2_HUD_24
                if (name==c->start_glow_texture) c->start_glow_texture=0;
                if (payload==UINT64_C(0xe04426d00c785771) && nk2_raster_scale(c->display)>1)
                    c->start_glow_texture=name;
#endif
                forget_crate_texture(c,name);
                ground_texture_base(c,name,payload);
            }
#endif
            if (c->texture_profile) {
                int64_t elapsed=monotonic_ns()-started;
#ifdef NK2_GRAPHICS_086
                uint64_t digest=payload;
#else
                uint64_t digest=UINT64_C(14695981039346656037);
                for (uint32_t i=0;i<len;++i) digest=(digest^data[i])*UINT64_C(1099511628211);
#endif
                GLint binding=0;
                glGetIntegerv(GL_TEXTURE_BINDING_2D,&binding);
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                    "pvrtc_submit=%llu format=%x level=%u size=%ux%u source_bytes=%u software=%d us=%lld frame=%u atc=%d texture=%d",
                    (unsigned long long)digest,r[2],r[1],r[3],h,len,!atc&&!nk2_gles_has_pvrtc(),(long long)(elapsed/1000),c->frame,atc,binding);
            }
#else
            return false;
#endif
        }
        ++c->uploads;
    } else if (!strcmp(name,"_glEnableClientState")) {
        if (r[0]==GL_TEXTURE_COORD_ARRAY) c->arrays[2+c->client_unit].enabled=true;
        if (r[0]==GL_COLOR_ARRAY) c->arrays[1].enabled=true;
        if (r[0]==GL_NORMAL_ARRAY) c->arrays[10].enabled=true;
        glEnableClientState(r[0]);
    } else if (!strcmp(name,"_glDisableClientState")) {
        if (r[0]==GL_TEXTURE_COORD_ARRAY) c->arrays[2+c->client_unit].enabled=false;
        if (r[0]==GL_COLOR_ARRAY) c->arrays[1].enabled=false;
        if (r[0]==GL_NORMAL_ARRAY) c->arrays[10].enabled=false;
        glDisableClientState(r[0]);
    }
    else if (!strcmp(name,"_glTexParameterx") || !strcmp(name,"_glTexParameteri")) {
#ifdef NK2_GRAPHICS_086
        uint32_t value=ground_texture_filter(c,r);
#else
        uint32_t value=r[2];
#endif
#ifdef NK2_HUD_24
        if (r[0]==GL_TEXTURE_2D && (r[1]==GL_TEXTURE_MIN_FILTER || r[1]==GL_TEXTURE_MAG_FILTER) &&
            value!=GL_LINEAR &&
#ifndef NK2_HUD_25
            value==GL_NEAREST &&
#endif
            hd_font_is_bound(c)) value=GL_LINEAR;
#endif
        if (!strcmp(name,"_glTexParameterx")) glTexParameterx(r[0],r[1],value);
        else glTexParameteri(r[0],r[1],value);
    }
    else if (!strcmp(name,"_glPixelStorei")) glPixelStorei(r[0],r[1]);
    else if (!strcmp(name,"_glBlendFunc")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness) {
            c->tunnel_witness->gl.blend_src=r[0];
            c->tunnel_witness->gl.blend_dst=r[1];
        }
#endif
        glBlendFunc(r[0],r[1]);
    }
    else if (!strcmp(name,"_glColor4x")) {
#ifdef NK2_CAROUSEL_OPACITY
        if (c->wide.opaque_menu) prepare_carousel_color(c,r);
#endif
        glColor4x(r[0],r[1],r[2],r[3]);
    }
    else if (!strcmp(name,"_glClearColorx")) glClearColorx(r[0],r[1],r[2],r[3]);
    else if (!strcmp(name,"_glDepthMask")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness) c->tunnel_witness->gl.flags=(c->tunnel_witness->gl.flags&~tunnel_depth_write)|(r[0] ? tunnel_depth_write : 0);
#endif
        glDepthMask(r[0]);
    }
    else if (!strcmp(name,"_glDepthFunc")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness) c->tunnel_witness->gl.depth=r[0];
#endif
        glDepthFunc(r[0]);
    }
    else if (!strcmp(name,"_glDepthRangex")) glDepthRangex(r[0],r[1]);
    else if (!strcmp(name,"_glPolygonOffsetx")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness) {
            c->tunnel_witness->gl.offset_factor=(int32_t)r[0];
            c->tunnel_witness->gl.offset_units=(int32_t)r[1];
        }
#endif
        glPolygonOffsetx(r[0],r[1]);
    }
    else if (!strcmp(name,"_glColorMask")) glColorMask(r[0],r[1],r[2],r[3]);
    else if (!strcmp(name,"_glFogx")) glFogx(r[0],r[1]);
    else if (!strcmp(name,"_glGetError")) { r[0]=glGetError(); return true; }
    else if (!strcmp(name,"_glFogxv")) {
        if (r[0]!=GL_FOG_COLOR) return false;
        const uint8_t *p=span(c,r[1],16,true);
        if (!p) return false;
        GLfixed values[4];
        memcpy(values,p,sizeof values);
        glFogxv(r[0],values);
    }
    else if (!strcmp(name,"_glClear")) {
#ifdef NK2_TUNNEL_WITNESS
        tunnel_clear(c,r[0]);
#endif
        glClear(r[0]);
        if (c->index_trial) nk2_index_trial_clear(c->index_trial,r[0]);
    }
    else if (!strcmp(name,"_glTexEnvxv")) {
        unsigned bytes=r[1]==GL_TEXTURE_ENV_COLOR ? 16 : 4;
        const uint8_t *p=span(c,r[2],bytes,true);
        if (!p) return false;
        GLfixed values[4]={0};
        memcpy(values,p,bytes);
        glTexEnvxv(r[0],r[1],values);
    } else if (!strcmp(name,"_glNormalPointer")) {
        if (r[0]!=GL_FIXED || r[1]>INT32_MAX) return false;
        const uint8_t *p=span(c,r[2],12,true);
        if (!p) return false;
        c->arrays[10].ptr=r[2]; c->arrays[10].width=12; c->arrays[10].stride=r[1]?r[1]:12;
        c->arrays[10].source=p; c->arrays[10].components=3;
        c->arrays[10].type=r[0]; c->arrays[10].input_stride=(GLsizei)r[1];
        glNormalPointer(r[0],r[1],p);
    } else if (!strcmp(name,"_glVertexPointer") || !strcmp(name,"_glTexCoordPointer") || !strcmp(name,"_glColorPointer")) {
        unsigned i=!strcmp(name,"_glColorPointer") ? 1 : (!strcmp(name,"_glTexCoordPointer") ? 2+c->client_unit : 0);
        unsigned bytes=0;
        if (r[1]==GL_FIXED) bytes=4;
        else if (i==1 && r[1]==GL_UNSIGNED_BYTE) bytes=1;
        else if (i!=1 && r[1]==GL_BYTE) bytes=1;
        if (!bytes || r[0]<2 || r[0]>4 || r[2]>INT32_MAX) return false;
        unsigned width=r[0]*bytes;
        const uint8_t *p=span(c,r[3],width,true);
        if (!p) return false;
        c->arrays[i].ptr=r[3];
        c->arrays[i].width=width;
        c->arrays[i].source=p; c->arrays[i].components=(GLint)r[0];
        c->arrays[i].type=r[1]; c->arrays[i].input_stride=(GLsizei)r[2];
        c->arrays[i].stride=r[2] ? r[2] : width;
        if (i==0) glVertexPointer(r[0],r[1],r[2],p);
        else if (i==1) glColorPointer(r[0],r[1],r[2],p);
        else glTexCoordPointer(r[0],r[1],r[2],p);
    } else if (!strcmp(name,"_glDrawArrays") || !strcmp(name,"_glDrawElements")) {
        if (c->diagnostics && c->race_started_at && c->presentations+1==c->projection_sample.target_present)
            observe_draw_projection(c,r[14]);
        const uint8_t *indices=NULL;
        uint64_t last;
        int64_t scan_start=c->diagnostics ? monotonic_ns() : 0;
        if (!strcmp(name,"_glDrawElements")) {
            unsigned size=r[2]==GL_UNSIGNED_BYTE?1:r[2]==GL_UNSIGNED_SHORT?2:0;
            if (!size || r[1]>INT32_MAX || r[1]>UINT32_MAX/size) return false;
            indices=span(c,r[3],r[1]*size,true);
            if (!indices) return false;
            last=nk2_max_guest_index(indices,r[1],size);
        } else {
            if (r[1]>INT32_MAX || r[2]>INT32_MAX) return false;
            last=(uint64_t)r[1]+(r[2] ? r[2]-1 : 0);
        }
        for (unsigned i=0;i<11;i++) if (!i || c->arrays[i].enabled) {
            uint64_t bytes=last*c->arrays[i].stride+c->arrays[i].width;
            if (!c->arrays[i].width || bytes>UINT32_MAX || !span(c,c->arrays[i].ptr,(unsigned)bytes,true)) return false;
        }
#ifdef NK2_INTERACTIVE
        if (c->texture_profile) audit_texture_draw(c,r,indices!=NULL);
#ifdef NK2_TUNNEL_WITNESS
        tunnel_draw(c,r,indices);
#endif
#ifdef NK2_FAULT_TRACE
        bool trace=c->draw_trace_present && c->presentations==c->draw_trace_present;
#ifdef NK2_GRAPHICS_086
        if (indices) crate_draw_witness(c,r);
#endif
        if (trace) {
            unsigned ordinal=++c->draw_trace_ordinal;
            glReadPixels(trace_left(c),trace_y,trace_width,trace_height,GL_RGBA,GL_UNSIGNED_BYTE,trace_before);
            if (ordinal==c->draw_trace_skip) {
                trace_draw(c,r,indices);
                ++c->draws;
                return true;
            }
        }
        Nk2CrateSample *crate=indices ? begin_crate_scan(c,r,indices) : NULL;
        if (crate && c->crate_sampler_trial) trial_crate_scan(c,crate,r,indices);
#endif
#endif
#ifdef NK2_HUD_RANK_TRIAL
        if ((!indices && draw_larger_race_portrait(c,r,last)) ||
            draw_larger_race_rank(c,r,indices,last)) {
            ++c->draws;
            return true;
        }
#endif
#ifdef NK2_GRAPHICS_086
        if (draw_wide_juiced_clock(c,r,indices)) {
            ++c->draws;
            return true;
        }
#endif
#ifdef NK2_CAROUSEL_OPACITY
        bool card_color=!indices && apply_carousel_color(c,r);
#ifdef NK2_FAULT_TRACE
        probe_carousel_draw(c,r,card_color);
#endif
#endif
#ifdef NK2_HUD_24
        if (draw_start_glow(c,r,indices)) {
            // Keep all other drawing and texture states in the guest path.
        } else
#endif
        if (indices && c->diagnostics) {
            int64_t checked=monotonic_ns();
            c->index_stats.scan_ns+=checked-scan_start;
            unsigned low=sample_indices(c,indices,r[3],r[1],r[2]==GL_UNSIGNED_BYTE?1:2,(unsigned)last);
            struct timespec cpu_begin,cpu_end;
            bool cpu_timed=clock_gettime(CLOCK_THREAD_CPUTIME_ID,&cpu_begin)==0;
            int64_t driver_start=monotonic_ns();
            c->index_stats.sample_ns+=driver_start-checked;
            if (c->index_trial) {
                if (!nk2_index_trial_elements(c->index_trial,r[0],r[1],r[2],indices,(unsigned)last,r[14],c->arrays,c->client_unit)) return false;
            } else glDrawElements(r[0],r[1],r[2],indices);
            uint64_t elapsed=(uint64_t)(monotonic_ns()-driver_start);
            if (cpu_timed && clock_gettime(CLOCK_THREAD_CPUTIME_ID,&cpu_end)==0) {
                c->index_stats.driver_cpu_ns+=(cpu_end.tv_sec-cpu_begin.tv_sec)*INT64_C(1000000000)
                    +(cpu_end.tv_nsec-cpu_begin.tv_nsec);
            }
            c->index_stats.driver_ns+=elapsed;
            if (elapsed>c->index_stats.slowest_ns) {
                c->index_stats.slowest_ns=elapsed;
                c->index_stats.slow_count=r[1]; c->index_stats.slow_first=low; c->index_stats.slow_last=(unsigned)last;
            }
        } else if (indices && c->index_trial) {
            if (!nk2_index_trial_elements(c->index_trial,r[0],r[1],r[2],indices,(unsigned)last,r[14],c->arrays,c->client_unit)) return false;
        } else if (indices) glDrawElements(r[0],r[1],r[2],indices);
        else {
            glDrawArrays(r[0],r[1],r[2]);
            if (c->index_trial) nk2_index_trial_arrays(c->index_trial,r[0],r[1],r[2]);
        }
#ifdef NK2_CAROUSEL_OPACITY
        if (card_color) {
            const GLfixed *rgba=c->wide.original_color;
            glColor4x(rgba[0],rgba[1],rgba[2],rgba[3]);
        }
#endif
#if defined(NK2_INTERACTIVE) && defined(NK2_FAULT_TRACE)
        if (crate) end_crate_scan(c,crate);
        if (trace) trace_draw(c,r,indices);
#endif
        ++c->draws;
#ifdef NK2_GRAPHICS_086
        extend_clock_mask(c,r,indices);
#endif
    } else if (!strcmp(name,"_glBindRenderbufferOES")) {
        PFNGLBINDRENDERBUFFEROESPROC bind=(PFNGLBINDRENDERBUFFEROESPROC)eglGetProcAddress("glBindRenderbufferOES");
        if (!bind) return false;
        bind(r[0],r[1]);
    }
    else if (!strcmp(name,"_glEnable")) {
#ifdef NK2_TUNNEL_WITNESS
        tunnel_cap(c,r[0],true);
#endif
        glEnable(r[0]);
    }
    else if (!strcmp(name,"_glDisable")) {
#ifdef NK2_TUNNEL_WITNESS
        tunnel_cap(c,r[0],false);
#endif
        glDisable(r[0]);
    }
    else if (!strcmp(name,"_glActiveTexture")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness && r[0]-GL_TEXTURE0<8) c->tunnel_witness->unit=r[0]-GL_TEXTURE0;
#endif
        glActiveTexture(r[0]);
    }
    else if (!strcmp(name,"_glClientActiveTexture")) {
        if (r[0]-GL_TEXTURE0>=8) return false;
        c->client_unit=r[0]-GL_TEXTURE0;
        glClientActiveTexture(r[0]);
    }
    else if (!strcmp(name,"_glHint")) glHint(r[0],r[1]);
    else if (!strcmp(name,"_glCullFace")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness) c->tunnel_witness->gl.cull=r[0];
#endif
        glCullFace(r[0]);
    }
    else if (!strcmp(name,"_glFrontFace")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness) c->tunnel_witness->gl.winding=r[0];
#endif
        glFrontFace(r[0]);
    }
    else if (!strcmp(name,"_glShadeModel")) glShadeModel(r[0]);
    else if (!strcmp(name,"_glAlphaFuncx")) {
#ifdef NK2_TUNNEL_WITNESS
        if (c->tunnel_witness) {
            c->tunnel_witness->gl.alpha_func=r[0];
            c->tunnel_witness->gl.alpha_ref=r[1];
        }
#endif
        glAlphaFuncx(r[0],r[1]);
    }
    else if (!strcmp(name,"_glMatrixMode")) glMatrixMode(r[0]);
    else if (!strcmp(name,"_glViewport") || !strcmp(name,"_glScissor")) {
        int scale=nk2_raster_scale(c->display);
        if (!strcmp(name,"_glViewport")) glViewport((int32_t)r[0]*scale,(int32_t)r[1]*scale,r[2]*scale,r[3]*scale);
        else glScissor((int32_t)r[0]*scale,(int32_t)r[1]*scale,r[2]*scale,r[3]*scale);
    }
    else if (!strcmp(name,"_glLoadMatrixx")) {
        const uint8_t *src = span(c,r[0],64,true);
        GLfixed matrix[16];
        if (!src) return false;
        memcpy(matrix,src,sizeof matrix);
        glLoadMatrixx(matrix);
    } else if (!strcmp(name,"_glGetIntegerv")) {
        GLint values[4];
        unsigned count;
        switch (r[0]) {
        case GL_MAX_TEXTURE_SIZE: case GL_MAX_TEXTURE_UNITS: case GL_MAX_LIGHTS:
        case GL_MAX_MODELVIEW_STACK_DEPTH: case GL_MAX_PROJECTION_STACK_DEPTH:
        case GL_NUM_COMPRESSED_TEXTURE_FORMATS: count=1; break;
        case GL_MAX_VIEWPORT_DIMS: count=2; break;
        case GL_VIEWPORT: case GL_SCISSOR_BOX: count=4; break;
        default: return false;
        }
        uint8_t *out = span(c,r[1],count*4,false);
        if (!out) return false;
        glGetIntegerv(r[0],values);
        if (r[0]==GL_VIEWPORT || r[0]==GL_SCISSOR_BOX)
            for (unsigned i=0;i<count;++i) values[i]/=nk2_raster_scale(c->display);
        memcpy(out,values,count*4);
    } else if (!strcmp(name,"_glGetRenderbufferParameterivOES")) {
        PFNGLGETRENDERBUFFERPARAMETERIVOESPROC query =
            (PFNGLGETRENDERBUFFERPARAMETERIVOESPROC)eglGetProcAddress("glGetRenderbufferParameterivOES");
        uint8_t *out = span(c,r[2],4,false);
        GLint value = 0;
        if (!query || !out) return false;
        query(r[0],r[1],&value);
        if (r[1]==GL_RENDERBUFFER_WIDTH_OES || r[1]==GL_RENDERBUFFER_HEIGHT_OES)
            value/=nk2_raster_scale(c->display);
        if (c->wide.extent>480 && value==c->wide.extent && r[1]==GL_RENDERBUFFER_HEIGHT_OES &&
            (r[14]==0x12d628 || r[14]==0x12d614) && !c->wide.reported_logical_width) {
            c->wide.reported_logical_width=true;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_guest_display=%d caller=%x",value,r[14]);
        }
        nk3_put_word(out,(uint32_t)value);
    } else if (!strcmp(name,"_glGetString")) {
        GLenum key = r[0];
        if (key < GL_VENDOR || key > GL_EXTENSIONS) return false;
        uint32_t addr = ram_base+0x16000+(key-GL_VENDOR)*8192;
        const char *value = (const char *)glGetString(key);
        if (!value || strlen(value)>=8192) return false;
        char *copy=(char *)c->state->bytes+(addr-ram_base);
        memcpy(copy,value,strlen(value)+1);
#ifdef NK2_INTERACTIVE
        const char *pvrtc=" GL_IMG_texture_compression_pvrtc";
        if (key==GL_EXTENSIONS && !nk2_gles_has_pvrtc()) {
            if (strlen(value)+strlen(pvrtc)>=8192) return false;
            strcat(copy,pvrtc);
        }
#endif
        r[0]=addr;
    } else return false;
    // During play, the guest owns its GLES error state. The diagnostic mode checks
    // the driver after each call and records the cost of those extra queries.
    if (!c->frame) return glGetError()==GL_NO_ERROR;
    if (!c->diagnostics) return true;
    int64_t start=monotonic_ns();
    GLenum error=glGetError();
    c->gl_check_ns+=monotonic_ns()-start;
    ++c->gl_checks;
    return error==GL_NO_ERROR;
}

static int init_engine(Context *c, uint32_t expected_head) {
    static const uint32_t bindings[][2] = {
#include "engine_cells.inc"
    };
    ApplicationState *s=c->state;
    uint32_t *r=s->r;
    uint32_t ctx=r[0];
    for (size_t i=0; !nk2_cold_inputs && i<sizeof bindings/sizeof *bindings;++i)
        nk3_put_word(s->bytes+0x5000+(bindings[i][0]-0x1c7000),bindings[i][1]);
    for (unsigned i=0;i<2048;++i) {
        int rc=nk2_engine_aot(s);
        if (rc) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","engine rc=%d entry=%x fault=%x addr=%x lr=%x",
                rc,r[15],nk2_engine_fault[0],nk2_engine_fault[1],r[14]);
            return -220;
        }
        if (r[15]==0x4534) {
            const uint8_t *obj=span(c,ctx,524,false);
            if (!obj || r[0]!=1 || c->head!=expected_head ||
                !nk2_read_le32(obj+16) || !nk2_read_le32(obj+80)) return -221;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pc=4534 context_init=1 p3d=ready textures=ready");
            return 0;
        }
        const char *name=engine_import(r[15]);
        if (!name) continue;
        bool ok;
        if (!strncmp(name,"_gl",3)) ok=graphics(c,name,r);
        else if (!strcmp(name,"_objc_msgSend")) {
            // StoreKit is absent on this host. Messaging its nil class returns nil.
            ok = !r[0] && r[1]==0x19b766 && r[14]==0xe991c;
        } else if (!strcmp(name,"___divsi3")) {
            ok = r[1]!=0;
            if (ok) r[0]=(uint32_t)((int64_t)(int32_t)r[0]/(int32_t)r[1]);
        } else ok=service(c,name,r);
        if (!ok) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","engine import=%s lr=%x r0=%x r1=%x",
                                name,r[14],r[0],r[1]);
            return -222;
        }
        r[15]=r[14];
    }
    return -223;
}

static const char *config_import(uint32_t pc) {
    switch (pc) {
#include "config_imports.inc"
    default: return NULL;
    }
}

static int load_config(Context *c, uint32_t expected_head) {
    static const uint32_t bindings[][2] = {
#include "config_cells.inc"
    };
    ApplicationState *s = c->state;
    for (size_t i=0; !nk2_cold_inputs && i<sizeof bindings/sizeof *bindings; ++i)
        nk3_put_word(s->bytes+0x5000+(bindings[i][0]-0x1c7000),bindings[i][1]);
    for (unsigned i=0; i<40000; ++i) {
        int rc = nk2_config_aot(s);
        uint32_t *r = s->r;
        if (rc) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","config rc=%d entry=%x fault=%x addr=%x lr=%x",
                rc,r[15],nk2_config_fault[0],nk2_config_fault[1],r[14]);
            return -230;
        }
        if (r[15] == 0x4564) {
            const uint8_t *root = span(c,r[0],48,false);
            if (!root || c->head!=expected_head || nk2_read_le32(root)!=0x1c9920 ||
                nk2_read_le32(root+8)!=0x1c98d8 || nk2_read_le32(root+12)!=6 ||
                nk2_read_le32(root+16)!=8 || nk2_read_le32(root+24)!=4) return -231;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pc=4564 xml=system-config children=6");
            return 0;
        }
        const char *name = config_import(r[15]);
        if (!name) continue;
        if (!service(c,name,r)) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","config import=%s lr=%x r0=%x",name,r[14],r[0]);
            return -232;
        }
        r[15]=r[14];
    }
    return -233;
}

static const char *frontend_import(uint32_t pc) {
    switch (pc) {
#include "frontend_imports.inc"
    default: return NULL;
    }
}

static int init_frontend(Context *c, uint32_t expected_head) {
    static const uint32_t bindings[][2] = {
#include "frontend_cells.inc"
    };
    ApplicationState *s = c->state;
    for (size_t i=0; !nk2_cold_inputs && i<sizeof bindings/sizeof *bindings; ++i)
        nk3_put_word(s->bytes+0x5000+(bindings[i][0]-0x1c7000),bindings[i][1]);
    c->runtime->deferred_audio_callback = 0x12d30c;
    if (!nk2_cold_inputs) nk3_put_word(s->bytes+(0x30010af0-ram_base), 0x30010ae0);
    c->runtime->common_modes = nk2_bound_object(s, c->runtime, 0x1c71dc);
    if (!c->runtime->common_modes) return -240;
    uint32_t *r = s->r;
    for (unsigned i=0; i<10000; ++i) {
        int rc = nk2_frontend_aot(s);
        if (rc) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","frontend rc=%d pc=%x fault=%x addr=%x lr=%x",
                                rc,r[15],nk2_frontend_fault[0],nk2_frontend_fault[1],r[14]);
            return -240;
        }
        if (r[15]==0x45c0) {
            Nk3Queue *q = &c->runtime->queue;
            if (r[0]!=1 || c->head!=expected_head || !c->ambient || !q->pcm.stream ||
                q->playing || !q->user || !c->session_user) return -241;
            for (unsigned j=0; j<NK3_QUEUE_BUFFERS; ++j)
                if (!q->buffers[j].header || q->buffers[j].capacity!=17640) return -241;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pc=45c0 frontend=1 audio_buffers=3 pcm=44100x2");
            return 0;
        }
        const char *name = frontend_import(r[15]);
        if (!name) continue;
        if (!service(c,name,r)) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","frontend import=%s lr=%x a=%x b=%x c=%x",
                                name,r[14],r[0],r[1],r[2]);
            return -242;
        }
        r[15] = r[14];
    }
    return -243;
}

static const char *boot_import(uint32_t pc) {
    switch (pc) {
#include "boot_imports.inc"
    default: return NULL;
    }
}

static const char *frame_import(uint32_t pc) {
    switch (pc) {
#include "frame_imports.inc"
    default: return NULL;
    }
}

#ifdef NK2_PLAY_AUDIO
#include "play_audio_callbacks.inc"
#endif
static bool task_jump(Context *c, uint32_t *r, bool restore) {
    static const unsigned saved[]={4,5,6,7,8,10,11,13,14};
    uint8_t *buf=span(c,r[0],sizeof saved,false);
    if (!buf) return false;
    for (unsigned i=0;i<sizeof saved/sizeof *saved;i++) {
        if (restore) r[saved[i]]=nk2_read_le32(buf+4*i);
        else nk3_put_word(buf+4*i,r[saved[i]]);
    }
    r[0]=restore ? (r[1] ? r[1] : 1) : 0;
    return true;
}

static bool frame_objc(Context *c, uint32_t *r) {
    const uint32_t receiver=r[0], action=r[1];
    r[15]=r[14];
#ifdef NK2_ACTIVITY_LIFECYCLE
    if (receiver==c->delegate && action==0x19c994 && (r[14]==0x138690 || r[14]==0x1386f4)) {
        r[15]=0x13837c;
        return true;
    }
    if (receiver==c->timer && action==0x19ca5d && r[14]==0x1383a4) {
        if (c->timer && !nk3_free(c->runtime,c->timer)) return false;
        c->timer=0;
        return true;
    }
    if (receiver==c->delegate && action==0x19c9a2 && r[14]==0x1386b4) {
        r[15]=0x1383bc;
        return true;
    }
#endif
    if (action==0x19c9a2 && receiver==(nk2_cold_inputs ? nk2_image_word(c->state, 0x1d39d0) : 0x30011940) && r[14]==0x1385f4) {
        c->delegate=receiver;
        r[15]=0x1383bc;
        return true;
    }
    if (action==0x19ca68 && receiver==nk2_image_word(c->state, 0x1d2fb4) && (r[14]==0x138418
#ifdef NK2_ACTIVITY_LIFECYCLE
        || r[14]==0x138740
#endif
        )) {
        double interval;
        memcpy(&interval,r+2,sizeof interval);
        const uint8_t *args=span(c,r[13],16,true);
        if (!args || !(interval>0 && interval<1) || nk2_read_le32(args)!=c->delegate ||
            nk2_read_le32(args+4)!=0x19c96b || nk2_read_le32(args+8) || nk2_read_le32(args+12)!=1)
            return false;
        c->interval_ns=(int64_t)(interval*1000000000.0);
        if (c->interval_ns<1) return false;
        c->selector=nk2_read_le32(args+4);
        c->timer=nk3_alloc(c->runtime,16);
        return (r[0]=c->timer)!=0;
    }
    if (action==0x19caa9 && receiver==nk2_image_word(c->state, 0x1d6930) && r[14]==0x138608) {
        c->visible=true;
        return true;
    }
    if (!nk2_frame_message(c->display,c->state,c->runtime)) return false;
    if (action==0x19c54a) {
#ifdef NK2_INTERACTIVE
        if (!flush_texture_chain(c)) return false;
#endif
        bool periodic=c->periodic_frames && c->frame%120==0;
        bool inspect=c->diagnostics || !c->first_visible || c->inspect_pixels || periodic;
        c->varied_pixels=0;
        if (c->index_trial && !nk2_index_trial_present(c->index_trial)) return false;
#ifdef NK2_TUNNEL_WITNESS
        tunnel_snapshot(c);
#endif
#ifdef NK2_FAULT_TRACE
        present_crate_scan(c);
        scan_tunnel(c);
        if (c->graphics_burst && c->race_started_at && c->frame>=c->race_started_at &&
            c->graphics_burst_last!=c->frame && c->graphics_burst_saved<c->graphics_burst_count &&
            c->frame-c->race_started_at>=c->graphics_burst) {
            if (!nk2_save_fault_frame(c->display,c->frame,86)) return false;
            c->graphics_burst_last=c->frame;
            ++c->graphics_burst_saved;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","graphics_burst frame=%u relative=%u sequence=%u",
                                c->frame,c->frame-c->race_started_at,c->graphics_burst_saved);
        }
        if (c->clock_mask_pending) {
            if (!nk2_save_fault_frame(c->display,c->frame,87)) return false;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","clock_mask_capture frame=%u extent=%d",
                                c->frame,c->wide.extent);
            c->clock_mask_pending=0;
        }
#endif
        if (!nk2_present_game_buffer(c->display,inspect ? &c->varied_pixels : NULL,c->frame,c->race_started_at)) return false;
        if (c->diagnostics && c->presentations+1==c->projection_sample.target_present && c->projection_sample.calls)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","projection_complete=%u draws=%u states=%u timer_frame=%u",
                                c->presentations+1,c->projection_sample.calls,c->projection_sample.states,c->frame);
        ++c->presentations;
        c->last_presented_frame=c->frame;
#ifdef NK2_TUNNEL_WITNESS
        tunnel_flush(c);
#endif
#ifdef NK2_FAULT_TRACE
        if (c->race_started_at && !c->draw_trace_present) {
            if (c->draw_trace_distance>0 && c->scan_distance>=c->draw_trace_distance && c->scan_distance<=51*65536) {
                c->draw_trace_frame=c->frame-c->race_started_at+1;
                c->draw_trace_distance=0;
            }
            if (c->draw_trace_frame && c->frame-c->race_started_at+1==c->draw_trace_frame)
                c->draw_trace_present=c->presentations;
        }
#endif
        if (!c->first_visible || periodic)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","present=%u draws=%u varied_pixels=%u uploads=%u",
                                c->frame,c->draws,c->varied_pixels,c->uploads);
        r[0]=1;
    }
    return true;
}

static int64_t monotonic_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000000000+t.tv_nsec;
}

#ifdef NK2_INTERACTIVE
#include "race_observation.inc"
#include "race_pilot.inc"
#if defined(NK2_ITEM_REVIEW) && defined(NK2_PLAY_AUDIO)
static bool grant_review_item(Context *c,const RaceObservation *race,unsigned index,unsigned clock_attack) {
    static const struct { uint32_t id; char name[12]; } items[]={
        {0x2169,"Missile"},{0x2668,"Bomb"},{0x2775,"Nitro"},{0x27b9,"Tropy"},
        {0x2894,"Akuaku"},{0x25a6,"TNT"},{0x23f1,"Magnet"},{0x22d7,"Shockwave"},
        {0x2a67,"Warp"},{0x293d,"Orb"},
    };
    uint32_t recipient=clock_attack ? race->ai_cart : race->cart;
    uint8_t *kart=span(c,recipient,0xb0,clock_attack==0);
    if (index>=sizeof items/sizeof *items || !kart || (!clock_attack && !kart[0x8c]) || kart[0x9c] ||
        nk2_read_le32(kart)!=0x1c8c40) return false;
    uint8_t *power=span(c,nk2_read_le32(kart+0x38),24,false);
    const uint8_t *manager_slot=span(c,nk2_image_word(c->state,0x1c71d8),4,true);
    const uint8_t *manager=manager_slot ? span(c,nk2_read_le32(manager_slot),8,true) : NULL;
    const uint8_t *app=manager ? span(c,nk2_read_le32(manager+4),0x38,true) : NULL;
    uint32_t database=app ? nk2_read_le32(app+0x34) : 0;
    const uint8_t *db=span(c,database,4,true);
    uint32_t id=items[index].id;
    size_t length=strlen(items[index].name)+1;
    const uint8_t *name=db ? span(c,nk2_read_le32(db)+id,(uint32_t)length,true) : NULL;
    const uint8_t *hud=span(c,race->skill_hud,0x74,true);
    if (!power || !name || memcmp(name,items[index].name,length) || !hud ||
        nk2_read_le32(hud)!=0x1ca294 || nk2_read_le32(hud+0x34)!=race->cart) return false;
    uint32_t event_address=nk3_alloc(c->runtime,16);
    uint8_t *event=event_address ? span(c,event_address,4,false) : NULL;
    if (!event) {
        if (event_address) nk3_free(c->runtime,event_address);
        return false;
    }
    // The 1.0.5 setPowerup leaf at 0x1e200 only copies these
    // three words. Run its equivalent before the ordinary race update.
    nk3_put_word(power+0x0c,database);
    nk3_put_word(power+0x10,id);
    nk3_put_word(power+0x14,1);
    if (clock_attack) {
        const uint8_t *dispatcher=span(c,race->dispatcher,4,true);
        if (!dispatcher || nk2_read_le32(dispatcher)!=0x1c88b4) {
            nk3_free(c->runtime,event_address);
            return false;
        }
        // Rival pickup and event 11 go through the same guest dispatcher as a
        // normal press. The dispatcher owns the eight-byte guest event.
        nk3_put_word(kart+0xac,clock_attack==3 ? 10 : 0);
        nk3_put_word(event,recipient);
        nk3_put_word(event+4,0);
        Nk2GuestCall use={.r={race->dispatcher,11,event_address}};
        if (invoke_audio_callback(c,0x105d0,&use)!=NK2_OK) return false;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","clock_review_attack frame=%u juiced=%u",
                            c->frame,clock_attack==3);
        return true;
    }
    // CartObject::setInitialPowerup posts event 10 with the receiving kart.
    // Send that same payload directly to the player's ordinary HUD listener.
    nk3_put_word(event,race->cart);
    Nk2GuestCall call={.r={race->skill_hud,10,event_address}};
    Nk2Status status=invoke_audio_callback(c,0x4dbb8,&call);
    nk3_free(c->runtime,event_address);
    if (status!=NK2_OK) return false;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","item_review=%u id=%x frame=%u",index+1,id,c->frame);
    return true;
}
#endif

static uint32_t find_race_engine(Context *c,uint32_t race_state) {
    uint32_t found=0;
    for (unsigned i=0;i<GUEST_HEAP_ALLOCATION_SLOTS;++i) {
        const Nk3Allocation *a=&c->runtime->allocations[i];
        if (a->size<0x94) continue;
        uint32_t address=c->runtime->memory.base+a->offset;
        const uint8_t *game=span(c,address,0x94,true);
        if (!game || nk2_read_le32(game)!=0x1c8720) continue;
        uint32_t state=nk2_read_le32(game+0x2c);
        if (!state || (race_state && state!=race_state)) continue;
        if (race_state) {
            const uint8_t *events=span(c,nk2_read_le32(game+0x74),48,true);
            if (!events || nk2_read_le32(events)!=0 || nk2_read_le32(events+4)!=2 ||
                nk2_read_le32(events+12)!=50 || nk2_read_le32(events+24)!=1) continue;
        } else {
            const uint8_t *hud=span(c,nk2_read_le32(game+0x34),0x78,true);
            if (!hud || nk2_read_le32(hud)!=0x1ca294 || nk2_read_le32(hud+0x20)!=(unsigned)c->wide.extent ||
                nk2_read_le32(hud+0x24)!=320) continue;
        }
        if (found) return 0;
        found=address;
    }
    return found;
}

static void place_wide_hud_edges(Context *c,uint32_t engine) {
    if (c->wide.extent<=480 || !engine) return;
    const uint8_t *game=span(c,engine,0x38,true);
    const uint8_t *hud=game ? span(c,nk2_read_le32(game+0x34),0x78,true) : NULL;
    if (!hud || nk2_read_le32(hud)!=0x1ca294) return;
    int width=(int)nk2_read_le32(hud+0x20), height=(int)nk2_read_le32(hud+0x24);
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_hud_clip=0,0,%d,%d",width,height);
    if (width!=c->wide.extent || height!=320) return;
#ifdef NK2_HUD_25
    if (nk2_raster_scale(c->display)>1) {
        int left,right;
        nk2_hud_cutout_sides(c->display,&left,&right);
        // GameHudImpl::addElement stores the original UIPosition and
        // UICollectibles (Wumpa) at +0x48 and +0x4c. All draw in HUD units.
        const uint8_t *rank=span(c,nk2_read_le32(hud+0x48),0x68,true);
        uint8_t *wumpa=span(c,nk2_read_le32(hud+0x4c),0x18,false);
        if (rank && nk2_read_le32(rank)==0x1ca348 && wumpa && nk2_read_le32(wumpa)==0x1ce9d8) {
            int rank_x=(int)nk2_read_le32(rank+8), rank_width=(int)nk2_read_le32(rank+0x10);
            int rank_y=(int)nk2_read_le32(rank+0xc), rank_height=(int)nk2_read_le32(rank+0x14);
            int wumpa_width=(int)nk2_read_le32(wumpa+0x10), wumpa_height=(int)nk2_read_le32(wumpa+0x14);
            if (rank_x>=0 && rank_x<width/4 && rank_width>0 && rank_width<width/4 &&
                rank_y>=0 && rank_y<height/4 && rank_height>0 && rank_height<height/4 &&
                wumpa_width>0 && wumpa_width<width/4 && wumpa_height>0 && wumpa_height<height/4) {
                // UIPosition::initComponents reserves space beyond its
                // label and suffix images. Use the widest actual child box
                // so the fruit stays put when the displayed rank changes.
                int rank_right=0;
                for (unsigned field=0x54;field<=0x64;field+=4) {
                    uint8_t *child=span(c,nk2_read_le32(rank+field),0x18,false);
                    if (!child) continue;
                    int left_edge=(int)nk2_read_le32(child+8), child_width=(int)nk2_read_le32(child+0x10);
#ifdef NK2_HUD_RANK_TRIAL
                    if (field>=0x58 && nk2_read_le32(child)==0x1cc43c &&
                        child_width>0 && child_width<=rank_width) {
                        // UIPosition::initComponents positions the ordinal
                        // using its width. Reuse that baseline on resume.
                        int original=rank_width-child_width-child_width*28/100;
                        // The broad upper curve of 2 needs more clearance
                        // than 1. The suffix and fruit remain separate.
                        static const int ordinal_shift[]={3,11,6,6};
                        int shift=ordinal_shift[(field-0x58)/4];
                        if (left_edge==original || left_edge==original+shift) {
                            nk3_put_word(child+8,(uint32_t)(original+shift));
                            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                                "rank_hud_suffix=%u x=%d->%d width=%d",
                                (field-0x58)/4,original,original+shift,child_width);
                            left_edge=original;
                        }
                    }
#endif
                    if (left_edge>=0 && child_width>0 && left_edge<=rank_width &&
                        child_width<=rank_width-left_edge && left_edge+child_width>rank_right)
                        rank_right=left_edge+child_width;
                }
                int x=rank_x+(rank_right ? rank_right : rank_width)+3;
                int y=rank_y+(rank_height>wumpa_height ? (rank_height-wumpa_height)/2 : 0);
                nk3_put_word(wumpa+8,(uint32_t)x);
                nk3_put_word(wumpa+0xc,(uint32_t)y);
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                                    "wide_hud_anchor=wumpa x=%d y=%d size=%dx%d rank=%d,%d,%d,%d",
                                    x,y,wumpa_width,wumpa_height,rank_x,rank_y,rank_width,rank_height);
            }
        }
        uint32_t item_address=nk2_read_le32(hud+0x68);
        uint8_t *item=span(c,item_address,0x8c,false);
        if (item && nk2_read_le32(item)==0x1ca410) {
            int x=(int)nk2_read_le32(item+8), y=(int)nk2_read_le32(item+0xc);
            int button_width=(int)nk2_read_le32(item+0x10), button_height=(int)nk2_read_le32(item+0x14);
            int center=(int)nk2_read_le32(item+0x84);
            if (x>=0 && x<width && y>=0 && y<height && button_width>0 && button_width<=width/4 &&
                button_height>0 && button_height<=height-y && center==x+button_width/2 &&
                (c->wide.item_button!=item_address || c->wide.item_anchor!=center)) {
                int shift=(button_width+1)/2, anchor=x+shift;
                if (anchor+button_width<=width) {
                    // updateCtl recreates the shared drawing and touch rect
                    // from its stored center whenever the displayed item changes.
                    nk3_put_word(item+8,(uint32_t)anchor);
                    nk3_put_word(item+0x84,(uint32_t)(center+shift));
                    c->wide.item_button=item_address;
                    c->wide.item_anchor=center+shift;
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                        "wide_hud_anchor=item x=%d->%d y=%d size=%dx%d",
                        x,anchor,y,button_width,button_height);
                }
            }
        }
        const unsigned fields[]={0x6c,0x74}, vtables[]={0x1cac8c,0x1cbc78};
        for (unsigned i=0;i<2;++i) {
            uint8_t *ctl=span(c,nk2_read_le32(hud+fields[i]),0x18,false);
            if (!ctl || nk2_read_le32(ctl)!=vtables[i]) continue;
            int widget=(int)nk2_read_le32(ctl+0x10);
            int original=(int)nk2_read_le32(ctl+8);
            if (widget<=0 || widget>width/2 || original<0 || original>width-widget) continue;
            int anchor=i==0 ? left+3 : width-widget-right-3;
            nk3_put_word(ctl+8,(uint32_t)anchor);
            int y=(int)nk2_read_le32(ctl+0xc), widget_height=(int)nk2_read_le32(ctl+0x14);
            // Both widgets are originally centered. Keep a bottom margin for
            // touch controls and use an absolute position on pause/resume.
            if (widget_height>0 && widget_height<=height) {
                int center=height/2-widget_height/2, anchor_y=center+(i==0 ? 6 : 16);
                if (y==center && anchor_y+widget_height<=height-43) {
                    nk3_put_word(ctl+0xc,(uint32_t)anchor_y);
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_hud_spacing=%s y=%d->%d height=%d",
                                        i==0 ? "roster" : "minimap",y,anchor_y,widget_height);
                }
            }
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_hud_anchor=%s x=%d->%d width=%d cutout=%d",
                                i==0 ? "roster" : "minimap",original,anchor,widget,i==0 ? left : right);
        }
        return;
    }
#endif
    int inset=nk2_hud_cutout_inset(c->display);
    if (!inset) return;
    // Only these two HUD groups cross the camera cutout's row. Their
    // positions are the UICtl coordinates used by the original renderers.
    const unsigned fields[]={0x6c,0x74}, vtables[]={0x1cac8c,0x1cbc78};
    for (unsigned i=0;i<2;++i) {
        uint8_t *ctl=span(c,nk2_read_le32(hud+fields[i]),0x18,false);
        if (!ctl || nk2_read_le32(ctl)!=vtables[i]) continue;
        int original=(int)nk2_read_le32(ctl+8), widget=(int)nk2_read_le32(ctl+0x10);
        if (original<0 || widget<=0 || widget>width/2 || original>width-widget) continue;
        int anchor=i==0 ? inset+3 : width-widget-inset-8;
        if (i==0 ? original>=anchor : original<=anchor) continue;
        nk3_put_word(ctl+8,(uint32_t)anchor);
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_hud_anchor=%s x=%d->%d width=%d cutout=%d",
                            i==0 ? "roster" : "minimap",original,anchor,widget,inset);
    }
}

static bool carousel_vtable(uint32_t vtable) {
    return vtable==0x1cba0c || vtable==0x1ce710;
}

static const uint8_t *ui_children(Context *c,uint32_t container,uint32_t *count) {
    const uint8_t *ctl=span(c,container,0x40,true);
    if (!ctl) return NULL;
    *count=nk2_read_le32(ctl+0x34);
    return *count && *count<=128 ? span(c,nk2_read_le32(ctl+0x3c),*count*4,true) : NULL;
}

static void layout_wide_carousels(Context *c,uint32_t frontend,uint32_t menu) {
    c->wide.carousel_count=0;
    c->wide.cup_scroll=0;
    c->wide.cup_pointer=0;
    c->wide.paint_reports=0;
    c->wide.reported_selection=UINT32_MAX;
    wide_carousel_host_boundary=false;
#ifdef NK2_CAROUSEL_OPACITY
    // These screens pair a checker flag with large course or cup cards.
    c->wide.opaque_menu=menu==15 || menu==19 || menu==20 || menu==21 || menu==29 ? menu : 0;
    c->wide.icon=0;
    c->wide.recolor=false;
#ifdef NK2_FAULT_TRACE
    c->wide.probe_menu=menu<=46 ? menu : 0;
#endif
#endif
    if (!frontend) return;
    // Frontend::showMenu installs MenuScreen in the UIContainer at +0x78.
    // Each screen exposes its UICtl children in the same array as UIContainer::render.
    uint32_t screen_count;
    const uint8_t *screens=ui_children(c,frontend+0x78,&screen_count);
    for (unsigned i=0;screens && i<screen_count;++i) {
        uint32_t screen=nk2_read_le32(screens+i*4), control_count;
        const uint8_t *controls=ui_children(c,screen,&control_count);
        for (unsigned j=0;controls && j<control_count;++j) {
            uint32_t address=nk2_read_le32(controls+j*4);
            uint8_t *list=span(c,address,0x78,false);
            if (!list || !carousel_vtable(nk2_read_le32(list))) continue;
            if (c->wide.carousel_count>=sizeof c->wide.carousel/sizeof c->wide.carousel[0]) continue;
            unsigned slot=c->wide.carousel_count++;
            c->wide.carousel[slot]=address;
            c->wide.adjust_carousel_fade[slot]=false;
#ifdef NK2_CAROUSEL_OPACITY
            if (c->wide.opaque_menu) wide_carousel_host_boundary=true;
#endif
            uint32_t count=nk2_read_le32(list+0x4c);
            uint8_t *scroll=span(c,nk2_read_le32(list+0x34),0x38,false);
            if (count>1 && scroll && nk2_read_le32(scroll)==0x1cb938 &&
                !nk2_read_le32(scroll+0x24)) {
                uint32_t previous=nk2_read_le32(scroll+0x20);
                uint32_t pitch=nk2_read_le32(list+0x44);
                if (pitch && pitch<=4096) nk3_put_word(scroll+0x20,65536u/pitch);
                if (menu==29) c->wide.cup_scroll=nk2_read_le32(list+0x34);
                if (nk2_touch_latency(c->display))
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                        "carousel_gesture menu=%u width=%u cards=%u gain_q16=%u->%u",
                        menu,nk2_read_le32(list+0x10),count,previous,
                        nk2_read_le32(scroll+0x20));
            }
            if (c->wide.extent<=480) continue;
            const uint8_t *items=count && count<=64 ? span(c,nk2_read_le32(list+0x54),count*4,true) : NULL;
            int width=(int)nk2_read_le32(list+0x10), pitch=(int)nk2_read_le32(list+0x44), widest=0;
            for (unsigned k=0;items && k<count;++k) {
                const uint8_t *item=span(c,nk2_read_le32(items+k*4),0x14,true);
                if (!item || nk2_read_le32(item)!=0x1cb974) break;
                int item_width=(int)nk2_read_le32(item+0x10);
                if (item_width>widest && item_width<=width) widest=item_width;
            }
            if (width!=c->wide.extent || pitch<1 || widest<1) continue;
            int next=pitch;
            if (count>=4) {
                int inset=nk2_hud_cutout_inset(c->display);
                int fit=(width-2*inset-widest)/4;
                // Partially reveal the two outer cards on narrower landscape surfaces.
                int minimum=widest*7/8;
                if (fit<minimum) fit=minimum;
                if (fit<pitch) next=fit;
            }
            if (next!=pitch) nk3_put_word(list+0x44,(uint32_t)next);
            if (scroll && nk2_read_le32(scroll)==0x1cb938 &&
                !nk2_read_le32(scroll+0x24))
                nk3_put_word(scroll+0x20,65536u/(uint32_t)next);
            if (next!=pitch || (menu==18 && count==2)) {
                c->wide.adjust_carousel_fade[slot]=true;
                wide_carousel_host_boundary=true;
            }
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "wide_carousel_layout menu=%u count=%u width=%d item=%d pitch=%d->%d",
                menu,count,width,widest,pitch,next);
        }
    }
}

static void fade_wide_carousel_item(Context *c,uint32_t *r) {
    // UIMenuList::_paintItem calls UIMenuIcon::setPaintTransparency with the
    // owning list in r6 and the card's signed Q16 offset from selection in r11.
    unsigned slot=0;
#ifdef NK2_CAROUSEL_OPACITY
    c->wide.icon=0;
    c->wide.recolor=false;
    for (;slot<c->wide.carousel_count;++slot)
        if (c->wide.carousel[slot]==r[6]) break;
#else
    for (;slot<c->wide.carousel_count;++slot)
        if (c->wide.carousel[slot]==r[6] && c->wide.adjust_carousel_fade[slot]) break;
#endif
    if (slot==c->wide.carousel_count) return;
    const uint8_t *list=span(c,r[6],0x64,true);
    if (!list || !carousel_vtable(nk2_read_le32(list))) return;
    int64_t offset=(int32_t)r[11];
    unsigned distance=(unsigned)(offset<0 ? -offset : offset);
#ifdef NK2_CAROUSEL_OPACITY
#ifdef NK2_FAULT_TRACE
    c->wide.probe_offset=(int32_t)offset;
#endif
    const uint8_t *icon=c->wide.opaque_menu ? span(c,r[0],4,true) : NULL;
    if (icon && nk2_read_le32(icon)==0x1cb974) c->wide.icon=r[0];
    if (!c->wide.adjust_carousel_fade[slot]) {
        c->wide.card=nk2_card_paint(distance,0x10000,2,r[1]);
        return;
    }
#endif
    // Even loops have one card opposite the selection. Fade at different
    // distances on either side so its two wrap positions never show together.
    unsigned start=0x20000, end=0x28000;
    unsigned count=nk2_read_le32(list+0x4c);
    if (count==4) {
        start=offset<0 ? 0x14000 : 0x20000;
        end=offset<0 ? 0x1a000 : 0x26000;
    } else if (count==2) {
        start=offset<0 ? 0x8000 : 0x10000;
        end=offset<0 ? 0xc000 : 0x14000;
    }
    unsigned transparency=0x10000;
    if (distance<=start) transparency=distance/4;
    else if (distance<end) {
        unsigned remaining=end-distance;
        transparency=0x10000-remaining*(0x10000-start/4)/(end-start);
    }
    unsigned transition=nk2_read_le32(list+0x60);
    if (transition<=0x10000)
        r[1]=0x10000-((uint64_t)(0x10000-transition)*(0x10000-transparency)>>16);
#ifdef NK2_CAROUSEL_OPACITY
    // Keep the carousel's edge fade and the frontend transition as coverage.
    // The normal side-card attenuation belongs to RGB, not to texture alpha.
    c->wide.card=nk2_card_paint(distance,start,4,r[1]);
#endif
    if (distance>=0x1f000 && distance<=0x21000 && transition==0 &&
        c->wide.paint_reports<2 && nk2_touch_latency(c->display)) {
        ++c->wide.paint_reports;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_carousel_outer list=%x offset_q16=%d transparency_q16=%u",
            r[6],(int)offset,r[1]);
    }
}

static void report_wide_carousel_selection(Context *c,uint32_t menu) {
    if (!c->wide.carousel_count) return;
    const uint8_t *list=span(c,c->wide.carousel[c->wide.carousel_count-1],0x50,true);
    if (!list || !carousel_vtable(nk2_read_le32(list))) return;
    const uint8_t *scroll=span(c,nk2_read_le32(list+0x34),8,true);
    if (!scroll) return;
    uint32_t position=nk2_read_le32(scroll+4);
    uint32_t count=nk2_read_le32(list+0x4c);
    if (!count || count>64 || position>=(count<<16)) return;
    unsigned index=((position+0x8000)>>16)%count;
    bool settled=(position&0xffff)==0;
    if (menu==29 && c->wide.cup_pointer)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","cup_visual frame=%u position_q16=%u",
                            c->frame,position);
    unsigned selection=index*2+settled;
    if (selection==c->wide.reported_selection) return;
    c->wide.reported_selection=selection;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_carousel_selected menu=%u index=%u count=%u settled=%u",
        menu,index,count,settled);
}

static void restore_wide_carousel_hit_targets(Context *c) {
    if (c->wide.extent<=480) return;
    for (unsigned i=0;i<c->wide.carousel_count;++i) {
        uint32_t address=c->wide.carousel[i];
        const uint8_t *list=span(c,address,0x78,true);
        if (!list || !carousel_vtable(nk2_read_le32(list))) continue;
        uint32_t count=nk2_read_le32(list+0x4c);
        if (!count || count>64) continue;
        const uint8_t *scroll=span(c,nk2_read_le32(list+0x34),8,true);
        if (!scroll) continue;
        uint32_t position=nk2_read_le32(scroll+4), selected=position>>16;
        if ((position&0xffff) || selected>=count) continue;
        const uint8_t *items=span(c,nk2_read_le32(list+0x54),count*4,true);
        uint32_t item_address=items ? nk2_read_le32(items+selected*4) : 0;
        uint8_t *item=span(c,item_address,0x5c,false);
        if (!item || nk2_read_le32(item)!=0x1cb974) continue;
        int width=(int)nk2_read_le32(list+0x10), item_width=(int)nk2_read_le32(item+0x10);
        if (width<=0 || width>c->wide.extent || item_width<=0 || item_width>width) continue;
        // The wrap pass can draw the selected icon a second time outside
        // the central position. Keep the original hit test on its front copy.
        int anchor=width/2-item_width/2, previous=(int)nk2_read_le32(item+8);
        if (previous==anchor) continue;
        uint32_t hit=nk2_read_le32(item+0x24);
        if (hit && hit!=item_address+0x4c) continue;
        nk3_put_word(item+8,(uint32_t)anchor);
        // UIButton::_updateMouseWindow keeps a separate rectangle when an
        // icon has touch padding. Translate it with the visual anchor.
        if (hit) nk3_put_word(item+0x4c,nk2_read_le32(item+0x4c)+(uint32_t)(anchor-previous));
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_carousel_hit index=%u count=%u x=%d->%d width=%d padded=%d",
                            selected,count,previous,anchor,item_width,hit!=0);
    }
}

static void settle_cup_drag(Context *c,uint32_t *r,bool cancelled) {
    unsigned event=r[3]&255, pointer=r[3]>>16;
    if (event==1 && !c->wide.cup_pointer) {
        c->wide.cup_pointer=pointer;
        c->wide.cup_y=r[1];
    }
    if (pointer!=c->wide.cup_pointer) return;
    if (event==0) c->wide.cup_pointer=0;
    uint8_t *scroll=span(c,c->wide.cup_scroll,0x38,false);
    if (!scroll || nk2_read_le32(scroll)!=0x1cb938 || !scroll[0xc]) return;
    int32_t start=(int32_t)nk2_read_le32(scroll+0x10);
    int32_t dx=start-(int32_t)r[0];
    if (event!=0) return;
    int32_t origin=(int32_t)nk2_read_le32(scroll+0x1c);
    origin=(origin+0x8000)&~0xffff;
    int32_t travel=(int32_t)nk2_read_le32(scroll+0x30)-origin;
    bool advance=!cancelled && abs(dx)>=55 && abs(dx)>abs((int32_t)r[1]-(int32_t)c->wide.cup_y);
    int direction=dx<0 ? -1 : 1;
    int distance=advance ? abs(travel) : 0;
    // A small nudge should settle on the starting card. An intentional drag
    // enters the original one-slot snap range with a bounded distance and no fling.
    if (!advance) {
        if (travel>0x4000) travel=0x4000;
        if (travel< -0x4000) travel=-0x4000;
    } else {
        if (distance<0x2800) distance=0x2800;
        if (distance>0xa000) distance=0xa000;
        travel=direction*distance;
    }
    nk3_put_word(scroll+0x18,advance ? (uint32_t)direction : 0);
    nk3_put_word(scroll+0x1c,(uint32_t)origin);
    nk3_put_word(scroll+0x2c,0);
    nk3_put_word(scroll+0x30,(uint32_t)(origin+travel));
    if (nk2_touch_latency(c->display))
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","cup_drag_release dx=%d advance=%u travel_q16=%d",
                            dx,advance,travel);
}

static int32_t interpolate_angle(int32_t before,int32_t current,uint32_t fraction) {
    const int32_t turn=360<<16;
    int64_t delta=((int64_t)current-before)%turn;
    if (delta>turn/2) delta-=turn;
    if (delta< -turn/2) delta+=turn;
    return (int32_t)(((int64_t)before+delta*fraction/65536)%turn);
}

static uint32_t present_mask_rotation(Context *c,uint32_t angle_word,uint32_t group) {
    // renderWeapon keeps object+0x34 in r6 when passing its computed angle to GLES.
    uint32_t owner=group-0x34;
    const uint8_t *object=span(c,owner,0xc0,true);
    if (!object) return angle_word;
    uint32_t type=nk2_read_le32(object), cart=nk2_read_le32(object+0x24);
    if ((type!=0x1ccb04 && type!=0x1ccab4) || !cart) return angle_word;
    uint32_t remaining=nk2_read_le32(object+0xb0), lifetime=nk2_read_le32(object+0xb4);
    uint32_t revolutions=nk2_read_le32(object+0xbc);
    if (!remaining || remaining>lifetime) return angle_word;
    unsigned slot=0;
    for (unsigned i=0;i<sizeof c->masks/sizeof c->masks[0];++i) {
        if (c->masks[i].owner==owner) { slot=i; break; }
        if (c->masks[i].frame<c->masks[slot].frame) slot=i;
    }
    uint32_t frame=c->frame;
    int32_t angle=(int32_t)angle_word;
    bool same=c->masks[slot].owner==owner && c->masks[slot].type==type &&
              c->masks[slot].cart==cart && c->masks[slot].lifetime==lifetime &&
              c->masks[slot].revolutions==revolutions &&
              frame-c->masks[slot].frame<=1 && remaining<=c->masks[slot].remaining;
    if (!same || c->masks[slot].tick!=c->mask_tick) {
        c->masks[slot].ready=same && c->mask_tick-c->masks[slot].tick==50;
        c->masks[slot].before=c->masks[slot].ready ? c->masks[slot].current : angle;
        c->masks[slot].current=angle;
        c->masks[slot].tick=c->mask_tick;
    }
    int32_t presented=c->masks[slot].ready ?
        interpolate_angle(c->masks[slot].before,angle,c->mask_fraction) : angle;
    if (c->observe_race && same && c->masks[slot].frame+1==frame && remaining==c->masks[slot].remaining) {
        ++c->mask_samples;
        c->mask_changes+=presented!=c->masks[slot].presented;
        if (c->mask_samples%12==0)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "mask_rotation frame=%u tick=%u fraction=%u original=%d presented=%d pairs=%u changes=%u",
                frame,c->mask_tick,c->mask_fraction,angle,presented,c->mask_samples,c->mask_changes);
    }
    c->masks[slot].owner=owner;
    c->masks[slot].cart=cart;
    c->masks[slot].type=type;
    c->masks[slot].lifetime=lifetime;
    c->masks[slot].remaining=remaining;
    c->masks[slot].revolutions=revolutions;
    c->masks[slot].frame=frame;
    c->masks[slot].presented=presented;
    return (uint32_t)presented;
}

static _Thread_local Context *frame_services;

#ifdef NK2_BRIDGE_088
#include "bridge_visibility.inc"
#endif

#include "play_pose_samples.inc"

int nk2_frame_multiplayer_entry(void) {
    return frame_services && nk2_multiplayer_status(frame_services->display);
}

#ifdef NK2_HUD_25
uint32_t nk2_frame_display_fraction(uint32_t lr,uint32_t fraction,uint32_t stack) {
    Context *c=frame_services;
    if (!c || lr!=0xeabc || c->mask_clock<0x90) return fraction;
    if (fraction!=65536) {
        c->rendered_time_effect=false;
        return fraction;
    }
    if (nk2_raster_scale(c->display)<=1) return fraction;
    const uint8_t *engine=span(c,c->mask_clock-0x90,0xa2,true);
    const uint8_t *time=span(c,stack,4,true);
    if (!engine || !time || nk2_read_le32(engine)!=0x1c8720 || engine[0x94] ||
        !engine[0xa0] || engine[0xa1]) return fraction;
    const uint8_t *hud=span(c,nk2_read_le32(engine+0x34),0x38,true);
    if (!hud || nk2_read_le32(hud)!=0x1ca294) return fraction;
    const uint8_t *kart=span(c,nk2_read_le32(hud+0x34),0x14,true);
    if (!kart || nk2_read_le32(kart)!=0x1c8c40 || nk2_read_le32(kart+0x10)) return fraction;
    // GameEngine::update aligns [sp] to its consumed 50 ms step before
    // deciding the original render alpha. Use its ordinary calculation here
    // for the world draw only. The time effect and simulation stay untouched.
    uint32_t elapsed=nk2_read_le32(time)-nk2_read_le32(engine+0x90);
    if (elapsed>=50) return fraction;
    uint32_t smoothed=elapsed*65536u/50;
    if (c->observe_race && !c->rendered_time_effect)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","time_effect_render=%u elapsed_ms=%u alpha=%u player_multiplier=0",
                            c->frame,elapsed,smoothed);
    c->rendered_time_effect=true;
    return smoothed;
}
#endif

void nk2_frame_visual_fraction(uint32_t lr,uint32_t fraction) {
    if (lr!=0xeabc) return;
    Context *c=frame_services;
    if (!c || !c->mask_clock) return;
    const uint8_t *clock=span(c,c->mask_clock,4,true);
    c->mask_tick=clock ? nk2_read_le32(clock) : 0;
    c->mask_fraction=fraction<=65536 ? fraction : 65536;
}

uint32_t nk2_frame_mask_angle(uint32_t lr,uint32_t angle,uint32_t group) {
    if (lr!=0x92350) return angle;
    Context *c=frame_services;
    return c && c->mask_tick ? present_mask_rotation(c,angle,group) : angle;
}

static uint32_t sample_wheel_angle(unsigned channel,uint32_t owner,int32_t value) {
    Context *c=frame_services;
    if (!c || !owner || !c->mask_tick) return (uint32_t)value;
    unsigned slot=0;
    for (unsigned i=0;i<8;++i) {
        if (c->wheel_angles[channel][i].owner==owner) { slot=i; break; }
        if (c->wheel_angles[channel][i].frame<c->wheel_angles[channel][slot].frame) slot=i;
    }
    const bool same=c->wheel_angles[channel][slot].owner==owner &&
                    c->frame-c->wheel_angles[channel][slot].frame<=2;
    if (!same || c->wheel_angles[channel][slot].tick!=c->mask_tick) {
        c->wheel_angles[channel][slot].ready=same && c->mask_tick-c->wheel_angles[channel][slot].tick==50;
        c->wheel_angles[channel][slot].previous=c->wheel_angles[channel][slot].current;
        c->wheel_angles[channel][slot].current=value;
        c->wheel_angles[channel][slot].owner=owner;
        c->wheel_angles[channel][slot].tick=c->mask_tick;
    }
    c->wheel_angles[channel][slot].frame=c->frame;
    if (!c->wheel_angles[channel][slot].ready) return (uint32_t)value;
    const int32_t previous=c->wheel_angles[channel][slot].previous;
    const int32_t delta=(int32_t)((uint32_t)value-(uint32_t)previous);
    const int32_t angle=(int32_t)((uint32_t)previous+(uint32_t)((int64_t)delta*c->mask_fraction/65536));
    if (c->observe_race && previous!=value && c->wheel_samples++<96)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "wheel_visual frame=%u tick=%u channel=%u owner=%x source=%d angle=%d",
            c->frame,c->mask_tick,channel,owner,value,angle);
    return (uint32_t)angle;
}

uint32_t nk2_frame_wheel_spin(uint32_t lr,uint32_t owner,uint32_t angle) {
    if (lr!=0x13234 && lr!=0x13348 && lr!=0x13438) return angle;
    return sample_wheel_angle(1,owner,(int32_t)angle);
}

uint32_t nk2_frame_wheel_steer(uint32_t owner,uint32_t angle) {
    return sample_wheel_angle(0,owner,(int32_t)angle);
}

uint32_t nk2_frame_collectible(uint32_t quotient,uint32_t object,uint32_t index) {
    Context *c=frame_services;
    if (!c || !c->mask_tick || quotient>=65536) return quotient;
    const uint8_t *hud=span(c,object,0x90,true);
    if (!hud || index>=nk2_read_le32(hud+0x7c) || index>63) return quotient;
    uint32_t times=nk2_read_le32(hud+0x84);
    const uint8_t *entry=span(c,times,4*(index+1),true);
    uint32_t duration=nk2_read_le32(hud+0x74), now=nk2_read_le32(hud+0x8c);
    if (!entry || !duration) return quotient;
    uint32_t start=nk2_read_le32(entry+4*index);
    if (start>now) return quotient;
    const uint64_t age=(uint64_t)(now-start)<<16;
    if (age/duration!=quotient) return quotient;
    const uint64_t sampled=age+50*(uint64_t)c->mask_fraction;
    if (c->observe_race && c->collectible_samples++<96)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "collectible_flight frame=%u tick=%u age_q16=%llu sampled_age_q16=%llu duration_ms=%u",
            c->frame,c->mask_tick,(unsigned long long)age,(unsigned long long)sampled,duration);
    uint64_t progress=sampled/duration;
    return progress<65536 ? (uint32_t)progress : 65536;
}

uint64_t nk2_frame_effect_cover(uint32_t x,uint32_t y,uint32_t width,uint32_t stack) {
    Context *c=frame_services;
    if (c && c->wide.extent>480 && width==480 && !y &&
        (!x || x==(unsigned)(c->wide.extent-480)/2)) {
        const uint8_t *height=span(c,stack,4,true);
        if (height && nk2_read_le32(height)==320) {
            if (c->observe_race && c->effect_cover_samples++<12)
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                    "effect_cover frame=%u original=%u,0,480,320 drawable=0,0,%d,320",c->frame,x,c->wide.extent);
            return (uint64_t)c->wide.extent<<32;
        }
    }
    return ((uint64_t)width<<32)|x;
}

static bool same_race_after_pause(Context *c,uint32_t frontend,uint32_t state) {
    const uint32_t *r=c->state->r;
    if (r[0]!=frontend || r[1]!=4 || r[2]!=frontend+0x78 || r[6]!=UINT32_MAX) return false;
    const uint8_t *script=span(c,r[5],0x50,true);
    if (!script || nk2_read_le32(script+0x4c)!=frontend) return false;
    const uint8_t *context=span(c,nk2_read_le32(script+0x48),0x80,true);
    const uint8_t *game=context ? span(c,nk2_read_le32(context+0x7c),0xa1,true) : NULL;
    // resumeGame clears +0x94. The current GameState must still be the one
    // passed to startRaceTimer before this particular pause menu opened.
    return game && nk2_read_le32(game)==0x1c8720 && nk2_read_le32(game+0x2c)==state &&
           !game[0x94] && game[0xa0];
}
#endif

static int run_first_frames(Context *c) {
    static const uint32_t bindings[][2]={
#include "frame_cells.inc"
    };
    static const uint32_t caller[][2]={
#include "launch_cells.inc"
    };
    ApplicationState *s=c->state;
    uint32_t *r=s->r;
#ifdef NK2_INTERACTIVE
    uint32_t pending_menu=0, pending_id=0, capture_at=0, grid_at=0, race_frame=0, race_sample=0;
    uint32_t race_state=0, laps_logged=UINT32_MAX, results_menu=0;
    uint32_t audio_prompt_idle_at=0;
    uint32_t race_track=0, pause_frontend=0, race_engine=0;
#ifdef NK2_HUD_24
    uint32_t results_race_frame=0;
#endif
    uint32_t active_menu=UINT32_MAX;
    uint32_t layout_frontend=0;
    RaceObservation race_observation={0};
    RacePilot pilot={0};
#if defined(NK2_ITEM_REVIEW) && defined(NK2_PLAY_AUDIO)
    unsigned item_review=(unsigned)nk2_fault_trace_option(c->display,"itemReview");
    if (item_review>3) item_review=0;
    unsigned item_review_index=0;
    uint32_t item_review_next=0;
#endif
    unsigned requested_hz=nk2_presentation_hz(c->display), previous_tick=0, previous_presents=0;
    uint32_t scheduler_clock=0;
    int64_t previous_tick_wall=0, previous_cadence=0;
    bool phase_profile=nk2_race_phase_profile(c->display);
    bool profile_race_budget=phase_profile || nk2_presentation_profile(c->display);
    int64_t callback_started=0;
    struct timespec phase_cpu_start={0};
    RacePhases phases={0}, phase_totals[2]={0};
    uint32_t callback_tick=0;
    struct { unsigned samples, misses; int64_t ns, peak; } budget[2]={{0}};
    bool presentation_race=false;
    bool test_driver=nk2_race_pilot(c->display);
    uint64_t event=0;
    unsigned input_stage=0, sensor_samples=0, joystick_events=0;
    unsigned touch_batches=0;
    bool touch_latency=nk2_touch_latency(c->display);
    int64_t touch_polled_at=0, touch_waiting_for_present=0;
    uint32_t touch_present_target=0;
    if (nk2_play_memory_size<=boot_ram+65536) return -260;
    memcpy(s->bytes+nk2_play_memory_size-65536,s->bytes+boot_ram-65536,65536+80);
    memset(s->bytes+boot_ram-65536,0,65536+80);
    c->runtime->memory.size=nk2_play_memory_size-65536;
#ifdef NK2_PLAY_AUDIO
    c->runtime->invoke=invoke_audio_callback;
    c->runtime->opaque=c;
    c->loading_audio.trial=nk2_audio_loading_trial(c->display);
#ifdef NK2_FAULT_TRACE
    c->audio_trace=nk2_fault_trace_option(c->display,"audioTrace")!=0;
#endif
#endif
#endif
    for (size_t i=0; !nk2_cold_inputs && i<sizeof bindings/sizeof *bindings;i++)
        nk3_put_word(s->bytes+0x5000+(bindings[i][0]-0x1c7000),bindings[i][1]);
    for (size_t i=0;!nk2_cold_inputs && i<sizeof caller/sizeof *caller;i++) {
        uint8_t *p=span(c,caller[i][0],4,false);
        if (!p) return -260;
        nk3_put_word(p,caller[i][1]);
    }
    c->diagnostics=nk2_frame_diagnostics(c->display);
    c->observe_race=nk2_observe_race(c->display);
#ifdef NK2_TUNNEL_WITNESS
    c->tunnel_witness_id=nk2_fault_trace_option(c->display,"tunnelWitness");
    if (c->tunnel_witness_id) tunnel_arm(c);
#endif
#ifdef NK2_FAULT_TRACE
    c->draw_trace_frame=nk2_fault_trace_option(c->display,"drawTraceFrame");
    c->draw_trace_skip=nk2_fault_trace_option(c->display,"drawTraceSkip");
    c->draw_trace_texture=nk2_fault_trace_option(c->display,"drawTraceTexture");
    c->draw_trace_blue=nk2_fault_trace_option(c->display,"drawTraceBlue")!=0;
    c->draw_trace_purple=nk2_fault_trace_option(c->display,"drawTracePurple")!=0;
    c->draw_trace_distance=nk2_fault_trace_option(c->display,"drawTraceDistance");
#ifdef NK2_CAROUSEL_OPACITY
    c->wide.probe=(unsigned)nk2_fault_trace_option(c->display,"carouselOpacityProbe");
#endif
    c->scan_id=nk2_fault_trace_option(c->display,"tunnelScan");
    c->crate_scan_id=nk2_fault_trace_option(c->display,"crateScan");
    c->crate_sampler_trial=nk2_fault_trace_option(c->display,"crateSamplerTrial");
    c->legacy_ground_filter=nk2_fault_trace_option(c->display,"legacyGroundFilter")!=0;
    c->legacy_clock_mask=nk2_fault_trace_option(c->display,"legacyClockMask")!=0;
    c->graphics_burst=nk2_fault_trace_option(c->display,"graphicsBurst");
    unsigned frames=nk2_fault_trace_option(c->display,"graphicsBurstCount");
    c->graphics_burst_count=frames>24 ? 24 : frames;
    c->graphics_pilot_offset=nk2_fault_trace_option(c->display,"graphicsPilotOffset");
#endif
    c->periodic_frames=nk2_periodic_frame_evidence(c->display);
    unsigned index_mode=nk2_index_buffer_mode(c->display);
    if (index_mode && !(c->index_trial=nk2_index_trial_create(index_mode)))
        __android_log_print(ANDROID_LOG_WARN,"NK2Manager","index_trial_inconclusive=allocation");
    if (c->index_trial || c->observe_race || c->diagnostics) {
        // Original PVFS instance and index constructed by the Mach-O. The key
        // is the case-insensitive PVFS::Hash of the .trk path in database.xml.
        const uint8_t *vfs=span(c,nk2_image_word(s,0x1d5780),16,true);
        unsigned count=vfs ? nk2_read_le32(vfs+4) : 0;
        const uint8_t *index=count==787 ? span(c,nk2_read_le32(vfs+8),count*12,true) : NULL;
        for (unsigned i=0;index && i<count;++i) {
            uint32_t key=nk2_read_le32(index+i*12+4);
            const Nk2TrackResource *track=nk2_track_for_key(key);
            if (track) c->track_offsets[track-nk2_tracks]=nk2_read_le32(index+i*12);
        }
    }
    int64_t deadline=0, window_start=0;
#ifdef NK2_ACTIVITY_LIFECYCLE
    int64_t suspended_at=0;
#endif
    FrameExits exits={0};
    struct { int64_t aot, graphics, present, io, other, sleep; unsigned entries; } profile={0};
    bool phase_active=false;
    for (unsigned step=0;step<8000000;step++) {
        if (r[15]==0x3000a000) {
#ifdef NK2_INTERACTIVE
            if (layout_frontend) {
                layout_wide_carousels(c,layout_frontend,active_menu);
                layout_frontend=0;
            }
            if (!input_stage) {
                int64_t next=nk2_poll_touch(c->display);
#ifdef NK2_ACTIVITY_LIFECYCLE
                if (next==-2) {
                    r[0]=c->delegate;
                    r[14]=0x3000a000;
                    r[15]=0x1386c0;
                    input_stage=5;
                } else {
#endif
                if (next<0) return -266;
                event=(uint64_t)next;
                bool pilot_axes=!event && test_driver && race_frame && pilot_sample(c,&race_observation,&pilot,r);
                if (!event && test_driver) event=pilot_touch(c,&pilot,race_frame && !race_observation.results);
                // Keep race input and sensor ordering at the original timer boundary.
                if (event) {
                    touch_polled_at=touch_latency ? monotonic_ns() : 0;
                    r[14]=0x3000a000;
                    r[15]=0x12fb6c; // GetOrient
                    input_stage=1;
                } else if (pilot_axes || nk2_acceleration(c->display,r)) {
                    r[14]=0x3000a000;
                    r[15]=0x12e090;
                    input_stage=4;
                }
#ifdef NK2_ACTIVITY_LIFECYCLE
                }
#endif
            } else if (input_stage==1 || input_stage==2) {
                unsigned orient=input_stage==1?r[0]:0;
                unsigned x=event&1023, y=(event>>10)&1023;
                if (input_stage==1 && !presentation_race && ((event>>24)&3)!=2)
                    restore_wide_carousel_hit_targets(c);
                unsigned reversed_width=c->wide.extent>480 ? (unsigned)c->wide.extent-1 : 480;
                r[0]=orient==2 ? x : orient==8 ? reversed_width-x : 320-y;
                r[1]=orient==2 ? y : orient==8 ? 320-y : x;
                r[2]=1;
                r[3]=(uint32_t)(event>>32)<<16 | ((event>>24)&3);
                if (input_stage==1 && active_menu==29) settle_cup_drag(c,r,(event&(UINT64_C(1)<<29))!=0);
                r[14]=0x3000a000;
                r[15]=0x12fb9c; // OnEvent
                if (touch_latency || c->observe_race || (r[3]&255)!=2)
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","touch=%u xy=%u,%u orient=%u frame=%u pointer=%u",
                                        r[3]&255,r[0],r[1],orient,c->frame,r[3]>>16);
                input_stage=(orient==8 && !(r[3]&255)) ? 2 : 3;
            }
#ifdef NK2_ACTIVITY_LIFECYCLE
            else if (input_stage==5) {
                touch_waiting_for_present=0;
                suspended_at=monotonic_ns();
                if (!nk2_wait_active_surface(c->display,c->frame)) return -266;
                r[0]=c->delegate;
                r[14]=0x3000a000;
                r[15]=0x138678;
                input_stage=6;
            } else if (input_stage==6) {
                int64_t parked=monotonic_ns()-suspended_at;
                if (window_start) window_start+=parked;
                previous_tick_wall=0;
                deadline=0;
                input_stage=0;
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","activity_resumed=%u parked_ms=%lld interval_ns=%lld",
                                    c->frame,(long long)(parked/1000000),(long long)c->interval_ns);
            }
#endif
            else {
                // Bit 28 links changed pointers from the same Android MotionEvent.
                // The original touchesMoved loop at 0x131e60 dispatches its set together.
                if (input_stage==3 && touch_polled_at) {
                    int64_t now=monotonic_ns();
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                        "touch_guest=%u frame=%u menu=%u poll_to_guest_us=%lld",
                        (unsigned)((event>>24)&3),c->frame,active_menu,(long long)((now-touch_polled_at)/1000));
                    if (!touch_waiting_for_present) {
                        touch_waiting_for_present=touch_polled_at;
                        touch_present_target=c->presentations+1;
                    }
                    touch_polled_at=0;
                }
                if (input_stage==3 && ((event & (UINT64_C(1)<<28)) || ++touch_batches<8)) {
                    input_stage=0;
                    continue;
                }
                if (input_stage==4 && ++sensor_samples==1)
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","accelerometer=android joystick=returned");
                input_stage=0;
            }
        }
        if (r[15]==0x3000a000) {
            if (!c->visible || !c->timer) return -261;
            ++c->frame;
            touch_batches=0;
            if (touch_latency) report_wide_carousel_selection(c,active_menu);
            uint32_t scene_race_frame=race_frame;
#ifdef NK2_HUD_24
            if (results_race_frame && index_mode==NK2_INDEX_QUALIFIED) scene_race_frame=results_race_frame;
#endif
            if (scene_race_frame && c->index_trial && !nk2_index_trial_frame(c->index_trial,c->frame-scene_race_frame))
                return -269;
            step=0;
#else
            if (!c->visible || !c->timer || ++c->frame>3600) return -261;
#endif
            int64_t now=monotonic_ns();
#ifdef NK2_PLAY_AUDIO
            int64_t audio_started=now;
#ifdef NK2_FAULT_TRACE
            if (c->audio_trace && c->runtime->queue.playing) {
                AAudioStream *stream=c->runtime->queue.pcm.stream;
                int xruns=AAudioStream_getXRunCount(stream);
                int64_t gap=c->trace_last_pump ? now-c->trace_last_pump : 0;
                bool new_stream=c->trace_audio_generation!=c->audio_generation;
                if (new_stream || xruns!=c->trace_xruns || gap>=INT64_C(40000000)) {
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                        "audio_boundary frame=%u menu=%u xruns=%d previous=%d generation=%u new=%d gap_us=%lld pending=%lld callbacks=%u",
                        c->frame,active_menu,xruns,c->trace_xruns,c->audio_generation,new_stream,(long long)(gap/1000),
                        (long long)(AAudioStream_getFramesWritten(stream)-AAudioStream_getFramesRead(stream)),c->queue_callbacks);
                }
                c->trace_audio_generation=c->audio_generation;
                c->trace_xruns=xruns;
                c->trace_last_pump=now;
            }
#endif
            if (!pump_game_audio(c)) return -268;
            now=monotonic_ns();
#ifdef NK2_INTERACTIVE
            if (phase_active) phases.ns[RACE_AUDIO]+=now-audio_started;
#else
            (void)audio_started;
#endif
#endif
            if (window_start && (c->frame-1)%60==0) {
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                    "perf_end=%u frames=60 wall_us=%lld diagnostics=%d aot_us=%lld entries=%u gles_us=%lld present_us=%lld io_us=%lld host_us=%lld wait_us=%lld",
                    c->frame-1,(long long)((now-window_start)/1000),c->diagnostics,(long long)(profile.aot/1000),
                    profile.entries,(long long)(profile.graphics/1000),(long long)(profile.present/1000),
                    (long long)(profile.io/1000),(long long)(profile.other/1000),(long long)(profile.sleep/1000));
                if (c->diagnostics) {
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                        "draw_index_end=%u calls=%u indices=%llu max_count=%u scan_us=%llu driver_us=%llu driver_cpu_us=%llu sample_us=%llu consecutive=%u equal_bytes=%u unsampled=%u prefix_bytes=%llu span_bytes=%llu slowest_us=%llu slow_count=%u slow_range=%u-%u",
                        c->frame-1,c->index_stats.calls,(unsigned long long)c->index_stats.indices,
                        c->index_stats.max_count,(unsigned long long)(c->index_stats.scan_ns/1000),
                        (unsigned long long)(c->index_stats.driver_ns/1000),(unsigned long long)(c->index_stats.driver_cpu_ns/1000),
                        (unsigned long long)(c->index_stats.sample_ns/1000),
                        c->index_stats.consecutive,c->index_stats.reused,c->index_stats.too_large,
                        (unsigned long long)c->index_stats.prefix_bytes,(unsigned long long)c->index_stats.span_bytes,
                        (unsigned long long)(c->index_stats.slowest_ns/1000),c->index_stats.slow_count,
                        c->index_stats.slow_first,c->index_stats.slow_last);
                    memset(&c->index_stats,0,sizeof c->index_stats);
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","gl_checks=%u gl_check_us=%lld end=%u",
                                        c->gl_checks,(long long)(c->gl_check_ns/1000),c->frame-1);
                    c->gl_checks=0;
                    c->gl_check_ns=0;
                }
                if (c->diagnostics) report_frame_exits(&exits,c->frame-1);
                memset(&profile,0,sizeof profile);
                window_start=now;
            }
#ifdef NK2_INTERACTIVE
#if defined(NK2_ITEM_REVIEW) && defined(NK2_PLAY_AUDIO)
            if (item_review && test_driver && c->observe_race && presentation_race &&
                race_frame && !race_observation.results && item_review_index<(item_review==1 ? 10u : 1u) &&
                c->frame-race_frame>=540 && c->frame>=item_review_next) {
                const bool attack=item_review!=1;
                if (!grant_review_item(c,&race_observation,attack ? 3 : item_review_index,
                                       attack ? item_review : 0)) return -270;
                ++item_review_index;
                item_review_next=c->frame+420;
            }
#endif
            if (c->observe_race && race_observation.cart && !race_observation.results)
                sample_player(c,&race_observation);
            if (c->diagnostics && race_state && (c->frame-1)%60==0) {
                // GameState::getLapTimesCount() reads +0x84 in the original 1.0.5 executable.
                uint8_t *entry=span(c,race_state+0x84,4,false);
                if (entry && nk2_read_le32(entry)!=laps_logged) {
                    laps_logged=nk2_read_le32(entry);
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","lap_times=%u frame=%u",laps_logged,c->frame);
                }
            }
#endif
            if (c->periodic_frames && !window_start) window_start=now;
            int64_t cadence=c->interval_ns;
#ifdef NK2_INTERACTIVE
            if (audio_prompt_idle_at && c->frame>=audio_prompt_idle_at && cadence<INT64_C(33333333))
                cadence=INT64_C(33333333);
            requested_hz=nk2_presentation_hz(c->display);
            bool interactive_menu=active_menu!=UINT32_MAX && active_menu!=11 && active_menu!=12;
            if (requested_hz && interactive_menu)
                cadence=INT64_C(1000000000)/requested_hz;
            bool animated_race_scene=presentation_race;
#ifdef NK2_HUD_24
            animated_race_scene|=results_race_frame!=0;
#endif
            if (requested_hz && animated_race_scene) {
                cadence=INT64_C(1000000000)/requested_hz;
                if (profile_race_budget && scheduler_clock) {
                    const uint8_t *stamp=span(c,scheduler_clock,4,true);
                    uint32_t tick=stamp ? nk2_read_le32(stamp) : 0;
                    if (callback_started && stamp) {
                        unsigned steps=(tick-callback_tick)/50;
                        unsigned stepped=steps!=0;
                        int64_t elapsed=now-callback_started;
                        ++budget[stepped].samples;
                        budget[stepped].misses+=elapsed>cadence;
                        budget[stepped].ns+=elapsed;
                        if (elapsed>budget[stepped].peak) budget[stepped].peak=elapsed;
                        if (phase_active) {
                            struct timespec cpu;
                            int64_t used=0;
                            if (!clock_gettime(CLOCK_THREAD_CPUTIME_ID,&cpu))
                                used=(cpu.tv_sec-phase_cpu_start.tv_sec)*INT64_C(1000000000)+cpu.tv_nsec-phase_cpu_start.tv_nsec;
                            add_race_phases(&phase_totals[stepped],&phases,steps,used);
                        }
                    }
                    callback_tick=tick;
                    if (c->frame%120==0) {
                        for (unsigned i=0;i<2;++i) if (budget[i].samples) {
                            RacePhases *phase=&phase_totals[i];
                            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                                "race_callback_budget=%u physics=%u frames=%u exceed=%u mean_us=%lld peak_us=%lld",
                                c->frame,i,budget[i].samples,budget[i].misses,
                                (long long)(budget[i].ns/budget[i].samples/1000),(long long)(budget[i].peak/1000));
                            if (phase_profile) __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                                "race_callback_phases=%u physics=%u frames=%u wall_us=%lld cpu_us=%lld aot_us=%lld gles_us=%lld present_us=%lld audio_us=%lld host_us=%lld entries=%u gl_calls=%u steps=%u multi=%u",
                                c->frame,i,budget[i].samples,(long long)(budget[i].ns/1000),(long long)(phase->cpu_ns/1000),
                                (long long)(phase->ns[RACE_AOT]/1000),(long long)(phase->ns[RACE_GLES]/1000),
                                (long long)(phase->ns[RACE_PRESENT]/1000),(long long)(phase->ns[RACE_AUDIO]/1000),
                                (long long)(phase->ns[RACE_HOST]/1000),phase->entries,phase->gl_calls,phase->steps,phase->multi_step);
                        }
                        memset(budget,0,sizeof budget);
                        memset(phase_totals,0,sizeof phase_totals);
                    }
                }
                if (c->observe_race) sample_rendered_poses(c,&race_observation,scheduler_clock);
                if (c->frame%60==0 && scheduler_clock) {
                    const uint8_t *stamp=span(c,scheduler_clock,4,true);
                    if (stamp) {
                        unsigned tick=nk2_read_le32(stamp), delta=tick-previous_tick;
                        if (previous_tick_wall) __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                            "presentation_clock=%u requested_hz=%u presentations=%u wall_us=%lld scheduler_ms=%u delta_ms=%u fixed_steps=%u remainder_ms=%u",
                            c->frame,requested_hz,c->presentations-previous_presents,(long long)((now-previous_tick_wall)/1000),
                            tick,delta,delta/50,delta%50);
                        previous_tick=tick; previous_presents=c->presentations; previous_tick_wall=now;
                    }
                }
            }
            if (requested_hz && cadence!=previous_cadence) {
                deadline=0;
                previous_cadence=cadence;
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","presentation_cadence_ns=%lld original_timer_ns=%lld race=%u",
                                    (long long)cadence,(long long)c->interval_ns,presentation_race);
            }
#endif
            if (!deadline) {
                deadline=now+cadence;
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","timer_interval_ns=%lld",(long long)c->interval_ns);
            }
            // A repeating NSTimer coalesces missed firings. Each callback advances the game once.
            int64_t before_wait=now;
            if (now<deadline) {
                struct timespec target={deadline/1000000000,deadline%1000000000};
                int err;
                do {err=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&target,NULL);} while (err==EINTR);
                if (err) return -261;
                now=monotonic_ns();
            }
            if (c->diagnostics) profile.sleep+=now-before_wait;
            deadline+=((now>deadline ? (now-deadline)/cadence : 0)+1)*cadence;
#ifdef NK2_INTERACTIVE
            callback_started=profile_race_budget && presentation_race ? now : 0;
            phase_active=phase_profile && callback_started && !clock_gettime(CLOCK_THREAD_CPUTIME_ID,&phase_cpu_start);
            if (phase_active) memset(&phases,0,sizeof phases);
#endif
            r[0]=c->delegate;
            r[1]=c->selector;
            r[14]=0x3000a000;
            r[15]=0x1387b8;
        }
#ifdef NK2_INTERACTIVE
        c->inspect_pixels=(pending_menu && c->frame>=capture_at) || (grid_at && c->frame>=grid_at) ||
            (race_frame && race_sample<2 && c->frame>=race_frame+(race_sample?90:15)) ||
            (c->dialog && c->frame==c->menu_started+20);
#endif
        bool was_thumb=c->diagnostics && (s->cpsr&32);
#ifdef NK2_FAULT_TRACE
        bool trace_audio=c->audio_trace && c->runtime->queue.playing && !race_frame;
        uint32_t trace_pc=r[15];
#else
        const bool trace_audio=false;
#endif
        int64_t begin=c->diagnostics || phase_active || trace_audio ? monotonic_ns() : 0;
#ifdef NK2_PLAY_AUDIO
        int rc=dispatch_audio_or_frame(s);
#elif defined(NK2_INTERACTIVE)
        int rc=(s->cpsr&32) ? nk2_play_thumb_aot(s) : nk2_frame_aot(s);
#else
        int rc=(s->cpsr&32) ? nk2_thumb_aot(s) : nk2_frame_aot(s);
#endif
        if (begin) {
            int64_t elapsed=monotonic_ns()-begin;
#ifdef NK2_FAULT_TRACE
            if (trace_audio && elapsed>=INT64_C(15000000))
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                    "audio_slow frame=%u menu=%u aot=%x->%x wall_us=%lld",
                    c->frame,active_menu,trace_pc,r[15],(long long)(elapsed/1000));
#endif
            if (c->diagnostics) { profile.aot+=elapsed; ++profile.entries; }
#ifdef NK2_INTERACTIVE
            if (phase_active) { phases.ns[RACE_AOT]+=elapsed; ++phases.entries; }
#endif
        }
        if (rc) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","frame=%u rc=%d pc=%x lr=%x fault=%x addr=%x cpsr=%x",
                c->frame,rc,r[15],r[14],nk2_frame_fault[0],nk2_frame_fault[1],s->cpsr);
            return -262;
        }
#ifdef NK2_INTERACTIVE
        if (r[14]==0x6db2c && r[15]==0x6d4bc && c->wide.carousel_count) fade_wide_carousel_item(c,r);
        if (r[14]==0x22044 || r[14]==0x82be8) report_wide_projection(c,r);
#endif
#ifdef NK2_MENU
#ifdef NK2_INTERACTIVE
#ifdef NK2_HUD_24
        // The finish director still renders the current track behind results.
        // _freeRace is the guest boundary where that world is torn down.
        if (results_race_frame && r[15]==0x78538) {
            results_race_frame=c->mask_tick=c->mask_clock=scheduler_clock=0;
            memset(c->masks,0,sizeof c->masks);
            previous_tick_wall=0;
            if (c->index_trial) nk2_index_trial_end_race(c->index_trial);
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","results_scene_end frame=%u",c->frame);
        }
#endif
#ifdef NK2_HUD_25
        if (r[15]==0x78538) c->wide.item_button=0;
#endif
        // onGameEvent(1) keeps GameRules* in r4 and calls its onRaceStart slot.
        // Cup, Mission, Time Attack, Eliminator, Collector and Arcade each
        // pass rules->state in r0 to startRaceTimer with the active rules in r4.
        bool race_started=r[15]==0x210f0 &&
            (r[14]==0x97988 || r[14]==0x203d4 || r[14]==0x86b88 ||
             r[14]==0x65c28 || r[14]==0x96bb8 || r[14]==0x968f4);
        if (race_started && (requested_hz || c->wide.extent>480)) {
#ifdef NK2_HUD_25
            const uint8_t *grid_engine=race_engine ? span(c,race_engine,0x38,true) : NULL;
            if (!grid_engine || nk2_read_le32(grid_engine)!=0x1c8720 || nk2_read_le32(grid_engine+0x2c)!=r[0])
#endif
            race_engine=find_race_engine(c,r[0]);
#ifdef NK2_HUD_25
            if (nk2_raster_scale(c->display)==1)
#endif
            place_wide_hud_edges(c,race_engine);
        }
        if (race_started) {
            active_menu=UINT32_MAX;
            c->wide.carousel_count=0;
#ifdef NK2_CAROUSEL_OPACITY
            c->wide.opaque_menu=c->wide.icon=0;
#ifdef NK2_FAULT_TRACE
            c->wide.probe_menu=0;
#endif
#endif
            wide_carousel_host_boundary=false;
            memset(c->masks,0,sizeof c->masks);
            memset(c->wheel_angles,0,sizeof c->wheel_angles);
            memset(c->rider_poses,0,sizeof c->rider_poses);
            memset(c->crate_particles,0,sizeof c->crate_particles);
            c->mask_tick=c->mask_samples=c->mask_changes=0;
            c->mask_clock=race_engine && requested_hz ? race_engine+0x90 : 0;
        }
        if (race_started && (c->observe_race || requested_hz)) {
            presentation_race=true;
            callback_started=0;
            previous_tick_wall=0;
            if (c->texture_profile) {
                Nk2PvrtcStats stats;
                if (nk2_pvrtc_uploader_stats(c->texture_uploader,&stats))
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pvrtc_cache_race_hits=%llu decodes=%llu reused_rgba_bytes=%llu retained=%zu entries=%u",
                                        (unsigned long long)stats.cache_hits,(unsigned long long)stats.software_decodes,
                                        (unsigned long long)stats.reused_rgba_bytes,stats.retained_bytes,stats.retained_entries);
            }
            if (requested_hz) {
                // GameEngine::update writes the consumed type-0 fixed clock here.
                scheduler_clock=race_engine ? race_engine+0x90 : 0;
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","presentation_scheduler_clock=%x state=%x",scheduler_clock,r[0]);
            }
            race_observation=(RaceObservation){.state=r[0],.collector=r[14]==0x96bb8};
            pilot=(RacePilot){0};
            find_race_objects(c,&race_observation,r[4]);
#ifdef NK2_TUNNEL_WITNESS
            c->tunnel_engine=race_engine;
#endif
            if (c->observe_race && r[14]==0x203d4) observe_skill_start(c,&race_observation,r[4]);
        }
        if (r[15]==0x210f0 && !race_frame) {
            race_frame=c->race_started_at=c->frame;
            c->projection_sample.target_present=c->presentations+17;
            c->projection_sample.calls=c->projection_sample.states=0;
            race_track=race_started ? c->loaded_track : 0;
            if (c->index_trial) nk2_index_trial_begin_race(c->index_trial,race_track);
#ifdef NK2_PLAY_AUDIO
            c->race_audio=true;
            c->wave_bytes=0;
            c->wave_done=false;
            if (c->runtime->queue.playing)
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","audio_race_start=%u xruns=%d generation=%u",
                    c->frame,AAudioStream_getXRunCount(c->runtime->queue.pcm.stream),c->audio_generation);
#endif
            race_state=r[0];
            if (!nk2_save_menu(c->display,UINT32_MAX-3)) return -267;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_timer=start frame=%u lr=%x",race_frame,r[14]);
        }
        if (r[15]==0x1188c && input_stage==4) ++joystick_events;
        if (r[15]==0xd3160) {
            grid_at=c->frame+3;
#ifdef NK2_HUD_25
            // LoadingMenu::hide runs before the first visible grid. Applying
            // the HUD anchors at the start timer moves already visible art.
            if (c->wide.extent>480 && nk2_raster_scale(c->display)>1) {
                race_engine=find_race_engine(c,0);
                place_wide_hud_edges(c,race_engine);
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","wide_hud_grid frame=%u engine=%x",c->frame,race_engine);
            }
#endif
        }
        // GameScript::_raceLoop called leaveMenu(-1) after resumeGame. The
        // abort/restart cleanup at 0x79ca8 also calls resumeGame, but returns
        // from the loop without dispatching this frontend event.
        if (pause_frontend && r[15]==0xa288 && r[14]==0x79768) {
            if (race_frame && same_race_after_pause(c,pause_frontend,race_state)) {
                active_menu=UINT32_MAX;
                c->wide.carousel_count=0;
#ifdef NK2_CAROUSEL_OPACITY
                c->wide.opaque_menu=c->wide.icon=0;
#ifdef NK2_FAULT_TRACE
                c->wide.probe_menu=0;
#endif
#endif
                wide_carousel_host_boundary=false;
                place_wide_hud_edges(c,race_engine);
                presentation_race=true;
                previous_tick_wall=0;
                if (c->index_trial) nk2_index_trial_resume(c->index_trial,race_track);
                c->mask_clock=race_engine && requested_hz ? race_engine+0x90 : 0;
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_pause_resumed=%u state=%x pvfs=%08x requested_hz=%u",
                                    c->frame,race_state,race_track,requested_hz);
            }
            pause_frontend=0;
        }
        if (r[14]==0xa080) {
            uint8_t *obj=span(c,r[0],4,false);
            uint8_t *method=obj?span(c,nk2_read_le32(obj)+12,4,true):NULL;
            if (method && nk2_read_le32(method)==r[15]) {
                pending_menu=r[15];
                capture_at=c->frame+24;
                uint8_t *frontend=span(c,r[1],0x60,false);
                uint32_t count=frontend?nk2_read_le32(frontend+0x54):0;
                uint8_t *items=count && count<=1024?span(c,nk2_read_le32(frontend+0x5c),count*8,false):NULL;
                pending_id=UINT32_MAX;
                for (unsigned i=0;items && i<count;++i)
                    if (nk2_read_le32(items+i*8+4)==r[0]) { pending_id=nk2_read_le32(items+i*8); break; }
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","menu_init=%x frame=%u id=%u",pending_menu,c->frame,pending_id);
                active_menu=pending_id;
#ifdef NK2_RASTER_3
                if (c->texture_profile) {
                    c->texture_menu_frame=c->frame+20;
                    c->texture_menu_id=active_menu;
                }
#endif
                layout_frontend=r[1];
#ifdef NK2_GRAPHICS_OPTIONS
                if (pending_menu==0xbbda0) c->options.from_pause=pending_id==25;
                if (pending_id==1) nk2_apply_graphics_extent(c->display);
#endif
                audio_prompt_idle_at=pending_id==35 ? c->frame+60 : 0;
                pause_frontend=(race_frame && pending_menu==0x5f424 && (pending_id==3 || pending_id==4)) ? r[1] : 0;
                presentation_race=false;
                bool race_results=(pending_menu==0xc6b74 && pending_id==30) ||
                    (pending_menu==0x800e4 && pending_id==26) || (pending_menu==0xc1b9c && pending_id==27) ||
                    (pending_menu==0x8b654 && pending_id==33) || (pending_menu==0xbb358 && pending_id==34);
                bool retain_scene=false, retain_compact=false;
#ifdef NK2_HUD_24
                retain_scene=race_results && race_frame;
                retain_compact=retain_scene && index_mode==NK2_INDEX_QUALIFIED;
                results_race_frame=retain_scene ? race_frame : 0;
                if (retain_scene)
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","results_scene_live frame=%u race_frame=%u menu=%u compact=%d",
                                        c->frame,race_frame,pending_id,retain_compact);
#endif
                if (!retain_scene) {
                    c->mask_tick=c->mask_clock=0;
                    memset(c->masks,0,sizeof c->masks);
                    previous_tick_wall=0;
                }
                if (c->index_trial && !retain_compact) nk2_index_trial_menu(c->index_trial);
                if (pending_id==12 || pending_id==30) {
                    c->loaded_track=0;
                    c->pending_track=NULL;
                }
#ifdef NK2_PLAY_AUDIO
                if (pending_id!=UINT32_MAX && !begin_loading_audio(c,pending_id)) return -268;
#endif
                if (race_results) {
                    if (c->index_trial && !retain_compact) nk2_index_trial_end_race(c->index_trial);
                    if (pending_id==30) results_menu=r[0];
                    else {
                        if (c->observe_race && pending_id==26) observe_skill_result(c,&race_observation,r[0]);
                        if (c->observe_race && pending_id==27) observe_default_results(c,r[0]);
                        race_observation.results=true;
                    }
                    race_frame=c->race_started_at=0;
                    race_sample=0;
                    race_state=0;
                    laps_logged=UINT32_MAX;
                }
            }
        }
#endif
        if (r[15]==0x8bde4 && !c->dialog) {
            c->dialog=true;
            c->menu_started=c->frame;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","menu=35 show=%x frame=%u",r[15],c->frame);
        }
#endif
        const char *name=frame_import(r[15]);
        FrameExit *sample=NULL;
        if (c->diagnostics) {
            bool thumb=(s->cpsr&32)!=0;
            sample=record_frame_exit(&exits,r[15],thumb,was_thumb!=thumb,name);
        }
        if (!name) continue;
#ifdef NK2_INTERACTIVE
        if (r[15]==0x1952e0 && r[14]==0x1387d4 && r[0]==0) {
            // -[iFuseAppDelegate runFrame] calls exit(0) only when game_run returned 2.
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","application_exit=0 frame=%u",c->frame);
            return 2;
        }
#endif
        bool ok;
        int64_t *category=NULL;
        int64_t *phase_ns=NULL;
#ifdef NK2_INTERACTIVE
        if (phase_active) {
            enum RacePhase phase=RACE_HOST;
            if (!strcmp(name,"_objc_msgSend") && r[1]==0x19c54a) phase=RACE_PRESENT;
            else if (!strncmp(name,"_gl",3)) { phase=RACE_GLES; ++phases.gl_calls; }
            else if (!strncmp(name,"_Audio",6)) phase=RACE_AUDIO;
            phase_ns=&phases.ns[phase];
        }
#endif
        if (c->diagnostics) {
            category=&profile.other;
            if (!strcmp(name,"_objc_msgSend") && r[1]==0x19c54a) category=&profile.present;
            else if (!strncmp(name,"_gl",3)) category=&profile.graphics;
            else if (!strcmp(name,"_read") || !strcmp(name,"_open") || !strcmp(name,"_lseek") || !strcmp(name,"_write")) category=&profile.io;
        }
        if (category || phase_ns || trace_audio) begin=monotonic_ns();
        if (!strcmp(name,"_objc_msgSend")) ok=frame_objc(c,r);
        else {
            if (!strcmp(name,"_setjmp") || !strcmp(name,"_longjmp")) ok=task_jump(c,r,name[1]=='l');
            else if (!strncmp(name,"_gl",3)) ok=graphics(c,name,r);
            else ok=service(c,name,r);
            r[15]=r[14]&~1u;
            s->cpsr=(s->cpsr&~32u)|((r[14]&1)<<5);
        }
        if (category || phase_ns || trace_audio) {
            int64_t elapsed=monotonic_ns()-begin;
#ifdef NK2_FAULT_TRACE
            if (trace_audio && elapsed>=INT64_C(15000000))
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                    "audio_slow frame=%u menu=%u import=%s lr=%x wall_us=%lld",
                    c->frame,active_menu,name,r[14],(long long)(elapsed/1000));
#endif
            if (category) *category+=elapsed;
            if (phase_ns) *phase_ns+=elapsed;
            if (sample && category==&profile.graphics) sample->gles_ns+=elapsed;
        }
        if (!ok) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","frame=%u import=%s lr=%x args=%x,%x,%x,%x",
                                c->frame,name,r[14],r[0],r[1],r[2],r[3]);
            return -263;
        }
#ifdef NK2_PLAY_AUDIO
        if (c->loading_audio.trial && c->loading_audio.observed && !service_loading_audio(c,name)) return -268;
        if (c->loading_audio.observed && c->loading_audio.menu!=12 &&
            c->presentations>=c->loading_audio.first_present) finish_loading_audio(c);
#endif
        if (c->presentations==2 && c->frame==2 && c->draws!=2) return -264;
        if (!c->first_visible && c->presentations>=2 && c->frame==c->last_presented_frame && c->varied_pixels) {
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","first_visible=%u varied_pixels=%u",c->frame,c->varied_pixels);
            c->first_visible=true;
#ifndef NK2_MENU
            return 0;
#endif
        }
#ifdef NK2_MENU
        if (c->dialog && c->last_presented_frame==c->frame && c->frame==c->menu_started+20 && c->varied_pixels) {
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","menu=35 ready=1 frame=%u pixels=%u",c->frame,c->varied_pixels);
#ifndef NK2_INTERACTIVE
            return 0;
#else
            c->menu_started=UINT32_MAX-20;
#endif
        }
#ifdef NK2_INTERACTIVE
        if (touch_waiting_for_present && c->presentations==touch_present_target) {
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","touch_next_present=%u menu=%u poll_to_swap_us=%lld",
                c->frame,active_menu,(long long)((monotonic_ns()-touch_waiting_for_present)/1000));
            touch_waiting_for_present=0;
        }
#ifdef NK2_FAULT_TRACE
        if (c->draw_trace_present && c->presentations>c->draw_trace_present) {
            if (!nk2_save_fault_frame(c->display,c->draw_trace_frame,c->draw_trace_skip)) return -267;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","strip_frame=%u draws=%u skip=%u",
                                c->draw_trace_frame,c->draw_trace_ordinal,c->draw_trace_skip);
            c->draw_trace_frame=0;
            c->draw_trace_present=0;
        }
#endif
        if (pending_menu && c->last_presented_frame==c->frame && c->frame>=capture_at && c->varied_pixels) {
            if (!nk2_save_menu(c->display,pending_id)) return -267;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","menu_capture=%x frame=%u id=%u",pending_menu,c->frame,pending_id);
            if (c->observe_race && pending_id==30 && results_menu)
                observe_cup_results(c,&race_observation,results_menu);
            results_menu=0;
            pending_menu=0;
        }
        if (race_frame && race_sample<2 && c->last_presented_frame==c->frame && c->varied_pixels &&
            c->frame>=race_frame+(race_sample?90:15)) {
            if (!nk2_save_menu(c->display,UINT32_MAX-race_sample)) return -267;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_sample=%u frame=%u draws=%u pixels=%u sensor_samples=%u joystick_events=%u",
                                ++race_sample,c->frame,c->draws,c->varied_pixels,sensor_samples,joystick_events);
        }
        if (grid_at && c->last_presented_frame==c->frame && c->frame>=grid_at && c->varied_pixels) {
#ifdef NK2_PLAY_AUDIO
            finish_loading_audio(c);
#endif
            if (!nk2_save_menu(c->display,UINT32_MAX-2)) return -267;
#ifdef NK2_HUD_25
            // Menu textures are already in GL. Release the clean menu
            // payload mappings while the animated grid is still loading.
            nk2_release_menu_texture_pages(c->display);
#endif
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","loading_exit_presented=%u",c->frame);
            grid_at=0;
        }
#endif
#endif
    }
    return -265;
}

static int return_from_init(Context *c, uint32_t application) {
    ApplicationState *s = c->state;
    uint32_t *r = s->r;
    const uint8_t *app = span(c,application,60,false);
    const uint8_t *frame = span(c,r[13]+96,4,false);
    if (!app || !frame || r[3]!=1 || nk2_read_le32(app)!=0x1c7b3c ||
        nk2_read_le32(app+24)!=1 || c->head!=r[13]+96 || c->mutex_locked) return -255;
    uint32_t parent = nk2_read_le32(frame);
    for (unsigned step=0; step<3; ++step) {
        if (nk2_finish_aot(s)) return -256;
        if (r[15]==0x11e3e4 && r[0]==1 && c->head==parent) {
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pc=11e3e4 app_init=1 sjlj=balanced");
#ifdef NK2_GRAPHICS_OPTIONS
            c->options.scratch=nk3_alloc(c->runtime,GRAPHICS_LABEL_BYTES);
            if (!c->options.scratch) return -258;
            graphics_context=c;
#endif
#ifdef NK2_INTERACTIVE
            frame_services=c;
#endif
            int result=run_first_frames(c);
#ifdef NK2_INTERACTIVE
            frame_services=NULL;
#endif
#ifdef NK2_GRAPHICS_OPTIONS
            graphics_context=NULL;
            nk3_free(c->runtime,c->options.scratch);
#endif
            return result;
        }
        if (r[15]!=0x195154 || !service(c,"__Unwind_SjLj_Unregister",r)) return -257;
        r[15]=r[14];
    }
    return -258;
}

static int complete_application_init(Context *c) {
    static const uint32_t bindings[][2] = {
#include "boot_cells.inc"
    };
    ApplicationState *s = c->state;
    uint32_t *r = s->r;
    if (r[15]!=0x45c0) return -250;
    const uint8_t *slot = span(c,r[13]+20,4,false);
    if (!slot) return -250;
    uint32_t application = nk2_read_le32(slot);
    bool core_registered = false;
    memcpy(s->bytes+boot_ram-65536,s->bytes+config_ram-65536,65536+80);
    memset(s->bytes+config_ram-65536,0,65536+80);
    c->runtime->memory.size = boot_ram-65536;
    for (size_t i=0; !nk2_cold_inputs && i<sizeof bindings/sizeof *bindings; ++i)
        nk3_put_word(s->bytes+0x5000+(bindings[i][0]-0x1c7000),bindings[i][1]);
    for (unsigned step=0; step<400000; ++step) {
        int rc = (s->cpsr & 32) ? nk2_thumb_aot(s) : nk2_boot_aot(s);
        if (rc) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","boot rc=%d pc=%x lr=%x fault=%x addr=%x",
                                rc,r[15],r[14],nk2_boot_fault[0],nk2_boot_fault[1]);
            return -251;
        }
        if (r[15]==0x37774 && r[14]==0x394b0) {
            const uint8_t *core = span(c,r[4],28,false);
            const uint8_t *process = span(c,r[0],4,false);
            const uint8_t *list = core ? span(c,nk2_read_le32(core+16),24,false) : NULL;
            if (!core || !process || !list || r[5] || nk2_read_le32(core+8)!=6 ||
                nk2_read_le32(core+24)!=r[1] || nk2_read_le32(list)!=r[0] ||
                nk2_read_le32(process)!=0x1c9760 || c->uploads!=(c->locale_menu_font?10u:9u) || c->mutex_locked) return -252;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pc=37774 core_processes=6 font_textures=%u",c->uploads);
            core_registered = true;
        }
        if (r[15]==0x498c && core_registered) return return_from_init(c,application);
        if (r[15]==0x4990) return -259;
        const char *name=boot_import(r[15]);
        if (!name) continue;
        bool ok = !strncmp(name,"_gl",3) ? graphics(c,name,r) : service(c,name,r);
        if (!ok) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","boot import=%s lr=%x a=%x b=%x c=%x",
                                name,r[14],r[0],r[1],r[2]);
            return -253;
        }
        r[15]=r[14]&~1u;
        s->cpsr=(s->cpsr&~32u)|((r[14]&1)<<5);
    }
    return -254;
}

int nk2_construct_context(ApplicationState *s, Nk3Runtime *rt, Nk2Display *surface, int executable, const char *directory, const char *catalog,
                          uint32_t head, int archive) {
    static const uint32_t bindings[][2] = {
#include "context_cells.inc"
    };
    if (s->r[15] != 0x44bc || !head) return -210;
    uint32_t display = s->r[0];
    Context c = {.state=s,.runtime=rt,.display=surface,.head=head,.guest_mutex=PTHREAD_MUTEX_INITIALIZER,
                 .directory=open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW),
                 .catalog=catalog,.texture_profile=nk2_texture_profile(surface),
#if defined(NK2_RASTER_3) && defined(NK2_FAULT_TRACE)
                 .capture_sprite_uploads=nk2_fault_trace_option(surface,"spriteUploadEvidence"),
#endif
                 .wide={.extent=nk2_drawable_height(surface)}};
    if (c.directory < 0) return -211;
    c.archive=dup(archive);
    if (c.archive < 0) { close(c.directory); return -211; }
    memset(c.files,0xff,sizeof c.files);
#ifdef NK2_INTERACTIVE
    c.texture_uploader=nk2_pvrtc_uploader_create();
#endif
    pthread_mutex_lock(&context_lock);
    int result = -212;
    for (size_t off=0; off<sizeof nk2_context_text;) {
        ssize_t n = pread(executable,nk2_context_text+off,sizeof nk2_context_text-off,off);
        if (n < 0 && errno==EINTR) continue;
        if (n <= 0) goto finish;
        off += (size_t)n;
    }
    for (size_t i=0; !nk2_cold_inputs && i<sizeof bindings/sizeof *bindings; ++i)
        nk3_put_word(s->bytes+0x5000+(bindings[i][0]-0x1c7000), bindings[i][1]);
    if (!nk2_cold_inputs) {
        memcpy(s->bytes+0x13780,s->bytes+0x4780,4);
        memcpy(s->bytes+0x1040,"/docs/",7);
    }
    result = -213;
    for (unsigned i=0; i<5000; ++i) {
        int rc = nk2_context_aot(s);
        if (rc) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","context rc=%d entry=%x fault=%x addr=%x",
                                rc,s->r[15],nk2_context_fault[0],nk2_context_fault[1]);
            break;
        }
        if (s->r[15]==0x4530) {
            uint8_t *ctx = span(&c,s->r[0],524,false);
            uint8_t *slot = span(&c,s->r[13]+20,4,false);
            uint8_t *app = slot ? span(&c,nk2_read_le32(slot),60,false) : NULL;
            if (!ctx || !app || nk2_read_le32(app+12)!=s->r[0] || nk2_read_le32(ctx+12)!=display ||
                c.head!=head || nk2_read_le32(ctx+516) || nk2_read_le32(ctx+520)) break;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pc=4530 context=524 display=linked sjlj=balanced");
            memcpy(s->bytes+config_ram,s->bytes+ram_size,64);
            memset(s->bytes+ram_size,0,64);
            memcpy(s->bytes+config_ram-4096,s->bytes+0x2000,4096);
            c.runtime->memory.size = config_ram-65536;
            result = init_engine(&c,head);
            if (!result) result = load_config(&c,head);
            if (!result) result = init_frontend(&c,head);
            if (!result) result = complete_application_init(&c);
            break;
        }
        const char *name = import_name(s->r[15]);
        if (!name) continue;
        if (!service(&c,name,s->r)) {
            __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","context import=%s lr=%x r0=%x",name,s->r[14],s->r[0]);
            break;
        }
        s->r[15] = s->r[14];
    }
finish:
    nk2_index_trial_destroy(c.index_trial);
#ifdef NK2_INTERACTIVE
    Nk2PvrtcStats stats;
    if (c.texture_profile && nk2_pvrtc_uploader_stats(c.texture_uploader,&stats))
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pvrtc_cache_hits=%llu decodes=%llu reused_rgba_bytes=%llu evictions=%llu retained=%zu entries=%u",
                            (unsigned long long)stats.cache_hits,(unsigned long long)stats.software_decodes,
                            (unsigned long long)stats.reused_rgba_bytes,(unsigned long long)stats.evictions,
                            stats.retained_bytes,stats.retained_entries);
    nk2_pvrtc_uploader_destroy(c.texture_uploader);
#ifdef NK2_FAULT_TRACE
    destroy_tunnel_scan(c.tunnel_scan);
    free(c.crate_scan);
    if (c.crate_marker) glDeleteTextures(1,&c.crate_marker);
#endif
#ifdef NK2_TUNNEL_WITNESS
    free(c.tunnel_witness);
#endif
#endif
    for (size_t i=0;i<sizeof c.index_samples/sizeof *c.index_samples;++i) free(c.index_samples[i].copy);
#ifdef NK2_INTERACTIVE
    if (c.pose_scratch) nk3_free(c.runtime,c.pose_scratch);
    if (c.crate_scratch) nk3_free(c.runtime,c.crate_scratch);
#endif
#ifdef NK2_PLAY_AUDIO
    if (c.loading_audio.stack) nk3_free(c.runtime,c.loading_audio.stack);
    free(c.wave);
    if (c.media_category) nk2_set_media_focus(c.display,false);
#endif
    if (c.mutex_locked) pthread_mutex_unlock(&c.guest_mutex);
    pthread_mutex_destroy(&c.guest_mutex);
    for (unsigned i=0; i<16; ++i) if (c.files[i]>=0) close(c.files[i]);
    if (c.archive>=0) close(c.archive);
    close(c.directory);
    pthread_mutex_unlock(&context_lock);
    return result;
}
