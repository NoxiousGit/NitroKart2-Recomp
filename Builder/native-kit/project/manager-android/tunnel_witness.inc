#ifdef NK2_TUNNEL_WITNESS
enum { tunnel_history=768, tunnel_draw_limit=128 };
enum { tunnel_depth_write=1, tunnel_depth_test=2, tunnel_cull=4, tunnel_blend=8, tunnel_alpha=16,
       tunnel_offset=32, tunnel_scissor=64, tunnel_texture=128 };

typedef struct {
    uint32_t caller, mode, count, indices, index_type, vertex, uv, texture[2], flags;
    uint32_t depth, cull, winding, blend_src, blend_dst, alpha_func, alpha_ref;
    int32_t offset_factor, offset_units;
} Nk2TunnelDraw;

typedef struct {
    uint32_t frame, presentation, tick, fraction, fraction_valid;
    int32_t camera[9], world_sector, render_sector;
    uint32_t sectors, visited, clear_mask, draw_count, overflow;
    Nk2TunnelDraw draws[tunnel_draw_limit];
} Nk2TunnelFrame;

typedef struct Nk2TunnelWitness {
    uint32_t header[7]; // Magic, capacity, record size, draw size, count, first slot, trigger frame.
    Nk2TunnelFrame frames[tunnel_history];
    Nk2TunnelDraw gl;
    unsigned unit, texture_enabled, count, next;
    bool collecting, requested;
} Nk2TunnelWitness;

_Static_assert(sizeof(Nk2TunnelDraw)==76 && offsetof(Nk2TunnelWitness,frames)==28,"NKW2 wire layout");

static atomic_bool tunnel_capture_requested;

JNIEXPORT void JNICALL Java_org_nitrokart2_manager_ManagerActivity_requestTunnelCapture(JNIEnv *env,jclass activity) {
    (void)env;
    (void)activity;
    atomic_store_explicit(&tunnel_capture_requested,true,memory_order_relaxed);
}

static void tunnel_arm(Context *c) {
    Nk2TunnelWitness *trace=c->tunnel_witness=calloc(1,sizeof *trace);
    if (!trace) {
        __android_log_print(ANDROID_LOG_WARN,"NK2Manager","tunnel_ring allocation_failed");
        return;
    }
    // Commit the ring's pages during startup, before the first measured lap.
    long page_size=sysconf(_SC_PAGESIZE);
    if (page_size>0) {
        volatile uint8_t *memory=(volatile uint8_t *)trace->frames;
        for (size_t offset=0;offset<sizeof trace->frames;offset+=(size_t)page_size) memory[offset]=0;
        memory[sizeof trace->frames-1]=0;
    }
    trace->gl=(Nk2TunnelDraw){.flags=tunnel_depth_write,.depth=GL_LESS,.cull=GL_BACK,
        .winding=GL_CCW,.blend_src=GL_ONE,.blend_dst=GL_ZERO,.alpha_func=GL_ALWAYS};
    atomic_store_explicit(&tunnel_capture_requested,false,memory_order_relaxed);
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","tunnel_ring_armed=%u",c->tunnel_witness_id);
}

static void tunnel_cap(Context *c,GLenum cap,bool enabled) {
    Nk2TunnelWitness *trace=c->tunnel_witness;
    if (!trace) return;
    unsigned flag;
    switch (cap) {
    case GL_DEPTH_TEST: flag=tunnel_depth_test; break;
    case GL_CULL_FACE: flag=tunnel_cull; break;
    case GL_BLEND: flag=tunnel_blend; break;
    case GL_ALPHA_TEST: flag=tunnel_alpha; break;
    case GL_POLYGON_OFFSET_FILL: flag=tunnel_offset; break;
    case GL_SCISSOR_TEST: flag=tunnel_scissor; break;
    case GL_TEXTURE_2D:
        flag=1u<<trace->unit;
        trace->texture_enabled=(trace->texture_enabled&~flag)|(enabled ? flag : 0);
        return;
    default: return;
    }
    trace->gl.flags=(trace->gl.flags&~flag)|(enabled ? flag : 0);
}

static void tunnel_bind(Context *c,GLenum target,GLuint texture) {
    Nk2TunnelWitness *trace=c->tunnel_witness;
    if (trace && target==GL_TEXTURE_2D && trace->unit<2) trace->gl.texture[trace->unit]=texture;
}

static void tunnel_delete(Context *c,GLuint texture) {
    Nk2TunnelWitness *trace=c->tunnel_witness;
    if (trace)
        for (unsigned i=0;i<2;++i)
            if (trace->gl.texture[i]==texture) trace->gl.texture[i]=0;
}

