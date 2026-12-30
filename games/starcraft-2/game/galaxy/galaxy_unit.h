#include "games/starcraft-2/common/sc2_coords.h"
#include "games/starcraft-2/common/sc2_target_filter.h"

/* galaxy_unit.h — unit, unitgroup, and unittype natives */

#define MAX_GALAXY_UNITS   4096
#define MAX_CARGO_PER_UNIT 16
/* Bit flag ORed into a unitgroup handle to mark it as a cargo-group reference.
 * The lower bits encode the transport unit handle (max 256, well below 0x40000000). */
#define CARGO_GROUP_FLAG   ((int32_t)0x40000000)
#define MAX_UNIT_ORDERS    8   /* enough for generated cutscene queues */
#define SC2_CARGO_DROP_SPACING 1.1f  /* map units; separates the two-row cinematic unload formation */

void *sc2_gunits[MAX_GALAXY_UNITS];
uint32_t sc2_gunit_n;
int32_t  sc2_last_unit_handle;
static float sc2_ux[MAX_GALAXY_UNITS], sc2_uy[MAX_GALAXY_UNITS];
static uint8_t sc2_uxy_set[MAX_GALAXY_UNITS];
static void sc2_ev_spatial(jass_t *j, int32_t unit, float ox, float oy, float nx, float ny);
static void sc2_ev_note_xy(int32_t h, float x, float y) {
    if (h <= 0 || h > MAX_GALAXY_UNITS) return;
    sc2_ux[h - 1] = x; sc2_uy[h - 1] = y; sc2_uxy_set[h - 1] = 1;
}

typedef struct { char ability[64]; float x, y; int32_t order_h; bool started; } sc2GUnitOrder_t;
static int32_t sc2_gcargo[MAX_GALAXY_UNITS][MAX_CARGO_PER_UNIT];
static int32_t sc2_gcargo_n[MAX_GALAXY_UNITS];
static int32_t sc2_gtransport[MAX_GALAXY_UNITS]; /* carrying unit handle while loaded; 0 once unloaded */
static int32_t sc2_last_cargo_handle;
static sc2GUnitOrder_t sc2_uorders[MAX_GALAXY_UNITS][MAX_UNIT_ORDERS];
static int32_t sc2_uorder_n[MAX_GALAXY_UNITS];

static int32_t sc2_last_unit_group;
static handle_t sc2_unitref_vars[256];
static uint32_t sc2_unitref_var_n;
static bool sc2_unitref_null_variable_invalid;
static void sc2_unitref_reset(void) { memset(sc2_unitref_vars, 0, sizeof(sc2_unitref_vars)); sc2_unitref_var_n = 0; sc2_unitref_null_variable_invalid = false; }
static int32_t sc2_unitref_var(jass_t *j, cstring_t name) {
    handle_t ref = jass_globalref(j, name, "unit");
    if (!ref) { char error[256]; snprintf(error,sizeof(error),"UnitRefFromVariable requires an existing unit variable '%s'",name ? name : "(null)"); jass_rterror(j,error); return 0; }
    for (uint32_t i = 0; i < sc2_unitref_var_n; i++) if (sc2_unitref_vars[i] == ref) return -(int32_t)(i + 1);
    if (sc2_unitref_var_n == sizeof(sc2_unitref_vars) / sizeof(*sc2_unitref_vars)) { jass_rterror(j, "Galaxy unitref variable table full"); return 0; }
    sc2_unitref_vars[sc2_unitref_var_n] = ref;
    return -(int32_t)(++sc2_unitref_var_n);
}
static int32_t sc2_unitref_resolve(jass_t *j, int32_t ref) {
    if (ref >= 0) return ref;
    uint32_t i = (uint32_t)(-ref - 1);
    if (i >= sc2_unitref_var_n) return 0;
    handle_t unit = jass_globalhandlefromref(j, sc2_unitref_vars[i], "unit");
    return unit ? (int32_t)(uintptr_t)unit : sc2_unitref_null_variable_invalid ? -1 : 0;
}
static int32_t sc2_unit_register(jass_t *j, void *ent) {
    if (!ent) return 0;
    for (uint32_t i=0; i<sc2_gunit_n; i++) if (sc2_gunits[i] == ent) return i+1;
    if (sc2_gunit_n == MAX_GALAXY_UNITS) { jass_rterror(j,"Galaxy unit handle table full"); return 0; }
    sc2_gunits[sc2_gunit_n++] = ent; return sc2_gunit_n;
}
static bool sc2_unit_location_handle(int32_t h, sc2GPoint_t *p) {
    if (h <= 0 || h > sc2_gunit_n || !sc2_gunits[h-1] || !sc2_galaxy_unit_location) return false;
    return sc2_galaxy_unit_location(sc2_gunits[h-1],&p->x,&p->y,&p->height,&p->facing);
}

/* UnitCreate: resolve unit model from catalog, spawn at point position. */
static uint32_t sc2_UnitCreate(jass_t *j) {
    int32_t   count  = jass_checkinteger(j, 1);
    cstring_t type   = jass_checkstring(j, 2);
    int32_t   style  = jass_checkinteger(j, 3);
    int32_t   player = jass_checkinteger(j, 4);
    int32_t   pt_h   = (int32_t)(uintptr_t)jass_checkhandle(j, 5, "point");
    float  angle  = SC2_FacingRadians(jass_checknumber(j, 6));
    float  x = 0.0f, y = 0.0f;
    if (pt_h > 0 && pt_h < sc2_gpoint_n) { x = sc2_gpoints[pt_h].x; y = sc2_gpoints[pt_h].y; }
    int32_t group = 0, last_handle = 0;
    if (jass_rterror_pending(j)) return jass_pushnullhandle(j,"unitgroup");
    if (count < 0) { jass_rterror(j, "UnitCreate count cannot be negative"); return jass_pushnullhandle(j,"unitgroup"); }
    if (style) { jass_rterror(j, "UnitCreate nonzero create-style flags are unsupported"); return jass_pushnullhandle(j,"unitgroup"); }
    if ((uint32_t)count > MAX_GALAXY_UNITS - sc2_gunit_n) {
        jass_rterror(j, "UnitCreate count exceeds available Galaxy unit handles");
        return jass_pushnullhandle(j,"unitgroup");
    }
    group = sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    sc2_last_unit_group = group;
    sc2_last_unit_handle = 0;
    if (!group) return jass_pushnullhandle(j,"unitgroup");
    for (int32_t i = 0; i < count; i++) {
        void *ent;
        if (sc2_gunit_n >= MAX_GALAXY_UNITS) {
            jass_rterror(j, "UnitCreate exhausted Galaxy unit handles during nested creation");
            break;
        }
        if (!sc2_galaxy_on_unit_create) {
            jass_rterror(j, "UnitCreate game callback is unavailable");
            break;
        }
        ent = sc2_galaxy_on_unit_create(type ? type : "", (int)player, x, y, angle);
        if (!ent) {
            jass_rterror(j, "UnitCreate could not create unit type");
            break;
        }
        int32_t handle = sc2_unit_register(j,ent);
        if (!handle) {
            if (sc2_galaxy_unit_remove) sc2_galaxy_unit_remove(ent);
            break;
        }
        sc2_group_append(j,&sc2_unit_groups[group],handle);
        last_handle = handle;
        sc2_last_unit_group = group;
        sc2_last_unit_handle = last_handle;
        if (jass_rterror_pending(j)) break;
        sc2_ev_note_xy(handle, x, y);
        /* Creation is its own event; EventUnit and EventUnitCreatedUnit are the new unit. */
        sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_CREATED, .unit = handle, .created = handle, .player = player });
        /* Nested creation owns the last-created globals only while its callback is active. */
        sc2_last_unit_group = group;
        sc2_last_unit_handle = last_handle;
        if (jass_rterror_pending(j)) break;
    }
    return jass_pushlighthandle(j, (handle_t)(uintptr_t)group, "unitgroup");
}

static uint32_t sc2_UnitLastCreated(jass_t *j) {
    return sc2_last_unit_handle ?
        jass_pushlighthandle(j, (handle_t)(uintptr_t)sc2_last_unit_handle, "unit") :
        jass_pushnullhandle(j, "unit");
}
static uint32_t sc2_UnitLastCreatedGroup(jass_t *j) {
    return sc2_last_unit_group ? jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_last_unit_group,"unitgroup") : jass_pushnullhandle(j,"unitgroup");
}
static void *sc2_ent_from_handle(jass_t *j, int idx) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, idx, "unit");
    return (h > 0 && h <= (int32_t)sc2_gunit_n) ? sc2_gunits[h - 1] : NULL;
}

