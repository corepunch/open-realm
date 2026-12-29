#include "test.h"
#include "game/g_consumables.h"

#include <string.h>

TEST(wow_consumables, item_effect_constants_match_classic_catalog) {
    T_EQ(WOW_POTION_COOLDOWN_MS, 120000);
    T_EQ(WOW_FOOD_RESTORE_MS, 18000);
    T_EQ(WOW_TOUGH_JERKY_HEALTH, 61);
}

TEST(wow_consumables, food_progress_applies_exact_total_without_rounding_loss) {
    T_EQ(Wow_ConsumableProgress(WOW_TOUGH_JERKY_HEALTH, 0, WOW_FOOD_RESTORE_MS), 0);
    T_EQ(Wow_ConsumableProgress(WOW_TOUGH_JERKY_HEALTH, 1000, WOW_FOOD_RESTORE_MS), 3);
    T_EQ(Wow_ConsumableProgress(WOW_TOUGH_JERKY_HEALTH, WOW_FOOD_RESTORE_MS, WOW_FOOD_RESTORE_MS),
         WOW_TOUGH_JERKY_HEALTH);
    T_EQ(Wow_ConsumableProgress(WOW_TOUGH_JERKY_HEALTH, 50000, WOW_FOOD_RESTORE_MS),
         WOW_TOUGH_JERKY_HEALTH);
    T_EQ(Wow_ConsumableProgress(WOW_TOUGH_JERKY_HEALTH, 1, 0), 0);
}
