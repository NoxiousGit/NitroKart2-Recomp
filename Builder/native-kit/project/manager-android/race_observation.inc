// The read-only probes run at the existing frame and menu boundaries.
typedef struct {
    uint32_t state, cart, ai_cart, dispatcher, hud, lap, visible_lap, checkpoint;
    uint32_t power_count, power_id, condition, starts[4], changes, checkpoint_changes;
    uint32_t drift_side, jump_starts, drift_starts;
    uint32_t skill_rules, skill_objective, skill_clock, skill_hud, skill_flags;
    uint32_t skill_jump, skill_drift, skill_multiplier;
    uint32_t player_crystals;
    bool collector;
    unsigned carts, ai_carts;
    struct {
        uint32_t frame, tick, owner[3];
        uint8_t camera[36], player[48], rival[48];
        unsigned pairs, changed[3];
#ifdef NK2_HUD_25
        unsigned repeated;
#endif
    } poses;
    bool sampled, results, finished, controls_sampled, jumping, skill_sampled;
} RaceObservation;

static const uint8_t *rendered_kart_matrix(Context *c,uint32_t kart,uint32_t *owner) {
    const uint8_t *object=span(c,kart,8,true);
    if (!object || nk2_read_le32(object)!=0x1c8c40) return NULL;
    *owner=nk2_read_le32(object+4);
    const uint8_t *node=span(c,*owner,0x88,true);
    // GameWorld::render 0x23140..0x2314c passes this 3x4 matrix to MultiplyGL.
    return node ? node+0x58 : NULL;
}

static void sample_rendered_poses(Context *c,RaceObservation *o,uint32_t clock) {
    if (clock<0x90 || !o->cart || !o->ai_cart || o->finished || o->results ||
        c->last_presented_frame+1!=c->frame) return;
    const uint8_t *engine=span(c,clock-0x90,0xa1,true);
    if (!engine || nk2_read_le32(engine)!=0x1c8720 || nk2_read_le32(engine+0x2c)!=o->state) return;
    uint32_t owner[3]={nk2_read_le32(engine+0x28),0,0};
    const uint8_t *world=span(c,owner[0],0xdc,true);
    const uint8_t *player=rendered_kart_matrix(c,o->cart,&owner[1]);
    const uint8_t *rival=rendered_kart_matrix(c,o->ai_cart,&owner[2]);
    if (!world || !player || !rival || owner[1]==owner[2]) return;
    // At 0x230a8..0x230e8 these nine Q16 components are sent to the GLES camera.
    const uint8_t *camera=world+0xb8;
    uint32_t tick=nk2_read_le32(engine+0x90), frame=c->last_presented_frame;
    if (o->poses.frame && o->poses.frame+1==frame && o->poses.tick==tick &&
        !memcmp(o->poses.owner,owner,sizeof owner)) {
        bool camera_changed=memcmp(o->poses.camera,camera,36)!=0;
        bool player_changed=memcmp(o->poses.player,player,48)!=0;
        bool rival_changed=memcmp(o->poses.rival,rival,48)!=0;
        ++o->poses.pairs;
        o->poses.changed[0]+=camera_changed;
        o->poses.changed[1]+=player_changed;
        o->poses.changed[2]+=rival_changed;
#ifdef NK2_HUD_25
        if (camera_changed || player_changed || rival_changed) {
            if (o->poses.repeated>=12)
                __android_log_print(ANDROID_LOG_INFO,"NK2Manager","pose_hold_end=%u pairs=%u",frame,o->poses.repeated);
            o->poses.repeated=0;
        } else if (++o->poses.repeated==12) {
            const uint8_t *kart=span(c,o->cart,0x14,true);
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "pose_hold=%u tick=%u alpha=%u forced=%u rendering=%u player_multiplier=%u",
                frame,tick,c->mask_fraction,engine[0x94],engine[0xa0],
                kart ? nk2_read_le32(kart+0x10) : UINT32_MAX);
        }
#endif
    }
    o->poses.frame=frame;
    o->poses.tick=tick;
    memcpy(o->poses.owner,owner,sizeof owner);
    memcpy(o->poses.camera,camera,36);
    memcpy(o->poses.player,player,48);
    memcpy(o->poses.rival,rival,48);
    if (frame%120==0) __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "rendered_poses=%u tick=%u world=%x player_node=%x rival_node=%x same_step_pairs=%u camera_changes=%u player_changes=%u rival_changes=%u",
        frame,tick,owner[0],owner[1],owner[2],o->poses.pairs,o->poses.changed[0],o->poses.changed[1],o->poses.changed[2]);
}

