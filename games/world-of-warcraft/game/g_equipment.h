#ifndef G_EQUIPMENT_H
#define G_EQUIPMENT_H

#include <stdbool.h>
#include <stdint.h>

struct edict_s;

typedef struct {
    uint32_t main;
    uint32_t off;
    uint32_t ranged;
    uint16_t clothing[4];
    uint16_t wear[7];
    uint8_t reinforced_chest; /* one kit, copied back when the item leaves its slot */
} wowWeaponSlots_t;

enum {
    WOW_EQUIP_MAIN,
    WOW_EQUIP_OFF,
    WOW_EQUIP_RANGED,
    WOW_EQUIP_CHEST,
    WOW_EQUIP_LEGS,
    WOW_EQUIP_HANDS,
    WOW_EQUIP_FEET,
    WOW_EQUIP_COUNT
};

uint32_t Wow_GearEntry(wowWeaponSlots_t const *gear, uint32_t slot);
bool Wow_EquipmentAllowed(wowWeaponSlots_t const *gear, uint32_t level, uint32_t class_id);
bool Wow_GearBroken(wowWeaponSlots_t const *gear, uint32_t slot);
uint16_t Wow_GearDurability(uint32_t entry);
bool Wow_RepairEquipment(struct edict_s *player, uint32_t revision);
bool Wow_RepairQuote(struct edict_s *player, uint32_t *price);
void Wow_DamageEquipment(struct edict_s *player);

bool Wow_EquipmentValid(wowWeaponSlots_t const *equipment, uint32_t level);
bool Wow_EquipFromInventory(struct edict_s *player, uint32_t slot, uint32_t destination);
bool Wow_UnequipToInventory(struct edict_s *player, uint32_t destination);

#endif
