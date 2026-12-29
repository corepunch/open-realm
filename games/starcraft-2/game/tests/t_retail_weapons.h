/* Retail attack sweep: each resolved CUnit weapon slot is isolated through SC2_RunFrame without overriding authored disable state. */
#include "shared/test.h"

#define SC2_RETAIL_WEAPON_SLOT_CAP 128 // catalog slot bound; matches SC2_MapUnitWeapons indexed-array limit
#define SC2_RETAIL_WEAPON_WAIT_MS 30000u // milliseconds; one-shot bound for delayed retail impact evidence
#define SC2_RETAIL_WEAPON_TICK_MS 100u // milliseconds; deterministic scheduler step for delayed combat evidence
#define SC2_RETAIL_TARGET_PROFILE_CAP 16 // target profiles; bounds distinct filter/radius probes per weapon slot
static void sc2_retail_effect_step(uint32_t time);
static uint32_t sc2_retail_no_attack_command_rejections;
static char sc2_retail_no_attack_command_keys[SC2_RETAIL_WEAPON_SLOT_CAP][96];
static void sc2_retail_note_no_attack_command(cstring_t type,cstring_t link) {
    char key[96]; snprintf(key,sizeof(key),"%s/%s",type,link);
    for (uint32_t i=0;i<sc2_retail_no_attack_command_rejections;i++)
        if (!strcmp(sc2_retail_no_attack_command_keys[i],key)) return;
    if (sc2_retail_no_attack_command_rejections<SC2_RETAIL_WEAPON_SLOT_CAP)
        snprintf(sc2_retail_no_attack_command_keys[sc2_retail_no_attack_command_rejections++],96,"%s",key);
}

static bool sc2_retail_activate_behavior_requirements(edict_t *unit,
                                                       sc2UnitBehaviorRuntime_t const *runtime);
static bool sc2_retail_behavior_attached(edict_t const *unit,cstring_t behavior_id);
static bool sc2_retail_behavior_enables_weapon(sc2UnitBehaviorRuntime_t const *runtime,cstring_t link);

typedef struct {
    char profile[16],race[16],unit[64],slot[8],weapon[128],outcome[32];
} sc2RetailAcceptanceExpected_t;

enum { SC2_RETAIL_ACCEPTANCE_CASE_CAP=32 };
static sc2RetailAcceptanceExpected_t sc2_retail_acceptance_cases[SC2_RETAIL_ACCEPTANCE_CASE_CAP];
static uint32_t sc2_retail_acceptance_case_count;
static bool sc2_retail_acceptance_loaded,sc2_retail_acceptance_started;

static void sc2_retail_acceptance_load(void) {
    if (sc2_retail_acceptance_loaded) return;
    sc2_retail_acceptance_loaded=true;
    cstring_t path=getenv("SC2_RETAIL_ACCEPTANCE_EXPECTED_PATH");
    FILE *input=path && *path ? fopen(path,"r") : NULL;
    if (!input) return;
    char line[512];
    while (fgets(line,sizeof(line),input)) {
        sc2RetailAcceptanceExpected_t row={0};
        if (line[0]=='p') continue;
        if (sscanf(line,"%15[^\t]\t%15[^\t]\t%63[^\t]\t%7[^\t]\t%127[^\t]\t%31[^\r\n]",
                   row.profile,row.race,row.unit,row.slot,row.weapon,row.outcome)!=6) continue;
        if (sc2_retail_acceptance_case_count<SC2_RETAIL_ACCEPTANCE_CASE_CAP)
            sc2_retail_acceptance_cases[sc2_retail_acceptance_case_count++]=row;
        else fprintf(stderr,"SC2 retail acceptance expectation capacity exceeded\n");
    }
    fclose(input);
}

static cstring_t sc2_retail_acceptance_expected(cstring_t profile,cstring_t race,cstring_t unit,
                                                 cstring_t slot,cstring_t weapon) {
    sc2_retail_acceptance_load();
    for (uint32_t i=0;i<sc2_retail_acceptance_case_count;i++) {
        sc2RetailAcceptanceExpected_t const *row=&sc2_retail_acceptance_cases[i];
        if (!strcmp(row->profile,profile) && !strcmp(row->race,race) && !strcmp(row->unit,unit) &&
            !strcmp(row->slot,slot) && !strcmp(row->weapon,weapon)) return row->outcome;
    }
    return NULL;
}

static bool sc2_retail_acceptance_write(cstring_t profile,cstring_t race,cstring_t unit,cstring_t slot,
                                         cstring_t weapon,cstring_t outcome,cstring_t evidence) {
    cstring_t path=getenv("SC2_RETAIL_ACCEPTANCE_REPORT_PATH");
    if (!path || !*path) return true;
    cstring_t expected=sc2_retail_acceptance_expected(profile,race,unit,slot,weapon);
    if (!expected || strcmp(expected,outcome) || !evidence || strchr(evidence,'\t') ||
        strchr(evidence,'\n') || strchr(evidence,'\r')) return false;
    FILE *output=fopen(path,sc2_retail_acceptance_started ? "a" : "w");
    if (!output) return false;
    if (!sc2_retail_acceptance_started)
        fprintf(output,"profile\trace\tunit\tslot\tweapon\toutcome\tevidence\n");
    sc2_retail_acceptance_started=true;
    int const written=fprintf(output,"%s\t%s\t%s\t%s\t%s\t%s\t%s\n",
        profile,race,unit,slot,weapon,outcome,evidence);
    bool const ok=written>0 && !ferror(output);
    fclose(output);
    return ok;
}

static void sc2_retail_gate_report_reset(void) {
    cstring_t path=getenv("SC2_RETAIL_GATE_REPORT_PATH");
    if (!path || !*path) return;
    FILE *out=fopen(path,"w");
    T_ASSERT(out!=NULL);
    if (!out) return;
    fprintf(out,"race\tunit\tslot\tweapon\tactivation_source\tactivation_input\tblocked_before\tactive_slot_enabled\tcommand_accepted\tdamage\tsource_died\tstatus\n");
    fclose(out);
}
static void sc2_retail_gate_report_row(cstring_t race,cstring_t unit,uint32_t slot,cstring_t weapon,
                                       cstring_t source,cstring_t input,bool blocked,bool enabled,
                                       bool accepted,float damage,bool source_died,cstring_t status) {
    cstring_t path=getenv("SC2_RETAIL_GATE_REPORT_PATH");
    if (!path || !*path) return;
    FILE *out=fopen(path,"a");
    T_ASSERT(out!=NULL);
    if (!out) return;
    fprintf(out,"%s\t%s\t%u\t%s\t%s\t%s\t%s\t%s\t%s\t%.3f\t%s\t%s\n",
            race,unit,slot,weapon,source,input,blocked?"yes":"no",enabled?"yes":"no",
            accepted?"yes":"no",damage,source_died?"yes":"no",status);
    fclose(out);
}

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

static void sc2_retail_weapon_write_unprobed(FILE *out,cstring_t race,cstring_t unit,cstring_t slot,
                                              cstring_t weapon,cstring_t turret,cstring_t status) {
    fprintf(out,"%s\t%s\t%s\t%s\t%s\t-\t-\t-\t-\t-\t-\t-\t-\t-\t-\tnot_dispatched\tno_damage_observed\t%s\t-\t-\t-\t0\t0\tno\tno\tnot_probed\t0\t0\n",
            race,unit,slot,weapon,turret,status);
}

