#ifndef SC2_COMBAT_BEHAVIOR_H
#define SC2_COMBAT_BEHAVIOR_H

#include "../g_sc2_local.h"

bool SC2_CombatBehaviorRuntimeValid(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime);
bool SC2_CombatBehaviorRuntimeCanApply(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime);
bool SC2_CombatBehaviorRuntimeCanRemove(edict_t const *unit,sc2UnitBehaviorRuntime_t const *runtime);
void SC2_CombatBehaviorApplyUnit(edict_t *unit,cstring_t link);
void SC2_CombatBehaviorRemoveUnit(edict_t *unit,cstring_t link);
void SC2_CombatBehaviorRunEffect(edict_t *unit,sc2UnitBehaviorRuntime_t const *runtime,
                                 cstring_t effect_id,uint32_t due);
void SC2_CombatBehaviorTick(void);
void SC2_CombatBehaviorReset(void);

#endif
