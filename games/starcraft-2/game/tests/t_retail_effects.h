/* Independent retail timing/target tests for authored SC2 effect mechanics. */
#include "shared/test.h"
#include "../skills/s_combat_behavior.h"

#define SC2_RETAIL_EFFECT_ARRAY_COUNT(array) (sizeof(array)/sizeof((array)[0]))

static cstring_t const sc2_retail_effect_targets[]={
    "Marine","SCV","Zergling","Roach","Hydralisk","Zealot","Stalker",
    "Wraith","Viking","Bunker","SupplyDepot","MissileTurret","SpineCrawler",
    "PhotonCannon","PointDefenseDrone","Broodling"
};

static bool sc2_retail_effects_begin(sc2UnitActionFrameSaved_t *saved,uint32_t count) {
    sc2_unit_action_begin_frame_world(saved,count);
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
    return true;
}
static void sc2_retail_effects_end(sc2UnitActionFrameSaved_t const *saved) {
    SC2_CombatReset(); SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
    sc2_unit_action_end_frame_world(saved);
}
static bool sc2_retail_effect_init(edict_t *unit,cstring_t type,uint32_t number,
                                   uint32_t player,float x,float y) {
    return sc2_unit_action_init_catalog_unit(unit,type,number,player,(vec2_t){x,y});
}
static void sc2_retail_effect_hold(edict_t *unit) {
    unit->order.kind=SC2_ORDER_HOLD; unit->order.target=0; unit->order.next_attack=UINT32_MAX;
    for (uint32_t i=0;i<unit->unit.weapon_n;i++) unit->unit.weapons[i].disabled=true;
}
static void sc2_retail_effect_step(uint32_t until) {
    while ((int32_t)(until-sc2_test_time)>0) {
        uint32_t next=sc2_test_time+FRAMETIME;
        sc2_test_time=next>until ? until : next;
        SC2_RunFrame();
    }
}
static float sc2_retail_effect_vitals(edict_t const *unit) {
    return unit->unit.vitals[0].value+unit->unit.vitals[2].value;
}
static int32_t sc2_retail_effect_behavior_count(edict_t const *unit,cstring_t link) {
    for (uint32_t i=0;i<unit->unit.behavior_n;i++)
        if (!strcmp(unit->unit.behaviors[i].link,link)) return unit->unit.behaviors[i].count;
    return 0;
}
static void sc2_retail_effect_set_behavior(edict_t *unit,cstring_t id,int32_t count) {
    unit->unit.behavior_n=1;
    strlcpy(unit->unit.behaviors[0].link,id,sizeof(unit->unit.behaviors[0].link));
    unit->unit.behaviors[0].count=count;
}
static void sc2_retail_effect_behavior_unit(edict_t *unit,uint32_t number,int player,
                                             bool complete,cstring_t id,int32_t count) {
    *unit=(edict_t){.inuse=true,.construction_complete=complete,.s={.number=number,.player=player}};
    unit->unit.initialized=true;
    unit->unit.vitals[0].value=1.0f;
    sc2_retail_effect_set_behavior(unit,id,count);
}

