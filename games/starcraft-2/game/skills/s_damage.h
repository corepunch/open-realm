#ifndef SC2_DAMAGE_H
#define SC2_DAMAGE_H

#include "../g_sc2_local.h"

/* Apply one resolved CEffectDamage leaf to a victim. `fraction` scales the
 * authored base amount and attribute bonuses before armor is deducted. */
void SC2_DamageApply(edict_t *source,edict_t *victim,
                     sc2DamageEffect_t const *effect,float fraction);

#endif
