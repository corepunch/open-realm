#ifndef G_WOW_TALENTS_H
#define G_WOW_TALENTS_H

#include <stdbool.h>
#include <stdint.h>

struct edict_s;

enum { WOW_TALENT_SPECS = 2, WOW_TALENT_NODES = 6 };

typedef enum {
    WOW_TALENT_EFFECT_NONE,
    WOW_TALENT_EFFECT_MELEE_CRIT,
    WOW_TALENT_EFFECT_PARRY,
    WOW_TALENT_EFFECT_CAST_TIME,
    WOW_TALENT_EFFECT_MELEE_DAMAGE,
    WOW_TALENT_EFFECT_MAX_HEALTH,
    WOW_TALENT_EFFECT_MAX_MANA,
    WOW_TALENT_EFFECT_ATTACK_POWER,
    WOW_TALENT_EFFECT_ARMOR,
    WOW_TALENT_EFFECT_RANGED_DAMAGE,
    WOW_TALENT_EFFECT_SPELL_POWER,
    WOW_TALENT_EFFECT_HEALING,
    WOW_TALENT_EFFECT_COUNT
} wowTalentEffect_t;

/* Two independent, saved builds. Node indices are class-local, in tier order. */
typedef struct {
    uint8_t ranks[WOW_TALENT_SPECS][WOW_TALENT_NODES];
    uint8_t active_spec;
} wowTalents_t;

bool Wow_TalentsValid(wowTalents_t const *talents, uint32_t class_id, uint32_t level);
uint32_t Wow_TalentPoints(wowTalents_t const *talents, uint32_t level);
uint32_t Wow_TalentPointsForSpec(wowTalents_t const *talents, uint32_t level, uint32_t spec);
char const *Wow_TalentName(uint32_t class_id, uint32_t index);
uint32_t Wow_TalentNodeTier(uint32_t class_id, uint32_t index);
uint32_t Wow_TalentNodeMaxRank(uint32_t class_id, uint32_t index);
wowTalentEffect_t Wow_TalentEffectForNode(uint32_t class_id, uint32_t index);
char const *Wow_TalentEffectLabel(uint32_t class_id, uint32_t index);
uint32_t Wow_TalentEffectForSpec(wowTalents_t const *talents, uint32_t class_id,
                                 uint32_t spec, wowTalentEffect_t effect);
uint32_t Wow_TalentEffect(struct edict_s *player, wowTalentEffect_t effect);
bool Wow_TalentLearn(struct edict_s *player, uint32_t index);
bool Wow_TalentsReset(struct edict_s *player);
bool Wow_TalentSwitch(struct edict_s *player, uint32_t spec);
uint32_t Wow_TalentCastTime(struct edict_s *player, uint32_t spell, uint32_t base_ms);
uint32_t Wow_TalentMeleeDamage(struct edict_s *attacker, struct edict_s *target,
                               uint32_t damage, uint32_t roll);
uint32_t Wow_TalentWeaponDamage(struct edict_s *attacker, uint32_t damage, bool ranged);

#endif
