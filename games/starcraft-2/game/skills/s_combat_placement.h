#ifndef SC2_COMBAT_PLACEMENT_H
#define SC2_COMBAT_PLACEMENT_H

#include "../g_sc2_local.h"

bool SC2_CombatFindPlacement(sc2MapObject_t const *object,float x,float y,float range,
                             float *placed_x,float *placed_y);

#endif
