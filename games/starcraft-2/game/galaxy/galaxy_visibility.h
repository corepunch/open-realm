/* Player-scoped visibility state is consumed by VisIsVisibleForPlayer. */
#ifndef SC2_GALAXY_VISIBILITY_H
#define SC2_GALAXY_VISIBILITY_H
#define SC2_MAX_VISION_REGIONS 256
typedef struct {
    bool used, enabled, revealer, permanent, exploration, explored, visible, check_cliff;
    int32_t player, region_handle;
    int32_t cliff_level;
    uint32_t expires_ms, generation, sequence;
    sc2Region_t area;
} sc2VisionRegion_t;

static sc2VisionRegion_t sc2_vision_regions[SC2_MAX_VISION_REGIONS];
static bool sc2_visibility_enabled[2] = { true, true };
static int32_t sc2_vision_last;
static uint32_t sc2_vision_sequence;

static void sc2_visibility_reset(void) {
    memset(sc2_vision_regions,0,sizeof(sc2_vision_regions));
    sc2_visibility_enabled[0]=sc2_visibility_enabled[1]=true;
    sc2_vision_last=0; sc2_vision_sequence=0;
}
static int32_t sc2_vision_any_player(jass_t *j) {
    int32_t any=SC2_GALAXY_PLAYER_ANY_LEGACY;
    if (jass_globalinteger(j,"c_playerAny",&any) && (any<0 || any>=SC2_GALAXY_HOST_PLAYERS)) {
        jass_rterror(j,"c_playerAny is outside [0,31]"); return SC2_GALAXY_PLAYER_ANY_LEGACY;
    }
    return any;
}
static int32_t sc2_vision_player(jass_t *j, int arg, bool allow_any) {
    int32_t p=jass_checkinteger(j,arg), any=sc2_vision_any_player(j);
    if (jass_rterror_pending(j)) return -1;
    if (allow_any && p==any) return SC2_GALAXY_PLAYER_ANY_LEGACY;
    int limit=sc2_player_limit(j);
    if (jass_rterror_pending(j)) return -1;
    if (p<0 || p>=limit) { jass_rterror(j,"Visibility player is outside declared c_maxPlayers"); return -1; }
    return p;
}
static sc2VisionRegion_t *sc2_vision_revealer(jass_t *j, int arg) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,arg,"revealer");
    uint32_t slot=(uint32_t)h&0xffu, generation=(uint32_t)h>>8;
    if (!slot || slot>=SC2_MAX_VISION_REGIONS || !sc2_vision_regions[slot].used || !sc2_vision_regions[slot].revealer ||
        sc2_vision_regions[slot].generation!=generation) {
        jass_rterror(j,"Invalid Galaxy revealer"); return NULL;
    }
    return &sc2_vision_regions[slot];
}
static int32_t sc2_vision_region_slot(jass_t *j) {
    for (int32_t i=1;i<SC2_MAX_VISION_REGIONS;i++) {
        sc2VisionRegion_t *r=&sc2_vision_regions[i];
        if (r->used && !r->permanent && (int32_t)(sc2_clock_ms[0]-r->expires_ms)>=0) r->used=false;
        if (!r->used) return i;
    }
    jass_rterror(j,"Galaxy visibility region capacity exceeded"); return 0;
}
static bool sc2_vision_area_visible(sc2VisionRegion_t const *state, int32_t player, sc2GPoint_t point, uint32_t now) {
    if (!state->used || !state->enabled || !state->visible || (state->player!=player && state->player!=SC2_GALAXY_PLAYER_ANY_LEGACY)) return false;
    if (!state->permanent && (int32_t)(now-state->expires_ms)>=0) return false;
    if (state->check_cliff) { int32_t level; if (!sc2_galaxy_cliff_level || !sc2_galaxy_cliff_level(point.x,point.y,&level) || level!=state->cliff_level) return false; }
    return sc2_region_has_point(&state->area,point);
}
static bool sc2_vision_area_explored(sc2VisionRegion_t const *state, int32_t player, sc2GPoint_t point) {
    if (!state->used || !state->enabled || !state->exploration || state->visible || state->revealer ||
        (state->player!=player && state->player!=SC2_GALAXY_PLAYER_ANY_LEGACY) || !sc2_region_has_point(&state->area,point)) return false;
    if (state->check_cliff) { int32_t level; if (!sc2_galaxy_cliff_level || !sc2_galaxy_cliff_level(point.x,point.y,&level) || level!=state->cliff_level) return false; }
    return true;
}
static bool sc2_vision_cliff_level(jass_t *j, sc2Region_t const *region, bool check, int32_t *level) {
    *level=0;
    if (!check) return true;
    sc2GPoint_t center;
    if (!sc2_region_center(region,&center) || !sc2_galaxy_cliff_level || !sc2_galaxy_cliff_level(center.x,center.y,level)) {
        jass_rterror(j,"Visibility cliff checking requires authored cliff-level map data"); return false;
    }
    return true;
}

