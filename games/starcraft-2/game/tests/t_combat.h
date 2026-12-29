/* Focused combat/catalog regressions driven through the production game path. */
#include "shared/test.h"

static uint32_t sc2_runtime_combat_no_box(box2_t const *area,edict_t **list,uint32_t maxcount,bool (*pred)(edict_t const *)) {
    (void)area; (void)list; (void)maxcount; (void)pred; return 0;
}

typedef struct {
    struct game_import imports;
    struct game_export globals;
    sc2Level_t level;
    edict_t edicts[5];
    struct client_s client;
    sc2PlayerState_t players[32];
    uint32_t time;
} sc2RuntimeCombatSaved_t;

static void sc2_runtime_combat_begin(sc2RuntimeCombatSaved_t *saved) {
    saved->imports=gi; saved->globals=globals; saved->level=sc2_level;
    memcpy(saved->edicts,sc2_edicts,sizeof(saved->edicts)); saved->client=sc2_clients[0];
    memcpy(saved->players,sc2_players,sizeof(saved->players)); saved->time=sc2_test_time;
    SC2_CombatReset();
    gi.GetTime=sc2_test_clock; gi.LinkEntity=sc2_test_link; gi.UnlinkEntity=sc2_test_link;
    gi.Write=sc2_test_write; gi.unicast=sc2_test_unicast; gi.BoxEdicts=sc2_runtime_combat_no_box;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    memset(&sc2_level,0,sizeof(sc2_level)); memset(sc2_edicts,0,sizeof(saved->edicts));
    memset(sc2_players,0,sizeof(saved->players)); sc2_clients[0]=(struct client_s){0};
    sc2_clients[0].ps.number=1; sc2_edicts[0]=(edict_t){.client=&sc2_clients[0]};
    globals.edicts=sc2_edicts; globals.max_clients=0; globals.num_edicts=3; globals.max_edicts=SC2_MAX_EDICTS;
    sc2_test_time=100;
}
static void sc2_runtime_combat_end(sc2RuntimeCombatSaved_t const *saved) {
    SC2_CombatReset(); SC2_MapShutdown();
    gi=saved->imports; globals=saved->globals; sc2_level=saved->level;
    memcpy(sc2_edicts,saved->edicts,sizeof(saved->edicts)); sc2_clients[0]=saved->client;
    memcpy(sc2_players,saved->players,sizeof(saved->players)); sc2_test_time=saved->time;
}
static bool sc2_runtime_combat_unit(edict_t *ent,cstring_t type,uint32_t number,
                                    uint32_t player,float x,float y) {
    sc2MapObject_t object;
    if (!SC2_MapResolveUnit(type,&object)) return false;
    *ent=(edict_t){.inuse=true,.s={.number=number,.player=player,.model=1,
                                  .origin2={x,y},.scale=1}};
    SC2_UnitInit(ent,&object); ent->s.radius=SC2_ObjectRadius(&object);
    ent->collision=SC2_ObjectCollisionRadius(&object,ent->s.radius);
    ent->move.mobile=SC2_ObjectIsMobile(&object); ent->move.flying=!strcasecmp(object.mover,"Fly");
    ent->move.speed=ent->unit.speed; ent->move.height=object.move_height;
    return true;
}
static void sc2_runtime_combat_set_weapon(edict_t *unit,cstring_t weapon) {
    unit->unit.weapon_n=1; unit->unit.weapons[0]=(sc2UnitWeapon_t){0};
    snprintf(unit->unit.weapons[0].link,sizeof(unit->unit.weapons[0].link),"%s",weapon);
}
static float sc2_runtime_combat_total(edict_t const *unit) {
    return unit->unit.vitals[0].value+unit->unit.vitals[2].value;
}
static int32_t sc2_runtime_combat_behavior_count(edict_t const *unit,cstring_t link) {
    for (uint32_t i=0;i<unit->unit.behavior_n;i++)
        if (!strcmp(unit->unit.behaviors[i].link,link)) return unit->unit.behaviors[i].count;
    return 0;
}