static uint32_t player_lap_hud(Context *c,RaceObservation *o) {
    // initializeGame() adds the GameEventListener at GameHudImpl +8 to the
    // dispatcher's listener array (0xeec8). Confirm the owning player too.
    const uint8_t *dispatcher=span(c,o->dispatcher,24,true);
    if (!dispatcher) return 0;
    unsigned count=nk2_read_le32(dispatcher+12);
    const uint8_t *listeners=count<=1024 ? span(c,nk2_read_le32(dispatcher+20),count*4,true) : NULL;
    for (unsigned i=0;listeners && i<count;++i) {
        uint32_t listener=nk2_read_le32(listeners+i*4);
        const uint8_t *layout=listener>=8 ? span(c,listener-8,0x74,true) : NULL;
        if (layout && nk2_read_le32(layout)==0x1ca294 && nk2_read_le32(layout+8)==0x1ca2e8 &&
            nk2_read_le32(layout+0x34)==o->cart) {
            o->skill_hud=listener-8;
            return nk2_read_le32(layout+0x70);
        }
    }
    return 0;
}

static const uint8_t *skill_calculator(Context *c,const RaceObservation *o) {
    const uint8_t *rules=span(c,o->skill_rules,0x48,true);
    if (!rules || nk2_read_le32(rules)!=0x1c8eac || nk2_read_le32(rules+4)!=o->state ||
        nk2_read_le32(rules+0x44)!=o->skill_objective) return NULL;
    const uint8_t *obj=span(c,o->skill_objective,0x48,true);
    if (!obj || nk2_read_le32(obj)!=0x1cf664 || nk2_read_le32(obj+0x10)!=0x1cf7b8 ||
        nk2_read_le32(obj+0x1c)!=o->state || nk2_read_le32(obj+0x44)!=o->state) return NULL;
    return obj+0x10;
}

static uint32_t skill_state_clock(const uint8_t *state,uint32_t address) {
    if (!state || nk2_read_le32(state+0x4c)!=address+4 || nk2_read_le32(state+0x58)!=address+12) return 0;
    uint32_t central=nk2_read_le32(state);
    // GameState constructs the race clock from the central clock, and the
    // jump/drift clocks from its two local tick counters (0x212ac..0x212f0).
    return nk2_read_le32(state+0x1c)==central ? central : 0;
}

static void observe_skill_start(Context *c,RaceObservation *o,uint32_t address) {
    const uint8_t *rules=span(c,address,0x48,true);
    const uint8_t *state=span(c,o->state,0x64,true);
    if (!rules || nk2_read_le32(rules)!=0x1c8eac || !state) return;
    uint32_t clock=skill_state_clock(state,o->state);
    o->skill_objective=nk2_read_le32(rules+0x44);
    o->skill_rules=address;
    bool valid=clock && skill_calculator(c,o);
    const uint8_t *obj=span(c,o->skill_objective,0x48,true);
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "mission_skill_binding=%u valid=%u state=%x rules=%x rules_state=%x objective=%x objective_vt=%x objective_state=%x calculator_vt=%x calculator_state=%x central=%x race_clock=%x jump_clock=%x drift_clock=%x",
        c->frame,(unsigned)valid,o->state,address,nk2_read_le32(rules+4),o->skill_objective,
        obj ? nk2_read_le32(obj) : 0,obj ? nk2_read_le32(obj+0x44) : 0,
        obj ? nk2_read_le32(obj+0x10) : 0,obj ? nk2_read_le32(obj+0x1c) : 0,nk2_read_le32(state),
        nk2_read_le32(state+0x1c),nk2_read_le32(state+0x4c),nk2_read_le32(state+0x58));
    if (valid) o->skill_clock=clock;
    else o->skill_rules=0;
}

