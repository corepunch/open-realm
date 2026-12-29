/* Retail attack sweep: each resolved CUnit weapon slot is enabled alone and fired through SC2_RunFrame. */
#include "shared/test.h"

#define SC2_RETAIL_WEAPON_SLOT_CAP 128 // catalog slot bound; matches SC2_MapUnitWeapons indexed-array limit
#define SC2_RETAIL_WEAPON_WAIT_MS 30000u // milliseconds; one-shot bound for delayed retail impact evidence
#define SC2_RETAIL_WEAPON_TICK_MS 100u // milliseconds; deterministic scheduler step for delayed combat evidence
#define SC2_RETAIL_TARGET_PROFILE_CAP 16 // target profiles; bounds distinct filter/radius probes per weapon slot

static FILE *sc2_retail_weapon_report(void) {
    cstring_t path=getenv("SC2_RETAIL_WEAPON_REPORT_PATH");
    T_ASSERT(path && *path);
    if (!path || !*path) return NULL;
    FILE *out=fopen(path,"w");
    T_ASSERT(out!=NULL);
    return out;
}
static FILE *sc2_retail_weapon_summary(void) {
    cstring_t path=getenv("SC2_RETAIL_WEAPON_SUMMARY_PATH");
    T_ASSERT(path && *path);
    if (!path || !*path) return NULL;
    FILE *out=fopen(path,"w");
    T_ASSERT(out!=NULL);
    return out;
}

static bool sc2_retail_weapon_probe(cstring_t type,cstring_t link,cstring_t target_type,
                                    uint32_t slot,uint32_t *frames,float *damage,bool *targetable) {
    *targetable=false;
    sc2MapObject_t attacker_obj,target_obj;
    if (!SC2_MapResolveUnit(type,&attacker_obj) || !SC2_MapResolveUnit(target_type,&target_obj)) return false;
    sc2UnitActionFrameSaved_t saved;
    SC2_CombatReset();
    sc2_unit_action_begin_frame_world(&saved,3);
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    bool initialized=sc2_unit_action_init_catalog_unit(attacker,type,1,1,(vec2_t){10,10}) &&
        sc2_unit_action_init_catalog_unit(target,target_type,2,2,(vec2_t){10,10});
    if (!initialized) { sc2_unit_action_end_frame_world(&saved); return false; }
    float separation=attacker->unit.radius+target->unit.radius+0.05f;
    target->s.origin.x=attacker->s.origin.x+separation;
    target->s.origin2.x=attacker->s.origin2.x+separation;
    target->unit.states|=1u<<SC2_UNIT_PAUSED;
    attacker->selected=1u<<1;
    bool slot_found=slot<attacker->unit.weapon_n && !strcmp(attacker->unit.weapons[slot].link,link);
    for (uint32_t i=0;i<attacker->unit.weapon_n;i++) attacker->unit.weapons[i].disabled=i!=slot;
    sc2WeaponCombatView_t combat={0};
    *targetable=slot_found && SC2_MapWeaponCombat(link,&combat) && SC2_WeaponCanTarget(attacker,target,&combat);
    float before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    float source_before=attacker->unit.vitals[0].value+attacker->unit.vitals[2].value;
    bool accepted=*targetable && SC2_CommandTarget(&sc2_edicts[0],2) && attacker->order.kind==SC2_ORDER_ATTACK;
    uint32_t run=0;
    if (accepted) {
        SC2_RunFrame();
        run=1;
        float after=target->unit.vitals[0].value+target->unit.vitals[2].value;
        if (after<before) *damage=before-after;
        bool scheduled=false;
        sc2WeaponCombatView_t view={0};
        if (*damage<=0 && SC2_MapWeaponCombat(link,&view)) for (uint32_t i=0;i<view.effect_count;i++) {
            sc2CombatEffect_t const *effect=&view.effects[i];
            for (uint32_t j=0;j<effect->link_count;j++) {
                sc2CombatEffectLink_t const *edge=&effect->links[j];
                scheduled|=edge->role==SC2_COMBAT_LINK_PERIODIC ||
                    (edge->role==SC2_COMBAT_LINK_IMPACT && effect->speed>0);
            }
        }
        if (scheduled) {
            attacker->order.next_attack=sc2_test_time+SC2_RETAIL_WEAPON_WAIT_MS+1000u;
            for (uint32_t elapsed=0;elapsed<SC2_RETAIL_WEAPON_WAIT_MS && *damage<=0;elapsed+=SC2_RETAIL_WEAPON_TICK_MS) {
                sc2_test_time+=SC2_RETAIL_WEAPON_TICK_MS; SC2_RunFrame(); run++;
                after=target->unit.vitals[0].value+target->unit.vitals[2].value;
                if (after<before) *damage=before-after;
            }
        }
    }
    T_FEQ(attacker->unit.vitals[0].value+attacker->unit.vitals[2].value,source_before,0.001f);
    *frames=run;
    sc2_unit_action_end_frame_world(&saved);
    SC2_CombatReset();
    return accepted;
}

