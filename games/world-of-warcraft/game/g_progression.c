#include "g_progression.h"
#include <math.h>
#include <stdint.h>

/* First 59 entries from WoWee's WotLK 3.3.5a player_xp_for_level reference; this game caps at Classic 60. */
static uint32_t const wow_xp_next[WOW_PROGRESS_LEVEL_CAP + 1] = {
    0,
    400, 900, 1400, 2100, 2800, 3600, 4500, 5400, 6500, 7600,
    8700, 9800, 11000, 12300, 13600, 15000, 16400, 17800, 19300, 20800,
    22400, 24000, 25500, 27200, 28900, 30500, 32200, 33900, 36300, 38800,
    41600, 44600, 48000, 51400, 55000, 58700, 62400, 66200, 70200, 74300,
    78500, 82800, 87100, 91600, 96300, 101000, 105800, 110700, 115700, 120900,
    126100, 131500, 137000, 142500, 148200, 154000, 159900, 165800, 172000, 0,
};

/* Derive level progress without changing the saved cumulative XP value. */
void Wow_ProgressionState(uint32_t total_xp, wowProgressionState_t *out) {
    uint64_t remaining = total_xp;
    uint32_t level = 1;
    if (!out) return;
    while (level < WOW_PROGRESS_LEVEL_CAP && remaining >= wow_xp_next[level]) {
        remaining -= wow_xp_next[level];
        level++;
    }
    *out = (wowProgressionState_t){
        .level = level,
        .total_xp = total_xp,
        .level_xp = level < WOW_PROGRESS_LEVEL_CAP ? (uint32_t)remaining : 0,
        .next_level_xp = level < WOW_PROGRESS_LEVEL_CAP ? wow_xp_next[level] : 0,
    };
}

/* Preserve cumulative save units while saturating at the uint32 limit. */
uint32_t Wow_ProgressionAddXP(edict_t *player, uint32_t amount) {
    wowEntityLocal_t *local;
    uint32_t applied;
    if (!player || !player->inuse || !player->client) return 0;
    local = Wow_EntityLocal(player);
    if (!local) return 0;
    applied = MIN(amount, UINT32_MAX - local->experience);
    local->experience += applied;
    return applied;
}

/* Classic gray-level cutoffs suppress kill XP for creatures far below the player. */
static uint32_t Wow_ProgressionGrayLevel(uint32_t level) {
    if (level <= 5) return 0;
    if (level <= 39) return level - 5 - level / 10;
    if (level <= 59) return level - 1 - level / 5;
    return level - 9;
}

/* Scale the Classic level-difference XP formula by the imported template modifier. */
uint32_t Wow_ProgressionKillXP(uint32_t player_level, wowCreature_t const *creature) {
    uint32_t creature_level;
    uint64_t base_xp;
    double multiplier, result;
    if (!creature || player_level == 0 || player_level >= WOW_PROGRESS_LEVEL_CAP ||
        creature->min_level == 0 || creature->max_level < creature->min_level ||
        !isfinite(creature->experience_modifier) || creature->experience_modifier <= 0.0f)
        return 0;
    /* This runtime does not assign a per-instance level; use the imported template's authored minimum. */
    creature_level = creature->min_level;
    if (creature_level <= Wow_ProgressionGrayLevel(player_level)) return 0;
    base_xp = 45u + UINT64_C(5) * creature_level;
    multiplier = 1.0 + ((double)creature_level - player_level) * 0.05;
    if (multiplier < 0.1) multiplier = 0.1;
    if (multiplier > 2.0) multiplier = 2.0;
    result = (double)base_xp * multiplier * creature->experience_modifier;
    if (!isfinite(result) || result <= 0.0) return 0;
    if (result >= UINT32_MAX) return UINT32_MAX;
    return (uint32_t)result;
}

/* Require a valid player kill of a hostile imported creature before changing XP. */
uint32_t Wow_ProgressionAwardKill(edict_t *player, edict_t const *victim) {
    wowEntityLocal_t *player_local, *victim_local;
    wowCreature_t const *creature;
    wowProgressionState_t state;
    uint32_t amount;
    if (!player || !victim || !player->inuse || !player->client || Wow_EntityIndex(player) >= MAX_CLIENTS)
        return 0;
    player_local = Wow_EntityLocal(player);
    victim_local = Wow_EntityLocal(victim);
    if (!player_local || player_local->dead || !player_local->health || !victim->inuse || victim->client ||
        !(victim->svflags & SVF_MONSTER) || !victim_local || !victim_local->dead ||
        (!victim_local->hostile && !(victim->s.flags & EF_HOSTILE)) || !victim_local->creature_entry)
        return 0;
    creature = Wow_CreatureByEntry(victim_local->creature_entry);
    if (!creature) return 0;
    Wow_ProgressionState(player_local->experience, &state);
    amount = Wow_ProgressionKillXP(state.level, creature);
    return Wow_ProgressionAddXP(player, amount);
}