static void sample_skill(Context *c,RaceObservation *o) {
    const uint8_t *calc=skill_calculator(c,o);
    if (!calc) return;
    unsigned flags=calc[4] | (unsigned)calc[5]<<1 | (unsigned)calc[0x10]<<2 | (unsigned)calc[0x11]<<3;
    uint32_t jump=nk2_read_le32(calc+0x14), drift=nk2_read_le32(calc+0x18), mult=nk2_read_le32(calc+8);
    if (o->skill_sampled && flags==o->skill_flags && jump==o->skill_jump && drift==o->skill_drift &&
        mult==o->skill_multiplier) return;
    int hud_total=-1, hud_figure=-1;
    const uint8_t *hud=span(c,o->skill_hud,0xc8,true);
    if (hud && nk2_read_le32(hud)==0x1ca294 && nk2_read_le32(hud+0x34)==o->cart &&
        nk2_read_le32(hud+0xc4)==o->skill_objective+0x10) {
        const uint8_t *count=span(c,nk2_read_le32(hud+0x90),0x64,true);
        const uint8_t *counter=span(c,nk2_read_le32(hud+0x8c),0x60,true);
        if (count && nk2_read_le32(count)==0x1cd7fc) hud_total=(int)nk2_read_le32(count+0x60);
        if (counter && nk2_read_le32(counter)==0x1cd8ac) hud_figure=(int)nk2_read_le32(counter+0x5c);
    }
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "mission_skill=%u scoring=%u failed=%u jumping=%u drifting=%u multiplier=%u jump_points=%u drift_points=%u total=%u hud_total=%d hud_figure=%d",
        c->frame,(unsigned)calc[4],(unsigned)calc[5],(unsigned)calc[0x10],(unsigned)calc[0x11],
        mult,jump,drift,jump+drift,hud_total,hud_figure);
    o->skill_flags=flags; o->skill_jump=jump; o->skill_drift=drift; o->skill_multiplier=mult;
    o->skill_sampled=true;
}

static void observe_skill_result(Context *c,const RaceObservation *o,uint32_t menu) {
    if (!o->skill_clock) return;
    const uint8_t *result=span(c,menu,4,true);
    const uint8_t *state=span(c,o->state,0xa4,true);
    if (!result || nk2_read_le32(result)!=0x1cc0d4 || skill_state_clock(state,o->state)!=o->skill_clock) return;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "mission_skill_result=%u jump_points=%u drift_points=%u total=%u",
        c->frame,nk2_read_le32(state+0x98),nk2_read_le32(state+0x9c),nk2_read_le32(state+0xa0));
}

static void find_race_objects(Context *c,RaceObservation *o,uint32_t rules) {
    const uint8_t *race=span(c,rules,0x44,true);
    if (!race || nk2_read_le32(race+4)!=o->state) return;
    o->dispatcher=nk2_read_le32(race+8);
    const uint8_t *db=span(c,nk2_read_le32(race+12),16,true);
    if (!db) return;
    unsigned count=nk2_read_le32(db+4);
    const uint8_t *objects=count<=8192 ? span(c,nk2_read_le32(db+12),count*4,true) : NULL;
    for (unsigned i=0;objects && i<count;++i) {
        uint32_t address=nk2_read_le32(objects+i*4);
        const uint8_t *kart=span(c,address,0xa4,true);
        if (!kart || nk2_read_le32(kart)!=0x1c8c40) continue;
        ++o->carts;
        if (kart[0x8c]) o->cart=address;
        const uint8_t *physics=span(c,nk2_read_le32(kart+0x30),12,true);
        const uint8_t *legacy=physics ? span(c,nk2_read_le32(physics+8),0x90,true) : NULL;
        uint32_t level=legacy ? nk2_read_le32(legacy+0x8c) : 0;
        if (level>=1 && level<=3) {
            ++o->ai_carts;
            if (!o->ai_cart) o->ai_cart=address;
        }
    }
    o->hud=player_lap_hud(c,o);
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager","course_observation=%u player=%x karts=%u ai_karts=%u hud=%x",
                        c->frame,o->cart,o->carts,o->ai_carts,o->hud);
}

