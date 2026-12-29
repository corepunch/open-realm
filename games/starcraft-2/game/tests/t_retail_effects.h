/* Independent retail timing/target tests for authored SC2 effect mechanics. */
#include "shared/test.h"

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
static void sc2_retail_effect_step(uint32_t until,uint32_t step) {
    while ((int32_t)(until-sc2_test_time)>0) {
        uint32_t next=sc2_test_time+step;
        sc2_test_time=next>until ? until : next;
        SC2_RunFrame();
    }
}
static float sc2_retail_effect_vitals(edict_t const *unit) {
    return unit->unit.vitals[0].value+unit->unit.vitals[2].value;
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
    sc2_retail_effect_step(3000,50);
    T_FEQ(first_before-sc2_retail_effect_vitals(first),9.0f,0.2f);
    T_FEQ(second_before-sc2_retail_effect_vitals(second),3.0f,0.2f);
    T_FEQ(third_before-sc2_retail_effect_vitals(third),1.0f,0.2f);
    T_FEQ(sc2_retail_effect_vitals(ally),ally_before,0.001f);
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
    sc2_retail_effect_step(5000,50);
    T_ASSERT(SC2_CombatTestImpactCount()>0u);
    sc2CombatImpactObservation_t impact={0};
    T_ASSERT(SC2_CombatTestLastImpact(&impact));
    T_EQ(impact.source,attacker->s.number); T_EQ(impact.target,target->s.number);
    T_STREQ(impact.effect_id,"VileStreamImpact");
    T_EQ(impact.count,20u); T_EQ(impact.due-impact.first_due,3800u);
    T_EQ(SC2_CombatTestLaunchCount(),20u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_vilestream_channeled_periods_cancel_on_stop) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_retail_effect_init(source,"Virophage",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,"Marine",2,2,12,10));
    sc2_retail_effect_hold(target);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2)); SC2_RunFrame();
    source->order.next_attack=sc2_test_time+10000;
    sc2_retail_effect_step(2200,50);
    uint32_t const before_stop=SC2_CombatTestLaunchCount();
    T_ASSERT(before_stop>0u);
    SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    sc2_retail_effect_step(5000,50);
    T_EQ(SC2_CombatTestLaunchCount(),before_stop);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_spore_cannon_delays_launch_and_expires_without_impact) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_retail_effect_init(attacker,"SporeCannon",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,"Wraith",2,2,12,10));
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
    sc2_retail_effect_step(2899,50);
    T_EQ(SC2_CombatProjectileCount(),0u); T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effect_step(3000,50);
    T_ASSERT(SC2_CombatProjectileCount()>0u);
    sc2CombatProjectileObservation_t launched={0};
    T_ASSERT(SC2_CombatTestProjectileAt(0,&launched));
    T_STREQ(launched.ammo_unit,"SporeCannonFireMissile");
    T_EQ(launched.source,attacker->s.number); T_EQ(launched.target,target->s.number);
    T_EQ(launched.launch,2900u); T_EQ(launched.due,7900u);
    T_EQ(SC2_CombatTestLaunchCount(),1u);
    T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effect_step(8200,50);
    T_EQ(SC2_CombatProjectileCount(),0u);
    T_EQ(SC2_CombatTestImpactCount(),0u);
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_point_defense_intercepts_real_missile) {
    static cstring_t const launchers[]={"Viking","Wraith","Mutalisk","Corruptor","Phoenix"};
    static cstring_t const defenders[]={"PointDefenseDrone"};
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,5);
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2],*defender=&sc2_edicts[3];
    cstring_t launcher_type=NULL,weapon_link=NULL,target_type=NULL;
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
                launcher_type=launchers[i]; weapon_link=slots[j].link; target_type=chosen; found=true;
            }
        }
    }
    T_ASSERT(found);
    if (!found) { sc2_retail_effects_end(&saved); return; }
    T_ASSERT(sc2_retail_effect_init(attacker,launcher_type,1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,target_type,2,2,13,10));
    sc2_retail_effect_hold(target);
    T_ASSERT(sc2_retail_effect_init(defender,defenders[0],3,2,11,10));
    T_ASSERT(SC2_MapWeaponCombat("PointDefenseLaser",&intercept));
    T_ASSERT(!SC2_WeaponCanTarget(defender,target,&intercept));
    float const target_before=sc2_retail_effect_vitals(target);
    SC2_WeaponFire(attacker,target,weapon_link);
    edict_t *missile=NULL;
    for (uint32_t i=4;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse && sc2_edicts[i].unit.initialized &&
        (sc2_edicts[i].unit.target_flags&(1ull<<SC2_TARGET_MISSILE))) { missile=&sc2_edicts[i]; break; }
    T_ASSERT(missile!=NULL);
    if (missile) {
        T_ASSERT(SC2_WeaponCanTarget(defender,missile,&intercept));
        SC2_WeaponFire(defender,missile,"PointDefenseLaser");
        T_ASSERT(!SC2_UnitAlive(&missile->unit));
    }
    sc2_retail_effect_step(5000,50);
    T_FEQ(sc2_retail_effect_vitals(target),target_before,0.001f);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_leviathan_behavior_attacks_on_period) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
    edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_retail_effect_init(source,"Leviathan",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(target,"Wraith",2,2,12,10));
    sc2_retail_effect_hold(target);
    sc2UnitBehaviorRuntime_t behaviors[SC2_UNIT_BEHAVIORS]={0};
    uint32_t count=SC2_MapUnitBehaviorRuntime("Leviathan",behaviors,SC2_UNIT_BEHAVIORS);
    bool periodic=false; float period=0;
    for (uint32_t i=0;i<count && i<SC2_UNIT_BEHAVIORS;i++) if (behaviors[i].periodic_effect[0] && behaviors[i].period>0) {
        periodic=true; period=behaviors[i].period; break;
    }
    T_ASSERT(periodic);
    float const before=sc2_retail_effect_vitals(target);
    SC2_RunFrame();
    uint32_t first_due=100u+(uint32_t)(period*1000.0f);
    if (first_due>101) { sc2_test_time=first_due-1; SC2_RunFrame(); }
    T_FEQ(sc2_retail_effect_vitals(target),before,0.001f);
    sc2_retail_effect_step(first_due+3000,50);
    T_ASSERT(sc2_retail_effect_vitals(target)<before);
    sc2_retail_effects_end(&saved);
}