static sc2UnitState_t *sc2_unit_data(jass_t *j, void *ent) {
    sc2UnitState_t *u = ent && sc2_galaxy_unit_state ? sc2_galaxy_unit_state(ent) : NULL;
    if (ent && !u) jass_rterror(j,"Galaxy unit state callback unavailable");
    return u;
}
static sc2UnitState_t *sc2_unit_state_maybe(void *ent) {
    return ent && sc2_galaxy_unit_state ? sc2_galaxy_unit_state(ent) : NULL;
}
static bool sc2_unit_handle_live(int32_t h);
static bool sc2_group_is_idle(int32_t h);
static void sc2_unit_changed(jass_t *j, void *ent) {
    if (ent && sc2_galaxy_unit_changed) sc2_galaxy_unit_changed(ent);
    else if (ent) jass_rterror(j,"Galaxy unit lifecycle callback unavailable");
}
static uint32_t sc2_UnitSetOwner(jass_t *j) {
    void *ent = sc2_ent_from_handle(j,1); int player = sc2_player_index(j,2); bool color = jass_checkboolean(j,3);
    if (ent && !sc2_galaxy_unit_set_owner) jass_rterror(j,"Galaxy owner callback unavailable");
    if (ent) {
        int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j,1,"unit");
        int old_player = sc2_ev_owner(h);
        sc2_galaxy_unit_set_owner(ent,player,color);
        int new_player = sc2_ev_owner(h);
        if (old_player != new_player) {
            sc2GalaxyEvent_t event = { .player = new_player };
            event.data.trigger.unit = h; event.data.trigger.player = new_player;
            event.data.trigger.value = old_player; event.data.trigger.value2 = new_player;
            galaxy_emit_event(j, SC2_GALAXY_EVENT_TRIGGER_UNIT_CHANGE_OWNER, &event);
        }
    }
    return 0;
}
static uint32_t sc2_unit_life(jass_t *j, bool revive) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); void *ent = sc2_ent_from_handle(j,1);
    sc2UnitState_t *u = sc2_unit_data(j,ent);
    if (!u) return 0;
    float old = SC2_UnitProperty(u, 0); bool was_alive = SC2_UnitAlive(u);
    SC2_UnitSetProperty(u, 0, revive ? u->vitals[0].max_value : 0); sc2_uorder_n[h-1]=0; sc2_unit_changed(j,ent);
    /* Life is a property event, then death or revival is its own event so each callback sees its response.
     * Killing a dead unit or reviving a live one changes nothing and publishes nothing. */
    if (SC2_UnitProperty(u, 0) != old)
        sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_PROP, .unit = h, .player = sc2_ev_owner(h), .ival = 0 });
    if (was_alive != SC2_UnitAlive(u))
        sc2_ev_emit(j, (sc2evresp_t){ .type = revive ? SC2_EV_REVIVE : SC2_EV_DIED, .unit = h, .player = sc2_ev_owner(h) });
    return 0;
}
static uint32_t sc2_UnitKill(jass_t *j) { return sc2_unit_life(j,false); }
static uint32_t sc2_UnitRevive(jass_t *j) { return sc2_unit_life(j,true); }
/* UnitTransformUnit — change a live unit to a new catalog type; vital percentages are preserved. */
static uint32_t sc2_UnitTransformUnit(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); cstring_t type=jass_checkstring(j,2);
    bool ok=ent && sc2_galaxy_unit_transform && sc2_galaxy_unit_transform(ent,type);
    return jass_pushboolean(j,ok);
}
static uint32_t sc2_UnitRemove(jass_t *j) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); void *ent = sc2_ent_from_handle(j,1);
    if (!ent) return 0;
    sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_REMOVED, .unit = h, .player = sc2_ev_owner(h) });
    if (!sc2_galaxy_unit_remove) { jass_rterror(j,"Galaxy removal callback unavailable"); return 0; }
    sc2_galaxy_unit_remove(ent); sc2_gunits[h-1]=NULL; sc2_uorder_n[h-1]=0;
    for (int i=1;i<sc2_unit_group_n;i++) sc2_group_remove(&sc2_unit_groups[i],h);
    for (uint32_t i=0;i<sc2_gunit_n;i++) for (int32_t k=0;k<sc2_gcargo_n[i];k++) if (sc2_gcargo[i][k]==h) {
        memmove(sc2_gcargo[i]+k,sc2_gcargo[i]+k+1,(--sc2_gcargo_n[i]-k)*sizeof(int32_t)); break;
    }
    sc2_gcargo_n[h-1]=0; sc2_gtransport[h-1]=0;
    return 0;
}
static uint32_t sc2_unit_location_result(jass_t *j, int field) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); sc2GPoint_t p={0};
    if (!sc2_unit_location_handle(h,&p)) {
        if (sc2_ent_from_handle(j,1)) jass_rterror(j,"Galaxy unit location unavailable");
        return field == 0 ? jass_pushnullhandle(j,"point") : jass_pushnumber(j,0);
    }
    return field == 0 ? sc2_point_result(j,p) : jass_pushnumber(j,field == 1 ? p.height : p.facing);
}
static uint32_t sc2_UnitGetPosition(jass_t *j) { return sc2_unit_location_result(j,0); }
static uint32_t sc2_UnitGetHeight(jass_t *j) { return sc2_unit_location_result(j,1); }
static uint32_t sc2_UnitGetFacing(jass_t *j) { return sc2_unit_location_result(j,2); }
static uint32_t sc2_UnitGetGoalPosition(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit");
    if (h<=0 || h>(int32_t)sc2_gunit_n || !sc2_gunits[h-1] || !sc2_uorder_n[h-1]) return sc2_unit_location_result(j,0);
    sc2GUnitOrder_t const *order=&sc2_uorders[h-1][0];
    if (order->order_h>0 && order->order_h<sc2_gorder_n) {
        sc2GOrder_t const *native_order=&sc2_gorders[order->order_h];
        if (native_order->target_type==2) {
            sc2GPoint_t p; if (sc2_unit_location_handle(native_order->unit_h,&p)) return sc2_point_result(j,p);
        }
    }
    return sc2_point_result(j,(sc2GPoint_t){.x=order->x,.y=order->y});
}
static uint32_t sc2_UnitGetType(jass_t *j) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1)); return jass_pushstring(j,u ? u->type : "");
}
static uint32_t sc2_UnitFromId(jass_t *j) {
    uint32_t id=jass_checkinteger(j,1);
    if (!sc2_galaxy_unit_from_id) { jass_rterror(j,"Galaxy map-unit lookup unavailable"); return 0; }
    int32_t h=sc2_unit_register(j,sc2_galaxy_unit_from_id(id));
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"unit");
}
static uint32_t sc2_unit_set_property(jass_t *j, bool integral) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit");
    void *ent=sc2_ent_from_handle(j,1); sc2UnitState_t *u=sc2_unit_data(j,ent);
    int prop=sc2_checked_index(j,2,47); float value=integral ? jass_checkinteger(j,3) : jass_checknumber(j,3);
    if (prop>=31 && prop<=34) { jass_rterror(j,"Carried resource properties are read-only harvest state"); return 0; }
    if (prop==35 || prop==36 || prop==37 || prop==46) { jass_rterror(j,"Unit property is read-only or unavailable from retail data"); return 0; }
    float old=u ? SC2_UnitProperty(u,prop) : 0;
    if (u && !SC2_UnitSetProperty(u,prop,value)) { jass_rterror(j,"Unit property is read-only or value is nonfinite"); return 0; }
    if (u) sc2_unit_changed(j,ent);
    if (u && SC2_UnitProperty(u,prop) != old)
        sc2_ev_emit(j,(sc2evresp_t){ .type=SC2_EV_PROP, .unit=h, .player=sc2_ev_owner(h), .ival=prop });
    return 0;
}
static uint32_t sc2_UnitSetPropertyFixed(jass_t *j) { return sc2_unit_set_property(j,false); }
static uint32_t sc2_UnitSetPropertyInt(jass_t *j) { return sc2_unit_set_property(j,true); }
static uint32_t sc2_unit_get_property(jass_t *j, bool integral) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1)); int prop=sc2_checked_index(j,2,47);
    if (prop==31 || prop==32) {
        bool current=jass_checkboolean(j,3);
        if (!current) {
            float value=u ? u->normal[prop] : 0;
            return integral ? jass_pushinteger(j,(int32_t)value) : jass_pushnumber(j,value);
        }
        bool harvesting=false; float carried=0;
        int resource=prop==31 ? SC2_TECH_RESOURCE_MINERALS : SC2_TECH_RESOURCE_VESPENE;
        if (!sc2_galaxy_unit_harvest || !sc2_galaxy_unit_harvest(sc2_ent_from_handle(j,1),resource,&harvesting,&carried)) {
            jass_rterror(j,"Carried resource callback unavailable"); carried=0;
        }
        return integral ? jass_pushinteger(j,(int32_t)carried) : jass_pushnumber(j,carried);
    }
    if (prop==33 || prop==34) { jass_rterror(j,"Carried resource selector has no corresponding retail resource kind"); return integral ? jass_pushinteger(j,0) : jass_pushnumber(j,0); }
    if (prop==37 || prop==46) { jass_rterror(j,"Unit property is unavailable from retail data"); return integral ? jass_pushinteger(j,0) : jass_pushnumber(j,0); }
    bool current=jass_checkboolean(j,3); float value=u ? (current ? SC2_UnitProperty(u,prop) : u->normal[prop]) : 0;
    return integral ? jass_pushinteger(j,(int32_t)value) : jass_pushnumber(j,value);
}
static uint32_t sc2_UnitGetPropertyFixed(jass_t *j) { return sc2_unit_get_property(j,false); }
static uint32_t sc2_UnitGetPropertyInt(jass_t *j) { return sc2_unit_get_property(j,true); }
static uint32_t sc2_UnitIsHarvesting(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); int resource=sc2_checked_index(j,2,SC2_TECH_RESOURCE_COUNT);
    bool harvesting=false; float carried=0;
    if (!ent || !sc2_galaxy_unit_harvest || !sc2_galaxy_unit_harvest(ent,resource,&harvesting,&carried)) {
        jass_rterror(j,"UnitIsHarvesting state callback unavailable"); return jass_pushboolean(j,false);
    }
    return jass_pushboolean(j,harvesting);
}
static uint32_t sc2_UnitSetCustomValue(jass_t *j) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1)); int index=sc2_checked_index(j,2,64);
    float value=jass_checknumber(j,3); if (u) u->custom[index]=value; return 0;
}
static uint32_t sc2_UnitGetCustomValue(jass_t *j) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1)); int index=sc2_checked_index(j,2,64);
    return jass_pushnumber(j,u ? u->custom[index] : 0);
}
static uint32_t sc2_UnitSetState(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); sc2UnitState_t *u=sc2_unit_data(j,ent);
    int state=sc2_checked_index(j,2,40); bool value=jass_checkboolean(j,3);
    bool readonly=state<=7 || (state>=13&&state<=15) || (state>=22&&state<=23) || state==28 || (state>=36&&state<=38);
    if (readonly) { jass_rterror(j,"Unit state is read-only"); return 0; }
    if (u) { if (value) u->states |= 1ull<<state; else u->states &= ~(1ull<<state); sc2_unit_changed(j,ent); }
    return 0;
}
static uint32_t sc2_UnitTestState(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); sc2UnitState_t *u=sc2_unit_data(j,ent); int state=sc2_checked_index(j,2,40);
    bool value=u && (u->states & (1ull<<state));
    if (state==22) value=u && !SC2_UnitAlive(u);
    if (state==15) value=ent && sc2_galaxy_unit_is_moving && !sc2_galaxy_unit_is_moving(ent) && !sc2_uorder_n[(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit")-1];
    if (state==14 || state==36) {
        int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); value=sc2_unit_handle_live(h) && sc2_gtransport[h-1]!=0;
    }
    if (state==37) value=false; /* player-transport cargo is not represented by the unit-transport bridge */
    /* Retail c_unitFlagAIChangeling is enum value 55. */
    if (state==38) value=u && sc2_galaxy_unit_test_flag && sc2_galaxy_unit_test_flag(u->type,SC2_GALAXY_UNIT_FLAG_AI_CHANGELING);
    return jass_pushboolean(j,value);
}
static uint32_t sc2_UnitPauseAll(jass_t *j) {
    bool pause=jass_checkboolean(j,1);
    for (uint32_t i=0;i<sc2_gunit_n;i++) if (sc2_gunits[i]) {
        sc2UnitState_t *u=sc2_unit_data(j,sc2_gunits[i]);
        if (u) { if (pause) u->states |= 1ull<<SC2_UNIT_PAUSED; else u->states &= ~(1ull<<SC2_UNIT_PAUSED); sc2_unit_changed(j,sc2_gunits[i]); }
    }
    return 0;
}