static void sample_player(Context *c,RaceObservation *o) {
    const uint8_t *kart=span(c,o->cart,0x18d,true);
    if (!kart || nk2_read_le32(kart)!=0x1c8c40 || !kart[0x8c]) return;
    if (o->collector) {
        // CollectorRaceRules::onCrystalsUpdated at 0x973b8 reads this count.
        unsigned crystals=nk2_read_le32(kart+0xb0);
        if (!o->sampled || crystals!=o->player_crystals)
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","player_crystals=%u frame=%u",crystals,c->frame);
        o->player_crystals=crystals;
    }
    if (!o->hud && c->frame%30==0) o->hud=player_lap_hud(c,o);
    if (o->skill_rules) sample_skill(c,o);
    uint32_t lap=nk2_read_le32(kart+0x94),checkpoint=nk2_read_le32(kart+0x90);
    const uint8_t *hud=span(c,o->hud,104,true);
    bool hud_valid=hud && nk2_read_le32(hud)==0x1cbbb8;
    uint32_t visible=hud_valid ? nk2_read_le32(hud+0x5c) : UINT32_MAX;
    if (!o->sampled || lap!=o->lap || visible!=o->visible_lap || o->finished!=(bool)kart[0x9c]) {
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
            "player_lap=%u hud_lap=%d hud_total=%u finished=%d position_index=%d game_frame=%u",
            lap,(int)visible,hud_valid ? nk2_read_le32(hud+0x60) : 0,kart[0x9c],
            (int)nk2_read_le32(kart+0xa0),c->frame);
    }
    if (o->sampled && checkpoint!=o->checkpoint) ++o->checkpoint_changes;
    const uint8_t *power=span(c,nk2_read_le32(kart+0x38),24,true);
    if (power) {
        uint32_t id=nk2_read_le32(power+16),count=nk2_read_le32(power+20);
        if (o->sampled && (o->power_count!=count || o->power_id!=id)) {
            ++o->changes;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager","player_power_id=%x count=%u game_frame=%u",id,count,c->frame);
        }
        o->power_id=id;
        o->power_count=count;
    }
    const uint8_t *physics=span(c,nk2_read_le32(kart+0x30),12,true);
    const uint8_t *legacy=physics ? span(c,nk2_read_le32(physics+8),0x340,true) : NULL;
    if (legacy) {
#ifdef NK2_FAULT_TRACE
        int32_t distance=(int32_t)nk2_read_le32(legacy+0x2f4);
        uint32_t lap_length=nk2_read_le32(legacy+0x11c);
        c->scan_distance=lap_length && lap_length<32768 ? distance%(int32_t)(lap_length*65536) : distance;
        c->scan_lap=lap;
#endif
        // _updateJumping and _doCollisions own these states on the player's physics object.
        bool jumping=legacy[0x324]!=0;
        uint32_t side=nk2_read_le32(legacy+0x33c);
        if (!o->controls_sampled || o->jumping!=jumping || o->drift_side!=side) {
            if (o->controls_sampled && !o->jumping && jumping) ++o->jump_starts;
            if (o->controls_sampled && !o->drift_side && side) ++o->drift_starts;
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "player_control_state=%u jump=%u drift_side=%u jump_starts=%u drift_starts=%u held=%x pressed=%x steer_q16=%d baseline=%u",
                c->frame,(unsigned)jumping,side,o->jump_starts,o->drift_starts,
                nk2_read_le32(legacy+0xb8),nk2_read_le32(legacy+0xbc),(int32_t)nk2_read_le32(legacy+0xc0),
                (unsigned)!o->controls_sampled);
        }
        o->jumping=jumping;
        o->drift_side=side;
        o->controls_sampled=true;
        bool boost=legacy[0x1c8]!=0, watchdog=kart[0x17c]!=0;
        bool airborne=(int32_t)nk2_read_le32(legacy+0x2fc)<=0 || nk2_read_le32(legacy+0xac)==2;
        bool impulse=nk2_read_le32(legacy+0x17c) || nk2_read_le32(legacy+0x180) || nk2_read_le32(legacy+0x184);
        unsigned flags=boost | ((unsigned)watchdog<<1) | ((unsigned)airborne<<2) | ((unsigned)impulse<<3);
        unsigned rising=o->sampled ? flags & ~o->condition : 0;
        for (unsigned bit=0;bit<4;++bit) if (rising & (1u<<bit)) ++o->starts[bit];
        o->condition=flags;
        if (!o->sampled || lap!=o->lap || checkpoint!=o->checkpoint || c->frame%240==0) {
            __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
                "player_progress=%u lap=%u checkpoint=%u changes=%u distance_q16=%d lap_length=%u boost_starts=%u drift_watchdogs=%u airborne_starts=%u collision_force_starts=%u item_changes=%u",
                c->frame,lap,checkpoint,o->checkpoint_changes,(int32_t)nk2_read_le32(legacy+0x2f4),
                nk2_read_le32(legacy+0x11c),o->starts[0],o->starts[1],o->starts[2],o->starts[3],o->changes);
        }
    } else o->controls_sampled=false;
    o->lap=lap;
    o->visible_lap=visible;
    o->checkpoint=checkpoint;
    o->finished=kart[0x9c]!=0;
    o->sampled=true;
}

