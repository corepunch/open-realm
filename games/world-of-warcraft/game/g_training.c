#include "g_wow_local.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Trainers are identified by their imported service flag and exact specialization.
 * The same lookup controls spawning, opening the window and paying for a lesson. */
int Wow_TrainerKind(wowCreature_t const *type, uint32_t class_id) {
    static cstring_t const classes[] = {
        NULL, "Warrior Trainer", "Paladin Trainer", "Hunter Trainer", "Rogue Trainer", "Priest Trainer",
        NULL, "Shaman Trainer", "Mage Trainer", "Warlock Trainer", NULL, "Druid Trainer"
    };
    if (!type || !(type->npc_flags & 16) || !type->subname) return -2;
    if (class_id < sizeof(classes) / sizeof(*classes) && classes[class_id] &&
        !strcmp(type->subname, classes[class_id])) return WOW_CLASS_TRAINER;
    if (!strcmp(type->subname, "First Aid Trainer")) return WOW_PROFESSION_FIRST_AID;
    if (!strcmp(type->subname, "Skinning Trainer")) return WOW_PROFESSION_SKINNING;
    if (!strcmp(type->subname, "Leatherworking Trainer")) return WOW_PROFESSION_LEATHERWORKING;
    return -2;
}

/* A craft and a lesson both require a living, unoccupied player. */
static bool Wow_TradeReady(edict_t *player) {
    wowClient_t *wc = (wowClient_t *)player->client;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    return player->inuse && local->health && !local->dead && !wc->taxi_flying && !wc->ranged_target &&
           !local->attack_time && !local->bandage_ticks && !local->food_duration_ms &&
           local->cast_spell == SPELL_NONE && !local->cast_release_time && !Wow_EntityAffectingCombat(player);
}

static int Wow_NearbyTrainer(edict_t *player, edict_t *npc) {
    wowClient_t *wc = (wowClient_t *)player->client;
    if (!npc->inuse || npc->client || wc->craft_ms || !Wow_TradeReady(player)) return -2;
    wowEntityLocal_t *local = Wow_EntityLocal(npc);
    if (!local->health || local->dead || local->hostile || !local->creature_entry ||
        Vector3_distance(&player->s.origin, &npc->s.origin) > 10) return -2;
    return Wow_TrainerKind(Wow_CreatureByEntry(local->creature_entry), wc->character_class);
}

bool Wow_TrainerOpen(edict_t *player, edict_t *npc) {
    int kind = Wow_NearbyTrainer(player, npc);
    if (kind < WOW_CLASS_TRAINER) return false;
    wowClient_t *wc = (wowClient_t *)player->client;
    wc->trainer_serial = Wow_EntityLocal(npc)->spawn_serial;
    wc->character_open = wc->talents_open = wc->social_open = false;
    wc->merchant_target = wc->bank_target = 0;
    wc->spellbook_open = kind == WOW_CLASS_TRAINER;
    wc->crafting_open = !wc->spellbook_open;
    wc->craft_page = kind == WOW_PROFESSION_LEATHERWORKING ? (Wow_RecipeCount() - 1) / WOW_CRAFT_ROWS : 0;
    return true;
}

/* A stale button cannot use another NPC that happens to reuse the same edict. */
bool Wow_TrainerReady(edict_t *player, int profession) {
    wowClient_t *wc = (wowClient_t *)player->client;
    if (!wc->trainer_serial || wc->selected_entity < MAX_CLIENTS || wc->selected_entity >= (uint32_t)globals.num_edicts)
        return false;
    edict_t *npc = &wow_edicts[wc->selected_entity];
    return Wow_EntityLocal(npc)->spawn_serial == wc->trainer_serial && Wow_NearbyTrainer(player, npc) == profession &&
           (profession == WOW_CLASS_TRAINER ? wc->spellbook_open : wc->crafting_open);
}

void Wow_BindSpell(wowClient_t *wc, uint32_t slot, uint32_t spell) {
    wowHudIcon_t *icon = &wc->actions[slot];
    memset(icon, 0, sizeof(*icon));
    wc->action_spells[slot] = spell;
    if (spell == SPELL_NONE) return;
    strlcpy(icon->icon, Wow_SpellIcon(spell), sizeof(icon->icon));
    strlcpy(icon->name, wow_spells[spell].name, sizeof(icon->name));
    icon->count = 1;
}