static uint32_t sc2_UnitSetPosition(jass_t *j) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, 1, "unit");
    void *ent = sc2_ent_from_handle(j, 1);
    int32_t pt_h = (int32_t)(uintptr_t)jass_checkhandle(j, 2, "point");
    float ox = 0, oy = 0, nx, ny;
    bool had = h > 0 && h <= MAX_GALAXY_UNITS && sc2_uxy_set[h - 1];
    sc2GPoint_t loc;
    if (had) { ox = sc2_ux[h - 1]; oy = sc2_uy[h - 1]; }
    if (ent && sc2_galaxy_unit_set_position && pt_h > 0 && pt_h < sc2_gpoint_n)
        sc2_galaxy_unit_set_position(ent, sc2_gpoints[pt_h].x, sc2_gpoints[pt_h].y, NAN);
    if (sc2_unit_location_handle(h, &loc)) { nx = loc.x; ny = loc.y; }
    else if (pt_h > 0 && pt_h < sc2_gpoint_n) { nx = sc2_gpoints[pt_h].x; ny = sc2_gpoints[pt_h].y; }
    else return jass_pushnull(j);
    if (had && (nx != ox || ny != oy)) sc2_ev_spatial(j, h, ox, oy, nx, ny);
    sc2_ev_note_xy(h, nx, ny);
    return jass_pushnull(j);
}

static uint32_t sc2_UnitSetFacing(jass_t *j) {
    void *ent = sc2_ent_from_handle(j, 1);
    float ang = jass_checknumber(j, 2);
    if (ent && sc2_galaxy_unit_set_position) {
        /* Re-use set_position with NaN for x/y to indicate facing-only update.
         * g_sc2.c checks for this sentinel and only updates the angle. */
        sc2_galaxy_unit_set_position(ent, 0.0f/0.0f, 0.0f/0.0f, SC2_FacingRadians(ang));
    }
    return jass_pushnull(j);
}

static uint32_t sc2_UnitGetOwner(jass_t *j) {
    void *ent = sc2_ent_from_handle(j, 1);
    return jass_pushinteger(j, ent && sc2_galaxy_unit_owner ? sc2_galaxy_unit_owner(ent) : 0);
}
static uint32_t sc2_UnitSetHeight(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1);
    float world_z=jass_checknumber(j,2), duration=jass_checknumber(j,3);
    if (!isfinite(world_z) || !isfinite(duration) || duration<0.0f) {
        jass_rterror(j,"UnitSetHeight requires finite world height and nonnegative duration"); return 0;
    }
    if (ent) {
        if (!sc2_galaxy_unit_set_height) jass_rterror(j,"Galaxy world-height callback unavailable");
        else sc2_galaxy_unit_set_height(ent,world_z,duration);
    }
    return 0;
}
static uint32_t sc2_UnitSetScale(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); float x=jass_checknumber(j,2), y=jass_checknumber(j,3), z=jass_checknumber(j,4);
    if (!isfinite(x)||!isfinite(y)||!isfinite(z)||x<=0.0f||y<=0.0f||z<=0.0f) {
        jass_rterror(j,"UnitSetScale requires finite positive scale values"); return 0;
    }
    if (fabsf(x-y)>0.0001f || fabsf(x-z)>0.0001f) { jass_rterror(j,"Nonuniform unit scale is not represented by the SC2 entity snapshot"); return 0; }
    if (ent && sc2_galaxy_unit_set_scale) sc2_galaxy_unit_set_scale(ent,x);
    else if (ent) jass_rterror(j,"Galaxy unit scale callback unavailable");
    return 0;
}
static uint32_t sc2_UnitSetCursor(jass_t *j)            { (void)j; return jass_pushnull(j); }
static uint32_t sc2_UnitIsAlive(jass_t *j) {
    void *ent = sc2_ent_from_handle(j, 1);
    return jass_pushboolean(j, ent && (!sc2_galaxy_unit_is_alive || sc2_galaxy_unit_is_alive(ent)));
}
static uint32_t sc2_UnitIsValid(jass_t *j) {
    void *ent = sc2_ent_from_handle(j, 1);
    return jass_pushboolean(j, ent != NULL);
}
static uint32_t sc2_UnitXPTotal(jass_t *j) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1));
    return jass_pushnumber(j,u ? u->xp : 0.0f);
}
static uint32_t sc2_UnitLevel(jass_t *j) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1));
    return jass_pushinteger(j,u ? (int32_t)u->level : 0);
}
static uint32_t sc2_UnitWaitUntilIdle(jass_t *j);
static bool sc2_issue_unit_order(jass_t *j,int32_t unit_h,int32_t order_h,int32_t queue) {
    if (order_h <= 0 || order_h >= sc2_gorder_n)
        return false;
    sc2GOrder_t *ord = &sc2_gorders[order_h];
    int32_t  ac_h = ord->abilcmd_h;
    int32_t  pt_h = ord->pt_h;
    float tx   = (pt_h > 0 && pt_h < sc2_gpoint_n) ? sc2_gpoints[pt_h].x : 0.0f;
    float ty   = (pt_h > 0 && pt_h < sc2_gpoint_n) ? sc2_gpoints[pt_h].y : 0.0f;
    char const *ability = (ac_h > 0 && ac_h < sc2_gabilcmd_n)
                          ? sc2_gabilcmds[ac_h].ability : "move";
    if (unit_h <= 0 || unit_h > (int32_t)sc2_gunit_n || (queue != 0 && queue != 1))
        return false;
    void *ent=sc2_gunits[unit_h-1];
    if (!ent || (sc2_galaxy_unit_is_alive && !sc2_galaxy_unit_is_alive(ent))) return false;
    if (ord->target_type==2) {
        sc2GPoint_t p; if (!sc2_unit_location_handle(ord->unit_h,&p)) return false;
        tx=p.x; ty=p.y;
    }
    if (ord->flags) { fprintf(stderr,"SC2 UnitIssueOrder: order flags 0x%x are not supported by movement\n",ord->flags); return false; }
    if (strcmp(ability,"move") && strcmp(ability,"SpecOpsDropshipTransport")) {
        fprintf(stderr,"SC2 UnitIssueOrder: ability '%s' is not implemented\n",ability); return false;
    }
    if (ord->target_type==0) { fprintf(stderr,"SC2 UnitIssueOrder: movement needs a target\n"); return false; }
    bool was_idle = sc2_uorder_n[unit_h - 1] == 0;
    if (queue == 0) sc2_uorder_n[unit_h - 1] = 0;
    int32_t *count = &sc2_uorder_n[unit_h - 1];
    if (*count >= MAX_UNIT_ORDERS) {
        fprintf(stderr, "UnitIssueOrder: queue full for unit %ld\n", (long)unit_h);
        return false;
    }
    sc2GUnitOrder_t *queued = &sc2_uorders[unit_h - 1][(*count)++];
    snprintf(queued->ability, sizeof(queued->ability), "%s", ability);
    queued->x = tx;
    queued->y = ty;
    queued->order_h = order_h;
    queued->started = false;
#ifdef SC2_DEBUG_CUTSCENE
    fprintf(stderr, "UnitIssueOrder: unit=%ld ability=%s target=(%.1f,%.1f) queue=%ld depth=%ld\n",
            (long)unit_h, ability, tx, ty, (long)queue, (long)*count);
#endif
    if (was_idle)
        sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_IDLE, .unit = unit_h, .player = sc2_ev_owner(unit_h), .ival = 0 });
    sc2evresp_t ev = { .type = SC2_EV_ORDER, .unit = unit_h, .player = sc2_ev_owner(unit_h), .order = order_h,
        .abil = ac_h, .target = ord->target_type == 2 ? ord->unit_h : 0 };
    if (ord->target_type == 1 && pt_h > 0) { ev.x = tx; ev.y = ty; ev.has_point = true; }
    sc2_ev_emit(j, ev);
    return true;
}
static uint32_t sc2_UnitIssueOrder(jass_t *j) {
    int32_t u=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"), o=(int32_t)(uintptr_t)jass_checkhandle(j,2,"order");
    return jass_pushboolean(j,sc2_issue_unit_order(j,u,o,jass_checkinteger(j,3)));
}

