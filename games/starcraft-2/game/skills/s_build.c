#include "games/starcraft-2/game/g_sc2_local.h"

#include <math.h>
#include <string.h>

static sc2TechOutput_t const *sc2_build_output(sc2TechAction_t const *action) {
    if (!action || action->output_count != 1) return NULL;
    sc2TechOutput_t const *output = SC2_MapTechActionOutput(action, 0);
    return output && output->unit_id[0] ? output : NULL;
}

static bool sc2_build_target(edict_t const *producer, uint32_t target_number,
                             vec2_t *position, edict_t **target) {
    *target = NULL;
    if (target_number == UINT32_MAX) return true;
    if (!target_number) return false;
    if (target_number >= globals.num_edicts) return false;
    edict_t *unit = &globals.edicts[target_number];
    if (unit == producer || !unit->inuse || !unit->unit.initialized ||
        !SC2_UnitAlive(&unit->unit) || SC2_UnitHidden(&unit->unit)) return false;
    *position = unit->s.origin2;
    *target = unit;
    return true;
}

bool SC2_BuildValidate(edict_t *producer, sc2TechAction_t const *action,
                       vec2_t const *point, uint32_t target_number) {
    sc2MapObject_t object;
    sc2TechUnitEconomy_t output_economy;
    vec2_t position;
    edict_t *target;
    sc2TechOutput_t const *output = sc2_build_output(action);
    uint64_t const target_flags=output ? SC2_MapUnitTargetFlags(output->unit_id) : 0;
    bool const is_structure=output &&
        ((target_flags&(1ull<<SC2_TARGET_STRUCTURE)) ||
         (SC2_MapResolveUnit(output->unit_id,&object) && (object.unit_flags&SC2_UNIT_FLAG_STRUCTURE)));
    if (!producer || !producer->inuse || !producer->unit.initialized || !output ||
        !SC2_MapResolveUnit(output->unit_id, &object) || !is_structure || !object.model[0]) {
        fprintf(stderr,"SC2 Build: incomplete structure metadata for action %s\n",
                action ? action->ability_id : "(null)");
        return false;
    }
    if (!SC2_MapUnitEconomy(output->unit_id,&output_economy)) {
        fprintf(stderr,"SC2 Build: missing CUnit metadata for %s\n",output->unit_id);
        return false;
    }
    bool const requires_target=output_economy.built_on_present && output_economy.built_on_count>0;
    if (target_number != UINT32_MAX) {
        position = point ? *point : producer->s.origin2;
        if (!sc2_build_target(producer, target_number, &position, &target)) {
            fprintf(stderr,"SC2 Build: invalid target %u for %s\n",target_number,output->unit_id);
            return false;
        }
        bool built_on_match=false;
        for (uint32_t i=0;i<output_economy.built_on_count && i<SC2_TECH_BUILT_ON_MAX;i++)
            if (!strcmp(target->unit.type,output_economy.built_on[i])) built_on_match=true;
        if (!requires_target || !built_on_match) {
            fprintf(stderr,"SC2 Build: %s cannot be placed on target %s\n",output->unit_id,target->unit.type);
            return false;
        }
    } else {
        if (requires_target) {
            fprintf(stderr,"SC2 Build: %s requires an authored BuiltOn target\n",output->unit_id);
            return false;
        }
        if (!point) {
            fprintf(stderr,"SC2 Build: %s requires a placement point\n",output->unit_id);
            return false;
        }
        position = *point;
        target = NULL;
    }
    if (!isfinite(position.x) || !isfinite(position.y)) return false;
    box2_t const bounds = SC2_MapBounds();
    float const radius = object.footprint_radius > 0.0f ? object.footprint_radius :
        object.radius > 0.0f ? object.radius : 0.5f;
    if (position.x - radius < bounds.min.x || position.y - radius < bounds.min.y ||
        position.x + radius > bounds.max.x || position.y + radius > bounds.max.y) {
        fprintf(stderr,"SC2 Build: %s placement (%.2f,%.2f) is outside map bounds\n",output->unit_id,position.x,position.y);
        return false;
    }
    for (uint32_t i = globals.max_clients; i < globals.num_edicts; i++) {
        edict_t const *other = &globals.edicts[i];
        if (other == producer || other == target || !other->inuse || !other->unit.initialized ||
            !SC2_UnitAlive(&other->unit) || SC2_UnitHidden(&other->unit)) continue;
        float const other_radius = other->collision > 0.0f ? other->collision : other->unit.radius;
        if (Vector2_distance(&position, &other->s.origin2) < radius + MAX(0.0f, other_radius)) {
            fprintf(stderr,"SC2 Build: %s placement (%.2f,%.2f) overlaps unit %s (%u)\n",
                    output->unit_id,position.x,position.y,other->unit.type,other->s.number);
            return false;
        }
    }
    return true;
}

