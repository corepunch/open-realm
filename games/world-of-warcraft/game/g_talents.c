#include "g_wow_local.h"
#include "g_talents.h"
#include <limits.h>
#include <string.h>

enum { WOW_TALENT_RANK_CAP = 5, WOW_TALENT_FIRST_LEVEL = 10, WOW_TALENT_LEVEL_CAP = 60 };

static uint32_t Wow_TalentRankTotal(wowTalents_t const *talents) {
    return talents ? (uint32_t)talents->ranks[0] + talents->ranks[1] : 0;
}

static uint32_t Wow_TalentPointsEarned(uint32_t level) {
    if (level < WOW_TALENT_FIRST_LEVEL) return 0;
    if (level > WOW_TALENT_LEVEL_CAP) level = WOW_TALENT_LEVEL_CAP;
    return level - WOW_TALENT_FIRST_LEVEL + 1;
}

uint32_t Wow_TalentPoints(wowTalents_t const *talents, uint32_t level) {
    uint32_t earned = Wow_TalentPointsEarned(level);
    uint32_t spent = Wow_TalentRankTotal(talents);
    return spent <= earned ? earned - spent : 0;
}

bool Wow_TalentsValid(wowTalents_t const *talents, uint32_t class_id, uint32_t level) {
    if (!talents || !class_id || !level || level > WOW_TALENT_LEVEL_CAP) return false;
    if (talents->ranks[0] > WOW_TALENT_RANK_CAP || talents->ranks[1] > WOW_TALENT_RANK_CAP) return false;
    if (class_id != WOW_CLASS_WARRIOR && class_id != WOW_CLASS_MAGE)
        return talents->ranks[0] == 0 && talents->ranks[1] == 0;
    return Wow_TalentRankTotal(talents) <= Wow_TalentPointsEarned(level);
}

char const *Wow_TalentName(uint32_t class_id, uint32_t index) {
    static char const *const warrior[] = {"Cruelty", "Deflection"};
    static char const *const mage[] = {"Improved Fireball", "Improved Frostbolt"};
    if (index >= 2) return NULL;
    if (class_id == WOW_CLASS_WARRIOR) return warrior[index];
    if (class_id == WOW_CLASS_MAGE) return mage[index];
    return NULL;
}

static bool Wow_TalentPlayer(edict_t *player, wowClient_t **client_out, uint32_t *level_out, bool require_valid) {
    if (!player || !player->client) return false;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!local || local->dead || !local->health) return false;
    wowClient_t *client = (wowClient_t *)player->client;
    if (client->taxi_flying || Wow_EntityAffectingCombat(player) || local->attack_time ||
        local->cast_spell != SPELL_NONE || local->cast_release_time) return false;
    uint32_t level = client->client.ps.stats[WOW_STAT_LEVEL];
    if (require_valid && !Wow_TalentsValid(&client->talents, Wow_GetPlayerClass(), level)) return false;
    if (client_out) *client_out = client;
    if (level_out) *level_out = level;
    return true;
}

bool Wow_TalentLearn(edict_t *player, uint32_t index) {
    wowClient_t *client;
    uint32_t level;
    uint32_t class_id = Wow_GetPlayerClass();
    if (index >= 2 || !Wow_TalentName(class_id, index) || !Wow_TalentPlayer(player, &client, &level, true) ||
        client->talents.ranks[index] >= WOW_TALENT_RANK_CAP || !Wow_TalentPoints(&client->talents, level)) return false;
    ++client->talents.ranks[index];
    return true;
}

bool Wow_TalentsReset(edict_t *player) {
    wowClient_t *client;
    if (!Wow_TalentPlayer(player, &client, NULL, false)) return false;
    memset(&client->talents, 0, sizeof(client->talents));
    return true;
}

uint32_t Wow_TalentCastTime(edict_t *player, uint32_t spell, uint32_t base_ms) {
    if (!player || !player->client || Wow_GetPlayerClass() != WOW_CLASS_MAGE) return base_ms;
    wowClient_t const *client = (wowClient_t const *)player->client;
    if (!Wow_TalentsValid(&client->talents, WOW_CLASS_MAGE, client->client.ps.stats[WOW_STAT_LEVEL])) return base_ms;
    uint32_t index;
    if (spell == WOW_SPELL_FIREBOLT || spell == WOW_SPELL_FIREBALL_RANK2) index = 0;
    else if (spell == WOW_SPELL_FROSTBOLT) index = 1;
    else return base_ms;
    uint32_t reduction = (uint32_t)client->talents.ranks[index] * 100;
    return reduction < base_ms ? base_ms - reduction : 0;
}

uint32_t Wow_TalentMeleeDamage(edict_t *attacker, edict_t *target, uint32_t damage, uint32_t roll) {
    if (roll >= 100) return damage;
    if (target && target->client && Wow_GetPlayerClass() == WOW_CLASS_WARRIOR) {
        wowClient_t const *defender = (wowClient_t const *)target->client;
        if (Wow_TalentsValid(&defender->talents, WOW_CLASS_WARRIOR, defender->client.ps.stats[WOW_STAT_LEVEL]) &&
            roll < defender->talents.ranks[1]) return 0;
    }
    if (attacker && attacker->client && Wow_GetPlayerClass() == WOW_CLASS_WARRIOR) {
        wowClient_t const *warrior = (wowClient_t const *)attacker->client;
        if (Wow_TalentsValid(&warrior->talents, WOW_CLASS_WARRIOR, warrior->client.ps.stats[WOW_STAT_LEVEL]) &&
            roll < warrior->talents.ranks[0])
            return damage > UINT_MAX / 2 ? UINT_MAX : damage * 2;
    }
    return damage;
}
