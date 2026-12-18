// Diagnostic-only readback of the lower scene before the presentation pass.
// Retain both neighbors of a single-frame hit without encoding PNGs in the scan.
enum { tunnel_columns=480, tunnel_rows=90, tunnel_frames=17, tunnel_neighbors=8 };

typedef struct {
    uint32_t frame, relative, distance, cyan;
    uint8_t rgba[tunnel_columns*tunnel_rows*4];
} Nk2TunnelSample;

typedef struct Nk2TunnelScan {
    unsigned lap, seen, peak, hit, saved;
    int first_distance, last_distance;
    Nk2TunnelSample samples[tunnel_frames];
} Nk2TunnelScan;

static void destroy_tunnel_scan(Nk2TunnelScan *scan) {
    free(scan);
}

static void scan_tunnel(Context *c) {
    if (!c->scan_id || !c->race_started_at || c->loaded_track!=0x1d9685a8 ||
        c->wide.extent<tunnel_columns || !c->scan_lap) return;
    bool in_window=c->scan_distance>=42*65536 && c->scan_distance<=51*65536;
    Nk2TunnelScan *scan=c->tunnel_scan;
    if (!scan) {
        if (!in_window) return;
        scan=c->tunnel_scan=calloc(1,sizeof *scan);
        if (!scan) {
            c->scan_id=0;
            __android_log_print(ANDROID_LOG_WARN,"NK2Manager","tunnel_scan allocation_failed");
            return;
        }
    }
    if (!in_window || scan->lap!=c->scan_lap) {
        if (scan->seen) __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "tunnel_scan lap=%u samples=%u peak=%u first_q16=%d last_q16=%d saved=%u",
            scan->lap,scan->seen,scan->peak,scan->first_distance,scan->last_distance,scan->saved);
        scan->lap=c->scan_lap;
        scan->seen=scan->peak=scan->hit=scan->saved=0;
        if (!in_window) return;
    }
    if (!scan->seen) scan->first_distance=c->scan_distance;
    scan->last_distance=c->scan_distance;
    unsigned slot=scan->seen%tunnel_frames;
    Nk2TunnelSample *sample=&scan->samples[slot];
    sample->frame=c->frame;
    sample->relative=c->frame-c->race_started_at;
    sample->distance=c->scan_distance;
    sample->cyan=0;
    glReadPixels(4,(c->wide.extent-tunnel_columns)/2,tunnel_rows,tunnel_columns,
        GL_RGBA,GL_UNSIGNED_BYTE,sample->rgba);
    for (unsigned pixel=0;pixel<tunnel_columns*tunnel_rows;++pixel)
        sample->cyan+=trace_blue(sample->rgba+pixel*4);
    if (sample->cyan>scan->peak) scan->peak=sample->cyan;
    ++scan->seen;

    // The screenshot has a broad cyan foreground. A normal water view can
    // also be cyan, so retain isolated jumps separately from persistent water.
    const unsigned large=tunnel_columns*tunnel_rows/3;
    const unsigned change=tunnel_columns*tunnel_rows/5;
    if (!scan->hit && scan->seen>tunnel_neighbors && scan->saved<4) {
        const Nk2TunnelSample *previous=&scan->samples[(slot+tunnel_frames-1)%tunnel_frames];
        if (sample->cyan>=large && sample->cyan>=previous->cyan+change) {
            scan->hit=scan->seen;
        }
    }
    if (!scan->hit || scan->seen<scan->hit+tunnel_neighbors) return;

    unsigned first=(slot+1)%tunnel_frames;
    uint32_t header[]={0x37384b4e,tunnel_columns,tunnel_rows,tunnel_frames,scan->lap,c->wide.extent};
    const Nk2TunnelSample *hit=&scan->samples[(first+tunnel_neighbors)%tunnel_frames];
    const Nk2TunnelSample *after=&scan->samples[(first+tunnel_neighbors+1)%tunnel_frames];
    scan->hit=0;
    if (hit->cyan<after->cyan+change) return;
    size_t length=sizeof header+sizeof scan->samples;
    uint8_t *sequence=malloc(length);
    if (!sequence) return;
    memcpy(sequence,header,sizeof header);
    for (unsigned i=0;i<tunnel_frames;++i)
        memcpy(sequence+sizeof header+i*sizeof *sample,&scan->samples[(first+i)%tunnel_frames],sizeof *sample);
    bool saved=nk2_save_fault_draw(c->display,sequence,length,hit->frame,c->scan_id);
    free(sequence);
    ++scan->saved;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "tunnel_hit frame=%u relative=%u lap=%u q16=%u cyan=%u after=%u saved=%u id=%u",
        hit->frame,hit->relative,scan->lap,hit->distance,hit->cyan,after->cyan,saved,c->scan_id);
}