static bool sc2_retail_weapon_probe(cstring_t type,cstring_t link,cstring_t target_type,
                                    uint32_t slot,float surface_gap,uint32_t *frames,float *damage,bool *targetable,
                                    bool *slot_enabled,bool *disabled_blocked,bool *turret_tracked,bool *cooldown_armed,
                                    bool *source_kill_expected,bool *source_died,cstring_t enable_behavior,bool *activated) {
    *targetable=false;
    *slot_enabled=false;
    *disabled_blocked=false;
    *turret_tracked=false;
    *cooldown_armed=false;
    *source_kill_expected=false;
    *source_died=false;
    *activated=false;
    sc2MapObject_t attacker_obj,target_obj;
    if (!SC2_MapResolveUnit(type,&attacker_obj) || !SC2_MapResolveUnit(target_type,&target_obj)) return false;
    SC2_TechTreeReset();
    SC2_TechTreeBindCatalog();
    sc2UnitActionFrameSaved_t saved;
    SC2_CombatReset();
    sc2_unit_action_begin_frame_world(&saved,3);
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    bool initialized=sc2_unit_action_init_catalog_unit(attacker,type,1,1,(vec2_t){10,10}) &&
        sc2_unit_action_init_catalog_unit(target,target_type,2,2,(vec2_t){10,10});
    if (!initialized) { sc2_unit_action_end_frame_world(&saved); return false; }
    if (attacker->order.turreted) {
        attacker->order.turret_angle=-0.5f;
        attacker->s.hover_value=SC2_PackTurretAngle(-0.5f);
    }
    float separation=attacker->unit.radius+target->unit.radius+surface_gap;
    target->s.origin.y=attacker->s.origin.y+separation;
    target->s.origin2.y=attacker->s.origin2.y+separation;
    target->unit.states|=1u<<SC2_UNIT_PAUSED;
    attacker->selected=1u<<1;
    bool slot_found=slot<attacker->unit.weapon_n && !strcmp(attacker->unit.weapons[slot].link,link);
    for (uint32_t i=0;i<attacker->unit.weapon_n;i++) if (i!=slot) attacker->unit.weapons[i].disabled=true;
    sc2WeaponCombatView_t combat={0};
    bool graph_found=slot_found && SC2_MapWeaponCombat(link,&combat);
    bool initial_enabled=graph_found && SC2_WeaponSlotEnabled(attacker,slot);
    bool initial_targetable=graph_found && SC2_WeaponCanTarget(attacker,target,&combat);
    if (initial_targetable && !initial_enabled) {
        bool const locked_command=SC2_CommandTarget(&sc2_edicts[0],2);
        *disabled_blocked=!locked_command && attacker->order.kind!=SC2_ORDER_ATTACK &&
            attacker->order.kind!=SC2_ORDER_MOVE;
        T_ASSERT(*disabled_blocked);
    }
    if (slot_found && enable_behavior && *enable_behavior) {
        sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(enable_behavior);
        bool const behavior_enables=runtime && sc2_retail_behavior_enables_weapon(runtime,link);
        T_ASSERT(behavior_enables);
        bool requirements_ready=runtime && sc2_retail_activate_behavior_requirements(attacker,runtime);
        T_ASSERT(requirements_ready);
        bool const already_attached=sc2_retail_behavior_attached(attacker,enable_behavior);
        if (already_attached) {
            *activated=behavior_enables && requirements_ready && SC2_WeaponSlotEnabled(attacker,slot);
        } else {
            sc2CombatEffect_t activation={0};
            strlcpy(activation.id,"RetailApplyBehavior",sizeof(activation.id));
            strlcpy(activation.behavior_id,enable_behavior,sizeof(activation.behavior_id));
            activation.kind=SC2_COMBAT_APPLY_BEHAVIOR; activation.behavior_scope=SC2_COMBAT_SCOPE_SOURCE;
            sc2WeaponCombatView_t activation_view={.effects=&activation,.effect_count=1};
            *activated=behavior_enables && requirements_ready &&
                SC2_CombatRunEffect(attacker,attacker,attacker,&activation_view,activation.id,sc2_test_time) &&
                sc2_retail_behavior_attached(attacker,enable_behavior);
        }
    }
    *slot_enabled=slot_found && SC2_WeaponSlotEnabled(attacker,slot);
    *targetable=graph_found && SC2_WeaponCanTarget(attacker,target,&combat);
    float before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    bool source_kill=false;
    if (slot_found && SC2_MapWeaponCombat(link,&combat)) for (uint32_t i=0;i<combat.effect_count;i++)
        source_kill|=combat.effects[i].kind==SC2_COMBAT_DAMAGE && combat.effects[i].impact_location==SC2_COMBAT_LOCATION_SOURCE_UNIT && combat.effects[i].damage.kill;
    *source_kill_expected=source_kill;
    bool command_accepted=*targetable && SC2_CommandTarget(&sc2_edicts[0],2);
    if (*targetable && initial_enabled && !command_accepted) {
        bool const attack_command=SC2_AttackCommandEnabled(attacker);
        T_ASSERT(!attack_command);
        if (!attack_command) sc2_retail_note_no_attack_command(type,link);
    }
    bool accepted=command_accepted && attacker->order.kind==SC2_ORDER_ATTACK;
    uint32_t const source_identity=attacker->combat_identity;
    *disabled_blocked|=*targetable && !initial_enabled && !command_accepted &&
        attacker->order.kind!=SC2_ORDER_ATTACK && attacker->order.kind!=SC2_ORDER_MOVE;
    uint32_t run=0;
    if (accepted) {
        SC2_RunFrame();
        run=1;
        float expected=atan2f(target->s.origin.y-attacker->s.origin.y,target->s.origin.x-attacker->s.origin.x);
        float actual=attacker->order.turreted ? SC2_UnpackTurretAngle(attacker->s.hover_value) : attacker->s.angle;
        float initial=attacker->order.turreted ? -0.5f : 0.0f;
        bool changed=fabsf(atan2f(sinf(actual-initial),cosf(actual-initial)))>0.1f;
        *turret_tracked=attacker->order.turreted && changed &&
            fabsf(atan2f(sinf(actual-expected),cosf(actual-expected)))<0.001f;
        *cooldown_armed=attacker->order.next_attack>sc2_test_time;
        float after=target->unit.vitals[0].value+target->unit.vitals[2].value;
        if (after<before) *damage=before-after;
        bool scheduled=false;
        sc2WeaponCombatView_t view={0};
        if (*damage<=0 && *slot_enabled && SC2_MapWeaponCombat(link,&view)) for (uint32_t i=0;i<view.effect_count;i++) {
            sc2CombatEffect_t const *effect=&view.effects[i];
            for (uint32_t j=0;j<effect->link_count;j++) {
                sc2CombatEffectLink_t const *edge=&effect->links[j];
                scheduled|=edge->role==SC2_COMBAT_LINK_PERIODIC ||
                    (edge->role==SC2_COMBAT_LINK_IMPACT && (effect->speed>0 || effect->flight_time>0));
            }
            scheduled|=effect->kind==SC2_COMBAT_USE_MAGAZINE;
        }
        if (scheduled || source_kill) {
            attacker->order.next_attack=sc2_test_time+SC2_RETAIL_WEAPON_WAIT_MS+1000u;
            for (uint32_t elapsed=0;elapsed<SC2_RETAIL_WEAPON_WAIT_MS &&
                 (*damage<=0 || (source_kill && attacker->inuse &&
                  attacker->combat_identity==source_identity && SC2_UnitAlive(&attacker->unit)));
                 elapsed+=SC2_RETAIL_WEAPON_TICK_MS) {
                sc2_test_time+=SC2_RETAIL_WEAPON_TICK_MS; SC2_RunFrame(); run++;
                after=target->unit.vitals[0].value+target->unit.vitals[2].value;
                if (after<before) *damage=before-after;
            }
        }
    }
    *source_died=!attacker->inuse || attacker->combat_identity!=source_identity ||
        !attacker->unit.initialized || !SC2_UnitAlive(&attacker->unit);
    if (source_kill && accepted) T_ASSERT(*source_died);
    else T_ASSERT(!*source_died);
    *frames=run;
    sc2_unit_action_end_frame_world(&saved);
    SC2_TechTreeReset();
    SC2_TechTreeBindCatalog();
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
    bool kinds[SC2_COMBAT_KIND_COUNT]={0};
    bool unknown=false;
    for (uint32_t i=0;i<graph->effect_count;i++) {
        if (graph->effects[i].kind<SC2_COMBAT_KIND_COUNT) kinds[graph->effects[i].kind]=true;
        else unknown=true;
    }
    snprintf(out,size,"%s%s%s%s%s%s%s%s%s%s%s%s",
             kinds[SC2_COMBAT_DAMAGE] ? "damage" : "",
             kinds[SC2_COMBAT_SET] ? "+set" : "",
             kinds[SC2_COMBAT_PERSISTENT] ? "+persistent" : "",
             kinds[SC2_COMBAT_LAUNCH_MISSILE] ? "+missile" : "",
             kinds[SC2_COMBAT_SWITCH] ? "+switch" : "",
             kinds[SC2_COMBAT_ENUM_AREA] ? "+enum_area" : "",
             kinds[SC2_COMBAT_USE_MAGAZINE] ? "+magazine" : "",
             kinds[SC2_COMBAT_APPLY_BEHAVIOR] ? "+apply_behavior" : "",
             kinds[SC2_COMBAT_REMOVE_BEHAVIOR] ? "+remove_behavior" : "",
             kinds[SC2_COMBAT_RELEASE_MAGAZINE] ? "+release_magazine" : "",
             kinds[SC2_COMBAT_UNSUPPORTED] ? "+unsupported" : "",
             unknown ? "+unknown_kind" : "");
    if (!*out) snprintf(out,size,"empty");
}

static void sc2_retail_weapon_kill_info(sc2WeaponCombatView_t const *graph,string_t out,uint32_t size) {
    out[0]=0;
    if (!graph) return;
    for (uint32_t i=0;i<graph->effect_count;i++) {
        sc2CombatEffect_t const *effect=&graph->effects[i];
        if (effect->kind!=SC2_COMBAT_DAMAGE || !effect->damage.kill) continue;
        size_t used=strlen(out);
        if (used>=size) return;
        snprintf(out+used,size-used,"%s%s@%u/%.3f/0x%llx/0x%llx",used?";":"",effect->id,
                 effect->impact_location,effect->damage.amount,
                 (unsigned long long)effect->source_required,(unsigned long long)effect->primary_required);
    }
}

static bool sc2_retail_weapon_has_only_zero_damage(sc2WeaponCombatView_t const *graph) {
    bool found=false;
    for (uint32_t i=0;i<graph->effect_count;i++) if (graph->effects[i].kind==SC2_COMBAT_DAMAGE) {
        found=true;
        if (graph->effects[i].damage.amount>0) return false;
    }
    return found;
}

static void sc2_retail_weapon_gate_info(cstring_t type,cstring_t link,string_t out,uint32_t size) {
    out[0]=0;
    sc2UnitBehaviorRuntime_t behaviors[SC2_UNIT_BEHAVIORS]={0};
    uint32_t count=SC2_MapUnitBehaviorRuntime(type,behaviors,SC2_UNIT_BEHAVIORS);
    for (uint32_t i=0;i<count && i<SC2_UNIT_BEHAVIORS;i++) {
        bool enable=false,disable=false;
        for (uint32_t j=0;j<behaviors[i].weapon_enable_count;j++) enable|=!strcmp(behaviors[i].weapon_enable[j],link);
        for (uint32_t j=0;j<behaviors[i].weapon_disable_count;j++) disable|=!strcmp(behaviors[i].weapon_disable[j],link);
        if (!enable && !disable) continue;
        size_t used=strlen(out);
        if (used>=size) return;
        int written=snprintf(out+used,size-used,"%s%s:%s%s",used?";":"",behaviors[i].link,
                            enable?"enable":"",disable?"disable":"");
        if (written<0 || (size_t)written>=size-used) return;
        used+= (size_t)written;
        static sc2TechRequirementKind_t const kinds[]={SC2_TECH_REQ_USE,SC2_TECH_REQ_SHOW};
        for (uint32_t r=0;r<behaviors[i].requirement_count;r++)
            for (uint32_t k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++)
                if (SC2_MapTechRequirementCount(behaviors[i].requirements[r],kinds[k])) {
                    written=snprintf(out+used,size-used,"{%c:%s}",kinds[k]==SC2_TECH_REQ_USE?'U':'S',
                                     behaviors[i].requirements[r]);
                    if (written<0 || (size_t)written>=size-used) return;
                    used+=(size_t)written;
                }
    }
}

static bool sc2_retail_behavior_attached(edict_t const *unit,cstring_t behavior_id) {
    if (!unit || !behavior_id || !*behavior_id) return false;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++)
        if (unit->unit.behaviors[i].count>0 && !strcmp(unit->unit.behaviors[i].link,behavior_id)) return true;
    return false;
}

static bool sc2_retail_behavior_enables_weapon(sc2UnitBehaviorRuntime_t const *runtime,cstring_t link) {
    if (!runtime || !link || !*link) return false;
    for (uint32_t i=0;i<runtime->weapon_enable_count;i++)
        if (!strcmp(runtime->weapon_enable[i],link)) return true;
    return false;
}

