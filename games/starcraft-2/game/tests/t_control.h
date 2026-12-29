/* Included by g_sc2.c so tests drive the production command handlers and movement state. */
#include "shared/test.h"
#include "renderer/r_game.h"

static int32_t sc2_test_wire[80];
static uint32_t sc2_test_count, sc2_test_time;
static void sc2_test_write(pfWriteType_t type, void const *value) {
    if (type == PF_BYTE || type == PF_LONG) sc2_test_wire[sc2_test_count++] = *(int32_t const *)value;
}
static void sc2_test_unicast(edict_t *ent) { (void)ent; }
static void sc2_test_link(edict_t *ent) { (void)ent; }
static uint32_t sc2_test_clock(void) { return sc2_test_time; }
static int sc2_test_model_index(cstring_t name) { (void)name; return 1; }

/* Placed units must start in Stand even when their first M3 sequence is Birth. */
TEST(sc2_control, placed_units_start_standing) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    struct game_export saved_globals = globals;
    sc2Map_t *map = SC2_MapCurrent();
    uint32_t saved_count = map->num_objects;
    sc2MapObject_t saved_objects[2] = { map->objects[0], map->objects[1] };
    g_cmodel_t saved_model = g_models[1];
    animation_t anims[] = { { .name = "Birth", .interval = {0, 1000} },
                            { .name = "Stand", .interval = {1000, 2000} } };
    g_models[1].animations = anims; g_models[1].num_animations = 2;
    game_test_media.ModelIndex = sc2_test_model_index; gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    globals.max_clients = 1; globals.max_edicts = SC2_MAX_EDICTS;
    map->num_objects = 2;
    map->objects[0] = (sc2MapObject_t){ .type = SC2_OBJECT_UNIT, .name = "Building", .model = "building.m3", .mover = "Stationary", .scale = 1 };
    map->objects[1] = (sc2MapObject_t){ .type = SC2_OBJECT_UNIT, .name = "Marine", .model = "marine.m3", .mover = "Ground", .scale = 1 };
    SC2_SpawnEntities();
    T_ASSERT(!sc2_edicts[1].move.mobile); T_ASSERT(sc2_edicts[2].move.mobile);
    T_EQ(sc2_edicts[1].s.frame, 1000); T_EQ(sc2_edicts[2].s.frame, 1000);
    map->num_objects = saved_count; map->objects[0] = saved_objects[0]; map->objects[1] = saved_objects[1];
    g_models[1] = saved_model; globals = saved_globals; gi = saved; game_test_media = saved_media_overrides;
}

/* Compare the renderer's native model front with a completed authoritative move step. */
static void sc2_test_model_follows_step(edict_t const *ent, vec2_t previous) {
    entityState_t state = ent->s;
    model_t model = { .modeltype = ID_43DM };
    renderEntity_t render = { .model = &model, .origin = state.origin, .angle = state.angle, .scale = 1 };
    mat4_t matrix;
    R_GetEntityMatrix(&render, &matrix);
    vec3_t front = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, 0, -1, 0));
    vec2_t forward = { front.x - state.origin.x, front.y - state.origin.y };
    vec2_t step = Vector2_sub(&ent->s.origin2, &previous);
    Vector2_normalize(&step); Vector2_normalize(&forward);
    T_ASSERT(forward.x * step.x + forward.y * step.y > 0.9999f);
}

/* Test invalid requests after a valid selection as well as owner filtering and replacement. */
TEST(sc2_control, selection_orders_and_clear) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    animation_t anims[] = { { .name = "Stand", .interval = {0, 1000} }, { .name = "Walk", .interval = {1000, 2000} } };
    g_cmodel_t model = g_models[1];
    g_models[1].animations = anims; g_models[1].num_animations = 2;
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    globals.num_edicts = 4;
    sc2_edicts[0].client = &sc2_clients[0]; sc2_clients[0].ps.number = 1;
    for (uint32_t i = 1; i < 4; i++) {
        sc2_edicts[i] = (edict_t){ .inuse = true, .s = { .number = i, .player = i == 3 ? 2 : 1, .model = 1 } };
        sc2_edicts[i].move.mobile = true;
    }
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 5, (cstring_t[]){"select", "1", "1", "3", "99999"});
    T_EQ(sc2_edicts[1].selected, 2); T_EQ(sc2_edicts[3].selected, 0);
    T_EQ(sc2_test_wire[0], svc_set_selection); T_EQ(sc2_test_wire[1], 1); T_EQ(sc2_test_wire[2], 1);
    entityState_t state = sc2_edicts[1].s;
    SC2_CustomizeEntity(1, &sc2_edicts[1], &state); T_ASSERT(!(state.flags & EF_NOT_SELECTABLE));
    SC2_CustomizeEntity(2, &sc2_edicts[1], &state); T_ASSERT(state.flags & EF_NOT_SELECTABLE);
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 3, (cstring_t[]){"smartpoint", "2.5", "1.5"});
    T_ASSERT(sc2_edicts[1].move.moving); T_ASSERT(!sc2_edicts[3].move.moving);
    T_FEQ(sc2_edicts[1].move.target.x, 2.5f, 0.001f);
    SC2_RunUnit(&sc2_edicts[1]);
    T_ASSERT(sc2_edicts[1].s.origin2.x > 0); T_EQ(sc2_edicts[1].s.ability, 1);
    FOR_LOOP(i, 20) SC2_RunUnit(&sc2_edicts[1]);
    T_ASSERT(!sc2_edicts[1].move.moving); T_EQ(sc2_edicts[1].s.ability, 0);
    T_FEQ(sc2_edicts[1].s.origin2.x, 2.5f, 0.001f);
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 2, (cstring_t[]){"select", "2"});
    T_EQ(sc2_edicts[1].selected, 0); T_EQ(sc2_edicts[2].selected, 2);
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 2, (cstring_t[]){"select", "0"});
    T_EQ(sc2_edicts[2].selected, 0); T_EQ(sc2_test_wire[1], 0);
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 3, (cstring_t[]){"smartpoint", "10", "10"});
    T_ASSERT(!sc2_edicts[2].move.moving);
    g_models[1] = model;
    gi = saved; game_test_media = saved_media_overrides;
}

/* SC2 orders must use WC3's obstacle detour and retain exact reachable click coordinates. */
TEST(sc2_control, shared_router_detours_and_arrives) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    sc2Map_t *map = SC2_MapCurrent();
    sc2MapInfo_t info = map->MapInfo;
    float cell = map->cell_size;
    vec2_t origin = map->origin;
    uint8_t cells[32 * 32] = { 0 };
    animation_t anims[] = { { .name = "Stand", .interval = {0, 1000} }, { .name = "Walk", .interval = {1000, 2000} } };
    g_cmodel_t model = g_models[1];
    g_models[1].animations = anims; g_models[1].num_animations = 2;
    gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    globals.num_edicts = 2;
    map->MapInfo.width = map->MapInfo.height = 32; map->cell_size = 1; map->origin = (vec2_t){0};
    FOR_LOOP(y, 20) cells[y * 32 + 16] = 2;
    CM_SetupPathMap(32, 32, cells);
    edict_t *ent = &sc2_edicts[1];
    *ent = (edict_t){ .inuse = true, .svflags = SVF_MONSTER, .collision = 0.375f,
        .s = { .number = 1, .model = 1, .origin = {8.25f, 10.25f, 0} } };
    sc2_edicts[1].move.mobile = true;
    vec2_t target = {24.375f, 10.625f};
    SC2_OrderMove(ent, &target);
    T_FEQ(sc2_edicts[1].move.target.x, target.x, 0.00001f);
    T_ASSERT(!CM_LineIsWalkableForRadius(&ent->s.origin2, &target, ent->collision));
    SC2_RunUnit(ent);
    T_ASSERT(sc2_edicts[1].move.path.valid); /* WC3's immediate A* handles a pending field. */
    bool detour = false;
    for (int i = 0; i < 300 && sc2_edicts[1].move.moving; i++) {
        vec2_t prev = ent->s.origin2;
        CM_ProcessPathJobs(BZ_PATH_WORK_BUDGET);
        SC2_RunUnit(ent);
        T_ASSERT(CM_LineIsWalkableForRadius(&prev, &ent->s.origin2, ent->collision));
        if (Vector2_distance(&prev, &ent->s.origin2) > 0.001f)
            sc2_test_model_follows_step(ent, prev);
        if (ent->s.origin2.y > 20) detour = true;
    }
    T_ASSERT(detour); T_ASSERT(!sc2_edicts[1].move.moving);
    T_FEQ(ent->s.origin2.x, target.x, 0.00001f); T_FEQ(ent->s.origin2.y, target.y, 0.00001f);
    CM_SetupPathMap(0, 0, NULL);
    map->MapInfo = info; map->cell_size = cell; map->origin = origin;
    g_models[1] = model; gi = saved; game_test_media = saved_media_overrides;
}

