#include "games/starcraft-2/game/g_sc2_local.h"
#include "games/starcraft-2/game/sc2_economy.h"
#include "games/starcraft-2/game/sc2_harvest.h"
#include "games/starcraft-2/common/sc2_tech_tree.h"

#include <math.h>
#include <float.h>
#include <string.h>

static uint32_t sc2_harvest_active[SC2_MAX_EDICTS];
static uint32_t sc2_harvest_active_n;

static void sc2_harvest_unschedule(edict_t *worker, bool clear) {
    sc2HarvestState_t *state=&worker->harvest;
    if (state->scheduled && state->active_slot<sc2_harvest_active_n &&
        sc2_harvest_active[state->active_slot]==worker->s.number) {
        uint32_t const last=sc2_harvest_active[--sc2_harvest_active_n];
        if (state->active_slot<sc2_harvest_active_n) {
            sc2_harvest_active[state->active_slot]=last;
            edict_t *moved=&globals.edicts[last];
            moved->harvest.active_slot=state->active_slot;
        }
    }
    state->scheduled=false;
    if (clear) {
        memset(state,0,sizeof(*state));
        state->resource_number=UINT32_MAX;
        state->depot_number=UINT32_MAX;
    }
}
static bool sc2_harvest_schedule(edict_t *worker) {
    if (worker->harvest.scheduled) return true;
    if (sc2_harvest_active_n>=SC2_MAX_EDICTS) return false;
    worker->harvest.scheduled=true;
    worker->harvest.active_slot=sc2_harvest_active_n;
    sc2_harvest_active[sc2_harvest_active_n++]=worker->s.number;
    return true;
}

static int sc2_harvest_resource_kind(cstring_t name) {
    static cstring_t const names[SC2_TECH_RESOURCE_COUNT]={"Minerals","Vespene","Terrazine","Custom"};
    if (!name) return -1;
    for (int i=0;i<SC2_TECH_RESOURCE_COUNT;i++) if (!strcmp(name,names[i])) return i;
    return -1;
}

static bool sc2_harvest_unit_data(edict_t const *unit, sc2TechUnitEconomy_t *data) {
    return unit && unit->inuse && unit->unit.initialized && SC2_MapUnitEconomy(unit->unit.type,data);
}

static bool sc2_harvest_resource_behavior(edict_t const *resource, uint8_t kind,
                                           sc2TechResourceBehavior_t *behavior) {
    sc2TechUnitEconomy_t data;
    if (!sc2_harvest_unit_data(resource,&data) || !(data.value_mask&SC2_TECH_VALUE_RESOURCE_TYPE) ||
        sc2_harvest_resource_kind(data.resource_type)!=kind ||
        !(data.value_mask&SC2_TECH_VALUE_RESOURCE_STATE) || strcmp(data.resource_state,"Harvestable")) return false;
    for (uint32_t i=0;i<resource->unit.behavior_n;i++) {
        sc2TechResourceBehavior_t candidate;
        if (!SC2_MapResourceBehavior(resource->unit.behaviors[i].link,&candidate) ||
            !(candidate.value_mask&SC2_TECH_RESOURCE_HARVEST_AMOUNT) || candidate.harvest_amount<=0.0f) continue;
        *behavior=candidate;
        return true;
    }
    return false;
}

bool SC2_HarvestInitResource(edict_t *resource) {
    sc2TechUnitEconomy_t data;
    if (!resource || !resource->inuse || !resource->unit.initialized || resource->unit.resources>0.0f ||
        !sc2_harvest_unit_data(resource,&data) || !(data.value_mask&SC2_TECH_VALUE_RESOURCE_TYPE)) return false;
    int const kind=sc2_harvest_resource_kind(data.resource_type);
    if (kind<0 || kind>=SC2_TECH_RESOURCE_COUNT) return false;
    for (uint32_t i=0;i<resource->unit.behavior_n;i++) {
        sc2TechResourceBehavior_t behavior;
        if (!SC2_MapResourceBehavior(resource->unit.behaviors[i].link,&behavior) ||
            !(behavior.value_mask&SC2_TECH_RESOURCE_CONTENTS) ||
            !isfinite(behavior.contents) || behavior.contents<=0.0f) continue;
        if (!SC2_UnitSetProperty(&resource->unit,22,behavior.contents)) return false;
        SC2_UpdateUnit(resource);
        return true;
    }
    return false;
}

