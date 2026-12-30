#include "games/starcraft-2/game/g_sc2_local.h"
#include "games/starcraft-2/common/sc2_target_filter.h"
#include "s_magazine.h"

#include <float.h>
#include <math.h>

static uint16_t sc2_production_active[SC2_MAX_EDICTS];
static uint32_t sc2_production_active_n;

bool SC2_ProductionIsBuilding(edict_t const *unit) {
    return unit && unit->inuse && unit->unit.initialized &&
        (unit->unit.target_flags&(1ull<<SC2_TARGET_STRUCTURE)) && !unit->construction_complete;
}

static uint32_t sc2_production_capacity(sc2TechAction_t const *action) {
    if (!(action->value_mask&SC2_TECH_VALUE_QUEUE_CAPACITY)) return 1;
    return action->queue_capacity && action->queue_capacity<=SC2_PRODUCTION_QUEUE_LIMIT ? action->queue_capacity : 0;
}

static float sc2_production_supply_cost(sc2TechAction_t const *action) {
    if (action->value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED) return action->supply_required;
    if (action->kind!=SC2_TECH_ACTION_TRAIN) return 0.0f;
    float total=0.0f;
    for (uint32_t i=0;i<action->output_count;i++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,i);
        sc2TechUnitEconomy_t economy;
        if (!output || !SC2_MapUnitEconomy(output->unit_id,&economy) ||
            !(economy.value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED)) return NAN;
        uint32_t const quantity=(output->value_mask&SC2_TECH_VALUE_QUANTITY) ? output->quantity : 1u;
        float const amount=economy.supply_required*(float)quantity;
        if (!quantity || !isfinite(economy.supply_required) || !isfinite(amount) ||
            amount>FLT_MAX-total) return NAN;
        total+=amount;
    }
    return total;
}

static bool sc2_production_has_ability(edict_t const *producer,sc2TechAction_t const *action) {
    FOR_LOOP(i,producer->unit.abil_n) {
        sc2UnitAbil_t const *ability=&producer->unit.abils[i];
        if (!strcmp(ability->link,action->ability_id)) return !ability->disabled && !ability->hidden;
    }
    return false;
}

bool SC2_ProductionCanEnqueue(edict_t const *producer,sc2TechAction_t const *action) {
    if (!producer || !producer->inuse || !producer->unit.initialized || !SC2_UnitAlive(&producer->unit) ||
        !producer->construction_complete || !action || action->kind<SC2_TECH_ACTION_BUILD ||
        action->kind>SC2_TECH_ACTION_MORPH || strcmp(producer->unit.type,action->producer_id) ||
        !(action->value_mask&SC2_TECH_VALUE_DURATION) || action->duration<0.0f || !isfinite(action->duration) ||
        !sc2_production_has_ability(producer,action) || !SC2_TechTreeActionAllowsForProducer(producer,action)) return false;
    uint32_t const capacity=sc2_production_capacity(action);
    uint32_t const count=producer->production ? producer->production->count : 0;
    if (action->kind==SC2_TECH_ACTION_RESEARCH &&
        (action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) && action->upgrade_id[0] &&
        SC2_ProductionHasQueuedUpgrade(producer->s.player,action->upgrade_id,NULL,NULL)) return false;
    float const minerals=action->value_mask&SC2_TECH_VALUE_MINERALS ? action->mineral_cost : 0.0f;
    float const vespene=action->value_mask&SC2_TECH_VALUE_VESPENE ? action->vespene_cost : 0.0f;
    float const supply=sc2_production_supply_cost(action);
    return capacity && count<capacity && SC2_EconomyCanSpend(producer->s.player,minerals,vespene) &&
        SC2_EconomyCanReserveSupply(producer->s.player,supply);
}

static void sc2_production_add_active(edict_t *producer) {
    if (producer->production->scheduled || sc2_production_active_n>=SC2_MAX_EDICTS) return;
    producer->production->active_slot=(uint16_t)sc2_production_active_n;
    sc2_production_active[sc2_production_active_n++]=(uint16_t)producer->s.number;
    producer->production->scheduled=true;
}