static uint32_t sc2_UnitCargoCreate(jass_t *j) {
    int32_t   t_h  = (int32_t)(uintptr_t)jass_checkhandle(j, 1, "unit");
    cstring_t type = jass_checkstring(j, 2);
    int32_t   cnt  = jass_checkinteger(j, 3);
    void *transport = t_h > 0 && t_h <= (int32_t)sc2_gunit_n ? sc2_gunits[t_h - 1] : NULL;
    if (!transport || !sc2_galaxy_unit_owner) {
        fprintf(stderr, "UnitCargoCreate: transport %ld or owner callback unavailable\n", (long)t_h);
        return jass_pushnullhandle(j, "unit");
    }
    /* Cargo inherits its transport's owner; neutral cargo could never receive the user's orders. */
    int player = sc2_galaxy_unit_owner(transport);
    if (cnt < 1) cnt = 1;
    int32_t handle  = 0;
    for (int32_t i = 0; i < cnt && sc2_gunit_n < MAX_GALAXY_UNITS; i++) {
        void *ent = sc2_galaxy_on_unit_create ?
            sc2_galaxy_on_unit_create(type ? type : "", player, 0.0f, 0.0f, 0.0f) : NULL;
        if (!ent)
            fprintf(stderr, "sc2_UnitCargoCreate: on_unit_create returned NULL for type '%s' (%ld/%ld) — cargo unit will be invisible\n",
                    type ? type : "(null)", (long)(i + 1), (long)cnt);
        handle = (int32_t)(++sc2_gunit_n);
        sc2_gunits[handle - 1] = ent;
        sc2_last_cargo_handle  = handle;
        sc2_last_unit_handle   = handle;
        /* Loaded cargo rides at its transport, so the unload crossing starts there, not at the map origin. */
        sc2GPoint_t at;
        if (sc2_unit_location_handle(t_h, &at)) sc2_ev_note_xy(handle, at.x, at.y);
        sc2_gtransport[handle - 1] = t_h;
        sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_CREATED, .unit = handle, .created = handle, .player = player });
        sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_CARGO, .unit = t_h, .cargo = handle, .player = player, .ival = 1 });
        if (t_h > 0 && t_h <= MAX_GALAXY_UNITS) {
            int32_t ci = sc2_gcargo_n[t_h - 1];
            if (ci < MAX_CARGO_PER_UNIT)
                sc2_gcargo[t_h - 1][sc2_gcargo_n[t_h - 1]++] = handle;
        }
    }
    fprintf(stderr, "UnitCargoCreate: transport=%ld type=%s count=%ld\n",
            (long)t_h, type ? type : "(null)", (long)cnt);
    return handle ? jass_pushlighthandle(j, (handle_t)(uintptr_t)handle, "unit")
                  : jass_pushnullhandle(j, "unit");
}
static uint32_t sc2_UnitCargoLastCreated(jass_t *j) {
    return sc2_last_cargo_handle ?
        jass_pushlighthandle(j, (handle_t)(uintptr_t)sc2_last_cargo_handle, "unit") :
        jass_pushnullhandle(j, "unit");
}
static uint32_t sc2_UnitCargoGroup(jass_t *j) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, 1, "unit");
    if (h > 0 && h <= (int32_t)sc2_gunit_n)
        return jass_pushlighthandle(j,
            (handle_t)(uintptr_t)(CARGO_GROUP_FLAG | h), "unitgroup");
    return jass_pushnullhandle(j, "unitgroup");
}
static uint32_t sc2_UnitCargoLastCreatedGroup(jass_t *j){ return jass_pushnullhandle(j, "unitgroup"); }
/* UnitRef wraps a unit handle into a unitref (same pointer, different type name). */
static uint32_t sc2_UnitRefFromUnit(jass_t *j) {
    handle_t h = jass_checkhandle(j, 1, "unit");
    return h ? jass_pushlighthandle(j, h, "unitref") : jass_pushnullhandle(j, "unitref");
}
static uint32_t sc2_UnitRefFromVariable(jass_t *j) {
    cstring_t name = jass_checkstring(j, 1);
    int32_t ref = sc2_unitref_var(j, name);
    return ref ? jass_pushlighthandle(j, (handle_t)(uintptr_t)(uint32_t)ref, "unitref")
               : jass_pushnullhandle(j, "unitref");
}
static uint32_t sc2_UnitEventSetNullVariableInvalid(jass_t *j) {
    sc2_unitref_null_variable_invalid = jass_checkboolean(j, 1);
    return 0;
}
static uint32_t sc2_UnitRefToUnit(jass_t *j) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, 1, "unitref");
    h = sc2_unitref_resolve(j, h);
    return h > 0 ? jass_pushlighthandle(j, (handle_t)(uintptr_t)h, "unit") : jass_pushnullhandle(j, "unit");
}
static uint32_t sc2_UnitSetInfoText(jass_t *j)          { (void)j; return jass_pushnull(j); }
static uint32_t sc2_UnitClearInfoText(jass_t *j)        { (void)j; return jass_pushnull(j); }
static uint32_t sc2_UnitForceStatusBar(jass_t *j)       { (void)j; return jass_pushnull(j); }
static uint32_t sc2_UnitGetAttachmentPoint(jass_t *j)   { return jass_pushinteger(j, 0); }
static uint32_t sc2_UnitLoadModel(jass_t *j)            { (void)j; return jass_pushnull(j); }
static uint32_t sc2_UnitUnloadModel(jass_t *j)          { (void)j; return jass_pushnull(j); }
#include "galaxy_unitgroup.h"

static bool sc2_unit_handle_live(int32_t h) { return h > 0 && h <= (int32_t)sc2_gunit_n && sc2_gunits[h - 1]; }

/* Selection. Galaxy separates local and synchronous selection; this server has one authoritative
 * set per player, so a script's change is visible to the next query and reaches the client after the frame. */
static void sc2_unit_select(jass_t *j, int32_t h, int player, bool on) {
    if (!sc2_unit_handle_live(h)) return;
    if (!sc2_galaxy_unit_select) { jass_rterror(j,"Galaxy selection callback unavailable"); return; }
    sc2_galaxy_unit_select(sc2_gunits[h-1],player,on);
}
static uint32_t sc2_UnitSelect(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); int player=sc2_player_index(j,2);
    sc2_unit_select(j,h,player,jass_checkboolean(j,3)); return 0;
}
static uint32_t sc2_UnitGroupSelect(jass_t *j) {
    sc2GGroup_t *g=sc2_unit_group(j); int player=sc2_player_index(j,2); bool on=jass_checkboolean(j,3);
    if (g) for (int i=0;i<g->count;i++) sc2_unit_select(j,g->items[i],player,on);
    return 0;
}
static uint32_t sc2_UnitClearSelection(jass_t *j) {
    int player=sc2_player_index(j,1);
    for (int32_t h=1;h<=(int32_t)sc2_gunit_n;h++) sc2_unit_select(j,h,player,false);
    return 0;
}
static bool sc2_unit_is_selected(int32_t h, int player) {
    return sc2_unit_handle_live(h) && sc2_galaxy_unit_is_selected && sc2_galaxy_unit_is_selected(sc2_gunits[h-1],player);
}
static uint32_t sc2_UnitIsSelected(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit");
    return jass_pushboolean(j,sc2_unit_is_selected(h,sc2_player_index(j,2)));
}
static uint32_t sc2_UnitGroupSelected(jass_t *j) {
    int player=sc2_player_index(j,1); int32_t g=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (g) for (int32_t h=1;h<=(int32_t)sc2_gunit_n;h++) if (sc2_unit_is_selected(h,player)) sc2_group_append(j,&sc2_unit_groups[g],h);
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)g,"unitgroup");
}

/* Cargo membership. Space values need CAbilTransport data, which the catalog does not load yet. */
static uint32_t sc2_UnitCargo(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"), n=jass_checkinteger(j,2)-1;
    int32_t c=sc2_unit_handle_live(h) && n>=0 && n<sc2_gcargo_n[h-1] ? sc2_gcargo[h-1][n] : 0;
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)(sc2_unit_handle_live(c)?c:0),"unit");
}
static uint32_t sc2_UnitTransport(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"), t=sc2_unit_handle_live(h) ? sc2_gtransport[h-1] : 0;
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)(sc2_unit_handle_live(t)?t:0),"unit");
}
enum { SC2_CARGO_UNIT_COUNT=0, SC2_CARGO_POSITION=6 }; /* natives.galaxy c_unitCargoUnitCount, c_unitCargoPosition */
static uint32_t sc2_UnitCargoValue(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); int value=sc2_checked_index(j,2,7), result=0;
    if (!sc2_unit_handle_live(h)) return jass_pushinteger(j,0);
    if (value==SC2_CARGO_UNIT_COUNT) result=sc2_gcargo_n[h-1];
    else if (value==SC2_CARGO_POSITION) {
        int32_t t=sc2_gtransport[h-1];
        if (t) for (int32_t i=0;i<sc2_gcargo_n[t-1];i++) if (sc2_gcargo[t-1][i]==h) result=i+1;
    } else jass_rterror(j,"Cargo space values need CAbilTransport data, which is not loaded");
    return jass_pushinteger(j,result);
}