static bool sc2_harvest_depot(edict_t const *unit, uint8_t kind) {
    sc2TechUnitEconomy_t data;
    return sc2_harvest_unit_data(unit,&data) &&
        (data.resource_dropoff_present_mask&(1u<<kind)) && (data.resource_dropoff_mask&(1u<<kind));
}

static edict_t *sc2_harvest_find_depot(edict_t const *worker, uint8_t kind) {
    edict_t *best=NULL;
    float best_distance=FLT_MAX;
    edict_t *edicts=globals.edicts;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *candidate=&edicts[i];
        if (candidate==worker || !candidate->inuse || !candidate->unit.initialized ||
            candidate->s.player!=worker->s.player || !SC2_UnitAlive(&candidate->unit) ||
            SC2_UnitHidden(&candidate->unit) || (candidate->unit.states&(1u<<SC2_UNIT_PAUSED)) ||
            SC2_ProductionIsBuilding(candidate) ||
            !sc2_harvest_depot(candidate,kind)) continue;
        float distance=Vector2_distance(&worker->s.origin2,&candidate->s.origin2);
        if (distance<best_distance) { best=candidate; best_distance=distance; }
    }
    return best;
}

static bool sc2_harvest_near(edict_t const *worker, edict_t const *target, float range) {
    float const distance=Vector2_distance(&worker->s.origin2,&target->s.origin2);
    return distance<=range+MAX(0.0f,worker->unit.radius)+MAX(0.0f,target->unit.radius);
}

static void sc2_harvest_move_to(edict_t *worker, edict_t const *target) {
    if (!worker->move.moving || Vector2_distance(&worker->move.target,&target->s.origin2)>0.25f)
        SC2_OrderMove(worker,&target->s.origin2);
}

static bool sc2_harvest_valid_worker(edict_t const *worker, cstring_t ability_id,
                                     sc2TechHarvestInfo_t *harvest) {
    if (!worker || !worker->inuse || !worker->unit.initialized || !SC2_UnitAlive(&worker->unit) ||
        SC2_UnitHidden(&worker->unit) || (worker->unit.states&(1u<<SC2_UNIT_PAUSED)) ||
        !ability_id || !SC2_MapHarvestInfo(ability_id,harvest)) return false;
    for (uint32_t i=0;i<worker->unit.abil_n;i++)
        if (!strcmp(worker->unit.abils[i].link,ability_id) && !worker->unit.abils[i].disabled && !worker->unit.abils[i].hidden)
            return true;
    return false;
}