static void sc2_retail_assert_requirement_upgrades_zero(edict_t const *unit,uint32_t node_id,uint32_t depth) {
    if (!unit || !node_id || depth>=64) return;
    sc2TechReqNode_t const *node=SC2_MapTechRequirementNode(node_id);
    if (!node) return;
    if (node->kind==SC2_TECH_NODE_COUNT_UPGRADE && node->link[0])
        T_EQ(SC2_TechTreeUpgradeCount(unit->s.player,node->link,SC2_TECH_COUNT_COMPLETE_ONLY),0u);
    for (uint32_t i=0;i<node->child_count;i++) {
        sc2TechReqNode_t const *child=SC2_MapTechRequirementChild(node,i);
        if (child) sc2_retail_assert_requirement_upgrades_zero(unit,child->id,depth+1);
    }
}

static bool sc2_retail_grant_positive_upgrade_node(edict_t *unit,uint32_t node_id,uint32_t depth) {
    if (!unit || depth>=64 || !node_id) return false;
    sc2TechReqNode_t const *node=SC2_MapTechRequirementNode(node_id);
    if (!node || node->unresolved || node->kind==SC2_TECH_NODE_UNRESOLVED ||
        node->kind==SC2_TECH_NODE_UNINTERPRETED) return false;
    if (node->kind==SC2_TECH_NODE_AND) {
        bool all=true;
        for (uint32_t i=0;i<node->child_count;i++) {
            sc2TechReqNode_t const *child=SC2_MapTechRequirementChild(node,i);
            all &= child && sc2_retail_grant_positive_upgrade_node(unit,child->id,depth+1);
        }
        return all;
    }
    if (node->kind==SC2_TECH_NODE_COUNT_UPGRADE) {
        if (!node->link[0]) return false;
        uint32_t needed=node->has_value ? (uint32_t)MAX(1.0f,ceilf(node->value)) : 1;
        uint32_t const have=SC2_TechTreeUpgradeCount(unit->s.player,node->link,SC2_TECH_COUNT_COMPLETE_ONLY);
        for (uint32_t level=have;level<needed;level++)
            if (!SC2_TechTreeUpgradeAddLevel(unit->s.player,node->link,1)) return false;
        return true;
    }
    if (node->kind==SC2_TECH_NODE_COMPARE && node->child_count==2) {
        sc2TechReqNode_t const *left=SC2_MapTechRequirementChild(node,0);
        sc2TechReqNode_t const *right=SC2_MapTechRequirementChild(node,1);
        sc2TechReqNode_t const *upgrade=NULL,*literal=NULL;
        bool reverse=false;
        if (left && right && left->kind==SC2_TECH_NODE_COUNT_UPGRADE && right->kind==SC2_TECH_NODE_LITERAL) {
            upgrade=left; literal=right;
        } else if (left && right && left->kind==SC2_TECH_NODE_LITERAL && right->kind==SC2_TECH_NODE_COUNT_UPGRADE) {
            upgrade=right; literal=left; reverse=true;
        } else return true;
        sc2TechCompare_t op=node->compare;
        if (reverse) {
            if (op==SC2_TECH_COMPARE_LT) op=SC2_TECH_COMPARE_GT;
            else if (op==SC2_TECH_COMPARE_LE) op=SC2_TECH_COMPARE_GE;
            else if (op==SC2_TECH_COMPARE_GT) op=SC2_TECH_COMPARE_LT;
            else if (op==SC2_TECH_COMPARE_GE) op=SC2_TECH_COMPARE_LE;
        }
        if (op==SC2_TECH_COMPARE_LT || op==SC2_TECH_COMPARE_LE || op==SC2_TECH_COMPARE_NE) return true;
        if (op!=SC2_TECH_COMPARE_EQ && op!=SC2_TECH_COMPARE_GT && op!=SC2_TECH_COMPARE_GE) return false;
        if (!upgrade->link[0] || !literal->has_value || literal->value<0.0f) return false;
        uint32_t needed=(uint32_t)ceilf(literal->value);
        if (op==SC2_TECH_COMPARE_EQ && needed==0) return true;
        if (op==SC2_TECH_COMPARE_GT) needed=(uint32_t)floorf(literal->value)+1u;
        uint32_t const have=SC2_TechTreeUpgradeCount(unit->s.player,upgrade->link,SC2_TECH_COUNT_COMPLETE_ONLY);
        for (uint32_t level=have;level<needed;level++)
            if (!SC2_TechTreeUpgradeAddLevel(unit->s.player,upgrade->link,1)) return false;
        return true;
    }
    // OR and NOT need a selected authored branch before any upgrade can be granted safely.
    return node->kind!=SC2_TECH_NODE_OR && node->kind!=SC2_TECH_NODE_NOT;
}

static bool sc2_retail_activate_behavior_requirements(edict_t *unit,sc2UnitBehaviorRuntime_t const *runtime) {
    static sc2TechRequirementKind_t const kinds[]={SC2_TECH_REQ_USE,SC2_TECH_REQ_SHOW};
    for (uint32_t i=0;i<runtime->requirement_count;i++) for (uint32_t k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++) {
        uint32_t const count=SC2_MapTechRequirementCount(runtime->requirements[i],kinds[k]);
        for (uint32_t r=0;r<count;r++) {
            sc2TechRequirement_t const *requirement=SC2_MapTechRequirementAt(runtime->requirements[i],kinds[k],r);
            if (!requirement || !requirement->present || requirement->unresolved) return false;
            sc2_retail_assert_requirement_upgrades_zero(unit,requirement->root_node,0);
        }
    }
    for (uint32_t i=0;i<runtime->requirement_count;i++) for (uint32_t k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++) {
        uint32_t const count=SC2_MapTechRequirementCount(runtime->requirements[i],kinds[k]);
        if (count && SC2_TechTreeRequirementAllowsForProducer(unit,runtime->requirements[i],kinds[k])) continue;
        for (uint32_t r=0;r<count;r++) {
            sc2TechRequirement_t const *requirement=SC2_MapTechRequirementAt(runtime->requirements[i],kinds[k],r);
            if (!requirement || !sc2_retail_grant_positive_upgrade_node(unit,requirement->root_node,0)) return false;
        }
    }
    for (uint32_t i=0;i<runtime->requirement_count;i++) for (uint32_t k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++)
        if (SC2_MapTechRequirementCount(runtime->requirements[i],kinds[k]) &&
            !SC2_TechTreeRequirementAllowsForProducer(unit,runtime->requirements[i],kinds[k])) return false;
    return true;
}

static bool sc2_retail_weapon_enable_behavior(cstring_t type,cstring_t link,char out[64]) {
    out[0]=0;
    sc2UnitBehaviorRuntime_t behaviors[SC2_UNIT_BEHAVIORS]={0};
    uint32_t count=SC2_MapUnitBehaviorRuntime(type,behaviors,SC2_UNIT_BEHAVIORS);
    for (uint32_t i=0;i<count && i<SC2_UNIT_BEHAVIORS;i++)
        for (uint32_t j=0;j<behaviors[i].weapon_enable_count;j++) if (!strcmp(behaviors[i].weapon_enable[j],link)) {
            strlcpy(out,behaviors[i].link,64);
            return true;
        }
    return false;
}

