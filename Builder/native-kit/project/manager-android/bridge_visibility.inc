static const uint8_t *bridge_render_entry(Context *c, uint32_t node, uint32_t chunk) {
    // EnhancedScene's two tables use guest pointer keys and the same AVL layout.
    for (unsigned depth=0; node && depth<32; ++depth) {
        const uint8_t *entry=span(c,node,20,true);
        if (!entry) return NULL;
        uint32_t key=nk2_read_le32(entry);
        if (key==chunk) return entry;
        node=nk2_read_le32(entry+(chunk<key ? 0x0c : 0x10));
    }
    return NULL;
}

static uint32_t missing_bridge_batch(Context *c,const uint8_t *scene,uint32_t base,
                                     unsigned id,unsigned index_count) {
    if (!base || base>UINT32_MAX-id*24) return 0;
    uint32_t chunk=base+id*24;
    const uint8_t *render_data=span(c,chunk,24,true);
    if (!render_data || render_data[0]!=6 || render_data[1] ||
        render_data[16]!=index_count || render_data[17]) return 0;
    const uint8_t *usage=bridge_render_entry(c,nk2_read_le32(scene+0x2408),chunk);
    if (!usage || usage[4] || usage[5]) return 0;
    const uint8_t *batch=bridge_render_entry(c,nk2_read_le32(scene+0x2400),chunk);
    return batch && nk2_read_le32(batch+4) ? chunk : 0;
}

uint32_t nk2_frame_bridge_chunk(uint32_t scene) {
    Context *c=frame_services;
    if (!c || c->loaded_track!=0x1d9685a8 || !scene) return 0;

    const uint8_t *s=span(c,scene,0x240c,true);
    if (!s || nk2_read_le32(s+0x34)!=908) return 0;
    uint32_t sector=nk2_read_le32(s+0x19c);
    if (sector!=4 && sector!=5) return 0;

    // Scene::Render uses this interpolated eye for the portal traversal.
    int32_t x=(int32_t)nk2_read_le32(s+0x190);
    int32_t y=(int32_t)nk2_read_le32(s+0x194);
    int32_t z=(int32_t)nk2_read_le32(s+0x198);
    if (x<302*65536 || x>362*65536 || y<-2*65536 || y>29*65536) return 0;
    // Plane of the 4/5 portal, from the original PORT record, in Q16.
    int64_t distance=-4433*(x-INT64_C(23677671))-24967*(y+INT64_C(66003))
                    -60431*(z+INT64_C(13510308));
#ifdef NK2_BRIDGE_COVERAGE
    // The sector 4 approach and the joining strip carry the same opaque material.
    // Submit each missing original batch once, with the original portal and draw states.
    if (distance < -(INT64_C(16)<<32) || distance > (INT64_C(16)<<32)) return 0;
    const unsigned batches[][2]={{663,108},{604,39},{597,63}};
    for (unsigned i=0;i<sizeof batches/sizeof *batches;++i) {
        uint32_t missing=missing_bridge_batch(c,s,nk2_read_le32(s+0x30),batches[i][0],batches[i][1]);
        if (missing) {
#ifdef NK2_FAULT_TRACE
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","bridge_coverage_retry frame=%u sector=%u chunk=%u distance_q16=%lld",
                c->frame,sector,batches[i][0],(long long)(distance>>16));
#endif
            return missing;
        }
    }
    return 0;
#else
    if (distance < -(INT64_C(8)<<32) || distance > (INT64_C(8)<<32)) return 0;
    return missing_bridge_batch(c,s,nk2_read_le32(s+0x30),663,108);
#endif
}