bool SC2_HarvestStart(edict_t *worker, edict_t *resource, cstring_t ability_id) {
    sc2TechHarvestInfo_t harvest;
    sc2TechResourceBehavior_t behavior;
    sc2TechUnitEconomy_t resource_data;
    if (!sc2_harvest_valid_worker(worker,ability_id,&harvest) || !resource || !resource->inuse ||
        !resource->unit.initialized || !SC2_UnitAlive(&resource->unit) ||
        (resource->s.player!=0 && resource->s.player!=worker->s.player) ||
        !sc2_harvest_unit_data(resource,&resource_data) ||
        !(resource_data.value_mask&SC2_TECH_VALUE_RESOURCE_TYPE)) return false;
    int kind=sc2_harvest_resource_kind(resource_data.resource_type);
    if (kind<SC2_TECH_RESOURCE_MINERALS || kind>SC2_TECH_RESOURCE_VESPENE ||
        ((harvest.resource_allowed_present_mask&(1u<<kind)) && !harvest.resource_allowed[kind]) ||
        !sc2_harvest_resource_behavior(resource,(uint8_t)kind,&behavior) || resource->unit.resources<=0.0f) return false;
    edict_t *depot=sc2_harvest_find_depot(worker,(uint8_t)kind);
    if (!depot) return false;
    float amount=behavior.harvest_amount;
    if (harvest.resource_amount_request_present_mask&(1u<<kind))
        amount=harvest.resource_amount_request[kind];
    if (harvest.resource_amount_multiplier_present_mask&(1u<<kind))
        amount*=harvest.resource_amount_multiplier[kind];
    float period=behavior.harvest_time;
    if (harvest.resource_time_multiplier_present_mask&(1u<<kind))
        period*=harvest.resource_time_multiplier[kind];
    if (!isfinite(amount) || !isfinite(period) || amount<=0.0f || period<=0.0f) return false;
    float const carried=worker->harvest.carried;
    SC2_HarvestCancel(worker);
    worker->harvest=(sc2HarvestState_t){
        .resource_number=resource->s.number,.depot_number=depot->s.number,
        .resource_kind=(uint8_t)kind,.phase=carried>0.0f ? SC2_HARVEST_TO_DROPOFF : SC2_HARVEST_TO_RESOURCE,
        .carried=carried,
        .harvest_amount=amount,.harvest_period=period,
        .range=(harvest.value_mask&SC2_TECH_HARVEST_RANGE) ? harvest.range : 0.0f
    };
    worker->harvest.remove_when_empty=(behavior.value_mask&SC2_TECH_RESOURCE_REMOVE_WHEN_EMPTY) && behavior.remove_when_empty;
    if (!sc2_harvest_schedule(worker)) { SC2_HarvestCancel(worker); return false; }
    if (carried>0.0f) sc2_harvest_move_to(worker,depot);
    else sc2_harvest_move_to(worker,resource);
    return true;
}

bool SC2_HarvestSmart(edict_t *worker, edict_t *target) {
    if(!worker || !worker->unit.initialized || !target) return false;
    for(uint32_t i=0;i<worker->unit.abil_n;i++) {
        sc2UnitAbil_t const *ability=&worker->unit.abils[i];
        sc2TechHarvestInfo_t harvest;
        if(ability->disabled || ability->hidden ||
           !SC2_MapHarvestInfo(ability->link,&harvest)) continue;
        if(SC2_HarvestStart(worker,target,ability->link)) return true;
    }
    return false;
}

bool SC2_HarvestPoint(edict_t *worker,cstring_t ability_id,vec2_t const *point) {
    sc2TechHarvestInfo_t harvest;
    if(!worker || !point || !sc2_harvest_valid_worker(worker,ability_id,&harvest) ||
       !(harvest.value_mask&SC2_TECH_HARVEST_ACQUIRE_RADIUS) ||
       !isfinite(harvest.acquire_radius) || harvest.acquire_radius<0.0f) return false;
    edict_t *best=NULL;
    float best_distance=FLT_MAX;
    for(uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *candidate=&globals.edicts[i];
        sc2TechUnitEconomy_t data;
        if(candidate==worker || !candidate->inuse || !candidate->unit.initialized ||
           !SC2_UnitAlive(&candidate->unit) || SC2_UnitHidden(&candidate->unit) ||
           (candidate->s.player!=0 && candidate->s.player!=worker->s.player) ||
           !sc2_harvest_unit_data(candidate,&data) || !(data.value_mask&SC2_TECH_VALUE_RESOURCE_TYPE)) continue;
        int kind=sc2_harvest_resource_kind(data.resource_type);
        if(kind<SC2_TECH_RESOURCE_MINERALS || kind>SC2_TECH_RESOURCE_VESPENE ||
           ((harvest.resource_allowed_present_mask&(1u<<kind)) && !harvest.resource_allowed[kind]) ||
           candidate->unit.resources<=0.0f) continue;
        sc2TechResourceBehavior_t behavior;
        if(!sc2_harvest_resource_behavior(candidate,(uint8_t)kind,&behavior) ||
           !sc2_harvest_find_depot(worker,(uint8_t)kind)) continue;
        float const distance=Vector2_distance(point,&candidate->s.origin2);
        if(distance>harvest.acquire_radius || distance>=best_distance) continue;
        best=candidate; best_distance=distance;
    }
    return best && SC2_HarvestStart(worker,best,ability_id);
}

