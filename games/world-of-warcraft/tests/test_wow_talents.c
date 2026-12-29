#include "test.h"
#include <string.h>
#include "game/g_wow_local.h"
#include "game/g_talents.h"

TEST(wow_talents, points_start_at_level_ten_and_stop_at_classic_cap) {
    wowTalents_t talents = {0};
    T_EQ(Wow_TalentPoints(&talents, 1), 0);
    T_EQ(Wow_TalentPoints(&talents, 9), 0);
    T_EQ(Wow_TalentPoints(&talents, 10), 1);
    T_EQ(Wow_TalentPoints(&talents, 60), 51);
    T_EQ(Wow_TalentPoints(&talents, 61), 51);
}

TEST(wow_talents, all_nine_classes_have_six_nodes_in_three_tiers) {
    uint32_t const classes[] = {1, 2, 3, 4, 5, 7, 8, 9, 11};
    for (uint32_t c = 0; c < sizeof(classes) / sizeof(classes[0]); ++c) {
        for (uint32_t i = 0; i < WOW_TALENT_NODES; ++i) {
            T_ASSERT(Wow_TalentName(classes[c], i) != NULL);
            T_EQ(Wow_TalentNodeTier(classes[c], i), i / 2);
            T_ASSERT(Wow_TalentNodeMaxRank(classes[c], i) > 0);
            T_ASSERT(Wow_TalentEffectForNode(classes[c], i) != WOW_TALENT_EFFECT_NONE);
        }
        T_ASSERT(Wow_TalentName(classes[c], WOW_TALENT_NODES) == NULL);
    }
}

TEST(wow_talents, enforces_rank_caps_and_tier_point_prerequisites) {
    wowTalents_t talents = {0};
    talents.ranks[0][2] = 1;
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 12));
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 15));
    talents.ranks[0][0] = 5;
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 15));
    talents.ranks[0][2] = 9;
    talents.ranks[0][4] = 1;
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 24));
    talents.ranks[0][2] = 10;
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 25));
    talents.ranks[0][2] = 11;
    T_ASSERT(!Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 60));
}

TEST(wow_talents, each_spec_has_an_independent_rank_budget_and_active_effects) {
    wowTalents_t talents = {0};
    talents.ranks[0][0] = 2;
    talents.ranks[1][1] = 3;
    T_EQ(Wow_TalentPoints(&talents, 10), 0);
    T_EQ(Wow_TalentPointsForSpec(&talents, 10, 0), 0);
    T_EQ(Wow_TalentPointsForSpec(&talents, 10, 1), 0);
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 12));
    T_ASSERT(Wow_TalentsValid(&talents, WOW_CLASS_WARRIOR, 13));
    T_EQ(Wow_TalentEffectForSpec(&talents, WOW_CLASS_WARRIOR, 0, WOW_TALENT_EFFECT_MELEE_CRIT), 2);
    T_EQ(Wow_TalentEffectForSpec(&talents, WOW_CLASS_WARRIOR, 1, WOW_TALENT_EFFECT_MELEE_CRIT), 0);
}

TEST(wow_talents, existing_warrior_and_mage_choices_keep_names) {
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_WARRIOR, 0), "Cruelty") == 0);
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_WARRIOR, 1), "Deflection") == 0);
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_MAGE, 0), "Improved Fireball") == 0);
    T_ASSERT(strcmp(Wow_TalentName(WOW_CLASS_MAGE, 1), "Improved Frostbolt") == 0);
}