TEST(sc2_unit_actions, techtree_behavior_count_uses_live_owned_behavior_modes) {
    sc2UnitActionFrameSaved_t saved;
    sc2_retail_effects_begin(&saved,6);
    edict_t *complete=&sc2_edicts[1], *building=&sc2_edicts[2];
    edict_t *enemy=&sc2_edicts[3], *unassigned=&sc2_edicts[4];
    edict_t *dead=&sc2_edicts[5];
    sc2_retail_effect_behavior_unit(complete,1,1,true,"TerranBuildingBurnDown",2);
    sc2_retail_effect_behavior_unit(building,2,1,false,"TerranBuildingBurnDown",1);
    sc2_retail_effect_behavior_unit(enemy,3,2,true,"TerranBuildingBurnDown",3);
    sc2_retail_effect_behavior_unit(unassigned,4,-1,true,"TerranBuildingBurnDown",4);
    sc2_retail_effect_behavior_unit(dead,5,1,true,"TerranBuildingBurnDown",5);
    dead->unit.vitals[0].value=0;

    uint32_t count=0;
    T_ASSERT(SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",SC2_TECH_COUNT_QUEUED_ONLY,&count));
    T_EQ(count,0u);
    T_ASSERT(SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",SC2_TECH_COUNT_COMPLETE_ONLY,&count));
    T_EQ(count,2u);
    T_ASSERT(SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",SC2_TECH_COUNT_QUEUED_OR_BETTER,&count));
    T_EQ(count,3u);
    T_ASSERT(SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",SC2_TECH_COUNT_IN_PROGRESS_ONLY,&count));
    T_EQ(count,1u);
    T_ASSERT(SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER,&count));
    T_EQ(count,3u);
    T_ASSERT(SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",SC2_TECH_COUNT_INCOMPLETE_ONLY,&count));
    T_EQ(count,1u);
    T_ASSERT(SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",SC2_TECH_COUNT_REVIVABLE_ONLY,&count));
    T_EQ(count,5u);
    T_ASSERT(SC2_TechTreeBehaviorCount(2,"TerranBuildingBurnDown",SC2_TECH_COUNT_COMPLETE_ONLY,&count));
    T_EQ(count,3u);

    T_ASSERT(SC2_TechTreeUnitBehaviorCount(complete,"TerranBuildingBurnDown",SC2_TECH_COUNT_QUEUED_OR_BETTER,&count));
    T_EQ(count,2u);
    T_ASSERT(SC2_TechTreeUnitBehaviorCount(building,"TerranBuildingBurnDown",SC2_TECH_COUNT_IN_PROGRESS_ONLY,&count));
    T_EQ(count,1u);
    T_ASSERT(SC2_TechTreeUnitBehaviorCount(dead,"TerranBuildingBurnDown",SC2_TECH_COUNT_REVIVABLE_ONLY,&count));
    T_EQ(count,5u);
    T_ASSERT(!SC2_TechTreeBehaviorCount(1,"TerranBuildingBurnDown",7,&count));
    sc2_retail_effects_end(&saved);
}
static edict_t *sc2_retail_effect_pending_missile(uint32_t target_number) {
    for (uint32_t i=0;i<SC2_CombatTestProjectileCount();i++) {
        sc2CombatProjectileObservation_t pending={0};
        if (!SC2_CombatTestProjectileAt(i,&pending) || pending.target!=target_number ||
            pending.projectile>=globals.num_edicts) continue;
        edict_t *missile=&sc2_edicts[pending.projectile];
        if (missile->inuse && missile->unit.initialized && SC2_UnitAlive(&missile->unit) &&
            (missile->unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) return missile;
    }
    return NULL;
}
static bool sc2_retail_effect_pick_target(cstring_t source_type,sc2WeaponCombatView_t const *combat,
                                           cstring_t *target_type) {
    for (uint32_t i=0;i<SC2_RETAIL_EFFECT_ARRAY_COUNT(sc2_retail_effect_targets);i++) {
        sc2MapObject_t object;
        if (!SC2_MapResolveUnit(sc2_retail_effect_targets[i],&object)) continue;
        edict_t source={.inuse=true,.s={.player=1}},target={.inuse=true,.s={.player=2}};
        sc2MapObject_t source_object;
        if (!SC2_MapResolveUnit(source_type,&source_object)) return false;
        SC2_UnitInit(&source,&source_object); SC2_UnitInit(&target,&object);
        source.move.flying=!strcasecmp(source_object.mover,"Fly");
        target.move.flying=!strcasecmp(object.mover,"Fly");
        if (SC2_WeaponCanTarget(&source,&target,combat)) { *target_type=sc2_retail_effect_targets[i]; return true; }
    }
    return false;
}

TEST(sc2_unit_actions, retail_effects_mutalisk_bounce_is_9_3_1_and_enemy_only) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,6);
    edict_t *attacker=&sc2_edicts[1],*first=&sc2_edicts[2],*second=&sc2_edicts[3],
            *third=&sc2_edicts[4],*ally=&sc2_edicts[5];
    T_ASSERT(sc2_retail_effect_init(attacker,"Mutalisk",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(first,"Marine",2,2,12,10));
    T_ASSERT(sc2_retail_effect_init(second,"Marine",3,2,13,10));
    T_ASSERT(sc2_retail_effect_init(third,"Marine",4,2,14,10));
    T_ASSERT(sc2_retail_effect_init(ally,"Marine",5,1,13,10.5f));
    sc2_retail_effect_hold(first); sc2_retail_effect_hold(second);
    sc2_retail_effect_hold(third); sc2_retail_effect_hold(ally);
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("GlaiveWurm",&combat));
    float const first_before=sc2_retail_effect_vitals(first),second_before=sc2_retail_effect_vitals(second),
                third_before=sc2_retail_effect_vitals(third),ally_before=sc2_retail_effect_vitals(ally);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    SC2_RunFrame();
    attacker->order.next_attack=sc2_test_time+10000;
    sc2_retail_effect_step(3000);
    T_FEQ(first_before-sc2_retail_effect_vitals(first),9.0f,0.2f);
    T_FEQ(second_before-sc2_retail_effect_vitals(second),3.0f,0.2f);
    T_FEQ(third_before-sc2_retail_effect_vitals(third),1.0f,0.2f);
    T_FEQ(sc2_retail_effect_vitals(ally),ally_before,0.001f);
    float const first_after_volley=sc2_retail_effect_vitals(first);
    float const second_after_volley=sc2_retail_effect_vitals(second);
    float const third_after_volley=sc2_retail_effect_vitals(third);
    SC2_WeaponFire(attacker,first,"GlaiveWurm");
    sc2_retail_effect_step(6000);
    T_FEQ(first_after_volley-sc2_retail_effect_vitals(first),9.0f,0.2f);
    T_FEQ(second_after_volley-sc2_retail_effect_vitals(second),3.0f,0.2f);
    T_FEQ(third_after_volley-sc2_retail_effect_vitals(third),1.0f,0.2f);
    T_FEQ(sc2_retail_effect_vitals(ally),ally_before,0.001f);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_bunker_burndown_disable_validator_has_high_and_low_controls) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,4);
    edict_t *high=&sc2_edicts[1],*low=&sc2_edicts[2],*control=&sc2_edicts[3];
    T_ASSERT(sc2_retail_effect_init(high,"Bunker",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(low,"Bunker",2,1,14,10));
    T_ASSERT(sc2_retail_effect_init(control,"Bunker",3,1,18,10));
    sc2_retail_effect_hold(high); sc2_retail_effect_hold(low); sc2_retail_effect_hold(control);
    sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime("TerranBuildingBurnDown");
    T_ASSERT(runtime!=NULL && runtime->period>0.0f && runtime->periodic_effect[0]);
    if (!runtime || runtime->period<=0.0f || !runtime->periodic_effect[0]) {
        sc2_retail_effects_end(&saved); return;
    }
    float const max_life=high->unit.vitals[0].max_value;
    T_ASSERT(max_life>0.0f);
    T_ASSERT(SC2_CombatBehaviorSet(high,"TerranBuildingBurnDown",true));
    T_ASSERT(SC2_UnitSetProperty(&low->unit,0,low->unit.vitals[0].max_value*0.30f));
    T_ASSERT(SC2_CombatBehaviorSet(low,"TerranBuildingBurnDown",true));
    T_ASSERT(SC2_UnitSetProperty(&control->unit,0,control->unit.vitals[0].max_value*0.30f));
    uint32_t const started=sc2_test_time;
    SC2_RunFrame();
    T_EQ(sc2_retail_effect_behavior_count(high,"TerranBuildingBurnDown"),1);
    T_EQ(sc2_retail_effect_behavior_count(low,"TerranBuildingBurnDown"),1);
    float const high_before=sc2_retail_effect_vitals(high),low_before=sc2_retail_effect_vitals(low);
    float const control_before=sc2_retail_effect_vitals(control);
    SC2_CombatBehaviorRunEffect(control,runtime,runtime->periodic_effect,started);
    float const control_delta=control_before-sc2_retail_effect_vitals(control);
    T_FEQ(control_delta,1.0f,0.001f);
    T_FEQ(control->unit.vitals[0].max_value,max_life,0.001f);
    uint32_t const first_due=started+(uint32_t)(runtime->period*1000.0f);
    sc2_retail_effect_step(first_due+FRAMETIME);
    T_EQ(sc2_retail_effect_behavior_count(high,"TerranBuildingBurnDown"),1);
    T_EQ(sc2_retail_effect_behavior_count(low,"TerranBuildingBurnDown"),1);
    T_FEQ(high_before-sc2_retail_effect_vitals(high),0.0f,0.001f);
    T_FEQ(low_before-sc2_retail_effect_vitals(low),control_delta,0.001f);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_vilestream_has_timed_damage_free_impact) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_retail_effect_init(attacker,"Virophage",1,1,10,10));
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("VileStream",&combat));
    cstring_t target_type=NULL;
    T_ASSERT(sc2_retail_effect_pick_target("Virophage",&combat,&target_type));
    if (!target_type || !sc2_retail_effect_init(target,target_type,2,2,12,10)) {
        T_ASSERT(target_type!=NULL);
        sc2_retail_effects_end(&saved); return;
    }
    sc2_retail_effect_hold(target);
    float const before=sc2_retail_effect_vitals(target);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    SC2_RunFrame(); attacker->order.next_attack=sc2_test_time+10000;
    T_EQ(SC2_CombatTestImpactCount(),0u);
    sc2_retail_effect_step(5000);
    T_ASSERT(SC2_CombatTestImpactCount()>0u);
    sc2CombatImpactObservation_t impact={0};
    T_ASSERT(SC2_CombatTestLastImpact(&impact));
    T_EQ(impact.source,attacker->s.number); T_EQ(impact.target,target->s.number);
    T_STREQ(impact.effect_id,"VileStreamImpact");
    T_EQ(impact.count,20u); T_EQ(impact.due-impact.first_due,3800u);
    T_EQ(SC2_CombatTestLaunchCount(),20u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    SC2_WeaponFire(attacker,target,"VileStream"); SC2_RunFrame();
    sc2_retail_effect_step(5300);
    uint32_t const launches_at_cancel=SC2_CombatTestLaunchCount();
    uint32_t const impacts_at_cancel=SC2_CombatTestImpactCount();
    T_ASSERT(launches_at_cancel>20u);
    SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    sc2_retail_effect_step(6000);
    T_EQ(SC2_CombatTestLaunchCount(),launches_at_cancel);
    T_EQ(SC2_CombatTestImpactCount(),impacts_at_cancel);
    char evidence[160];
    snprintf(evidence,sizeof(evidence),
        "impacts=%u;damage=%.0f;cancelled=1;post_cancel_impacts=%u;period_ms=%u",
        impact.count,before-sc2_retail_effect_vitals(target),SC2_CombatTestImpactCount()-impacts_at_cancel,
        (impact.due-impact.first_due)/(impact.count-1u));
    T_ASSERT(sc2_retail_acceptance_write("liberty","Zerg","Virophage","0","VileStream",
        "periodic_projectile",evidence));
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_vilestream_channeled_periods_cancel_on_stop) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_retail_effect_init(source,"Virophage",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,"Wraith",2,2,12,10));
    sc2_retail_effect_hold(target);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2)); SC2_RunFrame();
    source->order.next_attack=sc2_test_time+10000;
    sc2_retail_effect_step(2200);
    uint32_t const before_stop=SC2_CombatTestLaunchCount();
    uint32_t const impacts_before_stop=SC2_CombatTestImpactCount();
    T_ASSERT(before_stop>0u);
    T_ASSERT(impacts_before_stop>0u);
    SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    sc2_retail_effect_step(5000);
    T_EQ(SC2_CombatTestLaunchCount(),before_stop);
    T_EQ(SC2_CombatTestImpactCount(),impacts_before_stop);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_spore_cannon_delays_launch_and_expires_without_impact) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_retail_effect_init(attacker,"SporeCannon",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,"Marine",2,2,12,10));
    sc2_retail_effect_hold(target);
    sc2WeaponCombatView_t combat={0}; T_ASSERT(SC2_MapWeaponCombat("SporeCannon",&combat));
    sc2CombatEffect_t const *root=NULL;
    for (uint32_t i=0;i<combat.effect_count;i++) if (!strcmp(combat.effects[i].id,"SporeCannonFire")) root=&combat.effects[i];
    T_ASSERT(root!=NULL);
    if (root) { T_FEQ(root->initial_delay,2.8f,0.001f); T_EQ(root->period_count,1u); }
    float const before=sc2_retail_effect_vitals(target);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    SC2_RunFrame(); attacker->order.next_attack=sc2_test_time+10000;
    T_EQ(SC2_CombatProjectileCount(),0u); T_EQ(SC2_CombatTestImpactCount(),0u);
    T_EQ(SC2_CombatTestLaunchCount(),0u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effect_step(2800);
    T_EQ(SC2_CombatProjectileCount(),0u); T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effect_step(3000);
    T_ASSERT(SC2_CombatProjectileCount()>0u);
    sc2CombatProjectileObservation_t launched={0};
    T_ASSERT(SC2_CombatTestProjectileAt(0,&launched));
    T_STREQ(launched.ammo_unit,"SporeCannonFireMissile");
    T_EQ(launched.source,attacker->s.number); T_EQ(launched.target,target->s.number);
    T_EQ(launched.launch,2900u); T_EQ(launched.due,7900u);
    uint32_t const launched_target_identity=target->combat_identity;
    T_ASSERT(launched_target_identity!=0u);
    bool pending_identity_matches=false;
    for (uint32_t i=0;i<SC2_CombatTestPendingCount();i++) {
        sc2CombatPendingObservation_t pending={0};
        if (SC2_CombatTestPendingAt(i,&pending) && pending.source==attacker->s.number &&
            pending.target==target->s.number) pending_identity_matches=pending.target_identity==launched_target_identity;
    }
    T_ASSERT(pending_identity_matches);
    T_EQ(SC2_CombatTestLaunchCount(),1u);
    T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    target->s.origin2=(vec2_t){15,10}; target->s.origin.x=15;
    sc2_retail_effect_step(3100);
    T_EQ(SC2_CombatProjectileCount(),1u);
    T_ASSERT(sc2_edicts[launched.projectile].inuse);
    T_FEQ(Vector2_distance(&sc2_edicts[launched.projectile].s.origin2,&(vec2_t){12,10}),0.0f,0.01f);
    T_EQ(SC2_CombatTestImpactCount(),0u);
    SC2_UnitRemove(target);
    T_ASSERT(sc2_retail_effect_init(target,"Marine",2,2,15,10));
    T_ASSERT(target->combat_identity!=0u && target->combat_identity!=launched_target_identity);
    sc2_retail_effect_step(3200);
    T_EQ(SC2_CombatProjectileCount(),1u);
    T_FEQ(Vector2_distance(&sc2_edicts[launched.projectile].s.origin2,&(vec2_t){12,10}),0.0f,0.01f);
    sc2_retail_effect_step(7800);
    T_EQ(SC2_CombatProjectileCount(),1u);
    sc2_retail_effect_step(7900);
    T_EQ(SC2_CombatProjectileCount(),0u);
    T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    char evidence[160];
    snprintf(evidence,sizeof(evidence),
        "projectile_launched=%u;projectile_expired=%u;launch_ms=%u;expires_ms=%u;target_damage=%.0f",
        SC2_CombatTestLaunchCount(),SC2_CombatProjectileCount()==0u ? 1u : 0u,
        launched.launch,launched.due,before-sc2_retail_effect_vitals(target));
    T_ASSERT(sc2_retail_acceptance_write("liberty","Zerg","SporeCannon","0","SporeCannon",
        "projectile_lifecycle",evidence));
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_point_defense_intercepts_real_missile) {
    static cstring_t const launchers[]={"Viking","Wraith","Mutalisk","Corruptor","Phoenix"};
    static cstring_t const defenders[]={"PointDefenseDrone"};
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,7);
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2],*defender=&sc2_edicts[3],*control=&sc2_edicts[5];
    edict_t *friendly_launcher=&sc2_edicts[6];
    cstring_t launcher_type=NULL,target_type=NULL;
    char weapon_link[SC2_LINK_LEN]={0};
    sc2WeaponCombatView_t intercept={0};
    bool found=false;
    for (uint32_t i=0;i<SC2_RETAIL_EFFECT_ARRAY_COUNT(launchers) && !found;i++) {
        sc2MapObject_t object; if (!SC2_MapResolveUnit(launchers[i],&object)) continue;
        sc2UnitWeapon_t slots[SC2_UNIT_WEAPONS]={0};
        uint32_t count=SC2_MapUnitWeapons(launchers[i],slots,SC2_UNIT_WEAPONS);
        for (uint32_t j=0;j<count && !found;j++) {
            sc2WeaponCombatView_t candidate={0};
            if (!SC2_MapWeaponCombat(slots[j].link,&candidate)) continue;
            for (uint32_t k=0;k<candidate.effect_count;k++) {
                sc2CombatEffect_t const *effect=&candidate.effects[k];
                sc2MapObject_t ammo;
                if (effect->kind!=SC2_COMBAT_LAUNCH_MISSILE || !effect->ammo_unit[0] ||
                    !SC2_MapResolveUnit(effect->ammo_unit,&ammo)) continue;
                cstring_t chosen=NULL;
                if (!sc2_retail_effect_pick_target(launchers[i],&candidate,&chosen)) continue;
                launcher_type=launchers[i]; snprintf(weapon_link,sizeof(weapon_link),"%s",slots[j].link);
                target_type=chosen; found=true;
            }
        }
    }
    T_ASSERT(found);
    if (!found) { sc2_retail_effects_end(&saved); return; }
    T_ASSERT(sc2_retail_effect_init(attacker,launcher_type,1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,target_type,2,2,13,10));
    sc2WeaponCombatView_t launch_view={0}; T_ASSERT(SC2_MapWeaponCombat(weapon_link,&launch_view));
    float const launch_distance=MAX(launch_view.weapon.minimum_range,0.0f)+0.5f+
        attacker->unit.radius+target->unit.radius;
    T_ASSERT(launch_distance<=launch_view.weapon.range);
    target->s.origin2=(vec2_t){attacker->s.origin2.x+launch_distance,attacker->s.origin2.y};
    target->s.origin.x=target->s.origin2.x; target->s.origin.y=target->s.origin2.y;
    sc2_retail_effect_hold(target);
    T_ASSERT(sc2_retail_effect_init(defender,defenders[0],3,2,11,10));
    T_ASSERT(sc2_retail_effect_init(control,defenders[0],5,2,40,40));
    T_ASSERT(sc2_retail_effect_init(friendly_launcher,launcher_type,6,2,40,42));
    friendly_launcher->s.origin2=(vec2_t){attacker->s.origin2.x,attacker->s.origin2.y-launch_distance};
    friendly_launcher->s.origin.x=friendly_launcher->s.origin2.x;
    friendly_launcher->s.origin.y=friendly_launcher->s.origin2.y;
    control->selected=0; defender->selected=1u<<2;
    for (uint32_t slot=0;slot<attacker->unit.weapon_n;slot++)
        attacker->unit.weapons[slot].disabled=strcmp(attacker->unit.weapons[slot].link,weapon_link)!=0;
    for (uint32_t slot=0;slot<friendly_launcher->unit.weapon_n;slot++)
        friendly_launcher->unit.weapons[slot].disabled=strcmp(friendly_launcher->unit.weapons[slot].link,weapon_link)!=0;
    sc2_retail_effect_hold(control);
    T_ASSERT(defender->unit.vitals[1].max_value>=10.0f);
    T_ASSERT(SC2_MapWeaponCombat("PointDefenseLaser",&intercept));
    bool has_nullify=false,has_energy_debit=false;
    for (uint32_t i=0;i<intercept.effect_count;i++) {
        sc2CombatEffect_t const *effect=&intercept.effects[i];
        has_nullify|=(effect->modify_flags&SC2_COMBAT_MODIFY_NULLIFY_MISSILE)!=0;
        if (effect->kind==SC2_COMBAT_MODIFY_UNIT && effect->vital_change_present) {
            has_energy_debit=!strcmp(effect->vital,"Energy") &&
                effect->behavior_scope==SC2_COMBAT_SCOPE_SOURCE && effect->vital_change<0.0f;
        }
    }
    T_ASSERT(has_nullify); T_ASSERT(has_energy_debit);
    T_ASSERT(!SC2_WeaponCanTarget(defender,target,&intercept));
    float const target_before=sc2_retail_effect_vitals(target);
    float const energy_before=SC2_UnitProperty(&defender->unit,4);
    SC2_WeaponFire(friendly_launcher,attacker,weapon_link);
    edict_t *friendly_missile=NULL;
    for (uint32_t i=4;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse && sc2_edicts[i].unit.initialized &&
        (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) { friendly_missile=&sc2_edicts[i]; break; }
    T_ASSERT(friendly_missile!=NULL);
    if (friendly_missile) {
        T_ASSERT(!SC2_WeaponCanTarget(defender,friendly_missile,&intercept));
        T_FEQ(SC2_UnitProperty(&defender->unit,4),energy_before,0.001f);
        SC2_UnitRemove(friendly_missile);
        SC2_CombatTick();
    }
    sc2_edicts[0].client->ps.number=1;
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],target->s.number)); SC2_RunFrame();
    SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    edict_t *missile=sc2_retail_effect_pending_missile(target->s.number);
    T_ASSERT(missile!=NULL);
    if (missile) {
        T_ASSERT(SC2_WeaponCanTarget(defender,missile,&intercept));
        sc2_edicts[0].client->ps.number=2;
        friendly_launcher->selected=0; control->selected=0; defender->selected=1u<<2;
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],missile->s.number)); SC2_RunFrame();
        T_ASSERT(!SC2_UnitAlive(&missile->unit));
        SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    }
    float const energy_after=SC2_UnitProperty(&defender->unit,4);
    T_ASSERT(energy_after<energy_before);
    bool const intercepted=missile && !SC2_UnitAlive(&missile->unit);
    sc2_retail_effect_step(5000);
    float const target_after_intercept=sc2_retail_effect_vitals(target);
    float const intercepted_target_damage=target_before-target_after_intercept;
    T_FEQ(target_after_intercept,target_before,0.001f);
    T_ASSERT(SC2_UnitSetProperty(&defender->unit,4,0.0f));
    T_ASSERT(SC2_UnitSetProperty(&control->unit,4,0.0f));
    float const target_before_unintercepted=sc2_retail_effect_vitals(target);
    if ((int32_t)(attacker->order.next_attack-sc2_test_time)>0)
        sc2_retail_effect_step(attacker->order.next_attack);
    T_ASSERT(SC2_UnitSetProperty(&defender->unit,4,0.0f));
    T_ASSERT(SC2_UnitSetProperty(&control->unit,4,0.0f));
    float const insufficient_before=SC2_UnitProperty(&defender->unit,4);
    float const insufficient_control_before=SC2_UnitProperty(&control->unit,4);
    T_FEQ(insufficient_before,0.0f,0.001f);
    float insufficient_after=insufficient_before;
    bool insufficient_rejected=false;
    float unincepted_damage=0.0f;
    sc2_edicts[0].client->ps.number=1;
    uint32_t const launches_before_unintercepted=SC2_CombatTestLaunchCount();
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],target->s.number)); SC2_RunFrame();
    for (uint32_t frame=0;frame<30 && SC2_CombatTestLaunchCount()==launches_before_unintercepted;frame++)
        sc2_retail_effect_step(sc2_test_time+FRAMETIME);
    edict_t *second_missile=sc2_retail_effect_pending_missile(target->s.number);
    T_ASSERT(second_missile!=NULL);
    if (second_missile) {
        T_ASSERT(!SC2_WeaponCanTarget(defender,second_missile,&intercept));
        sc2_edicts[0].client->ps.number=2; defender->selected=1u<<2;
        (void)SC2_CommandTarget(&sc2_edicts[0],second_missile->s.number); SC2_RunFrame();
        insufficient_after=SC2_UnitProperty(&defender->unit,4);
        float const insufficient_control_after=SC2_UnitProperty(&control->unit,4);
        insufficient_rejected=SC2_UnitAlive(&second_missile->unit) &&
            fabsf((insufficient_after-insufficient_before)-
                (insufficient_control_after-insufficient_control_before))<0.001f;
        T_ASSERT(insufficient_rejected);
        T_FEQ(insufficient_after,insufficient_control_after,0.001f);
        SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
        uint32_t due=sc2_test_time+1000;
        for (uint32_t i=0;i<SC2_CombatTestProjectileCount();i++) {
            sc2CombatProjectileObservation_t pending={0};
            if (SC2_CombatTestProjectileAt(i,&pending) && pending.projectile==second_missile->s.number) due=pending.due;
        }
        sc2_retail_effect_step(due);
        unincepted_damage=target_before_unintercepted-sc2_retail_effect_vitals(target);
        SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    }
    T_FEQ(SC2_UnitProperty(&defender->unit,4),SC2_UnitProperty(&control->unit,4),0.001f);
    T_ASSERT(unincepted_damage>0.0f);
    char evidence[192];
    snprintf(evidence,sizeof(evidence),
        "missile_launched=%u;intercepted=%u;target_impacts=%.0f;energy_before=%.0f;energy_after=%.0f;insufficient_energy_rejected=%u;unintercepted_damage=%.0f",
        missile!=NULL ? 1u : 0u,intercepted ? 1u : 0u,intercepted_target_damage,
        energy_before,energy_after,insufficient_rejected ? 1u : 0u,unincepted_damage);
    T_ASSERT(sc2_retail_acceptance_write("liberty","Terran","PointDefenseDrone","0","PointDefenseLaser",
        "interception",evidence));
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_leviathan_behavior_attacks_on_period) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,5);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2],
            *control=&sc2_edicts[3],*control_target=&sc2_edicts[4];
    T_ASSERT(sc2_retail_effect_init(source,"Leviathan",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,"Marine",2,2,12,10));
    T_ASSERT(sc2_retail_effect_init(control,"Leviathan",3,1,30,30));
    T_ASSERT(sc2_retail_effect_init(control_target,"Marine",4,2,32,30));
    T_ASSERT(SC2_UnitSetProperty(&target->unit,0,45.0f));
    T_ASSERT(SC2_UnitSetProperty(&control_target->unit,0,45.0f));
    sc2_retail_effect_hold(target);
    sc2_retail_effect_hold(control_target);
    sc2UnitBehaviorRuntime_t behaviors[SC2_UNIT_BEHAVIORS]={0};
    uint32_t count=SC2_MapUnitBehaviorRuntime("Leviathan",behaviors,SC2_UNIT_BEHAVIORS);
    bool periodic=false; float period=0; cstring_t behavior_link=NULL;
    for (uint32_t i=0;i<count && i<SC2_UNIT_BEHAVIORS;i++) if (behaviors[i].periodic_effect[0] && behaviors[i].period>0) {
        periodic=true; period=behaviors[i].period; behavior_link=behaviors[i].link; break;
    }
    T_ASSERT(periodic);
    T_FEQ(period,0.5f,0.001f);
    T_ASSERT(behavior_link!=NULL);
    if (behavior_link) T_ASSERT(SC2_CombatBehaviorSet(control,behavior_link,false));
    float const before=sc2_retail_effect_vitals(target);
    float const control_before=sc2_retail_effect_vitals(control_target);
    uint32_t const source_identity=source->combat_identity,target_identity=target->combat_identity;
    uint32_t const impacts_before=SC2_CombatTestImpactCount();
    uint32_t const start=sc2_test_time;
    sc2_retail_effect_step(start+2100u);
    T_EQ(SC2_CombatTestImpactCount(),impacts_before);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effect_step(start+3000u);
    sc2CombatImpactObservation_t first={0};
    T_ASSERT(SC2_CombatTestLastImpact(&first));
    T_EQ(first.count-impacts_before,1u);
    T_EQ(first.source,source->s.number); T_EQ(first.target,target->s.number);
    T_EQ(first.source_identity,source_identity); T_EQ(first.target_identity,target_identity);
    T_ASSERT(sc2_retail_effect_vitals(target)<before);
    T_FEQ(sc2_retail_effect_vitals(control_target),control_before,0.001f);
    sc2_retail_effect_step(start+5200u);
    sc2CombatImpactObservation_t impact={0};
    T_ASSERT(SC2_CombatTestLastImpact(&impact));
    T_EQ(impact.count-impacts_before,2u);
    T_EQ(impact.source,source->s.number); T_EQ(impact.target,target->s.number);
    T_EQ(impact.source_identity,source_identity); T_EQ(impact.target_identity,target_identity);
    uint32_t const measured_period=impact.count>1u ? impact.due-first.due : 0u;
    T_EQ(measured_period,2210u);
    float const measured_damage=before-sc2_retail_effect_vitals(target);
    T_ASSERT(measured_damage>0.0f);
    T_FEQ(sc2_retail_effect_vitals(control_target),control_before,0.001f);
    sc2UnitWeapon_t weapons[SC2_UNIT_WEAPONS]={0};
    uint32_t weapon_count=SC2_MapUnitWeapons("Leviathan",weapons,SC2_UNIT_WEAPONS);
    T_ASSERT(weapon_count>1u); T_STREQ(weapons[1].link,"Tentacles");
    char evidence[192];
    snprintf(evidence,sizeof(evidence),
        "period_ms=%u;periodic_hits=%u;damage=%.0f;source_identity=%u;target_identity=%u;identity_match=%u;removed_damage=%.0f",
        measured_period,impact.count-impacts_before,measured_damage,
        source_identity,target_identity,
        impact.source==source->s.number && impact.target==target->s.number &&
            impact.source_identity==source_identity && impact.target_identity==target_identity &&
            source->combat_identity==source_identity && target->combat_identity==target_identity ? 1u : 0u,
        control_before-sc2_retail_effect_vitals(control_target));
    T_ASSERT(sc2_retail_acceptance_write("liberty","Zerg","Leviathan","1","Tentacles",
        "periodic_damage",evidence));
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_mohandar_and_voidray_charge_stages) {
    static struct {
        cstring_t unit,weapon,stage2,stage3;
        uint32_t first_ms,second_ms,third_ms,expire_ms;
        float first_total,second_total,third_total;
    } const cases[]={
        {"Mohandar","MohandarPrismaticBeam","MohandarDoubleDamage","MohandarQuadDamage",700,3100,4900,9800,9,55,132},
        {"VoidRay","PrismaticBeam","VoidRayPhase2","VoidRayPhase3",700,4300,7900,12800,18,72,132}
    };
    for (uint32_t c=0;c<SC2_RETAIL_EFFECT_ARRAY_COUNT(cases);c++) {
        sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
        edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
        T_ASSERT(sc2_retail_effect_init(source,cases[c].unit,1,1,10,10));
        T_ASSERT(sc2_retail_effect_init(target,"Bunker",2,2,12,10));
        sc2_retail_effect_hold(target);
        sc2WeaponCombatView_t combat={0}; T_ASSERT(SC2_MapWeaponCombat(cases[c].weapon,&combat));
        T_ASSERT(SC2_WeaponCanTarget(source,target,&combat));
        float const before=sc2_retail_effect_vitals(target);
        uint32_t const started=sc2_test_time;
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
        SC2_RunFrame();
        float const launch_damage=before-sc2_retail_effect_vitals(target);
        T_FEQ(launch_damage,c==0 ? 0.0f : 9.0f,0.2f);
        sc2_retail_effect_step(started+cases[c].first_ms);
        float const first_stage_damage=before-sc2_retail_effect_vitals(target);
        T_FEQ(first_stage_damage,cases[c].first_total,0.2f);
        T_EQ(sc2_retail_effect_behavior_count(source,cases[c].stage2),0);
        T_EQ(sc2_retail_effect_behavior_count(source,cases[c].stage3),0);
        sc2_retail_effect_step(started+cases[c].second_ms);
        float const second_stage_total=before-sc2_retail_effect_vitals(target);
        T_FEQ(second_stage_total,cases[c].second_total,0.2f);
        T_ASSERT(sc2_retail_effect_behavior_count(source,cases[c].stage2)>0);
        T_EQ(sc2_retail_effect_behavior_count(source,cases[c].stage3),0);
        sc2_retail_effect_step(started+cases[c].third_ms);
        float const third_stage_total=before-sc2_retail_effect_vitals(target);
        T_FEQ(third_stage_total,cases[c].third_total,0.2f);
        T_ASSERT(sc2_retail_effect_behavior_count(source,cases[c].stage3)>0);

        SC2_CommandButton(&sc2_edicts[0],"stop,Stop");
        for (uint32_t i=0;i<source->unit.weapon_n;i++) source->unit.weapons[i].disabled=true;
        sc2_retail_effect_step(started+cases[c].third_ms+100);
        float const stopped_damage=sc2_retail_effect_vitals(target);
        T_ASSERT(sc2_retail_effect_behavior_count(source,cases[c].stage3)>0);
        sc2_retail_effect_step(started+cases[c].expire_ms-100);
        T_FEQ(sc2_retail_effect_vitals(target),stopped_damage,0.2f);
        T_ASSERT(sc2_retail_effect_behavior_count(source,cases[c].stage3)>0);
        sc2_retail_effect_step(started+cases[c].expire_ms);
        T_FEQ(sc2_retail_effect_vitals(target),stopped_damage,0.2f);
        T_EQ(sc2_retail_effect_behavior_count(source,cases[c].stage2),0);
        T_EQ(sc2_retail_effect_behavior_count(source,cases[c].stage3),0);
        for (uint32_t i=0;i<source->unit.weapon_n;i++) source->unit.weapons[i].disabled=false;
        float const before_restart=sc2_retail_effect_vitals(target);
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
        SC2_RunFrame();
        uint32_t const restarted=sc2_test_time;
        sc2_retail_effect_step(restarted+cases[c].first_ms);
        float const restarted_first=before_restart-sc2_retail_effect_vitals(target);
        T_FEQ(restarted_first,cases[c].first_total,0.2f);
        T_EQ(sc2_retail_effect_behavior_count(source,cases[c].stage2),0);
        T_EQ(sc2_retail_effect_behavior_count(source,cases[c].stage3),0);
        sc2_retail_effects_end(&saved);
    }
}

