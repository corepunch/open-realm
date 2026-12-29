#ifndef SC2_ABILITY_TOGGLE_H
#define SC2_ABILITY_TOGGLE_H

#include "../g_sc2_local.h"

bool SC2_AbilityToggleCommandSupported(edict_t const *unit,cstring_t ability_id,cstring_t command);
bool SC2_AbilityToggleCommandEnabled(edict_t const *unit,cstring_t ability_id,cstring_t command);
bool SC2_AbilityToggleCommand(edict_t *unit,cstring_t ability_id,cstring_t command);

#endif
