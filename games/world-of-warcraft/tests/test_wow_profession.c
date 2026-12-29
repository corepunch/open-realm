#include "test.h"
#include "game/g_crafting.h"

TEST(wow_profession, initial_first_aid_state_is_valid) {
    wowProfessionState_t state = Wow_ProfessionInitialState();
    T_ASSERT(Wow_ProfessionStateValid(&state));
    T_EQ(state.skill, 1);
    T_EQ(state.cap, 75);
    T_EQ(state.flags, WOW_PROFESSION_KNOWN_LINEN);
}

TEST(wow_profession, saved_state_rejects_invalid_skill_cap_and_recipe_bits) {
    wowProfessionState_t state = {1, 75, WOW_PROFESSION_KNOWN_LINEN};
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
    state.skill = 49;
    state.cap = 150;
    T_ASSERT(!Wow_ProfessionStateValid(&state));
    state.skill = 50;
    T_ASSERT(Wow_ProfessionStateValid(&state));
}

TEST(wow_profession, curated_recipe_skill_gates_are_present) {
    T_EQ(Wow_RecipeCount(), 2);
    wowRecipe_t const *linen = Wow_Recipe(0);
    wowRecipe_t const *heavy = Wow_Recipe(1);
    T_ASSERT(linen && heavy);
    T_EQ(linen->spell, 3275);
    T_EQ(linen->required_skill, 1);
    T_EQ(heavy->spell, 3276);
    T_EQ(heavy->required_skill, 40);
}
