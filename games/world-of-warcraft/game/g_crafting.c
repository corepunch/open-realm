#include "g_wow_local.h"
#include "g_crafting.h"
#include <stdlib.h>
#include <string.h>

enum {
    WOW_FIRST_AID_APPRENTICE_CAP = 75, WOW_FIRST_AID_JOURNEYMAN_CAP = 150,
    WOW_FIRST_AID_EXPERT_CAP = 225, WOW_TRADE_SKILL_CAP = 75
};

static wowRecipe_t const recipes[] = {
    { .spell = 3275, .reagent = 2589, .reagent_count = 1, .result = 1251, .result_count = 1,
      .required_skill = 1, .yellow = 30, .green = 45, .gray = 60, .known_flag = WOW_PROFESSION_KNOWN_LINEN,
      .profession = WOW_PROFESSION_FIRST_AID, .name = "Linen Bandage",
      .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 3276, .reagent = 2589, .reagent_count = 2, .result = 2581, .result_count = 1,
      .required_skill = 40, .yellow = 50, .green = 75, .gray = 100, .known_flag = WOW_PROFESSION_KNOWN_HEAVY_LINEN,
      .training_cost = WOW_FA_HEAVY_LINEN_COST, .profession = WOW_PROFESSION_FIRST_AID,
      .name = "Heavy Linen Bandage", .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 3277, .reagent = 2592, .reagent_count = 1, .result = 3530, .result_count = 1,
      .required_skill = 50, .yellow = 75, .green = 100, .gray = 125, .known_flag = WOW_PROFESSION_KNOWN_WOOL,
      .profession = WOW_PROFESSION_FIRST_AID, .name = "Wool Bandage",
      .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 3278, .reagent = 2592, .reagent_count = 2, .result = 3531, .result_count = 1,
      .required_skill = 75, .yellow = 100, .green = 125, .gray = 150, .known_flag = WOW_PROFESSION_KNOWN_HEAVY_WOOL,
      .training_cost = WOW_FA_HEAVY_WOOL_COST, .profession = WOW_PROFESSION_FIRST_AID,
      .name = "Heavy Wool Bandage", .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 7928, .reagent = 4306, .reagent_count = 1, .result = 6450, .result_count = 1,
      .required_skill = 100, .yellow = 115, .green = 130, .gray = 150, .known_flag = WOW_PROFESSION_KNOWN_SILK,
      .profession = WOW_PROFESSION_FIRST_AID, .name = "Silk Bandage",
      .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 7929, .reagent = 4306, .reagent_count = 2, .result = 6451, .result_count = 1,
      .required_skill = 125, .yellow = 140, .green = 155, .gray = 170, .known_flag = WOW_PROFESSION_KNOWN_HEAVY_SILK,
      .training_cost = WOW_FA_HEAVY_SILK_COST, .profession = WOW_PROFESSION_FIRST_AID,
      .name = "Heavy Silk Bandage", .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 10838, .reagent = 4338, .reagent_count = 1, .result = 8544, .result_count = 1,
      .required_skill = 150, .yellow = 170, .green = 190, .gray = 210, .known_flag = WOW_PROFESSION_KNOWN_MAGEWEAVE,
      .profession = WOW_PROFESSION_FIRST_AID, .name = "Mageweave Bandage",
      .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 10839, .reagent = 4338, .reagent_count = 2, .result = 8545, .result_count = 1,
      .required_skill = 210, .yellow = 225, .green = 240, .gray = 255,
      .known_flag = WOW_PROFESSION_KNOWN_HEAVY_MAGEWEAVE,
      .training_cost = WOW_FA_HEAVY_MAGEWEAVE_COST, .profession = WOW_PROFESSION_FIRST_AID,
      .name = "Heavy Mageweave Bandage", .icon = "Interface\\Icons\\INV_Misc_Bandage_18.blp" },
    { .spell = 2149, .reagent = 2318, .reagent_count = 3, .result = 2302, .result_count = 1,
      .required_skill = 1, .yellow = 30, .green = 45, .gray = 60,
      .known_flag = WOW_PROFESSION_KNOWN_LEATHER_BOOTS, .profession = WOW_PROFESSION_LEATHERWORKING,
      .name = "Handstitched Leather Boots", .icon = "Interface\\Icons\\INV_Boots_05.blp" },
    { .spell = 2152, .reagent = 2318, .reagent_count = 1, .result = 2304, .result_count = 1,
      .required_skill = 1, .yellow = 25, .green = 40, .gray = 55,
      .known_flag = WOW_PROFESSION_KNOWN_ARMOR_KIT, .training_cost = WOW_LW_ARMOR_KIT_COST,
      .profession = WOW_PROFESSION_LEATHERWORKING, .name = "Light Armor Kit",
      .icon = "Interface\\Icons\\INV_Misc_ArmorKit_17.blp" }
};

