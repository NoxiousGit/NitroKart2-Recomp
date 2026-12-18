enum { pose_capacity=4096, pose_specs_limit=32 };

void nk2_frame_rider_begin(uint32_t caller,uint32_t animator) {
    Context *c=frame_services;
    if (caller!=0x14204 || !c || !c->mask_tick || !animator) return;
    const uint8_t *animation=span(c,animator,0x19,true);
    if (!animation || !animation[0x18]) return;
    const uint8_t *mesh=span(c,nk2_read_le32(animation),0x18,true);
    if (!mesh) return;
    c->pose_owner=animator;
    c->pose_clip=nk2_read_le32(mesh+0x14);
}

void nk2_frame_rider_end(void) {
    if (frame_services) frame_services->pose_owner=0;
}

uint32_t nk2_frame_rider_force(uint32_t caller,uint32_t force) {
    const Context *c=frame_services;
    return (caller==0xe70ec && c && c->pose_owner) ? 1 : force;
}

static uint32_t blend_pose_vector(uint32_t before,uint32_t current,uint32_t fraction) {
    return (uint32_t)((int32_t)before+((int64_t)(int32_t)current-(int32_t)before)*fraction/65536);
}

static void blend_pose_quaternion(uint8_t *target,const uint8_t *old,const uint8_t *current,uint32_t fraction) {
    double a[4],b[4],mixed[4],dot=0,norm=0,weight=fraction/65536.0,length=0;
    for (unsigned i=0;i<4;++i) {
        a[i]=(int32_t)nk2_read_le32(old+i*4);
        b[i]=(int32_t)nk2_read_le32(current+i*4);
        dot+=a[i]*b[i];
        length+=b[i]*b[i];
    }
    if (length<1) return;
    for (unsigned i=0;i<4;++i) {
        mixed[i]=a[i]*(1-weight)+(dot<0 ? -b[i] : b[i])*weight;
        norm+=mixed[i]*mixed[i];
    }
    if (norm<1) return;
    double scale=sqrt(length/norm);
    for (unsigned i=0;i<4;++i)
        nk3_put_word(target+i*4,(uint32_t)(int32_t)llround(mixed[i]*scale));
}

uint32_t nk2_frame_rider_pose(uint32_t caller,uint32_t spec,uint32_t count,uint32_t payload) {
    Context *c=frame_services;
    if (caller!=0x106ec8 || !c || !c->pose_owner || !count || count>pose_specs_limit) return payload;
    const uint8_t *items=span(c,spec,count*24,true);
    if (!items) return payload;
    unsigned bytes=0;
    uint32_t layout=2166136261u;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *item=items+i*24;
        unsigned offset=nk2_read_le32(item+8), size=nk2_read_le32(item+12);
        if (offset>pose_capacity || size>pose_capacity-offset) return payload;
        if (offset+size>bytes) bytes=offset+size;
        for (unsigned j=0;j<16;++j) layout=(layout^item[j])*16777619u;
    }
    if (!bytes) return payload;
    const uint8_t *source=span(c,payload,bytes,true);
    if (!source) return payload;
    unsigned slot=0;
    for (unsigned i=0;i<8;++i) {
        if (c->rider_poses[i].owner==c->pose_owner) { slot=i; break; }
        if (c->rider_poses[i].frame<c->rider_poses[slot].frame) slot=i;
    }
    const bool same=c->rider_poses[slot].owner==c->pose_owner && c->rider_poses[slot].clip==c->pose_clip &&
        c->rider_poses[slot].layout==layout && c->rider_poses[slot].size==bytes && c->frame-c->rider_poses[slot].frame<=2;
    if (!same || c->rider_poses[slot].tick!=c->mask_tick) {
        c->rider_poses[slot].ready=same && c->mask_tick-c->rider_poses[slot].tick==50;
        if (c->rider_poses[slot].ready)
            memcpy(c->rider_poses[slot].previous,c->rider_poses[slot].current,bytes);
        memcpy(c->rider_poses[slot].current,source,bytes);
        c->rider_poses[slot].owner=c->pose_owner;
        c->rider_poses[slot].clip=c->pose_clip;
        c->rider_poses[slot].tick=c->mask_tick;
        c->rider_poses[slot].layout=layout;
        c->rider_poses[slot].size=bytes;
    }
    c->rider_poses[slot].frame=c->frame;
    const uint8_t *past=c->rider_poses[slot].previous;
    if (!c->rider_poses[slot].ready || !memcmp(past,source,bytes)) return payload;
    if (!c->pose_scratch) c->pose_scratch=nk3_alloc(c->runtime,pose_capacity);
    uint8_t *scratch=c->pose_scratch ? span(c,c->pose_scratch,bytes,false) : NULL;
    if (!scratch) return payload;
    memcpy(scratch,source,bytes);
    unsigned channels=0;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *item=items+i*24;
        unsigned type=nk2_read_le32(item+4), offset=nk2_read_le32(item+8), size=nk2_read_le32(item+12);
        unsigned translation=type==0x41555154 || type==0x54414c54 ? 12 : 0;
        unsigned quaternion=type==0x41555154 || type==0x54415551 ? 16 : 0;
        unsigned stride=translation+quaternion;
        if (!stride || size%stride) continue;
        for (unsigned p=offset;p<offset+size;p+=stride) {
            for (unsigned axis=0;axis<translation;axis+=4)
                nk3_put_word(scratch+p+axis,blend_pose_vector(nk2_read_le32(past+p+axis),
                    nk2_read_le32(source+p+axis),c->mask_fraction));
            if (quaternion) blend_pose_quaternion(scratch+p+translation,past+p+translation,
                                                  source+p+translation,c->mask_fraction);
            ++channels;
        }
    }
    if (channels && c->observe_race && c->pose_samples++<96) {
        unsigned changed=0;
        for (unsigned i=0;i<bytes;++i) changed+=scratch[i]!=source[i];
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "rider_pose frame=%u tick=%u animator=%x clip=%x fraction=%u channels=%u blended_bytes=%u",
            c->frame,c->mask_tick,c->pose_owner,c->pose_clip,c->mask_fraction,channels,changed);
    }
    return channels ? c->pose_scratch : payload;
}