TEST(sc2_control, effect_switch_uses_ordered_validator_cases_and_default) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    sc2_runtime_combat_set_weapon(source,"RuntimeSwitchWeapon");
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeSwitchWeapon",&combat));
    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeStructureType",2,2,12,10));
    target->unit.radius=1.0f;
    float before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    T_ASSERT(SC2_WeaponCanTarget(source,target,&combat));
    SC2_WeaponFire(source,target,"RuntimeSwitchWeapon");
    T_FEQ(before-(target->unit.vitals[0].value+target->unit.vitals[2].value),15.0f,0.001f);

    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeStructureType",2,2,12,10));
    T_ASSERT(target->unit.vitals[0].max_value>11.0f);
    target->unit.radius=2.0f; before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    T_ASSERT(SC2_WeaponCanTarget(source,target,&combat));
    SC2_WeaponFire(source,target,"RuntimeSwitchWeapon");
    T_FEQ(before-(target->unit.vitals[0].value+target->unit.vitals[2].value),4.0f,0.001f);

    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    target->unit.radius=2.0f; before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    T_ASSERT(SC2_WeaponCanTarget(source,target,&combat));
    SC2_WeaponFire(source,target,"RuntimeSwitchWeapon");
    T_ASSERT(before>target->unit.vitals[0].value+target->unit.vitals[2].value);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, enum_area_scans_ground_targets_with_unit_radius) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*center=&sc2_edicts[2],*neighbor=&sc2_edicts[3],*friend=&sc2_edicts[4];
    globals.num_edicts=5;
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    sc2_runtime_combat_set_weapon(source,"RuntimeAreaWeapon");
    T_ASSERT(sc2_runtime_combat_unit(center,"Marine",2,2,12,10));
    T_ASSERT(sc2_runtime_combat_unit(neighbor,"Marine",3,2,12.8f,10));
    T_ASSERT(sc2_runtime_combat_unit(friend,"Marine",4,1,12.8f,10));
    float center_before=center->unit.vitals[0].value+center->unit.vitals[2].value;
    float neighbor_before=neighbor->unit.vitals[0].value+neighbor->unit.vitals[2].value;
    float friend_before=friend->unit.vitals[0].value+friend->unit.vitals[2].value;
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeAreaWeapon",&combat));
    T_ASSERT(SC2_WeaponCanTarget(source,center,&combat));
    SC2_WeaponFire(source,center,"RuntimeAreaWeapon");
    T_FEQ(center_before-(center->unit.vitals[0].value+center->unit.vitals[2].value),11.0f,0.001f);
    T_FEQ(neighbor_before-(neighbor->unit.vitals[0].value+neighbor->unit.vitals[2].value),11.0f,0.001f);
    T_FEQ(friend->unit.vitals[0].value+friend->unit.vitals[2].value,friend_before,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, enum_area_arc_and_search_filters_preserve_direction) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*center=&sc2_edicts[2],*forward=&sc2_edicts[3],*ally=&sc2_edicts[4],*off_axis=&sc2_edicts[5];
    globals.num_edicts=6;
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(center,"Marine",2,2,12,10));
    T_ASSERT(sc2_runtime_combat_unit(forward,"Marine",3,2,13,10));
    T_ASSERT(sc2_runtime_combat_unit(ally,"Marine",4,1,13,10.5f));
    T_ASSERT(sc2_runtime_combat_unit(off_axis,"Marine",5,2,12,12));
    float center_before=center->unit.vitals[0].value+center->unit.vitals[2].value;
    float forward_before=forward->unit.vitals[0].value+forward->unit.vitals[2].value;
    float ally_before=ally->unit.vitals[0].value+ally->unit.vitals[2].value;
    float off_axis_before=off_axis->unit.vitals[0].value+off_axis->unit.vitals[2].value;
    sc2CombatEffect_t const *effects=NULL; uint32_t effect_count=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeConeArea",&effects,&effect_count));
    sc2WeaponCombatView_t view={.effects=effects,.effect_count=effect_count};
    T_ASSERT(SC2_CombatRunEffect(source,center,center,&view,"RuntimeConeArea",gi.GetTime()));
    T_ASSERT(center->unit.vitals[0].value+center->unit.vitals[2].value<center_before);
    T_ASSERT(forward->unit.vitals[0].value+forward->unit.vitals[2].value<forward_before);
    T_FEQ(ally->unit.vitals[0].value+ally->unit.vitals[2].value,ally_before,0.001f);
    T_FEQ(off_axis->unit.vitals[0].value+off_axis->unit.vitals[2].value,off_axis_before,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, enum_area_respects_outer_target_identity) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*center=&sc2_edicts[2],*outer=&sc2_edicts[3];
    globals.num_edicts=4;
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(center,"Marine",2,2,12,10));
    T_ASSERT(sc2_runtime_combat_unit(outer,"Marine",3,2,13,10));
    float const center_before=center->unit.vitals[0].value+center->unit.vitals[2].value;
    float const outer_before=outer->unit.vitals[0].value+outer->unit.vitals[2].value;
    sc2CombatEffect_t const *effects=NULL; uint32_t count=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeOuterTargetArea",&effects,&count));
    sc2WeaponCombatView_t view={.effects=effects,.effect_count=count};
    T_ASSERT(SC2_CombatRunEffect(source,center,outer,&view,"RuntimeOuterTargetArea",gi.GetTime()));
    T_ASSERT(center->unit.vitals[0].value+center->unit.vitals[2].value<center_before);
    T_FEQ(outer->unit.vitals[0].value+outer->unit.vitals[2].value,outer_before,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, launch_missile_spawns_targetable_flight_edict) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    sc2WeaponCombatView_t missile_weapon={0},interceptor={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeMissileWeapon",&missile_weapon));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeMissileInterceptWeapon",&interceptor));
    uint32_t const before_edicts=globals.num_edicts;
    SC2_WeaponFire(source,target,"RuntimeMissileWeapon");
    T_EQ(SC2_CombatProjectileCount(),1u);
    T_ASSERT(globals.num_edicts>before_edicts);
    edict_t *missile=NULL;
    for (uint32_t i=before_edicts;i<globals.num_edicts;i++)
        if (sc2_edicts[i].inuse && (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) missile=&sc2_edicts[i];
    T_ASSERT(missile!=NULL);
    if (missile) T_ASSERT(SC2_WeaponCanTarget(source,missile,&interceptor));
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, unit_behavior_expire_effect_runs_after_authored_duration) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *unit=&sc2_edicts[1];
    T_ASSERT(sc2_runtime_combat_unit(unit,"RuntimeExpiringUnit",1,1,10,10));
    T_ASSERT(SC2_UnitAlive(&unit->unit));
    T_EQ(unit->unit.behavior_n,1u);
    T_FEQ(unit->unit.behaviors[0].duration,0.2f,0.001f);
    SC2_RunFrame();
    T_ASSERT(SC2_UnitAlive(&unit->unit));
    T_FEQ(unit->unit.behaviors[0].duration,0.1f,0.001f);
    sc2_test_time+=FRAMETIME; SC2_RunFrame();
    T_ASSERT(SC2_UnitAlive(&unit->unit));
    T_EQ(unit->unit.behavior_n,0u);
    sc2_test_time+=FRAMETIME; SC2_RunFrame();
    T_ASSERT(!SC2_UnitAlive(&unit->unit));
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, magazine_lifecycle_rejects_non_edict_addresses) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *owner=&sc2_edicts[1];
    T_ASSERT(sc2_runtime_combat_unit(owner,"RuntimeMagazineOwner",1,1,10,10));
    T_EQ(SC2_MagazineLoaded(owner,0),3u);
    edict_t outside={.inuse=true,.unit=owner->unit};
    SC2_MagazineInit(&outside);
    SC2_MagazineForget(&outside);
    T_EQ(SC2_MagazineLoaded(owner,0),3u);
    SC2_MagazineForget(owner);
    T_EQ(SC2_MagazineLoaded(owner,0),0u);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, create_unit_effect_spawns_and_runs_spawn_effect) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=200.0f;
    float const target_before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    sc2WeaponCombatView_t create={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeCreateUnitWeapon",&create));
    SC2_WeaponFire(source,target,"RuntimeCreateUnitWeapon");
    edict_t *spawned=NULL;
    for (uint32_t i=3;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse && sc2_edicts[i].unit.initialized &&
        !strcmp(sc2_edicts[i].unit.type,"RuntimeChild")) { spawned=&sc2_edicts[i]; break; }
    T_ASSERT(spawned!=NULL);
    if (spawned) {
        T_EQ(spawned->s.player,1u);
        T_ASSERT(spawned->unit.vitals[0].value<spawned->unit.vitals[0].max_value);
    }
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_before,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, authored_generated_ammo_uses_mover_flight_without_dummy_unit) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    float const target_before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeGeneratedAmmoWeapon",&combat));
    SC2_WeaponFire(source,target,"RuntimeGeneratedAmmoWeapon");
    T_EQ(SC2_CombatProjectileCount(),0u);
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_before,0.001f);
    sc2_test_time=216; SC2_CombatTick();
    T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_before,0.001f);
    sc2_test_time=217; SC2_CombatTick();
    T_EQ(SC2_CombatTestImpactCount(),1u);
    T_ASSERT(target->unit.vitals[0].value+target->unit.vitals[2].value<target_before);
    sc2CombatImpactObservation_t impact={0};
    T_ASSERT(SC2_CombatTestLastImpact(&impact));
    T_EQ(impact.source,source->s.number); T_EQ(impact.target,target->s.number); T_EQ(impact.due,217u);
    T_ASSERT(!strcmp(impact.effect_id,"RuntimeHit"));
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, missile_arrival_runs_damage_free_impact_event) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    float const target_before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    T_ASSERT(SC2_CombatTestImpactCount()==0);
    SC2_WeaponFire(source,target,"RuntimeEventMissileWeapon");
    T_EQ(SC2_CombatProjectileCount(),1u);
    sc2_test_time=299; SC2_CombatTick();
    T_EQ(SC2_CombatTestImpactCount(),0u);
    T_EQ(SC2_CombatProjectileCount(),1u);
    sc2_test_time=300; SC2_CombatTick();
    T_EQ(SC2_CombatTestImpactCount(),1u);
    T_EQ(SC2_CombatProjectileCount(),0u);
    sc2CombatImpactObservation_t impact={0};
    T_ASSERT(SC2_CombatTestLastImpact(&impact));
    T_EQ(impact.source,source->s.number);
    T_EQ(impact.target,target->s.number);
    T_EQ(impact.due,300u);
    T_ASSERT(!strcmp(impact.effect_id,"RuntimeEventOnlyImpact"));
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_before,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, impactless_missile_lives_for_authored_flight_time) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    float const target_health=target->unit.vitals[0].value+target->unit.vitals[2].value;
    SC2_WeaponFire(source,target,"RuntimeUtilityWeapon");
    T_EQ(SC2_CombatProjectileCount(),1u);
    sc2_test_time=299; SC2_CombatTick();
    T_EQ(SC2_CombatProjectileCount(),1u);
    sc2_test_time=300; SC2_CombatTick();
    T_EQ(SC2_CombatProjectileCount(),0u);
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_health,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, modify_unit_applies_marker_hide_and_vital_delta) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    source->unit.vitals[1].max_value=100.0f; source->unit.vitals[1].value=50.0f;
    SC2_WeaponFire(source,target,"RuntimeEnergyDrainWeapon");
    T_FEQ(source->unit.vitals[1].value,40.0f,0.001f);
    SC2_WeaponFire(source,target,"RuntimeModifyUnitWeapon");
    T_ASSERT(SC2_UnitHidden(&source->unit));
    T_ASSERT(SC2_UnitAlive(&target->unit));
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, missile_only_weapon_intercepts_live_projectile) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    sc2WeaponCombatView_t launch={0},intercept={0},active_gate={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeMissileWeapon",&launch));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeNullifyTargetWeapon",&intercept));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeMissileActiveGateWeapon",&active_gate));
    float const target_health=target->unit.vitals[0].value+target->unit.vitals[2].value;
    SC2_WeaponFire(source,target,"RuntimeMissileWeapon");
    edict_t *missile=NULL;
    for (uint32_t i=3;i<globals.num_edicts;i++)
        if (sc2_edicts[i].inuse && (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) missile=&sc2_edicts[i];
    T_ASSERT(missile!=NULL);
    if (missile) {
        T_ASSERT(SC2_WeaponCanTarget(source,missile,&intercept));
        float missile_before=missile->unit.vitals[0].value+missile->unit.vitals[2].value;
        SC2_WeaponFire(source,missile,"RuntimeMissileActiveGateWeapon");
        T_ASSERT(missile->unit.vitals[0].value+missile->unit.vitals[2].value<missile_before);
        SC2_WeaponFire(source,missile,"RuntimeNullifyTargetWeapon");
        T_ASSERT(!SC2_UnitAlive(&missile->unit));
    }
    sc2_test_time=300; SC2_CombatTick();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_health,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, missile_cancels_when_target_edict_is_reused) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    float const target_health=target->unit.vitals[0].value+target->unit.vitals[2].value;
    SC2_WeaponFire(source,target,"RuntimeMissileWeapon");
    T_ASSERT(globals.num_edicts>3);
    SC2_UnitRemove(target);
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    sc2_test_time=300; SC2_CombatTick();
    T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_health,0.001f);
    bool missile_remains=false;
    for (uint32_t i=3;i<globals.num_edicts;i++) missile_remains|=sc2_edicts[i].inuse && (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE));
    T_ASSERT(!missile_remains);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, combat_reset_preserves_reused_projectile_edict) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    SC2_WeaponFire(source,target,"RuntimeMissileWeapon");
    edict_t *projectile=NULL;
    for (uint32_t i=3;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
        (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) projectile=&sc2_edicts[i];
    T_ASSERT(projectile!=NULL);
    if (projectile) {
        uint32_t const number=projectile->s.number,old_identity=projectile->combat_identity;
        projectile->inuse=false;
        T_ASSERT(sc2_runtime_combat_unit(projectile,"Marine",number,3,14,10));
        uint32_t new_identity=SC2_CombatAssignIdentity(projectile);
        T_ASSERT(new_identity!=old_identity);
        SC2_CombatReset();
        T_ASSERT(projectile->inuse && SC2_UnitAlive(&projectile->unit));
        T_EQ(projectile->combat_identity,new_identity);
    }
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, combat_tick_preserves_reused_projectile_edict) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    SC2_WeaponFire(source,target,"RuntimeMissileWeapon");
    edict_t *projectile=NULL;
    for (uint32_t i=3;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
        (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) projectile=&sc2_edicts[i];
    T_ASSERT(projectile!=NULL);
    if (projectile) {
        uint32_t const number=projectile->s.number,old_identity=projectile->combat_identity;
        projectile->inuse=false;
        T_ASSERT(sc2_runtime_combat_unit(projectile,"Marine",number,3,14,10));
        uint32_t const new_identity=SC2_CombatAssignIdentity(projectile);
        T_ASSERT(new_identity!=old_identity);
        sc2_test_time=300; SC2_CombatTick();
        T_ASSERT(projectile->inuse && SC2_UnitAlive(&projectile->unit));
        T_EQ(projectile->combat_identity,new_identity);
    }
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, launched_missile_finishes_after_source_removal) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    float const target_health=target->unit.vitals[0].value+target->unit.vitals[2].value;
    SC2_WeaponFire(source,target,"RuntimeMissileWeapon");
    uint32_t missile_number=0;
    for (uint32_t i=3;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
        (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) missile_number=i;
    T_ASSERT(missile_number>0);
    SC2_UnitRemove(source);
    sc2_test_time=300; SC2_CombatTick();
    T_ASSERT(target->unit.vitals[0].value+target->unit.vitals[2].value<target_health);
    T_EQ(SC2_CombatTestImpactCount(),1u);
    sc2CombatImpactObservation_t impact={0};
    T_ASSERT(SC2_CombatTestLastImpact(&impact));
    T_EQ(impact.source,missile_number);
    T_EQ(impact.target,target->s.number);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, persistent_expire_enters_through_real_run_frame) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    source->unit.behavior_n=0; target->unit.behavior_n=0;
    source->unit.weapon_n=0; target->unit.weapon_n=0;
    target->unit.vitals[0].regen=0; target->unit.vitals[2].regen=0;
    float const total=target->unit.vitals[0].value+target->unit.vitals[2].value;
    SC2_WeaponFire(source,target,"RuntimeExpiryWeapon");
    SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,total,0.001f);
    sc2_test_time=999; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,total,0.001f);
    sc2_test_time=1000; SC2_RunFrame();
    /* RuntimeFilteredHit and RuntimeHit each lose one point to target armor. */
    T_FEQ(total-(target->unit.vitals[0].value+target->unit.vitals[2].value),13.0f,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, persistent_expire_effect_uses_authored_deadline) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    sc2_runtime_combat_set_weapon(source,"RuntimeExpiryWeapon");
    float const before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeExpiryWeapon",&combat));
    SC2_WeaponFire(source,target,"RuntimeExpiryWeapon");
    SC2_CombatTick();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,before,0.001f);
    sc2_test_time=999; SC2_CombatTick();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,before,0.001f);
    sc2_test_time=1000; SC2_CombatTick();
    T_FEQ(before-(target->unit.vitals[0].value+target->unit.vitals[2].value),13.0f,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, persistent_bursts_follow_initial_and_cumulative_periods) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    sc2WeaponCombatView_t combat={0};
    float const total0=target->unit.vitals[0].value+target->unit.vitals[2].value;
    T_ASSERT(SC2_MapWeaponCombat("RuntimeTimedBurstWeapon",&combat));
    SC2_WeaponFire(source,target,"RuntimeTimedBurstWeapon");
    sc2_test_time=399; SC2_CombatTick();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,total0,0.001f);
    sc2_test_time=400; SC2_CombatTick();
    T_FEQ(total0-(target->unit.vitals[0].value+target->unit.vitals[2].value),11.0f,0.001f);
    sc2_test_time=699; SC2_CombatTick();
    T_FEQ(total0-(target->unit.vitals[0].value+target->unit.vitals[2].value),11.0f,0.001f);
    sc2_test_time=700; SC2_CombatTick();
    T_FEQ(total0-(target->unit.vitals[0].value+target->unit.vitals[2].value),20.0f,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, persistent_zero_period_runs_after_initial_delay) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    float const total0=target->unit.vitals[0].value+target->unit.vitals[2].value;
    SC2_WeaponFire(source,target,"RuntimeZeroInitialBurstWeapon");
    sc2_test_time=299; SC2_CombatTick();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,total0,0.001f);
    sc2_test_time=300; SC2_CombatTick();
    T_FEQ(total0-(target->unit.vitals[0].value+target->unit.vitals[2].value),11.0f,0.001f);
    sc2_test_time=599; SC2_CombatTick();
    T_FEQ(total0-(target->unit.vitals[0].value+target->unit.vitals[2].value),11.0f,0.001f);
    sc2_test_time=600; SC2_CombatTick();
    T_FEQ(total0-(target->unit.vitals[0].value+target->unit.vitals[2].value),20.0f,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, persistent_periodic_validator_gates_each_authored_pulse) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2],
            *air_source=&sc2_edicts[3],*air_target=&sc2_edicts[4];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    T_ASSERT(sc2_runtime_combat_unit(air_source,"Marine",3,1,10,20));
    T_ASSERT(sc2_runtime_combat_unit(air_target,"Marine",4,2,12,20));
    globals.num_edicts=5;
    sc2CombatEffect_t const *effects=NULL; uint32_t effect_count=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeHit",&effects,&effect_count));
    sc2WeaponCombatView_t hit_view={.effects=effects,.effect_count=effect_count};
    float const target_life=target->unit.vitals[0].value,target_shields=target->unit.vitals[2].value;
    float const hit_before=sc2_runtime_combat_total(target);
    T_ASSERT(SC2_CombatRunEffect(source,target,target,&hit_view,"RuntimeHit",sc2_test_time));
    float const hit_delta=hit_before-sc2_runtime_combat_total(target);
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeFilteredHit",&effects,&effect_count));
    sc2WeaponCombatView_t filtered_view={.effects=effects,.effect_count=effect_count};
    float const filtered_before=sc2_runtime_combat_total(target);
    T_ASSERT(SC2_CombatRunEffect(source,target,target,&filtered_view,"RuntimeFilteredHit",sc2_test_time));
    float const filtered_delta=filtered_before-sc2_runtime_combat_total(target);
    SC2_UnitSetProperty(&target->unit,0,target_life); SC2_UnitSetProperty(&target->unit,8,target_shields); SC2_UnitChanged(target);
    T_ASSERT(hit_delta>0.0f); T_ASSERT(filtered_delta>0.0f);
    T_FEQ(hit_delta,11.0f,0.001f); T_FEQ(filtered_delta,2.0f,0.001f);
    float const before=sc2_runtime_combat_total(target),air_before=sc2_runtime_combat_total(air_target);
    source->order.kind=SC2_ORDER_ATTACK; source->order.target=target->s.number;
    air_source->order.kind=SC2_ORDER_ATTACK; air_source->order.target=air_target->s.number;
    SC2_WeaponFire(source,target,"RuntimeBurstWeapon");
    SC2_WeaponFire(air_source,air_target,"RuntimeBurstWeapon");
    float const initial_delta=hit_delta+filtered_delta;
    T_FEQ(before-sc2_runtime_combat_total(target),initial_delta,0.001f);
    T_FEQ(air_before-sc2_runtime_combat_total(air_target),initial_delta,0.001f);
    air_target->move.flying=true;
    sc2_test_time=380; SC2_CombatTick();
    T_FEQ(before-sc2_runtime_combat_total(target),initial_delta+filtered_delta,0.001f);
    T_FEQ(air_before-sc2_runtime_combat_total(air_target),initial_delta,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, alternate_attack_ability_class_enables_attack_order) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *unit=&sc2_edicts[1];
    T_ASSERT(sc2_runtime_combat_unit(unit,"Marine",1,1,10,10));
    unit->unit.abil_n=1;
    snprintf(unit->unit.abils[0].link,sizeof(unit->unit.abils[0].link),"RuntimeAlternateAttack");
    sc2OrderKind_t kind=SC2_ORDER_NONE;
    T_ASSERT(SC2_CommandSupported(unit,"RuntimeAlternateAttack","Execute"));
    T_ASSERT(SC2_CommandEnabled(unit,"RuntimeAlternateAttack,Execute",&kind));
    T_EQ(kind,SC2_ORDER_ATTACK);
    T_ASSERT(SC2_AttackCommandEnabled(unit));
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, authored_source_kill_targets_source_and_runs_death_lifecycle) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    float const target_health=target->unit.vitals[0].value+target->unit.vitals[2].value;
    sc2CombatEffect_t const *effects=NULL; uint32_t count=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeSelfKill",&effects,&count));
    sc2WeaponCombatView_t view={.effects=effects,.effect_count=count};
    T_ASSERT(SC2_CombatRunEffect(source,target,target,&view,"RuntimeSelfKill",gi.GetTime()));
    T_ASSERT(!SC2_UnitAlive(&source->unit));
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,target_health,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, active_behavior_passive_flag_filters_weapon_target) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    target->unit.behavior_n=1;
    snprintf(target->unit.behaviors[0].link,sizeof(target->unit.behaviors[0].link),"RuntimePassiveBehavior");
    target->unit.behaviors[0].count=1;
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimePassiveFilterWeapon",&combat));
    T_ASSERT(combat.weapon.target_excluded&(1ull<<SC2_TARGET_PASSIVE));
    T_ASSERT(target->unit.behavior_n>0);
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime("RuntimePassiveBehavior");
    T_ASSERT(runtime && (runtime->state_flags&SC2_BEHAVIOR_STATE_PASSIVE));
    T_ASSERT(!SC2_WeaponCanTarget(source,target,&combat));
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, active_behavior_filter_cycles_fail_closed_without_hiding_independent_flags) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeRequiresPassiveWeapon",&combat));
    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeSelfFilteredTarget",2,2,12,10));
    T_ASSERT(!SC2_WeaponCanTarget(source,target,&combat));
    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeIndependentPassiveTarget",2,2,12,10));
    T_ASSERT(SC2_WeaponCanTarget(source,target,&combat));
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, combined_and_behavior_count_validators_select_authored_cases) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeStructureType",2,2,12,10));
    target->unit.radius=1.0f;
    float before=target->unit.vitals[0].value;
    SC2_WeaponFire(source,target,"RuntimeCombinedWeapon");
    T_FEQ(before-target->unit.vitals[0].value,11.0f,0.001f);
    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeStructureType",2,2,12,10));
    target->unit.behavior_n=1;
    snprintf(target->unit.behaviors[0].link,sizeof(target->unit.behaviors[0].link),"RuntimePassiveBehavior");
    target->unit.behaviors[0].count=1;
    before=target->unit.vitals[0].value;
    SC2_WeaponFire(source,target,"RuntimeBehaviorCountWeapon");
    T_FEQ(before-target->unit.vitals[0].value,11.0f,0.001f);
    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeStructureType",2,2,12,10));
    before=target->unit.vitals[0].value;
    SC2_WeaponFire(source,target,"RuntimeBehaviorCountWeapon");
    T_FEQ(target->unit.vitals[0].value,before,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, negated_combines_and_default_cliff_location_select_authored_targets) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,0,0));
    T_ASSERT(sc2_runtime_combat_unit(target,"RuntimeStructureType",2,2,1,0));
    sc2WeaponCombatView_t negated={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeNegatedPredicateWeapon",&negated));
    target->unit.radius=1.0f;
    T_ASSERT(!SC2_WeaponCanTarget(source,target,&negated));
    target->unit.radius=1.5f;
    T_ASSERT(SC2_WeaponCanTarget(source,target,&negated));

    sc2Map_t *map=SC2_MapCurrent();
    sc2MapSyncCliffLevel_t *const original_cliff=map ? map->t3SyncCliffLevel : NULL;
    size_t const bytes=sizeof(sc2MapSyncCliffLevel_t)+4*sizeof(uint16_t);
    sc2MapSyncCliffLevel_t *grid=gi.MemAlloc((int)bytes);
    T_ASSERT(grid!=NULL);
    if (grid) {
        memset(grid,0,bytes); grid->width=2; grid->height=2;
        grid->data[0]=0; grid->data[1]=64; grid->data[2]=128; grid->data[3]=192;
        map->t3SyncCliffLevel=grid;
        int32_t level=0;
        T_ASSERT(SC2_MapCliffLevelAtPoint(1,0,&level)); T_EQ(level,1);
        sc2WeaponCombatView_t cliff={0};
        T_ASSERT(SC2_MapWeaponCombat("RuntimeCliffDefaultGateWeapon",&cliff));
        target->s.origin2=(vec2_t){1,0}; target->s.origin.x=1;
        T_ASSERT(SC2_WeaponCanTarget(source,target,&cliff));
        float const before=target->unit.vitals[0].value;
        SC2_WeaponFire(source,target,"RuntimeCliffDefaultGateWeapon");
        T_FEQ(before-target->unit.vitals[0].value,11.0f,0.001f);
        target->s.origin2=(vec2_t){0,0}; target->s.origin.x=0;
        T_ASSERT(SC2_MapCliffLevelAtPoint(0,0,&level)); T_EQ(level,0);
        T_ASSERT(!SC2_WeaponCanTarget(source,target,&cliff));
        map->t3SyncCliffLevel=original_cliff;
        gi.MemFree(grid);
    }
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, authored_behavior_effects_apply_and_remove_unit_state) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *unit=&sc2_edicts[1];
    T_ASSERT(sc2_runtime_combat_unit(unit,"Marine",1,1,10,10));
    uint32_t before_n=unit->unit.behavior_n;
    int32_t before_index=-1;
    for (uint32_t i=0;i<before_n;i++) if (!strcmp(unit->unit.behaviors[i].link,"RuntimeAttackBehavior")) before_index=(int32_t)i;
    int32_t before_count=before_index>=0 ? unit->unit.behaviors[before_index].count : 0;
    SC2_WeaponFire(unit,unit,"RuntimeApplyBehaviorWeapon");
    int32_t applied=-1;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,"RuntimeAttackBehavior")) applied=(int32_t)i;
    T_ASSERT(applied>=0);
    if (applied>=0) {
        T_EQ(unit->unit.behaviors[applied].count,before_count+1);
        T_FEQ(unit->unit.behaviors[applied].duration,4.0f,0.001f);
        unit->unit.behaviors[applied].duration=1.0f;
    }
    SC2_WeaponFire(unit,unit,"RuntimeApplyBehaviorWeapon");
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime("RuntimeAttackBehavior");
    uint32_t max_stack=runtime && runtime->max_stack_count_present ? runtime->max_stack_count : 1u;
    uint32_t expected_count=MIN((uint32_t)before_count+2u,max_stack);
    int32_t refreshed=-1;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,"RuntimeAttackBehavior")) refreshed=(int32_t)i;
    T_ASSERT(refreshed>=0);
    if (refreshed>=0) {
        T_EQ(unit->unit.behaviors[refreshed].count,expected_count);
        T_FEQ(unit->unit.behaviors[refreshed].duration,4.0f,0.001f);
    }
    SC2_WeaponFire(unit,unit,"RuntimeRemoveBehaviorWeapon");
    int32_t remaining=0;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++) if (!strcmp(unit->unit.behaviors[i].link,"RuntimeAttackBehavior")) remaining=unit->unit.behaviors[i].count;
    T_EQ(remaining,expected_count ? expected_count-1u : 0u);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, catalog_plural_shields_resolve) {
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    sc2MapObject_t plural={0}, singular={0};
    T_ASSERT(SC2_MapResolveUnit("ShieldedPluralFixture", &plural));
    T_FEQ(plural.unit_properties[8], 17.0f, 0.001f);
    T_FEQ(plural.unit_properties[10], 29.0f, 0.001f);
    T_FEQ(plural.unit_properties[11], 2.5f, 0.001f);
    T_ASSERT(SC2_MapResolveUnit("ShieldedSingularFixture", &singular));
    T_FEQ(singular.unit_properties[8], 13.0f, 0.001f);
    T_FEQ(singular.unit_properties[10], 23.0f, 0.001f);
    T_FEQ(singular.unit_properties[11], 1.5f, 0.001f);
    sc2UnitPresentation_t presentation;
    T_ASSERT(SC2_MapUnitPresentation("ShieldedPluralFixture", &presentation));
    T_FEQ(presentation.armor, 2.0f, 0.001f);
    T_FEQ(presentation.shield_armor, 3.0f, 0.001f);
    T_ASSERT(SC2_MapUnitPresentation("ShieldedZeroArmorFixture", &presentation));
    T_FEQ(presentation.shield_armor, 0.0f, 0.001f);
    SC2_MapShutdown();
}

