#include "shared/test.h"
#include "game/g_wow_local.h"
#include "game/g_equipment.h"

void Wow_TestInitializeGame(void);

static void reset_equipment_player(void) {
    Wow_TestInitializeGame();
    wowClient_t *client = &wow_clients[0];
    client->inventory_initialized = true;
    client->character_class = WOW_CLASS_WARRIOR;
    memset(client->inventory, 0, sizeof(client->inventory));
    memset(&client->equipment, 0, sizeof(client->equipment));
    wow_edicts[0].inuse = true;
    wow_edicts[0].client = &client->client;
    wow_entity_locals[0].dead = false;
    wow_entity_locals[0].health = 100;
    wow_entity_locals[0].enemy = NULL;
    wow_entity_locals[0].cast_spell = SPELL_NONE;
    wow_edicts[0].client->ps.stats[WOW_STAT_LEVEL] = 20;
}

static bool put_weapon(uint32_t slot, uint32_t entry) {
    wowHudIcon_t item;
    memset(&item, 0, sizeof(item));
    if (!Wow_WeaponItem(entry, &item)) return false;
    item.count = 1;
    wow_clients[0].inventory[slot] = item;
    return true;
}

TEST(wow_equipment, validates_weapon_slots_levels_and_two_hand_conflict) {
    wowWeaponSlots_t eq = { .main = 25 };
    T_ASSERT(Wow_EquipmentValid(&eq, 1));
    eq.main = 35;
    T_ASSERT(Wow_EquipmentValid(&eq, 1));
    eq.main = 2504;
    T_ASSERT(!Wow_EquipmentValid(&eq, 20));
    eq.main = 35; eq.off = 727;
    T_ASSERT(!Wow_EquipmentValid(&eq, 20));
    eq.main = 25; eq.off = 727;
    T_ASSERT(!Wow_EquipmentValid(&eq, 4));
    T_ASSERT(Wow_EquipmentValid(&eq, 5));
    eq.off = 999999;
    T_ASSERT(!Wow_EquipmentValid(&eq, 60));
}

TEST(wow_equipment, equips_and_exchanges_without_losing_items) {
    reset_equipment_player();
    edict_t *player = &wow_edicts[0];
    T_ASSERT(put_weapon(0, 25));
    T_ASSERT(Wow_EquipFromInventory(player, 0, WOW_EQUIP_MAIN));
    T_EQ(wow_clients[0].equipment.main, 25);
    T_EQ(wow_clients[0].inventory[0].count, 0);

    T_ASSERT(put_weapon(1, 37));
    T_ASSERT(Wow_EquipFromInventory(player, 1, WOW_EQUIP_MAIN));
    T_EQ(wow_clients[0].equipment.main, 37);
    T_EQ(wow_clients[0].inventory[1].item_id, 25);
    T_EQ(wow_clients[0].inventory[1].count, 1);
    T_ASSERT(Wow_UnequipToInventory(player, WOW_EQUIP_MAIN));
    T_EQ(wow_clients[0].equipment.main, 0);
    T_EQ(wow_clients[0].inventory[0].count + wow_clients[0].inventory[1].count, 2);
}

TEST(wow_equipment, rejects_invalid_and_conflicting_operations_without_mutation) {
    reset_equipment_player();
    edict_t *player = &wow_edicts[0];
    T_ASSERT(put_weapon(0, 35));
    T_ASSERT(!Wow_EquipFromInventory(player, 0, WOW_EQUIP_OFF));
    T_EQ(wow_clients[0].inventory[0].item_id, 35);
    T_ASSERT(Wow_EquipFromInventory(player, 0, WOW_EQUIP_MAIN));
    T_ASSERT(put_weapon(1, 727));
    T_ASSERT(!Wow_EquipFromInventory(player, 1, WOW_EQUIP_OFF));
    T_EQ(wow_clients[0].inventory[1].item_id, 727);
    T_EQ(wow_clients[0].equipment.main, 35);
}