static void tunnel_draw(Context *c,const uint32_t *r,const uint8_t *indices) {
    Nk2TunnelWitness *trace=c->tunnel_witness;
    if (!trace || !trace->collecting) return;
    Nk2TunnelFrame *frame=&trace->frames[trace->next];
    if (frame->draw_count==tunnel_draw_limit) { ++frame->overflow; return; }
    Nk2TunnelDraw *draw=&frame->draws[frame->draw_count++];
    *draw=trace->gl;
    draw->caller=r[14];
    draw->mode=r[0];
    draw->count=indices ? r[1] : r[2];
    draw->indices=indices ? r[3] : r[1];
    draw->index_type=indices ? r[2] : 0;
    draw->vertex=c->arrays[0].ptr;
    draw->uv=c->arrays[2].enabled ? c->arrays[2].ptr : 0;
    draw->flags|=(trace->texture_enabled&3)*tunnel_texture;
}

static void tunnel_clear(Context *c,GLbitfield mask) {
    Nk2TunnelWitness *trace=c->tunnel_witness;
    if (trace && trace->collecting) trace->frames[trace->next].clear_mask|=mask;
}

static void tunnel_snapshot(Context *c) {
    Nk2TunnelWitness *trace=c->tunnel_witness;
    if (!trace) return;
    if (atomic_exchange_explicit(&tunnel_capture_requested,false,memory_order_relaxed) && trace->count) {
        trace->requested=true;
        trace->collecting=false;
        return;
    }
    if (trace->requested || !c->race_started_at || c->loaded_track!=0x1d9685a8) {
        trace->collecting=false;
        return;
    }
    const uint8_t *engine=span(c,c->tunnel_engine,0x94,true);
    const uint8_t *world=engine && nk2_read_le32(engine)==0x1c8720 ?
        span(c,nk2_read_le32(engine+0x28),0xe0,true) : NULL;
    bool was_collecting=trace->collecting;
    if (was_collecting && world) {
        Nk2TunnelFrame *frame=&trace->frames[trace->next];
        frame->frame=c->frame;
        frame->presentation=c->presentations+1;
        frame->tick=nk2_read_le32(engine+0x90);
        frame->fraction=c->mask_fraction;
        frame->fraction_valid=c->mask_clock && c->mask_tick==frame->tick;
        for (unsigned i=0;i<9;++i) frame->camera[i]=(int32_t)nk2_read_le32(world+0xb8+i*4);
        frame->world_sector=(int32_t)nk2_read_le32(world+0xdc);
        frame->render_sector=-1;
        frame->sectors=frame->visited=0;
        const uint8_t *scene=span(c,nk2_read_le32(world+0x84),0x1610,true);
        if (scene) {
            frame->render_sector=(int32_t)nk2_read_le32(scene+0x19c);
            // Scene::Render addresses the cell fields through scene+0x1000.
            frame->sectors=nk2_read_le32(scene+0x160c);
            unsigned n=frame->sectors<32 ? frame->sectors : 32;
            const uint8_t *visited=n ? span(c,nk2_read_le32(scene+0x1608),n,true) : NULL;
            for (unsigned i=0;visited && i<n;++i) if (visited[i]) frame->visited|=1u<<i;
        }
        trace->next=(trace->next+1)%tunnel_history;
        if (trace->count<tunnel_history) ++trace->count;
    }
    trace->collecting=false;
    if (world) {
        int32_t x=(int32_t)nk2_read_le32(world+0xb8),z=(int32_t)nk2_read_le32(world+0xc0);
        trace->collecting=x>=180*65536 && x<=480*65536 && z>=-345*65536 && z<=-65*65536;
    }
    if (trace->collecting) {
        Nk2TunnelFrame *frame=&trace->frames[trace->next];
        frame->clear_mask=frame->draw_count=frame->overflow=0;
    }
    if (was_collecting!=trace->collecting)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","tunnel_ring_window=%u frame=%u retained=%u",
            trace->collecting,c->frame,trace->count);
}

static void tunnel_flush(Context *c) {
    Nk2TunnelWitness *trace=c->tunnel_witness;
    if (!trace || !trace->requested) return;
    uint32_t header[]={0x32574b4e,tunnel_history,sizeof(Nk2TunnelFrame),sizeof(Nk2TunnelDraw),
        trace->count,(trace->next+tunnel_history-trace->count)%tunnel_history,c->frame};
    memcpy(trace->header,header,sizeof header);
    size_t length=sizeof trace->header+
        (trace->count==tunnel_history ? tunnel_history : trace->next)*sizeof *trace->frames;
    if (nk2_save_fault_draw(c->display,trace,length,c->frame,c->tunnel_witness_id+19000))
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","tunnel_ring_saved=%u frame=%u records=%u",
                            c->tunnel_witness_id,c->frame,trace->count);
    else __android_log_print(ANDROID_LOG_WARN,"NK2Manager","tunnel_ring_write_failed frame=%u",c->frame);
    trace->requested=false;
    trace->count=trace->next=0;
}
#endif
