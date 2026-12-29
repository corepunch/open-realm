#ifndef G_CONSUMABLES_H
#define G_CONSUMABLES_H

#include <stdbool.h>
#include <stdint.h>

#define WOW_POTION_COOLDOWN_MS 120000u
#define WOW_FOOD_RESTORE_MS 18000u
#define WOW_TOUGH_JERKY_HEALTH 61u

struct edict_s;
bool Wow_ConsumableUse(struct edict_s *ent, uint32_t slot);
void Wow_ConsumableFrame(struct edict_s *ent, uint32_t elapsed_ms, bool interrupted);
void Wow_ConsumableInterrupt(struct edict_s *ent);
uint32_t Wow_ConsumableProgress(uint32_t total, uint32_t elapsed_ms, uint32_t duration_ms);

#endif
