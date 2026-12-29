#include "games/starcraft-2/game/g_sc2_local.h"

static bool sc2_research_upgrade(sc2TechAction_t const *action, sc2UpgradeInfo_t *info) {
    return action && action->kind==SC2_TECH_ACTION_RESEARCH &&
        (action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) && action->upgrade_id[0] &&
        SC2_MapUpgradeInfo(action->upgrade_id,info) &&
        (info->value_mask&SC2_TECH_VALUE_MAX_LEVEL) && info->max_level>0;
}

bool SC2_ResearchStart(edict_t *producer,sc2ProductionItem_t *item) {
    sc2UpgradeInfo_t info;
    if(!producer || !producer->inuse || !item || !sc2_research_upgrade(item->action,&info)) return false;
    uint32_t const level=SC2_TechTreeUpgradeCount(item->owner,item->action->upgrade_id,
                                                   SC2_TECH_COUNT_COMPLETE_ONLY);
    if(level>=info.max_level ||
       SC2_ProductionHasQueuedUpgrade(item->owner,item->action->upgrade_id,producer,item)) return false;
    return true;
}

bool SC2_ResearchComplete(edict_t *producer,sc2ProductionItem_t *item) {
    sc2UpgradeInfo_t info;
    if(!producer || !item || !sc2_research_upgrade(item->action,&info)) return false;
    uint32_t const level=SC2_TechTreeUpgradeCount(item->owner,item->action->upgrade_id,
                                                   SC2_TECH_COUNT_COMPLETE_ONLY);
    if(level>=info.max_level) return false;
    return SC2_TechTreeUpgradeAddLevel(item->owner,item->action->upgrade_id,1);
}

void SC2_ResearchCancel(edict_t *producer,sc2ProductionItem_t *item,bool refund) {
    (void)producer;
    (void)item;
    (void)refund;
}