void nk2_frame_crate_effect(uint32_t object) {
    Context *c=frame_services;
    if (!c || !c->mask_tick || !object) return;
    const uint8_t *effect=span(c,object,0x7c,true);
    if (!effect || nk2_read_le32(effect+0x20)!=0) return;
    const uint8_t *sets=span(c,nk2_read_le32(effect+0x44),4,true);
    uint32_t particles=sets ? nk2_read_le32(sets) : 0;
    if (!particles) return;
    if (c->observe_race && c->crate_effect_samples++<16)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","crate_effect frame=%u tick=%u effect=%x set=%x",
                            c->frame,c->mask_tick,object,particles);
    unsigned slot=0;
    for (unsigned i=0;i<16;++i) {
        if (c->crate_particles[i].owner==particles) { slot=i; break; }
        if (c->crate_particles[i].frame<c->crate_particles[slot].frame) slot=i;
    }
    if (c->crate_particles[slot].owner!=particles || c->crate_particles[slot].emitter!=object ||
        c->frame-c->crate_particles[slot].frame>2) {
        memset(&c->crate_particles[slot],0,sizeof c->crate_particles[slot]);
        c->crate_particles[slot].owner=particles;
        c->crate_particles[slot].emitter=object;
    }
    c->crate_particles[slot].frame=c->frame;
}

uint32_t nk2_frame_crate_sample(uint32_t particles) {
    enum { set_size=0x7c, scratch_size=set_size+160*4 };
    Context *c=frame_services;
    if (!c || !c->mask_tick || !particles) return particles;
    unsigned slot=0;
    while (slot<16 && c->crate_particles[slot].owner!=particles) ++slot;
    if (slot==16 || c->frame-c->crate_particles[slot].frame>1) return particles;

    const uint8_t *set=span(c,particles,set_size,true);
    unsigned count=set ? nk2_read_le32(set+0x6c) : 0;
    if (!count || count>20) return particles;
    unsigned active=nk2_read_le32(set+0x78);
    if (active>1) return particles;
    const unsigned offsets[]={4,12,16,20,24,28};
    const uint8_t *arrays[6];
    unsigned channels=0,words=0;
    for (unsigned i=0;i<6;++i) {
        uint32_t address=nk2_read_le32(set+active*0x34+offsets[i]);
        arrays[i]=address ? span(c,address,count*(i ? 4 : 12),true) : NULL;
        if (arrays[i]) {
            channels|=1u<<i;
            words+=count*(i ? 1 : 3);
        }
    }
    if (!arrays[0]) return particles;
    const unsigned bytes=words*4;
    if (c->crate_particles[slot].tick!=c->mask_tick) {
        c->crate_particles[slot].ready=c->mask_tick-c->crate_particles[slot].tick==50 &&
            c->crate_particles[slot].count==count && c->crate_particles[slot].channels==channels;
        uint32_t *target=c->crate_particles[slot].current;
        if (c->crate_particles[slot].ready) memcpy(c->crate_particles[slot].previous,target,bytes);
        for (unsigned i=0;i<6;++i) if (arrays[i]) {
            unsigned n=count*(i ? 1 : 3);
            memcpy(target,arrays[i],n*4);
            target+=n;
        }
        c->crate_particles[slot].tick=c->mask_tick;
        c->crate_particles[slot].count=count;
        c->crate_particles[slot].channels=channels;
    }
    if (!c->crate_particles[slot].ready) return particles;
    if (!c->crate_scratch) c->crate_scratch=nk3_alloc(c->runtime,scratch_size);
    uint8_t *scratch=c->crate_scratch ? span(c,c->crate_scratch,scratch_size,false) : NULL;
    if (!scratch) return particles;
    memcpy(scratch,set,set_size);
    unsigned used=0;
    for (unsigned i=0;i<6;++i) if (arrays[i]) {
        const unsigned n=count*(i ? 1 : 3);
        nk3_put_word(scratch+active*0x34+offsets[i],c->crate_scratch+set_size+used*4);
        for (unsigned j=0;j<n;++j,++used) {
            uint32_t prior=c->crate_particles[slot].previous[used], next=c->crate_particles[slot].current[used];
            if (i==2) {
                int32_t delta=(int16_t)(next-prior);
                next=prior+(uint32_t)((int64_t)delta*c->mask_fraction/65536);
            } else next=blend_pose_vector(prior,next,c->mask_fraction);
            nk3_put_word(scratch+set_size+used*4,next);
        }
    }
    if (c->observe_race && c->crate_samples++<96)
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "crate_fragments frame=%u tick=%u set=%x count=%u fraction=%u channels=%x first_x=%d",
            c->frame,c->mask_tick,particles,count,c->mask_fraction,channels,(int32_t)nk2_read_le32(scratch+set_size));
    return c->crate_scratch;
}