// DefaultResultsMenu::init consumes 28-byte entries then deletes the array.
// Sample at entry while the rows still belong to the menu.
static void observe_default_results(Context *c,uint32_t menu) {
    const uint8_t *object=span(c,menu,0xdc,true);
    if (!object || nk2_read_le32(object)!=0x1cead8) return;
    unsigned count=nk2_read_le32(object+0xd0);
    const uint8_t *rows=count && count<=32 ? span(c,nk2_read_le32(object+0xd8),count*28,true) : NULL;
    for (unsigned i=0;rows && i<count;++i) {
        const uint8_t *row=rows+28*i;
        char label[80];
        if (!string_at(c,nk2_read_le32(row+4),label,sizeof label)) strcpy(label,"?");
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","default_result_row=%u label=%s player=%u field=%d value=%d",
                            i,label,(unsigned)row[12],(int)nk2_read_le32(row+20),(int)nk2_read_le32(row+24));
    }
}

static void observe_cup_results(Context *c,RaceObservation *o,uint32_t menu) {
    const uint8_t *state=span(c,o->state,0x80,true);
    const uint8_t *object=span(c,menu,0xe8,true);
    if (!object || nk2_read_le32(object)!=0x1cef34) return;
    unsigned count=nk2_read_le32(object+0xdc);
    const uint8_t *rows=count<=32 ? span(c,nk2_read_le32(object+0xe4),count*24,true) : NULL;
    unsigned race_count=state ? nk2_read_le32(state+0x6c) : 0;
    const uint8_t *race_rows=race_count && race_count<=32 ? span(c,nk2_read_le32(state+0x74),race_count*28,true) : NULL;
    __android_log_print(ANDROID_LOG_INFO,"NK2Manager",
        "cup_results=%u game_state_rows=%u player_position_index=%d last_lap=%u checkpoint_changes=%u boost_starts=%u drift_watchdogs=%u airborne_starts=%u collision_force_starts=%u item_changes=%u game_frame=%u jump_starts=%u drift_starts=%u",
        count,race_count,state ? (int)nk2_read_le32(state+0x7c) : -1,
        o->lap,o->checkpoint_changes,o->starts[0],o->starts[1],o->starts[2],o->starts[3],o->changes,c->frame,
        o->jump_starts,o->drift_starts);
    for (unsigned i=0;race_rows && i<race_count;++i) {
        const uint8_t *row=race_rows+28*i;
        char identity[80];
        if (!string_at(c,nk2_read_le32(row),identity,sizeof identity)) strcpy(identity,"?");
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","race_result_index=%u id=%s status=%u",i,identity,nk2_read_le32(row+24));
    }
    for (unsigned i=0;rows && i<count;++i) {
        const uint8_t *row=rows+24*i;
        char identity[80];
        if (!string_at(c,nk2_read_le32(row),identity,sizeof identity)) strcpy(identity,"?");
        __android_log_print(ANDROID_LOG_INFO,"NK2Manager","cup_row=%u id=%s highlight=%u fields=%d,%d,%d",
                            i,identity,row[8],(int)nk2_read_le32(row+12),(int)nk2_read_le32(row+16),(int)nk2_read_le32(row+20));
    }
    o->results=true;
}