TEST(sc2_control, catalog_mover_controls_frame_motion) {
    struct game_import saved_gi=gi; struct game_export saved_globals=globals;
    gameTestMedia_t saved_media=game_test_media; sc2Level_t saved_level=sc2_level;
    edict_t saved_edicts[3]; memcpy(saved_edicts,sc2_edicts,sizeof(saved_edicts));
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    sc2Map_t *map=SC2_MapCurrent();
    map->MapInfo.width=map->MapInfo.height=32; map->cell_size=1; map->origin=(vec2_t){0,0};
    uint8_t cells[32*32]={0}; CM_SetupPathMap(32,32,cells);
    memset(sc2_edicts,0,sizeof(sc2_edicts)); memset(&sc2_level,0,sizeof(sc2_level));
    globals.num_edicts=3; globals.max_clients=0; globals.max_edicts=SC2_MAX_EDICTS;
    gi.LinkEntity=sc2_test_link; gi.GetTime=sc2_test_clock; game_test_media.ModelIndex=sc2_test_model_index;
    sc2MapObject_t mobile_object,stationary_object;
    T_ASSERT(SC2_MapResolveUnit("Marine",&mobile_object));
    T_ASSERT(SC2_MapResolveUnit("SiegeTankSieged",&stationary_object));
    edict_t *marine=&sc2_edicts[1], *stationary=&sc2_edicts[2];
    *marine=(edict_t){.inuse=true,.collision=mobile_object.radius,.s={.number=1,.model=1,.origin={8,8,0}}};
    *stationary=(edict_t){.inuse=true,.collision=stationary_object.radius,.s={.number=2,.model=1,.origin={8,12,0}}};
    SC2_UnitInit(marine,&mobile_object); marine->move.mobile=SC2_ObjectIsMobile(&mobile_object);
    SC2_UnitInit(stationary,&stationary_object); stationary->move.mobile=SC2_ObjectIsMobile(&stationary_object);
    T_ASSERT(marine->move.mobile); T_ASSERT(!stationary->move.mobile);
    vec2_t target={16,8}; SC2_OrderMove(marine,&target);
    T_ASSERT(marine->move.moving);
    vec2_t before=marine->s.origin2;
    SC2_RunUnit(marine);
    T_ASSERT(marine->s.origin2.x>before.x);
    vec2_t stationary_before=stationary->s.origin2, stationary_target={16,12};
    SC2_OrderMove(stationary,&stationary_target);
    T_ASSERT(!stationary->move.moving); T_FEQ(stationary->s.origin2.x,stationary_before.x,0.001f);
    CM_SetupPathMap(0,0,NULL); SC2_MapShutdown();
    memcpy(sc2_edicts,saved_edicts,sizeof(saved_edicts)); sc2_level=saved_level;
    globals=saved_globals; gi=saved_gi; game_test_media=saved_media;
}

/* Galaxy flight uses the same snapshots as ground units; interpolation needs every fractional server sample. */
TEST(sc2_control, cutscene_flight_preserves_positions) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    animation_t anims[] = { { .name = "Stand", .interval = {0, 1000} }, { .name = "Walk", .interval = {1000, 2000} } };
    g_cmodel_t model = g_models[1];
    g_models[1].animations = anims; g_models[1].num_animations = 2;
    gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    globals.num_edicts = 2;
    edict_t *ent = &sc2_edicts[1];
    *ent = (edict_t){ .inuse = true, .s = { .number = 1, .model = 1, .radius = 0.375f } };
    sc2_edicts[1].move.mobile = sc2_edicts[1].move.flying = true; sc2_edicts[1].move.height = 4.375f;
    SC2_GalaxyUnitSetPosition(ent, 8.25f, 10.125f, 0);
    SC2_GalaxyUnitMove(ent, 12.375f, 13.625f);
    FOR_LOOP(i, 4) {
        SC2_RunUnit(ent);
        T_ASSERT(SC2_GalaxyUnitIsMoving(ent));
        T_ASSERT(fabsf(ent->s.origin.x - floorf(ent->s.origin.x)) > 0.001f);
        T_FEQ(ent->s.origin.z, 4.375f, 0.00001f);
    }
    g_models[1] = model; gi = saved; game_test_media = saved_media_overrides;
}

TEST(sc2_control, cardinal_move_orders_face_displacement) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    animation_t anims[] = { { .name = "Stand", .interval = {0, 1000} }, { .name = "Walk", .interval = {1000, 2000} } };
    g_cmodel_t model = g_models[1];
    g_models[1].animations = anims; g_models[1].num_animations = 2;
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    FOR_LOOP(i, 4) {
        memset(sc2_edicts, 0, sizeof(sc2_edicts));
        globals.num_edicts = 2; sc2_edicts[0].client = &sc2_clients[0]; sc2_clients[0].ps.number = 1;
        edict_t *ent = &sc2_edicts[1];
        *ent = (edict_t){ .inuse = true, .s = { .number = 1, .model = 1, .scale = 1, .player = 1, .origin = {8, 8, 0} } };
        sc2_edicts[1].move.mobile = true;
        sc2_test_count = 0;
        SC2_ClientCommand(sc2_edicts, 2, (cstring_t[]){"select", "1"});
        cstring_t points[][2] = { {"20", "8"}, {"8", "20"}, {"0", "8"}, {"8", "0"} };
        SC2_ClientCommand(sc2_edicts, 3, (cstring_t[]){"smartpoint", points[i][0], points[i][1]});
        vec2_t previous = ent->s.origin2;
        SC2_RunUnit(ent);
        T_ASSERT(sc2_edicts[1].move.moving);
        sc2_test_model_follows_step(ent, previous);
    }
    g_models[1] = model; gi = saved; game_test_media = saved_media_overrides;
}

