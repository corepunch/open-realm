#include "g_attributes.h"
#include "g_attribute_data.h"
#include <stddef.h>

static bool Wow_ClassSupported(uint32_t class_id) {
    return class_id == 1 || class_id == 2 || class_id == 3 || class_id == 4 ||
        class_id == 5 || class_id == 7 || class_id == 8 || class_id == 9 || class_id == 11;
}

static uint32_t Wow_StaminaHealthBonus(uint32_t stamina) {
    return stamina <= 20 ? stamina : 20 + (stamina - 20) * 10;
}

static uint32_t Wow_IntellectManaBonus(uint32_t intellect) {
    return intellect <= 20 ? intellect : 20 + (intellect - 20) * 15;
}

bool Wow_DeriveAttributes(wowAttributes_t *attrs, uint32_t class_id, uint32_t level) {
    uint32_t ap;
    if (!attrs || !Wow_ClassSupported(class_id) || level < 1 || level > 60) return false;
    attrs->derived.max_health = (uint32_t)attrs->base.base_health + Wow_StaminaHealthBonus(attrs->base.stamina);
    attrs->derived.max_mana = attrs->base.base_mana
        ? (uint32_t)attrs->base.base_mana + Wow_IntellectManaBonus(attrs->base.intellect) : 0;
    switch (class_id) {
    case 1: case 2:
        ap = level * 3 + attrs->base.strength * 2;
        ap = ap > 20 ? ap - 20 : 0;
        break;
    case 3: case 4:
        ap = level * 2 + attrs->base.strength + attrs->base.agility;
        ap = ap > 20 ? ap - 20 : 0;
        break;
    case 7:
        ap = level * 2 + attrs->base.strength * 2;
        ap = ap > 20 ? ap - 20 : 0;
        break;
    case 11:
        ap = level * 3 + attrs->base.strength * 2;
        ap = ap > 20 ? ap - 20 : 0;
        break;
    default:
        ap = attrs->base.strength > 10 ? attrs->base.strength - 10 : 0;
        break;
    }
    attrs->derived.melee_attack_power = ap;
    return true;
}

bool Wow_AttributesFor(uint32_t race_id, uint32_t class_id, uint32_t level, wowAttributes_t *out) {
    int32_t combo;
    uint8_t const *stats;
    uint16_t const *base;
    if (!out || race_id < 1 || race_id > 8 || class_id > 11 || level < 1 || level > 60) return false;
    combo = wow_combo_index[race_id][class_id];
    if (combo < 0) return false;
    stats = wow_primary[combo][level - 1];
    base = wow_class_base[class_id][level - 1];
    out->base.strength = stats[0];
    out->base.agility = stats[1];
    out->base.stamina = stats[2];
    out->base.intellect = stats[3];
    out->base.spirit = stats[4];
    out->base.base_health = base[0];
    out->base.base_mana = base[1];
    return Wow_DeriveAttributes(out, class_id, level);
}