TEST(sc2_control, shield_damage_absorbs_overflows_and_publishes) {
    struct game_import saved_gi=gi;
    struct game_export saved_globals=globals;
    sc2Level_t saved_level=sc2_level;
    sc2PlayerState_t saved_players[32];
    edict_t saved_edicts[3]={sc2_edicts[0],sc2_edicts[1],sc2_edicts[2]};
    memcpy(saved_players,sc2_players,sizeof(saved_players));
    gi.GetTime=sc2_test_clock; gi.LinkEntity=sc2_test_link; gi.UnlinkEntity=sc2_test_link;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));
    memset(sc2_edicts,0,3*sizeof(sc2_edicts[0]));
    memset(&sc2_level,0,sizeof(sc2_level));
    globals.max_clients=0; globals.num_edicts=3; globals.max_edicts=SC2_MAX_EDICTS;

    sc2MapObject_t object;
    T_ASSERT(SC2_MapResolveUnit("ShieldedPluralFixture",&object));
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    *source=(edict_t){.inuse=true,.s={.number=1,.player=1,.model=1}};
    *target=(edict_t){.inuse=true,.s={.number=2,.player=2,.model=1}};
    SC2_UnitInit(source,&object); SC2_UnitInit(target,&object);
    source->unit.map_id=1; target->unit.map_id=2;

    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate(); T_ASSERT(vm != NULL); sc2_level.vm=vm;
    char script[]=
        "native unit UnitFromId(int id); native trigger TriggerCreate(string f);"
        "native void TriggerAddEventUnitDamaged(trigger t,unitref u,int dt,int death,string abil);"
        "native void TriggerAddEventUnitProperty(trigger t,unitref u,int p); native void TriggerAddEventUnitDied(trigger t,unitref u);"
        "native unit EventUnit(); native fixed EventUnitDamageAmount();"
        "native void UnitSetCustomValue(unit u,int i,fixed v); native fixed UnitGetCustomValue(unit u,int i);"
        "bool OnDamage(bool testConds,bool runActions){if(runActions){unit u=EventUnit(); UnitSetCustomValue(u,50,EventUnitDamageAmount());"
        "UnitSetCustomValue(u,51,UnitGetCustomValue(u,51)+1.0);}return true;}"
        "bool OnShield(bool testConds,bool runActions){if(runActions){unit u=EventUnit(); UnitSetCustomValue(u,52,UnitGetCustomValue(u,52)+1.0);}return true;}"
        "bool OnLife(bool testConds,bool runActions){if(runActions){unit u=EventUnit(); UnitSetCustomValue(u,53,UnitGetCustomValue(u,53)+1.0);}return true;}"
        "bool OnDeath(bool testConds,bool runActions){if(runActions){unit u=EventUnit(); UnitSetCustomValue(u,54,UnitGetCustomValue(u,54)+1.0);}return true;}"
        "void main(){unit u=UnitFromId(2); trigger a=TriggerCreate(\"OnDamage\");"
        "trigger b=TriggerCreate(\"OnShield\"); trigger c=TriggerCreate(\"OnLife\");"
        "trigger d=TriggerCreate(\"OnDeath\"); TriggerAddEventUnitDamaged(a,u,-1,0,\"\");"
        "TriggerAddEventUnitProperty(b,u,8); TriggerAddEventUnitProperty(c,u,0); TriggerAddEventUnitDied(d,u);} ";
    T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY)); jass_callbyname(vm,"main",false);
    T_ASSERT(!jass_rterror_pending(vm));

    sc2WeaponPresentation_t weapon={.effect_count=1,.effects={{.amount=10}}};
    SC2_WeaponDamage(source,target,&weapon);
    T_FEQ(target->unit.vitals[2].value,10.0f,0.001f); /* 10 damage minus 3 shield armor. */
    T_FEQ(target->unit.vitals[0].value,73.0f,0.001f);
    T_FEQ(target->unit.custom[50],7.0f,0.001f); T_FEQ(target->unit.custom[51],1.0f,0.001f);
    T_FEQ(target->unit.custom[52],1.0f,0.001f); T_FEQ(target->unit.custom[53],0.0f,0.001f);
    T_FEQ(target->unit.custom[54],0.0f,0.001f);

    weapon.effects[0].amount=20;
    SC2_WeaponDamage(source,target,&weapon);
    T_FEQ(target->unit.vitals[2].value,0.0f,0.001f);
    T_FEQ(target->unit.vitals[0].value,68.0f,0.001f); /* 10 shield + 7 overflow minus 2 life armor. */
    T_FEQ(target->unit.custom[50],15.0f,0.001f); T_FEQ(target->unit.custom[51],2.0f,0.001f);
    T_FEQ(target->unit.custom[52],2.0f,0.001f); T_FEQ(target->unit.custom[53],1.0f,0.001f);

    weapon.effects[0].amount=10;
    SC2_WeaponDamage(source,target,&weapon); /* depleted shields: life armor applies. */
    T_FEQ(target->unit.vitals[0].value,60.0f,0.001f);
    T_FEQ(target->unit.custom[50],8.0f,0.001f); T_FEQ(target->unit.custom[53],2.0f,0.001f);

    target->unit.states|=1u<<SC2_UNIT_INVULNERABLE;
    SC2_WeaponDamage(source,target,&weapon);
    T_FEQ(target->unit.vitals[0].value,60.0f,0.001f); T_FEQ(target->unit.custom[51],3.0f,0.001f);
    target->unit.states&=~(1u<<SC2_UNIT_INVULNERABLE);
    SC2_UnitSetProperty(&target->unit,0,1.0f);
    SC2_WeaponDamage(source,target,&weapon);
    T_FEQ(target->unit.vitals[0].value,0.0f,0.001f); T_FEQ(source->unit.kills,1.0f,0.001f);
    T_FEQ(target->unit.custom[50],1.0f,0.001f); T_FEQ(target->unit.custom[53],3.0f,0.001f);
    T_FEQ(target->unit.custom[54],1.0f,0.001f); T_ASSERT(target->svflags&SVF_DEADMONSTER);

    jass_close(vm); galaxy_reset(); SC2_MapShutdown();
    memcpy(sc2_edicts,saved_edicts,sizeof(saved_edicts)); memcpy(sc2_players,saved_players,sizeof(saved_players));
    globals=saved_globals; gi=saved_gi; sc2_level=saved_level;
}

