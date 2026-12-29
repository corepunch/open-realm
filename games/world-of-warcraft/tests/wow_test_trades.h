static void wow_trade_command(struct game_export *game, edict_t *player, char const *cmd, uint32_t id) {
    char value[16];
    snprintf(value, sizeof(value), "%u", id);
    game->ClientCommand(player, 2, (cstring_t[]){cmd, value});
}

static void wow_trade_interact(struct game_export *game, edict_t *player, edict_t *target) {
    char value[16];
    snprintf(value, sizeof(value), "%u", target->s.number);
    game->ClientCommand(player, 2, (cstring_t[]){"interact", value});
}

static edict_t *wow_trade_fixture_npc(uint32_t entry, edict_t *player) {
    edict_t *npc = Wow_Spawn();
    if (!npc) return NULL;
    wowEntityLocal_t *local = Wow_EntityLocal(npc);
    local->creature_entry = entry;
    local->health = 1;
    local->hostile = false;
    npc->s.origin = player->s.origin;
    npc->s.origin2 = player->s.origin2;
    return npc;
}

static void wow_trade_set_reagent(wowClient_t *client, uint32_t item, char const *name, char const *icon) {
    memset(client->inventory, 0, sizeof(client->inventory));
    client->inventory[0].item_id = item;
    client->inventory[0].count = 3;
    snprintf(client->inventory[0].name, sizeof(client->inventory[0].name), "%s", name);
    snprintf(client->inventory[0].icon, sizeof(client->inventory[0].icon), "%s", icon);
}