uint32_t Wow_RecipeCount(void) { return sizeof(recipes) / sizeof(*recipes); }
wowRecipe_t const *Wow_Recipe(uint32_t index) { return index < Wow_RecipeCount() ? &recipes[index] : NULL; }
wowRecipe_t const *Wow_RecipeBySpell(uint32_t spell) {
    FOR_LOOP(i, Wow_RecipeCount()) if (recipes[i].spell == spell) return &recipes[i];
    return NULL;
}

wowProfessionState_t Wow_ProfessionInitialState(void) {
    return (wowProfessionState_t){ .skill = 1, .cap = WOW_FIRST_AID_APPRENTICE_CAP,
        .skinning = 0, .leatherworking = 0, .flags = WOW_PROFESSION_KNOWN_LINEN,
        .trade_flags = 0 };
}

/* Validate recipe requirements against the same table used by the trainer. */
bool Wow_ProfessionStateValid(wowProfessionState_t const *state) {
    if (!state || !state->skill || state->skill > state->cap || !(state->flags & WOW_PROFESSION_KNOWN_LINEN) ||
        (state->cap != 75 && state->cap != 150 && state->cap != 225) ||
        (state->cap == 150 && state->skill < WOW_FA_JOURNEYMAN_SKILL) ||
        (state->cap == 225 && state->skill < WOW_FA_EXPERT_SKILL) ||
        state->skinning > WOW_TRADE_SKILL_CAP || state->leatherworking > WOW_TRADE_SKILL_CAP ||
        (state->trade_flags & ~(WOW_PROFESSION_KNOWN_LEATHER_BOOTS | WOW_PROFESSION_KNOWN_ARMOR_KIT)) ||
        (state->leatherworking && !(state->trade_flags & WOW_PROFESSION_KNOWN_LEATHER_BOOTS))) return false;
    FOR_LOOP(i, Wow_RecipeCount()) {
        wowRecipe_t const *recipe = Wow_Recipe(i);
        uint8_t skill = recipe->profession == WOW_PROFESSION_FIRST_AID ? state->skill : state->leatherworking;
        if (Wow_RecipeKnown(state, recipe) && skill < recipe->required_skill) return false;
    }
    return true;
}

static bool Wow_ProfessionPlayerReady(edict_t *player, wowClient_t **out_client, wowEntityLocal_t **out_local) {
    if (!player || !player->client) return false;
    wowClient_t *client = (wowClient_t *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!local || local->dead || !local->health || !client->crafting_open ||
        !Wow_ProfessionStateValid(&client->profession)) return false;
    if (out_client) *out_client = client;
    if (out_local) *out_local = local;
    return true;
}

bool Wow_RecipeKnown(wowProfessionState_t const *state, wowRecipe_t const *recipe) {
    if (!state || !recipe || recipe->profession > WOW_PROFESSION_LEATHERWORKING) return false;
    return recipe->profession == WOW_PROFESSION_FIRST_AID ? state->flags & recipe->known_flag :
        state->trade_flags & recipe->known_flag;
}

static uint8_t Wow_ProfessionSkill(wowProfessionState_t const *state, wowProfession_t profession) {
    if (profession == WOW_PROFESSION_SKINNING) return state->skinning;
    if (profession == WOW_PROFESSION_LEATHERWORKING) return state->leatherworking;
    return state->skill;
}

bool Wow_ProfessionGain(wowProfessionState_t *state, wowProfession_t profession, uint8_t yellow,
                        uint8_t green, uint8_t gray, uint32_t roll) {
    if (!Wow_ProfessionStateValid(state) || roll > 99 || profession < WOW_PROFESSION_FIRST_AID ||
        profession > WOW_PROFESSION_LEATHERWORKING) return false;
    uint8_t *skill = profession == WOW_PROFESSION_SKINNING ? &state->skinning :
        profession == WOW_PROFESSION_LEATHERWORKING ? &state->leatherworking : &state->skill;
    uint8_t cap = profession == WOW_PROFESSION_FIRST_AID ? state->cap : WOW_TRADE_SKILL_CAP;
    if (!*skill) return false;
    if (*skill >= cap || *skill >= gray || (*skill >= yellow && roll >= (*skill < green ? 75 : 25))) return false;
    ++*skill;
    return true;
}

bool Wow_SkinningCanGather(wowProfessionState_t const *state, uint32_t creature_level) {
    return Wow_ProfessionStateValid(state) && state->skinning && creature_level &&
        creature_level <= 10 + state->skinning / 10;
}