TEST(sc2_control, transfer_behavior_and_issue_order_keep_scoped_context) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    T_ASSERT(SC2_CombatBehaviorSet(source,"RuntimePassiveBehavior",true));
    sc2CombatEffect_t const *effects=NULL; uint32_t effect_count=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeTransferRoot",&effects,&effect_count));
    sc2WeaponCombatView_t view={.effects=effects,.effect_count=effect_count};
    T_ASSERT(SC2_CombatRunEffect(source,target,target,&view,"RuntimeTransferRoot",sc2_test_time));
    T_EQ(sc2_runtime_combat_behavior_count(source,"RuntimePassiveBehavior"),0);
    T_EQ(sc2_runtime_combat_behavior_count(target,"RuntimePassiveBehavior"),1);

    effects=NULL; effect_count=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeIssueOrderRoot",&effects,&effect_count));
    view=(sc2WeaponCombatView_t){.effects=effects,.effect_count=effect_count};
    T_ASSERT(SC2_CombatRunEffect(source,target,target,&view,"RuntimeIssueOrderRoot",sc2_test_time));
    T_EQ(source->order.kind,SC2_ORDER_ATTACK);
    T_EQ(source->order.target,target->s.number);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, damage_bonus_armor_reduction_and_shield_overflow_use_authored_values) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    target->unit.target_flags|=1ull<<SC2_TARGET_LIGHT;
    target->unit.armor=1.0f;
    T_ASSERT(SC2_UnitSetProperty(&target->unit,10,5.0f));
    T_ASSERT(target->unit.target_flags&(1ull<<SC2_TARGET_LIGHT));
    T_ASSERT(target->unit.vitals[2].max_value>=5.0f);

    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("RuntimeDamageRootWeapon",&combat));
    target->unit.target_flags|=1ull<<SC2_TARGET_ARMORED;
    target->unit.armor=1.0f;
    T_ASSERT(target->unit.target_flags&(1ull<<SC2_TARGET_ARMORED));
    float armor=target->unit.armor;
    T_ASSERT(isfinite(armor) && armor>=0.0f);
    float before=sc2_runtime_combat_total(target);
    SC2_WeaponFire(source,target,"RuntimeDamageRootWeapon");
    T_FEQ(before-sc2_runtime_combat_total(target),MAX(0.5f,10.0f-armor),0.02f);

    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",2,2,12,10));
    target->unit.target_flags|=1ull<<SC2_TARGET_LIGHT;
    target->unit.armor=1.0f;
    T_ASSERT(SC2_UnitSetProperty(&target->unit,10,5.0f));
    armor=target->unit.armor;
    T_ASSERT(SC2_MapWeaponCombat("RuntimeDamageWeapon",&combat));
    T_ASSERT(combat.effect_count>0u);
    T_ASSERT(SC2_UnitSetProperty(&target->unit,8,5.0f));
    before=sc2_runtime_combat_total(target);
    SC2_WeaponFire(source,target,"RuntimeDamageWeapon");
    float expected=5.0f+MAX(0.5f,5.0f-armor*0.334f);
    T_FEQ(before-sc2_runtime_combat_total(target),expected,0.02f);

    T_ASSERT(SC2_MapWeaponCombat("RuntimeDamageZeroWeapon",&combat));
    T_ASSERT(combat.effects[0].damage.armor_reduction_present);
    T_FEQ(combat.effects[0].damage.armor_reduction,0.0f,0.001f);
    T_ASSERT(SC2_UnitSetProperty(&target->unit,0,target->unit.vitals[0].max_value));
    T_ASSERT(SC2_UnitSetProperty(&target->unit,8,0.0f));
    before=sc2_runtime_combat_total(target);
    SC2_WeaponFire(source,target,"RuntimeDamageZeroWeapon");
    T_FEQ(before-sc2_runtime_combat_total(target),10.0f,0.02f);

    target->unit.target_flags&=~(1ull<<SC2_TARGET_LIGHT);
    target->unit.target_flags|=1ull<<SC2_TARGET_ARMORED;
    target->unit.armor=1.0f;
    T_ASSERT(target->unit.target_flags&(1ull<<SC2_TARGET_ARMORED));
    T_ASSERT(SC2_UnitSetProperty(&target->unit,0,target->unit.vitals[0].max_value));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeDamageRemovedWeapon",&combat));
    before=sc2_runtime_combat_total(target);
    SC2_WeaponFire(source,target,"RuntimeDamageRemovedWeapon");
    expected=MAX(0.5f,8.0f-target->unit.armor*0.334f);
    T_FEQ(before-sc2_runtime_combat_total(target),expected,0.02f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, disable_validator_retains_behavior_and_gates_periodic_effects) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *unit=&sc2_edicts[1];
    T_ASSERT(sc2_runtime_combat_unit(unit,"RuntimeStructureType",1,1,10,10));
    uint32_t const start=sc2_test_time;
    T_ASSERT(SC2_CombatBehaviorSet(unit,"RuntimeDisableGate",true));
    T_EQ(sc2_runtime_combat_behavior_count(unit,"RuntimeDisableGate"),1);
    float const healthy=unit->unit.vitals[0].value;
    sc2_test_time=start+300u; SC2_CombatTick();
    T_EQ(sc2_runtime_combat_behavior_count(unit,"RuntimeDisableGate"),1);
    T_FEQ(unit->unit.vitals[0].value,healthy,0.001f);

    T_ASSERT(SC2_UnitSetProperty(&unit->unit,0,12.0f));
    sc2_test_time+=100u; SC2_CombatTick();
    T_FEQ(unit->unit.vitals[0].value,12.0f,0.001f);
    sc2_test_time+=100u; SC2_CombatTick();
    T_EQ(sc2_runtime_combat_behavior_count(unit,"RuntimeDisableGate"),1);
    T_FEQ(unit->unit.vitals[0].value,1.0f,0.001f);
    sc2_runtime_combat_end(&saved);
}

