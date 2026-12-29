#include "g_wow_local.h"

bool Wow_GrantQuestWeapons(wowClient_t *client, wowQuestDetail_t const *detail) {
    wowHudIcon_t rewards[WOW_QUEST_MAX_REWARD_ITEMS];
    uint32_t empty_slots[WOW_QUEST_MAX_REWARD_ITEMS];
    uint32_t reward_count = 0;
    uint32_t empty_count = 0;

    if (!client || !detail || !client->inventory_initialized) return false;
    for (uint32_t i = 0; i < WOW_QUEST_MAX_REWARD_ITEMS; i++) {
        uint32_t entry = detail->reward_items[i];
        if (!entry || !Wow_WeaponByEntry(entry)) continue;
        memset(&rewards[reward_count], 0, sizeof(rewards[reward_count]));
        if (!Wow_WeaponItem(entry, &rewards[reward_count])) return false;
        rewards[reward_count].item_id = entry;
        rewards[reward_count].count = 1;
        reward_count++;
    }
    if (!reward_count) return true;
    if (detail->quest_id >= sizeof(client->rewarded_quests) * 8 ||
        Wow_QuestWasRewarded(client, detail->quest_id)) return false;

    for (uint32_t i = 0; i < WOW_UI_INVENTORY_SLOTS; i++) {
        wowHudIcon_t const *slot = &client->inventory[i];
        if (!slot->icon[0] && !slot->count) {
            if (empty_count < reward_count) empty_slots[empty_count] = i;
            empty_count++;
        }
    }
    if (empty_count < reward_count) return false;

    /* All records and destination slots are validated before the first write. */
    for (uint32_t i = 0; i < reward_count; i++)
        client->inventory[empty_slots[i]] = rewards[i];
    return true;
}