TEST(sc2_unit_actions, retail_punisher_slow_and_damage_are_siblings) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,1);
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("PunisherGrenades",&combat));
    sc2CombatEffect_t const *set=NULL,*slow=NULL,*damage=NULL;
    for (uint32_t i=0;i<combat.effect_count;i++) {
        if (!strcmp(combat.effects[i].id,"PunisherGrenadesSet")) set=&combat.effects[i];
        else if (!strcmp(combat.effects[i].id,"PunisherGrenadesSlow")) slow=&combat.effects[i];
        else if (!strcmp(combat.effects[i].id,"PunisherGrenadesU")) damage=&combat.effects[i];
    }
    T_ASSERT(set!=NULL); T_ASSERT(slow!=NULL); T_ASSERT(damage!=NULL);
    if (set && slow && damage) {
        bool has_slow=false,has_damage=false,has_slow_validator=false;
        for (uint32_t i=0;i<set->link_count;i++) if (set->links[i].role==SC2_COMBAT_LINK_CHILD) {
            has_slow|=!strcmp(set->links[i].id,"PunisherGrenadesSlow");
            has_damage|=!strcmp(set->links[i].id,"PunisherGrenadesU");
        }
        for (uint32_t i=0;i<slow->link_count;i++)
            has_slow_validator|=slow->links[i].role==SC2_COMBAT_LINK_VALIDATOR;
        T_ASSERT(has_slow); T_ASSERT(has_damage); T_ASSERT(has_slow_validator);
        T_EQ(slow->kind,SC2_COMBAT_APPLY_BEHAVIOR); T_EQ(damage->kind,SC2_COMBAT_DAMAGE);
        T_FEQ(damage->damage.amount,10,0.001f);
    }
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_terratron_tracking_is_cooldown_gated_and_damage_free) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,5);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2],
            *idle=&sc2_edicts[3],*idle_target=&sc2_edicts[4];
    T_ASSERT(sc2_retail_effect_init(source,"SS_TerraTron",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,"CruiserBike",2,2,12,10));
    T_ASSERT(sc2_retail_effect_init(idle,"MissileTurret",3,1,30,30));
    T_ASSERT(sc2_retail_effect_init(idle_target,"CruiserBike",4,2,50,50));
    sc2_retail_effect_hold(target); sc2_retail_effect_hold(idle_target);
    uint32_t slot=source->unit.weapon_n;
    for (uint32_t i=0;i<source->unit.weapon_n;i++) {
        source->unit.weapons[i].disabled=true;
        if (!strcmp(source->unit.weapons[i].link,"SS_TerraTronHeadTracking")) slot=i;
    }
    T_ASSERT(slot<source->unit.weapon_n);
    T_EQ(slot,0u);
    if (slot>=source->unit.weapon_n) { sc2_retail_effects_end(&saved); return; }
    source->unit.weapons[slot].disabled=false;
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("SS_TerraTronHeadTracking",&combat));
    T_ASSERT(SC2_WeaponCanTarget(source,target,&combat));
    float const target_before=sc2_retail_effect_vitals(target);
    float const idle_angle=idle->order.turret_angle;
    uint32_t const fire_time=sc2_test_time;
    bool const command_accepted=SC2_CommandTarget(&sc2_edicts[0],2);
    T_ASSERT(command_accepted);
    SC2_RunFrame();
    uint32_t const cooldown_due=source->order.next_attack;
    bool const cooldown_armed=(int32_t)(cooldown_due-sc2_test_time)>0;
    T_ASSERT(cooldown_armed);
    float const first_angle=source->order.turret_angle;
    target->s.origin2=(vec2_t){10,13}; target->s.origin.x=10; target->s.origin.y=13;
    sc2_retail_effect_step(cooldown_due);
    float const tracked_angle=source->order.turret_angle;
    float const angle_delta=fabsf(remainderf(tracked_angle-first_angle,(float)(2.0*M_PI)));
    T_ASSERT(angle_delta>0.3f);
    T_FEQ(sc2_retail_effect_vitals(target),target_before,0.001f);
    T_FEQ(idle->order.turret_angle,idle_angle,0.001f);
    char evidence[160];
    snprintf(evidence,sizeof(evidence),
        "command_accepted=%u;cooldown_armed=%u;yaw_delta=%.3f;target_damage=%.0f;idle_angle_delta=%.3f;cooldown_ms=%u",
        command_accepted ? 1u : 0u,cooldown_armed ? 1u : 0u,angle_delta,target_before-sc2_retail_effect_vitals(target),
        fabsf(remainderf(idle->order.turret_angle-idle_angle,(float)(2.0*M_PI))),cooldown_due-fire_time);
    T_ASSERT(sc2_retail_acceptance_write("liberty","Terran","SS_TerraTron","0","SS_TerraTronHeadTracking",
        "tracking_only",evidence));
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_lurker_cliff_gate_uses_authored_levels) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,4);
    edict_t *source=&sc2_edicts[1],*high=&sc2_edicts[2],*low=&sc2_edicts[3];
    T_ASSERT(sc2_retail_effect_init(source,"LurkerBurrowed",1,1,0,1));
    T_ASSERT(sc2_retail_effect_init(high,"Marine",2,2,1,0));
    T_ASSERT(sc2_retail_effect_init(low,"Marine",3,2,0,0));
    sc2_retail_effect_hold(high); sc2_retail_effect_hold(low);
    sc2Map_t *map=SC2_MapCurrent();
    T_ASSERT(map!=NULL);
    sc2MapSyncCliffLevel_t *const original_cliff=map ? map->t3SyncCliffLevel : NULL;
    size_t const bytes=sizeof(sc2MapSyncCliffLevel_t)+4*sizeof(uint16_t);
    sc2MapSyncCliffLevel_t *grid=gi.MemAlloc((int)bytes);
    T_ASSERT(grid!=NULL);
    if (grid && map) {
        memset(grid,0,bytes); grid->width=2; grid->height=2;
        grid->data[0]=0; grid->data[1]=64; grid->data[2]=0; grid->data[3]=64;
        map->t3SyncCliffLevel=grid;
        int32_t high_level=0,low_level=1;
        T_ASSERT(SC2_MapCliffLevelAtPoint(high->s.origin2.x,high->s.origin2.y,&high_level));
        T_ASSERT(SC2_MapCliffLevelAtPoint(low->s.origin2.x,low->s.origin2.y,&low_level));
        T_EQ(high_level,1); T_EQ(low_level,0);
        sc2WeaponCombatView_t combat={0};
        T_ASSERT(SC2_MapWeaponCombat("Lurker",&combat));
        T_ASSERT(SC2_WeaponCanTarget(source,high,&combat));
        T_ASSERT(!SC2_WeaponCanTarget(source,low,&combat));
        float const before=sc2_retail_effect_vitals(high),low_before=sc2_retail_effect_vitals(low);
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2)); SC2_RunFrame();
        sc2_retail_effect_step(sc2_test_time+3000u);
        float const damage=before-sc2_retail_effect_vitals(high);
        T_ASSERT(damage>0.0f);
        T_FEQ(sc2_retail_effect_vitals(low),low_before,0.001f);
        map->t3SyncCliffLevel=original_cliff;
        gi.MemFree(grid);
    } else if (grid) gi.MemFree(grid);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_punisher_slow_filter_does_not_suppress_sibling_damage) {
    static cstring_t const targets[]={"Marine","Bunker"};
    float damage[SC2_RETAIL_EFFECT_ARRAY_COUNT(targets)]={0};
    for (uint32_t case_index=0;case_index<SC2_RETAIL_EFFECT_ARRAY_COUNT(targets);case_index++) {
        sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
        edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
        T_ASSERT(sc2_retail_effect_init(source,"Marauder",1,1,10,10));
        T_ASSERT(sc2_retail_effect_init(target,targets[case_index],2,2,12,10));
        sc2_retail_effect_hold(target);
        sc2WeaponCombatView_t combat={0}; T_ASSERT(SC2_MapWeaponCombat("PunisherGrenades",&combat));
        uint32_t slot=source->unit.weapon_n; cstring_t slow_behavior=NULL;
        for (uint32_t i=0;i<source->unit.weapon_n;i++) {
            source->unit.weapons[i].disabled=true;
            if (!strcmp(source->unit.weapons[i].link,"PunisherGrenades")) slot=i;
        }
        T_ASSERT(slot<source->unit.weapon_n);
        if (slot>=source->unit.weapon_n) { sc2_retail_effects_end(&saved); continue; }
        source->unit.weapons[slot].disabled=false;
        for (uint32_t i=0;i<combat.effect_count;i++)
            if (combat.effects[i].kind==SC2_COMBAT_APPLY_BEHAVIOR) slow_behavior=combat.effects[i].behavior_id;
        T_ASSERT(slow_behavior!=NULL);
        float const edge_distance=MAX(combat.weapon.minimum_range,0.0f)+0.25f;
        float const center_distance=edge_distance+source->unit.radius+target->unit.radius;
        T_ASSERT(center_distance<=combat.weapon.range);
        target->s.origin2=(vec2_t){source->s.origin2.x+center_distance,source->s.origin2.y};
        target->s.origin.x=target->s.origin2.x; target->s.origin.y=target->s.origin2.y;
        T_ASSERT(SC2_WeaponCanTarget(source,target,&combat));
        float const before=sc2_retail_effect_vitals(target);
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],target->s.number));
        SC2_RunFrame();
        sc2_retail_effect_step(sc2_test_time+3000u);
        damage[case_index]=before-sc2_retail_effect_vitals(target);
        T_ASSERT(damage[case_index]>0.0f);
        if (!strcmp(targets[case_index],"Bunker") && slow_behavior)
            T_EQ(sc2_runtime_combat_behavior_count(target,slow_behavior),0);
        sc2_retail_effects_end(&saved);
    }
    T_ASSERT(damage[1]>damage[0]);
}