/* Order queue queries return the handles the script issued, so identity comparisons hold. Index 0 is the current order. */
static uint32_t sc2_UnitOrderCount(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit");
    return jass_pushinteger(j,sc2_unit_handle_live(h) ? sc2_uorder_n[h-1] : 0);
}
static uint32_t sc2_UnitOrder(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"), n=jass_checkinteger(j,2);
    int32_t o=sc2_unit_handle_live(h) && n>=0 && n<sc2_uorder_n[h-1] ? sc2_uorders[h-1][n].order_h : 0;
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)o,"order");
}
static uint32_t sc2_UnitOrderHasAbil(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); cstring_t abil=jass_checkstring(j,2);
    if (sc2_unit_handle_live(h) && abil) for (int32_t i=0;i<sc2_uorder_n[h-1];i++)
        if (!strcmp(sc2_uorders[h-1][i].ability,abil)) return jass_pushboolean(j,true);
    return jass_pushboolean(j,false);
}
static uint32_t sc2_UnitOrderIsAcquired(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"), index=jass_checkinteger(j,2);
    return jass_pushboolean(j,sc2_unit_handle_live(h) && index>=0 && index<sc2_uorder_n[h-1] && sc2_uorders[h-1][index].started);
}
static uint32_t sc2_UnitOrderIsValid(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"), order_h=(int32_t)(uintptr_t)jass_checkhandle(j,2,"order");
    if (!sc2_unit_handle_live(h) || order_h<=0 || order_h>=sc2_gorder_n) return jass_pushboolean(j,false);
    sc2UnitState_t *unit=sc2_unit_state_maybe(sc2_gunits[h-1]);
    sc2GOrder_t const *order=&sc2_gorders[order_h];
    if (!unit || !SC2_UnitAlive(unit) || (unit->states&(1ull<<SC2_UNIT_PAUSED))) return jass_pushboolean(j,false);
    if (order->abilcmd_h<=0 || order->abilcmd_h>=sc2_gabilcmd_n || order->flags || order->target_type==0) return jass_pushboolean(j,false);
    cstring_t ability=sc2_gabilcmds[order->abilcmd_h].ability;
    bool supported=!strcmp(ability,"move") || !strcmp(ability,"SpecOpsDropshipTransport");
    if (!supported) return jass_pushboolean(j,false);
    if (order->target_type==2 && !sc2_unit_handle_live(order->unit_h)) return jass_pushboolean(j,false);
    if (order->target_type==1 && (order->pt_h<=0 || order->pt_h>=sc2_gpoint_n)) return jass_pushboolean(j,false);
    return jass_pushboolean(j,true);
}
typedef struct { int32_t unit; bool idle; } sc2IdleWait_t;
typedef struct { int32_t group; int32_t wanted; bool idle; } sc2GroupIdleWait_t;
static bool sc2_unit_idle_wait(jass_t *vm, void *data) {
    sc2IdleWait_t *w=data;
    return !sc2_unit_handle_live(w->unit) || sc2_group_is_idle(w->unit)==w->idle;
}
static bool sc2_group_idle_wait(jass_t *vm, void *data) {
    sc2GroupIdleWait_t *w=data; sc2GGroup_t *g;
    if (w->group & CARGO_GROUP_FLAG) {
        static sc2GGroup_t cargo;
        int32_t u=w->group & ~CARGO_GROUP_FLAG;
        if (u<=0 || u>(int32_t)sc2_gunit_n) return true;
        cargo=(sc2GGroup_t){sc2_gcargo[u-1],sc2_gcargo_n[u-1],-1}; g=&cargo;
    } else g=w->group>0 && w->group<sc2_unit_group_n ? &sc2_unit_groups[w->group] : NULL;
    if (!g) return true;
    int32_t n=0; for (int i=0;i<g->count;i++) if (sc2_group_is_idle(g->items[i])==w->idle) n++;
    return n>=(w->wanted<g->count ? w->wanted : g->count);
}
static uint32_t sc2_UnitWaitUntilIdle(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit"); bool wanted=jass_checkboolean(j,2);
    if (!jass_isrunning(j)) { jass_rterror(j,"UnitWaitUntilIdle requires a running Galaxy coroutine"); return 0; }
    if (!sc2_unit_handle_live(h) || sc2_group_is_idle(h)==wanted) return 0;
    sc2IdleWait_t *wait=malloc(sizeof(*wait)); wait->unit=h; wait->idle=wanted;
    jass_waituntil(j,sc2_unit_idle_wait,wait,free);
    return 0;
}

static uint32_t sc2_UnitSetAIOption(jass_t *j) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1)); int option=sc2_checked_index(j,2,32);
    bool on=jass_checkboolean(j,3);
    if (u) { if (on) u->ai_options |= 1u<<option; else u->ai_options &= ~(1u<<option); }
    return 0;
}
static uint32_t sc2_UnitGetAIOption(jass_t *j) {
    sc2UnitState_t *u=sc2_unit_data(j,sc2_ent_from_handle(j,1)); int option=sc2_checked_index(j,2,32);
    return jass_pushboolean(j,u && (u->ai_options & (1u<<option)));
}
/* Speed goes back to the catalog value captured at spawn (property 20). */
static uint32_t sc2_UnitResetSpeed(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); sc2UnitState_t *u=sc2_unit_data(j,ent);
    if (u) { u->speed=u->normal[20]; sc2_unit_changed(j,ent); }
    return 0;
}
static void sc2_unit_team_color(jass_t *j, int index) {
    void *ent=sc2_ent_from_handle(j,1);
    if (!ent) return;
    if (!sc2_galaxy_unit_team_color) { jass_rterror(j,"Galaxy team-color callback unavailable"); return; }
    sc2_galaxy_unit_team_color(ent,index);
}
static uint32_t sc2_UnitSetTeamColorIndex(jass_t *j) { sc2_unit_team_color(j,sc2_player_index(j,2)); return 0; }
static uint32_t sc2_UnitResetTeamColorIndex(jass_t *j) { sc2_unit_team_color(j,-1); return 0; }
/* Liberty natives.galaxy declares no plane constants; later releases use c_planeGround 0 and c_planeAir 1. */
static uint32_t sc2_UnitTestPlane(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); int plane=sc2_checked_index(j,2,2);
    bool flying=ent && sc2_galaxy_unit_is_flying && sc2_galaxy_unit_is_flying(ent);
    return jass_pushboolean(j,ent && (plane==1)==flying);
}
static uint32_t sc2_UnitInventoryGroup(jass_t *j)        { return jass_pushnullhandle(j, "unitgroup"); }
static uint32_t sc2_UnitTechTreeBehaviorCount(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1);
    cstring_t id=jass_checkstring(j,2); int32_t mode=jass_checkinteger(j,3); uint32_t count=0;
    if (!ent) return jass_pushinteger(j,0);
    if (!SC2_TechTreeUnitBehaviorCount(ent,id,mode,&count)) {
        jass_rterror(j,"UnitTechTreeBehaviorCount query is unavailable or invalid");
        return jass_pushinteger(j,0);
    }
    return jass_pushinteger(j,(int32_t)count);
}
static uint32_t sc2_UnitTechTreeUnitCount(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); cstring_t id=jass_checkstring(j,2); int32_t mode=jass_checkinteger(j,3);
    int player=ent && sc2_galaxy_unit_owner ? sc2_galaxy_unit_owner(ent) : -1;
    return jass_pushinteger(j,player>=0 ? (int32_t)SC2_TechTreeUnitCount((uint32_t)player,id,mode) : 0);
}
static uint32_t sc2_UnitTechTreeUpgradeCount(jass_t *j) {
    void *ent=sc2_ent_from_handle(j,1); cstring_t id=jass_checkstring(j,2); int32_t mode=jass_checkinteger(j,3);
    int player=ent && sc2_galaxy_unit_owner ? sc2_galaxy_unit_owner(ent) : -1;
    return jass_pushinteger(j,player>=0 ? (int32_t)SC2_TechTreeUpgradeCount((uint32_t)player,id,mode) : 0);
}
static uint32_t sc2_UnitGetTag(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit");
    if (h<=0 || h>(int32_t)sc2_gunit_n || !sc2_unit_handle_live(h)) { jass_rterror(j,"UnitGetTag received an unknown or removed unit handle"); return jass_pushinteger(j,0); }
    return jass_pushinteger(j,h);
}

static uint32_t sc2_UnitGroupWaitUntilIdle(jass_t *j);
static uint32_t sc2_UnitGroupIdle(jass_t *j);
static uint32_t sc2_UnitGroupAlliance(jass_t *j);
static uint32_t sc2_UnitGroupFilterAlliance(jass_t *j);
static uint32_t sc2_UnitGroupFilterPlane(jass_t *j);
static bool sc2_group_owner_alliance(int owner,int player,int alliance);
static uint32_t sc2_UnitGroupFilterThreat(jass_t *j);
static uint32_t sc2_UnitGroupTestPlane(jass_t *j);
static uint32_t sc2_UnitFilterStr(jass_t *j);

/* Unit queries must return live registry members; an empty placeholder causes
 * campaign defeat conditions to fire even while Raynor and Marines survive. */