static bool Wow_TrainSpell(edict_t *player, uint32_t spell) {
    wowClient_t *wc = (wowClient_t *)player->client;
    if (!Wow_TrainerReady(player, WOW_CLASS_TRAINER) || !Wow_LearnSpell(player, spell)) return false;
    FOR_LOOP(i, WOW_UI_ACTION_SLOTS) {
        if (wc->action_spells[i] == wow_spells[spell].prerequisite) Wow_BindSpell(wc, i, spell);
    }
    wc->spellbook_selected = spell;
    return true;
}

void Wow_CancelCraft(wowClient_t *wc) {
    wc->craft_ms = wc->craft_spell = 0;
}

/* Nothing is reserved in the backpack. Revalidate the live inventory when the
 * last tick expires so a concurrent sale, split or loot pickup is respected. */
void Wow_CraftFrame(edict_t *player, bool moving) {
    wowClient_t *wc = (wowClient_t *)player->client;
    if (moving || !wc->crafting_open || !Wow_TradeReady(player)) {
        Wow_CancelCraft(wc);
    } else {
        unsigned seconds = (wc->craft_ms + 999) / 1000;
        wc->craft_ms -= MIN(FRAMETIME, wc->craft_ms);
        if (!wc->craft_ms) {
            uint32_t spell = wc->craft_spell;
            Wow_CancelCraft(wc);
            if (!Wow_Craft(player, spell)) Wow_CommandPrintf(player, "Craft failed. Check materials and bag space.");
        } else if (seconds == (wc->craft_ms + 999u) / 1000) return;
    }
    UI_WriteWowHud(player);
}

static bool Wow_Lesson(edict_t *player, cstring_t command, uint32_t id) {
    if (!strcasecmp(command, "train_spell")) return Wow_TrainSpell(player, id);
    if (!strcasecmp(command, "train_recipe")) {
        wowRecipe_t const *recipe = Wow_RecipeBySpell(id);
        return recipe && Wow_TrainerReady(player, recipe->profession) && Wow_ProfessionLearnRecipe(player, id);
    }
    if (id > WOW_PROFESSION_LEATHERWORKING || !Wow_TrainerReady(player, (int)id)) return false;
    return Wow_ProfessionTrainTrade(player, (wowProfession_t)id);
}

bool Wow_TradeCommand(edict_t *player, uint32_t argc, cstring_t argv[]) {
    wowClient_t *wc = (wowClient_t *)player->client;
    bool craft = !strcasecmp(argv[0], "craft");
    if (argc == 1 && !strcasecmp(argv[0], "craft_cancel")) {
        Wow_CancelCraft(wc);
    } else if (argc == 1 && !strcasecmp(argv[0], "craft_next")) {
        if (!wc->crafting_open) return true;
        if (++wc->craft_page * WOW_CRAFT_ROWS >= Wow_RecipeCount()) wc->craft_page = 0;
    } else {
        if (!craft && strcasecmp(argv[0], "train_spell") && strcasecmp(argv[0], "train_recipe") &&
            strcasecmp(argv[0], "train_trade")) return false;
        if (argc != 2 || argv[1][0] < '0' || argv[1][0] > '9') return true;
        char *end;
        unsigned long id = strtoul(argv[1], &end, 10);
        if (*end || id > UINT16_MAX) return true;
        if (craft) {
            if (!wc->crafting_open || wc->craft_ms || Wow_PlayerIsMoving() || !Wow_TradeReady(player) ||
                !Wow_CanCraft(player, (uint32_t)id)) {
                Wow_CommandPrintf(player, "Cannot craft. Check your recipe, materials, bag space and current action.");
                return true;
            }
            wc->craft_spell = (uint16_t)id;
            wc->craft_ms = WOW_CRAFT_TIME;
        } else if (!Wow_Lesson(player, argv[0], (uint32_t)id)) {
            Wow_CommandPrintf(player, "Check the selected trainer, distance, level, skill and cost.");
            return true;
        }
    }
    player->client->ps.stats[WOW_STAT_COPPER] = MIN(Wow_EntityLocal(player)->copper, UINT16_MAX);
    UI_WriteWowHud(player);
    return true;
}
