#include "g_wow_local.h"
#include "g_durability.h"

#include <math.h>

#define WOW_DURABILITY_WEAPON 2
#define WOW_DURABILITY_ARMOR  4
#define WOW_DURABILITY_COST_FIELDS 30
#define WOW_DURABILITY_COST_SIZE (WOW_DURABILITY_COST_FIELDS * sizeof(uint32_t))

static stbDbcCache_t wow_durability_costs;
static stbDbcCache_t wow_durability_quality;

bool Wow_DurabilityLose(uint16_t max_durability, uint16_t *wear, uint16_t points) {
    if (!wear) return false;
    if (!max_durability) return *wear == 0;
    if (*wear > max_durability) return false;
    uint32_t next = (uint32_t)*wear + points;
    *wear = (uint16_t)MIN(next, max_durability);
    return true;
}

static bool Wow_DurabilityMultiplier(wowDurabilityItem_t const *item,
        uint32_t *multiplier, float *quality_multiplier) {
    stbDbcCache_t *costs = &wow_durability_costs;
    stbDbcCache_t *quality = &wow_durability_quality;
    if (!item || !multiplier || !quality_multiplier || !item->item_level ||
        item->quality > 7 || !Stb_DbcCacheLoad(costs, "DBFilesClient\\DurabilityCosts.dbc", &g_dbc_io) ||
        costs->fields < WOW_DURABILITY_COST_FIELDS || costs->record_size < WOW_DURABILITY_COST_SIZE ||
        !Stb_DbcCacheLoad(quality, "DBFilesClient\\DurabilityQuality.dbc", &g_dbc_io) ||
        quality->fields < 2 || quality->record_size < 2 * sizeof(uint32_t)) return false;

    int cost_row = Stb_DbcCacheFindID(costs, item->item_level, &g_dbc_io);
    uint32_t quality_id = ((uint32_t)item->quality + 1) * 2;
    int quality_row = Stb_DbcCacheFindID(quality, quality_id, &g_dbc_io);
    if (cost_row < 0 || quality_row < 0) return false;

    uint32_t cost_field;
    if (item->item_class == WOW_DURABILITY_WEAPON && item->subclass < 21)
        cost_field = 1 + item->subclass;
    else if (item->item_class == WOW_DURABILITY_ARMOR && item->subclass < 8)
        cost_field = 22 + item->subclass;
    else
        return false;

    uint8_t const *cost_record = Stb_DbcRecordAt(costs->records_base, cost_row, costs->record_size);
    uint8_t const *quality_record = Stb_DbcRecordAt(quality->records_base, quality_row, quality->record_size);
    if (!cost_record || !quality_record) return false;
    *multiplier = Stb_DbcRead32(cost_record + cost_field * sizeof(uint32_t));
    *quality_multiplier = Stb_DbcReadFloat(quality_record + sizeof(uint32_t));
    return isfinite(*quality_multiplier) && *quality_multiplier >= 0.0f;
}

bool Wow_DurabilityRepairCost(wowDurabilityItem_t const *item, uint64_t *cost_out) {
    uint32_t multiplier;
    float quality_multiplier;
    if (!cost_out) return false;
    *cost_out = 0;
    if (!item || item->wear > item->max_durability) return false;
    if (!item->wear) return true;
    if (!item->max_durability || !Wow_DurabilityMultiplier(item, &multiplier, &quality_multiplier)) return false;

    double cost = (double)item->wear * multiplier * (double)quality_multiplier;
    if (!isfinite(cost) || cost < 0.0 || cost >= (double)UINT64_MAX) return false;
    uint64_t rounded = (uint64_t)floor(cost + 0.5);
    *cost_out = rounded ? rounded : 1;
    return true;
}

void Wow_FreeDurabilityTables(void) {
    Stb_DbcCacheFree(&wow_durability_costs, &g_dbc_io);
    Stb_DbcCacheFree(&wow_durability_quality, &g_dbc_io);
}