static void sc2_production_remove_active(edict_t *producer) {
    if (!producer || !producer->production || !producer->production->scheduled) return;
    uint32_t const slot=producer->production->active_slot, last=--sc2_production_active_n;
    if (slot<sc2_production_active_n) {
        uint16_t const moved=sc2_production_active[last];
        sc2_production_active[slot]=moved;
        if (moved<globals.num_edicts && globals.edicts[moved].production)
            globals.edicts[moved].production->active_slot=(uint16_t)slot;
    }
    producer->production->scheduled=false;
}

static void sc2_production_cancel_item(edict_t *producer,sc2ProductionItem_t *item,bool refund) {
    if (!item || !item->action) return;
    switch (item->action->kind) {
        case SC2_TECH_ACTION_BUILD: SC2_BuildCancel(producer,item,refund); break;
        case SC2_TECH_ACTION_TRAIN: SC2_TrainCancel(producer,item,refund); break;
        case SC2_TECH_ACTION_RESEARCH: SC2_ResearchCancel(producer,item,refund); break;
        case SC2_TECH_ACTION_MORPH: SC2_MorphCancel(producer,item,refund); break;
        default: break;
    }
    if (item->reserved_supply>0.0f && !SC2_EconomyReleaseSupply(item->owner,item->reserved_supply))
        fprintf(stderr,"SC2 Production: could not release %.2f supply for %s\n",item->reserved_supply,item->action->ability_id);
    if (refund) {
        float const minerals=item->action->value_mask&SC2_TECH_VALUE_REFUND_MINERALS ?
            item->action->mineral_cost*item->action->refund_minerals : 0.0f;
        float const vespene=item->action->value_mask&SC2_TECH_VALUE_REFUND_VESPENE ?
            item->action->vespene_cost*item->action->refund_vespene : 0.0f;
        if ((minerals>0.0f || vespene>0.0f) && !SC2_EconomyRefund(item->owner,minerals,vespene))
            fprintf(stderr,"SC2 Production: could not refund %s to player %u\n",item->action->ability_id,item->owner);
    }
    memset(item,0,sizeof(*item));
}

void SC2_ProductionCancel(edict_t *producer,bool refund) {
    if (!producer || !producer->production) return;
    sc2ProductionQueue_t *queue=producer->production;
    sc2ProductionItem_t canceled[SC2_PRODUCTION_QUEUE_LIMIT];
    uint32_t count=queue->count;
    for (uint32_t i=0;i<count;i++) canceled[i]=queue->items[(queue->head+i)%SC2_PRODUCTION_QUEUE_LIMIT];
    sc2_production_remove_active(producer);
    producer->production=NULL;
    gi.MemFree(queue);
    for (uint32_t i=0;i<count;i++) sc2_production_cancel_item(producer,&canceled[i],refund);
}

void SC2_ProductionCancelSelected(edict_t *client,bool refund) {
    if (!client || !client->client) return;
    uint32_t const player=client->client->ps.number;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t *unit=&globals.edicts[i];
        if (unit->inuse && unit->s.player==player && (unit->selected&(1u<<player))) SC2_ProductionCancel(unit,refund);
    }
}