static void sc2_retail_weapons_inventory_census(bool strict_damage) {
    cstring_t manifest_path=getenv("SC2_RETAIL_ROSTER_MANIFEST");
    cstring_t building_path=getenv("SC2_RETAIL_BUILDING_MANIFEST");
    FILE *manifest=manifest_path ? fopen(manifest_path,"r") : NULL;
    FILE *buildings=building_path ? fopen(building_path,"r") : NULL;
    FILE *out=sc2_retail_weapon_report(),*summary=sc2_retail_weapon_summary();
    sc2_retail_gate_report_reset();
    sc2_retail_no_attack_command_rejections=0;
    memset(sc2_retail_no_attack_command_keys,0,sizeof(sc2_retail_no_attack_command_keys));
    T_ASSERT(manifest!=NULL && buildings!=NULL && out!=NULL && summary!=NULL);
    if (!manifest || !buildings || !out || !summary) {
        if (manifest) fclose(manifest); if (buildings) fclose(buildings);
        if (out) fclose(out); if (summary) fclose(summary); return;
    }
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,
                                   .mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree,.cvar_string=gi.CvarString});
    sc2PlayerState_t saved_players[32]; memcpy(saved_players,sc2_players,sizeof(saved_players));
    memset(sc2_players,0,sizeof(sc2_players));
    cstring_t profile=SC2_MapCatalogProfile();
    cstring_t requested_profile=getenv("SC2_RETAIL_CATALOG_PROFILE");
    if (!requested_profile || !*requested_profile) requested_profile="liberty";
    T_STREQ(profile ? profile : "",requested_profile);
    fprintf(summary,"metric\tvalue\n");
    fprintf(summary,"catalog_profile\t%s\n",profile ? profile : "unknown");
    for (uint32_t i=0;;i++) { cstring_t root=SC2_MapCatalogRoot(i); if (!root) break; fprintf(summary,"catalog_root_%u\t%s\n",i,root); }
    fprintf(out,"race\tunit\tslot\tweapon\tturret\tauthored_disabled\tenabled_at_probe\tdisabled_blocked\tgate_behavior\ttarget\ttarget_domain\tsurface_gap\teffect_root\tgraph\tkill_leafs\tdispatch\tdamage_status\texecution_status\tturret_tracked\tcooldown_armed\tutility_status\tdamage\tframes\tsource_kill_expected\tsource_died\tactivation_status\tactivation_damage\tactivation_frames\n");
    uint32_t expected[3]={0},base_seen[3]={0},structure_expected[3]={0},structure_seen[3]={0};
    sc2RetailRosterRow_t roster[512]; uint32_t roster_count=0,slots=0,passed=0,failed=0,no_weapon=0;
    uint32_t slots_race[3]={0},observed_race[3]={0},failed_race[3]={0};
    uint32_t missing_weapon=0,incomplete_graph=0,empty_effect=0,unsupported_count=0,no_target=0,rejected=0,no_damage=0,disabled_count=0,disabled_blocked_count=0,capacity_fail=0,unit_fail=0,utility_tracking=0,source_kill_cases=0,source_death_cases=0,activation_cases=0,activation_hits=0;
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
            sc2_retail_weapon_write_unprobed(out,row.race,row.id,"-","-","-","catalog_unit_unresolved");
            continue;
        }
        sc2UnitWeapon_t weapons[SC2_RETAIL_WEAPON_SLOT_CAP];
        uint32_t count=SC2_MapUnitWeapons(row.id,weapons,SC2_RETAIL_WEAPON_SLOT_CAP);
        if (!count) {
            no_weapon++;
            sc2_retail_weapon_write_unprobed(out,row.race,row.id,"-","-","-","no_configured_weapon");
        }
        for (uint32_t i=0;i<count;i++) {
            slots++; slots_race[row.race_index]++;
            if (i>=SC2_UNIT_WEAPONS) {
                failed++; failed_race[row.race_index]++; capacity_fail++;
                char index[16]; snprintf(index,sizeof(index),"%u",i);
                sc2_retail_weapon_write_unprobed(out,row.race,row.id,index,weapons[i].link,weapons[i].turret,"runtime_slot_capacity_exceeded");
                continue;
            }
            bool weapon_defined=SC2_MapWeaponDefinitionExists(weapons[i].link);
            sc2WeaponPresentation_t fields={0};
            bool fields_resolved=weapon_defined && SC2_MapWeaponFields(weapons[i].link,&fields);
            sc2WeaponCombatView_t graph={0};
            bool resolved=weapon_defined && SC2_MapWeaponCombat(weapons[i].link,&graph);
            bool authored_disabled=weapons[i].disabled || (fields_resolved && fields.disabled);
            char gate_info[256]; sc2_retail_weapon_gate_info(row.id,weapons[i].link,gate_info,sizeof(gate_info));
            float surface_gap=fields_resolved ? MAX(0.05f,fields.minimum_range+0.05f) : 0.05f;
            uint32_t frames=0; float damage=0;
            bool accepted=false,disabled_blocked=false,turret_tracked=false,cooldown_armed=false,source_kill_expected=false,source_died=false;
            cstring_t activation_status="not_probed"; uint32_t activation_frames=0; float activation_damage=0;
            bool graph_unsupported=false;
            if (resolved) for (uint32_t j=0;j<graph.effect_count;j++)
                graph_unsupported|=graph.effects[j].kind==SC2_COMBAT_UNSUPPORTED || graph.effects[j].kind>=SC2_COMBAT_KIND_COUNT;
            cstring_t target=""; uint64_t profiles[SC2_RETAIL_TARGET_PROFILE_CAP]={0};
            float radii[SC2_RETAIL_TARGET_PROFILE_CAP]={0}; uint32_t profile_count=0; bool target_found=false;
            bool slot_enabled=!authored_disabled;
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
                bool blocked=false,tracked=false,cooldown=false;
                bool kill_expected=false,source_dead=false;
                bool activated=false;
                accepted=sc2_retail_weapon_probe(row.id,weapons[i].link,target,i,surface_gap,&frames,&damage,&targetable,&slot_enabled,&blocked,&tracked,&cooldown,&kill_expected,&source_dead,NULL,&activated);
                source_kill_expected|=kill_expected; source_died|=source_dead;
                disabled_blocked|=blocked;
                turret_tracked|=tracked;
                cooldown_armed|=cooldown;
                target_found|=targetable;
                if (!targetable) continue;
                if (damage>0) break;
            }
            char graph_name[64],kill_info[256]; sc2_retail_weapon_graph_name(&graph,graph_name,sizeof(graph_name));
            sc2_retail_weapon_kill_info(&graph,kill_info,sizeof(kill_info));
            char slot_key[16],acceptance_evidence[256];
            snprintf(slot_key,sizeof(slot_key),"%u",i);
            cstring_t acceptance=sc2_retail_acceptance_expected(profile ? profile : "",row.race,row.id,slot_key,weapons[i].link);
            cstring_t result=!weapon_defined ? "missing_weapon_definition" : !resolved && fields_resolved && !fields.effect[0] ? "empty_effect" :
                !resolved ? "incomplete_effect_graph" : graph_unsupported ? "unsupported_graph" :
                !target_found ? "no_compatible_target" : !slot_enabled ? "authored_disabled" : !accepted ? "dispatch_rejected" :
                damage>0 ? "damage_observed" : "accepted_no_damage";
            if (acceptance && (!strcmp(acceptance,"direct_damage") || !strcmp(acceptance,"profile_damage")) &&
                target_found && accepted && damage>0) {
                snprintf(acceptance_evidence,sizeof(acceptance_evidence),
                    "accepted=1;damage=%.3f;target=%s",damage,target);
                T_ASSERT(sc2_retail_acceptance_write(profile ? profile : "",row.race,row.id,slot_key,
                    weapons[i].link,acceptance,acceptance_evidence));
            }
            if (acceptance && !strcmp(acceptance,"profile_data_gap")) {
                T_ASSERT(!strcmp(result,"incomplete_effect_graph"));
                T_ASSERT(graph.failed_effect[0] && graph.failed_validator[0]);
                snprintf(acceptance_evidence,sizeof(acceptance_evidence),
                    "graph=%s;failed_effect=%s;failed_validator=%s",result,
                    graph.failed_effect,graph.failed_validator);
                T_ASSERT(sc2_retail_acceptance_write(profile ? profile : "",row.race,row.id,slot_key,
                    weapons[i].link,acceptance,acceptance_evidence));
            }
            if (acceptance && !strcmp(acceptance,"diagnosed_data_gap")) {
                T_ASSERT(!weapon_defined);
                T_ASSERT(!strcmp(result,"missing_weapon_definition"));
                T_ASSERT(!SC2_MapWeaponDefinitionExists(weapons[i].link));
                sc2UnitWeapon_t unit_links[SC2_RETAIL_WEAPON_SLOT_CAP];
                uint32_t const unit_weapon_count=SC2_MapUnitWeapons(row.id,unit_links,SC2_RETAIL_WEAPON_SLOT_CAP);
                uint32_t matching_link_count=0;
                for (uint32_t j=0;j<unit_weapon_count;j++)
                    if (!strcmp(unit_links[j].link,weapons[i].link)) matching_link_count++;
                snprintf(acceptance_evidence,sizeof(acceptance_evidence),
                    "definition_present=%u;unit_link_count=%u;catalog_outcome=%s",
                    weapon_defined ? 1u : 0u,matching_link_count,result);
                T_ASSERT(sc2_retail_acceptance_write(profile ? profile : "",row.race,row.id,slot_key,
                    weapons[i].link,acceptance,acceptance_evidence));
            }
            if (!strcmp(result,"damage_observed")) { passed++; observed_race[row.race_index]++; }
            else { failed++; failed_race[row.race_index]++; }
            if (!strcmp(result,"missing_weapon_definition")) missing_weapon++;
            else if (!strcmp(result,"empty_effect")) empty_effect++;
            else if (!strcmp(result,"incomplete_effect_graph")) incomplete_graph++;
            else if (!strcmp(result,"unsupported_graph")) unsupported_count++;
            else if (!strcmp(result,"no_compatible_target")) no_target++;
            else if (!strcmp(result,"dispatch_rejected")) rejected++;
            else if (!strcmp(result,"accepted_no_damage")) no_damage++;
            sc2MapObject_t target_obj={0};
            if (target_found) SC2_MapResolveUnit(target,&target_obj);
            cstring_t domain=!target_found ? "-" : !strcasecmp(target_obj.mover,"Fly") ? "air" : "ground";
            cstring_t dispatch=!resolved || !target_found ? "not_dispatched" : accepted ? "accepted" : "rejected";
            if (authored_disabled) disabled_count++;
            if (disabled_blocked) disabled_blocked_count++;
            if (!slot_enabled && target_found) T_ASSERT(disabled_blocked);
            T_ASSERT(!weapons[i].turret[0] || !accepted || !target_found || turret_tracked);
            if (authored_disabled && target_found) {
                char behavior[64];
                if (sc2_retail_weapon_enable_behavior(row.id,weapons[i].link,behavior)) {
                    bool active_targetable=false,active_enabled=false,active_blocked=false,active_tracked=false,active_cooldown=false;
                    bool active_kill=false,active_died=false,activated=false;
                    bool active_accepted=sc2_retail_weapon_probe(row.id,weapons[i].link,target,i,surface_gap,
                        &activation_frames,&activation_damage,&active_targetable,&active_enabled,&active_blocked,
                        &active_tracked,&active_cooldown,&active_kill,&active_died,behavior,&activated);
                    activation_cases++;
                    bool activation_hit=activated && active_enabled && active_targetable && active_accepted && activation_damage>0;
                    activation_status=activation_hit ? "enabled_damage_observed" : !activated ? "behavior_not_activated" :
                        !active_enabled ? "slot_still_disabled" : !active_targetable ? "target_ineligible" :
                        !active_accepted ? "dispatch_rejected" : "damage_not_observed";
                    if (activation_hit) activation_hits++;
                    T_ASSERT(activation_hit);
                    cstring_t gate_status=activation_hit ? "activated_damage_observed" : !activated ? "activation_failed" :
                        !active_enabled ? "still_disabled" : !active_targetable ? "target_ineligible" :
                        !active_accepted ? "dispatch_rejected" : "damage_not_observed";
                    sc2_retail_gate_report_row(row.race,row.id,i,weapons[i].link,"behavior_upgrade",
                        gate_info,disabled_blocked,active_enabled,active_accepted,activation_damage,active_died,gate_status);
                    if (source_kill_expected && active_accepted) { T_ASSERT(active_kill); T_ASSERT(active_died); }
                }
            }
            bool tracking_only=accepted && target_found && slot_enabled && damage<=0 && resolved &&
                sc2_retail_weapon_has_only_zero_damage(&graph) && turret_tracked && cooldown_armed;
            if (tracking_only) utility_tracking++;
            if (source_kill_expected && accepted) { source_kill_cases++; if (source_died) source_death_cases++; }
            fprintf(out,"%s\t%s\t%u\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%.3f\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%.3f\t%u\t%s\t%s\t%s\t%.3f\t%u\n",
                    row.race,row.id,i,weapons[i].link,weapons[i].turret,authored_disabled ? "yes" : "no",
                    slot_enabled ? "yes" : "no",disabled_blocked ? "yes" : "no",*gate_info?gate_info:"-",target_found ? target : "-",domain,
                    surface_gap,
                    resolved && *graph.weapon.effect ? graph.weapon.effect : fields_resolved && *fields.effect ? fields.effect : "-",
                    resolved ? graph_name : "unresolved",*kill_info?kill_info:"-",dispatch,
                    damage>0 ? "damage_observed" : "no_damage_observed",result,turret_tracked ? "yes" : "no",
                    cooldown_armed ? "yes" : "no",tracking_only ? "tracking_only_observed" : "none",damage,frames,
                    source_kill_expected ? "yes" : "no",source_died ? "yes" : "no",activation_status,activation_damage,activation_frames);
        }
    }
    uint32_t unique_race[3]={0};
    for (uint32_t i=0;i<roster_count;i++) unique_race[roster[i].race_index]++;
    fprintf(summary,"unit_rows_terran\t%u\nunit_rows_protoss\t%u\nunit_rows_zerg\t%u\n",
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
    fprintf(summary,"missing_weapon_definition\t%u\nempty_effect\t%u\nincomplete_effect_graph\t%u\nunsupported_graph\t%u\nno_compatible_target\t%u\n",
            missing_weapon,empty_effect,incomplete_graph,unsupported_count,no_target);
    fprintf(summary,"authored_disabled\t%u\ndisabled_blocked\t%u\ndispatch_rejected\t%u\naccepted_no_damage\t%u\nruntime_slot_capacity_exceeded\t%u\ncatalog_unit_unresolved\t%u\n",
            disabled_count,disabled_blocked_count,rejected,no_damage,capacity_fail,unit_fail);
    fprintf(summary,"dispatch_rejected_without_attack_command\t%u\n",sc2_retail_no_attack_command_rejections);
    T_EQ(rejected,sc2_retail_no_attack_command_rejections);
    fprintf(summary,"utility_turret_tracking_observed\t%u\n",utility_tracking);
    fprintf(summary,"authored_source_kill_cases\t%u\nobserved_source_deaths\t%u\n",source_kill_cases,source_death_cases);
    fprintf(summary,"gated_activation_cases\t%u\ngated_activation_damage_observed\t%u\n",activation_cases,activation_hits);
    T_EQ(base_seen[0],expected[0]); T_EQ(base_seen[1],expected[1]); T_EQ(base_seen[2],expected[2]);
    T_EQ(structure_seen[0],structure_expected[0]); T_EQ(structure_seen[1],structure_expected[1]);
    T_EQ(structure_seen[2],structure_expected[2]);
    cstring_t require_full_inventory=getenv("SC2_RETAIL_REQUIRE_FULL_INVENTORY");
    if (require_full_inventory && !strcmp(require_full_inventory,"1")) {
        struct { char const *profile,*race,*unit,*weapon; uint32_t slot; } const anchors[]={
            {"liberty","Protoss","PhotonCannon","PhotonCannon",0},
            {"liberty","Terran","InfestedMissileTurret","LongboltMissile",0},
            {"liberty","Terran","MercenaryFortress","FortressDefenses",0},
            {"liberty","Terran","MissileTurret","LongboltMissile",0},
            {"liberty","Terran","MissileTurret","HailstormMissilePods",1},
            {"liberty","Terran","PerditionTurret","PerditionTurretFlamethrower",0},
            {"liberty","Terran","PlanetaryFortress","TwinIbiksCannon",0},
            {"liberty","Terran","RenegadeMissileTurret","RenegadeLongboltMissile",0},
            {"liberty","Terran","SentryGun","SentryGun",0},
            {"liberty","Zerg","SpineCrawler","ImpalerTentacle",0},
            {"liberty","Zerg","SporeCannon","SporeCannon",0},
            {"liberty","Zerg","SporeCrawler","AcidSpew",0},
            {"swarm","Terran","ThorAP","ThorsHammer",0},
            {"swarm","Terran","ThorAP","LanceMissileLaunchers",1},
            {"swarm","Zerg","LurkerMPBurrowed","LurkerMP",0},
            {"void","Terran","ThorAP","LanceMissileLaunchers",0},
            {"void","Terran","ThorAP","ThorsHammer",1},
            {"void","Protoss","Colossus","ThermalLances",0},
            {"void","Zerg","Ravager","RavagerWeapon",0},
        };
        if (!strcmp(profile ? profile : "","liberty")) {
            T_EQ(roster_count,416u); T_EQ(slots,170u);
            T_EQ(slots_race[0],92u); T_EQ(slots_race[1],29u); T_EQ(slots_race[2],49u);
            T_ASSERT(utility_tracking>0);
            T_ASSERT(source_kill_cases>0); T_EQ(source_kill_cases,source_death_cases);
        } else if (!strcmp(profile ? profile : "","swarm")) {
            T_EQ(roster_count,221u); T_EQ(slots,82u);
            T_EQ(slots_race[0],30u); T_EQ(slots_race[1],18u); T_EQ(slots_race[2],34u);
            T_EQ(structure_expected[0],69u); T_EQ(structure_expected[1],18u); T_EQ(structure_expected[2],26u);
            sc2UnitWeapon_t high_templar[SC2_RETAIL_WEAPON_SLOT_CAP];
            sc2UnitWeapon_t void_ray[SC2_RETAIL_WEAPON_SLOT_CAP];
            T_EQ(SC2_MapUnitWeapons("HighTemplar",high_templar,SC2_RETAIL_WEAPON_SLOT_CAP),0u);
            T_EQ(SC2_MapUnitWeapons("VoidRay",void_ray,SC2_RETAIL_WEAPON_SLOT_CAP),1u);
            T_STREQ(void_ray[0].link,"VoidRaySwarm");
        } else if (!strcmp(profile ? profile : "","void")) {
            T_EQ(roster_count,359u); T_EQ(slots,102u);
            T_EQ(slots_race[0],36u); T_EQ(slots_race[1],27u); T_EQ(slots_race[2],39u);
            T_EQ(structure_expected[0],177u); T_EQ(structure_expected[1],19u); T_EQ(structure_expected[2],26u);
        } else T_ASSERT(false);
        for (uint32_t a=0;a<sizeof(anchors)/sizeof(anchors[0]);a++) {
            if (strcmp(anchors[a].profile,profile ? profile : "")) continue;
            sc2RetailRosterRow_t const *anchor_row=NULL;
            for (uint32_t u=0;u<roster_count;u++) if (!strcmp(roster[u].race,anchors[a].race) &&
                !strcmp(roster[u].id,anchors[a].unit)) { anchor_row=&roster[u]; break; }
            T_ASSERT(anchor_row!=NULL);
            if (!anchor_row) continue;
            sc2UnitWeapon_t anchor_weapons[SC2_RETAIL_WEAPON_SLOT_CAP];
            uint32_t anchor_count=SC2_MapUnitWeapons(anchor_row->id,anchor_weapons,SC2_RETAIL_WEAPON_SLOT_CAP);
            T_ASSERT(anchors[a].slot<anchor_count);
            if (anchors[a].slot<anchor_count) T_STREQ(anchor_weapons[anchors[a].slot].link,anchors[a].weapon);
        }
    }
    T_ASSERT(slots>0);
    if (strict_damage) T_EQ(failed,0u);
    memcpy(sc2_players,saved_players,sizeof(saved_players));
    fclose(manifest); fclose(buildings); fclose(out); fclose(summary);
}

