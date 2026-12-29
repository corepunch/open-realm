#ifndef G_WOW_CRAFTING_H
#define G_WOW_CRAFTING_H

#include <stdbool.h>
#include <stdint.h>

struct edict_s;

enum {
    WOW_PROFESSION_KNOWN_LINEN = 1u << 0,
    WOW_PROFESSION_KNOWN_HEAVY_LINEN = 1u << 1
};

/* Compact persistent First Aid progress, stored on the owning client. */
typedef struct {
    uint8_t skill;
    uint8_t cap;
    uint8_t flags;
} wowProfessionState_t;

typedef struct {
    uint8_t skill;
    uint8_t cap;
    bool can_train;
    bool can_learn_heavy_linen;
    uint16_t journeyman_cost_copper;
    uint16_t heavy_linen_cost_copper;
} wowProfessionInfo_t;

typedef struct {
    uint32_t spell, reagent, reagent_count, result, result_count;
    uint8_t required_skill, yellow, green, gray, known_flag;
    char const *name;
    char const *icon;
} wowRecipe_t;

wowProfessionState_t Wow_ProfessionInitialState(void);
bool Wow_ProfessionStateValid(wowProfessionState_t const *state);
wowProfessionInfo_t Wow_ProfessionInfo(struct edict_s const *player);
bool Wow_ProfessionTrain(struct edict_s *player);
bool Wow_ProfessionLearnRecipe(struct edict_s *player, uint32_t spell);

uint32_t Wow_RecipeCount(void);
wowRecipe_t const *Wow_Recipe(uint32_t index);
bool Wow_Craft(struct edict_s *player, uint32_t spell);

#endif