typedef struct { uint64_t required, excluded; } sc2UnitFilter_t;
static sc2UnitFilter_t sc2_filters[4096];
static uint32_t sc2_filter_n=1;
static uint32_t sc2_UnitFilter(jass_t *j) {
    sc2UnitFilter_t filter={
        (uint32_t)jass_checkinteger(j,1) | ((uint64_t)(uint32_t)jass_checkinteger(j,2)<<32),
        (uint32_t)jass_checkinteger(j,3) | ((uint64_t)(uint32_t)jass_checkinteger(j,4)<<32)};
    if (sc2_filter_n==4096) { jass_rterror(j,"Galaxy unit filter table full"); return 0; }
    uint32_t h=sc2_filter_n++; sc2_filters[h]=filter;
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"unitfilter");
}
static sc2UnitFilter_t *sc2_unit_filter(jass_t *j,int arg) {
    uint32_t h=(uint32_t)(uintptr_t)jass_checkhandle(j,arg,"unitfilter");
    if (h>=sc2_filter_n) { jass_rterror(j,"Invalid Galaxy unit filter"); return &sc2_filters[0]; }
    return &sc2_filters[h];
}
static bool sc2_filter_match(jass_t *j,int32_t h,int player,sc2UnitFilter_t const *filter) {
    if (!sc2_unit_handle_live(h)) return false;
    sc2UnitState_t *u=sc2_galaxy_unit_state ? sc2_galaxy_unit_state(sc2_gunits[h-1]) : NULL;
    if (!u) return false;
    /* Visibility/cloak/construction require systems not yet implemented.
     * Reject such queries explicitly instead of falsely satisfying conditions. */
    uint64_t supported=u->target_flags | ((1ull<<(SC2_TARGET_HEROIC+1))-1) |
                       (((1ull<<(SC2_TARGET_PREVENT_REVEAL-SC2_TARGET_WORKER+1))-1)<<SC2_TARGET_WORKER) |
                       (1ull<<SC2_TARGET_BURIED) | (1ull<<SC2_TARGET_CLOAKED) |
                       (1ull<<SC2_TARGET_DEAD) | (1ull<<SC2_TARGET_HIDDEN) |
                       (1ull<<SC2_TARGET_INVULNERABLE) | (1ull<<SC2_TARGET_HAS_ENERGY) |
                       (1ull<<SC2_TARGET_HAS_SHIELDS) | (1ull<<SC2_TARGET_STUNNED) |
                       (1ull<<SC2_TARGET_DAZED) | (1ull<<SC2_TARGET_PASSIVE) | (1ull<<SC2_TARGET_BENIGN);
    if ((filter->required|filter->excluded)&~supported) { jass_rterror(j,"Unsupported Galaxy unit filter bits"); return false; }
    uint64_t flags=u->target_flags;
    int owner=sc2_galaxy_unit_owner ? sc2_galaxy_unit_owner(sc2_gunits[h-1]) : -1;
    if (owner==player) flags|=(1ull<<1)|(1ull<<2);
    else if (!owner) flags|=1ull<<3;
    else if (player>=0 && player<32 && owner<32 && (sc2_players[player].alliances[owner]&1)) flags|=1ull<<2;
    else flags|=1ull<<4;
    bool air=sc2_galaxy_unit_is_flying && sc2_galaxy_unit_is_flying(sc2_gunits[h-1]);
    flags&=~((1ull<<5)|(1ull<<6)); flags|=1ull<<(air?5:6);
    if (u->vitals[1].max_value>0) flags|=1ull<<SC2_TARGET_CAN_HAVE_ENERGY;
    if (u->vitals[2].max_value>0) flags|=1ull<<SC2_TARGET_CAN_HAVE_SHIELDS;
    if (!SC2_UnitAlive(u)) flags|=1ull<<SC2_TARGET_DEAD;
    if (SC2_UnitHidden(u)) flags|=1ull<<SC2_TARGET_HIDDEN;
    if (SC2_UnitIsBurrowed(u)) flags|=1ull<<SC2_TARGET_BURIED;
    if (u->states&(1u<<SC2_UNIT_INVULNERABLE)) flags|=1ull<<SC2_TARGET_INVULNERABLE;
    if (u->states&(1ull<<31)) flags|=1ull<<SC2_TARGET_STUNNED;
    if (u->states&(1ull<<35)) flags|=1ull<<SC2_TARGET_DAZED;
    if (sc2_gtransport[h-1]) flags|=1ull<<SC2_TARGET_UNCOMMANDABLE;
    if (sc2_galaxy_unit_filter_flags) flags|=sc2_galaxy_unit_filter_flags(sc2_gunits[h-1]);
    if (u->vitals[1].value>0) flags|=1ull<<SC2_TARGET_HAS_ENERGY;
    if (u->vitals[2].value>0) flags|=1ull<<SC2_TARGET_HAS_SHIELDS;
    return (flags & filter->required)==filter->required && !(flags & filter->excluded);
}

static int sc2_filter_name(cstring_t name) {
    static char const *const names[62]={
        "Self","Player","Ally","Neutral","Enemy","Air","Ground","Light","Armored","Biological","Robotic","Mechanical","Psionic","Massive","Structure","Hover","Heroic","User1","Worker","RawResource","HarvestableResource","Missile","Destructible","Item","Uncommandable","CanHaveEnergy","CanHaveShields","PreventDefeat","PreventReveal","Buried","Cloaked","Visible","Stasis","UnderConstruction","Dead","Revivable","Hidden","Hallucination","Invulnerable","HasEnergy","HasShields","Benign","Passive","Detector","Radar","Stunned","Summoned","Unstoppable","Outer","Resistant","Silenced","Dazed","MapBoss","Decaying","Raisable","HeroUnit","NonBuildingUnit","GroundUnit","AirUnit","Powerup","PowerupOrItem","NeutralHostile"};
    if (!name) return -1;
    if (!strcasecmp(name,"Cloak")) return SC2_TARGET_CLOAKED;
    if (!strcasecmp(name,"Construction")) return SC2_TARGET_UNDER_CONSTRUCTION;
    for (int i=0;i<62;i++) if (!strcasecmp(name,names[i])) return i;
    return -1;
}
static uint32_t sc2_UnitFilterStr(jass_t *j) {
    cstring_t text=jass_checkstring(j,1);
    if (!text) return jass_pushnullhandle(j,"unitfilter");
    sc2UnitFilter_t filter={0}; bool excluded=false; char token[96]; size_t used=0;
    for (size_t i=0;;i++) {
        char ch=text[i];
        if (ch==';' || ch==',' || ch=='\0') {
            token[used]='\0';
            char *start=token; while (*start==' '||*start=='\t') start++;
            size_t len=strlen(start); while (len && (start[len-1]==' '||start[len-1]=='\t')) start[--len]='\0';
            if (*start && strcmp(start,"-")) {
                int bit=sc2_filter_name(start);
                if (bit<0) { jass_rterror(j,"Unknown ETargetFilter name in UnitFilterStr"); return jass_pushnullhandle(j,"unitfilter"); }
                if (excluded) filter.excluded|=1ull<<bit; else filter.required|=1ull<<bit;
            }
            used=0;
            if (ch==';') excluded=true;
            if (ch=='\0') break;
        } else if (used+1<sizeof(token)) token[used++]=ch;
        else { jass_rterror(j,"UnitFilterStr token exceeds 95 bytes"); return jass_pushnullhandle(j,"unitfilter"); }
    }
    if (sc2_filter_n==sizeof(sc2_filters)/sizeof(sc2_filters[0])) { jass_rterror(j,"Galaxy unit filter table full"); return jass_pushnullhandle(j,"unitfilter"); }
    uint32_t h=sc2_filter_n++; sc2_filters[h]=filter;
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"unitfilter");
}