bool SC2_ProductionEnqueue(edict_t *producer,sc2TechAction_t const *action,
                           vec2_t const *point,uint32_t target_number) {
    if (!SC2_ProductionCanEnqueue(producer,action)) return false;
    if (action->kind==SC2_TECH_ACTION_BUILD && (!point || !SC2_BuildValidate(producer,action,point,target_number))) {
        sc2TechOutput_t const *output=action->output_count ? SC2_MapTechActionOutput(action,0) : NULL;
        fprintf(stderr,"SC2 Production: rejected build placement for %s at (%.2f,%.2f), target %u\n",
                output ? output->unit_id : action->producer_id,
                point ? point->x : 0.0f,point ? point->y : 0.0f,target_number);
        return false;
    }
    if (
        !(action->value_mask&SC2_TECH_VALUE_DURATION) ||
        !isfinite(action->mineral_cost) || !isfinite(action->vespene_cost) ||
        !isfinite(action->supply_required) || !isfinite(action->duration) || action->duration<0.0f) return false;
    float const minerals=action->value_mask&SC2_TECH_VALUE_MINERALS ? action->mineral_cost : 0.0f;
    float const vespene=action->value_mask&SC2_TECH_VALUE_VESPENE ? action->vespene_cost : 0.0f;
    float const supply=sc2_production_supply_cost(action);
    if (!SC2_EconomyReserveSupply(producer->s.player,supply)) return false;
    if (!SC2_EconomySpend(producer->s.player,minerals,vespene)) {
        if (supply>0.0f) SC2_EconomyReleaseSupply(producer->s.player,supply);
        return false;
    }
    if (!producer->production) {
        producer->production=gi.MemAlloc(sizeof(*producer->production));
        if (!producer->production) {
            SC2_EconomyRefund(producer->s.player,minerals,vespene);
            if (supply>0.0f) SC2_EconomyReleaseSupply(producer->s.player,supply);
            return false;
        }
        memset(producer->production,0,sizeof(*producer->production));
    }
    sc2ProductionQueue_t *queue=producer->production;
    uint32_t const slot=(queue->head+queue->count)%SC2_PRODUCTION_QUEUE_LIMIT;
    sc2ProductionItem_t *item=&queue->items[slot];
    *item=(sc2ProductionItem_t){.action=action,.owner=(uint8_t)producer->s.player,
        .reserved_supply=supply,.point=point ? *point : (vec2_t){0},
        .has_point=point!=NULL,.target_number=target_number,
        .result_number=UINT32_MAX,.source_number=producer->s.number};
    queue->count++;
    queue->last_tick=gi.GetTime();
    sc2_production_add_active(producer);
    return true;
}

static bool sc2_production_start(edict_t *producer,sc2ProductionItem_t *item) {
    switch (item->action->kind) {
        case SC2_TECH_ACTION_BUILD: return SC2_BuildStart(producer,item);
        case SC2_TECH_ACTION_TRAIN: return SC2_TrainStart(producer,item);
        case SC2_TECH_ACTION_RESEARCH: return SC2_ResearchStart(producer,item);
        case SC2_TECH_ACTION_MORPH: return SC2_MorphStart(producer,item);
        default: return false;
    }
}

static bool sc2_production_complete(edict_t *producer,sc2ProductionItem_t *item) {
    switch (item->action->kind) {
        case SC2_TECH_ACTION_BUILD: return SC2_BuildComplete(producer,item);
        case SC2_TECH_ACTION_TRAIN: return SC2_TrainComplete(producer,item);
        case SC2_TECH_ACTION_RESEARCH: return SC2_ResearchComplete(producer,item);
        case SC2_TECH_ACTION_MORPH: return SC2_MorphComplete(producer,item);
        default: return false;
    }
}

static void sc2_production_start_failed(edict_t *producer,sc2ProductionItem_t *item) {
    float const minerals=item->action->value_mask&SC2_TECH_VALUE_MINERALS ? item->action->mineral_cost : 0.0f;
    float const vespene=item->action->value_mask&SC2_TECH_VALUE_VESPENE ? item->action->vespene_cost : 0.0f;
    uint32_t const owner=item->owner;
    sc2_production_cancel_item(producer,item,false);
    if ((minerals>0.0f || vespene>0.0f) && !SC2_EconomyRefund(owner,minerals,vespene))
        fprintf(stderr,"SC2 Production: start rollback refund failed for player %u\n",owner);
}