TEST(sc2_retail_weapons, all_race_unit_weapon_slots_reach_production_combat) {
    sc2_retail_weapons_inventory_census(true);
}

TEST(sc2_retail_combat_739, acceptance_census_records_all_slots_and_known_results) {
    sc2_retail_weapons_inventory_census(false);
}

TEST(sc2_retail_combat_739, upgrade_gate_activation_does_not_leak_between_fresh_probes) {
    uint32_t frames=0; float damage=0.0f;
    bool targetable=false,enabled=false,blocked=false,tracked=false,cooldown=false;
    bool kill_expected=false,source_died=false,activated=false;
    bool accepted=sc2_retail_weapon_probe("Goliath","GoliathAUpgraded","Wraith",2,0.05f,
        &frames,&damage,&targetable,&enabled,&blocked,&tracked,&cooldown,&kill_expected,&source_died,NULL,&activated);
    T_ASSERT(targetable && !enabled && blocked && !accepted && damage<=0.0f);
    frames=0; damage=0.0f; targetable=false; enabled=false; blocked=false;
    tracked=false; cooldown=false; kill_expected=false; source_died=false; activated=false;
    accepted=sc2_retail_weapon_probe("Goliath","GoliathAUpgraded","Wraith",2,0.05f,
        &frames,&damage,&targetable,&enabled,&blocked,&tracked,&cooldown,&kill_expected,&source_died,
        "MultilockTargetingSystems",&activated);
    T_ASSERT(activated && targetable && enabled && accepted && damage>0.0f);
    frames=0; damage=0.0f; targetable=false; enabled=false; blocked=false;
    tracked=false; cooldown=false; kill_expected=false; source_died=false; activated=false;
    accepted=sc2_retail_weapon_probe("Goliath","GoliathAUpgraded","Wraith",2,0.05f,
        &frames,&damage,&targetable,&enabled,&blocked,&tracked,&cooldown,&kill_expected,&source_died,NULL,&activated);
    T_ASSERT(targetable && !enabled && blocked && !accepted && damage<=0.0f);
}

TEST(sc2_retail_combat_739, infestor_terran_authored_weapon_has_positive_damage) {
    cstring_t profile=getenv("SC2_RETAIL_CATALOG_PROFILE");
    if (profile && strcmp(profile,"liberty")) return;
    T_STREQ(SC2_MapCatalogProfile(),"liberty");
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("InfestedGuassRifle",&combat));
    bool authored_positive=false;
    for (uint32_t i=0;i<combat.effect_count;i++)
        if (combat.effects[i].kind==SC2_COMBAT_DAMAGE && combat.effects[i].damage.amount>0)
            authored_positive=true;
    T_ASSERT(authored_positive);
    /* LibertyMulti overrides Liberty's 5 damage to 8 for this weapon. */
    uint32_t frames=0; float damage=0.0f;
    bool targetable=false,enabled=false,blocked=false,tracked=false,cooldown=false;
    bool kill_expected=false,source_died=false,activated=false;
    bool accepted=sc2_retail_weapon_probe("InfestorTerran","InfestedGuassRifle","Marine",0,0.05f,
        &frames,&damage,&targetable,&enabled,&blocked,&tracked,&cooldown,&kill_expected,&source_died,NULL,&activated);
    T_ASSERT(targetable && enabled && accepted && damage>0.0f);

    /* Exercise the registered production natives against a live retail catalog unit. */
    sc2UnitActionFrameSaved_t saved;
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
    sc2_unit_action_begin_frame_world(&saved,2);
    edict_t *infestor=&sc2_edicts[1];
    T_ASSERT(sc2_unit_action_init_catalog_unit(infestor,"InfestorTerran",1,1,(vec2_t){10,10}));
    infestor->unit.map_id=1;
    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate(); T_ASSERT(vm!=NULL); sc2_level.vm=vm;
    char script[]="native unit UnitFromId(int id);"
        "native fixed UnitWeaponRange (unit inUnit, int weaponIndex);"
        "native fixed UnitWeaponPeriod (unit inUnit, int weaponIndex);"
        "native fixed UnitWeaponDamage (unit inUnit, int weaponIndex, int attributeIndex, bool maximumDamage);"
        "native void UnitSetHeight (unit inUnit, fixed worldHeight, fixed duration);"
        "native void UnitSetCustomValue (unit inUnit, int customIndex, fixed customValue);"
        "void main(){unit u=UnitFromId(1);"
        "UnitSetCustomValue(u,0,UnitWeaponRange(u,1));"
        "UnitSetCustomValue(u,1,UnitWeaponPeriod(u,1));"
        "UnitSetCustomValue(u,2,UnitWeaponDamage(u,1,-1,false));"
        "UnitSetHeight(u,123.0,0.0);} ";
    T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY));
    T_ASSERT(jass_hasfunction(vm,"main"));
    jass_callbyname(vm,"main",false);
    T_ASSERT(!jass_rterror_pending(vm));
    T_FEQ(infestor->s.origin.z,123.0f,0.01f);
    T_FEQ(infestor->unit.custom[0],combat.weapon.range,0.001f);
    T_FEQ(infestor->unit.custom[1],combat.weapon.period,0.001f);
    T_FEQ(combat.weapon.period,0.8608f,0.001f);
    T_FEQ(infestor->unit.custom[2],8.0f,0.001f);
    sc2_level.vm=NULL; jass_close(vm); galaxy_reset();
    sc2_unit_action_end_frame_world(&saved);
    SC2_CombatReset(); SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
}

