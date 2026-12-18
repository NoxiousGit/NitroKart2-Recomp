int nk2_audio_aot(ApplicationState *);
enum { audio_stack_size=65536 };

static void observe_sound_asset(Context *c,uint32_t channel) {
    unsigned phase=c->race_audio;
    unsigned count=c->audio_asset_count[phase];
    if (count>=64) return;
    const uint8_t *fields=span(c,channel,0x40,true);
    if (!fields || fields[0x34]!=16 || !fields[0x35] || nk2_read_le32(fields+0x3c)<128) return;
    const uint8_t *pcm=span(c,nk2_read_le32(fields+4),256,true);
    if (!pcm) return;
    uint64_t id=UINT64_C(14695981039346656037);
    for (unsigned i=0;i<256;i++) id=(id^pcm[i])*UINT64_C(1099511628211);
    for (unsigned i=0;i<count;i++) if (c->audio_assets[phase][i]==id) return;
    c->audio_assets[phase][count]=id;
    c->audio_asset_count[phase]=count+1;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","audio_asset=%016llx race=%u game_frame=%u",
                        (unsigned long long)id,phase,c->frame);
}

static bool audio_entry(uint32_t pc) {
    switch (pc) {
#include "audio_entries.inc"
        return true;
    default: return false;
    }
}

#ifdef NK2_CUP_RESULTS
int nk2_cup_results_aot(ApplicationState *);
#endif
#ifdef NK2_TOUCH_WHEEL
int nk2_wheel_aot(ApplicationState *);
#endif
#ifdef NK2_TOUCH_RADIO
int nk2_radio_aot(ApplicationState *);
#endif
#ifdef NK2_PAUSE_MENU
int nk2_pause_aot(ApplicationState *);
#endif
#ifdef NK2_UNLOCKS_MENU
int nk2_unlocks_aot(ApplicationState *);
#endif
#ifdef NK2_MISSION_MENU
int nk2_mission_aot(ApplicationState *);
#endif
#ifdef NK2_MISSION_SKILL
int nk2_skill_aot(ApplicationState *);
#endif
#ifdef NK2_MISSION_RESULTS
int nk2_mission_results_aot(ApplicationState *);
#endif
#ifdef NK2_TIME_ATTACK
int nk2_time_attack_aot(ApplicationState *);
#endif
#ifdef NK2_TIME_HUD
int nk2_time_hud_aot(ApplicationState *);
#endif
#ifdef NK2_HELP_MENU
int nk2_help_menu_aot(ApplicationState *);
#endif
#ifdef NK2_DEFAULT_RESULTS
int nk2_default_results_aot(ApplicationState *);
#endif
#ifdef NK2_ARCADE_RESULTS
int nk2_arcade_results_aot(ApplicationState *);
#endif
#ifdef NK2_MENU_REPAIRS
int nk2_about_menu_aot(ApplicationState *);
int nk2_records_menu_aot(ApplicationState *);
int nk2_skill_records_aot(ApplicationState *);
#endif
#ifdef NK2_ACTIVITY_LIFECYCLE
int nk2_activity_aot(ApplicationState *);
#endif

static int dispatch_audio_or_frame(ApplicationState *s) {
    if (s->cpsr&32) return nk2_play_thumb_aot(s);
    if (audio_entry(s->r[15])) return nk2_audio_aot(s);
#ifdef NK2_ACTIVITY_LIFECYCLE
    switch (s->r[15]) {
#include "activity_entries.inc"
        return nk2_activity_aot(s);
    }
#endif
#ifdef NK2_CUP_RESULTS
    switch (s->r[15]) {
#include "cup_results_dispatch.inc"
        return nk2_cup_results_aot(s);
#ifdef NK2_TOUCH_WHEEL
#include "wheel_dispatch.inc"
        return nk2_wheel_aot(s);
#endif
#ifdef NK2_TOUCH_RADIO
#include "radio_dispatch.inc"
        return nk2_radio_aot(s);
#endif
#ifdef NK2_PAUSE_MENU
#include "pause_dispatch.inc"
        return nk2_pause_aot(s);
#endif
#ifdef NK2_UNLOCKS_MENU
#include "unlocks_dispatch.inc"
        return nk2_unlocks_aot(s);
#endif
#ifdef NK2_MISSION_MENU
#include "mission_dispatch.inc"
        return nk2_mission_aot(s);
#endif
#ifdef NK2_MISSION_SKILL
#include "skill_dispatch.inc"
        return nk2_skill_aot(s);
#endif
#ifdef NK2_MISSION_RESULTS
#include "mission_results_dispatch.inc"
        return nk2_mission_results_aot(s);
#endif
#ifdef NK2_TIME_ATTACK
#include "time_attack_dispatch.inc"
        return nk2_time_attack_aot(s);
#endif
#ifdef NK2_TIME_HUD
#include "time_hud_dispatch.inc"
        return nk2_time_hud_aot(s);
#endif
#ifdef NK2_HELP_MENU
#include "help_menu_dispatch.inc"
        return nk2_help_menu_aot(s);
#endif
#ifdef NK2_DEFAULT_RESULTS
#include "default_results_dispatch.inc"
        return nk2_default_results_aot(s);
#endif
#ifdef NK2_ARCADE_RESULTS
#include "arcade_results_dispatch.inc"
        return nk2_arcade_results_aot(s);
#endif
#ifdef NK2_MENU_REPAIRS
#include "about_menu_dispatch.inc"
        return nk2_about_menu_aot(s);
#include "records_menu_dispatch.inc"
        return nk2_records_menu_aot(s);
#include "skill_records_dispatch.inc"
        return nk2_skill_records_aot(s);
#endif
    }
#endif
    return nk2_frame_aot(s);
}