static void sc2_production_pop(edict_t *producer,sc2ProductionQueue_t *queue) {
    memset(&queue->items[queue->head],0,sizeof(queue->items[queue->head]));
    queue->head=(queue->head+1)%SC2_PRODUCTION_QUEUE_LIMIT;
    queue->count--;
    if (!queue->count && producer->production==queue) {
        sc2_production_remove_active(producer);
        gi.MemFree(queue);
        producer->production=NULL;
    }
}

static bool sc2_production_release_builder(edict_t *producer,sc2ProductionQueue_t *queue,
                                           sc2ProductionItem_t const *item,uint32_t now) {
    if (!producer || !queue || !item || item->action->kind!=SC2_TECH_ACTION_BUILD ||
        item->action->peon_maintained || queue->count!=1 || item->result_number>=globals.num_edicts) return false;
    edict_t *building=&globals.edicts[item->result_number];
    uint32_t const slot=queue->active_slot;
    if (!building->inuse || building->production || slot>=sc2_production_active_n) return false;
    sc2ProductionQueue_t *detached=gi.MemAlloc(sizeof(*detached));
    if (!detached) return false;
    *detached=*queue;
    detached->items[detached->head]=*item;
    detached->last_tick=now;
    producer->production=NULL;
    building->production=detached;
    sc2_production_active[slot]=(uint16_t)building->s.number;
    gi.MemFree(queue);
    return true;
}

void SC2_ProductionTick(void) {
    uint32_t i=0,now=gi.GetTime();
    while (i<sc2_production_active_n) {
        uint32_t const number=sc2_production_active[i];
        if (number>=globals.num_edicts) {
            uint32_t const last=--sc2_production_active_n;
            if (i<sc2_production_active_n) {
                uint16_t const moved=sc2_production_active[last];
                sc2_production_active[i]=moved;
                if (moved<globals.num_edicts && globals.edicts[moved].production)
                    globals.edicts[moved].production->active_slot=(uint16_t)i;
            }
            continue;
        }
        edict_t *producer=&globals.edicts[number];
        sc2ProductionQueue_t *queue=producer->production;
        if (!producer->inuse || !producer->unit.initialized || !SC2_UnitAlive(&producer->unit) || !queue || !queue->count) {
            if (queue) SC2_ProductionCancel(producer,true);
            else {
                uint32_t const last=--sc2_production_active_n;
                if (i<sc2_production_active_n) {
                    uint16_t const moved=sc2_production_active[last];
                    sc2_production_active[i]=moved;
                    if (moved<globals.num_edicts && globals.edicts[moved].production)
                        globals.edicts[moved].production->active_slot=(uint16_t)i;
                }
            }
            continue;
        }
        sc2ProductionItem_t *item=&queue->items[queue->head];
        uint32_t const delta=(uint32_t)(now-queue->last_tick);
        queue->last_tick=now;
        if (producer->s.player!=item->owner) {
            SC2_ProductionCancel(producer,true);
            continue;
        }
        if (producer->unit.states&(1u<<SC2_UNIT_PAUSED)) {
            if (item->active) item->started_at+=delta;
            i++;
            continue;
        }
        if (!item->active) {
            sc2ProductionItem_t starting=*item;
            starting.active=true;
            starting.started_at=now;
            if (!sc2_production_start(producer,&starting)) {
                fprintf(stderr,"SC2 Production: start failed for %s / %s\n",item->action->producer_id,item->action->ability_id);
                sc2_production_pop(producer,queue);
                sc2_production_start_failed(producer,&starting);
                continue;
            }
            if (producer->production!=queue) { i++; continue; }
            *item=starting;
            if (sc2_production_release_builder(producer,queue,item,now)) { i++; continue; }
        }
        if (item->action->kind==SC2_TECH_ACTION_BUILD && item->result_number==UINT32_MAX) {
            sc2ProductionItem_t starting=*item;
            if (!SC2_BuildStart(producer,&starting)) {
                sc2_production_pop(producer,queue);
                sc2_production_start_failed(producer,&starting);
                continue;
            }
            *item=starting;
            if (item->result_number==UINT32_MAX) { i++; continue; }
            item->started_at=now;
            if (sc2_production_release_builder(producer,queue,item,now)) { i++; continue; }
        }
        uint32_t const duration=(uint32_t)(item->action->duration*1000.0f);
        if ((uint32_t)(now-item->started_at)>=duration) {
            sc2ProductionItem_t completing=*item;
            memset(item,0,sizeof(*item));
            queue->head=(queue->head+1)%SC2_PRODUCTION_QUEUE_LIMIT;
            queue->count--;
            if (!queue->count) {
                sc2_production_remove_active(producer);
                producer->production=NULL;
                gi.MemFree(queue);
            }
            if (!sc2_production_complete(producer,&completing)) {
                fprintf(stderr,"SC2 Production: completion failed for %s / %s\n",completing.action->producer_id,completing.action->ability_id);
                sc2_production_cancel_item(producer,&completing,true);
                continue;
            }
            if (completing.reserved_supply>0.0f && !SC2_EconomyReleaseSupply(completing.owner,completing.reserved_supply))
                fprintf(stderr,"SC2 Production: residual supply release failed for %s\n",completing.action->ability_id);
            if (producer->production==queue && queue->count) continue;
            continue;
        }
        i++;
    }
}