bool Wow_ProfessionTrainTrade(edict_t *player, wowProfession_t profession) {
    wowClient_t *client; wowEntityLocal_t *local;
    if (!Wow_ProfessionPlayerReady(player, &client, &local)) return false;
    if (profession == WOW_PROFESSION_SKINNING || profession == WOW_PROFESSION_LEATHERWORKING) {
        uint8_t *skill = profession == WOW_PROFESSION_SKINNING ? &client->profession.skinning :
            &client->profession.leatherworking;
        if (*skill || player->client->ps.stats[WOW_STAT_LEVEL] < WOW_TRADE_APPRENTICE_LEVEL ||
            local->copper < WOW_TRADE_APPRENTICE_COST) return false;
        local->copper -= WOW_TRADE_APPRENTICE_COST; *skill = 1;
        if (profession == WOW_PROFESSION_LEATHERWORKING)
            client->profession.trade_flags |= WOW_PROFESSION_KNOWN_LEATHER_BOOTS;
        return true;
    }
    if (profession != WOW_PROFESSION_FIRST_AID || client->profession.cap == WOW_FIRST_AID_EXPERT_CAP) return false;
    bool expert = client->profession.cap == WOW_FIRST_AID_JOURNEYMAN_CAP;
    uint32_t cost = expert ? WOW_FA_EXPERT_COST : WOW_FA_JOURNEYMAN_COST;
    if (player->client->ps.stats[WOW_STAT_LEVEL] < (expert ? WOW_FA_EXPERT_LEVEL : WOW_FA_JOURNEYMAN_LEVEL) ||
        client->profession.skill < (expert ? WOW_FA_EXPERT_SKILL : WOW_FA_JOURNEYMAN_SKILL) ||
        local->copper < cost) return false;
    local->copper -= cost;
    client->profession.cap = expert ? WOW_FIRST_AID_EXPERT_CAP : WOW_FIRST_AID_JOURNEYMAN_CAP;
    return true;
}

bool Wow_ProfessionLearnRecipe(edict_t *player, uint32_t spell) {
    wowClient_t *client; wowEntityLocal_t *local;
    wowRecipe_t const *recipe = Wow_RecipeBySpell(spell);
    if (!recipe || !Wow_ProfessionPlayerReady(player, &client, &local) ||
        Wow_RecipeKnown(&client->profession, recipe) ||
        Wow_ProfessionSkill(&client->profession, recipe->profession) < recipe->required_skill ||
        local->copper < recipe->training_cost) return false;
    local->copper -= recipe->training_cost;
    if (recipe->profession == WOW_PROFESSION_FIRST_AID) client->profession.flags |= recipe->known_flag;
    else client->profession.trade_flags |= recipe->known_flag;
    return true;
}

static bool Wow_PrepareCraft(edict_t const *player, uint32_t spell, wowHudIcon_t *slots,
                             wowRecipe_t const **out_recipe) {
    if (!player || !player->client) return false;
    wowClient_t const *client = (wowClient_t const *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal((edict_t *)player);
    wowRecipe_t const *recipe = Wow_RecipeBySpell(spell);
    if (!local || local->dead || !local->health || !client->crafting_open ||
        !Wow_ProfessionStateValid(&client->profession) || !recipe ||
        !Wow_RecipeKnown(&client->profession, recipe) ||
        Wow_ProfessionSkill(&client->profession, recipe->profession) < recipe->required_skill) return false;
    memcpy(slots, client->inventory, sizeof(client->inventory));
    uint32_t need = recipe->reagent_count;
    FOR_LOOP(i, WOW_UI_INVENTORY_SLOTS) {
        if (slots[i].item_id != recipe->reagent || !slots[i].count) continue;
        uint32_t count = MIN(need, slots[i].count);
        if (!Wow_StorageRemove(slots, WOW_UI_INVENTORY_SLOTS, i, count)) return false;
        need -= count;
        if (!need) break;
    }
    if (need) return false;
    wowHudIcon_t output = {0};
    snprintf(output.icon, sizeof(output.icon), "%s", recipe->icon);
    snprintf(output.name, sizeof(output.name), "%s", recipe->name);
    output.item_id = recipe->result; output.count = recipe->result_count;
    if (!Wow_StorageAdd(slots, WOW_UI_INVENTORY_SLOTS, &output)) return false;
    *out_recipe = recipe;
    return true;
}

bool Wow_CanCraft(edict_t const *player, uint32_t spell) {
    wowHudIcon_t slots[WOW_UI_INVENTORY_SLOTS]; wowRecipe_t const *recipe;
    return Wow_PrepareCraft(player, spell, slots, &recipe);
}

bool Wow_Craft(edict_t *player, uint32_t spell) {
    wowClient_t *client; wowEntityLocal_t *local; wowRecipe_t const *recipe;
    wowHudIcon_t slots[WOW_UI_INVENTORY_SLOTS];
    if (!Wow_ProfessionPlayerReady(player, &client, &local) ||
        !Wow_PrepareCraft(player, spell, slots, &recipe)) return false;
    memcpy(client->inventory, slots, sizeof(slots));
    Wow_ProfessionGain(&client->profession, recipe->profession, recipe->yellow,
                       recipe->green, recipe->gray, rand() % 100);
    return true;
}
