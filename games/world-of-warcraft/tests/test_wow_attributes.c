#include "shared/test.h"
#include "game/g_attributes.h"

TEST(wow_attributes, vanilla_tables_cover_supported_race_class_pairs) {
    wowAttributes_t attrs;
    uint32_t const pairs[][2] = {
        { 1, 1 }, { 1, 2 }, { 1, 4 }, { 1, 5 }, { 1, 8 }, { 1, 9 },
        { 2, 1 }, { 2, 3 }, { 2, 4 }, { 2, 7 }, { 2, 9 },
        { 3, 1 }, { 3, 2 }, { 3, 3 }, { 3, 4 }, { 3, 5 },
        { 4, 1 }, { 4, 3 }, { 4, 4 }, { 4, 5 }, { 4, 11 },
        { 5, 1 }, { 5, 4 }, { 5, 5 }, { 5, 8 }, { 5, 9 },
        { 6, 1 }, { 6, 3 }, { 6, 7 }, { 6, 11 },
        { 7, 1 }, { 7, 4 }, { 7, 8 }, { 7, 9 },
        { 8, 1 }, { 8, 3 }, { 8, 4 }, { 8, 5 }, { 8, 7 }, { 8, 8 }
    };
    for (uint32_t i = 0; i < sizeof(pairs) / sizeof(pairs[0]); ++i)
        T_ASSERT(Wow_AttributesFor(pairs[i][0], pairs[i][1], 1, &attrs));
    T_ASSERT(!Wow_AttributesFor(1, 7, 1, &attrs));
    T_ASSERT(!Wow_AttributesFor(9, 1, 1, &attrs));
    T_ASSERT(!Wow_AttributesFor(1, 1, 0, &attrs));
    T_ASSERT(!Wow_AttributesFor(1, 1, 61, &attrs));
    T_ASSERT(!Wow_AttributesFor(1, 1, 1, NULL));
}

TEST(wow_attributes, human_warrior_uses_vanilla_level_one_and_sixty_rows) {
    wowAttributes_t attrs;
    T_ASSERT(Wow_AttributesFor(1, 1, 1, &attrs));
    T_EQ(attrs.base.strength, 23); T_EQ(attrs.base.agility, 20);
    T_EQ(attrs.base.stamina, 22); T_EQ(attrs.base.intellect, 20); T_EQ(attrs.base.spirit, 21);
    T_EQ(attrs.base.base_health, 20); T_EQ(attrs.base.base_mana, 0);
    T_EQ(attrs.derived.max_health, 60); T_EQ(attrs.derived.max_mana, 0);
    T_EQ(attrs.derived.melee_attack_power, 29);
    T_ASSERT(Wow_AttributesFor(1, 1, 60, &attrs));
    T_EQ(attrs.base.strength, 120); T_EQ(attrs.base.stamina, 110);
    T_EQ(attrs.base.base_health, 1689); T_EQ(attrs.derived.max_health, 2609);
    T_EQ(attrs.derived.melee_attack_power, 400);
}

TEST(wow_attributes, mage_mana_and_derived_values_use_class_level_data) {
    wowAttributes_t attrs;
    T_ASSERT(Wow_AttributesFor(1, 8, 1, &attrs));
    T_EQ(attrs.base.base_health, 31); T_EQ(attrs.base.base_mana, 100);
    T_EQ(attrs.derived.max_health, 51); T_EQ(attrs.derived.max_mana, 165);
    T_EQ(attrs.derived.melee_attack_power, 10);
    T_ASSERT(Wow_AttributesFor(1, 8, 60, &attrs));
    T_EQ(attrs.base.base_health, 1360); T_EQ(attrs.base.base_mana, 1273);
    T_EQ(attrs.derived.max_health, 1630); T_EQ(attrs.derived.max_mana, 2868);
    T_EQ(attrs.derived.melee_attack_power, 20);
}

TEST(wow_attributes, orc_warrior_uses_racial_level_table) {
    wowAttributes_t attrs;
    T_ASSERT(Wow_AttributesFor(2, 1, 1, &attrs));
    T_EQ(attrs.base.strength, 26); T_EQ(attrs.base.agility, 17);
    T_EQ(attrs.base.stamina, 24); T_EQ(attrs.base.intellect, 17); T_EQ(attrs.base.spirit, 23);
    T_EQ(attrs.derived.max_health, 80);
    T_EQ(attrs.derived.melee_attack_power, 35);
}

TEST(wow_attributes, derive_recomputes_after_permanent_bonus_stats) {
    wowAttributes_t attrs;
    T_ASSERT(Wow_AttributesFor(1, 1, 1, &attrs));
    attrs.base.stamina += 10;
    attrs.base.strength += 2;
    T_ASSERT(Wow_DeriveAttributes(&attrs, 1, 1));
    T_EQ(attrs.derived.max_health, 160);
    T_EQ(attrs.derived.melee_attack_power, 33);
    T_ASSERT(!Wow_DeriveAttributes(NULL, 1, 1));
    T_ASSERT(!Wow_DeriveAttributes(&attrs, 1, 61));
}
