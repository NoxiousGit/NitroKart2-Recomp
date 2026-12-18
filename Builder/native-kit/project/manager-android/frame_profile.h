#ifndef NK2_FRAME_PROFILE_H
#define NK2_FRAME_PROFILE_H

#include <android/log.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { NK2_PROFILE_SLOTS = 512, NK2_PROFILE_TOP = 6 };

typedef struct {
    uint32_t key, count;
    int64_t gles_ns;
    const char *name;
} FrameExit;

typedef struct {
    FrameExit slots[NK2_PROFILE_SLOTS];
    unsigned imports, internal, interworking, dropped;
} FrameExits;

#ifdef NK2_INTERACTIVE
enum RacePhase { RACE_AOT, RACE_GLES, RACE_PRESENT, RACE_AUDIO, RACE_HOST, RACE_PHASE_COUNT };
typedef struct {
    int64_t ns[RACE_PHASE_COUNT], cpu_ns;
    unsigned entries, gl_calls, steps, multi_step;
} RacePhases;

static void add_race_phases(RacePhases *total, const RacePhases *callback, unsigned steps, int64_t cpu) {
    for (unsigned i=0;i<RACE_PHASE_COUNT;++i) total->ns[i]+=callback->ns[i];
    total->cpu_ns+=cpu;
    total->entries+=callback->entries;
    total->gl_calls+=callback->gl_calls;
    total->steps+=steps;
    total->multi_step+=steps>1;
}
#endif

static FrameExit *record_frame_exit(FrameExits *exits, uint32_t pc, bool thumb, bool switched, const char *name) {
    uint32_t key = pc | (uint32_t)thumb;
    if (name) ++exits->imports;
    else ++exits->internal;
    if (switched) ++exits->interworking;
    uint32_t index = (key * UINT32_C(2654435761)) >> 23;
    for (unsigned i=0; i<NK2_PROFILE_SLOTS; ++i) {
        FrameExit *slot = &exits->slots[index];
        if (!slot->count || slot->key == key) {
            slot->key = key;
            slot->name = name;
            ++slot->count;
            return slot;
        }
        index = (index+1) % NK2_PROFILE_SLOTS;
    }
    ++exits->dropped;
    return NULL;
}

static void log_exit_ranking(const FrameExits *exits, unsigned frame, unsigned ranking) {
    const FrameExit *top[NK2_PROFILE_TOP] = {0};
    int64_t scores[NK2_PROFILE_TOP] = {0};
    for (unsigned i=0; i<NK2_PROFILE_SLOTS; ++i) {
        const FrameExit *slot = &exits->slots[i];
        if (!slot->count || (ranking==0 && !slot->name) || (ranking==1 && slot->name)) continue;
        int64_t score = ranking==2 ? slot->gles_ns : slot->count;
        for (unsigned j=0; j<NK2_PROFILE_TOP && score>0; ++j) {
            if (score <= scores[j]) continue;
            const FrameExit *other = top[j];
            int64_t previous = scores[j];
            top[j]=slot;
            scores[j]=score;
            slot=other;
            score=previous;
        }
    }
    char rows[768];
    size_t used=0;
    rows[0]=0;
    for (unsigned i=0; i<NK2_PROFILE_TOP && top[i]; ++i) {
        const FrameExit *slot=top[i];
        int written=snprintf(rows+used,sizeof rows-used," %x/%s/%u/%lld",slot->key,
                             slot->name ? slot->name : "guest",slot->count,(long long)(slot->gles_ns/1000));
        if (written<0 || (size_t)written>=sizeof rows-used) break;
        used+=(size_t)written;
    }
    if (used) __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "profile_frame=%u ranking=%s pc_name_calls_gles_us=%s",frame,
        ranking==0 ? "imports" : ranking==1 ? "guest" : "gles_time",rows);
}

static void report_frame_exits(FrameExits *exits, unsigned frame) {
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "profile_frame=%u import_exits=%u guest_exits=%u mode_changes=%u overflow=%u",
        frame,exits->imports,exits->internal,exits->interworking,exits->dropped);
    for (unsigned i=0; i<3; ++i) log_exit_ranking(exits,frame,i);
    memset(exits,0,sizeof *exits);
}
#endif
