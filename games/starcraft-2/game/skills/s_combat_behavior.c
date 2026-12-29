/* Active behavior scheduling and effect ownership stay in the SC2 game module. */
#include "s_combat_behavior.h"

#define SC2_BEHAVIOR_SCHEDULERS 512
typedef struct { uint32_t source,identity,next,started,last_tick; bool active,effects_enabled; char behavior[64]; } sc2BehaviorScheduler_t;
static sc2BehaviorScheduler_t sc2_behavior_schedulers[SC2_BEHAVIOR_SCHEDULERS];
static char sc2_unresolved_behavior_graphs[32][128];
static uint32_t sc2_unresolved_behavior_graph_count;
static bool sc2_behavior_should_report(cstring_t behavior,cstring_t effect) {
    char key[128]; snprintf(key,sizeof(key),"%s:%s",behavior,effect);
    for (uint32_t i=0;i<MIN(sc2_unresolved_behavior_graph_count,32u);i++)
        if (!strcmp(sc2_unresolved_behavior_graphs[i],key)) return false;
    if (sc2_unresolved_behavior_graph_count<32u)
        snprintf(sc2_unresolved_behavior_graphs[sc2_unresolved_behavior_graph_count++],128,"%s",key);
    return true;
}

void SC2_CombatBehaviorRunEffect(edict_t *unit,sc2UnitBehaviorRuntime_t const *runtime,
                                 cstring_t effect_id,uint32_t due) {
    if (!unit || !runtime || !effect_id || !*effect_id) return;
    sc2WeaponCombatView_t view={0};
    int32_t context_slot=-1;
    bool saw_context=false;
    for (uint32_t slot=0;slot<unit->unit.weapon_n;slot++) {
        if (!SC2_WeaponSlotEnabled(unit,slot)) continue;
        cstring_t weapon_id=unit->unit.weapons[slot].link;
        sc2WeaponPresentation_t fields={0};
        if (!SC2_MapWeaponFields(weapon_id,&fields)) continue;
        sc2WeaponCombatView_t candidate={0};
        if (!SC2_MapCombatEffectGraphForWeapon(effect_id,weapon_id,&candidate) || !candidate.weapon_context_used) continue;
        saw_context=true;
        bool display_effect_match=false;
        if (fields.display_effect[0]) for (uint32_t i=0;i<candidate.effect_count;i++)
            if (!strcmp(candidate.effects[i].id,fields.display_effect)) { display_effect_match=true; break; }
        if (!display_effect_match) continue;
        if (context_slot>=0) {
            if (!sc2_behavior_should_report(runtime->link,effect_id)) return;
            fprintf(stderr,"SC2 combat: behavior %s effect '%s' has ambiguous display-effect weapon context\n",
                runtime->link,effect_id); return;
        }
        context_slot=(int32_t)slot; view=candidate;
    }
    if (context_slot<0) {
        if (saw_context) {
            if (!sc2_behavior_should_report(runtime->link,effect_id)) return;
            fprintf(stderr,"SC2 combat: behavior %s effect '%s' has no owning weapon DisplayEffect context\n",
                runtime->link,effect_id); return;
        }
        sc2CombatEffect_t const *effects=NULL; uint32_t count=0;
        if (!SC2_MapCombatEffectGraph(effect_id,&effects,&count)) {
            if (!sc2_behavior_should_report(runtime->link,effect_id)) return;
            fprintf(stderr,"SC2 combat: behavior %s effect '%s' did not resolve\n",runtime->link,effect_id); return;
        }
        view.effects=effects; view.effect_count=count;
    }
    (void)SC2_CombatRunEffect(unit,unit,unit,&view,effect_id,due);
}
static bool sc2_behavior_has_remove_validator(sc2UnitBehaviorRuntime_t const *runtime) {
    for (uint32_t i=0;i<runtime->validator_count;i++)
        if (runtime->validator_phase[i]==SC2_BEHAVIOR_VALIDATOR_REMOVE) return true;
    return false;
}
static bool sc2_behavior_drain_energy(edict_t *unit,sc2UnitBehaviorRuntime_t const *runtime,
                                      sc2BehaviorScheduler_t *scheduler,uint32_t now) {
    uint32_t elapsed=now-scheduler->last_tick;
    scheduler->last_tick=now;
    if (!runtime->energy_rate_present || !elapsed || (unit->unit.states&(1u<<SC2_UNIT_PAUSED))) return true;
    float const before=SC2_UnitProperty(&unit->unit,4);
    float const after=MAX(0.0f,MIN(unit->unit.vitals[1].max_value,before+runtime->energy_rate*((float)elapsed/1000.0f)));
    if (fabsf(after-before)<=0.00001f) return true;
    if (!SC2_UnitSetProperty(&unit->unit,4,after)) return false;
    SC2_UnitChanged(unit);
    return true;
}
static void sc2_behavior_remove_all(edict_t *unit,cstring_t link) {
    int32_t count=0;
    for (uint32_t i=0;i<unit->unit.behavior_n;i++)
        if (!strcmp(unit->unit.behaviors[i].link,link)) count=unit->unit.behaviors[i].count;
    while (count-->0) SC2_CombatBehaviorRemoveUnit(unit,link);
}
void SC2_CombatBehaviorTick(void) {
    uint32_t now=gi.GetTime();
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *unit=&globals.edicts[i];
        if (!unit->inuse || !unit->unit.initialized || !SC2_UnitAlive(&unit->unit)) continue;
        for (uint32_t j=0;j<unit->unit.behavior_n;j++) {
            sc2UnitBehavior_t const *active=&unit->unit.behaviors[j];
            if (active->count<=0) continue;
            char active_link[SC2_LINK_LEN]; snprintf(active_link,sizeof(active_link),"%s",active->link);
            sc2UnitBehaviorRuntime_t const *runtime=SC2_MapBehaviorRuntime(active_link);
            if (!runtime || (!runtime->periodic_effect[0] && !runtime->initial_effect[0] &&
                !runtime->final_effect[0] && !runtime->expire_effect[0] && runtime->duration<=0.0f &&
                !runtime->energy_rate_present && !sc2_behavior_has_remove_validator(runtime))) continue;
            bool behavior_valid=SC2_CombatBehaviorRuntimeValid(unit,runtime);
            uint32_t index=SC2_BEHAVIOR_SCHEDULERS;
            for (uint32_t k=0;k<SC2_BEHAVIOR_SCHEDULERS;k++)
                if (sc2_behavior_schedulers[k].active && sc2_behavior_schedulers[k].source==i &&
                    sc2_behavior_schedulers[k].identity==unit->combat_identity && !strcmp(sc2_behavior_schedulers[k].behavior,active_link)) { index=k; break; }
            if (index==SC2_BEHAVIOR_SCHEDULERS) {
                if (!SC2_CombatBehaviorRuntimeCanApply(unit,runtime)) continue;
                for (uint32_t k=0;k<SC2_BEHAVIOR_SCHEDULERS;k++) if (!sc2_behavior_schedulers[k].active) { index=k; break; }
                if (index==SC2_BEHAVIOR_SCHEDULERS) { fprintf(stderr,"SC2 combat: behavior scheduler capacity %u exhausted\n",SC2_BEHAVIOR_SCHEDULERS); return; }
                uint32_t elapsed=runtime->duration>0.0f && active->duration>=0.0f ?
                    (uint32_t)(MAX(0.0f,runtime->duration-active->duration)*1000.0f) : 0u;
                uint32_t started=now-elapsed;
                sc2_behavior_schedulers[index]=(sc2BehaviorScheduler_t){
                    .source=i,.identity=unit->combat_identity,
                    .next=runtime->period>0.0f ? started+(uint32_t)(runtime->period*1000.0f) : UINT32_MAX,
                    .started=started,.last_tick=now,.active=true,.effects_enabled=behavior_valid};
                snprintf(sc2_behavior_schedulers[index].behavior,sizeof(sc2_behavior_schedulers[index].behavior),"%s",active_link);
                SC2_CombatBehaviorRunEffect(unit,runtime,runtime->initial_effect,started);
            }
            sc2BehaviorScheduler_t *scheduler=&sc2_behavior_schedulers[index];
            if (scheduler->effects_enabled!=behavior_valid) {
                scheduler->effects_enabled=behavior_valid;
                if (behavior_valid && runtime->period>0.0f)
                    scheduler->next=now+(uint32_t)(runtime->period*1000.0f);
            }
            if (!sc2_behavior_drain_energy(unit,runtime,scheduler,now)) {
                fprintf(stderr,"SC2 combat: behavior %s failed to update Energy\n",runtime->link);
                continue;
            }
            if (!SC2_CombatBehaviorRuntimeCanRemove(unit,runtime)) {
                scheduler->active=false;
                sc2_behavior_remove_all(unit,active_link);
                break;
            }
            uint32_t catchup=0;
            while (runtime->periodic_effect[0] && runtime->period>0.0f &&
                   (int32_t)(now-sc2_behavior_schedulers[index].next)>=0 && catchup++<64) {
                uint32_t due=sc2_behavior_schedulers[index].next;
                if (behavior_valid) SC2_CombatBehaviorRunEffect(unit,runtime,runtime->periodic_effect,due);
                sc2_behavior_schedulers[index].next+=(uint32_t)(runtime->period*1000.0f);
            }
            if (catchup>=64 && (int32_t)(now-sc2_behavior_schedulers[index].next)>=0)
                fprintf(stderr,"SC2 combat: behavior %s periodic catch-up capped at 64\n",runtime->link);
        }
    }
    for (uint32_t i=0;i<SC2_BEHAVIOR_SCHEDULERS;i++) {
        sc2BehaviorScheduler_t *state=&sc2_behavior_schedulers[i];
        if (!state->active) continue;
        bool present=state->source<globals.num_edicts;
        edict_t *unit=present ? &globals.edicts[state->source] : NULL;
        present=present && unit->inuse && unit->combat_identity==state->identity;
        sc2UnitBehaviorRuntime_t const *runtime=present ? SC2_MapBehaviorRuntime(state->behavior) : NULL;
        bool has_behavior=false;
        if (present) for (uint32_t j=0;j<unit->unit.behavior_n;j++)
            if (unit->unit.behaviors[j].count>0 && !strcmp(unit->unit.behaviors[j].link,state->behavior)) { has_behavior=true; break; }
        if (has_behavior) continue;
        if (runtime && SC2_UnitAlive(&unit->unit)) {
            cstring_t final=(runtime->duration>0.0f && (int32_t)(now-state->started)>=(int32_t)(runtime->duration*1000.0f)) ? runtime->expire_effect : runtime->final_effect;
            SC2_CombatBehaviorRunEffect(unit,runtime,final,now);
        }
        state->active=false;
    }
}
void SC2_CombatBehaviorReset(void) {
    memset(sc2_behavior_schedulers,0,sizeof(sc2_behavior_schedulers));
    memset(sc2_unresolved_behavior_graphs,0,sizeof(sc2_unresolved_behavior_graphs));
    sc2_unresolved_behavior_graph_count=0;
}