static uint32_t sc2_production_action_output(sc2TechAction_t const *action,cstring_t unit_id) {
    uint32_t count=0;
    for (uint32_t i=0;i<action->output_count;i++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,i);
        if (output && !strcmp(output->unit_id,unit_id)) count+=output->quantity;
    }
    return count;
}

uint32_t SC2_ProductionCountOutput(uint32_t player,cstring_t unit_id,sc2TechCountMode_t mode) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !unit_id || !*unit_id) return 0;
    uint32_t count=0;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t const *unit=&globals.edicts[i];
        if (!unit->inuse || !unit->unit.initialized || unit->s.player!=player || strcmp(unit->unit.type,unit_id)) continue;
        if (mode==SC2_TECH_COUNT_COMPLETE_ONLY || mode==SC2_TECH_COUNT_QUEUED_OR_BETTER ||
            mode==SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER) count+=unit->construction_complete && SC2_UnitAlive(&unit->unit);
        else if (mode==SC2_TECH_COUNT_INCOMPLETE_ONLY) count+=!unit->construction_complete && SC2_UnitAlive(&unit->unit);
        else if (mode==SC2_TECH_COUNT_REVIVABLE_ONLY) count+=!SC2_UnitAlive(&unit->unit);
    }
    for (uint32_t i=0;i<sc2_production_active_n;i++) {
        edict_t const *producer=&globals.edicts[sc2_production_active[i]];
        sc2ProductionQueue_t const *queue=producer->production;
        if (!queue || producer->s.player!=player) continue;
        for (uint32_t q=0;q<queue->count;q++) {
            sc2ProductionItem_t const *item=&queue->items[(queue->head+q)%SC2_PRODUCTION_QUEUE_LIMIT];
            bool const include=(mode==SC2_TECH_COUNT_QUEUED_ONLY && !item->active) ||
                (mode==SC2_TECH_COUNT_IN_PROGRESS_ONLY && item->active) ||
                mode==SC2_TECH_COUNT_QUEUED_OR_BETTER ||
                (mode==SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER && item->active);
            if (include && item->action) count+=sc2_production_action_output(item->action,unit_id);
        }
    }
    return count;
}

