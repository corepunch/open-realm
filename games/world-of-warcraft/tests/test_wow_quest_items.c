#include "shared/test.h"
#include "game/g_wow_local.h"

void Wow_TestInitializeGame(void);

static void reset_quest_items(void) {
    Wow_TestInitializeGame();
    wowClient_t *client = &wow_clients[0];
    client->inventory_initialized = true;
    memset(client->inventory, 0, sizeof(client->inventory));
    memset(client->rewarded_quests, 0, sizeof(client->rewarded_quests));
}

TEST(wow_quest_items, grants_all_weapon_rewards_and_ignores_nonweapons) {
    reset_quest_items();
    wowQuestDetail_t detail = { .quest_id = 2000, .reward_items = { 25, 999999 } };
    T_ASSERT(Wow_GrantQuestWeapons(&wow_clients[0], &detail));
    T_EQ(wow_clients[0].inventory[0].item_id, 25);
    T_EQ(wow_clients[0].inventory[0].count, 1);

    detail.quest_id = 2001;
    detail.reward_items[0] = 37;
    detail.reward_items[1] = 2504;
    T_ASSERT(Wow_GrantQuestWeapons(&wow_clients[0], &detail));
    T_EQ(wow_clients[0].inventory[1].item_id, 37);
    T_EQ(wow_clients[0].inventory[2].item_id, 2504);
}

TEST(wow_quest_items, preflight_failure_grants_nothing) {
    reset_quest_items();
    wowClient_t *client = &wow_clients[0];
    FOR_LOOP(i, WOW_UI_INVENTORY_SLOTS - 1) {
        client->inventory[i].icon[0] = 'x';
        client->inventory[i].item_id = 100000 + i;
        client->inventory[i].count = 1;
    }
    wowQuestDetail_t detail = { .quest_id = 2002, .reward_items = { 25, 37 } };
    T_ASSERT(!Wow_GrantQuestWeapons(client, &detail));
    T_EQ(client->inventory[WOW_UI_INVENTORY_SLOTS - 1].count, 0);
    T_ASSERT(!Wow_QuestWasRewarded(client, detail.quest_id));
}

TEST(wow_quest_items, caller_reward_marker_blocks_duplicate_grant) {
    reset_quest_items();
    wowClient_t *client = &wow_clients[0];
    wowQuestDetail_t detail = { .quest_id = 2003, .reward_items = { 25, 0 } };
    T_ASSERT(Wow_GrantQuestWeapons(client, &detail));
    client->rewarded_quests[detail.quest_id / 8] |= 1u << (detail.quest_id % 8);
    T_ASSERT(!Wow_GrantQuestWeapons(client, &detail));
    T_EQ(client->inventory[1].count, 0);
}

TEST(wow_quest_items, no_weapon_reward_is_success_without_inventory_change) {
    reset_quest_items();
    wowQuestDetail_t detail = { .quest_id = 2004, .reward_items = { 999999, 0 } };
    T_ASSERT(Wow_GrantQuestWeapons(&wow_clients[0], &detail));
    T_EQ(wow_clients[0].inventory[0].count, 0);
}
