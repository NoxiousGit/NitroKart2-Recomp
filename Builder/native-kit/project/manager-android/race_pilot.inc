// Qualification driver. It supplies accelerometer samples and ordinary HUD
// touches at the jump lines qualified for each track.
typedef struct {
    uint32_t route, target, tick, samples;
    int axis;
    uint32_t progress_tick, progress_lap, jump_frame;
    int32_t distance;
    unsigned jump_line, last_crossing;
    bool neutral, jump_requested, jump_held;
    bool mission_control, drift_wanted, drift_held, long_drift;
    uint32_t drift_tick;
    int drift_turn;
} RacePilot;

static double pilot_coord(const uint8_t *p,unsigned offset) {
    return (int32_t)nk2_read_le32(p+offset)/65536.0;
}

static unsigned closest_pilot_point(const uint8_t *line,unsigned count,double x,double z) {
    double best=HUGE_VAL;
    unsigned closest=0;
    for (unsigned i=0;i<count;++i) {
        double dx=pilot_coord(line+12*i,0)-x,dz=pilot_coord(line+12*i,8)-z;
        double square=dx*dx+dz*dz;
        if (square<best) { best=square; closest=i; }
    }
    return closest;
}

static int pilot_direction(RacePilot *p,const uint8_t *line,unsigned count,double x,double z,
                           double fx,double fz,double sensitivity,bool acquire) {
    if (acquire) p->target=closest_pilot_point(line,count,x,z);
    const uint8_t *target=line+12*p->target;
    double tx=pilot_coord(target,0),tz=pilot_coord(target,8),dx=tx-x,dz=tz-z;
    const uint8_t *previous=line+12*(p->target ? p->target-1 : count-1);
    double segment_x=tx-pilot_coord(previous,0),segment_z=tz-pilot_coord(previous,8);
    // _updateDriveline 0x1ad24 advances at a passed plane or within eight units.
    if (dx*segment_x+dz*segment_z<0 || dx*dx+dz*dz<64) {
        p->target=(p->target+1)%count;
        target=line+12*p->target;
        dx=pilot_coord(target,0)-x;
        dz=pilot_coord(target,8)-z;
    }
    if ((dx==0 && dz==0) || (fx==0 && fz==0)) return 0;
    // _updateAI computes the signed heading error; positive AI error sets bit 2,
    // which _updateSteering (0x19f44) subtracts. Analog steering spans ±30°.
    double degrees=atan2(dx*fz-dz*fx,dx*fx+dz*fz)*57.29577951308232;
    double steer=fmax(-1.0,fmin(1.0,degrees/30.0));
    // SetJoystickValues swaps X/Y, _setJoystickData doubles the first event axis,
    // and getTiltValue multiplies its filtered value by 4*(sensitivity+0.5).
    return (int)lround(steer*8192.0/(sensitivity+0.5));
}

static const uint8_t *pilot_physics(Context *c,uint32_t kart_addr,bool player) {
    const uint8_t *kart=span(c,kart_addr,0xa4,true);
    if (!kart || nk2_read_le32(kart)!=0x1c8c40 || (bool)kart[0x8c]!=player) return NULL;
    return span(c,nk2_read_le32(kart+0x30),12,true);
}

