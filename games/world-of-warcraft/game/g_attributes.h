#ifndef G_ATTRIBUTES_H
#define G_ATTRIBUTES_H

#include <stdbool.h>
#include <stdint.h>

typedef struct wowBaseAttributes_s {
    uint16_t strength, agility, stamina, intellect, spirit;
    uint16_t base_health, base_mana;
} wowBaseAttributes_t;

typedef struct wowDerivedAttributes_s {
    uint32_t max_health, max_mana, melee_attack_power;
} wowDerivedAttributes_t;

typedef struct wowAttributes_s {
    wowBaseAttributes_t base;
    wowDerivedAttributes_t derived;
} wowAttributes_t;

bool Wow_AttributesFor(uint32_t race_id, uint32_t class_id, uint32_t level, wowAttributes_t *out);
bool Wow_DeriveAttributes(wowAttributes_t *attrs, uint32_t class_id, uint32_t level);

#endif
