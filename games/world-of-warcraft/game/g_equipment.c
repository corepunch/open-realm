#include "g_equipment.h"
#include "g_wow_local.h"

static bool Wow_EquipmentSlotAccepts(uint32_t inventory_type, uint32_t destination) {
    switch (destination) {
    case WOW_EQUIP_MAIN:
        return inventory_type == 13 || inventory_type == 17 || inventory_type == 21;
    case WOW_EQUIP_OFF:
        return inventory_type == 13 || inventory_type == 22;
    case WOW_EQUIP_RANGED:
        return inventory_type == 15 || inventory_type == 25 || inventory_type == 26;
    default:
        return false;
    }
}

static uint32_t *Wow_EquipmentEntry(wowWeaponSlots_t *equipment, uint32_t destination) {
    switch (destination) {
    case WOW_EQUIP_MAIN: return &equipment->main;
    case WOW_EQUIP_OFF: return &equipment->off;
    case WOW_EQUIP_RANGED: return &equipment->ranged;
    default: return NULL;
    }
}

bool Wow_EquipmentValid(wowWeaponSlots_t const *equipment, uint32_t level) {
    if (!equipment) return false;
    uint32_t const entries[] = { equipment->main, equipment->off, equipment->ranged };
    FOR_LOOP(i, 3) {
        uint32_t entry = entries[i];
        if (!entry) continue;
        wowWeapon_t const *weapon = Wow_WeaponByEntry(entry);
        if (!weapon || weapon->required_level > level ||
            !Wow_EquipmentSlotAccepts(weapon->inventory_type, i)) return false;
    }
    if (equipment->main && equipment->off) {
        wowWeapon_t const *main = Wow_WeaponByEntry(equipment->main);
        if (!main || main->inventory_type == 17) return false;
    }
    return true;
}

static bool Wow_EquipmentCanChange(edict_t *player, wowClient_t **client_out) {
    if (!player || !player->inuse || !player->client) return false;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    if (!local || local->dead || !local->health ||
        local->attack_time || local->cast_spell != SPELL_NONE || local->cast_release_time ||
        Wow_EntityAffectingCombat(player)) return false;
    wowClient_t *client = (wowClient_t *)player->client;
    if (!client->inventory_initialized) return false;
    if (client_out) *client_out = client;
    return true;
}

bool Wow_EquipFromInventory(edict_t *player, uint32_t slot, uint32_t destination) {
    wowClient_t *client;
    if (!Wow_EquipmentCanChange(player, &client) || slot >= WOW_UI_INVENTORY_SLOTS) return false;
    wowHudIcon_t *incoming = &client->inventory[slot];
    if (!incoming->icon[0] || incoming->count != 1 || !incoming->item_id) return false;
    wowWeapon_t const *weapon = Wow_WeaponByEntry(incoming->item_id);
    uint32_t level = player->client->ps.stats[WOW_STAT_LEVEL];
    if (!weapon || weapon->required_level > level ||
        !Wow_EquipmentSlotAccepts(weapon->inventory_type, destination)) return false;

    uint32_t *destination_entry = Wow_EquipmentEntry(&client->equipment, destination);
    if (!destination_entry) return false;
    wowWeaponSlots_t proposed = client->equipment;
    *Wow_EquipmentEntry(&proposed, destination) = incoming->item_id;
    if (!Wow_EquipmentValid(&proposed, level)) return false;

    uint32_t displaced_entry = *destination_entry;
    if (displaced_entry == incoming->item_id) return true;

    wowHudIcon_t displaced;
    memset(&displaced, 0, sizeof(displaced));
    if (displaced_entry && !Wow_WeaponItem(displaced_entry, &displaced)) return false;
    if (displaced_entry) {
        displaced.count = 1;
        /* A one-item weapon can be exchanged in its own inventory slot atomically. */
        *incoming = displaced;
    } else {
        if (!Wow_StorageRemove(client->inventory, WOW_UI_INVENTORY_SLOTS, slot, 1)) return false;
    }
    *destination_entry = weapon->entry;
    return true;
}

bool Wow_UnequipToInventory(edict_t *player, uint32_t destination) {
    wowClient_t *client;
    if (!Wow_EquipmentCanChange(player, &client)) return false;
    uint32_t *entry = Wow_EquipmentEntry(&client->equipment, destination);
    if (!entry || !*entry) return false;
    wowHudIcon_t item;
    if (!Wow_WeaponItem(*entry, &item)) return false;
    item.count = 1;
    if (!Wow_InventoryAdd(client, &item)) return false;
    *entry = 0;
    return true;
}