static bool sc2_group_is_idle(int32_t h) {
    if (!sc2_unit_handle_live(h)) return true;
    void *ent=sc2_gunits[h-1];
    return sc2_uorder_n[h-1]==0 && (!sc2_galaxy_unit_is_moving || !sc2_galaxy_unit_is_moving(ent));
}
static bool sc2_group_owner_alliance(int owner,int player,int alliance) {
    if (alliance<0 || alliance>4 || player<0 || player>=32 || owner<0 || owner>=32) return false;
    bool self=owner==player, neutral=owner==0;
    bool ally=self || (sc2_players[player].alliances[owner]&1u);
    bool enemy=!self && !neutral && !ally;
    switch (alliance) {
    case 0: return true;
    case 1: return ally;
    case 2: return enemy;
    case 3: return ally && !self;
    case 4: return !self;
    default: return false;
    }
}
static bool sc2_group_weapon_threat(int32_t attacker,int32_t victim) {
    return sc2_unit_handle_live(attacker) && sc2_unit_handle_live(victim) &&
        sc2_galaxy_unit_threatens && sc2_galaxy_unit_threatens(sc2_gunits[attacker-1],sc2_gunits[victim-1],NULL);
}
static uint32_t sc2_UnitGroupAlliance(jass_t *j) {
    int player=sc2_player_index(j,1), alliance=jass_checkinteger(j,2), region_h=(int32_t)(uintptr_t)jass_checkhandle(j,3,"region");
    sc2UnitFilter_t *filter=sc2_unit_filter(j,4); int max=jass_checkinteger(j,5);
    int32_t group=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (!group) return jass_pushnullhandle(j,"unitgroup");
    if (alliance<0 || alliance>4) { jass_rterror(j,"UnitGroupAlliance alliance outside [0,4]"); return jass_pushnullhandle(j,"unitgroup"); }
    if (region_h<0 || region_h>=sc2_region_n) { jass_rterror(j,"UnitGroupAlliance invalid region"); return jass_pushnullhandle(j,"unitgroup"); }
    for (int32_t unit=1;unit<=(int32_t)sc2_gunit_n && (max<=0 || sc2_unit_groups[group].count<max);unit++) {
        if (!sc2_unit_handle_live(unit)) continue;
        int owner=sc2_galaxy_unit_owner ? sc2_galaxy_unit_owner(sc2_gunits[unit-1]) : -1;
        sc2GPoint_t p;
        if (owner<0 || !sc2_group_owner_alliance(owner,player,alliance) || !sc2_filter_match(j,unit,player,filter)) continue;
        if (region_h && (!sc2_unit_location_handle(unit,&p) || !sc2_region_has_point(&sc2_regions[region_h],p))) continue;
        sc2_group_append(j,&sc2_unit_groups[group],unit);
    }
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)group,"unitgroup");
}
static uint32_t sc2_UnitGroupFilterAlliance(jass_t *j) {
    sc2GGroup_t *source=sc2_unit_group(j); int player=sc2_player_index(j,2), alliance=jass_checkinteger(j,3), max=jass_checkinteger(j,4);
    int32_t h=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (!h) return jass_pushnullhandle(j,"unitgroup");
    if (alliance<0 || alliance>4) { jass_rterror(j,"UnitGroupFilterAlliance alliance outside [0,4]"); return jass_pushnullhandle(j,"unitgroup"); }
    if (source) for (int i=0;i<source->count && (max<=0 || sc2_unit_groups[h].count<max);i++) {
        int32_t u=source->items[i]; int owner=sc2_unit_handle_live(u)&&sc2_galaxy_unit_owner?sc2_galaxy_unit_owner(sc2_gunits[u-1]):-1;
        if (owner>=0 && sc2_group_owner_alliance(owner,player,alliance)) sc2_group_append(j,&sc2_unit_groups[h],u);
    }
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"unitgroup");
}
static uint32_t sc2_UnitGroupFilterPlane(jass_t *j) {
    sc2GGroup_t *source=sc2_unit_group(j); int plane=sc2_checked_index(j,2,2),max=jass_checkinteger(j,3);
    int32_t h=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (!h) return jass_pushnullhandle(j,"unitgroup");
    if (source) for (int i=0;i<source->count && (max<=0 || sc2_unit_groups[h].count<max);i++) {
        int32_t unit=source->items[i]; bool flying=sc2_unit_handle_live(unit)&&sc2_galaxy_unit_is_flying&&sc2_galaxy_unit_is_flying(sc2_gunits[unit-1]);
        if (sc2_unit_handle_live(unit) && (plane==1)==flying) sc2_group_append(j,&sc2_unit_groups[h],unit);
    }
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"unitgroup");
}
static uint32_t sc2_UnitGroupTestPlane(jass_t *j) {
    sc2GGroup_t *group=sc2_unit_group(j); int plane=sc2_checked_index(j,2,2); bool found=false;
    if (group) for (int i=0;i<group->count;i++) {
        int32_t unit=group->items[i]; bool flying=sc2_unit_handle_live(unit)&&sc2_galaxy_unit_is_flying&&sc2_galaxy_unit_is_flying(sc2_gunits[unit-1]);
        if (sc2_unit_handle_live(unit) && (plane==1)==flying) { found=true; break; }
    }
    return jass_pushboolean(j,found);
}
static uint32_t sc2_UnitGroupFilterThreat(jass_t *j) {
    sc2GGroup_t *group=sc2_unit_group(j); int32_t victim=(int32_t)(uintptr_t)jass_checkhandle(j,2,"unit");
    cstring_t alternate=jass_checkstring(j,3); int max=jass_checkinteger(j,4);
    int32_t h=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (!h) return jass_pushnullhandle(j,"unitgroup");
    if (group) for (int i=0;i<group->count && (max<=0 || sc2_unit_groups[h].count<max);i++) {
        int32_t candidate=group->items[i]; bool threatens=sc2_group_weapon_threat(candidate,victim);
        if (!threatens && alternate && *alternate && sc2_unit_handle_live(candidate) && sc2_unit_handle_live(victim) && sc2_galaxy_unit_threatens)
            threatens=sc2_galaxy_unit_threatens(sc2_gunits[candidate-1],sc2_gunits[victim-1],alternate);
        if (threatens) sc2_group_append(j,&sc2_unit_groups[h],candidate);
    }
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"unitgroup");
}
static uint32_t sc2_UnitGroupIdle(jass_t *j) {
    int player=sc2_player_index(j,1); bool workers=jass_checkboolean(j,2);
    int32_t h=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (!h) return jass_pushnullhandle(j,"unitgroup");
    for (int32_t unit=1;unit<=(int32_t)sc2_gunit_n;unit++) {
        if (!sc2_unit_handle_live(unit) || !sc2_group_is_idle(unit)) continue;
        int owner=sc2_galaxy_unit_owner?sc2_galaxy_unit_owner(sc2_gunits[unit-1]):-1;
        sc2UnitState_t *state=sc2_unit_data(j,sc2_gunits[unit-1]);
        if (owner==player && (!workers || (state && (state->target_flags&(1ull<<SC2_TARGET_WORKER))))) sc2_group_append(j,&sc2_unit_groups[h],unit);
    }
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"unitgroup");
}
static uint32_t sc2_UnitGroupWaitUntilIdle(jass_t *j) {
    sc2GGroup_t *group=sc2_unit_group(j); int32_t wanted=jass_checkinteger(j,2); bool idle=jass_checkboolean(j,3);
    if (!group) { jass_rterror(j,"UnitGroupWaitUntilIdle received an invalid group"); return 0; }
    int32_t gh=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unitgroup");
    if (wanted<=0) wanted=group->count;
    if (!wanted) return 0;
    int32_t count=0;
    for (int i=0;i<group->count;i++) if (sc2_group_is_idle(group->items[i])==idle) count++;
    if (count<wanted) {
        sc2GroupIdleWait_t *wait=malloc(sizeof(*wait)); wait->group=gh; wait->wanted=wanted; wait->idle=idle;
        jass_waituntil(j,sc2_group_idle_wait,wait,free);
    }
    return 0;
}
static uint32_t sc2_UnitFilterMatch(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"unit");
    return jass_pushboolean(j,sc2_filter_match(j,h,jass_checkinteger(j,2),sc2_unit_filter(j,3)));
}
static uint32_t sc2_UnitFilterSetState(jass_t *j) {
    sc2UnitFilter_t *f=sc2_unit_filter(j,1); int bit=sc2_checked_index(j,2,64),state=sc2_checked_index(j,3,3);
    f->required&=~(1ull<<bit); f->excluded&=~(1ull<<bit);
    if (state==1) f->required|=1ull<<bit;
    if (state==2) f->excluded|=1ull<<bit;
    return 0;
}
static uint32_t sc2_UnitFilterGetState(jass_t *j) {
    sc2UnitFilter_t *f=sc2_unit_filter(j,1); int bit=sc2_checked_index(j,2,64);
    return jass_pushinteger(j,(f->required&(1ull<<bit)) ? 1 : (f->excluded&(1ull<<bit)) ? 2 : 0);
}
static uint32_t sc2_query_units(jass_t *j,bool from_group) {
    cstring_t type=jass_checkstring(j,1); int player=jass_checkinteger(j,2);
    int32_t source=(int32_t)(uintptr_t)jass_checkhandle(j,3,from_group?"unitgroup":"region");
    sc2UnitFilter_t *filter=sc2_unit_filter(j,4); int max=jass_checkinteger(j,5);
    int32_t result=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (!result) return 0;
    if (from_group && (source<=0 || source>=sc2_unit_group_n)) { jass_rterror(j,"Invalid source unit group"); return 0; }
    if (!from_group && (source<0 || source>=sc2_region_n)) { jass_rterror(j,"Invalid query region"); return 0; }
    uint32_t count=from_group ? sc2_unit_groups[source].count : sc2_gunit_n;
    for (uint32_t i=0;i<count && (max<=0 || sc2_unit_groups[result].count<max);i++) {
        int32_t h=from_group ? sc2_unit_groups[source].items[i] : (int32_t)i+1;
        if (!sc2_unit_handle_live(h)) continue;
        sc2UnitState_t *u=sc2_galaxy_unit_state ? sc2_galaxy_unit_state(sc2_gunits[h-1]) : NULL;
        if (!u || (type && *type && strcmp(type,u->type))) continue;
        if (player!=-1 && (!sc2_galaxy_unit_owner || sc2_galaxy_unit_owner(sc2_gunits[h-1])!=player)) continue;
        sc2GPoint_t point;
        if (!from_group && source && (!sc2_unit_location_handle(h,&point) || !sc2_region_has_point(&sc2_regions[source],point))) continue;
        if (sc2_filter_match(j,h,player,filter)) sc2_group_append(j,&sc2_unit_groups[result],h);
    }
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)result,"unitgroup");
}
static uint32_t sc2_UnitGroup(jass_t *j) { return sc2_query_units(j,false); }
static uint32_t sc2_UnitGroupFilter(jass_t *j) { return sc2_query_units(j,true); }
static uint32_t sc2_UnitGroupSearch(jass_t *j) {
    cstring_t type=jass_checkstring(j,1); int player=jass_checkinteger(j,2);
    sc2GPoint_t center=*sc2_point(j,3); float radius=jass_checknumber(j,4); sc2UnitFilter_t *filter=sc2_unit_filter(j,5);
    int max=jass_checkinteger(j,6); int32_t result=sc2_group_new(j,sc2_unit_groups,&sc2_unit_group_n,NULL);
    if (!result) return jass_pushnullhandle(j,"unitgroup");
    if (radius<0) { jass_rterror(j,"UnitGroupSearch radius must be nonnegative"); return jass_pushnullhandle(j,"unitgroup"); }
    float r2=radius*radius;
    for (int32_t h=1;h<=(int32_t)sc2_gunit_n && (max<=0 || sc2_unit_groups[result].count<max);h++) {
        if (!sc2_unit_handle_live(h)) continue;
        sc2UnitState_t *u=sc2_galaxy_unit_state?sc2_galaxy_unit_state(sc2_gunits[h-1]):NULL; sc2GPoint_t p;
        if (!u || (type && *type && strcmp(type,u->type)) || (player!=-1 && (!sc2_galaxy_unit_owner || sc2_galaxy_unit_owner(sc2_gunits[h-1])!=player)) || !sc2_unit_location_handle(h,&p)) continue;
        float dx=p.x-center.x,dy=p.y-center.y;
        if (dx*dx+dy*dy<=r2 && sc2_filter_match(j,h,player,filter)) sc2_group_append(j,&sc2_unit_groups[result],h);
    }
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)result,"unitgroup");
}
static uint32_t sc2_UnitCount(jass_t *j) {
    cstring_t type=jass_checkstring(j,1); int player=jass_checkinteger(j,2);
    int32_t source=(int32_t)(uintptr_t)jass_checkhandle(j,3,"region"); sc2UnitFilter_t *filter=sc2_unit_filter(j,4); int max=jass_checkinteger(j,5), count=0;
    sc2Region_t *region=source?sc2_region(j,3):NULL;
    if (source && !region) return jass_pushinteger(j,0);
    for (int32_t h=1;h<=(int32_t)sc2_gunit_n && (max<=0 || count<max);h++) {
        if (!sc2_unit_handle_live(h)) continue;
        sc2UnitState_t *u=sc2_galaxy_unit_state?sc2_galaxy_unit_state(sc2_gunits[h-1]):NULL; sc2GPoint_t p;
        if (!u || (type&&*type&&strcmp(type,u->type)) || (player!=-1&&(!sc2_galaxy_unit_owner||sc2_galaxy_unit_owner(sc2_gunits[h-1])!=player)) || (source&&(!sc2_unit_location_handle(h,&p)||!sc2_region_has_point(region,p)))) continue;
        count+=sc2_filter_match(j,h,player,filter);
    }
    return jass_pushinteger(j,count);
}
static uint32_t sc2_UnitCountAlliance(jass_t *j) {
    int player=sc2_player_index(j,1), alliance=jass_checkinteger(j,2), region_h=(int32_t)(uintptr_t)jass_checkhandle(j,3,"region");
    sc2UnitFilter_t *filter=sc2_unit_filter(j,4); int max=jass_checkinteger(j,5),count=0;
    sc2Region_t *region=region_h?sc2_region(j,3):NULL;
    if (alliance<0||alliance>4||(region_h&&!region)) return jass_pushinteger(j,0);
    for (int32_t h=1;h<=(int32_t)sc2_gunit_n && (max<=0||count<max);h++) {
        if (!sc2_unit_handle_live(h)) continue;
        int owner=sc2_galaxy_unit_owner?sc2_galaxy_unit_owner(sc2_gunits[h-1]):-1; sc2GPoint_t p;
        if (owner<0||!sc2_group_owner_alliance(owner,player,alliance)||!sc2_filter_match(j,h,player,filter)) continue;
        if (region_h&&(!sc2_unit_location_handle(h,&p)||!sc2_region_has_point(region,p))) continue;
        count++;
    }
    return jass_pushinteger(j,count);
}

