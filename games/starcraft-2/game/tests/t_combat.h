/* Focused combat/catalog regressions driven through the production game path. */
#include "shared/test.h"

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