/* Same lifecycle as WC3: kill stops movement and selection; revival restores both. */
TEST(sc2_control, galaxy_vitals_lifecycle_and_pause) {
    struct game_import saved=gi;
    animation_t anims[]={ {.name="Stand",.interval={0,1000}}, {.name="Walk",.interval={1000,2000}}, {.name="Death",.interval={2000,3000}} };
    g_cmodel_t model=g_models[1]; g_models[1].animations=anims; g_models[1].num_animations=3;
    gi.LinkEntity=sc2_test_link; gi.UnlinkEntity=sc2_test_link; gi.GetTime=sc2_test_clock;
    memset(sc2_edicts,0,sizeof(sc2_edicts));
    globals.num_edicts=2; globals.max_clients=1;
    edict_t *ent=&sc2_edicts[1]; *ent=(edict_t){.inuse=true,.s={.number=1,.player=2,.model=1}};
    sc2MapObject_t object={.id=72,.name="Marine",.radius=0.375f};
    object.unit_properties[0]=73; object.unit_properties[2]=117; object.unit_properties[3]=1.5f;
    object.unit_properties[4]=17; object.unit_properties[6]=31; object.unit_properties[20]=3.75f;
    SC2_UnitInit(ent,&object); sc2_edicts[1].move.mobile=true; sc2_edicts[1].move.flying=true;
    T_ASSERT(SC2_IsSelectable(ent,2)); T_ASSERT(SC2_GalaxyUnitIsAlive(ent));
    T_ASSERT(SC2_UnitFromId(72)==ent);
    SC2_OrderMove(ent,&(vec2_t){10,0}); SC2_RunUnit(ent);
    T_ASSERT(ent->s.origin.x>0); T_FEQ(sc2_edicts[1].move.speed,3.75f,0.001f);
    float x=ent->s.origin.x, hp=sc2_edicts[1].unit.vitals[0].value;
    sc2_edicts[1].unit.states |= 1u<<SC2_UNIT_PAUSED; SC2_UnitChanged(ent);
    SC2_RunUnit(ent); SC2_UnitTick(ent); T_FEQ(ent->s.origin.x,x,0.001f); T_FEQ(sc2_edicts[1].unit.vitals[0].value,hp,0.001f);
    sc2_edicts[1].unit.states &= ~(1u<<SC2_UNIT_PAUSED); SC2_UnitChanged(ent);
    SC2_RunUnit(ent); SC2_UnitTick(ent); T_ASSERT(ent->s.origin.x>x); T_ASSERT(sc2_edicts[1].unit.vitals[0].value>hp);
    ent->selected=1u<<2; SC2_UnitSetProperty(&sc2_edicts[1].unit,0,0); SC2_UnitChanged(ent);
    T_ASSERT(!SC2_GalaxyUnitIsAlive(ent)); T_ASSERT(!SC2_IsSelectable(ent,2)); T_ASSERT(!sc2_edicts[1].move.moving);
    T_EQ(ent->selected,0); T_ASSERT(ent->svflags & SVF_DEADMONSTER); T_EQ(ent->s.frame,2000);
    T_ASSERT(!sc2_collision_filter(ent));
    SC2_UnitSetProperty(&sc2_edicts[1].unit,0,117); SC2_UnitChanged(ent);
    T_ASSERT(SC2_GalaxyUnitIsAlive(ent)); T_ASSERT(SC2_IsSelectable(ent,2)); T_ASSERT(!(ent->svflags & SVF_DEADMONSTER));
    sc2_edicts[1].unit.states |= 1u<<SC2_UNIT_HIDDEN; SC2_UnitChanged(ent);
    T_ASSERT(ent->s.renderfx & RF_HIDDEN); T_ASSERT(!SC2_IsSelectable(ent,2));
    sc2_edicts[1].unit.states &= ~(1u<<SC2_UNIT_HIDDEN); SC2_UnitChanged(ent); T_ASSERT(!(ent->s.renderfx & RF_HIDDEN));
    SC2_UnitSetOwner(ent,7,false); T_EQ(ent->s.player,7);
    T_EQ((ent->s.effect_flags & EFX_TEAM_COLOR_MASK)>>EFX_TEAM_COLOR_SHIFT,3);
    SC2_UnitSetOwner(ent,2,true); T_EQ(ent->s.effect_flags & EFX_TEAM_COLOR_MASK,0);
    SC2_UnitRemove(ent); T_ASSERT(!ent->inuse); T_NULL(SC2_UnitFromId(72)); T_NULL(SC2_UnitState(ent));
    memset(sc2_edicts,0,sizeof(sc2_edicts)); g_models[1]=model; gi=saved;
}

/* Unit timers run on the server frame and pause with the unit; script selection reaches the client once per frame.
 * Catalog array resolution is covered by test_sc2_map, which loads the fixture catalog. */
TEST(sc2_control, unit_timers_and_script_selection) {
    struct game_import saved=gi;
    gi.LinkEntity=sc2_test_link; gi.UnlinkEntity=sc2_test_link; gi.GetTime=sc2_test_clock;
    gi.Write=sc2_test_write; gi.unicast=sc2_test_unicast;
    memset(sc2_edicts,0,sizeof(sc2_edicts)); memset(&sc2_level,0,sizeof(sc2_level));
    globals.num_edicts=2; globals.max_clients=1;
    sc2_edicts[0]=(edict_t){.inuse=true,.client=&sc2_clients[0]}; sc2_clients[0].ps.number=1;
    edict_t *ent=&sc2_edicts[1]; *ent=(edict_t){.inuse=true,.s={.number=1,.player=1,.model=1}};
    sc2MapObject_t object={.id=5,.name="Marine"}; object.unit_properties[0]=object.unit_properties[2]=45;
    SC2_UnitInit(ent,&object);

    uint32_t base=ent->unit.behavior_n;
    ent->unit.behaviors[base]=(sc2UnitBehavior_t){.link="Stim",.count=1,.duration=FRAMETIME/1000.0f*1.5f};
    ent->unit.behavior_n++;
    ent->unit.cooldowns[0]=(sc2UnitCooldown_t){.link="Abil/Stimpack",.cooldown=1,.charge_used=2,.charge_regen=FRAMETIME/1000.0f};
    ent->unit.cooldown_n=1;
    ent->unit.states|=1u<<SC2_UNIT_PAUSED; SC2_UnitTick(ent);
    T_EQ(ent->unit.behavior_n,base+1); T_FEQ(ent->unit.cooldowns[0].cooldown,1,0.0001f);
    ent->unit.states&=~(1u<<SC2_UNIT_PAUSED); SC2_UnitTick(ent);
    T_EQ(ent->unit.behavior_n,base+1); T_FEQ(ent->unit.cooldowns[0].charge_used,1,0.0001f);
    T_FEQ(ent->unit.cooldowns[0].cooldown,1-FRAMETIME/1000.0f,0.0001f);
    SC2_UnitTick(ent);
    T_EQ(ent->unit.behavior_n,base); T_FEQ(ent->unit.cooldowns[0].charge_used,1,0.0001f);

    sc2_test_count=0;
    SC2_UnitSelect(ent,1,true); T_ASSERT(SC2_UnitIsSelected(ent,1)); T_EQ(sc2_level.selection_dirty,2);
    SC2_FlushScriptSelection();
    T_EQ(sc2_test_wire[0],svc_set_selection); T_EQ(sc2_test_wire[1],1); T_EQ(sc2_test_wire[2],1);
    T_EQ(sc2_level.selection_dirty,0);
    SC2_UnitSelect(ent,1,true); T_EQ(sc2_level.selection_dirty,0);
    ent->unit.states|=1u<<SC2_UNIT_HIDDEN; SC2_UnitSelect(ent,1,false); SC2_UnitSelect(ent,1,true);
    T_ASSERT(!SC2_UnitIsSelected(ent,1));
    ent->unit.states&=~(1u<<SC2_UNIT_HIDDEN);

    SC2_UnitTeamColor(ent,4); T_EQ((ent->s.effect_flags & EFX_TEAM_COLOR_MASK)>>EFX_TEAM_COLOR_SHIFT,5);
    SC2_UnitTeamColor(ent,-1); T_EQ(ent->s.effect_flags & EFX_TEAM_COLOR_MASK,0);
    T_ASSERT(!SC2_UnitIsFlying(ent)); ent->move.flying=true; T_ASSERT(SC2_UnitIsFlying(ent));
    memset(sc2_edicts,0,sizeof(sc2_edicts)); memset(&sc2_level,0,sizeof(sc2_level)); gi=saved;
}

static handle_t sc2_test_alloc(long size) { return calloc(1,(size_t)size); }
TEST(sc2_control, galaxy_resources_publish_without_camera_change) {
    struct game_import saved=gi; bool started=sc2_level.scriptsStarted;
    gi.GetTime=sc2_test_clock; sc2_level.scriptsStarted=false; globals.num_edicts=1; globals.max_clients=1;
    memset(sc2_edicts,0,sizeof(sc2_edicts)); memset(sc2_players,0,sizeof(sc2_players));
    sc2_clients[0].ps.number=1;
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate();
    char script[]="native void PlayerModifyPropertyInt(int p,int prop,int op,int value);"
        "native void PlayerModifyPropertyFixed(int p,int prop,int op,fixed value);"
        "void main() { PlayerModifyPropertyInt(1,0,0,137); PlayerModifyPropertyInt(1,1,0,29);"
        "PlayerModifyPropertyFixed(1,4,0,3.5); PlayerModifyPropertyInt(1,5,0,19); }";
    T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY)); jass_callbyname(vm,"main",false);
    T_ASSERT(!jass_rterror_pending(vm)); SC2_RunFrame();
    T_EQ(sc2_clients[0].ps.stats[PLAYERSTATE_RESOURCE_GOLD],137);
    T_EQ(sc2_clients[0].ps.stats[PLAYERSTATE_RESOURCE_LUMBER],29);
    T_EQ(sc2_clients[0].ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED],3);
    T_EQ(sc2_clients[0].ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP],19);
    T_FEQ(sc2_players[1].properties[4],3.5f,0.001f);
    jass_close(vm); gi=saved; sc2_level.scriptsStarted=started;
}