static bool sc2_retail_weapon_target_matches(sc2WeaponCombatView_t const *weapon,
                                              cstring_t source_type,cstring_t target_type) {
    sc2MapObject_t source_obj,target_obj;
    if (!SC2_MapResolveUnit(source_type,&source_obj) || !SC2_MapResolveUnit(target_type,&target_obj)) return false;
    edict_t source={.inuse=true,.s={.player=1}},target={.inuse=true,.s={.player=2}};
    SC2_UnitInit(&source,&source_obj); SC2_UnitInit(&target,&target_obj);
    source.move.flying=!strcasecmp(source_obj.mover,"Fly");
    target.move.flying=!strcasecmp(target_obj.mover,"Fly");
    return SC2_WeaponCanTarget(&source,&target,weapon);
}

static uint64_t sc2_retail_weapon_unit_flags(cstring_t type) {
    sc2MapObject_t object;
    if (!SC2_MapResolveUnit(type,&object)) return 0;
    bool flying=!strcasecmp(object.mover,"Fly");
    uint64_t flags=SC2_MapUnitTargetFlags(type);
    flags&=~((1ull<<SC2_TARGET_AIR)|(1ull<<SC2_TARGET_GROUND));
    flags|=1ull<<(flying ? SC2_TARGET_AIR : SC2_TARGET_GROUND);
    return flags;
}

static void sc2_retail_weapon_graph_name(sc2WeaponCombatView_t const *graph,string_t out,uint32_t size) {
    bool kinds[SC2_COMBAT_UNSUPPORTED+1]={0};
    for (uint32_t i=0;i<graph->effect_count;i++) if (graph->effects[i].kind<=SC2_COMBAT_UNSUPPORTED)
        kinds[graph->effects[i].kind]=true;
    snprintf(out,size,"%s%s%s%s%s",
             kinds[SC2_COMBAT_DAMAGE] ? "damage" : "",
             kinds[SC2_COMBAT_SET] ? "+set" : "",
             kinds[SC2_COMBAT_PERSISTENT] ? "+persistent" : "",
             kinds[SC2_COMBAT_LAUNCH_MISSILE] ? "+missile" : "",
             kinds[SC2_COMBAT_UNSUPPORTED] ? "+unsupported" : "");
    if (!*out) snprintf(out,size,"empty");
}