void SC2_HarvestCancel(edict_t *worker) {
    if (!worker) return;
    if (worker->harvest.carried>0.0f) {
        sc2_harvest_unschedule(worker,false);
        worker->harvest.resource_number=UINT32_MAX;
        worker->harvest.phase=SC2_HARVEST_CARRYING;
    } else sc2_harvest_unschedule(worker,true);
}

bool SC2_HarvestReturn(edict_t *worker) {
    if (!worker || !worker->inuse || worker->harvest.carried<=0.0f ||
        !sc2_harvest_find_depot(worker,worker->harvest.resource_kind)) return false;
    worker->harvest.phase=SC2_HARVEST_TO_DROPOFF;
    worker->harvest.depot_number=UINT32_MAX;
    if (!sc2_harvest_schedule(worker)) return false;
    return true;
}

static edict_t *sc2_harvest_edict(uint32_t number) {
    return number<globals.num_edicts && globals.edicts[number].inuse ? &globals.edicts[number] : NULL;
}

static void sc2_harvest_tick_worker(edict_t *worker, uint32_t now) {
    sc2HarvestState_t *state=&worker->harvest;
    edict_t *resource=sc2_harvest_edict(state->resource_number);
    if (!SC2_UnitAlive(&worker->unit)) { SC2_HarvestEntityRemoved(worker); return; }
    if (SC2_UnitHidden(&worker->unit) || (worker->unit.states&(1u<<SC2_UNIT_PAUSED))) return;
    if (!resource || !SC2_UnitAlive(&resource->unit)) {
        if (state->carried<=0.0f) { SC2_HarvestCancel(worker); return; }
        state->resource_number=UINT32_MAX;
        state->phase=SC2_HARVEST_TO_DROPOFF;
    }
    if (state->phase==SC2_HARVEST_TO_RESOURCE) {
        if (!resource || resource->unit.resources<=0.0f) {
            if (state->carried<=0.0f) { SC2_HarvestCancel(worker); return; }
            state->phase=SC2_HARVEST_TO_DROPOFF;
        } else if (!sc2_harvest_near(worker,resource,state->range)) {
            sc2_harvest_move_to(worker,resource);
            return;
        } else {
            if (worker->move.moving) SC2_StopUnit(worker);
            state->phase=SC2_HARVEST_GATHERING;
            state->next_time=now+(uint32_t)(state->harvest_period*1000.0f);
            return;
        }
    }
    if (state->phase==SC2_HARVEST_GATHERING) {
        if (!resource || resource->unit.resources<=0.0f) {
            if (state->carried>0.0f) state->phase=SC2_HARVEST_TO_DROPOFF;
            else { SC2_HarvestCancel(worker); return; }
        } else if ((int32_t)(now-state->next_time)<0) return;
        else {
            float amount=MIN(state->harvest_amount,resource->unit.resources);
            if (!SC2_UnitSetProperty(&resource->unit,22,resource->unit.resources-amount)) { SC2_HarvestCancel(worker); return; }
            SC2_UpdateUnit(resource);
            state->carried+=amount;
            state->phase=SC2_HARVEST_TO_DROPOFF;
            if (resource->unit.resources<=0.0f && state->remove_when_empty && sc2_galaxy_unit_remove)
                sc2_galaxy_unit_remove(resource);
        }
    }
    if (state->phase==SC2_HARVEST_TO_DROPOFF) {
        edict_t *depot=sc2_harvest_edict(state->depot_number);
        if (!depot || depot->s.player!=worker->s.player || !SC2_UnitAlive(&depot->unit) ||
            SC2_UnitHidden(&depot->unit) || (depot->unit.states&(1u<<SC2_UNIT_PAUSED)) ||
            SC2_ProductionIsBuilding(depot) ||
            !sc2_harvest_depot(depot,state->resource_kind)) depot=sc2_harvest_find_depot(worker,state->resource_kind);
        if (!depot) return;
        state->depot_number=depot->s.number;
        if (!sc2_harvest_near(worker,depot,state->range)) { sc2_harvest_move_to(worker,depot); return; }
        if (worker->move.moving) SC2_StopUnit(worker);
        float minerals=state->resource_kind==SC2_TECH_RESOURCE_MINERALS ? state->carried : 0.0f;
        float vespene=state->resource_kind==SC2_TECH_RESOURCE_VESPENE ? state->carried : 0.0f;
        if (!SC2_EconomyCredit(worker->s.player,minerals,vespene)) return;
        state->carried=0.0f;
        if (resource && resource->inuse && resource->unit.resources>0.0f) {
            state->phase=SC2_HARVEST_RETURNING;
            state->next_time=now;
        } else SC2_HarvestCancel(worker);
    }
    if (state->phase==SC2_HARVEST_RETURNING && (int32_t)(now-state->next_time)>=0) {
        resource=sc2_harvest_edict(state->resource_number);
        if (!resource || !SC2_UnitAlive(&resource->unit) || resource->unit.resources<=0.0f) { SC2_HarvestCancel(worker); return; }
        state->phase=SC2_HARVEST_TO_RESOURCE;
        sc2_harvest_move_to(worker,resource);
    }
}