TEST(sc2_control, empty_selection_has_no_placeholder_command_art) {
    sc2BaseFrame_t frames[] = {
        { .number=0, .sc2_type=SC2_FRAMETYPE_COMMAND_PANEL, .parent_index=UINT32_MAX },
        { .number=1, .sc2_type=SC2_FRAMETYPE_COMMAND_BUTTON, .name="CommandButton00", .parent_index=0 },
        { .number=2, .sc2_type=SC2_FRAMETYPE_IMAGE, .name="NormalImage", .parent_index=1 },
    };
    SC2_HUD_PrepareCommandPanel(frames, 3, frames, NULL, NULL);
    T_EQ(frames[2].image, 0);
}

TEST(sc2_control, selected_paused_unit_keeps_presentation_but_cannot_order) {
    uint32_t saved_n=globals.num_edicts,saved_clients=globals.max_clients;
    edict_t saved_unit=sc2_edicts[1]; struct client_s saved_client=sc2_clients[0];
    globals.num_edicts=2; globals.max_clients=1; sc2_clients[0].ps.number=1;
    edict_t client={.client=&sc2_clients[0]};
    sc2_edicts[1]=(edict_t){.inuse=true,.selected=2,.s={.player=1}};
    sc2_edicts[1].unit=(sc2UnitState_t){.initialized=true,.states=1u<<SC2_UNIT_PAUSED,.abil_n=1};
    sc2_edicts[1].unit.vitals[0].value=45;
    strcpy(sc2_edicts[1].unit.abils[0].link,"move");
    T_ASSERT(SC2_SelectedUnit(&client)==&sc2_edicts[1]);
    T_ASSERT(!SC2_CommandEnabled(&sc2_edicts[1],"move,Move",NULL));
    sc2_edicts[1].unit.states=0;
    sc2OrderKind_t move_kind=SC2_ORDER_NONE;
    T_ASSERT(SC2_CommandEnabled(&sc2_edicts[1],"move,Move",&move_kind));
    T_ASSERT(!SC2_CommandEnabled(&sc2_edicts[1],"move",NULL));
    T_ASSERT(!SC2_CommandEnabled(&sc2_edicts[1],"move,Unsupported",NULL));
    SC2_CommandButton(&client,"move,Move");
    T_EQ(client.client->pending_order,move_kind);
    SC2_CancelCommand(&client); T_EQ(client.client->pending_order,0);
    sc2OrderKind_t hold_kind=SC2_ORDER_NONE;
    T_ASSERT(SC2_CommandEnabled(&sc2_edicts[1],"move,HoldPos",&hold_kind));
    SC2_CommandButton(&client,"move,HoldPos");
    T_EQ(client.client->pending_order,0); T_EQ(sc2_edicts[1].order.kind,hold_kind);
    sc2_edicts[1].unit.abils[0].disabled=true;
    T_ASSERT(!SC2_CommandEnabled(&sc2_edicts[1],"move,Move",NULL));
    sc2_edicts[1].unit.states=1u<<SC2_UNIT_HIDDEN;
    T_ASSERT(!SC2_SelectedUnit(&client));
    sc2_edicts[1]=saved_unit; sc2_clients[0]=saved_client;
    globals.num_edicts=saved_n; globals.max_clients=saved_clients;
}
TEST(sc2_control, high_layout_index_has_valid_wire_number) {
    sc2BaseFrame_t frame={.number=1000,.parent_index=UINT32_MAX,.type=FT_TEXTURE,.image=17,.alpha=1,.color=COLOR32_WHITE};
    uiFrame_t output;
    struct game_import saved=gi; gi.Write=sc2_test_write; sc2_test_count=0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    T_ASSERT(SC2_HUD_BuildFrameForWrite(&frame,&output));
    gi=saved;
    T_ASSERT(output.number>0); T_EQ(output.tex.index,17);
}

/* Right-click movement must honor the same ability gates as the command card. */
TEST(sc2_control, smartpoint_rejects_disabled_and_paused_move) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    uint32_t saved_n = globals.num_edicts;
    edict_t saved_unit = sc2_edicts[1];
    struct client_s saved_client = sc2_clients[0];
    edict_t client = { .client = &sc2_clients[0] };
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    globals.num_edicts = 2; client.client->ps.number = 1;
    sc2_edicts[1] = (edict_t){ .inuse = true, .selected = 2, .s = { .player = 1, .model = 1 } };
    sc2_edicts[1].unit = (sc2UnitState_t){ .initialized = true, .states = 1u << SC2_UNIT_SELECTABLE, .abil_n = 1 };
    sc2_edicts[1].unit.vitals[0].value = 45;
    strcpy(sc2_edicts[1].unit.abils[0].link, "move");
    sc2_edicts[1].unit.abils[0].disabled = true;
    sc2_test_count = 0;
    SC2_ClientCommand(&client, 3, (cstring_t[]){ "smartpoint", "10", "10" });
    T_ASSERT(!sc2_edicts[1].move.moving); T_EQ(sc2_edicts[1].order.kind, 0); T_EQ(sc2_test_count, 0);
    sc2_edicts[1].unit.abils[0].disabled = false;
    sc2_edicts[1].unit.states |= 1u << SC2_UNIT_PAUSED;
    SC2_ClientCommand(&client, 3, (cstring_t[]){ "smartpoint", "10", "10" });
    T_ASSERT(!sc2_edicts[1].move.moving); T_EQ(sc2_edicts[1].order.kind, 0); T_EQ(sc2_test_count, 0);
    sc2_edicts[1] = saved_unit; sc2_clients[0] = saved_client;
    globals.num_edicts = saved_n; gi = saved; game_test_media = saved_media_overrides;
}

static cstring_t sc2_test_cvar_cheats_on(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "sv_cheats") ? "1" : fallback;
}

TEST(sc2_control, isfloat_accepts_integers_floats_and_negatives) {
    T_ASSERT(SC2_IsFloat("0")); T_ASSERT(SC2_IsFloat("60")); T_ASSERT(SC2_IsFloat("60.5"));
    T_ASSERT(SC2_IsFloat("-70")); T_ASSERT(SC2_IsFloat("-70.25")); T_ASSERT(SC2_IsFloat("+1"));
    T_ASSERT(!SC2_IsFloat("")); T_ASSERT(!SC2_IsFloat(NULL)); T_ASSERT(!SC2_IsFloat("foo"));
    T_ASSERT(!SC2_IsFloat("-")); T_ASSERT(!SC2_IsFloat("1.2.3")); T_ASSERT(!SC2_IsFloat("1e5"));
    T_ASSERT(!SC2_IsFloat("999999999999999999999999999999999999999999999999999999999999"));
}

TEST(sc2_control, spawn_rejects_invalid_players_and_argument_counts) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    struct game_export saved_globals = globals;
    struct client_s saved_client = sc2_clients[0];
    edict_t saved_edicts[2] = {sc2_edicts[0], sc2_edicts[1]};
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    game_test_media.ModelIndex = sc2_test_model_index; gi.CvarString = sc2_test_cvar_cheats_on;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,
                                 .mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    globals.num_edicts = globals.max_clients = 1; globals.max_edicts = 2;
    sc2_edicts[0] = (edict_t){.client=&sc2_clients[0]};
    sc2_clients[0].ps.number = 1;
    cstring_t players[] = {"32", "-1", "1oops", "", "99999999999999999999999"};
    FOR_LOOP(i, sizeof(players)/sizeof(*players)) {
        globals.num_edicts = 1; sc2_test_count = 0;
        SC2_ClientCommand(sc2_edicts, 3, (cstring_t[]){"spawn", "Marine", players[i]});
        T_EQ(globals.num_edicts, 1);
    }
    globals.num_edicts = 1; sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 6, (cstring_t[]){"spawn", "Marine", "1", "2", "3", "extra"});
    T_EQ(globals.num_edicts, 1);
    globals.num_edicts = 1; sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 5, (cstring_t[]){"spawn", "Marine", "31", "2", "3"});
    T_EQ(globals.num_edicts, 2); T_EQ(sc2_edicts[1].s.player, 31);
    T_FEQ(sc2_edicts[1].s.origin2.x, 2, 0.001f);
    T_FEQ(sc2_edicts[1].s.origin2.y, 3, 0.001f);
    SC2_MapShutdown();
    sc2_edicts[0]=saved_edicts[0]; sc2_edicts[1]=saved_edicts[1];
    sc2_clients[0]=saved_client; globals=saved_globals; gi=saved;
    game_test_media=saved_media_overrides;
}

