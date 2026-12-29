#include "g_wow_local.h"
#include "g_proficiency.h"

uint32_t Wow_GearEntry(wowWeaponSlots_t const *gear, uint32_t slot) {
    switch (slot) {
    case WOW_EQUIP_MAIN: return gear->main;
    case WOW_EQUIP_OFF: return gear->off;
    case WOW_EQUIP_RANGED: return gear->ranged;
    default: return slot < WOW_EQUIP_COUNT ? gear->clothing[slot - WOW_EQUIP_CHEST] : 0;
    }
}

static void Wow_SetGear(wowWeaponSlots_t *gear, uint32_t slot, wowHudIcon_t const *item) {
    uint32_t entry = item ? item->item_id : 0;
    switch (slot) {
    case WOW_EQUIP_MAIN: gear->main = entry; break;
    case WOW_EQUIP_OFF: gear->off = entry; break;
    case WOW_EQUIP_RANGED: gear->ranged = entry; break;
    default: gear->clothing[slot - WOW_EQUIP_CHEST] = entry; break;
    }
    gear->wear[slot] = item ? item->wear : 0;
    if (slot == WOW_EQUIP_CHEST) gear->reinforced_chest = item ? item->reinforced : 0;
}

uint16_t Wow_GearDurability(uint32_t entry) {
    if (!entry) return 0;
    wowArmor_t const *armor = Wow_ArmorByEntry(entry);
    if (armor) return armor->durability;
    wowWeapon_t const *weapon = Wow_WeaponByEntry(entry);
    return weapon ? weapon->max_durability : 0;
}

bool Wow_GearBroken(wowWeaponSlots_t const *gear, uint32_t slot) {
    return slot < WOW_EQUIP_COUNT && gear->wear[slot] &&
           gear->wear[slot] >= Wow_GearDurability(Wow_GearEntry(gear, slot));
}

static bool Wow_EquipmentSlotAccepts(uint32_t type, uint32_t slot) {
    switch (slot) {
    case WOW_EQUIP_MAIN: return type == 13 || type == 17 || type == 21;
    case WOW_EQUIP_OFF: return type == 13 || type == 22;
    case WOW_EQUIP_RANGED: return type == 15 || type == 25 || type == 26;
    default: return false;
    }
}

/* The class-independent checks also validate serialized item identities and wear. */
bool Wow_EquipmentValid(wowWeaponSlots_t const *gear, uint32_t level) {
    if (!gear || gear->reinforced_chest > 1 || (gear->reinforced_chest && !gear->clothing[WOW_CLOTH_CHEST]))
        return false;
    FOR_LOOP(i, WOW_EQUIP_COUNT) {
        uint32_t entry = Wow_GearEntry(gear, i);
        if (gear->wear[i] > Wow_GearDurability(entry)) return false;
        if (!entry) continue;
        wowArmor_t const *armor = Wow_ArmorByEntry(entry);
        if (armor) {
            uint32_t slot = armor->slot == WOW_SHIELD ? WOW_EQUIP_OFF : WOW_EQUIP_CHEST + armor->slot;
            if (i != slot || (entry == 2302 && level < 3)) return false;
            continue;
        }
        wowWeapon_t const *weapon = Wow_WeaponByEntry(entry);
        if (!weapon || weapon->required_level > level || !Wow_EquipmentSlotAccepts(weapon->inventory_type, i))
            return false;
        if (i == WOW_EQUIP_MAIN && gear->off && weapon->inventory_type == 17) return false;
    }
    return true;
}

bool Wow_EquipmentAllowed(wowWeaponSlots_t const *gear, uint32_t level, uint32_t class_id) {
    if (!Wow_EquipmentValid(gear, level)) return false;
    if (gear->clothing[WOW_CLOTH_FEET] == 2302 && (class_id == 5 || class_id == 8 || class_id == 9)) return false;
    FOR_LOOP(i, 3) {
        uint32_t entry = Wow_GearEntry(gear, i);
        if (!entry) continue;
        if (Wow_ArmorByEntry(entry)) {
            if (class_id != WOW_CLASS_WARRIOR && class_id != WOW_CLASS_PALADIN && class_id != 7) return false;
            continue;
        }
        wowWeaponUse_t use = {.weapon = Wow_WeaponByEntry(entry), .class_id = class_id,
                              .level = level, .offhand = i == WOW_EQUIP_OFF};
        if (!Wow_WeaponUseAllowed(&use)) return false;
    }
    return true;
}

static wowClient_t *Wow_EquipmentOwner(edict_t *player) {
    if (!player || !player->inuse || !player->client) return NULL;
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    wowClient_t *client = (wowClient_t *)player->client;
    if (!local || local->dead || !local->health || !client->inventory_initialized || client->taxi_flying ||
        local->attack_time || local->cast_spell != SPELL_NONE || local->cast_release_time ||
        client->ranged_target || Wow_EntityAffectingCombat(player)) return NULL;
    return client;
}

bool Wow_EquipFromInventory(edict_t *player, uint32_t slot, uint32_t destination) {
    wowClient_t *client = Wow_EquipmentOwner(player);
    if (!client || slot >= WOW_UI_INVENTORY_SLOTS || destination >= WOW_EQUIP_COUNT) return false;
    wowHudIcon_t *incoming = &client->inventory[slot];
    if (!incoming->icon[0] || incoming->count != 1 || !incoming->item_id) return false;
    if (destination >= WOW_EQUIP_CHEST && incoming->item_id > UINT16_MAX) return false;
    wowWeaponSlots_t proposed = client->equipment;
    Wow_SetGear(&proposed, destination, incoming);
    uint32_t level = player->client->ps.stats[WOW_STAT_LEVEL];
    if (!Wow_EquipmentAllowed(&proposed, level, client->character_class)) return false;

    /* Stage the complete exchange before changing either owner, including two
     * copies of the same item with different durability. */
    uint32_t old = Wow_GearEntry(&client->equipment, destination);
    wowHudIcon_t displaced = {0};
    if (old && !Wow_WeaponItem(old, &displaced)) return false;
    displaced.wear = client->equipment.wear[destination];
    if (destination == WOW_EQUIP_CHEST) displaced.reinforced = client->equipment.reinforced_chest;
    *incoming = displaced;
    client->equipment = proposed;
    return true;
}

bool Wow_UnequipToInventory(edict_t *player, uint32_t slot) {
    wowClient_t *client = Wow_EquipmentOwner(player);
    if (!client || slot >= WOW_EQUIP_COUNT) return false;
    uint32_t entry = Wow_GearEntry(&client->equipment, slot);
    wowHudIcon_t item;
    if (!entry || !Wow_WeaponItem(entry, &item)) return false;
    item.wear = client->equipment.wear[slot];
    if (slot == WOW_EQUIP_CHEST) item.reinforced = client->equipment.reinforced_chest;
    if (!Wow_InventoryAdd(client, &item)) return false;
    Wow_SetGear(&client->equipment, slot, NULL);
    return true;
}