TEST(sc2_retail_combat_739, void_colossus_thermal_lances_hits_primary_and_area_secondary) {
    cstring_t profile=getenv("SC2_RETAIL_CATALOG_PROFILE");
    if (!profile || strcmp(profile,"void")) return;
    T_STREQ(SC2_MapCatalogProfile(),"void");
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("ThermalLances",&combat));
    T_ASSERT(combat.effect_count>0);
    sc2CombatEffect_t const *forward=NULL;
    for (uint32_t i=0;i<combat.effect_count;i++) if (!strcmp(combat.effects[i].id,"ThermalLancesForward"))
        forward=&combat.effects[i];
    T_ASSERT(forward!=NULL);
    if (!forward) return;
    T_EQ(forward->periodic_offset_count,11u);
    T_FEQ(forward->periodic_offsets[0][0],-1.25f,0.001f);
    T_FEQ(forward->periodic_offsets[10][0],1.25f,0.001f);
    sc2UnitActionFrameSaved_t saved;
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
    sc2_unit_action_begin_frame_world(&saved,6);
    edict_t *attacker=&sc2_edicts[1],*primary=&sc2_edicts[2],*secondary=&sc2_edicts[3],*ally=&sc2_edicts[4];
    T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,"Colossus",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(primary,"Marine",2,2,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(secondary,"Marine",3,2,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(ally,"Marine",4,1,(vec2_t){10,10}));
    float gap=MAX(combat.weapon.minimum_range+0.05f,1.0f);
    gap=MIN(gap,MAX(combat.weapon.minimum_range+0.05f,combat.weapon.range-0.05f));
    float const primary_x=attacker->s.origin2.x+attacker->unit.radius+primary->unit.radius+gap;
    primary->s.origin.x=primary_x; primary->s.origin2.x=primary_x;
    float lateral=0.0f;
    for (uint32_t i=0;i<forward->periodic_offset_count;i++) if (fabsf(fabsf(forward->periodic_offsets[i][0])-1.0f)<0.001f &&
        fabsf(forward->periodic_offsets[i][1])<0.001f) lateral=forward->periodic_offsets[i][0];
    T_ASSERT(fabsf(lateral)>0.9f);
    float const lateral_gap=MAX(primary->unit.radius+secondary->unit.radius+0.1f, fabsf(lateral));
    secondary->s.origin.x=primary_x; secondary->s.origin2.x=primary_x;
    secondary->s.origin.y=primary->s.origin2.y+lateral_gap; secondary->s.origin2.y=primary->s.origin2.y+lateral_gap;
    ally->s.origin.x=primary_x; ally->s.origin2.x=primary_x;
    ally->s.origin.y=primary->s.origin2.y-lateral_gap; ally->s.origin2.y=primary->s.origin2.y-lateral_gap;
    primary->unit.states|=1u<<SC2_UNIT_PAUSED;
    secondary->unit.states|=1u<<SC2_UNIT_PAUSED;
    ally->unit.states|=1u<<SC2_UNIT_PAUSED;
    attacker->selected=1u<<1;
    T_ASSERT(attacker->unit.weapon_n>0);
    if (attacker->unit.weapon_n) for (uint32_t i=1;i<attacker->unit.weapon_n;i++) attacker->unit.weapons[i].disabled=true;
    T_STREQ(attacker->unit.weapons[0].link,"ThermalLances");
    T_ASSERT(SC2_WeaponCanTarget(attacker,primary,&combat));
    float const primary_before=primary->unit.vitals[0].value+primary->unit.vitals[2].value;
    float const secondary_before=secondary->unit.vitals[0].value+secondary->unit.vitals[2].value;
    float const ally_before=ally->unit.vitals[0].value+ally->unit.vitals[2].value;
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],primary->s.number));
    T_EQ(attacker->order.kind,SC2_ORDER_ATTACK);
    SC2_RunFrame();
    float const primary_first_frame_damage=primary_before-(primary->unit.vitals[0].value+primary->unit.vitals[2].value);
    float const secondary_first_frame_damage=secondary_before-(secondary->unit.vitals[0].value+secondary->unit.vitals[2].value);
    uint32_t first_shot_cooldown=attacker->order.next_attack;
    for (uint32_t elapsed=0;elapsed<1500u && (int32_t)(first_shot_cooldown-sc2_test_time)>0;elapsed+=FRAMETIME) {
        sc2_test_time+=FRAMETIME; SC2_RunFrame();
        float primary_now=primary_before-(primary->unit.vitals[0].value+primary->unit.vitals[2].value);
        float secondary_now=secondary_before-(secondary->unit.vitals[0].value+secondary->unit.vitals[2].value);
        if (primary_now>0.0f && secondary_now>0.0f) break;
    }
    float const primary_damage=primary_before-(primary->unit.vitals[0].value+primary->unit.vitals[2].value);
    float const secondary_damage=secondary_before-(secondary->unit.vitals[0].value+secondary->unit.vitals[2].value);
    float const ally_damage=ally_before-(ally->unit.vitals[0].value+ally->unit.vitals[2].value);
    SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    T_FEQ(primary_first_frame_damage,0.0f,0.001f);
    T_FEQ(secondary_first_frame_damage,0.0f,0.001f);
    T_ASSERT(first_shot_cooldown>0u);
    T_FEQ(primary_damage,30.0f,0.001f);
    T_FEQ(secondary_damage,30.0f,0.001f);
    T_FEQ(ally_damage,0.0f,0.001f);
    if (primary_damage==30.0f && secondary_damage==30.0f && ally_damage==0.0f) {
        char evidence[192];
        snprintf(evidence,sizeof(evidence),"accepted=1;damage=%.3f;target=Marine;area_hits=1;secondary_damage=%.3f;ally_damage=%.3f;secondary_identity=%u",
            primary_damage,secondary_damage,ally_damage,secondary->combat_identity);
        T_ASSERT(sc2_retail_acceptance_write("void","Protoss","Colossus","0","ThermalLances",
            "area_damage",evidence));
    }
    sc2_unit_action_end_frame_world(&saved);
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
}

static sc2MapSyncCliffLevel_t *sc2_retail_read_clif(cstring_t path) {
    if (!path || !*path) return NULL;
    FILE *input=fopen(path,"rb");
    if (!input) return NULL;
    if (fseek(input,0,SEEK_END)!=0) { fclose(input); return NULL; }
    long const length=ftell(input);
    if (length<(long)sizeof(sc2MapSyncCliffLevel_t) || length>8*1024*1024 || fseek(input,0,SEEK_SET)!=0) {
        fclose(input); return NULL;
    }
    sc2MapSyncCliffLevel_t *grid=gi.MemAlloc((int)length);
    if (!grid) { fclose(input); return NULL; }
    bool const read_ok=fread(grid,1,(size_t)length,input)==(size_t)length;
    fclose(input);
    uint64_t const cells=(uint64_t)grid->width*(uint64_t)grid->height;
    uint64_t const expected=(uint64_t)sizeof(sc2MapSyncCliffLevel_t)+cells*sizeof(uint16_t);
    if (!read_ok || grid->fourcc!=MAKEFOURCC('C','L','I','F') || grid->version!=100 ||
        !grid->width || !grid->height || expected!=(uint64_t)length) {
        gi.MemFree(grid); return NULL;
    }
    return grid;
}

