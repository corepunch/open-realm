#ifndef G_PROFICIENCY_H
#define G_PROFICIENCY_H

#include <stdbool.h>
#include <stdint.h>

struct wowWeapon_s;

typedef struct {
    struct wowWeapon_s const *weapon;
    uint32_t class_id;
    uint32_t level;
    bool offhand;
} wowWeaponUse_t;

bool Wow_WeaponProficient(uint32_t class_id, uint32_t subclass);
bool Wow_CanDualWield(uint32_t class_id, uint32_t level);
bool Wow_WeaponUseAllowed(wowWeaponUse_t const *use);

#endif
