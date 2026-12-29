#ifndef WOW_R_EQUIPMENT_H
#define WOW_R_EQUIPMENT_H

#include "r_m2_format.h"
#include <string.h>

static inline int M2_EquipmentSocket(char const *name) {
    if (!name) return -1;
    if (!strcmp(name, "HandLeft")) return M2_ATTACH_HAND_LEFT;
    if (!strcmp(name, "Shield")) return M2_ATTACH_SHIELD;
    return -1;
}

#endif
