#ifndef G_EQUIPMENT_H
#define G_EQUIPMENT_H

#include <stdbool.h>
#include <stdint.h>

struct edict_s;

typedef struct {
    uint32_t main;
    uint32_t off;
    uint32_t ranged;
} wowWeaponSlots_t;

enum {
    WOW_EQUIP_MAIN,
    WOW_EQUIP_OFF,
    WOW_EQUIP_RANGED
};

bool Wow_EquipmentValid(wowWeaponSlots_t const *equipment, uint32_t level);
bool Wow_EquipFromInventory(struct edict_s *player, uint32_t slot, uint32_t destination);
bool Wow_UnequipToInventory(struct edict_s *player, uint32_t destination);

#endif
