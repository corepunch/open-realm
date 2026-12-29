#include "g_wow_local.h"
#include "g_durability.h"

#include <stdio.h>

#define WOW_NPC_FLAG_REPAIR 0x1000u

static wowClient_t *Wow_RepairClient(edict_t *player) {
    if (!player || !player->inuse || !player->client) return NULL;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!local || local->dead || !local->health || !Wow_MerchantValid(player)) return NULL;
    wowClient_t *client = (wowClient_t *)player->client;
    if (!client->inventory_initialized) return NULL;
    wowCreature_t const *merchant = Wow_CreatureByEntry(client->merchant_entry);
    if (!merchant || !(merchant->npc_flags & WOW_NPC_FLAG_REPAIR)) return NULL;
    return client;
}

static bool Wow_RepairDescription(uint32_t entry, uint16_t wear, wowDurabilityItem_t *item) {
    if (!entry || !wear || !item) return false;
    wowWeapon_t const *weapon = Wow_WeaponByEntry(entry);
    if (weapon) {
        *item = (wowDurabilityItem_t){
            .item_level = weapon->item_level,
            .item_class = 2,
            .subclass = weapon->subclass,
            .quality = weapon->quality,
            .max_durability = weapon->max_durability,
            .wear = wear
        };
        return true;
    }
    wowArmor_t const *armor = Wow_ArmorByEntry(entry);
    if (!armor) return false;
    *item = (wowDurabilityItem_t){
        .item_level = armor->item_level,
        .item_class = 4,
        .subclass = armor->slot == WOW_SHIELD ? 6 : entry == 2302 ? 2 : 1,
        .quality = armor->quality,
        .max_durability = armor->durability,
        .wear = wear
    };
    return true;
}

static bool Wow_RepairAdd(uint64_t *total, uint32_t entry, uint16_t wear) {
    wowDurabilityItem_t item;
    uint64_t cost;
    if (!wear) return true;
    if (!Wow_RepairDescription(entry, wear, &item) ||
        !Wow_DurabilityRepairCost(&item, &cost) || cost > UINT64_MAX - *total) return false;
    *total += cost;
    return true;
}

static bool Wow_RepairTotal(wowClient_t const *client, uint64_t *total) {
    uint64_t value = 0;
    FOR_LOOP(i, WOW_EQUIP_COUNT) {
        if (!Wow_RepairAdd(&value, Wow_GearEntry(&client->equipment, i), client->equipment.wear[i])) return false;
    }
    FOR_LOOP(i, WOW_UI_INVENTORY_SLOTS) {
        wowHudIcon_t const *item = &client->inventory[i];
        if (!item->wear) continue;
        if (item->count != 1 || !Wow_RepairAdd(&value, item->item_id, item->wear)) return false;
    }
    if (value > UINT32_MAX) return false;
    *total = value;
    return true;
}

bool Wow_RepairQuote(edict_t *player, uint32_t *price) {
    wowClient_t *client;
    uint64_t total;
    if (price) *price = 0;
    if (!price || !(client = Wow_RepairClient(player)) || !Wow_RepairTotal(client, &total)) return false;
    *price = (uint32_t)total;
    return true;
}

bool Wow_RepairEquipment(edict_t *player, uint32_t revision) {
    wowClient_t *client = Wow_RepairClient(player);
    wowEntityLocal_t *local = client ? Wow_EntityLocal(player) : NULL;
    uint32_t price;
    if (!client || !local || revision != client->merchant_revision ||
        !Wow_RepairQuote(player, &price) || local->copper < price) return false;
    if (!price) return true;

    local->copper -= price;
    FOR_LOOP(i, WOW_EQUIP_COUNT) client->equipment.wear[i] = 0;
    FOR_LOOP(i, WOW_UI_INVENTORY_SLOTS) {
        if (client->inventory[i].wear) client->inventory[i].wear = 0;
    }
    Wow_ApplyEquipment(player);
    if (++client->merchant_revision == 0) ++client->merchant_revision;
    return true;
}

void Wow_DamageEquipment(edict_t *player) {
    if (!player || !player->inuse || !player->client) return;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!local || !local->dead) return;
    wowClient_t *client = (wowClient_t *)player->client;
    bool changed = false;
    FOR_LOOP(i, WOW_EQUIP_COUNT) {
        uint32_t entry = Wow_GearEntry(&client->equipment, i);
        uint16_t max_durability = Wow_GearDurability(entry);
        if (!entry || !max_durability) continue;
        uint16_t points = max_durability / 10;
        uint16_t *wear = &client->equipment.wear[i];
        if (!points) continue;
        uint16_t old_wear = *wear;
        if (Wow_DurabilityLose(max_durability, wear, points)) changed |= *wear != old_wear;
        else fprintf(stderr, "WoW: invalid durability state for equipped item %u\n", entry);
    }
    if (changed) Wow_ApplyEquipment(player);
}
