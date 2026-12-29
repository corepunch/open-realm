#ifndef SC2_MAGAZINE_H
#define SC2_MAGAZINE_H

#include "../g_sc2_local.h"

void SC2_MagazineInit(edict_t *unit);
void SC2_MagazineForget(edict_t *unit);
void SC2_MagazineReset(void);
void SC2_MagazineTick(void);
uint32_t SC2_MagazineLoaded(edict_t const *unit,uint32_t magazine_index);
/* Returns UINT32_MAX when ammo_type is not one of this unit's magazines. */
uint32_t SC2_MagazineCountAtUnit(edict_t const *unit,cstring_t ammo_type,bool include_queued);
bool SC2_MagazineUse(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                     sc2CombatEffect_t const *effect,uint32_t due_time);
bool SC2_MagazineCanAttack(edict_t const *source,edict_t const *target,uint32_t weapon_slot);
bool SC2_MagazineAttack(edict_t *source,edict_t *target,uint32_t weapon_slot);
bool SC2_MagazineRelease(edict_t *source,edict_t *target,sc2WeaponCombatView_t const *view,
                         sc2CombatEffect_t const *effect,uint32_t due_time);

#endif
