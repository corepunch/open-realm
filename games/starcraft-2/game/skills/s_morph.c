#include "games/starcraft-2/game/g_sc2_local.h"

static cstring_t sc2_morph_final_output(sc2ProductionItem_t const *item) {
    if (!item || !item->action) return NULL;
    sc2TechAction_t const *action = item->action;
    if (action->output_count == 1) {
        sc2TechOutput_t const *output = SC2_MapTechActionOutput(action, 0);
        if (output && output->unit_id[0]) return output->unit_id;
    }
    return NULL;
}
static cstring_t sc2_morph_intermediate(sc2ProductionItem_t const *item) {
    if (!item || !item->action || !(item->action->value_mask&SC2_TECH_VALUE_MORPH_UNIT) ||
        !item->action->morph_unit_id[0]) return NULL;
    return item->action->morph_unit_id;
}

bool SC2_MorphStart(edict_t *producer, sc2ProductionItem_t *item) {
    cstring_t const output=sc2_morph_final_output(item);
    cstring_t const intermediate=sc2_morph_intermediate(item);
    if (!producer || !producer->inuse || !producer->unit.initialized ||
        !producer->construction_complete || !SC2_UnitAlive(&producer->unit) || !output) return false;
    if (intermediate && strcmp(intermediate,producer->unit.type) &&
        !SC2_ProductionTransformUnit(producer,intermediate)) return false;
    item->result_number=producer->s.number;
    return true;
}

bool SC2_MorphComplete(edict_t *producer, sc2ProductionItem_t *item) {
    cstring_t const output = sc2_morph_final_output(item);
    if (!producer || !output || !producer->inuse || !producer->unit.initialized ||
        !SC2_ProductionTransformUnit(producer, output)) return false;
    item->result_number = producer->s.number;
    return true;
}

void SC2_MorphCancel(edict_t *producer, sc2ProductionItem_t *item, bool refund) {
    (void)refund;
    if (!item || !item->action || item->result_number>=globals.num_edicts) return;
    edict_t *unit=&globals.edicts[item->result_number];
    if (!unit->inuse) return;
    if (item->action->kill_on_cancel) { SC2_UnitRemove(unit); return; }
    cstring_t const intermediate=sc2_morph_intermediate(item);
    if (producer==unit && SC2_UnitAlive(&unit->unit) && intermediate && !strcmp(unit->unit.type,intermediate))
        SC2_ProductionTransformUnit(unit,item->action->producer_id);
}
