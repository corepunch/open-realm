#include "g_wow_local.h"
#include "g_crafting.h"
#include <stdlib.h>
#include <string.h>

enum { WOW_FIRST_AID_APPRENTICE_CAP = 75, WOW_FIRST_AID_JOURNEYMAN_CAP = 150,
       WOW_JOURNEYMAN_MIN_SKILL = 50, WOW_JOURNEYMAN_MIN_LEVEL = 10,
       WOW_JOURNEYMAN_TRAINING_COST = 500, WOW_HEAVY_LINEN_TRAINING_COST = 100 };

/* Recipe data curated from the installed spell records and verified First Aid
 * leveling references. Thresholds are skill-up colors: orange, yellow, green,
 * then gray. */
static wowRecipe_t const recipes[] = {
    {3275, 2589, 1, 1251, 1, 1, 30, 45, 60, WOW_PROFESSION_KNOWN_LINEN, "Linen Bandage", "Interface\\Icons\\INV_Misc_Bandage_18.blp"},
    {3276, 2589, 2, 2581, 1, 40, 50, 75, 100, WOW_PROFESSION_KNOWN_HEAVY_LINEN, "Heavy Linen Bandage", "Interface\\Icons\\INV_Misc_Bandage_18.blp"},
};

uint32_t Wow_RecipeCount(void) { return sizeof(recipes) / sizeof(recipes[0]); }
wowRecipe_t const *Wow_Recipe(uint32_t index) { return index < Wow_RecipeCount() ? &recipes[index] : NULL; }

wowProfessionState_t Wow_ProfessionInitialState(void) {
    wowProfessionState_t state = {1, WOW_FIRST_AID_APPRENTICE_CAP, WOW_PROFESSION_KNOWN_LINEN};
    return state;
}

bool Wow_ProfessionStateValid(wowProfessionState_t const *state) {
    return state && state->skill >= 1 && state->skill <= state->cap &&
           (state->cap == WOW_FIRST_AID_APPRENTICE_CAP || state->cap == WOW_FIRST_AID_JOURNEYMAN_CAP) &&
           (state->cap != WOW_FIRST_AID_JOURNEYMAN_CAP || state->skill >= WOW_JOURNEYMAN_MIN_SKILL) &&
           !(state->flags & ~(WOW_PROFESSION_KNOWN_LINEN | WOW_PROFESSION_KNOWN_HEAVY_LINEN)) &&
           (state->flags & WOW_PROFESSION_KNOWN_LINEN) &&
           (!(state->flags & WOW_PROFESSION_KNOWN_HEAVY_LINEN) || state->skill >= recipes[1].required_skill);
}

wowProfessionInfo_t Wow_ProfessionInfo(edict_t const *player) {
    wowProfessionInfo_t info = {0};
    if (!player || !player->client) return info;
    wowClient_t const *client = (wowClient_t const *)player->client;
    wowProfessionState_t const *state = &client->profession;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!local || !Wow_ProfessionStateValid(state)) return info;
    info.skill = state->skill;
    info.cap = state->cap;
    info.can_train = state->cap == WOW_FIRST_AID_APPRENTICE_CAP && state->skill >= WOW_JOURNEYMAN_MIN_SKILL &&
                     player->client->ps.stats[WOW_STAT_LEVEL] >= WOW_JOURNEYMAN_MIN_LEVEL &&
                     local->copper >= WOW_JOURNEYMAN_TRAINING_COST;
    info.can_learn_heavy_linen = !(state->flags & WOW_PROFESSION_KNOWN_HEAVY_LINEN) && state->skill >= recipes[1].required_skill &&
                                 local->copper >= WOW_HEAVY_LINEN_TRAINING_COST;
    info.journeyman_cost_copper = WOW_JOURNEYMAN_TRAINING_COST;
    info.heavy_linen_cost_copper = WOW_HEAVY_LINEN_TRAINING_COST;
    return info;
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

bool Wow_ProfessionTrain(edict_t *player) {
    wowClient_t *client;
    wowEntityLocal_t *local;
    if (!Wow_ProfessionPlayerReady(player, &client, &local) || !Wow_ProfessionInfo(player).can_train) return false;
    local->copper -= WOW_JOURNEYMAN_TRAINING_COST;
    client->profession.cap = WOW_FIRST_AID_JOURNEYMAN_CAP;
    return true;
}

bool Wow_ProfessionLearnRecipe(edict_t *player, uint32_t spell) {
    wowClient_t *client;
    wowEntityLocal_t *local;
    if (spell != recipes[1].spell || !Wow_ProfessionPlayerReady(player, &client, &local) ||
        !Wow_ProfessionInfo(player).can_learn_heavy_linen) return false;
    local->copper -= WOW_HEAVY_LINEN_TRAINING_COST;
    client->profession.flags |= WOW_PROFESSION_KNOWN_HEAVY_LINEN;
    return true;
}

static void Wow_ProfessionSkillUp(wowProfessionState_t *state, wowRecipe_t const *recipe) {
    if (state->skill >= state->cap || state->skill >= recipe->gray) return;
    if (state->skill < recipe->yellow || rand() % 100 < (state->skill < recipe->green ? 75 : 25))
        ++state->skill;
}

bool Wow_Craft(edict_t *player, uint32_t spell) {
    wowClient_t *client;
    if (!Wow_ProfessionPlayerReady(player, &client, NULL)) return false;
    wowRecipe_t const *recipe = NULL;
    for (uint32_t i = 0; i < Wow_RecipeCount(); ++i) {
        if (recipes[i].spell == spell) { recipe = &recipes[i]; break; }
    }
    if (!recipe || !(client->profession.flags & recipe->known_flag) || client->profession.skill < recipe->required_skill) return false;

    wowHudIcon_t slots[WOW_UI_INVENTORY_SLOTS], output = {0};
    uint32_t need = recipe->reagent_count;
    memcpy(slots, client->inventory, sizeof(slots));
    for (uint32_t i = 0; i < WOW_UI_INVENTORY_SLOTS && need; ++i) {
        if (slots[i].item_id != recipe->reagent || !slots[i].count) continue;
        uint32_t count = MIN(need, slots[i].count);
        if (!Wow_StorageRemove(slots, WOW_UI_INVENTORY_SLOTS, i, count)) return false;
        need -= count;
    }
    if (need) return false;
    snprintf(output.icon, sizeof(output.icon), "%s", recipe->icon);
    snprintf(output.name, sizeof(output.name), "%s", recipe->name);
    output.item_id = recipe->result;
    output.count = recipe->result_count;
    if (!Wow_StorageAdd(slots, WOW_UI_INVENTORY_SLOTS, &output)) return false;
    memcpy(client->inventory, slots, sizeof(slots));
    Wow_ProfessionSkillUp(&client->profession, recipe);
    return true;
}