uint32_t SC2_ProductionCountUnitBehavior(edict_t const *unit,cstring_t id,sc2TechCountMode_t mode) {
    if (!unit || !unit->inuse || !unit->unit.initialized || !id || !*id ||
        mode<SC2_TECH_COUNT_QUEUED_ONLY || mode>SC2_TECH_COUNT_REVIVABLE_ONLY ||
        mode==SC2_TECH_COUNT_QUEUED_ONLY) return 0;
    bool const alive=SC2_UnitAlive(&unit->unit), incomplete=!unit->construction_complete;
    bool include=false;
    switch (mode) {
        case SC2_TECH_COUNT_QUEUED_OR_BETTER:
        case SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER: include=alive; break;
        case SC2_TECH_COUNT_IN_PROGRESS_ONLY:
        case SC2_TECH_COUNT_INCOMPLETE_ONLY: include=alive && incomplete; break;
        case SC2_TECH_COUNT_COMPLETE_ONLY: include=alive && !incomplete; break;
        case SC2_TECH_COUNT_REVIVABLE_ONLY: include=!alive; break;
        default: break;
    }
    if (!include) return 0;
    uint32_t count=0;
    for (uint32_t b=0;b<unit->unit.behavior_n;b++)
        if (unit->unit.behaviors[b].count>0 && !strcmp(unit->unit.behaviors[b].link,id))
            count+=(uint32_t)unit->unit.behaviors[b].count;
    return count;
}
uint32_t SC2_ProductionCountBehavior(uint32_t player,cstring_t behavior_id,sc2TechCountMode_t mode) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !behavior_id || !*behavior_id ||
        mode<SC2_TECH_COUNT_QUEUED_ONLY || mode>SC2_TECH_COUNT_REVIVABLE_ONLY) return 0;
    uint32_t count=0;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
        edict_t const *unit=&globals.edicts[i];
        if (!unit->inuse || !unit->unit.initialized || unit->s.player!=player) continue;
        count+=SC2_ProductionCountUnitBehavior(unit,behavior_id,mode);
    }
    return count;
}

uint32_t SC2_ProductionCountUpgrade(uint32_t player,cstring_t upgrade_id,int32_t mode) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !upgrade_id || !*upgrade_id ||
        mode<SC2_TECH_COUNT_QUEUED_ONLY || mode>SC2_TECH_COUNT_REVIVABLE_ONLY) return 0;
    if (mode!=SC2_TECH_COUNT_QUEUED_ONLY && mode!=SC2_TECH_COUNT_IN_PROGRESS_ONLY &&
        mode!=SC2_TECH_COUNT_QUEUED_OR_BETTER && mode!=SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER) return 0;
    uint32_t count=0;
    for (uint32_t i=0;i<sc2_production_active_n;i++) {
        uint32_t const number=sc2_production_active[i];
        if (number>=globals.num_edicts) continue;
        edict_t const *producer=&globals.edicts[number];
        sc2ProductionQueue_t const *queue=producer->production;
        if (!producer->inuse || producer->s.player!=player || !queue) continue;
        for (uint32_t q=0;q<queue->count;q++) {
            sc2ProductionItem_t const *item=&queue->items[(queue->head+q)%SC2_PRODUCTION_QUEUE_LIMIT];
            if (!item->action || item->action->kind!=SC2_TECH_ACTION_RESEARCH ||
                !(item->action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) ||
                strcasecmp(item->action->upgrade_id,upgrade_id)) continue;
            bool const include=(mode==SC2_TECH_COUNT_QUEUED_ONLY && !item->active) ||
                (mode==SC2_TECH_COUNT_IN_PROGRESS_ONLY && item->active) ||
                mode==SC2_TECH_COUNT_QUEUED_OR_BETTER ||
                (mode==SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER && item->active);
            count+=include;
        }
    }
    return count;
}

