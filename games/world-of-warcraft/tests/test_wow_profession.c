#include "test.h"
#include "game/g_crafting.h"

TEST(wow_profession, initial_first_aid_state_is_valid) {
    wowProfessionState_t state = Wow_ProfessionInitialState();
    T_ASSERT(Wow_ProfessionStateValid(&state));
    T_EQ(state.skill, 1);
    T_EQ(state.cap, 75);
    T_EQ(state.skinning, 0);
    T_EQ(state.leatherworking, 0);
    T_EQ(state.flags, WOW_PROFESSION_KNOWN_LINEN);
}

TEST(wow_profession, saved_state_rejects_invalid_skill_cap_and_recipe_bits) {
    wowProfessionState_t state = { .skill = 1, .cap = 75, .skinning = 1, .leatherworking = 1,
        .flags = WOW_PROFESSION_KNOWN_LINEN, .trade_flags = WOW_PROFESSION_KNOWN_LEATHER_BOOTS };
    T_ASSERT(Wow_ProfessionStateValid(&state));
    state.skill = 0;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.skill = 76;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.skill = 41;
    state.cap = 100;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.cap = 75;
    state.flags |= 0x80;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.flags = WOW_PROFESSION_KNOWN_LINEN;
    state.flags |= WOW_PROFESSION_KNOWN_HEAVY_LINEN;
    state.skill = 39;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.flags = WOW_PROFESSION_KNOWN_LINEN;
    state.trade_flags = 0x80;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.trade_flags = WOW_PROFESSION_KNOWN_LEATHER_BOOTS;
    state.skill = 49;
    state.cap = 150;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.skill = 50;
    T_ASSERT(Wow_ProfessionStateValid(&state));
}

TEST(wow_profession, curated_recipe_skill_gates_are_present) {
    T_EQ(Wow_RecipeCount(), 10);
    wowRecipe_t const *linen = Wow_Recipe(0);
    wowRecipe_t const *heavy = Wow_Recipe(1);
    T_ASSERT(linen && heavy);
    T_EQ(linen->spell, 3275);
    T_EQ(linen->required_skill, 1);
    T_EQ(heavy->spell, 3276);
    T_EQ(heavy->required_skill, 40);
}

TEST(wow_profession, first_aid_covers_wool_silk_and_mageweave_tiers) {
    uint32_t spells[] = {3277, 3278, 7928, 7929, 10838, 10839};
    T_ASSERT(Wow_RecipeCount() >= 8);
    for (uint32_t n = 0; n < sizeof(spells) / sizeof(*spells); ++n) {
        bool found = false;
        for (uint32_t i = 0; i < Wow_RecipeCount(); ++i)
            if (Wow_Recipe(i)->spell == spells[n]) found = true;
        T_ASSERT(found);
    }
}

TEST(wow_profession, skinning_and_leatherworking_have_real_progression_data) {
    wowProfessionState_t state = Wow_ProfessionInitialState();
    T_EQ(state.skinning, 0);
    T_ASSERT(!Wow_SkinningCanGather(&state, 1));
    T_ASSERT(!Wow_SkinningCanGather(&state, 76));
    wowRecipe_t const *boots = Wow_RecipeBySpell(2149);
    wowRecipe_t const *kit = Wow_RecipeBySpell(2152);
    T_ASSERT(boots && kit);
    T_EQ(boots->result, 2302);
    T_EQ(boots->reagent, 2318);
    T_EQ(kit->result, 2304);
    T_EQ(kit->reagent, 2318);
    T_EQ(boots->reagent_count, 3);
    T_EQ(kit->training_cost, 100);
    T_EQ(WOW_TRADE_APPRENTICE_LEVEL, 5);
    T_EQ(WOW_TRADE_APPRENTICE_COST, 100);
    state.leatherworking = 1;
    state.trade_flags = WOW_PROFESSION_KNOWN_LEATHER_BOOTS;
    T_ASSERT(Wow_RecipeKnown(&state, boots));
    T_ASSERT(!Wow_RecipeKnown(&state, kit));
    T_ASSERT(!Wow_ProfessionGain(&state, (wowProfession_t)-1, 1, 2, 3, 0));
    state.skinning = 1;
    T_ASSERT(Wow_ProfessionGain(&state, WOW_PROFESSION_SKINNING, 2, 4, 6, 0));
    T_EQ(state.skinning, 2);
    T_ASSERT(!Wow_ProfessionGain(&state, WOW_PROFESSION_SKINNING, 1, 1, 1, 0));
}

TEST(wow_profession, skinning_gather_limit_uses_classic_level_formula) {
    wowProfessionState_t state = Wow_ProfessionInitialState();
    T_ASSERT(!Wow_SkinningCanGather(&state, 10));
    state.skinning = 1;
    T_ASSERT(Wow_SkinningCanGather(&state, 10));
    T_ASSERT(!Wow_SkinningCanGather(&state, 11));
    state.skinning = 75;
    T_ASSERT(Wow_SkinningCanGather(&state, 17));
    T_ASSERT(!Wow_SkinningCanGather(&state, 18));
    T_ASSERT(!Wow_SkinningCanGather(&state, 0));
}

TEST(wow_profession, profession_gain_obeys_skill_bands_and_rejects_untrained) {
    wowProfessionState_t state = Wow_ProfessionInitialState();
    T_ASSERT(Wow_ProfessionGain(&state, WOW_PROFESSION_FIRST_AID, 10, 20, 30, 99));
    T_EQ(state.skill, 2);
    state.skill = 10;
    T_ASSERT(Wow_ProfessionGain(&state, WOW_PROFESSION_FIRST_AID, 10, 20, 30, 74));
    T_ASSERT(!Wow_ProfessionGain(&state, WOW_PROFESSION_FIRST_AID, 10, 20, 30, 75));
    state.skill = 20;
    T_ASSERT(Wow_ProfessionGain(&state, WOW_PROFESSION_FIRST_AID, 10, 20, 30, 24));
    T_ASSERT(!Wow_ProfessionGain(&state, WOW_PROFESSION_FIRST_AID, 10, 20, 30, 25));
    state.skill = 30;
    T_ASSERT(!Wow_ProfessionGain(&state, WOW_PROFESSION_FIRST_AID, 10, 20, 30, 0));
    T_ASSERT(!Wow_ProfessionGain(&state, WOW_PROFESSION_SKINNING, 1, 2, 3, 0));
    T_ASSERT(!Wow_ProfessionGain(&state, WOW_PROFESSION_FIRST_AID, 1, 2, 3, 100));
}
