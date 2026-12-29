#include "games/starcraft-2/game/g_sc2_local.h"

static bool sc2_train_plan(sc2TechAction_t const *action,uint32_t *unit_count,float *total_supply) {
    if(!action || action->kind!=SC2_TECH_ACTION_TRAIN || !action->output_count ||
       action->output_count>SC2_MAX_EDICTS) return false;
    uint32_t units=0;
    float supply=0.0f;
    for(uint32_t i=0;i<action->output_count;i++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,i);
        uint32_t const quantity=output && (output->value_mask&SC2_TECH_VALUE_QUANTITY) ? output->quantity : 1u;
        if(!output || !output->unit_id[0] || !quantity || quantity>SC2_MAX_EDICTS-units) return false;
        sc2MapObject_t object;
        sc2TechUnitEconomy_t economy;
        if(!SC2_MapResolveUnit(output->unit_id,&object) || !object.model[0] ||
           !SC2_MapUnitEconomy(output->unit_id,&economy) ||
           !(economy.value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED) ||
           !isfinite(economy.supply_required) || economy.supply_required<0.0f) return false;
        float const output_supply=economy.supply_required*(float)quantity;
        if(!isfinite(output_supply) || output_supply>FLT_MAX-supply) return false;
        units+=quantity;
        supply+=output_supply;
    }
    if((action->value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED) &&
       (!isfinite(action->supply_required) || fabsf(supply-action->supply_required)>0.001f)) return false;
    *unit_count=units;
    *total_supply=supply;
    return true;
}

bool SC2_TrainStart(edict_t *producer,sc2ProductionItem_t *item) {
    if(!producer || !producer->inuse || !item || !item->action ||
       item->action->kind!=SC2_TECH_ACTION_TRAIN) return false;
    uint32_t unit_count=0;
    float supply=0.0f;
    if(!sc2_train_plan(item->action,&unit_count,&supply)) return false;
    return fabsf(item->reserved_supply-supply)<=0.001f && globals.num_edicts<=globals.max_edicts &&
           unit_count<=globals.max_edicts-globals.num_edicts;
}

bool SC2_TrainComplete(edict_t *producer,sc2ProductionItem_t *item) {
    if(!producer || !producer->inuse || !item || !item->action || item->owner>=SC2_ECONOMY_MAX_PLAYERS ||
       producer->s.player!=item->owner) return false;
    uint32_t unit_count=0;
    float total_supply=0.0f;
    if(!sc2_train_plan(item->action,&unit_count,&total_supply) || globals.num_edicts>globals.max_edicts ||
       unit_count>globals.max_edicts-globals.num_edicts || fabsf(total_supply-item->reserved_supply)>0.001f) return false;
    edict_t **created_units=gi.MemAlloc(sizeof(*created_units)*(size_t)MAX(unit_count,1u));
    if(!created_units) return false;
    uint32_t created_count=0;
    uint32_t ordinal=0;
    float const radius=MAX(0.5f,producer->collision)+1.0f;
    for(uint32_t i=0;i<item->action->output_count;i++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(item->action,i);
        sc2TechUnitEconomy_t economy;
        if(!output || !SC2_MapUnitEconomy(output->unit_id,&economy)) {
            for(uint32_t e=0;e<created_count;e++) SC2_UnitRemove(created_units[e]);
            gi.MemFree(created_units);
            return false;
        }
        uint32_t const quantity=output->value_mask&SC2_TECH_VALUE_QUANTITY ? output->quantity : 1u;
        for(uint32_t n=0;n<quantity;n++,ordinal++) {
            float const angle=producer->s.angle+2.0f*(float)M_PI*(float)ordinal/(float)MAX(unit_count,1u);
            float const x=producer->s.origin2.x+cosf(angle)*radius;
            float const y=producer->s.origin2.y+sinf(angle)*radius;
            edict_t *created=SC2_ProductionCreateUnit(output->unit_id,item->owner,x,y,angle,
                economy.supply_required,true);
            if(!created) {
                for(uint32_t e=0;e<created_count;e++) SC2_UnitRemove(created_units[e]);
                gi.MemFree(created_units);
                return false;
            }
            created_units[created_count++]=created;
            item->result_number=created->s.number;
            item->reserved_supply-=economy.supply_required;
            if(item->reserved_supply<0.0f && item->reserved_supply>-0.001f) item->reserved_supply=0.0f;
        }
    }
    gi.MemFree(created_units);
    if(item->action->kill_on_finish && producer->inuse) SC2_UnitRemove(producer);
    return item->reserved_supply<=0.001f;
}

void SC2_TrainCancel(edict_t *producer,sc2ProductionItem_t *item,bool refund) {
    if(producer && producer->inuse && SC2_UnitAlive(&producer->unit) && item && item->action &&
       item->action->kill_on_cancel && refund) SC2_UnitRemove(producer);
    (void)refund;
}