TEST(sc2_retail_combat_739, retail_lurker_cliff_gate_uses_casc_terrain_samples) {
    cstring_t profile=SC2_MapCatalogProfile();
    if (!profile || (strcmp(profile,"liberty") && strcmp(profile,"swarm") && strcmp(profile,"void"))) return;
    cstring_t path=getenv("SC2_RETAIL_CLIF_PATH");
    T_ASSERT(path!=NULL && *path);
    sc2Map_t *map=SC2_MapCurrent();
    T_ASSERT(map!=NULL);
    if (!map || !path || !*path) return;
    sc2MapSyncCliffLevel_t *grid=sc2_retail_read_clif(path);
    T_ASSERT(grid!=NULL);
    if (!grid) return;
    sc2MapSyncCliffLevel_t *const original=map->t3SyncCliffLevel;
    map->t3SyncCliffLevel=grid;
    float const cell=map->cell_size;
    vec2_t const origin=map->origin;
    T_FEQ(cell,1.0f,0.001f); T_FEQ(origin.x,0.0f,0.001f); T_FEQ(origin.y,0.0f,0.001f);
    int32_t sample_high=0,sample_low=1,sample_secondary=0,sample_ally=0;
    T_ASSERT(SC2_MapCliffLevelAtPoint(33.0f,8.0f,&sample_high));
    T_ASSERT(SC2_MapCliffLevelAtPoint(33.0f,9.0f,&sample_low));
    T_ASSERT(SC2_MapCliffLevelAtPoint(34.0f,8.0f,&sample_secondary));
    T_ASSERT(SC2_MapCliffLevelAtPoint(32.0f,8.0f,&sample_ally));
    T_EQ(sample_high,1); T_EQ(sample_low,0); T_EQ(sample_secondary,1); T_EQ(sample_ally,1);

    cstring_t unit=!strcmp(profile,"liberty") ? "LurkerBurrowed" : "LurkerMPBurrowed";
    cstring_t weapon=!strcmp(profile,"liberty") ? "Lurker" : "LurkerMP";
    sc2UnitActionFrameSaved_t saved;
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
    sc2_unit_action_begin_frame_world(&saved,7);
    edict_t *source=&sc2_edicts[1],*primary=&sc2_edicts[2],*secondary=&sc2_edicts[3],
            *ally=&sc2_edicts[4],*low=&sc2_edicts[5],*midpoint=&sc2_edicts[6];
    bool const cliff_gated=strcmp(profile,"void")!=0;
    vec2_t const source_point=cliff_gated ? (vec2_t){29,8} : (vec2_t){38,8};
    vec2_t const primary_point=cliff_gated ? (vec2_t){34,8} : (vec2_t){35,8};
    vec2_t const secondary_point=cliff_gated ? (vec2_t){33,8} : (vec2_t){36,8};
    vec2_t const ally_point=cliff_gated ? (vec2_t){32,8} : (vec2_t){37,8};
    vec2_t const control_point=cliff_gated ? (vec2_t){33,9} : (vec2_t){50,8};
    T_ASSERT(sc2_unit_action_init_catalog_unit(source,unit,1,1,source_point));
    T_ASSERT(sc2_unit_action_init_catalog_unit(primary,"Marine",2,2,primary_point));
    T_ASSERT(sc2_unit_action_init_catalog_unit(secondary,"Marine",3,2,secondary_point));
    T_ASSERT(sc2_unit_action_init_catalog_unit(ally,"Marine",4,1,ally_point));
    T_ASSERT(sc2_unit_action_init_catalog_unit(low,"Marine",5,2,control_point));
    vec2_t const midpoint_point=cliff_gated ? (vec2_t){30.5f,8.0f} : (vec2_t){33.5f,8.0f};
    T_ASSERT(sc2_unit_action_init_catalog_unit(midpoint,"Marine",6,2,midpoint_point));
    for (uint32_t i=2;i<=5;i++) sc2_edicts[i].unit.states|=1u<<SC2_UNIT_PAUSED;
    midpoint->unit.states|=1u<<SC2_UNIT_PAUSED;
    source->selected=1u<<1;
    if (source->unit.weapon_n) for (uint32_t i=1;i<source->unit.weapon_n;i++) source->unit.weapons[i].disabled=true;
    T_ASSERT(source->unit.weapon_n>0);
    if (!source->unit.weapon_n) goto lurker_cleanup;
    T_STREQ(source->unit.weapons[0].link,weapon);
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat(weapon,&combat) && combat.effect_count>0);
    T_ASSERT(SC2_WeaponCanTarget(source,primary,&combat));
    T_ASSERT(SC2_WeaponCanTarget(source,secondary,&combat));
    T_ASSERT(SC2_WeaponCanTarget(source,midpoint,&combat));
    float const primary_midpoint_distance=Vector2_distance(&primary->s.origin2,&midpoint->s.origin2);
    float const secondary_midpoint_distance=Vector2_distance(&secondary->s.origin2,&midpoint->s.origin2);
    T_ASSERT(primary_midpoint_distance>primary->unit.radius+midpoint->unit.radius);
    T_ASSERT(secondary_midpoint_distance>secondary->unit.radius+midpoint->unit.radius);
    vec2_t const sample_a=cliff_gated ? (vec2_t){30,8} : (vec2_t){33,8};
    vec2_t const sample_b=cliff_gated ? (vec2_t){31,8} : (vec2_t){34,8};
    T_ASSERT(Vector2_distance(&midpoint->s.origin2,&sample_a)<=0.625f);
    T_ASSERT(Vector2_distance(&midpoint->s.origin2,&sample_b)<=0.625f);
    int32_t primary_level=-1,control_level=-1;
    T_ASSERT(SC2_MapCliffLevelAtPoint(primary->s.origin2.x,primary->s.origin2.y,&primary_level));
    T_ASSERT(SC2_MapCliffLevelAtPoint(low->s.origin2.x,low->s.origin2.y,&control_level));
    T_EQ(primary_level,cliff_gated ? 1 : 0); T_EQ(control_level,0);
    if (cliff_gated) T_ASSERT(!SC2_WeaponCanTarget(source,low,&combat));
    else {
        T_ASSERT(SC2_WeaponCanTarget(source,low,&combat));
        float const control_range=Vector2_distance(&source->s.origin2,&low->s.origin2)-source->unit.radius-low->unit.radius;
        T_ASSERT(control_range>combat.weapon.range);
    }
    float const primary_before=primary->unit.vitals[0].value+primary->unit.vitals[2].value;
    float const secondary_before=secondary->unit.vitals[0].value+secondary->unit.vitals[2].value;
    float const midpoint_before=midpoint->unit.vitals[0].value+midpoint->unit.vitals[2].value;
    float const ally_before=ally->unit.vitals[0].value+ally->unit.vitals[2].value;
    float const low_before=low->unit.vitals[0].value+low->unit.vitals[2].value;
    uint32_t const primary_identity=primary->combat_identity;
    uint32_t const secondary_identity=secondary->combat_identity;
    uint32_t const midpoint_identity=midpoint->combat_identity;
    uint32_t const ally_identity=ally->combat_identity;
    uint32_t const low_identity=low->combat_identity;
    uint32_t const attack_started=sc2_test_time;
    if (cliff_gated) {
        T_ASSERT(!SC2_CommandTarget(&sc2_edicts[0],5));
        T_ASSERT(source->order.kind!=SC2_ORDER_ATTACK && source->order.kind!=SC2_ORDER_MOVE);
    } else {
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],5));
        T_EQ(source->order.kind,SC2_ORDER_ATTACK); T_EQ(source->order.target,5u);
        for (uint32_t elapsed=0;elapsed<500u;elapsed+=FRAMETIME) { sc2_test_time+=FRAMETIME; SC2_RunFrame(); }
        T_FEQ(low->unit.vitals[0].value+low->unit.vitals[2].value,low_before,0.001f);
        SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    }
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2)); SC2_RunFrame();
    uint32_t const first_attack_due=source->order.next_attack;
    uint32_t const attack_revision=source->order.revision;
    T_ASSERT((int32_t)(first_attack_due-sc2_test_time)>0);
    if ((int32_t)(first_attack_due-1u-sc2_test_time)>0) sc2_retail_effect_step(first_attack_due-1u);
    float const primary_damage=primary_before-primary->unit.vitals[0].value-primary->unit.vitals[2].value;
    float const secondary_damage=secondary_before-secondary->unit.vitals[0].value-secondary->unit.vitals[2].value;
    float const midpoint_damage=midpoint_before-midpoint->unit.vitals[0].value-midpoint->unit.vitals[2].value;
    float const ally_damage=ally_before-ally->unit.vitals[0].value-ally->unit.vitals[2].value;
    float const low_damage=low_before-low->unit.vitals[0].value-low->unit.vitals[2].value;
    T_EQ(source->order.kind,SC2_ORDER_ATTACK); T_EQ(source->order.target,2u);
    T_EQ(source->order.next_attack,first_attack_due); T_EQ(source->order.revision,attack_revision);
    bool const identities_match=primary->combat_identity==primary_identity &&
        secondary->combat_identity==secondary_identity && midpoint->combat_identity==midpoint_identity &&
        ally->combat_identity==ally_identity && low->combat_identity==low_identity;
    T_ASSERT(identities_match);
    T_FEQ(low_damage,0.0f,0.001f);
    SC2_CommandButton(&sc2_edicts[0],"stop,Stop"); SC2_RunFrame();
    float const expected_damage=!strcmp(profile,"liberty") ? 15.0f : 20.0f;
    T_FEQ(primary_damage,expected_damage,0.001f); T_FEQ(secondary_damage,expected_damage,0.001f);
    T_FEQ(midpoint_damage,expected_damage,0.001f); T_FEQ(ally_damage,0.0f,0.001f);
    uint32_t const area_hits=(secondary_damage>0.0f)+(midpoint_damage>0.0f);
    if (primary_damage==expected_damage && secondary_damage==expected_damage && identities_match &&
        midpoint_damage==expected_damage && ally_damage==0.0f && low_damage==0.0f) {
        char evidence[256];
        snprintf(evidence,sizeof(evidence),
            "accepted=1;damage=%.3f;target=Marine;area_hits=%u;secondary_damage=%.3f;midpoint_damage=%.3f;ally_damage=%.3f;low_damage=%.3f;first_attack_ms=%u;identities_match=%u;terrain_source=ZChar01_CLIF;high_level=%d;low_level=%d",
            primary_damage,area_hits,secondary_damage,midpoint_damage,ally_damage,low_damage,
            first_attack_due-attack_started,identities_match ? 1u : 0u,sample_high,sample_low);
        cstring_t outcome="area_damage";
        cstring_t expected=sc2_retail_acceptance_expected(profile,"Zerg",unit,"0",weapon);
        T_ASSERT(expected!=NULL); T_STREQ(expected,outcome);
        T_ASSERT(sc2_retail_acceptance_write(profile,"Zerg",unit,"0",weapon,outcome,evidence));
    }
lurker_cleanup:
    sc2_unit_action_end_frame_world(&saved);
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
    map->t3SyncCliffLevel=original;
    gi.MemFree(grid);
}

