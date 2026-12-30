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
typedef uint32_t (*sc2TechTreeUnitProgressQueryFn)(uint32_t player,cstring_t unit_id,int32_t count_type);
typedef uint32_t (*sc2TechTreeBehaviorProgressQueryFn)(uint32_t player,cstring_t behavior_id,int32_t count_type);
typedef bool (*sc2TechTreeUnitBehaviorProgressQueryFn)(struct edict_s const *unit,cstring_t behavior_id,
                                                        int32_t count_type,uint32_t *count);
typedef uint32_t (*sc2TechTreeActionCountQueryFn)(cstring_t producer_id);
typedef sc2TechAction_t const *(*sc2TechTreeActionQueryFn)(cstring_t producer_id,uint32_t ordinal);
typedef sc2TechOutput_t const *(*sc2TechTreeOutputQueryFn)(sc2TechAction_t const *action,uint32_t ordinal);

void SC2_TechTreeReset(void);
void SC2_TechTreeBindDefaultQuery(sc2TechTreeDefaultQueryFn query);
void SC2_TechTreeBindUpgradeMaxQuery(sc2TechTreeUpgradeMaxQueryFn query);
void SC2_TechTreeBindUpgradeProgressQuery(sc2TechTreeUpgradeProgressQueryFn query);
void SC2_TechTreeBindUnitProgressQuery(sc2TechTreeUnitProgressQueryFn query);
uint32_t SC2_TechTreeUnitCount(uint32_t player,cstring_t unit_id,int32_t count_type);
void SC2_TechTreeBindBehaviorProgressQuery(sc2TechTreeBehaviorProgressQueryFn query);
bool SC2_TechTreeBehaviorCount(uint32_t player,cstring_t behavior_id,int32_t count_type,uint32_t *count);
void SC2_TechTreeBindUnitBehaviorProgressQuery(sc2TechTreeUnitBehaviorProgressQueryFn query);
bool SC2_TechTreeUnitBehaviorCount(struct edict_s const *unit,cstring_t behavior_id,int32_t count_type,
                                   uint32_t *count);
void SC2_TechTreeBindActionQuery(sc2TechTreeActionCountQueryFn count,sc2TechTreeActionQueryFn action);
void SC2_TechTreeBindOutputQuery(sc2TechTreeOutputQueryFn output);
sc2TechOutput_t const *SC2_TechTreeActionOutput(sc2TechAction_t const *action,uint32_t ordinal);
uint32_t SC2_TechTreeActionCount(cstring_t producer_id);
sc2TechAction_t const *SC2_TechTreeAction(cstring_t producer_id,uint32_t ordinal);
void SC2_TechTreeBindCatalog(void);
bool SC2_TechTreeSetAbilityAllowed(uint32_t player, cstring_t ability, int32_t command, bool allowed);
bool SC2_TechTreeAbilityIsAllowed(uint32_t player, cstring_t ability, int32_t command);
bool SC2_TechTreeSetRestrictionsEnabled(uint32_t player, bool enabled);
bool SC2_TechTreeRestrictionsEnabled(uint32_t player);
bool SC2_TechTreeSetUpgradeAllowed(uint32_t player,cstring_t id,bool allowed);
bool SC2_TechTreeUpgradeAllowed(uint32_t player,cstring_t id);
bool SC2_TechTreeSetBehaviorAllowed(uint32_t player,cstring_t id,bool allowed);
bool SC2_TechTreeBehaviorAllowed(uint32_t player,cstring_t id);
bool SC2_TechTreeSetRequirementsEnabled(uint32_t player,bool enabled);
bool SC2_TechTreeRequirementsEnabled(uint32_t player);
bool SC2_TechTreeSetSpecificRequirementEnabled(uint32_t player,cstring_t id,bool enabled);
bool SC2_TechTreeSpecificRequirementEnabled(uint32_t player,cstring_t id);
bool SC2_TechTreeSetUnitHelp(uint32_t player,cstring_t id,bool display);
bool SC2_TechTreeUnitHelp(uint32_t player,cstring_t id);
bool SC2_TechTreeSetUnitHelpDefault(uint32_t player,bool display);
bool SC2_TechTreeUnitHelpDefault(uint32_t player);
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