uint32_t SC2_ProductionCountRequirement(uint32_t player,sc2TechReqNode_t const *node,
                                        sc2TechCountMode_t mode,edict_t const *producer) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !node || node->kind!=SC2_TECH_NODE_COUNT_UNIT ||
        !node->link[0] || (int)mode<0 || mode>SC2_TECH_COUNT_REVIVABLE_ONLY) return 0;
    size_t state_length=strlen(node->state),suffix_length=strlen("AtUnit");
    bool const at_unit=state_length>suffix_length && !strcmp(node->state+state_length-suffix_length,"AtUnit");
    if (at_unit && (!producer || !producer->inuse || !producer->construction_complete)) return 0;
    if (at_unit) {
        bool const include_queued=mode==SC2_TECH_COUNT_QUEUED_ONLY || mode==SC2_TECH_COUNT_QUEUED_OR_BETTER ||
            mode==SC2_TECH_COUNT_IN_PROGRESS_ONLY || mode==SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER;
        uint32_t const magazine_count=SC2_MagazineCountAtUnit(producer,node->link,include_queued);
        if (magazine_count!=UINT32_MAX) return magazine_count;
        uint32_t count=0;
        for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) {
            edict_t const *unit=&globals.edicts[i];
            if (!unit->inuse || !unit->unit.initialized || unit->s.player!=player ||
                !unit->construction_complete || !SC2_UnitAlive(&unit->unit) ||
                unit->attached_to!=producer->s.number) continue;
            bool matches=!strcmp(unit->unit.type,node->link);
            for (uint32_t j=0;!matches && j<node->alias_count;j++) {
                sc2TechAlias_t const *alias=SC2_MapTechRequirementAlias(node,j);
                matches=alias && !strcmp(unit->unit.type,alias->unit_id);
            }
            count+=matches;
        }
        return count;
    }
    uint32_t count=SC2_ProductionCountOutput(player,node->link,mode);
    for (uint32_t i=0;i<node->alias_count;i++) {
        sc2TechAlias_t const *alias=SC2_MapTechRequirementAlias(node,i);
        if (!alias || !strcmp(alias->unit_id,node->link)) continue;
        bool duplicate=false;
        for (uint32_t j=0;j<i;j++) {
            sc2TechAlias_t const *prior=SC2_MapTechRequirementAlias(node,j);
            if (prior && !strcmp(prior->unit_id,alias->unit_id)) { duplicate=true; break; }
        }
        if (!duplicate) count+=SC2_ProductionCountOutput(player,alias->unit_id,mode);
    }
    return count;
}

bool SC2_ProductionHasQueuedUpgrade(uint32_t player,cstring_t upgrade_id,
                                    edict_t const *excluding_producer,
                                    sc2ProductionItem_t const *excluding_item) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !upgrade_id || !*upgrade_id) return false;
    for (uint32_t i=0;i<sc2_production_active_n;i++) {
        uint32_t const number=sc2_production_active[i];
        if (number>=globals.num_edicts) continue;
        edict_t const *producer=&globals.edicts[number];
        sc2ProductionQueue_t const *queue=producer->production;
        if (!producer->inuse || producer->s.player!=player || !queue) continue;
        for (uint32_t q=0;q<queue->count;q++) {
            sc2ProductionItem_t const *item=&queue->items[(queue->head+q)%SC2_PRODUCTION_QUEUE_LIMIT];
            if (producer==excluding_producer && q==0 && excluding_item &&
                item->action==excluding_item->action) continue;
            if (item->action && item->action->kind==SC2_TECH_ACTION_RESEARCH &&
                (item->action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) &&
                !strcmp(item->action->upgrade_id,upgrade_id)) return true;
        }
    }
    return false;
}

void SC2_ProductionReset(void) {
    while (sc2_production_active_n) {
        uint32_t const number=sc2_production_active[0];
        if (number<globals.num_edicts && globals.edicts[number].production) SC2_ProductionCancel(&globals.edicts[number],false);
        else {
            uint32_t const last=--sc2_production_active_n;
            if (sc2_production_active_n) {
                uint16_t const moved=sc2_production_active[last];
                sc2_production_active[0]=moved;
                if (moved<globals.num_edicts && globals.edicts[moved].production)
                    globals.edicts[moved].production->active_slot=0;
            }
        }
    }
    for (uint32_t i=0;globals.edicts && i<globals.max_clients;i++) {
        if (globals.edicts[i].client) {
            globals.edicts[i].client->pending_action=NULL;
            globals.edicts[i].client->pending_producer=0;
        }
    }
}