/* spawn Unit X Y (argc==4) must pass coords to GalaxyCreateUnit, not treat X as player. */
TEST(sc2_control, spawn_argc4_treats_args_as_coords_not_player) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    uint32_t saved_n = globals.num_edicts, saved_max = globals.max_clients;
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    gi.CvarString = sc2_test_cvar_cheats_on;
    globals.num_edicts = 1; globals.max_clients = 1;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    sc2_edicts[0] = (edict_t){ .client = &sc2_clients[0] };
    sc2_clients[0].ps.number = 1;
    sc2_test_count = 0;
    /* "foo bar" are non-numeric coords — should produce a parse error, not silently spawn */
    SC2_ClientCommand(sc2_edicts, 4, (cstring_t[]){ "spawn", "Marine", "foo", "bar" });
    T_EQ(sc2_test_count, 1); /* svc_console_print for the coord error */
    T_EQ(globals.num_edicts, 1u); /* no edict created */
    globals.num_edicts = saved_n; globals.max_clients = saved_max; gi = saved; game_test_media = saved_media_overrides;
}

/* spawn Unit X Y with numeric coords must not error on the parse step. */
TEST(sc2_control, spawn_argc4_numeric_coords_pass_validation) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    uint32_t saved_n = globals.num_edicts, saved_max = globals.max_clients;
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    gi.CvarString = sc2_test_cvar_cheats_on;
    globals.num_edicts = 1; globals.max_clients = 1;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    sc2_edicts[0] = (edict_t){ .client = &sc2_clients[0] };
    sc2_clients[0].ps.number = 1;
    sc2_test_count = 0;
    /* "60 70" are valid coords; GalaxyCreateUnit will fail (no catalog) but parse succeeds */
    SC2_ClientCommand(sc2_edicts, 4, (cstring_t[]){ "spawn", "Marine", "60", "70" });
    /* one error from GalaxyCreateUnit (unknown type), not from the coord parse */
    T_EQ(sc2_test_count, 1);
    /* error must come from the create step, NOT the "x and y must be numbers" check */
    globals.num_edicts = saved_n; globals.max_clients = saved_max; gi = saved; game_test_media = saved_media_overrides;
}

/* kill cheat must zero health and trigger the SVF_DEADMONSTER transition. */
TEST(sc2_control, kill_command_zeros_health_and_marks_dead) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    uint32_t saved_n = globals.num_edicts, saved_max = globals.max_clients;
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.UnlinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    gi.CvarString = sc2_test_cvar_cheats_on;
    globals.num_edicts = 2; globals.max_clients = 1;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    sc2_edicts[0] = (edict_t){ .client = &sc2_clients[0] };
    sc2_clients[0].ps.number = 1;
    edict_t *unit = &sc2_edicts[1];
    *unit = (edict_t){ .inuse = true, .selected = 2, .s = { .number = 1, .player = 1, .model = 0 } };
    unit->unit.initialized = true;
    unit->unit.vitals[0].value = 100.0f;
    unit->unit.vitals[0].max_value = 100.0f;
    unit->unit.states |= 1u << SC2_UNIT_SELECTABLE;
    T_ASSERT(SC2_GalaxyUnitIsAlive(unit));
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 1, (cstring_t[]){ "kill" });
    T_FEQ(unit->unit.vitals[0].value, 0.0f, 0.0001f);
    T_ASSERT(unit->svflags & SVF_DEADMONSTER);
    T_ASSERT(!SC2_GalaxyUnitIsAlive(unit));
    T_EQ(sc2_test_count, 1); /* confirmation message */
    globals.num_edicts = saved_n; globals.max_clients = saved_max; gi = saved; game_test_media = saved_media_overrides;
}

/* SC2_UnitTransformFrom preserves vitals, kills, player, and selection across type change. */
TEST(sc2_control, transform_preserves_state_across_type_change) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    uint32_t saved_n = globals.num_edicts, saved_max = globals.max_clients;
    gi.LinkEntity = sc2_test_link; gi.UnlinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    globals.num_edicts = 2; globals.max_clients = 1;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    edict_t *unit = &sc2_edicts[1];
    *unit = (edict_t){ .inuse = true, .selected = 2, .s = { .number = 1, .player = 3, .model = 1 } };
    sc2MapObject_t marine = { .id = 1, .name = "Marine", .radius = 0.375f, .mover = "Ground" };
    marine.unit_properties[0] = 45; marine.unit_properties[2] = 45; marine.unit_properties[20] = 3.75f;
    SC2_UnitInit(unit, &marine);
    unit->move.mobile = true; unit->unit.kills = 7;
    unit->unit.custom[3] = 123;
    unit->unit.states |= 1u << SC2_UNIT_INVULNERABLE;
    T_STREQ(unit->unit.type, "Marine");
    T_FEQ(unit->unit.vitals[0].value, 45.0f, 0.001f);
    sc2MapObject_t depot = { .id = 2, .name = "SupplyDepot", .radius = 1.5f, .mover = "None",
                             .model = "Assets\\Units\\Terran\\SupplyDepot\\SupplyDepot.m3" };
    depot.unit_properties[0] = 400; depot.unit_properties[2] = 400;
    T_ASSERT(SC2_UnitTransformFrom(unit, &depot));
    T_STREQ(unit->unit.type, "SupplyDepot");
    T_FEQ(unit->unit.vitals[0].value, 400.0f, 0.001f); /* 100% life preserved from full-health Marine */
    T_FEQ(unit->unit.kills, 7.0f, 0.001f);
    T_EQ(unit->s.player, 3u);
    T_EQ(unit->selected, 2u);
    T_ASSERT(SC2_UnitFromId(1) == unit);
    T_FEQ(unit->unit.custom[3], 123, 0.001f);
    T_ASSERT(unit->unit.states & (1u << SC2_UNIT_INVULNERABLE));
    T_ASSERT(!unit->move.mobile);
    T_ASSERT(!SC2_UnitTransformFrom(NULL, &depot));
    globals.num_edicts = saved_n; globals.max_clients = saved_max; gi = saved; game_test_media = saved_media_overrides;
}

/* burrow cheat toggles burrowed state and suppresses movement. */
TEST(sc2_control, burrow_command_toggles_burrowed_state) {
    struct game_import saved = gi;
    gameTestMedia_t const saved_media_overrides = game_test_media;
    uint32_t saved_n = globals.num_edicts, saved_max = globals.max_clients;
    animation_t anims[] = { { .name = "Stand", .interval = {0, 1000} }, { .name = "Burrow", .interval = {1000, 2000} },
                            { .name = "UnBurrow", .interval = {2000, 3000} } };
    g_cmodel_t model = g_models[1]; g_models[1].animations = anims; g_models[1].num_animations = 3;
    gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.UnlinkEntity = sc2_test_link; gi.GetTime = sc2_test_clock;
    gi.CvarString = sc2_test_cvar_cheats_on;
    globals.num_edicts = 2; globals.max_clients = 1;
    memset(sc2_edicts, 0, sizeof(sc2_edicts));
    sc2_edicts[0] = (edict_t){ .client = &sc2_clients[0] };
    sc2_clients[0].ps.number = 1;
    edict_t *unit = &sc2_edicts[1];
    *unit = (edict_t){ .inuse = true, .selected = 2, .s = { .number = 1, .player = 1, .model = 1 } };
    unit->unit.initialized = true; unit->unit.vitals[0].value = 100; unit->unit.vitals[0].max_value = 100;
    unit->move.mobile = true;
    T_ASSERT(!SC2_UnitIsBurrowed(&unit->unit));
    unit->unit.states |= 1u << 11; /* c_unitStateHighlightable is independent of burial. */
    T_ASSERT(!SC2_UnitIsBurrowed(&unit->unit));
    unit->unit.states &= ~(1u << 11);
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 1, (cstring_t[]){ "burrow" });
    T_ASSERT(SC2_UnitIsBurrowed(&unit->unit));
    T_ASSERT(unit->unit.states & 1u); /* c_unitStateBuried */
    T_ASSERT(unit->s.renderfx & RF_HIDDEN);
    SC2_OrderMove(unit,&(vec2_t){10,0});
    SC2_RunUnit(unit);
    T_ASSERT(!SC2_UnitCanMove(1));
    T_FEQ(unit->s.origin.x,0,0.001f);
    T_ASSERT(!unit->move.moving);
    T_EQ(sc2_test_count, 1);
    sc2_test_count = 0;
    SC2_ClientCommand(sc2_edicts, 1, (cstring_t[]){ "burrow" });
    T_ASSERT(!SC2_UnitIsBurrowed(&unit->unit));
    T_ASSERT(!(unit->unit.states & (1u << SC2_UNIT_HIDDEN)));
    T_ASSERT(!(unit->unit.states & (1u << SC2_UNIT_MOVE_SUPPRESSED)));
    T_EQ(sc2_test_count, 1);
    T_ASSERT(SC2_UnitCanMove(1));
    /* Unburrow must not remove independent script locks, including ones set while buried. */
    SC2_UnitBurrow(unit);
    unit->unit.states |= (1u<<SC2_UNIT_HIDDEN)|(1u<<SC2_UNIT_MOVE_SUPPRESSED)|(1u<<11);
    SC2_UnitUnburrow(unit);
    T_ASSERT(unit->s.renderfx & RF_HIDDEN);
    T_ASSERT(!SC2_UnitCanMove(1));
    T_ASSERT(unit->unit.states & (1u<<11));
    g_models[1] = model; globals.num_edicts = saved_n; globals.max_clients = saved_max; gi = saved; game_test_media = saved_media_overrides;
}

