#ifndef G_PROGRESSION_H
#define G_PROGRESSION_H

#include "g_wow_local.h"

#define WOW_PROGRESS_LEVEL_CAP 60u // levels; Classic cap; limits derived player level.

/* Derived from the saved cumulative XP and projected into the existing player HUD stats. */
typedef struct {
    uint32_t level;           /* current Classic level, 1 through the cap */
    uint32_t total_xp;        /* raw cumulative XP retained in the character save */
    uint32_t level_xp;        /* XP earned inside the current level */
    uint32_t next_level_xp;   /* XP needed for the next level, zero at the cap */
} wowProgressionState_t;

/* Convert the existing cumulative save value into Classic level and HUD progress. */
void Wow_ProgressionState(uint32_t total_xp, wowProgressionState_t *out);

/* Add raw XP without changing save units; the returned amount is the saturating delta. */
uint32_t Wow_ProgressionAddXP(edict_t *player, uint32_t amount);

/* Compute XP from imported creature-template min_level and ExperienceModifier fields. */
uint32_t Wow_ProgressionKillXP(uint32_t player_level, wowCreature_t const *creature);

/* Award a validated hostile creature kill to a live player; return the applied XP delta. */
uint32_t Wow_ProgressionAwardKill(edict_t *player, edict_t const *victim);

#endif
