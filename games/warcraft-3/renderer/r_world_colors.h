#ifndef WC3_R_WORLD_COLORS_H
#define WC3_R_WORLD_COLORS_H

#include "renderer/r_local.h"
#include "common/mapinfo.h"
#include "games/warcraft-3/common/minimap.h"
#include <ctype.h>

/* Map-local palette, never sent back as ownership or saved as simulation state.
 * MAX_TEAMS is the sentinel for a missing/invalid lookup, not a texture slot. */
typedef struct {
    uint8_t player, ally, enemy;
    bool active;
} wc3WorldColors_t;
extern wc3WorldColors_t r_wc3WorldColors;

static inline uint8_t WC3_WorldTextureIndex(char const *value) {
    unsigned index = 0;
    if (!value) return MAX_TEAMS;
    while (isspace((unsigned char)*value)) ++value;
    if (*value < '0' || *value > '9') return MAX_TEAMS;
    do {
        index = 10 * index + (unsigned)(*value++ - '0');
        if (index >= MAX_TEAMS) return MAX_TEAMS;
    } while (*value >= '0' && *value <= '9');
    while (isspace((unsigned char)*value)) ++value;
    return *value ? MAX_TEAMS : (uint8_t)index;
}

#endif