TEST(sc2_retail_combat_739, civilian_script_behavior_enables_three_molotov_profiles) {
    sc2UnitActionFrameSaved_t saved;
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
    sc2_unit_action_begin_frame_world(&saved,7);
    static cstring_t const types[]={"Civilian","CivilianFemale","ColonistFemale"};
    edict_t *civilians[3],*targets[3];
    bool blocked_before[3]={0};
    for (uint32_t i=0;i<3;i++) {
        civilians[i]=&sc2_edicts[i+1]; targets[i]=&sc2_edicts[i+4];
        T_ASSERT(sc2_unit_action_init_catalog_unit(civilians[i],types[i],i+1,1,(vec2_t){10,10+(float)i*4}));
        T_ASSERT(sc2_unit_action_init_catalog_unit(targets[i],"Ghost",i+4,2,(vec2_t){12,10+(float)i*4}));
        civilians[i]->unit.map_id=i+1; targets[i]->unit.map_id=i+4;
        civilians[i]->construction_complete=true; targets[i]->construction_complete=true;
        civilians[i]->selected=0; targets[i]->unit.states|=1u<<SC2_UNIT_PAUSED;
        targets[i]->s.origin.x=civilians[i]->s.origin.x+civilians[i]->unit.radius+targets[i]->unit.radius+0.05f;
        targets[i]->s.origin2=(vec2_t){targets[i]->s.origin.x,targets[i]->s.origin.y};
        T_ASSERT(!SC2_WeaponSlotEnabled(civilians[i],0));
    }
    for (uint32_t i=0;i<3;i++) {
        civilians[i]->selected=1u<<1;
        bool const accepted=SC2_CommandTarget(&sc2_edicts[0],targets[i]->s.number);
        blocked_before[i]=!accepted && civilians[i]->order.kind!=SC2_ORDER_ATTACK && civilians[i]->order.kind!=SC2_ORDER_MOVE;
        T_ASSERT(blocked_before[i]);
        civilians[i]->selected=0;
    }
    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate(); T_ASSERT(vm!=NULL); sc2_level.vm=vm;
    char script[]="native unit UnitFromId(int id); native void UnitBehaviorAdd(unit u,string link,unit caster,int count);"
        "void main(){unit a=UnitFromId(1);unit b=UnitFromId(2);unit c=UnitFromId(3);"
        "UnitBehaviorAdd(a,\"CivilianEnableWeapon\",a,1);UnitBehaviorAdd(b,\"CivilianEnableWeapon\",b,1);"
        "UnitBehaviorAdd(c,\"CivilianEnableWeapon\",c,1);} ";
    T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY)); jass_callbyname(vm,"main",false);
    T_ASSERT(!jass_rterror_pending(vm));
    for (uint32_t i=0;i<3;i++) {
        T_ASSERT(SC2_WeaponSlotEnabled(civilians[i],0));
        for (uint32_t j=0;j<3;j++) civilians[j]->selected=0;
        civilians[i]->selected=1u<<1;
        bool const accepted=SC2_CommandTarget(&sc2_edicts[0],targets[i]->s.number);
        T_ASSERT(accepted && civilians[i]->order.kind==SC2_ORDER_ATTACK);
        float const before=targets[i]->unit.vitals[0].value;
        for (uint32_t elapsed=0;accepted && elapsed<SC2_RETAIL_WEAPON_WAIT_MS && targets[i]->unit.vitals[0].value>=before;elapsed+=SC2_RETAIL_WEAPON_TICK_MS) {
            SC2_RunFrame(); sc2_test_time+=SC2_RETAIL_WEAPON_TICK_MS;
        }
        float const damage=before-targets[i]->unit.vitals[0].value;
        bool const source_died=!SC2_UnitAlive(&civilians[i]->unit);
        bool const hit=SC2_WeaponSlotEnabled(civilians[i],0) && accepted && damage>0 && !source_died;
        T_ASSERT(targets[i]->unit.vitals[0].value<before);
        T_ASSERT(!source_died);
        sc2_retail_gate_report_row("Terran",types[i],0,"ThrowMolotov","Galaxy-native",
            "UnitBehaviorAdd(CivilianEnableWeapon)",blocked_before[i],SC2_WeaponSlotEnabled(civilians[i],0),
            accepted,damage,source_died,hit?"activated_damage_observed":!accepted?"dispatch_rejected":"damage_not_observed");
    }
    sc2_level.vm=NULL; jass_close(vm); galaxy_reset();
    sc2_unit_action_end_frame_world(&saved);
    SC2_CombatReset(); SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
}

TEST(sc2_retail_combat_739, baneling_behavior_ability_commands_toggle_authored_weapons) {
    sc2UnitActionFrameSaved_t saved;
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_CombatReset();
    sc2_unit_action_begin_frame_world(&saved,4);
    T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[1],"Baneling",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[2],"Ghost",2,2,(vec2_t){12,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[3],"Zergling",3,1,(vec2_t){10,12}));
    edict_t *baneling=&sc2_edicts[1],*target=&sc2_edicts[2],*unrelated=&sc2_edicts[3];
    baneling->construction_complete=true; target->construction_complete=true; unrelated->construction_complete=true;
    target->s.origin.x=baneling->s.origin.x+baneling->unit.radius+target->unit.radius+0.05f;
    target->s.origin2=(vec2_t){target->s.origin.x,target->s.origin.y};
    baneling->selected=1u<<1;
    /* The alternate VolatileBurst slot is the real command path while Building is off. */
    bool const blocked_before=!SC2_WeaponSlotEnabled(baneling,1) && SC2_WeaponSlotEnabled(baneling,0);
    T_ASSERT(blocked_before);
    T_ASSERT(SC2_CommandEnabled(baneling,"VolatileBurstBuilding,On",NULL));
    SC2_CommandButton(&sc2_edicts[0],"VolatileBurstBuilding,On");
    T_ASSERT(SC2_WeaponSlotEnabled(baneling,1)); T_ASSERT(!SC2_WeaponSlotEnabled(baneling,0));
    T_ASSERT(SC2_CommandEnabled(baneling,"VolatileBurstBuilding,Off",NULL));
    SC2_CommandButton(&sc2_edicts[0],"VolatileBurstBuilding,Off");
    T_ASSERT(!SC2_WeaponSlotEnabled(baneling,1)); T_ASSERT(SC2_WeaponSlotEnabled(baneling,0));
    T_ASSERT(!SC2_CommandEnabled(unrelated,"VolatileBurstBuilding,On",NULL));
    bool const unrelated_slot_before=SC2_WeaponSlotEnabled(unrelated,0);
    baneling->selected=0; unrelated->selected=1u<<1;
    SC2_CommandButton(&sc2_edicts[0],"VolatileBurstBuilding,On");
    T_EQ(SC2_WeaponSlotEnabled(unrelated,0),unrelated_slot_before);
    unrelated->selected=0; baneling->selected=1u<<1;
    SC2_CommandButton(&sc2_edicts[0],"VolatileBurstBuilding,On");
    bool const accepted=SC2_CommandTarget(&sc2_edicts[0],target->s.number);
    T_ASSERT(accepted && baneling->order.kind==SC2_ORDER_ATTACK);
    SC2_RunFrame();
    bool const source_died=!SC2_UnitAlive(&baneling->unit);
    float const damage=target->unit.vitals[0].max_value-target->unit.vitals[0].value;
    bool const hit=SC2_WeaponSlotEnabled(baneling,1) && accepted && source_died && damage>0;
    T_ASSERT(source_died);
    T_ASSERT(damage>0);
    sc2_retail_gate_report_row("Zerg","Baneling",1,"VolatileBurstBuilding","CAbilBehavior",
        "VolatileBurstBuilding,On",blocked_before,SC2_WeaponSlotEnabled(baneling,1),accepted,
        damage,source_died,hit?"activated_damage_observed":!accepted?"dispatch_rejected":"damage_not_observed");
    sc2_unit_action_end_frame_world(&saved);
    SC2_CombatReset(); SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
}

TEST(sc2_retail_combat_739, authored_gate_matrix_has_ten_independent_positive_rows) {
    cstring_t path=getenv("SC2_RETAIL_GATE_REPORT_PATH");
    T_ASSERT(path && *path);
    if (!path || !*path) return;
    struct { cstring_t race,unit; uint32_t slot; cstring_t weapon; bool source_died; bool seen; } expected[]={
        {"Terran","Goliath",2,"GoliathAUpgraded",false,false},
        {"Terran","Goliath",3,"GoliathGUpgraded",false,false},
        {"Terran","SpartanCompany",2,"SpartanCompanyGUpgraded",false,false},
        {"Terran","SpartanCompany",3,"SpartanCompanyAUpgraded",false,false},
        {"Terran","Bunker",0,"ShrikeTurret",false,false},
        {"Terran","MissileTurret",1,"HailstormMissilePods",false,false},
        {"Terran","Civilian",0,"ThrowMolotov",false,false},
        {"Terran","CivilianFemale",0,"ThrowMolotov",false,false},
        {"Terran","ColonistFemale",0,"ThrowMolotov",false,false},
        {"Zerg","Baneling",1,"VolatileBurstBuilding",true,false},
    };
    FILE *in=fopen(path,"r"); T_ASSERT(in!=NULL); if (!in) return;
    char line[1024]; uint32_t rows=0;
    T_ASSERT(fgets(line,sizeof(line),in)!=NULL);
    while (fgets(line,sizeof(line),in)) {
        char *fields[12]={0}; uint32_t n=0;
        for (char *part=strtok(line,"\t\r\n");part && n<12;part=strtok(NULL,"\t\r\n")) fields[n++]=part;
        T_EQ(n,12u); if (n!=12) continue;
        uint32_t slot=(uint32_t)strtoul(fields[2],NULL,10);
        int match=-1;
        for (uint32_t i=0;i<sizeof(expected)/sizeof(expected[0]);i++)
            if (!strcmp(fields[0],expected[i].race) && !strcmp(fields[1],expected[i].unit) &&
                slot==expected[i].slot && !strcmp(fields[3],expected[i].weapon)) { match=(int)i; break; }
        T_ASSERT(match>=0); if (match<0) continue;
        T_ASSERT(!expected[match].seen); expected[match].seen=true; rows++;
        T_STREQ(fields[6],"yes"); T_STREQ(fields[7],"yes"); T_STREQ(fields[8],"yes");
        T_ASSERT(strtof(fields[9],NULL)>0.0f);
        T_STREQ(fields[10],expected[match].source_died?"yes":"no");
        T_STREQ(fields[11],"activated_damage_observed");
    }
    fclose(in);
    T_EQ(rows,10u);
    for (uint32_t i=0;i<sizeof(expected)/sizeof(expected[0]);i++) T_ASSERT(expected[i].seen);
}

/* Preserve the original strict-suite gate checks while reusing the same test bodies in #739. */
TEST(sc2_retail_weapons, upgrade_gate_activation_does_not_leak_between_fresh_probes) {
    sc2_retail_combat_739_upgrade_gate_activation_does_not_leak_between_fresh_probes_fn();
}
TEST(sc2_retail_weapons, civilian_script_behavior_enables_three_molotov_profiles) {
    sc2_retail_combat_739_civilian_script_behavior_enables_three_molotov_profiles_fn();
}
TEST(sc2_retail_weapons, baneling_behavior_ability_commands_toggle_authored_weapons) {
    sc2_retail_combat_739_baneling_behavior_ability_commands_toggle_authored_weapons_fn();
}
TEST(sc2_retail_weapons, authored_gate_matrix_has_ten_independent_positive_rows) {
    sc2_retail_combat_739_authored_gate_matrix_has_ten_independent_positive_rows_fn();
}