static Nk2Status invoke_audio_callback(void *opaque, uint32_t entry, Nk2GuestCall *call) {
    Context *c=opaque;
    ApplicationState *s=c->state;
    const uint32_t ret=0x3000a004;
    uint32_t saved_regs[16], flags=s->cpsr, head=c->head;
    bool locked=c->mutex_locked;
    uint8_t saved_vfp[80];
    uint8_t *vfp=s->bytes+nk2_play_memory_size;
    memcpy(saved_regs,s->r,sizeof saved_regs);
    memcpy(saved_vfp,vfp,sizeof saved_vfp);
    memcpy(s->r,call->r,sizeof call->r);
    uint32_t callback_sp=c->loading_audio.in_callback ? c->loading_audio.stack+audio_stack_size : saved_regs[13];
    s->r[13]=callback_sp;
    s->r[14]=ret;
    s->r[15]=entry&~1u;
    s->cpsr=(flags&~32u)|((entry&1u)<<5);
    Nk2Status status=NK2_UNSUPPORTED;
    for (unsigned i=0;i<100000;i++) {
        if (dispatch_audio_or_frame(s)) break;
        if (c->diagnostics && s->r[14]==0x119790 && (s->r[15]==0x1191e4 || s->r[15]==0x11b4b0)) {
            // PAudioChannelList::Mix calls vtable slot +8 for each audible channel.
            unsigned music=s->r[15]==0x11b4b0;
            unsigned mask=1u<<(music+2u*c->race_audio);
            if (!music) observe_sound_asset(c,s->r[0]);
            if (!(c->audio_mix_seen&mask)) {
                c->audio_mix_seen|=mask;
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                    "audio_mixer=%s pc=%x channel=%x frames=%u race=%d game_frame=%u",
                    music?"PMusicModulePlayer":"PAudioSound",s->r[15],s->r[0],s->r[2],c->race_audio,c->frame);
            }
        }
        if (s->r[15]==ret) {
            if (s->r[13]==callback_sp && c->head==head && c->mutex_locked==locked) status=NK2_OK;
            break;
        }
        const char *import=frame_import(s->r[15]);
        if (import) {
            if (!service(c,import,s->r)) break;
            s->r[15]=s->r[14]&~1u;
            s->cpsr=(s->cpsr&~32u)|((s->r[14]&1u)<<5);
        }
    }
    if (status!=NK2_OK) {
        __android_log_print(ANDROID_LOG_ERROR,"NK2Manager","audio_callback=%x pc=%x lr=%x frame=%u",
                            entry,s->r[15],s->r[14],c->frame);
    } else if (entry==c->runtime->queue.callback) {
        ++c->queue_callbacks;
        unsigned in_generation=c->queue_callbacks-c->callbacks_at_start;
        if (in_generation==1 || in_generation==12 || (c->diagnostics && c->queue_callbacks%120==0)) {
            AAudioStream *stream=c->runtime->queue.pcm.stream;
            int64_t frame_pos=-1,time_ns=-1;
            if (AAudioStream_getTimestamp(stream,CLOCK_MONOTONIC,&frame_pos,&time_ns)!=AAUDIO_OK)
                frame_pos=time_ns=-1;
            int64_t written=AAudioStream_getFramesWritten(stream);
            int32_t sample_rate=AAudioStream_getSampleRate(stream);
            int64_t horizon_us=-1;
            if (time_ns>=0 && written>=frame_pos && sample_rate>0)
                horizon_us=(time_ns-monotonic_ns()+(written-frame_pos)*INT64_C(1000000000)/sample_rate)/1000;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "audio_callbacks=%u played=%lld written=%lld xruns=%d game_frame=%u buffer=%d capacity=%d pos=%lld pos_ns=%lld output_horizon_us=%lld generation=%u",
                c->queue_callbacks,
                (long long)AAudioStream_getFramesRead(stream),(long long)written,
                AAudioStream_getXRunCount(stream),c->frame,AAudioStream_getBufferSizeInFrames(stream),
                AAudioStream_getBufferCapacityInFrames(stream),(long long)frame_pos,(long long)time_ns,
                (long long)horizon_us,c->audio_generation);
        }
    }
    memcpy(s->r,saved_regs,sizeof saved_regs);
    s->cpsr=flags;
    memcpy(vfp,saved_vfp,sizeof saved_vfp);
    return status;
}

