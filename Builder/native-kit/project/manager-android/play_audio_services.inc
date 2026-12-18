/* Core Foundation run-loop timer and AudioQueue imports used by the original WaveOut player. */
static bool cf_seconds(double *out) {
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME,&now)) return false;
    *out=(double)now.tv_sec-978307200.0+(double)now.tv_nsec/1000000000.0;
    return true;
}

static void capture_mixer_pcm(Context *c, const uint8_t *pcm, unsigned bytes) {
    enum { header_size=44, limit=44100*4*2 };
    if (!c->wave_bytes) {
        unsigned i=0;
        while (i<bytes && !pcm[i]) ++i;
        if (i==bytes) return;
        c->wave_start=c->frame;
        if (!c->wave) c->wave=malloc(header_size+limit);
        if (!c->wave) { c->wave_done=true; return; }
    }
    unsigned count=bytes<limit-c->wave_bytes ? bytes : limit-c->wave_bytes;
    memcpy(c->wave+header_size+c->wave_bytes,pcm,count);
    c->wave_bytes+=count;
    if (c->wave_bytes<limit) return;
    // The 1.0.5 frontend accepts only the witnessed 44.1 kHz stereo PCM16 queue.
    uint8_t *h=c->wave;
    memcpy(h,"RIFF",4); nk3_put_word(h+4,limit+36); memcpy(h+8,"WAVEfmt ",8);
    nk3_put_word(h+16,16); nk3_put_word(h+20,1u|(2u<<16)); nk3_put_word(h+24,44100);
    nk3_put_word(h+28,44100*4); nk3_put_word(h+32,4u|(16u<<16)); memcpy(h+36,"data",4);
    nk3_put_word(h+40,limit);
    bool ok=nk2_save_audio(c->display,h,header_size+limit,c->race_audio);
    __android_log_print(ok?ANDROID_LOG_INFO:ANDROID_LOG_WARN,"NK2Manager",
        "audio_wav=%s saved=%d first_frame=%u last_frame=%u pcm_frames=%u",
        c->race_audio?"race":"menu",ok,c->wave_start,c->frame,limit/4);
    c->wave_done=true;
}

static bool play_audio_service(Context *c, const char *name, uint32_t *r) {
    if (!strcmp(name,"_CFAbsoluteTimeGetCurrent")) {
        double now;
        if (!cf_seconds(&now)) return false;
        memcpy(r,&now,sizeof now);
        return true;
    }
    if (!strcmp(name,"_CFRunLoopGetCurrent")) {
        if (!c->audio_loop) c->audio_loop=nk3_alloc(c->runtime,8);
        r[0]=c->audio_loop;
        return r[0]!=0;
    }
    if (!strcmp(name,"_CFRunLoopTimerCreate")) {
        // iOS ARMv6 passes the first double in r1/r2 and splits the next across r3/SP.
        const uint8_t *stack=span(c,r[13],20,true);
        if (r[0] || c->audio_timer || !stack || nk2_read_le32(stack+4) || nk2_read_le32(stack+8)) return false;
        uint32_t callback=nk2_read_le32(stack+12);
        const uint8_t *ctx=span(c,nk2_read_le32(stack+16),20,true);
        if (!ctx || nk2_read_le32(ctx) || nk2_read_le32(ctx+4)!=c->session_user ||
            nk2_read_le32(ctx+8) || nk2_read_le32(ctx+12) || nk2_read_le32(ctx+16) || callback!=0x12d418)
            return false;
        uint32_t tail[]={r[3],nk2_read_le32(stack)};
        double fire, interval;
        memcpy(&fire,r+1,sizeof fire);
        memcpy(&interval,tail,sizeof interval);
        if (!isfinite(fire) || !isfinite(interval) || interval<0) return false;
        c->timer_callback=callback;
        c->timer_user=nk2_read_le32(ctx+4);
        c->audio_fire=fire;
        c->audio_interval=interval;
        r[0]=c->audio_timer=nk3_alloc(c->runtime,8);
        return r[0]!=0;
    }
    if (!strcmp(name,"_CFRunLoopAddTimer")) {
        if (!c->audio_loop || !c->audio_timer || r[0]!=c->audio_loop ||
            r[1]!=c->audio_timer || r[2]!=c->runtime->common_modes) return false;
        c->audio_timer_active=true;
        return true;
    }
    if (!strcmp(name,"_CFRunLoopTimerInvalidate")) {
        if (!c->audio_timer || r[0]!=c->audio_timer || !nk3_free(c->runtime,c->audio_timer)) return false;
        c->audio_timer_active=false;
        c->audio_timer=0;
        return true;
    }
    if (!strcmp(name,"_AudioSessionSetActive")) {
        if (!c->session_listener || r[0]>1) return false;
        if (!nk2_set_media_focus(c->display,c->media_category && r[0])) {
            r[0]=0x21696e74;
            return true;
        }
        c->session_active=r[0]!=0;
        r[0]=0;
        return true;
    }
    Nk3Service op;
    if (!strcmp(name,"_AudioQueueEnqueueBuffer")) op=NK3_QUEUE_ENQUEUE;
    else if (!strcmp(name,"_AudioQueueStart")) op=NK3_QUEUE_START;
    else if (!strcmp(name,"_AudioQueueStop")) op=NK3_QUEUE_STOP;
    else if (!strcmp(name,"_AudioQueueDispose")) op=NK3_QUEUE_DISPOSE;
    else return false;
    Nk2GuestCall call={{r[0],r[1],r[2],r[3]},r[13]};
    if (nk3_audio_call(c->runtime,&call,op)!=NK2_OK) return false;
    if (op==NK3_QUEUE_ENQUEUE) {
        ++c->enqueued;
        bool sample_signal=!c->first_signal && (c->enqueued<=16 || c->enqueued%40==0);
        bool capture=c->diagnostics && c->dialog && !c->wave_done;
        if (sample_signal || capture) {
            Nk2AudioBuffer b;
            Nk3Queue *q=&c->runtime->queue;
            if (nk2_read_waveout_buffer(&c->runtime->memory,r[1],&q->pcm.format,&b)!=NK2_OK) return false;
            const uint8_t *pcm=span(c,b.data,b.frames*q->pcm.format.bytes_per_frame,true);
            if (!pcm) return false;
            if (sample_signal) {
                for (unsigned i=0;i<b.frames*q->pcm.format.bytes_per_frame;i++)
                    if (pcm[i]) { c->first_signal=c->enqueued; break; }
                if (c->enqueued==1 || c->first_signal)
                    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                        "audio_enqueue=%u pcm_frames=%u bytes=%u signal=%d game_frame=%u",
                        c->enqueued,b.frames,b.size,c->first_signal!=0,c->frame);
            }
            if (capture && q->pcm.format.sample_rate==44100.0 && q->pcm.format.channels==2)
                capture_mixer_pcm(c,pcm,b.frames*q->pcm.format.bytes_per_frame);
        }
    } else {
        if (op==NK3_QUEUE_START) {
            ++c->audio_generation;
            c->callbacks_at_start=c->queue_callbacks;
            c->first_signal=0;
            c->enqueued=0;
        }
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","audio_service=%s game_frame=%u generation=%u",name,c->frame,c->audio_generation);
    }
    r[0]=call.r[0];
    return true;
}