static unsigned pilot_jump_line(Context *c,const uint8_t *legacy) {
    // Scene::GetJumpLines returns count at +0x1c80 and 24-byte entries from +0x1c84.
    // _checkJumpLines compares the true previous and current kart positions.
    if ((int32_t)nk2_read_le32(legacy+0x2fc)<=0 || legacy[0x324]) return 0;
    // Masks index the scene's packed JMP entries. Stinky Sewers has JMP7 in
    // slot 6 because LoadLines skips the missing JMP6. Signs follow DRV routes.
    unsigned count,positive,negative;
    switch (c->loaded_track) {
        case 0x3ae5debe: count=8; positive=0x80; negative=0x3c; break;
        case 0x9c09246e: count=5; positive=0x10; negative=0x0e; break;
        case 0x1d4a9683: count=8; positive=0xbf; negative=0x40; break;
        case 0x3557b1c1: count=3; positive=0x07; negative=0; break;
        case 0xea0560ab: count=7; positive=0x44; negative=0x13; break;
        default: return 0;
    }
    const uint8_t *scene=span(c,nk2_read_le32(legacy+0x50),0x1c84+count*24,true);
    if (!scene || nk2_read_le32(scene+0x1c80)!=count) return 0;
    double x=pilot_coord(legacy,0x158), z=pilot_coord(legacy,0x160);
    double dx=x-pilot_coord(legacy,0x434), dz=z-pilot_coord(legacy,0x43c);
    for (unsigned id=0;id<count;++id) {
        unsigned bit=1u<<id;
        if (!((positive|negative)&bit)) continue;
        const uint8_t *line=scene+0x1c84+id*24;
        double lx=pilot_coord(line,0), lz=pilot_coord(line,4);
        double sx=pilot_coord(line,8)-lx, sz=pilot_coord(line,12)-lz;
        double determinant=dx*sz-dz*sx;
        if ((positive&bit) ? determinant<=0 : determinant>=0) continue;
        double t=((lx-x)*sz-(lz-z)*sx)/determinant;
        double u=((lx-x)*dz-(lz-z)*dx)/determinant;
        if (t>=-1 && t<=1 && u>=0 && u<=1) return id+1;
    }
    return 0;
}

static uint64_t pilot_touch(Context *c,RacePilot *p,bool racing) {
    bool pressed;
    if (p->mission_control) {
        pressed=racing && p->route && p->drift_wanted;
        if (pressed==p->drift_held) return 0;
        p->drift_held=pressed;
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_pilot_drift=%s frame=%u tick=%u",
                            pressed?"down":"up",c->frame,p->tick);
        return (64ULL<<32) | ((uint64_t)pressed<<24) | (120u<<10) | 240u;
    }
    if (p->jump_held && (!racing || !p->route || c->frame-p->jump_frame>=8)) {
        pressed=false;
        p->jump_held=false;
    } else if (racing && p->jump_requested && !p->jump_held) {
        pressed=true;
        p->jump_held=true;
        p->jump_frame=c->frame;
    } else return 0;
    p->jump_requested=false;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_pilot_jump=%s line=%u frame=%u",pressed?"down":"up",p->jump_line,c->frame);
    return (64ULL<<32) | ((uint64_t)pressed<<24) | (120u<<10) | 240u;
}

// Mission 1 qualification: enter a corner using the ordinary jump button, then
// release it when the original slide ends or the hold expires. Durations are input
// choices. The original game alone decides the drift, score and multiplier.
static void pilot_mission_drift(RacePilot *p,const uint8_t *legacy,uint32_t tick,bool score_met) {
    int32_t steering=(int32_t)nk2_read_le32(legacy+0xc0);
    int turn=(steering>13107)-(steering < -13107);
    bool grounded=(int32_t)nk2_read_le32(legacy+0x2fc)>0 && !legacy[0x324];
    uint32_t elapsed=tick-p->drift_tick;
    if (p->drift_wanted) {
        bool landed=grounded && elapsed>=450;
        bool release_turn=!p->long_drift && turn!=p->drift_turn;
        if (score_met || p->neutral || elapsed>=(p->long_drift ? 4500u : 1900u) ||
            (landed && (!nk2_read_le32(legacy+0x33c) || release_turn))) {
            p->drift_wanted=false;
            p->drift_tick=tick;
        }
    } else if (!score_met && !p->neutral && grounded && elapsed>=300 && (steering>22938 || steering < -22938)) {
        int progress=(int32_t)nk2_read_le32(legacy+0x2f4)/65536;
        unsigned lap_length=nk2_read_le32(legacy+0x11c);
        // In the 0.46 Galaxy run, all five credits above 3,000 began in
        // the opening sector. The finish approach used short holds in 0.47.
        p->long_drift=lap_length==66 && (progress<0 || progress%66<=24);
        p->drift_turn=turn;
        p->drift_tick=tick;
        p->drift_wanted=true;
    }
}