static bool pump_output_queue(Context *c) {
    if (!c->runtime->queue.playing) return true;
    for (unsigned i=0;i<=NK3_QUEUE_BUFFERS;i++) {
        uint32_t before=c->queue_callbacks;
        if (nk3_pump_audio(c->runtime)!=NK2_OK) return false;
        if (before==c->queue_callbacks) break;
    }
    return true;
}

static bool pump_game_audio(Context *c) {
    if (c->audio_timer_active) {
        double now;
        if (!cf_seconds(&now)) return false;
        if (now>=c->audio_fire) {
            if (c->audio_interval>0) c->audio_fire=now+c->audio_interval;
            else c->audio_timer_active=false;
            Nk2GuestCall call={{c->audio_timer,c->timer_user,0,0},0};
            if (invoke_audio_callback(c,c->timer_callback,&call)!=NK2_OK) return false;
        }
    }
    return pump_output_queue(c);
}

static bool begin_loading_audio(Context *c,uint32_t menu) {
    Nk3Queue *q=&c->runtime->queue;
    // Read two coarse counters on the control run as well, independent of frame instrumentation.
    if (!q->playing) return true;
    if (c->loading_audio.trial && !c->loading_audio.stack) {
        c->loading_audio.stack=nk3_alloc(c->runtime,audio_stack_size);
        uint8_t *base=span(c,c->loading_audio.stack,4,false);
        if (!c->loading_audio.stack || !base) return false;
        nk3_put_word(base,0xa0d10a0d);
    }
    c->loading_audio.observed=true;
    c->loading_audio.menu=menu;
    c->loading_audio.first_present=c->presentations+1;
    c->loading_audio.generation=c->audio_generation;
    c->loading_audio.xruns=AAudioStream_getXRunCount(q->pcm.stream);
    c->loading_audio.extra_callbacks=0;
    c->loading_audio.copies=0;
    c->loading_audio.max_gap=0;
    c->loading_audio.last_pump=monotonic_ns();
    return true;
}

static bool service_loading_audio(Context *c,const char *completed_import) {
    Nk3Queue *q=&c->runtime->queue;
    if (c->mutex_locked || q->pumping || !q->playing || c->audio_generation!=c->loading_audio.generation) return true;
    // The loader spends most of its time copying resource data and uploading compressed textures.
    if (!strcmp(completed_import,"_memcpy")) {
        if ((++c->loading_audio.copies & 63)!=0) return true;
    } else if (strcmp(completed_import,"_read") && strcmp(completed_import,"_glCompressedTexImage2D") &&
               strcmp(completed_import,"_glTexImage2D") && strcmp(completed_import,"_glBindTexture")) {
        return true;
    }
    int64_t now=monotonic_ns(), gap=now-c->loading_audio.last_pump;
    if (gap<20000000) return true;
    if (gap>c->loading_audio.max_gap) c->loading_audio.max_gap=gap;
    c->loading_audio.last_pump=now;
    uint32_t before=c->queue_callbacks;
    // The acquire/refill callbacks execute on their own guest stack. Their private
    // dispatch loop cannot enter this outer frame-loop hook or fire a CF timer.
    c->loading_audio.in_callback=true;
    bool ok=pump_output_queue(c);
    c->loading_audio.in_callback=false;
    c->loading_audio.extra_callbacks+=c->queue_callbacks-before;
    const uint8_t *guard=span(c,c->loading_audio.stack,4,false);
    return ok && guard && nk2_read_le32(guard)==0xa0d10a0d;
}

static void finish_loading_audio(Context *c) {
    if (!c->loading_audio.observed) return;
    c->loading_audio.observed=false;
    Nk3Queue *q=&c->runtime->queue;
    int xruns=q->playing && c->audio_generation==c->loading_audio.generation ? AAudioStream_getXRunCount(q->pcm.stream) : -1;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                        "audio_loading_trial=%d extra_callbacks=%u xruns_begin=%d xruns_end=%d max_service_gap_ms=%lld frame=%u menu=%u",
                        c->loading_audio.trial,c->loading_audio.extra_callbacks,c->loading_audio.xruns,xruns,
                        (long long)(c->loading_audio.max_gap/1000000),c->frame,c->loading_audio.menu);
}
