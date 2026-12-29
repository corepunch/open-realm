#include "shared/test.h"
#include "game/g_wow_local.h"
#include "game/g_durability.h"

void Wow_TestInitializeGame(void);

TEST(wow_durability, wear_saturates_and_rejects_malformed_state) {
    uint16_t wear = 0;
    T_ASSERT(Wow_DurabilityLose(50, &wear, 10));
    T_EQ(wear, 10);
    T_ASSERT(Wow_DurabilityLose(50, &wear, 100));
    T_EQ(wear, 50);
    T_ASSERT(Wow_DurabilityLose(50, &wear, 1));
    T_EQ(wear, 50);
    wear = 51;
    T_ASSERT(!Wow_DurabilityLose(50, &wear, 1));
    wear = 0;
    T_ASSERT(Wow_DurabilityLose(0, &wear, 1));
    T_EQ(wear, 0);
    T_ASSERT(!Wow_DurabilityLose(50, NULL, 1));
}

TEST(wow_durability, repair_cost_uses_item_level_subclass_and_quality_dbc_rows) {
    Wow_TestInitializeGame();
    wowDurabilityItem_t item = { .item_level = 10, .item_class = 2, .subclass = 7,
        .quality = 0, .max_durability = 50, .wear = 10 };
    uint64_t cost = 0;
    T_ASSERT(Wow_DurabilityRepairCost(&item, &cost));
    T_EQ(cost, 45);
    item.item_class = 4; item.subclass = 4; item.quality = 1;
    item.max_durability = 100; item.wear = 5;
    T_ASSERT(Wow_DurabilityRepairCost(&item, &cost));
    T_EQ(cost, 40);
    Wow_FreeDurabilityTables();
}

TEST(wow_durability, missing_or_invalid_cost_data_does_not_guess) {
    Wow_TestInitializeGame();
    wowDurabilityItem_t item = { .item_level = 9999, .item_class = 2, .subclass = 7,
        .quality = 0, .max_durability = 50, .wear = 10 };
    uint64_t cost = 123;
    T_ASSERT(!Wow_DurabilityRepairCost(&item, &cost));
    T_EQ(cost, 0);
    item.item_level = 10; item.subclass = 99;
    T_ASSERT(!Wow_DurabilityRepairCost(&item, &cost));
    item.subclass = 7; item.wear = 51;
    T_ASSERT(!Wow_DurabilityRepairCost(&item, &cost));
    Wow_FreeDurabilityTables();
}
