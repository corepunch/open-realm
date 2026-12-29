#include "g_wow_local.h"
#include "g_proficiency.h"

bool Wow_WeaponProficient(uint32_t class_id, uint32_t subclass) {
    uint32_t allowed = 0;
    switch (class_id) {
    case 11: /* Druid */
        allowed = (1u << 4) | (1u << 5) | (1u << 10) | (1u << 13) | (1u << 15);
        break;
    case 3: /* Hunter */
        allowed = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 6) |
            (1u << 7) | (1u << 8) | (1u << 10) | (1u << 13) | (1u << 15) |
            (1u << 16) | (1u << 18);
        break;
    case WOW_CLASS_MAGE:
        allowed = (1u << 7) | (1u << 10) | (1u << 15) | (1u << 19);
        break;
    case WOW_CLASS_PALADIN:
        allowed = (1u << 0) | (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6) |
            (1u << 7) | (1u << 8);
        break;
    case 5: /* Priest */
        allowed = (1u << 4) | (1u << 10) | (1u << 15) | (1u << 19);
        break;
    case 4: /* Rogue */
        allowed = (1u << 2) | (1u << 3) | (1u << 4) | (1u << 7) | (1u << 13) |
            (1u << 15) | (1u << 16) | (1u << 18);
        break;
    case 7: /* Shaman */
        allowed = (1u << 0) | (1u << 1) | (1u << 4) | (1u << 5) | (1u << 10) |
            (1u << 13) | (1u << 15);
        break;
    case 9: /* Warlock */
        allowed = (1u << 7) | (1u << 10) | (1u << 15) | (1u << 19);
        break;
    case WOW_CLASS_WARRIOR:
        allowed = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) |
            (1u << 5) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 10) |
            (1u << 13) | (1u << 15) | (1u << 16) | (1u << 18);
        break;
    default:
        return false;
    }
    return subclass < 32 && (allowed & (1u << subclass)) != 0;
}

bool Wow_CanDualWield(uint32_t class_id, uint32_t level) {
    if (class_id == 4) return level >= 10; /* Rogue */
    if (class_id == 3 || class_id == WOW_CLASS_WARRIOR) return level >= 20;
    return false;
}

bool Wow_WeaponUseAllowed(wowWeaponUse_t const *use) {
    wowWeapon_t const *weapon;
    if (!use || !(weapon = use->weapon) || !use->class_id ||
        weapon->required_level > use->level || !Wow_WeaponProficient(use->class_id, weapon->subclass))
        return false;
    if (weapon->subclass == 6 && use->level < 20) return false;
    if (weapon->allowable_class != -1) {
        if (weapon->allowable_class <= 0 || use->class_id > 32 ||
            !((uint32_t)weapon->allowable_class & (1u << (use->class_id - 1)))) return false;
    }
    if (use->offhand && (!Wow_CanDualWield(use->class_id, use->level) ||
        (weapon->inventory_type != 13 && weapon->inventory_type != 22) ||
        weapon->inventory_type == 17)) return false;
    return true;
}
