#ifndef G_DURABILITY_H
#define G_DURABILITY_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t item_level;
    uint32_t item_class;
    uint32_t subclass;
    uint8_t quality;
    uint16_t max_durability;
    uint16_t wear;
} wowDurabilityItem_t;

bool Wow_DurabilityLose(uint16_t max_durability, uint16_t *wear, uint16_t points);
bool Wow_DurabilityRepairCost(wowDurabilityItem_t const *item, uint64_t *cost_out);
void Wow_FreeDurabilityTables(void);

#endif