/* UnitType */
static uint32_t sc2_UnitTypeFromString(jass_t *j) {
    cstring_t type=jass_checkstring(j,1);
    return type && sc2_galaxy_unit_type_exists && sc2_galaxy_unit_type_exists(type) ? jass_pushstring(j,type) : jass_pushnull(j);
}
static uint32_t sc2_UnitTypeGetCost(jass_t *j)             { return jass_pushinteger(j, 0); }
static uint32_t sc2_UnitTypeGetName(jass_t *j)             { return jass_pushstring(j, ""); }
static uint32_t sc2_UnitTypeGetProperty(jass_t *j)         { return jass_pushinteger(j, 0); }
static uint32_t sc2_UnitTypeIsAffectedByUpgrade(jass_t *j) { return jass_pushboolean(j, false); }
static uint32_t sc2_UnitTypeTestAttribute(jass_t *j) { cstring_t type=jass_checkstring(j,1); int index=jass_checkinteger(j,2); return jass_pushboolean(j,sc2_galaxy_unit_test_attribute && sc2_galaxy_unit_test_attribute(type,index)); }
static uint32_t sc2_UnitTypeTestFlag(jass_t *j) { cstring_t type=jass_checkstring(j,1); int index=jass_checkinteger(j,2); return jass_pushboolean(j,sc2_galaxy_unit_test_flag && sc2_galaxy_unit_test_flag(type,index)); }
static uint32_t sc2_UnitTypeAnimationLoad(jass_t *j)       { (void)j; return jass_pushnull(j); }
static uint32_t sc2_UnitTypeAnimationUnload(jass_t *j)     { (void)j; return jass_pushnull(j); }

static void sc2_pop_unit_order(int32_t unit_h) {
    int32_t *count = &sc2_uorder_n[unit_h - 1];
    if (--*count > 0)
        memmove(&sc2_uorders[unit_h - 1][0], &sc2_uorders[unit_h - 1][1], sizeof(sc2GUnitOrder_t) * *count);
}

/* Galaxy append orders begin only after the active movement reports completion. */
static void sc2_run_unit_orders(jass_t *j) {
    for (int32_t unit_h = 1; unit_h <= (int32_t)sc2_gunit_n; unit_h++) {
        int32_t *count = &sc2_uorder_n[unit_h - 1];
        void *ent = sc2_gunits[unit_h - 1];
        sc2UnitState_t *state=ent && sc2_galaxy_unit_state ? sc2_galaxy_unit_state(ent) : NULL;
        if (!ent) { *count=0; continue; }
        if (state && (!SC2_UnitAlive(state) || (state->states & (1u<<SC2_UNIT_PAUSED)))) continue;
        bool finished = false;
        while (*count > 0) {
            sc2GUnitOrder_t *ord = &sc2_uorders[unit_h - 1][0];
            if (!strcmp(ord->ability, "move")) {
                if (!ord->started) {
                    if (ent && sc2_galaxy_unit_move) sc2_galaxy_unit_move(ent, ord->x, ord->y);
                    ord->started = true;
                    break;
                }
                if (ent && sc2_galaxy_unit_is_moving && sc2_galaxy_unit_is_moving(ent)) break;
                sc2_pop_unit_order(unit_h);
                finished = *count == 0;
                continue;
            }
            if (!strcmp(ord->ability, "SpecOpsDropshipTransport")) {
                int32_t cargo_n = sc2_gcargo_n[unit_h - 1];
                for (int32_t i = 0; i < cargo_n; i++) {
                    int32_t cargo_h = sc2_gcargo[unit_h - 1][i];
                    void *cargo = (cargo_h > 0 && cargo_h <= (int32_t)sc2_gunit_n) ? sc2_gunits[cargo_h - 1] : NULL;
                    float x = ord->x + ((float)(i % 3) - 1.0f) * SC2_CARGO_DROP_SPACING;
                    float y = ord->y + (0.75f + (float)(i / 3) * SC2_CARGO_DROP_SPACING);
                    if (cargo && sc2_galaxy_unit_set_position)
                        sc2_galaxy_unit_set_position(cargo, x, y, 0.0f);
                    if (cargo_h > 0 && cargo_h <= MAX_GALAXY_UNITS) sc2_gtransport[cargo_h - 1] = 0;
                    sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_CARGO, .unit = unit_h, .cargo = cargo_h,
                        .player = sc2_ev_owner(unit_h), .ival = 0 });
                }
#ifdef SC2_DEBUG_CUTSCENE
                fprintf(stderr, "UnitIssueOrder: unloaded %ld cargo units at (%.1f,%.1f)\n",
                        (long)cargo_n, ord->x, ord->y);
#endif
                sc2_gcargo_n[unit_h - 1] = 0;
            }
            sc2_pop_unit_order(unit_h);
            finished = *count == 0;
        }
        if (finished)
            sc2_ev_emit(j, (sc2evresp_t){ .type = SC2_EV_IDLE, .unit = unit_h, .player = sc2_ev_owner(unit_h), .ival = 1 });
    }
}

/* Region and range callbacks see a crossing the way WC3 compares old_origin with origin2.
 * The other endpoint is its current stored position, so one mover is the supported transition. */
static int sc2_ev_cross(float od, float nd, float range) {
    if (od > range && nd <= range) return 1;
    return (od <= range && nd > range) ? 0 : -1;
}
static void sc2_ev_spatial(jass_t *j, int32_t unit, float ox, float oy, float nx, float ny) {
    int32_t player = sc2_ev_owner(unit);
    for (uint32_t i = 0; i < MAX_SC2_EVENTS; i++) {
        sc2evreg_t *r = &sc2_evregs[i];
        bool enter, want;
        if (!r->inuse) continue;
        want = (r->flags & SC2_EF_STATE) != 0;
        if (r->type == SC2_EV_REGION) {
            bool old_in, now_in;
            int32_t filter = r->unit < 0 ? sc2_unitref_resolve(j,r->unit) : r->unit;
            if (filter < 0 || (filter && filter != unit)) continue;
            if (r->other <= 0 || r->other >= sc2_region_n) continue;
            old_in = sc2_region_has_point(&sc2_regions[r->other], (sc2GPoint_t){ ox, oy, 0, 0 });
            now_in = sc2_region_has_point(&sc2_regions[r->other], (sc2GPoint_t){ nx, ny, 0, 0 });
            if (old_in == now_in) continue;
            enter = !old_in && now_in;
            if (want != enter) continue;
            sc2_ev_fire_reg(j, r, (sc2evresp_t){ .unit = unit, .player = player, .region = r->other, .ival = enter });
        } else if (r->type == SC2_EV_RANGE_PT) {
            float ax, ay, od, nd;
            int32_t filter = r->unit < 0 ? sc2_unitref_resolve(j,r->unit) : r->unit;
            if (filter < 0 || (filter && filter != unit)) continue;
            if (r->other <= 0 || r->other >= sc2_gpoint_n) continue;
            ax = sc2_gpoints[r->other].x; ay = sc2_gpoints[r->other].y;
            od = hypotf(ox - ax, oy - ay); nd = hypotf(nx - ax, ny - ay);
            int cross = sc2_ev_cross(od, nd, r->fval);
            enter = cross == 1;
            if (cross < 0 || want != enter) continue;
            sc2_ev_fire_reg(j, r, (sc2evresp_t){ .unit = unit, .player = player, .ival = enter, .x = ax, .y = ay, .has_point = true });
        } else if (r->type == SC2_EV_RANGE) {
            int32_t filter = r->unit < 0 ? sc2_unitref_resolve(j,r->unit) : r->unit;
            if (filter < 0) continue;
            bool anchor_moved = r->other == unit && filter && filter != unit;
            int32_t subject = anchor_moved ? filter : unit, anchor = anchor_moved ? unit : r->other;
            float od, nd;
            sc2GPoint_t p;
            if (!filter && r->other == unit) continue;
            if (filter && filter != unit && !anchor_moved) continue;
            if (anchor_moved) {
                if (!sc2_uxy_set[subject - 1]) continue;
                od = hypotf(sc2_ux[subject - 1] - ox, sc2_uy[subject - 1] - oy);
                nd = hypotf(sc2_ux[subject - 1] - nx, sc2_uy[subject - 1] - ny);
            } else {
                if (!sc2_unit_location_handle(anchor, &p)) continue;
                od = hypotf(ox - p.x, oy - p.y); nd = hypotf(nx - p.x, ny - p.y);
            }
            int cross = sc2_ev_cross(od, nd, r->fval);
            enter = cross == 1;
            if (cross < 0 || want != enter) continue;
            sc2_ev_fire_reg(j, r, (sc2evresp_t){
                .unit = subject, .player = sc2_ev_owner(subject), .target = anchor, .ival = enter });
        }
    }
}
static void sc2_ev_spatial_tick(jass_t *j) {
    for (int32_t h = 1; h <= (int32_t)sc2_gunit_n; h++) {
        sc2GPoint_t p;
        int32_t carrier = sc2_gtransport[h - 1];
        if (!sc2_gunits[h - 1]) continue;
        /* Loaded cargo follows its transport silently; its own edict position is meaningless until unload. */
        if (carrier) { if (sc2_unit_location_handle(carrier, &p)) sc2_ev_note_xy(h, p.x, p.y); continue; }
        if (!sc2_unit_location_handle(h, &p)) continue;
        if (!sc2_uxy_set[h - 1]) { sc2_ev_note_xy(h, p.x, p.y); continue; }
        if (p.x == sc2_ux[h - 1] && p.y == sc2_uy[h - 1]) continue;
        sc2_ev_spatial(j, h, sc2_ux[h - 1], sc2_uy[h - 1], p.x, p.y);
        sc2_ev_note_xy(h, p.x, p.y);
    }
}
