#include "shared/test.h"
#include "game/g_wow_local.h"
#include "game/g_proficiency.h"

TEST(wow_proficiency, classic_weapon_subclass_access) {
    T_ASSERT(Wow_WeaponProficient(WOW_CLASS_WARRIOR, 0));
    T_ASSERT(Wow_WeaponProficient(WOW_CLASS_WARRIOR, 18));
    T_ASSERT(!Wow_WeaponProficient(WOW_CLASS_WARRIOR, 19));
    T_ASSERT(Wow_WeaponProficient(WOW_CLASS_PALADIN, 8));
    T_ASSERT(!Wow_WeaponProficient(WOW_CLASS_PALADIN, 15));
    T_ASSERT(Wow_WeaponProficient(WOW_CLASS_MAGE, 7));
    T_ASSERT(!Wow_WeaponProficient(WOW_CLASS_MAGE, 8));
    T_ASSERT(Wow_WeaponProficient(WOW_CLASS_MAGE, 19));
    T_ASSERT(!Wow_WeaponProficient(WOW_CLASS_MAGE, 20));
    T_ASSERT(!Wow_WeaponProficient(0, 7));
    T_ASSERT(!Wow_WeaponProficient(WOW_CLASS_WARRIOR, UINT32_MAX));
}

TEST(wow_proficiency, classic_dual_wield_levels) {
    T_ASSERT(!Wow_CanDualWield(WOW_CLASS_WARRIOR, 19));
    T_ASSERT(Wow_CanDualWield(WOW_CLASS_WARRIOR, 20));
    T_ASSERT(!Wow_CanDualWield(4, 9));
    T_ASSERT(Wow_CanDualWield(4, 10));
    T_ASSERT(!Wow_CanDualWield(3, 19));
    T_ASSERT(Wow_CanDualWield(3, 20));
    T_ASSERT(!Wow_CanDualWield(WOW_CLASS_PALADIN, 60));
    T_ASSERT(!Wow_CanDualWield(WOW_CLASS_MAGE, 60));
}

TEST(wow_proficiency, checks_weapon_class_level_and_offhand_permission) {
    wowWeapon_t weapon = { .subclass = 7, .inventory_type = 13, .required_level = 5, .allowable_class = -1 };
    wowWeaponUse_t use = { .weapon = &weapon, .class_id = WOW_CLASS_MAGE, .level = 5 };
    T_ASSERT(Wow_WeaponUseAllowed(&use));
    use.level = 4;
    T_ASSERT(!Wow_WeaponUseAllowed(&use));
    use.level = 20; use.offhand = true;
    T_ASSERT(!Wow_WeaponUseAllowed(&use));
    use.class_id = WOW_CLASS_WARRIOR;
    T_ASSERT(Wow_WeaponUseAllowed(&use));
    weapon.allowable_class = 1 << (WOW_CLASS_MAGE - 1);
    T_ASSERT(!Wow_WeaponUseAllowed(&use));
    use.class_id = WOW_CLASS_MAGE; use.offhand = false;
    T_ASSERT(Wow_WeaponUseAllowed(&use));

    weapon.subclass = 6; weapon.allowable_class = -1; weapon.required_level = 1;
    use.class_id = WOW_CLASS_PALADIN; use.level = 19;
    T_ASSERT(!Wow_WeaponUseAllowed(&use));
    use.level = 20;
    T_ASSERT(Wow_WeaponUseAllowed(&use));
}