/* Real catalog -> command dispatch -> server scheduler -> damage/selection snapshots. */
TEST(sc2_control, unit_selection_events) {
    struct game_import saved=gi; struct game_export saved_globals=globals;
    sc2Level_t saved_level=sc2_level; sc2PlayerState_t saved_players[32];
    memcpy(saved_players,sc2_players,sizeof(saved_players));
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    memset(sc2_edicts,0,sizeof(sc2_edicts)); memset(&sc2_level,0,sizeof(sc2_level));
    memset(sc2_players,0,sizeof(sc2_players)); sc2_gunits[0]=NULL; sc2_gunit_n=0;
    gi.Write=sc2_test_write; gi.unicast=sc2_test_unicast;
    globals.max_clients=1; globals.num_edicts=3;
    sc2_clients[0].ps.number=1; sc2_edicts[0].client=&sc2_clients[0];
    edict_t *unit=&sc2_edicts[1]; *unit=(edict_t){.inuse=true,.s={.number=1,.player=1,.model=1}};
    unit->unit=(sc2UnitState_t){.initialized=true,.map_id=72,.states=1u<<SC2_UNIT_SELECTABLE,.vitals={{100,100,0}}};
    unit->move.mobile=true;
    edict_t *sibling=&sc2_edicts[2]; *sibling=(edict_t){.inuse=true,.s={.number=2,.player=1,.model=1}};
    sibling->unit=(sc2UnitState_t){.initialized=true,.map_id=73,.states=1u<<SC2_UNIT_SELECTABLE,.vitals={{100,100,0}}};
    sibling->move.mobile=true;
    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate(); sc2_level.vm=vm;
    char script[]="native unit UnitFromId(int id); native void UnitSelect(unit u,int p,bool on);"
        "native unitgroup UnitGroupEmpty(); native void UnitGroupAdd(unitgroup g,unit u); native void UnitGroupSelect(unitgroup g,int p,bool on);"
        "native void UnitClearSelection(int p); native bool UnitIsSelected(unit u,int p);"
        "native trigger TriggerCreate(string n); native void TriggerAddEventUnitSelected(trigger t,unitref u,int p,bool s);"
        "native unit EventUnit(); native int EventPlayer(); native void UnitSetCustomValue(unit u,int i,fixed v);"
        "native fixed UnitGetCustomValue(unit u,int i);"
        "bool Selected(bool testConds,bool runActions){if(testConds){if(EventPlayer()!=1||EventUnit()!=UnitFromId(72)){return false;}}"
        "if(runActions){UnitSetCustomValue(EventUnit(),0,UnitGetCustomValue(EventUnit(),0)+1.0);"
        "if(UnitGetCustomValue(EventUnit(),8)>0.0){UnitSelect(UnitFromId(73),1,true);}}return true;}"
        "bool Deselected(bool testConds,bool runActions){if(testConds){if(EventPlayer()!=1||EventUnit()!=UnitFromId(72)){return false;}}"
        "if(runActions){UnitSetCustomValue(EventUnit(),1,UnitGetCustomValue(EventUnit(),1)+1.0);}return true;}"
        "bool WrongPlayer(bool testConds,bool runActions){if(runActions){UnitSetCustomValue(EventUnit(),6,1.0);}return true;}"
        "void main(){unit u=UnitFromId(72);trigger a=TriggerCreate(\"Selected\");trigger b=TriggerCreate(\"Deselected\");"
        "trigger c=TriggerCreate(\"WrongPlayer\");TriggerAddEventUnitSelected(a,u,1,true);TriggerAddEventUnitSelected(b,u,1,false);"
        "TriggerAddEventUnitSelected(c,u,2,true);UnitSelect(u,1,true);UnitSelect(u,1,true);UnitSelect(u,1,false);"
        "unitgroup g=UnitGroupEmpty();UnitGroupAdd(g,u);UnitGroupSelect(g,1,true);UnitGroupSelect(g,1,true);UnitSelect(u,1,true);"
        "UnitClearSelection(1);UnitSetCustomValue(u,8,1.0);} ";
    T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY));
    if (!jass_rterror_pending(vm)) jass_callbyname(vm,"main",false);
    T_ASSERT(!jass_rterror_pending(vm));
    T_FEQ(unit->unit.custom[0],2,0.001f); T_FEQ(unit->unit.custom[1],2,0.001f); T_FEQ(unit->unit.custom[6],0,0.001f);
    sc2_test_count=0;
    SC2_Select(&sc2_edicts[0],2,(cstring_t[]){"select","1"});
    T_FEQ(unit->unit.custom[0],3,0.001f); T_EQ(sibling->selected,2);
    T_EQ(sc2_test_wire[0],svc_set_selection); T_EQ(sc2_test_wire[1],2); T_EQ(sc2_test_wire[2],1); T_EQ(sc2_test_wire[3],2);
    sc2_test_count=0; SC2_Select(&sc2_edicts[0],3,(cstring_t[]){"select","1","1"});
    T_FEQ(unit->unit.custom[0],3,0.001f); T_EQ(sibling->selected,0);
    T_EQ(sc2_test_wire[1],1); T_EQ(sc2_test_wire[2],1);
    jass_close(vm); galaxy_reset(); SC2_MapShutdown();
    memcpy(sc2_players,saved_players,sizeof(saved_players)); sc2_level=saved_level; globals=saved_globals; gi=saved;
}