TEST(sc2_unit_actions, retail_effects_mohandar_and_voidray_charge_stages) {
    static struct { cstring_t unit,weapon; } const cases[]={
        {"Mohandar","MohandarPrismaticBeam"},{"VoidRay","PrismaticBeam"}
    };
    for (uint32_t c=0;c<SC2_RETAIL_EFFECT_ARRAY_COUNT(cases);c++) {
        sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
        edict_t *source=&sc2_edicts[1],*target=&sc2_edicts[2];
        T_ASSERT(sc2_retail_effect_init(source,cases[c].unit,1,1,10,10));
        T_ASSERT(sc2_retail_effect_init(target,"Marine",2,2,12,10));
        sc2_retail_effect_hold(target);
        sc2WeaponCombatView_t combat={0}; T_ASSERT(SC2_MapWeaponCombat(cases[c].weapon,&combat));
        float const before=sc2_retail_effect_vitals(target);
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
        SC2_RunFrame(); source->order.next_attack=sc2_test_time+10000;
        sc2_retail_effect_step(600,50);
        float const first_damage=before-sc2_retail_effect_vitals(target);
        T_ASSERT(first_damage>=9.0f);
        sc2_retail_effect_step(1800,50);
        T_ASSERT(before-sc2_retail_effect_vitals(target)>first_damage);
        sc2_retail_effects_end(&saved);
    }
}
