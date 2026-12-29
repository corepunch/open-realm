#ifndef SC2_TECHTREE_H
#define SC2_TECHTREE_H

#include "common/common.h"
#include "games/starcraft-2/common/sc2_tech_tree.h"

enum { SC2_TECHTREE_MAX_PLAYERS = 32 };

typedef enum {
    SC2_TECH_DEFAULT_UNKNOWN,
    SC2_TECH_DEFAULT_ALLOWED,
    SC2_TECH_DEFAULT_RESTRICTED
} sc2TechDefaultDecision_t;
typedef sc2TechDefaultDecision_t (*sc2TechTreeDefaultQueryFn)(uint32_t player,
                                                               cstring_t ability,
                                                               int32_t command);
typedef bool (*sc2TechTreeUpgradeMaxQueryFn)(cstring_t upgrade_id,uint32_t *max_level);
typedef uint32_t (*sc2TechTreeUpgradeProgressQueryFn)(uint32_t player,cstring_t upgrade_id,int32_t count_type);

void SC2_TechTreeReset(void);
void SC2_TechTreeBindDefaultQuery(sc2TechTreeDefaultQueryFn query);
void SC2_TechTreeBindUpgradeMaxQuery(sc2TechTreeUpgradeMaxQueryFn query);
void SC2_TechTreeBindUpgradeProgressQuery(sc2TechTreeUpgradeProgressQueryFn query);
void SC2_TechTreeBindCatalog(void);
bool SC2_TechTreeSetAbilityAllowed(uint32_t player, cstring_t ability, int32_t command, bool allowed);
bool SC2_TechTreeAbilityIsAllowed(uint32_t player, cstring_t ability, int32_t command);
bool SC2_TechTreeSetRestrictionsEnabled(uint32_t player, bool enabled);
bool SC2_TechTreeRestrictionsEnabled(uint32_t player);
bool SC2_TechTreeUpgradeAddLevel(uint32_t player, cstring_t upgrade_id, int32_t levels);
/* Galaxy campaign grants saturate at the authored maximum; research remains strict. */
bool SC2_TechTreeUpgradeGrantLevels(uint32_t player, cstring_t upgrade_id, int32_t levels);
bool SC2_TechTreeUpgradeApplyLevel(uint32_t player, cstring_t upgrade_id, int32_t levels,
                                   uint32_t max_level);
uint32_t SC2_TechTreeUpgradeCount(uint32_t player, cstring_t upgrade_id, int32_t count_type);
bool SC2_TechTreeRequirementAllows(uint32_t player, cstring_t requirement_id,
                                   sc2TechRequirementKind_t kind);
bool SC2_TechTreeRequirementAllowsForProducer(struct edict_s const *producer,
                                              cstring_t requirement_id,
                                              sc2TechRequirementKind_t kind);
bool SC2_TechTreeActionAllows(uint32_t player, sc2TechAction_t const *action);
bool SC2_TechTreeActionAllowsForProducer(struct edict_s const *producer,
                                         sc2TechAction_t const *action);
bool SC2_TechTreeActionVisibleForProducer(struct edict_s const *producer,
                                          sc2TechAction_t const *action);
bool SC2_TechTreeUnitAllowed(uint32_t player,cstring_t unit_id);
bool SC2_TechTreeSetUnitAllowed(uint32_t player,cstring_t unit_id,bool allowed);
uint32_t SC2_ProductionCountUpgrade(uint32_t player,cstring_t upgrade_id,int32_t count_type);

#endif