TEST(sc2_retail_weapons, all_race_unit_weapon_slots_reach_production_combat) {
    cstring_t manifest_path=getenv("SC2_RETAIL_ROSTER_MANIFEST");
    cstring_t building_path=getenv("SC2_RETAIL_BUILDING_MANIFEST");
    FILE *manifest=manifest_path ? fopen(manifest_path,"r") : NULL;
    FILE *buildings=building_path ? fopen(building_path,"r") : NULL;
    FILE *out=sc2_retail_weapon_report(),*summary=sc2_retail_weapon_summary();
    T_ASSERT(manifest!=NULL && buildings!=NULL && out!=NULL && summary!=NULL);
    if (!manifest || !buildings || !out || !summary) {
        if (manifest) fclose(manifest); if (buildings) fclose(buildings);
        if (out) fclose(out); if (summary) fclose(summary); return;
    }
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,
                                   .mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    sc2PlayerState_t saved_players[32]; memcpy(saved_players,sc2_players,sizeof(saved_players));
    memset(sc2_players,0,sizeof(sc2_players));
    fprintf(out,"race\tunit\tslot\tweapon\tturret\tslot_mode\ttarget\ttarget_domain\teffect_root\tgraph\tdispatch\tresult\tdamage\tframes\n");
    uint32_t expected[3]={0},base_seen[3]={0},structure_expected[3]={0},structure_seen[3]={0};
    sc2RetailRosterRow_t roster[512]; uint32_t roster_count=0,slots=0,passed=0,failed=0,no_weapon=0;
    uint32_t slots_race[3]={0},observed_race[3]={0},failed_race[3]={0};
    uint32_t resolved_fail=0,unsupported_count=0,no_target=0,rejected=0,no_damage=0,capacity_fail=0,unit_fail=0;
    char line[512]; sc2RetailRosterRow_t row;
    while (sc2_unit_action_read_manifest_row(manifest,line,sizeof(line),expected,&row)) {
        base_seen[row.race_index]++;
        bool duplicate=false;
        for (uint32_t i=0;i<roster_count;i++) if (!strcmp(roster[i].race,row.race) && !strcmp(roster[i].id,row.id)) duplicate=true;
        if (!duplicate) {
            uint32_t const cap=sizeof(roster)/sizeof(roster[0]);
            T_ASSERT(roster_count<cap);
            if (roster_count<cap) roster[roster_count++]=row;
        }
    }
    while (fgets(line,sizeof(line),buildings)) {
        if (line[0]=='#') { T_ASSERT(sscanf(line,"#counts|%u|%u|%u",&structure_expected[0],&structure_expected[1],&structure_expected[2])==3); continue; }
        if (sscanf(line,"%15[^|]|%127[^\n]",row.race,row.id)!=2) { T_ASSERT(false); continue; }
        row.race_index=!strcmp(row.race,"Terran") ? 0 : !strcmp(row.race,"Protoss") ? 1 :
            !strcmp(row.race,"Zerg") ? 2 : -1;
        if (row.race_index<0) { T_ASSERT(false); continue; }
        structure_seen[row.race_index]++;
        bool duplicate=false;
        for (uint32_t i=0;i<roster_count;i++) if (!strcmp(roster[i].race,row.race) && !strcmp(roster[i].id,row.id)) duplicate=true;
        if (!duplicate) {
            uint32_t const cap=sizeof(roster)/sizeof(roster[0]);
            T_ASSERT(roster_count<cap);
            if (roster_count<cap) roster[roster_count++]=row;
        }
    }
    for (uint32_t u=0;u<roster_count;u++) {
        row=roster[u];
        sc2MapObject_t object;
        if (!SC2_MapResolveUnit(row.id,&object)) {
            failed++; unit_fail++;
            fprintf(out,"%s\t%s\t-\t-\t-\tno_slot\t-\t-\t-\t-\t-\tcatalog_unit_unresolved\t0\t0\n",row.race,row.id);
            continue;
        }
        sc2UnitWeapon_t weapons[SC2_RETAIL_WEAPON_SLOT_CAP];
        uint32_t count=SC2_MapUnitWeapons(row.id,weapons,SC2_RETAIL_WEAPON_SLOT_CAP);
        if (!count) {
            no_weapon++;
            fprintf(out,"%s\t%s\t-\t-\t-\tno_slot\t-\t-\t-\t-\t-\tno_configured_weapon\t0\t0\n",row.race,row.id);
        }
        for (uint32_t i=0;i<count;i++) {
            slots++; slots_race[row.race_index]++;
            if (i>=SC2_UNIT_WEAPONS) {
                failed++; failed_race[row.race_index]++; capacity_fail++;
                fprintf(out,"%s\t%s\t%u\t%s\t%s\truntime_capacity_exceeded\t-\t-\t-\t-\tnot_dispatched\truntime_slot_capacity_exceeded\t0\t0\n",
                        row.race,row.id,i,weapons[i].link,weapons[i].turret);
                continue;
            }
            sc2WeaponCombatView_t graph={0};
            bool resolved=SC2_MapWeaponCombat(weapons[i].link,&graph);
            uint32_t frames=0; float damage=0;
            bool accepted=false;
            bool graph_unsupported=false;
            if (resolved) for (uint32_t j=0;j<graph.effect_count;j++) graph_unsupported|=graph.effects[j].kind==SC2_COMBAT_UNSUPPORTED;
            cstring_t target=""; uint64_t profiles[SC2_RETAIL_TARGET_PROFILE_CAP]={0};
            float radii[SC2_RETAIL_TARGET_PROFILE_CAP]={0}; uint32_t profile_count=0; bool target_found=false;
            for (uint32_t t=0;resolved && t<roster_count && profile_count<SC2_RETAIL_TARGET_PROFILE_CAP;t++) {
                if (!sc2_retail_weapon_target_matches(&graph,row.id,roster[t].id)) continue;
                sc2MapObject_t target_obj; SC2_MapResolveUnit(roster[t].id,&target_obj);
                uint64_t flags=sc2_retail_weapon_unit_flags(roster[t].id);
                bool flying=!strcasecmp(target_obj.mover,"Fly");
                flags&=~((1ull<<SC2_TARGET_AIR)|(1ull<<SC2_TARGET_GROUND));
                flags|=1ull<<SC2_TARGET_ENEMY; flags|=1ull<<(flying ? SC2_TARGET_AIR : SC2_TARGET_GROUND);
                bool duplicate=false;
                for (uint32_t p=0;p<profile_count;p++) if (profiles[p]==flags && fabsf(radii[p]-target_obj.radius)<0.001f) duplicate=true;
                if (duplicate) continue;
                profiles[profile_count]=flags; radii[profile_count++]=target_obj.radius;
                target=roster[t].id; bool targetable=false;
                accepted=sc2_retail_weapon_probe(row.id,weapons[i].link,target,i,&frames,&damage,&targetable);
                target_found|=targetable;
                if (!targetable) continue;
                if (damage>0) break;
            }
            char graph_name[64]; sc2_retail_weapon_graph_name(&graph,graph_name,sizeof(graph_name));
            cstring_t result=!resolved ? "catalog_unresolved" : graph_unsupported ? "unsupported_graph" :
                !target_found ? "no_compatible_target" : !accepted ? "dispatch_rejected" :
                damage>0 ? "damage_observed" : "effect_no_damage_within_window";
            if (!strcmp(result,"damage_observed")) { passed++; observed_race[row.race_index]++; }
            else { failed++; failed_race[row.race_index]++; }
            if (!strcmp(result,"catalog_unresolved")) resolved_fail++;
            else if (!strcmp(result,"unsupported_graph")) unsupported_count++;
            else if (!strcmp(result,"no_compatible_target")) no_target++;
            else if (!strcmp(result,"dispatch_rejected")) rejected++;
            else if (!strcmp(result,"effect_no_damage_within_window")) no_damage++;
            sc2MapObject_t target_obj={0};
            if (target_found) SC2_MapResolveUnit(target,&target_obj);
            cstring_t domain=!target_found ? "-" : !strcasecmp(target_obj.mover,"Fly") ? "air" : "ground";
            fprintf(out,"%s\t%s\t%u\t%s\t%s\tprobe_candidate_enabled_siblings_disabled\t%s\t%s\t%s\t%s\t%s\t%s\t%.3f\t%u\n",
                    row.race,row.id,i,weapons[i].link,weapons[i].turret,target_found ? target : "-",domain,
                    *graph.weapon.effect ? graph.weapon.effect : "-",resolved ? graph_name : "unresolved",
                    accepted ? "accepted" : "rejected",
                    result,damage,frames);
        }
    }
    uint32_t unique_race[3]={0};
    for (uint32_t i=0;i<roster_count;i++) unique_race[roster[i].race_index]++;
    fprintf(summary,"metric\tvalue\nunit_rows_terran\t%u\nunit_rows_protoss\t%u\nunit_rows_zerg\t%u\n",
            expected[0],expected[1],expected[2]);
    fprintf(summary,"structure_rows_terran\t%u/%u\nstructure_rows_protoss\t%u/%u\nstructure_rows_zerg\t%u/%u\n",
            structure_seen[0],structure_expected[0],structure_seen[1],structure_expected[1],
            structure_seen[2],structure_expected[2]);
    fprintf(summary,"unique_types\t%u\nunique_types_terran\t%u\nunique_types_protoss\t%u\nunique_types_zerg\t%u\n",
            roster_count,unique_race[0],unique_race[1],unique_race[2]);
    fprintf(summary,"configured_slots\t%u\nobserved_damage\t%u\nfailed_slots\t%u\nno_weapon_types\t%u\n",
            slots,passed,failed,no_weapon);
    fprintf(summary,"configured_slots_by_race\t%u,%u,%u\nobserved_by_race\t%u,%u,%u\nfailed_by_race\t%u,%u,%u\n",
            slots_race[0],slots_race[1],slots_race[2],observed_race[0],observed_race[1],observed_race[2],
            failed_race[0],failed_race[1],failed_race[2]);
    fprintf(summary,"catalog_unresolved\t%u\nunsupported_graph\t%u\nno_compatible_target\t%u\n",
            resolved_fail,unsupported_count,no_target);
    fprintf(summary,"dispatch_rejected\t%u\neffect_no_damage_within_window\t%u\nruntime_slot_capacity_exceeded\t%u\ncatalog_unit_unresolved\t%u\n",
            rejected,no_damage,capacity_fail,unit_fail);
    T_EQ(base_seen[0],expected[0]); T_EQ(base_seen[1],expected[1]); T_EQ(base_seen[2],expected[2]);
    T_EQ(structure_seen[0],structure_expected[0]); T_EQ(structure_seen[1],structure_expected[1]);
    T_EQ(structure_seen[2],structure_expected[2]);
    T_ASSERT(slots>0); T_EQ(failed,0u);
    memcpy(sc2_players,saved_players,sizeof(saved_players));
    fclose(manifest); fclose(buildings); fclose(out); fclose(summary);
}