static uint32_t sc2_VisEnable(jass_t *j) {
    int type=jass_checkinteger(j,1);
    if (type<0 || type>1) { jass_rterror(j,"VisEnable supports only c_visTypeMask/c_visTypeFog"); return 0; }
    sc2_visibility_enabled[type]=jass_checkboolean(j,2); return 0;
}
static uint32_t sc2_VisIsEnabled(jass_t *j) {
    int type=jass_checkinteger(j,1);
    if (type<0 || type>1) { jass_rterror(j,"VisIsEnabled supports only c_visTypeMask/c_visTypeFog"); return jass_pushboolean(j,false); }
    return jass_pushboolean(j,sc2_visibility_enabled[type]);
}
static uint32_t sc2_VisIsVisibleForPlayer(jass_t *j) {
    int player=sc2_vision_player(j,1,false); sc2GPoint_t *point=sc2_point(j,2);
    if (jass_rterror_pending(j) || !point) return jass_pushboolean(j,false);
    if (!sc2_visibility_enabled[0]) return jass_pushboolean(j,true);
    sc2VisionRegion_t const *latest_exploration=NULL;
    for (int i=1;i<SC2_MAX_VISION_REGIONS;i++)
        if (sc2_vision_area_visible(&sc2_vision_regions[i],player,*point,sc2_clock_ms[0])) return jass_pushboolean(j,true);
    if (!sc2_visibility_enabled[1])
        for (int i=1;i<SC2_MAX_VISION_REGIONS;i++)
            if (sc2_vision_area_explored(&sc2_vision_regions[i],player,*point) &&
                (!latest_exploration || sc2_vision_regions[i].sequence>latest_exploration->sequence)) latest_exploration=&sc2_vision_regions[i];
    return jass_pushboolean(j,latest_exploration && latest_exploration->explored);
}
static uint32_t sc2_VisRevealArea(jass_t *j) {
    int player=sc2_vision_player(j,1,true); sc2Region_t *region=sc2_region(j,2);
    float duration=jass_checknumber(j,3);
    bool check_cliff=jass_checkboolean(j,4); int32_t cliff_level=0;
    if (jass_rterror_pending(j) || !region) return 0;
    if (!isfinite(duration) || duration<0.0f || duration>2147483.0f) { jass_rterror(j,"VisRevealArea duration outside supported range"); return 0; }
    if (!sc2_vision_cliff_level(j,region,check_cliff,&cliff_level)) return 0;
    int32_t slot=sc2_vision_region_slot(j); if (!slot) return 0;
    uint32_t duration_ms=(uint32_t)ceilf(duration*1000.0f);
    uint32_t generation=sc2_vision_regions[slot].generation;
    sc2_vision_regions[slot]=(sc2VisionRegion_t){ .used=true,.enabled=true,.visible=true,.player=player,.area=*region,.generation=generation,.sequence=++sc2_vision_sequence,
        .check_cliff=check_cliff,.cliff_level=cliff_level,.permanent=duration==0.0f,.expires_ms=sc2_clock_ms[0]+duration_ms };
    return 0;
}
static uint32_t sc2_VisExploreArea(jass_t *j) {
    int player=sc2_vision_player(j,1,true); sc2Region_t *region=sc2_region(j,2); bool explored=jass_checkboolean(j,3);
    bool check_cliff=jass_checkboolean(j,4); int32_t cliff_level=0;
    if (jass_rterror_pending(j) || !region) return 0;
    if (!sc2_vision_cliff_level(j,region,check_cliff,&cliff_level)) return 0;
    int32_t slot=sc2_vision_region_slot(j); if (!slot) return 0;
    uint32_t generation=sc2_vision_regions[slot].generation;
    sc2_vision_regions[slot]=(sc2VisionRegion_t){.used=true,.enabled=true,.exploration=true,.explored=explored,.player=player,.area=*region,.generation=generation,.sequence=++sc2_vision_sequence,
        .check_cliff=check_cliff,.cliff_level=cliff_level,.permanent=true};
    return 0;
}
static uint32_t sc2_VisRevealerCreate(jass_t *j) {
    int player=sc2_vision_player(j,1,true); sc2Region_t *region=sc2_region(j,2);
    if (jass_rterror_pending(j) || !region) return jass_pushnullhandle(j,"revealer");
    int32_t slot=sc2_vision_region_slot(j); if (!slot) return jass_pushnullhandle(j,"revealer");
    uint32_t generation=sc2_vision_regions[slot].generation+1;
    if (!generation || generation>0x7fffffu) generation=1;
    sc2_vision_regions[slot]=(sc2VisionRegion_t){.used=true,.enabled=true,.revealer=true,.visible=true,.player=player,
        .region_handle=(int32_t)(uintptr_t)jass_checkhandle(j,2,"region"),.area=*region,.permanent=true,.generation=generation,.sequence=++sc2_vision_sequence};
    int32_t handle=(int32_t)((generation<<8)|(uint32_t)slot);
    sc2_vision_last=handle;
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)(uint32_t)handle,"revealer");
}
static uint32_t sc2_VisRevealerLastCreated(jass_t *j) {
    if (sc2_vision_last<=0) return jass_pushnullhandle(j,"revealer");
    uint32_t slot=(uint32_t)sc2_vision_last&0xffu, generation=(uint32_t)sc2_vision_last>>8;
    return slot && slot<SC2_MAX_VISION_REGIONS && sc2_vision_regions[slot].used && sc2_vision_regions[slot].revealer && sc2_vision_regions[slot].generation==generation ?
        jass_pushlighthandle(j,(handle_t)(uintptr_t)(uint32_t)sc2_vision_last,"revealer") : jass_pushnullhandle(j,"revealer");
}
static uint32_t sc2_VisRevealerDestroy(jass_t *j) {
    sc2VisionRegion_t *r=sc2_vision_revealer(j,1); if (r) { uint32_t slot=(uint32_t)(uintptr_t)jass_checkhandle(j,1,"revealer")&0xffu; uint32_t handle=sc2_vision_regions[slot].generation<<8|slot; r->used=false; if (sc2_vision_last==(int32_t)handle) sc2_vision_last=0; } return 0;
}
static uint32_t sc2_VisRevealerEnable(jass_t *j) {
    sc2VisionRegion_t *r=sc2_vision_revealer(j,1); if (r) r->enabled=jass_checkboolean(j,2); return 0;
}
static uint32_t sc2_VisRevealerUpdate(jass_t *j) {
    sc2VisionRegion_t *r=sc2_vision_revealer(j,1); if (!r) return 0;
    if (r->region_handle<=0 || r->region_handle>=sc2_region_n) { jass_rterror(j,"VisRevealerUpdate region no longer exists"); return 0; }
    sc2Region_t updated=sc2_regions[r->region_handle]; int32_t cliff_level=r->cliff_level;
    if (r->check_cliff && !sc2_vision_cliff_level(j,&updated,true,&cliff_level)) return 0;
    r->area=updated; r->cliff_level=cliff_level;
    return 0;
}

#endif