TEST(sc2_control, unit_create_group_native_abi) {
    struct game_import saved=gi; struct game_export saved_globals=globals;
    gameTestMedia_t const saved_media=game_test_media; sc2Level_t saved_level=sc2_level;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    memset(sc2_edicts,0,sizeof(sc2_edicts)); memset(&sc2_level,0,sizeof(sc2_level));
    globals.max_clients=0; globals.num_edicts=0; globals.max_edicts=SC2_MAX_EDICTS;
    gi.LinkEntity=sc2_test_link; game_test_media.ModelIndex=sc2_test_model_index;
    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate(); sc2_level.vm=vm;
    char script[]="native point PointFromId(int id); native trigger TriggerCreate(string n);"
        "native void TriggerAddEventUnitCreated(trigger t,unitref u,string a,string b);"
        "native unitgroup UnitGroupEmpty(); native unitgroup UnitCreate(int n,string t,int style,int p,point at,fixed facing);"
        "native unit UnitLastCreated(); native unitgroup UnitLastCreatedGroup(); native unit UnitGroupUnit(unitgroup g,int i);"
        "native unit UnitGroupUnitFromEnd(unitgroup g,int i);"
        "native unit EventUnit(); native void UnitSetCustomValue(unit u,int i,fixed v);"
        "void badNegative(){UnitCreate(-1,\"Marine\",0,1,PointFromId(5),0.0);}"
        "void badStyle(){UnitCreate(1,\"Marine\",1,1,PointFromId(5),0.0);}"
        "void badBudget(){UnitCreate(4097,\"Marine\",0,1,PointFromId(5),0.0);}"
        "bool nested; bool OnCreated(bool testConds,bool runActions){if(runActions){"
        "if(UnitLastCreated()!=EventUnit()||UnitLastCreatedGroup()==null){UnitSetCustomValue(EventUnit(),12,1.0);}"
        "if(!nested){nested=true;unitgroup result=UnitCreate(1,\"Marine\",0,1,PointFromId(5),90.0);"
        "if(UnitLastCreatedGroup()!=result||UnitLastCreated()!=UnitGroupUnit(result,1)){UnitSetCustomValue(EventUnit(),13,1.0);}}}return true;}"
        "void main(){trigger t=TriggerCreate(\"OnCreated\");TriggerAddEventUnitCreated(t,null,\"\",\"\");"
        "UnitGroupEmpty();UnitGroupEmpty();UnitGroupEmpty();"
        "unitgroup outer=UnitCreate(2,\"Marine\",0,1,PointFromId(5),45.0);"
        "unit first=UnitGroupUnit(outer,1);unit last=UnitGroupUnit(outer,2);"
        "if(outer!=UnitLastCreatedGroup()||last!=UnitLastCreated()||first==last){UnitSetCustomValue(first,10,1.0);}"
        "if(UnitGroupUnitFromEnd(outer,1)!=last||UnitGroupUnitFromEnd(outer,2)!=first||UnitGroupUnitFromEnd(outer,0)!=null||UnitGroupUnitFromEnd(outer,3)!=null){UnitSetCustomValue(first,14,1.0);}"
        "int reverse=UnitGroupCount(outer,0);int visited=0;for(;;reverse-=1){unit u=UnitGroupUnitFromEnd(outer,reverse);if(u==null){break;}visited+=1;}"
        "if(visited!=2){UnitSetCustomValue(first,15,1.0);}"
        "unitgroup empty=UnitCreate(0,\"Marine\",0,1,PointFromId(5),45.0);"
        "if(UnitLastCreated()!=null||empty!=UnitLastCreatedGroup()||UnitGroupUnit(empty,1)!=null||UnitGroupUnitFromEnd(empty,1)!=null){UnitSetCustomValue(first,11,1.0);} }";
    T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY));
    if (!jass_rterror_pending(vm)) jass_callbyname(vm,"main",false);
    T_ASSERT(!jass_rterror_pending(vm));
    T_EQ(globals.num_edicts,3);
    T_FEQ(sc2_edicts[0].unit.custom[10],0,0.001f); T_FEQ(sc2_edicts[0].unit.custom[11],0,0.001f);
    T_FEQ(sc2_edicts[0].unit.custom[12],0,0.001f); T_FEQ(sc2_edicts[0].unit.custom[13],0,0.001f);
    T_FEQ(sc2_edicts[0].unit.custom[14],0,0.001f);
    T_FEQ(sc2_edicts[0].unit.custom[15],0,0.001f);
    jass_callbyname(vm,"badNegative",false); T_ASSERT(jass_rterror_pending(vm)); jass_rterror_clear(vm);
    jass_callbyname(vm,"badStyle",false); T_ASSERT(jass_rterror_pending(vm)); jass_rterror_clear(vm);
    jass_callbyname(vm,"badBudget",false); T_ASSERT(jass_rterror_pending(vm)); jass_rterror_clear(vm);
    T_EQ(globals.num_edicts,3);
    jass_close(vm); galaxy_reset(); SC2_MapShutdown();
    sc2_level=saved_level; globals=saved_globals; gi=saved; game_test_media=saved_media;
}

static void sc2_test_wait_for_projectile(edict_t *source,edict_t *target,cstring_t link) {
    sc2WeaponCombatView_t combat;
    T_ASSERT(SC2_MapWeaponCombat(link,&combat));
    float speed=0.0f;
    for (uint32_t i=0;i<combat.effect_count;i++) if (combat.effects[i].kind==SC2_COMBAT_LAUNCH_MISSILE)
        speed=MAX(speed,combat.effects[i].speed);
    if (speed>0.0f) {
        uint32_t travel=(uint32_t)ceilf(Vector2_distance(&source->s.origin2,&target->s.origin2)/speed*1000.0f)+1u;
        sc2_test_time+=travel;
        SC2_RunFrame();
    }
}

TEST(sc2_control, retail_tank_effects_turret_and_cooldown) {
    struct game_import saved=gi;
    uint32_t saved_n=globals.num_edicts,saved_max=globals.max_clients;
    sc2Level_t saved_level=sc2_level;
    gi.GetTime=sc2_test_clock; gi.LinkEntity=sc2_test_link; gi.UnlinkEntity=sc2_test_link;
    gi.Write=sc2_test_write; gi.unicast=sc2_test_unicast;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    memset(sc2_edicts,0,sizeof(sc2_edicts)); memset(&sc2_level,0,sizeof(sc2_level));
    memset(sc2_players,0,sizeof(sc2_players));
    globals.max_clients=0; globals.num_edicts=12; sc2_test_time=100;
    edict_t *tank=&sc2_edicts[1],*target=&sc2_edicts[2];
    *tank=(edict_t){.inuse=true,.selected=2,.s={.number=1,.player=1,.model=1,.origin={2,0,0}}};
    sc2MapObject_t object;
    T_ASSERT(SC2_MapResolveUnit("SiegeTankSieged",&object));
    SC2_UnitInit(tank,&object);
    T_ASSERT(tank->order.turreted);
    T_STREQ(tank->unit.weapons[0].turret,"SiegeTankSieged");
    for (uint32_t i=2;i<globals.num_edicts;i++) {
        sc2_edicts[i]=(edict_t){.inuse=true,.s={.number=i,.player=2,.model=1,.origin={2,2,0}}};
        sc2_edicts[i].unit=(sc2UnitState_t){.initialized=true,.radius=0.25f,.vitals={{200,200,0}}};
    }
    float distances[]={0,0.2f,0.6f,1.1f,1.3f,0.2f,0.2f,0.2f,0.2f,0.2f};
    for (int i=0;i<10;i++) sc2_edicts[i+2].s.origin.x+=distances[i];
    sc2_edicts[7].s.player=1; /* authored search does not exclude allies */
    sc2_edicts[8].move.flying=true;
    sc2_edicts[9].unit.states=1u<<SC2_UNIT_INVULNERABLE;
    sc2_edicts[10].unit.states=1u<<SC2_UNIT_HIDDEN;
    sc2_edicts[11].unit.vitals[0].value=0;
    struct client_s client_state={.ps={.number=1}};
    edict_t client={.client=&client_state};
    T_ASSERT(SC2_CommandTarget(&client,2));
    SC2_RunFrame();
    sc2_test_wait_for_projectile(tank,target,tank->unit.weapons[0].link);
    float expected[]={140,140,170,185,200,140,200,200,200,0};
    for (int i=0;i<10;i++) T_FEQ(sc2_edicts[i+2].unit.vitals[0].value,expected[i],0.001f);
    T_FEQ(tank->s.angle,0,0.001f);
    T_FEQ(SC2_UnpackTurretAngle(tank->s.hover_value),(float)M_PI/2,0.001f);
    sc2_test_time+=100; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value,140,0.001f);
    sc2_test_time=3100; SC2_RunFrame();
    sc2_test_wait_for_projectile(tank,target,tank->unit.weapons[0].link);
    T_FEQ(target->unit.vitals[0].value,80,0.001f);
    /* Complementary radius validator chooses directed damage for large targets. */
    target->unit.radius=1.25f;
    for (int i=2;i<11;i++) sc2_edicts[i].unit.vitals[0].value=200;
    sc2_test_time=6100; SC2_RunFrame();
    sc2_test_wait_for_projectile(tank,target,tank->unit.weapons[0].link);
    T_FEQ(target->unit.vitals[0].value,140,0.001f);
    T_FEQ(sc2_edicts[3].unit.vitals[0].value,200,0.001f);
    target->unit.radius=0.25f; target->unit.vitals[0].value=1; sc2_edicts[3].unit.vitals[0].value=1;
    sc2_test_time=9100; SC2_RunFrame();
    sc2_test_wait_for_projectile(tank,target,tank->unit.weapons[0].link);
    T_FEQ(tank->unit.kills,2,0.001f);
    T_ASSERT(target->svflags&SVF_DEADMONSTER); T_ASSERT(sc2_edicts[3].svflags&SVF_DEADMONSTER);
    /* A different amount, inherited set, changed bands and a removed outer band. */
    sc2WeaponPresentation_t weapon;
    T_ASSERT(SC2_MapWeaponPresentation("TestCannon",&weapon));
    for (int i=2;i<11;i++) { sc2_edicts[i].unit.vitals[0].value=200; sc2_edicts[i].svflags=0; }
    SC2_WeaponDamage(tank,target,&weapon);
    T_FEQ(target->unit.vitals[0].value,163,0.001f);
    T_FEQ(sc2_edicts[3].unit.vitals[0].value,170.4f,0.001f);
    T_FEQ(sc2_edicts[4].unit.vitals[0].value,185.2f,0.001f);
    T_FEQ(sc2_edicts[5].unit.vitals[0].value,200,0.001f);
    /* Morph uses the native binding and preserves the unit handle, map ID and script locks. */
    SC2_InitGalaxyHost(); galaxy_reset();
    tank->unit.map_id=72; tank->unit.custom[3]=123;
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate();
    char script[]="native unit UnitFromId(int id); native bool UnitTransformUnit(unit u,string t);"
        "native void UnitSetState(unit u,int s,bool v); native bool UnitTestState(unit u,int s);"
        "native void UnitSetCustomValue(unit u,int i,fixed v); native fixed UnitGetCustomValue(unit u,int i);"
        "void main(){unit u=UnitFromId(72); UnitSetState(u,11,true); UnitSetState(u,9,true);"
        "if(UnitTransformUnit(u,\"Marine\") && UnitFromId(72)==u && UnitGetCustomValue(u,3)==123.0 && UnitTestState(u,9))"
        "{UnitSetCustomValue(u,63,1.0);} }";
    T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY)); jass_callbyname(vm,"main",false);
    T_ASSERT(!jass_rterror_pending(vm)); T_FEQ(tank->unit.custom[63],1,0.001f);
    T_ASSERT(!SC2_UnitIsBurrowed(&tank->unit)); T_EQ(tank->s.hover_value,0);
    T_ASSERT(!tank->order.turreted); T_EQ(tank->order.target,0);
    jass_close(vm); galaxy_reset();
    SC2_MapShutdown(); memset(sc2_edicts,0,sizeof(sc2_edicts));
    globals.num_edicts=saved_n; globals.max_clients=saved_max; sc2_level=saved_level; gi=saved;
}