TEST(wow_equipment, full_inventory_preserves_equipment_on_unequip_failure) {
    reset_equipment_player();
    wowClient_t *client = &wow_clients[0];
    client->equipment.main = 25;
    FOR_LOOP(i, WOW_UI_INVENTORY_SLOTS) {
        client->inventory[i].icon[0] = 'x';
        client->inventory[i].item_id = 100000 + i;
        client->inventory[i].count = 1;
    }
    T_ASSERT(!Wow_UnequipToInventory(&wow_edicts[0], WOW_EQUIP_MAIN));
    T_EQ(client->equipment.main, 25);
}

TEST(wow_equipment, full_backpack_allows_exchange_but_no_free_unequip) {
    reset_equipment_player();
    edict_t *player = &wow_edicts[0];
    wowClient_t *client = &wow_clients[0];
    client->equipment.main = 37;
    FOR_LOOP(i, WOW_UI_INVENTORY_SLOTS)
        client->inventory[i] = (wowHudIcon_t){ .item_id = 117, .icon = "food", .count = 1 };
    T_ASSERT(put_weapon(4, 25));
    T_ASSERT(Wow_EquipFromInventory(player, 4, WOW_EQUIP_MAIN));
    T_EQ(client->equipment.main, 25);
    T_EQ(client->inventory[4].item_id, 37);
    T_ASSERT(!Wow_UnequipToInventory(player, WOW_EQUIP_MAIN));
    T_EQ(client->equipment.main, 25);
    T_EQ(client->inventory[4].item_id, 37);
}

TEST(wow_equipment, armor_slots_shield_conflicts_and_wear_survive_exchanges) {
    reset_equipment_player();
    wowClient_t *client = &wow_clients[0];
    edict_t *player = &wow_edicts[0];
    client->character_class = WOW_CLASS_WARRIOR;
    T_ASSERT(put_weapon(0, 193));
    T_ASSERT(!Wow_EquipFromInventory(player, 0, WOW_EQUIP_HANDS));
    T_ASSERT(Wow_EquipFromInventory(player, 0, WOW_EQUIP_CHEST));
    T_EQ(client->equipment.clothing[0], 193);
    T_ASSERT(put_weapon(1, 2210));
    T_ASSERT(Wow_EquipFromInventory(player, 1, WOW_EQUIP_OFF));
    T_ASSERT(put_weapon(1, 35));
    T_ASSERT(!Wow_EquipFromInventory(player, 1, WOW_EQUIP_MAIN));
    client->equipment.wear[WOW_EQUIP_OFF] = 7;
    T_ASSERT(Wow_UnequipToInventory(player, WOW_EQUIP_OFF));
    T_EQ(client->inventory[0].wear, 7);
    client->character_class = WOW_CLASS_MAGE;
    T_ASSERT(!Wow_EquipFromInventory(player, 0, WOW_EQUIP_OFF));
    T_EQ(client->inventory[0].wear, 7);
}

TEST(wow_equipment, identical_weapons_keep_individual_wear_and_break_independently) {
    reset_equipment_player();
    wowClient_t *client = &wow_clients[0];
    client->character_class = WOW_CLASS_WARRIOR;
    client->equipment.main = 37;
    client->equipment.wear[0] = 20;
    T_ASSERT(Wow_GearBroken(&client->equipment, WOW_EQUIP_MAIN));
    T_ASSERT(put_weapon(3, 37));
    client->inventory[3].wear = 3;
    T_ASSERT(Wow_EquipFromInventory(&wow_edicts[0], 3, WOW_EQUIP_MAIN));
    T_EQ(client->inventory[3].wear, 20);
    T_EQ(client->equipment.wear[0], 3);
    T_ASSERT(!Wow_GearBroken(&client->equipment, WOW_EQUIP_MAIN));
    client->equipment.wear[0] = 21;
    T_ASSERT(!Wow_EquipmentValid(&client->equipment, 20));
}