bool SC2_BuildStart(edict_t *producer, sc2ProductionItem_t *item) {
    sc2TechOutput_t const *output = sc2_build_output(item ? item->action : NULL);
    if (!producer || !item || !item->action || !output || !item->has_point ||
        !SC2_BuildValidate(producer, item->action, &item->point, item->target_number)) return false;
    vec2_t position = item->point;
    edict_t *geyser = NULL;
    if (item->target_number != UINT32_MAX &&
        !sc2_build_target(producer, item->target_number, &position, &geyser)) return false;
    sc2MapObject_t building_object;
    if (!SC2_MapResolveUnit(output->unit_id, &building_object)) return false;
    float const reach = MAX(0.0f, producer->unit.radius) +
        MAX(0.0f, building_object.footprint_radius) + 1.0f;
    if (Vector2_distance(&producer->s.origin2, &position) > reach) {
        if (!item->travel_started) {
            producer->order.kind = SC2_ORDER_MOVE;
            SC2_OrderMove(producer, &position);
            if (!producer->move.moving) return false;
            item->travel_started = true;
            item->travel_started_at = gi.GetTime();
        } else {
            if (!producer->move.moving) return false;
            float const speed=producer->unit.speed;
            float const distance=Vector2_distance(&producer->s.origin2,&position);
            uint32_t const budget=speed>0.0f ? (uint32_t)(distance/speed*1000.0f)+5000u : 30000u;
            if ((uint32_t)(gi.GetTime()-item->travel_started_at)>MAX(budget,5000u)) return false;
        }
        return true;
    }
    edict_t *building = SC2_ProductionCreateUnit(output->unit_id, (int)item->owner,
        position.x, position.y, producer->s.angle, item->reserved_supply, false);
    if (!building) return false;
    item->reserved_supply = 0.0f;
    building->construction_complete = false;
    building->economy_supply_provider_active = false;
    building->attached_to = geyser ? geyser->s.number : 0;
    item->result_number = building->s.number;
    item->source_number = producer->s.number;
    if (item->action->peon_hide) {
        producer->unit.states |= 1ull << SC2_UNIT_HIDDEN;
        SC2_UnitChanged(producer);
    }
    return true;
}

bool SC2_BuildComplete(edict_t *producer, sc2ProductionItem_t *item) {
    if (!item || item->result_number >= globals.num_edicts) return false;
    edict_t *building = &globals.edicts[item->result_number];
    if (!building->inuse || !building->unit.initialized || building->s.player != item->owner ||
        building->construction_complete) return false;
    edict_t *geyser = building->attached_to < globals.num_edicts ?
        &globals.edicts[building->attached_to] : NULL;
    if (geyser && geyser->inuse && geyser->unit.initialized && geyser->s.player == 0) {
        building->unit.resources = geyser->unit.resources;
        SC2_UnitRemove(geyser);
    }
    if (building->unit.supplies_made > 0.0f) {
        if (!SC2_EconomyCompleteUnit(building)) return false;
        building->economy_supply_provider_active = true;
    }
    building->construction_complete = true;
    building->attached_to = 0;
    edict_t *worker = item->source_number < globals.num_edicts ?
        &globals.edicts[item->source_number] : NULL;
    if (worker && worker->inuse && item->action->peon_hide) {
        worker->unit.states &= ~(1ull << SC2_UNIT_HIDDEN);
        SC2_UnitChanged(worker);
    }
    if (worker && worker->inuse && item->action->peon_kill_finish) SC2_UnitRemove(worker);
    return true;
}

void SC2_BuildCancel(edict_t *producer, sc2ProductionItem_t *item, bool refund) {
    (void)refund;
    if (item && item->result_number < globals.num_edicts) {
        edict_t *building = &globals.edicts[item->result_number];
        if (building->inuse && building->unit.initialized && !building->construction_complete)
            SC2_UnitRemove(building);
    }
    uint32_t const source = item ? item->source_number : globals.num_edicts;
    edict_t *worker = source < globals.num_edicts ? &globals.edicts[source] : producer;
    if (worker && worker->inuse && item && item->action && item->action->peon_hide) {
        worker->unit.states &= ~(1ull << SC2_UNIT_HIDDEN);
        SC2_UnitChanged(worker);
    }
}
