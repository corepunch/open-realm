#ifndef G_WOW_TALENTS_H
#define G_WOW_TALENTS_H

#include <stdbool.h>
#include <stdint.h>

struct edict_s;

typedef struct {
    uint8_t ranks[2];
} wowTalents_t;

bool Wow_TalentsValid(wowTalents_t const *talents, uint32_t class_id, uint32_t level);
uint32_t Wow_TalentPoints(wowTalents_t const *talents, uint32_t level);
char const *Wow_TalentName(uint32_t class_id, uint32_t index);
bool Wow_TalentLearn(struct edict_s *player, uint32_t index);
bool Wow_TalentsReset(struct edict_s *player);
uint32_t Wow_TalentCastTime(struct edict_s *player, uint32_t spell, uint32_t base_ms);
uint32_t Wow_TalentMeleeDamage(struct edict_s *attacker, struct edict_s *target,
                               uint32_t damage, uint32_t roll);

#endif
