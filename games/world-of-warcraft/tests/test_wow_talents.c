#include "test.h"
#include <string.h>
#include "game/g_wow_local.h"
#include "game/g_talents.h"

TEST(wow_talents, points_start_at_level_ten_and_stop_at_classic_cap) {
    wowTalents_t talents = {{0, 0}};
    T_EQ(Wow_TalentPoints(&talents, 1), 0);
    T_EQ(Wow_TalentPoints(&talents, 9), 0);
    T_EQ(Wow_TalentPoints(&talents, 10), 1);
    T_EQ(Wow_TalentPoints(&talents, 60), 51);
    T_EQ(Wow_TalentPoints(&talents, 61), 51);
}

TEST(wow_talents, validates_rank_budget_and_class_level) {
    wowTalents_t talents = {{0, 0}};
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 10));
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 9));
    T_ASSERT(Wow_TalentsValid(&talents, 3, 20));
    talents.ranks[0] = 2;
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 10));
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 9));
    T_ASSERT(!Wow_TalentsValid(&talents, 3, 20));
    talents.ranks[0] = 5;
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_MAGE, 14));
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_MAGE, 13));
    talents.ranks[1] = 1;
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_MAGE, 14));
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_MAGE, 15));
    talents.ranks[1] = 6;
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_MAGE, 20));
}

TEST(wow_talents, names_match_the_first_tier_class_rows) {
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_WARRIOR, 0), "Cruelty") == 0);
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_WARRIOR, 1), "Deflection") == 0);
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_MAGE, 0), "Improved Fireball") == 0);
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_MAGE, 1), "Improved Frostbolt") == 0);
    T_ASSERT(Wow_TalentName(WOW_CLASS_MAGE, 2) == NULL);
}