void SC2_HarvestTick(void) {
    if (!gi.GetTime || !globals.edicts) return;
    uint32_t const now=gi.GetTime();
    for (uint32_t i=0;i<sc2_harvest_active_n;) {
        uint32_t const number=sc2_harvest_active[i];
        if (number>=globals.num_edicts || !globals.edicts[number].inuse) {
            uint32_t const last=sc2_harvest_active[--sc2_harvest_active_n];
            if (i<sc2_harvest_active_n) {
                sc2_harvest_active[i]=last;
                globals.edicts[last].harvest.active_slot=i;
            }
            continue;
        }
        sc2_harvest_tick_worker(&globals.edicts[number],now);
        if (i<sc2_harvest_active_n && sc2_harvest_active[i]==number) i++;
    }
}

void SC2_HarvestReset(void) {
    if (globals.edicts) for (uint32_t i=0;i<globals.num_edicts;i++) {
        memset(&globals.edicts[i].harvest,0,sizeof(globals.edicts[i].harvest));
        globals.edicts[i].harvest.resource_number=UINT32_MAX;
        globals.edicts[i].harvest.depot_number=UINT32_MAX;
    }
    sc2_harvest_active_n=0;
}
void SC2_HarvestEntityRemoved(edict_t *unit) {
    if (!unit) return;
    if (!globals.edicts) { sc2_harvest_unschedule(unit,true); return; }
    uint32_t const number=unit->s.number;
    for (uint32_t i=0;i<sc2_harvest_active_n;) {
        edict_t *worker=&globals.edicts[sc2_harvest_active[i]];
        if (!worker->inuse) { SC2_HarvestCancel(worker); continue; }
        if (worker==unit) { sc2_harvest_unschedule(worker,true); continue; }
        if (worker->harvest.resource_number==number) {
            if (worker->harvest.carried>0.0f) { worker->harvest.resource_number=UINT32_MAX; worker->harvest.phase=SC2_HARVEST_TO_DROPOFF; }
            else SC2_HarvestCancel(worker);
        }
        if (worker->harvest.depot_number==number) worker->harvest.depot_number=UINT32_MAX;
        if (i<sc2_harvest_active_n && worker==&globals.edicts[sc2_harvest_active[i]]) i++;
    }
    sc2_harvest_unschedule(unit,true);
}
void SC2_HarvestEntityTransformed(edict_t *unit) { SC2_HarvestEntityRemoved(unit); }
void SC2_HarvestUnitDied(edict_t *unit) { SC2_HarvestEntityRemoved(unit); }
