#ifndef G_WOW_CRAFTING_H
#define G_WOW_CRAFTING_H

#include <stdbool.h>
#include <stdint.h>

struct edict_s;

typedef enum {
    WOW_PROFESSION_FIRST_AID,
    WOW_PROFESSION_SKINNING,
    WOW_PROFESSION_LEATHERWORKING
} wowProfession_t;

enum {
    WOW_FA_JOURNEYMAN_SKILL = 50, WOW_FA_JOURNEYMAN_LEVEL = 10, WOW_FA_JOURNEYMAN_COST = 500,
    WOW_FA_EXPERT_SKILL = 125, WOW_FA_EXPERT_LEVEL = 20, WOW_FA_EXPERT_COST = 5000,
    WOW_TRADE_APPRENTICE_LEVEL = 5, WOW_TRADE_APPRENTICE_COST = 100,
    WOW_FA_HEAVY_LINEN_COST = 100, WOW_FA_HEAVY_WOOL_COST = 500,
    WOW_FA_HEAVY_SILK_COST = 500, WOW_FA_HEAVY_MAGEWEAVE_COST = 1000,
    WOW_LW_ARMOR_KIT_COST = 100
};

enum {
    WOW_PROFESSION_KNOWN_LINEN = 1u << 0,
    WOW_PROFESSION_KNOWN_HEAVY_LINEN = 1u << 1,
    WOW_PROFESSION_KNOWN_WOOL = 1u << 2,
    WOW_PROFESSION_KNOWN_HEAVY_WOOL = 1u << 3,
    WOW_PROFESSION_KNOWN_SILK = 1u << 4,
    WOW_PROFESSION_KNOWN_HEAVY_SILK = 1u << 5,
    WOW_PROFESSION_KNOWN_MAGEWEAVE = 1u << 6,
    WOW_PROFESSION_KNOWN_HEAVY_MAGEWEAVE = 1u << 7,
    WOW_PROFESSION_KNOWN_LEATHER_BOOTS = 1u << 0,
    WOW_PROFESSION_KNOWN_ARMOR_KIT = 1u << 1
};

/* Persistent profession skills and learned recipe bits, owned by a WoW client. */
typedef struct {
    uint8_t skill, cap, skinning, leatherworking;
    uint8_t flags, trade_flags;
} wowProfessionState_t;

/* Authored recipe and training rules consumed by UI, validation, and craft completion. */
typedef struct {
    uint16_t spell, reagent, result, training_cost;
    uint8_t reagent_count, result_count;
    uint8_t required_skill, yellow, green, gray, known_flag;
    uint8_t profession;
    char const *name, *icon;
} wowRecipe_t;

wowProfessionState_t Wow_ProfessionInitialState(void);
bool Wow_ProfessionStateValid(wowProfessionState_t const *state);
bool Wow_ProfessionTrainTrade(struct edict_s *player, wowProfession_t profession);
bool Wow_ProfessionLearnRecipe(struct edict_s *player, uint32_t spell);
bool Wow_RecipeKnown(wowProfessionState_t const *state, wowRecipe_t const *recipe);
bool Wow_SkinningCanGather(wowProfessionState_t const *state, uint32_t creature_level);
bool Wow_ProfessionGain(wowProfessionState_t *state, wowProfession_t profession, uint8_t yellow,
                        uint8_t green, uint8_t gray, uint32_t roll_0_99);

uint32_t Wow_RecipeCount(void);
wowRecipe_t const *Wow_Recipe(uint32_t index);
wowRecipe_t const *Wow_RecipeBySpell(uint32_t spell);
bool Wow_CanCraft(struct edict_s const *player, uint32_t spell);
bool Wow_Craft(struct edict_s *player, uint32_t spell);

#endif