TEST(sc2_control, unit_filter_uses_retail_target_filter_bits) {
    struct game_import saved_gi = gi;
    struct game_export saved_globals = globals;
    sc2Level_t saved_level = sc2_level;
    struct client_s saved_client = sc2_clients[0];
    edict_t saved_edicts[3] = { sc2_edicts[0], sc2_edicts[1], sc2_edicts[2] };
    sc2PlayerState_t saved_players[32];
    memcpy(saved_players, sc2_players, sizeof(saved_players));
    SC2_MapSetHost(&(sc2MapHost_t){ .read_file=Game_ReadFile, .free_file=gi.MemFree,
        .mem_alloc=gi.MemAlloc, .mem_free=gi.MemFree });
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));

    globals.max_clients = 1; globals.num_edicts = 3;
    sc2_edicts[0] = (edict_t){ .inuse=true, .client=&sc2_clients[0] };
    sc2_clients[0].ps.number = 1;
    sc2_edicts[1] = (edict_t){ .inuse=true, .s={ .number=1, .player=1, .model=1 } };
    sc2_edicts[1].unit = (sc2UnitState_t){ .initialized=true, .map_id=72,
        .target_flags=SC2_MapUnitTargetFlags("Marine"),
        .states=(1u<<SC2_UNIT_HIDDEN)|(1u<<SC2_UNIT_INVULNERABLE),
        .vitals={{100,100,0},{25,25,0},{10,10,0}} };
    sc2_edicts[2] = (edict_t){ .inuse=true, .s={ .number=2, .player=1, .model=1 } };
    sc2_edicts[2].unit = (sc2UnitState_t){ .initialized=true, .map_id=73,
        .target_flags=SC2_MapUnitTargetFlags("Marine"), .vitals={{0,100,0}} };
    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){ .MemAlloc=sc2_test_alloc, .MemFree=free,
        .galaxy_natives=galaxy_get_natives() });
    jass_t *vm = jass_newstate(); T_ASSERT(vm != NULL); sc2_level.vm = vm;
    char script[] =
        "native unit UnitFromId(int id); native unitfilter UnitFilter(int a,int b,int c,int d);"
        "native bool UnitFilterMatch(unit u,int p,unitfilter f);"
        "native void UnitSetCustomValue(unit u,int i,fixed v);"
        "void main(){unit live=UnitFromId(72);unit dead=UnitFromId(73);"
        "unitfilter rejectDead=UnitFilter(0,0,0,4);unitfilter requireDead=UnitFilter(0,4,0,0);"
        "unitfilter requireHidden=UnitFilter(0,16,0,0);unitfilter requireInvulnerable=UnitFilter(0,64,0,0);"
        "unitfilter requireEnergy=UnitFilter(0,128,0,0);unitfilter requireShields=UnitFilter(0,256,0,0);"
        "unitfilter lowBits=UnitFilter(0,0,(1<<14)|(1<<21),0);"
        "unitfilter preventDefeat=UnitFilter(0,0,1<<27,0);"
        "if(UnitFilterMatch(live,1,rejectDead)){UnitSetCustomValue(live,0,1.0);}"
        "if(UnitFilterMatch(live,1,requireDead)){UnitSetCustomValue(live,1,1.0);}"
        "if(UnitFilterMatch(live,1,requireHidden)){UnitSetCustomValue(live,2,1.0);}"
        "if(UnitFilterMatch(live,1,requireInvulnerable)){UnitSetCustomValue(live,3,1.0);}"
        "if(UnitFilterMatch(live,1,requireEnergy)){UnitSetCustomValue(live,4,1.0);}"
        "if(UnitFilterMatch(live,1,requireShields)){UnitSetCustomValue(live,5,1.0);}"
        "if(UnitFilterMatch(live,1,lowBits)){UnitSetCustomValue(live,6,1.0);}"
        "if(UnitFilterMatch(live,1,preventDefeat)){UnitSetCustomValue(live,7,1.0);}"
        "if(UnitFilterMatch(dead,1,rejectDead)){UnitSetCustomValue(dead,0,1.0);}"
        "if(UnitFilterMatch(dead,1,requireDead)){UnitSetCustomValue(dead,1,1.0);}}"
        "void unsupportedUnderConstruction(){unitfilter f=UnitFilter(0,2,0,0);"
        "UnitFilterMatch(UnitFromId(72),1,f);}"
        "void unsupportedBit17(){unitfilter f=UnitFilter(0,0,1<<17,0);"
        "UnitFilterMatch(UnitFromId(72),1,f);} ";
    bool const loaded = jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY);
    T_ASSERT(loaded);
    if (loaded) jass_callbyname(vm, "main", false);
    T_ASSERT(!jass_rterror_pending(vm));
    T_FEQ(sc2_edicts[1].unit.custom[0],1,0.001f);
    T_FEQ(sc2_edicts[1].unit.custom[1],0,0.001f);
    T_FEQ(sc2_edicts[1].unit.custom[2],1,0.001f);
    T_FEQ(sc2_edicts[1].unit.custom[3],1,0.001f);
    T_FEQ(sc2_edicts[1].unit.custom[4],1,0.001f);
    T_FEQ(sc2_edicts[1].unit.custom[5],1,0.001f);
    T_FEQ(sc2_edicts[1].unit.custom[6],1,0.001f);
    T_FEQ(sc2_edicts[1].unit.custom[7],1,0.001f);
    T_FEQ(sc2_edicts[2].unit.custom[0],0,0.001f);
    T_FEQ(sc2_edicts[2].unit.custom[1],1,0.001f);
    jass_callbyname(vm, "unsupportedUnderConstruction", false);
    T_ASSERT(jass_rterror_pending(vm));
    T_ASSERT(!strcmp(jass_rterror_message(vm), "Unsupported Galaxy unit filter bits"));
    jass_rterror_clear(vm);
    jass_callbyname(vm, "unsupportedBit17", false);
    T_ASSERT(jass_rterror_pending(vm));
    T_ASSERT(!strcmp(jass_rterror_message(vm), "Unsupported Galaxy unit filter bits"));
    jass_rterror_clear(vm);
    jass_close(vm); galaxy_reset(); SC2_MapShutdown();
    memcpy(sc2_edicts, saved_edicts, sizeof(saved_edicts));
    sc2_clients[0] = saved_client;
    memcpy(sc2_players, saved_players, sizeof(saved_players));
    globals = saved_globals; gi = saved_gi; sc2_level = saved_level;
}