TEST(wow_game, skinning_leatherworking_and_later_first_aid_use_trainer_and_craft_routes) {
    struct game_export *game = init_game();
    T_ASSERT(game->LoadMap("World/Maps/Azeroth/Azeroth.wdt", test_loading_frame));
    edict_t *player = &wow_edicts[0];
    wowClient_t *client = &wow_clients[0];
    wowEntityLocal_t *local = Wow_EntityLocal(player);
    local->experience = 200000;
    local->copper = 20000;
    local->health = 1;
    game->RunFrame();
    T_ASSERT(player->client->ps.stats[WOW_STAT_LEVEL] >= 20);

    edict_t *skin_trainer = wow_trade_fixture_npc(6306, player);
    edict_t *leather_trainer = wow_trade_fixture_npc(1385, player);
    edict_t *first_aid_trainer = wow_trade_fixture_npc(5759, player);
    T_NOT_NULL(skin_trainer);
    T_NOT_NULL(leather_trainer);
    T_NOT_NULL(first_aid_trainer);
    if (!skin_trainer || !leather_trainer || !first_aid_trainer) { game->Shutdown(); return; }

    wow_trade_interact(game, player, skin_trainer);
    wow_trade_command(game, player, "train_trade", WOW_PROFESSION_SKINNING);
    T_EQ(client->profession.skinning, 1);
    T_EQ(local->copper, 19900);
    wow_trade_interact(game, player, leather_trainer);
    wow_trade_command(game, player, "train_trade", WOW_PROFESSION_LEATHERWORKING);
    T_EQ(client->profession.leatherworking, 1);
    T_ASSERT(Wow_RecipeKnown(&client->profession, Wow_RecipeBySpell(2149)));

    memset(client->inventory, 0, sizeof(client->inventory));
    FOR_LOOP(i, 3) {
        edict_t *corpse = Wow_Spawn();
        T_NOT_NULL(corpse);
        if (!corpse) { game->Shutdown(); return; }
        wowEntityLocal_t *body = Wow_EntityLocal(corpse);
        body->creature_entry = 113;
        body->dead = true;
        body->think = Wow_RunCorpseFrame;
        body->corpse_timer = 60000;
        corpse->s.origin = player->s.origin;
        corpse->s.origin2 = player->s.origin2;
        wow_trade_interact(game, player, corpse);
        T_ASSERT(body->skinned);
        uint32_t count = client->inventory[0].count;
        wow_trade_interact(game, player, corpse);
        T_EQ(client->inventory[0].count, count);
    }
    T_EQ(client->profession.skinning, 4);
    T_EQ(client->inventory[0].item_id, 2318);
    T_EQ(client->inventory[0].count, 3);

    wow_trade_interact(game, player, leather_trainer);
    wow_trade_command(game, player, "train_recipe", 2152);
    T_ASSERT(Wow_RecipeKnown(&client->profession, Wow_RecipeBySpell(2152)));
    wow_trade_command(game, player, "craft", 2149);
    T_EQ(client->craft_ms, WOW_CRAFT_TIME);
    FOR_LOOP(i, WOW_CRAFT_TIME / FRAMETIME) game->RunFrame();
    T_EQ(client->craft_ms, 0);
    bool boots_created = false;
    FOR_LOOP(slot, WOW_UI_INVENTORY_SLOTS) {
        if (client->inventory[slot].item_id == 2302) boots_created = true;
        T_ASSERT(client->inventory[slot].item_id != 2318);
    }
    T_ASSERT(boots_created);
    T_EQ(client->profession.leatherworking, 2);
    game->ClientCommand(player, 3, (cstring_t[]){"equip", "0", "feet"});
    T_EQ(client->equipment.clothing[WOW_CLOTH_FEET], 2302);

    wow_trade_interact(game, player, first_aid_trainer);
    client->profession.skill = 50;
    wow_trade_command(game, player, "train_trade", WOW_PROFESSION_FIRST_AID);
    T_EQ(client->profession.cap, 150);
    client->profession.skill = 125;
    wow_trade_command(game, player, "train_trade", WOW_PROFESSION_FIRST_AID);
    T_EQ(client->profession.cap, 225);
    client->profession.skill = 210;
    uint32_t recipes[] = {3277, 3278, 7928, 7929, 10838, 10839};
    FOR_LOOP(i, sizeof(recipes) / sizeof(*recipes)) wow_trade_command(game, player, "train_recipe", recipes[i]);
    T_ASSERT(client->profession.flags & WOW_PROFESSION_KNOWN_HEAVY_MAGEWEAVE);
    uint32_t spells[] = {3277, 7928, 10838};
    uint32_t reagents[] = {2592, 4306, 4338};
    char const *names[] = {"Wool Cloth", "Silk Cloth", "Mageweave Cloth"};
    char const *icons[] = {"Interface\\Icons\\INV_Fabric_Wool_01.blp", "Interface\\Icons\\INV_Fabric_Silk_01.blp",
        "Interface\\Icons\\INV_Fabric_Mageweave_01.blp"};
    uint32_t outputs[] = {3530, 6450, 8544};
    FOR_LOOP(i, sizeof(spells) / sizeof(*spells)) {
        wow_trade_set_reagent(client, reagents[i], names[i], icons[i]);
        wow_trade_command(game, player, "craft", spells[i]);
        T_EQ(client->craft_ms, WOW_CRAFT_TIME);
        FOR_LOOP(t, WOW_CRAFT_TIME / FRAMETIME) game->RunFrame();
        bool found = false;
        FOR_LOOP(slot, WOW_UI_INVENTORY_SLOTS) if (client->inventory[slot].item_id == outputs[i]) found = true;
        T_ASSERT(found);
    }

    wow_trade_set_reagent(client, 4306, "Silk Cloth", "Interface\\Icons\\INV_Fabric_Silk_01.blp");
    FOR_LOOP(slot, WOW_UI_INVENTORY_SLOTS) {
        if (slot == 0) continue;
        client->inventory[slot].item_id = 700000 + slot;
        client->inventory[slot].count = 1;
        snprintf(client->inventory[slot].name, sizeof(client->inventory[slot].name), "Fixture item");
        snprintf(client->inventory[slot].icon, sizeof(client->inventory[slot].icon), "fixture");
    }
    wow_trade_command(game, player, "craft", 7928);
    T_EQ(client->craft_ms, 0);
    game->Shutdown();
}