TEST(sc2_control, weapon_markers_are_scoped_to_one_fire_and_release_after_chain) {
    sc2RuntimeCombatSaved_t saved; sc2_runtime_combat_begin(&saved);
    edict_t *source=&sc2_edicts[1],*other=&sc2_edicts[2],*target=&sc2_edicts[3];
    T_ASSERT(sc2_runtime_combat_unit(source,"Marine",1,1,10,10));
    T_ASSERT(sc2_runtime_combat_unit(other,"Marine",2,1,10,11));
    T_ASSERT(sc2_runtime_combat_unit(target,"Marine",3,2,12,10));
    globals.num_edicts=4;
    sc2CombatEffect_t const *catalog_effects=NULL; uint32_t catalog_count=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeNoMarkersDamage",&catalog_effects,&catalog_count));
    sc2CombatEffect_t const *leaf=NULL;
    for (uint32_t i=0;i<catalog_count;i++) if (!strcmp(catalog_effects[i].id,"RuntimeNoMarkersDamage")) leaf=&catalog_effects[i];
    T_ASSERT(leaf!=NULL);
    sc2CombatEffect_t graph[2]={0};
    snprintf(graph[0].id,sizeof(graph[0].id),"RuntimeMarkerVolley");
    graph[0].kind=SC2_COMBAT_SET; graph[0].link_count=2; graph[0].effect_predicate_index=-1;
    graph[0].effect_predicate_supported=true;
    for (uint32_t i=0;i<2;i++) {
        graph[0].links[i].role=SC2_COMBAT_LINK_CHILD;
        snprintf(graph[0].links[i].id,sizeof(graph[0].links[i].id),"RuntimeNoMarkersDamage");
    }
    if (leaf) graph[1]=*leaf;
    sc2WeaponPresentation_t weapon={0};
    T_ASSERT(SC2_MapWeaponFields("RuntimeCatalogMarkerBase",&weapon));
    T_ASSERT(weapon.marker_present && weapon.marker_match_flags!=0);
    sc2WeaponCombatView_t view={.weapon=weapon,.effects=graph,.effect_count=2};
    float before=sc2_runtime_combat_total(target);
    T_ASSERT(SC2_CombatRunEffect(source,target,target,&view,"RuntimeMarkerVolley",sc2_test_time));
    T_FEQ(before-sc2_runtime_combat_total(target),3.0f,0.001f);
    before=sc2_runtime_combat_total(target);
    T_ASSERT(SC2_CombatRunEffect(source,target,target,&view,"RuntimeMarkerVolley",sc2_test_time));
    T_FEQ(before-sc2_runtime_combat_total(target),3.0f,0.001f);
    before=sc2_runtime_combat_total(target);
    T_ASSERT(SC2_CombatRunEffect(other,target,target,&view,"RuntimeMarkerVolley",sc2_test_time));
    T_FEQ(before-sc2_runtime_combat_total(target),3.0f,0.001f);
    sc2_runtime_combat_end(&saved);
}