static bool pilot_sample(Context *c,const RaceObservation *o,RacePilot *p,uint32_t axes[3]) {
    if (!o->cart || o->finished || o->results) return false;
    const uint8_t *physics=pilot_physics(c,o->cart,true);
    if (!physics) return false;
    const uint8_t *legacy=span(c,nk2_read_le32(physics+8),0x440,true);
    // CartPhysicsLegacy::init installs the scene driveline in the player's kart too.
    const uint8_t *route_owner=legacy;
    if (o->ai_cart) {
        const uint8_t *ai=pilot_physics(c,o->ai_cart,false);
        route_owner=ai ? span(c,nk2_read_le32(ai+8),0x114,true) : NULL;
    }
    const uint8_t *joy=span(c,nk2_read_le32(physics+4),0x18,true);
    if (!legacy || !route_owner || !joy) return false;
    if (nk2_read_le32(joy+8)!=0) {
        if (p->route) __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_pilot=manual frame=%u",c->frame);
        p->route=0;
        p->neutral=p->jump_requested=false;
        p->last_crossing=0;
        return false;
    }
    unsigned count=nk2_read_le32(route_owner+0xfc);
    uint32_t route=nk2_read_le32(route_owner+0x110),tick=nk2_read_le32(legacy+0xc4);
    if (!route || count<2 || count>8192) return false;
    const uint8_t *line=span(c,route,count*12,true);
    if (!line) return false;
    bool acquire=p->route!=route || p->target>=count;
    if (acquire || tick!=p->tick) {
        int32_t distance=(int32_t)nk2_read_le32(legacy+0x2f4);
        if (acquire || p->progress_lap!=o->lap) {
            p->progress_tick=tick;
            p->progress_lap=o->lap;
            p->distance=distance;
            p->neutral=false;
        } else if (p->neutral) {
            if (tick-p->progress_tick>=4500 || (double)distance-p->distance>=98304) {
                p->neutral=false;
                p->progress_tick=tick;
                p->distance=distance;
                acquire=true;
            }
        } else if ((double)distance-p->distance>=16384) {
            p->progress_tick=tick;
            p->distance=distance;
        } else if (tick-p->progress_tick>=8000) {
            p->neutral=true;
            p->progress_tick=tick;
            p->distance=distance;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_pilot=neutral frame=%u target=%u distance_q16=%d",
                                c->frame,p->target,(int)distance);
        }
        double x=pilot_coord(legacy,0x158)+pilot_coord(legacy,0x170);
        double z=pilot_coord(legacy,0x160)+pilot_coord(legacy,0x178);
        double sensitivity=pilot_coord(joy,0x14);
        if (sensitivity<0 || sensitivity>1) return false;
        p->axis=p->neutral ? 0 : pilot_direction(p,line,count,x,z,pilot_coord(legacy,0x164),pilot_coord(legacy,0x16c),
                                                  sensitivity,acquire);
#ifdef NK2_FAULT_TRACE
        if (c->loaded_track==0x1d9685a8 && p->target>=46 && p->target<=61 && !p->neutral &&
            c->graphics_pilot_offset>=-600 && c->graphics_pilot_offset<=600)
            p->axis+=c->graphics_pilot_offset;
#endif
        unsigned crossing=pilot_jump_line(c,legacy);
        if (crossing && crossing!=p->last_crossing && !p->jump_held) {
            p->jump_line=crossing-1;
            p->jump_requested=true;
        }
        p->last_crossing=crossing;
        p->mission_control=o->skill_sampled && c->loaded_track==0x1d9685a8;
        if (p->mission_control) pilot_mission_drift(p,legacy,tick,(uint64_t)o->skill_drift+o->skill_jump>=80000);
        if (legacy[0x1f8]) p->axis=-p->axis;
        p->route=route;
        p->tick=tick;
        if (p->samples++%120==0)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "race_pilot=joystick frame=%u opponent=%x route=%x points=%u target=%u axis_y=%d tick=%u route_owner=%x",
                c->frame,o->ai_cart,route,count,p->target,p->axis,tick,o->ai_cart ? o->ai_cart : o->cart);
    }
    axes[0]=0;
    axes[1]=(uint32_t)p->axis;
    axes[2]=(uint32_t)-(int)sqrt(32768.0*32768.0-(double)p->axis*p->axis);
    return true;
}
