/*
 * t_items.c — Authoritative world-item and phase-one inventory tests.
 */
#ifdef BZ_TESTS

#include "test.h"
#include "../g_local.h"
#include "../skills/s_skills.h"
#include "jass/jass.h"

edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void setup_test_world(void);
void CM_SetupTestPathmap(uint32_t width, uint32_t height, uint8_t const *cells);
void CM_SetupTestWorldBounds(box2_t const *bounds);
void CM_ProcessPathJobs(uint32_t work_budget);
void reset_entities(void);
bool run_test_jass(cstring_t src);
slkTestData_t *parse_slk_string(char const *slk_text);
void free_slk_rows(slkTestData_t *rows);

static uint32_t inventory_refresh_unicast_count;
static edict_t *inventory_refresh_unicast_target;
static bool inventory_refresh_layout_pending;
static bool inventory_refresh_saw_inventory_layer;
static bool inventory_refresh_saw_other_layer;
static PATHSTR inventory_panel_images[8];
static uint32_t inventory_panel_image_count;
static uiFrame_t inventory_panel_frame;
static bool inventory_panel_frame_seen;
static bool inventory_panel_cooldown_frame_seen;
static uiCommandButton_t inventory_panel_cooldown_state;
static float inventory_panel_cooldown_fraction;
static bool inventory_panel_charge_three_seen;

/* Supply a valid target callback so the Cancel command exercises target-mode cleanup. */
static bool item_test_target_callback(edict_t *clent, edict_t *target) {
    (void)clent;
    (void)target;
    return false;
}

/* Supply a valid point callback for the same target-mode cleanup test. */
static bool item_test_location_callback(edict_t *clent, vec2_t const *location) {
    (void)clent;
    (void)location;
    return false;
}

static void item_noop_write(pfWriteType_t type, void const *value) {
    (void)type;
    (void)value;
}

static void item_noop_unicast(edict_t *ent) {
    (void)ent;
}

/* Observe only built-in floating-text events while exercising real powerup
 * pickup paths. Other inventory and sound messages are unrelated. */
typedef struct {
    bool next_is_temp_type, pending_resource_text;
    uint32_t unicasts, multicasts;
    edict_t *recipient;
    edict_t *recipients[MAX_CLIENTS];
    char text[32];
} pickupTextCapture_t;
static pickupTextCapture_t pickup_text_capture;

static void pickup_text_write(pfWriteType_t type, void const *value) {
    if (type == PF_BYTE && value) {
        int32_t const code = *(int32_t const *)value;
        if (pickup_text_capture.next_is_temp_type) {
            pickup_text_capture.pending_resource_text = code == TE_FLOATING_TEXT;
            pickup_text_capture.next_is_temp_type = false;
        } else if (code == svc_temp_entity) {
            pickup_text_capture.next_is_temp_type = true;
        }
    }
    if (pickup_text_capture.pending_resource_text && type == PF_STRING && value)
        strlcpy(pickup_text_capture.text, value, sizeof(pickup_text_capture.text));
}

static void pickup_text_unicast(edict_t *viewer) {
    if (pickup_text_capture.pending_resource_text) {
        uint32_t const slot = pickup_text_capture.unicasts++;
        pickup_text_capture.recipient = viewer;
        if (slot < MAX_CLIENTS) pickup_text_capture.recipients[slot] = viewer;
    }
    pickup_text_capture.pending_resource_text = false;
    pickup_text_capture.next_is_temp_type = false;
}

static void pickup_text_multicast(vec3_t const *origin, multicast_t to) {
    (void)origin; (void)to;
    if (pickup_text_capture.pending_resource_text) pickup_text_capture.multicasts++;
    pickup_text_capture.pending_resource_text = false;
    pickup_text_capture.next_is_temp_type = false;
}

static int pickup_text_font(cstring_t name, uint32_t size) {
    (void)name; (void)size;
    return 17;
}

static int capture_inventory_panel_image(cstring_t name) {
    uint32_t index = inventory_panel_image_count;
    if (index < sizeof(inventory_panel_images) / sizeof(inventory_panel_images[0]))
        snprintf(inventory_panel_images[index], sizeof(inventory_panel_images[index]), "%s", name ? name : "");
    inventory_panel_image_count++;
    return (int)(index + 1);
}

static void reset_inventory_panel_capture(void) {
    memset(inventory_panel_images, 0, sizeof(inventory_panel_images));
    inventory_panel_image_count = 0;
    memset(&inventory_panel_frame, 0, sizeof(inventory_panel_frame));
    inventory_panel_frame_seen = false;
    inventory_panel_cooldown_frame_seen = false;
    memset(&inventory_panel_cooldown_state, 0, sizeof(inventory_panel_cooldown_state));
    inventory_panel_cooldown_fraction = 0.0f;
    inventory_panel_charge_three_seen = false;
}

static void capture_inventory_refresh_write(pfWriteType_t type, void const *value) {
    int32_t byte;

    if (type == PF_UIFRAME && value) {
        inventory_panel_frame = *(uiFrame_t const *)value;
        inventory_panel_frame_seen = true;
        if (inventory_panel_frame.flags.type == FT_STRING && inventory_panel_frame.text &&
            !strcmp(inventory_panel_frame.text, "3"))
            inventory_panel_charge_three_seen = true;
        if ((inventory_panel_frame.flagsvalue & UIFLAG_RADIAL_SHADE) &&
            inventory_panel_frame.buffer.size == sizeof(inventory_panel_cooldown_state) &&
            inventory_panel_frame.buffer.data) {
            inventory_panel_cooldown_state = *(uiCommandButton_t const *)inventory_panel_frame.buffer.data;
            inventory_panel_cooldown_fraction = inventory_panel_frame.value;
            inventory_panel_cooldown_frame_seen = true;
        }
        return;
    }
    if (type != PF_BYTE || !value) {
        return;
    }
    byte = *(int32_t const *)value;
    if (inventory_refresh_layout_pending) {
        if (byte == LAYER_INVENTORY) {
            inventory_refresh_saw_inventory_layer = true;
        } else {
            inventory_refresh_saw_other_layer = true;
        }
        inventory_refresh_layout_pending = false;
        return;
    }
    inventory_refresh_layout_pending = byte == svc_layout;
}

static void capture_inventory_refresh_unicast(edict_t *ent) {
    inventory_refresh_unicast_count++;
    inventory_refresh_unicast_target = ent;
}

static void reset_inventory_refresh_capture(void) {
    inventory_refresh_unicast_count = 0;
    inventory_refresh_unicast_target = NULL;
    inventory_refresh_layout_pending = false;
    inventory_refresh_saw_inventory_layer = false;
    inventory_refresh_saw_other_layer = false;
}

static edict_t *make_item_test_inventory_unit(float x, float y) {
    static UnitAbilities_t abilities = { .abilList = "AInv", .heroAbilList = "" };
    edict_t *unit = alloc_test_unit(MAKEFOURCC('H','p','a','l'), x, y);
    unit->data.UnitAbilities = &abilities;
    unit->s.model = 1;
    unit->s.player = PLAYER_NEUTRAL_PASSIVE;
    unit->movetype = MOVETYPE_STEP;
    unit->collision = 16.0f;
    unit->health.value = 100.0f;
    unit->health.max_value = 100.0f;
    unit->unitinfo.MoveSpeed = 270.0f;
    unit->unitinfo.TurnSpeed = 1.0f;
    unit->stand = unit_stand;
    unit_stand(unit);
    gi.LinkEntity(unit);
    return unit;
}

static edict_t *make_item_test_world_item(uint32_t class_id, float x, float y) {
    edict_t *item = alloc_test_unit(class_id, x, y);
    item->s.model = 1;
    item->movetype = MOVETYPE_NONE;
    item->targtype = TARG_ITEM;
    G_AddItem(item);
    G_GetItem(item)->carrier = NULL;
    G_GetItem(item)->inventory_slot = -1;
    G_GetItem(item)->in_world = true;
    gi.LinkEntity(item);
    return item;
}

static edict_t *make_item_test_shop(float x, float y) {
    static UnitProfile_t profile;
    static UnitAbilities_t abilities = { .abilList = "Apit", .heroAbilList = "" };
    edict_t *shop = alloc_test_unit(MAKEFOURCC('h','f','o','o'), x, y);

    memset(&profile, 0, sizeof(profile));
    profile.sellItems = "spro";
    shop->data.UnitProfile = &profile;
    shop->data.UnitAbilities = &abilities;
    shop->s.player = PLAYER_NEUTRAL_PASSIVE;
    shop->collision = 32.0f;
    shop->spawn_time = G_Time();
    G_AddStock(shop);
    G_GetStock(shop)->item_slots = 11;
    gi.LinkEntity(shop);
    return shop;
}

static edict_t *make_unit_test_shop(float x, float y) {
    static UnitProfile_t profile;
    static UnitAbilities_t abilities = { .abilList = "Aneu,Asud", .heroAbilList = "" };
    edict_t *shop = alloc_test_unit(MAKEFOURCC('h','f','o','o'), x, y);

    memset(&profile, 0, sizeof(profile));
    profile.sellUnits = "nmer";
    shop->data.UnitProfile = &profile;
    shop->data.UnitAbilities = &abilities;
    shop->s.player = PLAYER_NEUTRAL_PASSIVE;
    shop->collision = 32.0f;
    shop->spawn_time = G_Time();
    G_AddStock(shop);
    G_GetStock(shop)->unit_slots = 11;
    gi.LinkEntity(shop);
    return shop;
}

static edict_t *make_unit_shop_patron(float x, float y, uint32_t player) {
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), x, y);
    unit->s.player = player;
    unit->health.value = unit->health.max_value = 100.0f;
    unit->movetype = MOVETYPE_STEP;
    unit->collision = 16.0f;
    unit->svflags |= SVF_MONSTER;
    gi.LinkEntity(unit);
    return unit;
}

/* Classification must preserve carried/consumed handles and leave non-item entities unmodified. */
TEST(wc3_items, validated_state_preserves_identity_and_never_allocates) {
    reset_entities();
    edict_t *ent = G_Spawn();
    ent->class_id = MAKEFOURCC('r','a','t','f');
    ent->targtype = TARG_ITEM;
    T_NULL(G_ItemState(NULL));
    T_NULL(G_ItemState(ent));
    T_NULL(ent->components);
    item_t *rec = G_AddItem(ent);
    ent->data.ItemData = NULL;
    T_NULL(G_ItemState(ent));
    rec->in_world = true;
    T_ASSERT(G_ItemState(ent) == rec);
    ent->targtype = TARG_NONE;
    T_NULL(G_ItemState(ent));
    T_ASSERT(G_GetItem(ent) == rec);
    ent->targtype = TARG_ITEM;
    ent->inuse = false;
    T_NULL(G_ItemState(ent));
    ent->inuse = true;
    uint32_t code = ent->class_id;
    ent->class_id = 0;
    T_NULL(G_ItemState(ent));
    ent->class_id = code;
    rec->in_world = false;
    rec->carrier = ent;
    T_ASSERT(G_ItemState(ent) == rec);
    rec->carrier = NULL;
    rec->pending_use_removal = true;
    T_ASSERT(G_ItemState(ent) == rec);
    rec->pending_use_removal = false;
    ItemData_t data = { .file = "test-item.mdx" };
    ent->data.ItemData = &data;
    T_ASSERT(G_ItemState(ent) == rec);
    data.file = NULL;
    T_NULL(G_ItemState(ent));
    ent->data.ItemData = NULL;
}

TEST(wc3_items, spawn_initializes_world_state) {
    edict_t *item = alloc_test_unit(MAKEFOURCC('r','a','t','f'), 32, 64);

    SP_SpawnItem(item);

    T_ASSERT(G_IsItem(item));
    T_ASSERT(G_GetItem(item)->in_world);
    T_NULL(G_GetItem(item)->carrier);
    T_EQ(G_GetItem(item)->inventory_slot, -1);
    T_EQ(item->targtype, TARG_ITEM);
    T_ASSERT(!(item->s.renderfx & RF_HIDDEN));
    T_ASSERT(!(item->svflags & SVF_NOCLIENT));
}

TEST(wc3_items, spawned_world_item_starts_on_authored_stand_frame) {
    ItemData_t data = { .file = "TestUI\\Models\\delayed_stand.mdx" };
    edict_t *item = alloc_test_unit(MAKEFOURCC('r','a','t','f'), 32, 64);
    item->data.ItemData = &data;

    SP_SpawnItem(item);

    T_ASSERT(item->s.model > 0);
    T_EQ(item->s.frame, 333);
}

/* An item is a widget. Read its authored life before and inside the pickup
 * trigger, including for a powerup awaiting end-of-event cleanup. */
TEST(wc3_items, jass_item_life_at_spawn_and_powerup_pickup) {
    char const items[] =
        "ID;PWXL;N;EBB;Y3;X5\n"
        "C;Y1;X1;K\"itemID\"\nC;Y1;X2;K\"file\"\nC;Y1;X3;K\"itemClass\"\nC;Y1;X4;K\"HP\"\nC;Y1;X5;K\"powerup\"\n"
        "C;Y2;X1;K\"ihl1\"\nC;Y2;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y2;X3;K\"Purchasable\"\nC;Y2;X4;K137\nC;Y2;X5;K\"TRUE\"\n"
        "C;Y3;X1;K\"ihl2\"\nC;Y3;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y3;X3;K\"Charged\"\nE\n";
    setup_test_world();
    slkTestData_t *rows = parse_slk_string(items), *old = G_SetSLKRows("ItemData", rows);
    T_NOT_NULL(old);
    if (!old) { free_slk_rows(rows); return; }
    T_EQ(G_ItemData(FS_SLKKey("ihl1"))->HP, 137);
    bool const ready = run_test_jass(
        "native GetManipulatedItem takes nothing returns item\n"
        "globals\n"
        "  real readLife = -1.\n"
        "endglobals\n"
        "function recordItemLife takes nothing returns nothing\n"
        "  set readLife = GetWidgetLife(GetManipulatedItem())\n"
        "endfunction\n"
        "function verifyLife takes nothing returns nothing\n"
        "  call BJassAssert(readLife == 137., \"pickup event lost item life\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local item a = CreateItem('ihl1', 64., 64.)\n"
        "  local item b = CreateItem('ihl2', 96., 64.)\n"
        "  call BJassAssert(a != null and b != null, \"test item creation\")\n"
        "  call BJassAssert(GetItemType(a) == ConvertItemType(4), \"itemClass alias\")\n"
        "  call BJassAssert(GetWidgetLife(b) == 0., \"do not invent absent HP\")\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(3), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(t, function recordItemLife)\n"
        "  call BJassAssert(GetWidgetLife(a) == 137., \"authored HP missing at spawn\")\n"
        "endfunction\n");
    T_ASSERT(ready);
    edict_t *item = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == FS_SLKKey("ihl1")) item = &g_edicts[i];
    }
    T_NOT_NULL(item);
    if (item) {
        T_FEQ(item->health.max_value, 137, 0.001f);
        T_FEQ(item->health.value, 137, 0.001f);
    }
    if (ready && item) {
        edict_t *hero = make_item_test_inventory_unit(64, 64);
        hero->s.player = 3;
        T_ASSERT(G_PickupItem(hero, item));
        T_ASSERT(G_ItemState(item) && G_ItemState(item)->pending_use_removal);
        G_RunEvents();
        jass_runevents(level.vm);
        jass_callbyname(level.vm, "verifyLife", true);
        jass_runevents(level.vm);
        T_ASSERT(!jass_rterror_pending(level.vm));
        G_RunConsumedItemFrees();
        T_ASSERT(!G_IsItem(item));
    }
    G_SetSLKRows("ItemData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, jass_item_life_script_override_survives_save) {
    char const items[] =
        "ID;PWXL;N;EBB;Y2;X5\n"
        "C;Y1;X1;K\"itemID\"\nC;Y1;X2;K\"file\"\nC;Y1;X3;K\"class\"\nC;Y1;X4;K\"HP\"\nC;Y1;X5;K\"uses\"\n"
        "C;Y2;X1;K\"ihl3\"\nC;Y2;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y2;X3;K\"Charged\"\nC;Y2;X4;K89\nC;Y2;X5;K3\nE\n";
    cstring_t path = Test_TempPath("wc3-item-widget-life.bin");
    setup_test_world();
    slkTestData_t *rows = parse_slk_string(items), *old = G_SetSLKRows("ItemData", rows);
    T_NOT_NULL(old);
    if (!old) { free_slk_rows(rows); return; }
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local item a = CreateItem('ihl3', 64., 64.)\n"
        "  call BJassAssert(a != null, \"charged item creation\")\n"
        "  call SetWidgetLife(a, 247.)\n"
        "  call BJassAssert(GetWidgetLife(a) == 247., \"unit-only life cap must not clamp items\")\n"
        "  call SetItemPawnable(a, true)\n"
        "endfunction\n"));
    edict_t *item = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == FS_SLKKey("ihl3")) item = &g_edicts[i];
    }
    T_NOT_NULL(item);
    if (item) {
        uint32_t const index = item->s.number;
        T_FEQ(item->health.max_value, 89, 0.001f);
        T_FEQ(item->health.value, 247, 0.001f);
        T_EQ(G_ItemCharges(item), 3);
        bool const written = WriteGame(path);
        T_ASSERT(written);
        if (written) {
            item->health.value = 1;
            item->health.max_value = 2;
            bool const loaded = ReadGame(path);
            T_ASSERT(loaded);
            if (loaded) {
                item = &g_edicts[index];
                T_ASSERT(G_IsItem(item));
                T_FEQ(item->health.value, 247, 0.001f);
                T_FEQ(item->health.max_value, 89, 0.001f);
                T_EQ(G_ItemCharges(item), 3);
                T_ASSERT(G_ItemState(item) && G_ItemState(item)->pawnable_set && G_ItemState(item)->pawnable);
            }
            remove(path);
        }
    }
    G_SetSLKRows("ItemData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, spawn_initializes_scroll_charges_from_item_data) {
    edict_t *item = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 32, 64);

    SP_SpawnItem(item);

    T_EQ(G_ItemCharges(item), 1);
}

TEST(wc3_items, change_time_item_uses_ability_hour_minute_and_duration) {
    ability_t const *ability;
    edict_t *player;
    edict_t *hero;

    setup_test_world();
    player = &g_edicts[0];
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    hero->s.player = 0;
    hero->health.value = hero->health.max_value = 100.0f;
    player->client->ps.number = 0;
    G_SelectEntity(player->client, hero);
    player->client->menu.ability_code = MAKEFOURCC('A','I','c','t');

    ability = FindAbilityForCommand("AIct");
    T_NOT_NULL(ability);
    T_ASSERT(ability->flags & AB_ITEM);
    {
        abilityitem_t item = S_AbilityItem(MAKEFOURCC('A','I','c','t'));
        abilityCall_t call = MAKE(abilityCall_t, .item = &item, .entity = player);
        T_ASSERT(S_AbilityMessage(player, A_ITEM_USE, &call));
    }
    T_ASSERT(level.timeofday.false_time.active);
    T_ASSERT(!level.timeofday.false_time.initialized);
    T_EQ(level.timeofday.false_time.hour, 18);
    T_EQ(level.timeofday.false_time.minute, 30);
    T_EQ(level.timeofday.false_time.ticks_remaining,
         (int32_t)(30.0f / ((float)FRAMETIME / 1000.0f)));
}

TEST(wc3_items, invisibility_item_uses_authored_duration_and_buff_status) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"Dur1\"\nC;Y1;X5;K\"HeroDur1\"\nC;Y1;X6;K\"BuffID1\"\n"
        "C;Y2;X1;K\"AIvi\"\nC;Y2;X2;K\"AIvi\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"3.5\"\nC;Y2;X5;K\"7.25\"\nC;Y2;X6;K\"Bixx\"\nE\n";
    slkTestData_t *rows, *old;
    edict_t *player;
    edict_t *hero;
    abilityitem_t item;
    abilityCall_t call;
    heroabilitystatus_t *status;

    setup_test_world();
    rows = parse_slk_string(slk);
    old = G_SetSLKRows("AbilityData", rows);
    player = &g_edicts[0];
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    hero->s.player = 0;
    hero->svflags |= SVF_MONSTER;
    hero->health.value = hero->health.max_value = 100.0f;
    player->client->ps.number = 0;
    G_SelectEntity(player->client, hero);
    player->client->menu.ability_code = MAKEFOURCC('A','I','v','i');
    item = S_AbilityItem(MAKEFOURCC('A','I','v','i'));
    T_EQ(item.ability->proc, CAbilityItemInvis);
    call = MAKE(abilityCall_t, .item = &item, .entity = player);

    T_ASSERT(S_AbilityMessage(player, A_ITEM_USE, &call));
    status = unit_findstatus(hero, MAKEFOURCC('B','i','x','x'));
    T_NOT_NULL(status);
    if (!status) {
        G_SetSLKRows("AbilityData", old);
        free_slk_rows(rows);
        return;
    }
    T_EQ(status->duration_ms, 7250);
    T_ASSERT(hero->s.renderfx & RF_HIDDEN);
    T_ASSERT(S_UnitUsesInvisibilityRenderFlag(hero));
    T_ASSERT(S_UnitIsInvisibleToPlayer(hero, 1));
    T_ASSERT(G_IsEntitySelected(player->client, hero));
    T_ASSERT(G_GetMainSelectedUnit(player->client) == hero);
    T_ASSERT(G_UnitCanControl(player->client, hero));

    level.time = status->timestamp;
    unit_updatestatuses(hero);
    T_NULL(unit_findstatus(hero, MAKEFOURCC('B','i','x','x')));
    T_ASSERT(!(hero->s.renderfx & RF_HIDDEN));
    T_ASSERT(S_AbilityMessage(player, A_ITEM_USE, &call));
    T_NOT_NULL(unit_findstatus(hero, MAKEFOURCC('B','i','x','x')));
    S_HumanBreakInvisibility(hero);
    T_NULL(unit_findstatus(hero, MAKEFOURCC('B','i','x','x')));
    T_ASSERT(!(hero->s.renderfx & RF_HIDDEN));

    memset(hero->unit_state->statuses, 0, sizeof(hero->unit_state->statuses));
    hero->s.renderfx &= ~RF_HIDDEN;
    FOR_LOOP(i, MAX_UNIT_STATUSES) {
        hero->unit_state->statuses[i].code = MAKEFOURCC('T','s','t','0') + (uint32_t)i;
        hero->unit_state->statuses[i].level = 1;
    }
    T_ASSERT(!S_AbilityMessage(player, A_ITEM_USE, &call));
    T_ASSERT(!(hero->s.renderfx & RF_HIDDEN));
    T_EQ(G_UnitStatusLevel(hero, MAKEFOURCC('B','i','x','x')), 0);

    memset(hero->unit_state->statuses, 0, sizeof(hero->unit_state->statuses));
    hero->s.renderfx &= ~RF_HIDDEN;
    hero->health.value = 0.0f;
    T_ASSERT(!S_AbilityMessage(player, A_ITEM_USE, &call));
    T_NULL(unit_findstatus(hero, MAKEFOURCC('B','i','n','v')));

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, stock_invisibility_item_applies_and_expires_binv) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"Dur1\"\nC;Y1;X5;K\"HeroDur1\"\nC;Y1;X6;K\"BuffID1\"\n"
        "C;Y2;X1;K\"AIvi\"\nC;Y2;X2;K\"AIvi\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"120\"\nC;Y2;X5;K\"120\"\nC;Y2;X6;K\"Binv\"\nE\n";
    slkTestData_t *rows, *old;
    edict_t *player;
    edict_t *hero;
    abilityitem_t item;
    abilityCall_t call;
    heroabilitystatus_t *status;

    setup_test_world();
    rows = parse_slk_string(slk);
    old = G_SetSLKRows("AbilityData", rows);
    player = &g_edicts[0];
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    hero->s.player = 0;
    hero->svflags |= SVF_MONSTER;
    hero->health.value = hero->health.max_value = 100.0f;
    player->client->ps.number = 0;
    G_SelectEntity(player->client, hero);
    player->client->menu.ability_code = MAKEFOURCC('A','I','v','i');
    item = S_AbilityItem(MAKEFOURCC('A','I','v','i'));
    call = MAKE(abilityCall_t, .item = &item, .entity = player);

    T_ASSERT(S_AbilityMessage(player, A_ITEM_USE, &call));
    status = unit_findstatus(hero, MAKEFOURCC('B','i','n','v'));
    T_NOT_NULL(status);
    if (status) {
        T_EQ(status->duration_ms, 120000);
        T_EQ(status->data, MAKEFOURCC('A','I','v','i'));
        T_ASSERT(hero->s.renderfx & RF_HIDDEN);
        level.time = status->timestamp;
        unit_updatestatuses(hero);
        T_NULL(unit_findstatus(hero, MAKEFOURCC('B','i','n','v')));
        T_ASSERT(!(hero->s.renderfx & RF_HIDDEN));
    }

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, inventory_capacity_comes_from_inventory_ability_data) {
    edict_t *standard = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    edict_t *small = alloc_test_unit(MAKEFOURCC('H','0','0','1'), 0, 0);
    edict_t *none = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);

    T_EQ(G_InventoryCapacity(standard), 6);
    T_EQ(G_InventoryCapacity(small), 2);
    T_EQ(G_InventoryCapacity(none), 0);
}

/* Rexxar's h003 is an object-data override of hhou, not a new game
 * subsystem. Use synthetic W3U/W3A records rather than original campaign
 * archives, which must not be required by the headless test suite. */
TEST(wc3_items, rexxar_stash_w3u_overrides_inherit_farm_and_inventory_ability) {
    uint32_t no_food = 0;
    float model_scale = 0.6f, selection_scale = 2.0f;
    char name[] = "Rexxar's Stash";
    char model[] = "buildings\\other\\WyvernCage\\WyvernCage.mdl";
    char abilities[] = "Aion,Avul";
    char upgrades[] = "Ropm";
    char prevention[] = "";
    char sound[] = "ArcaneObservatory";
    unitModification_t modifications[] = {
        { .modID = MAKEFOURCC('u','n','a','m'), .type = mod_string, .data = name },
        { .modID = MAKEFOURCC('u','m','d','l'), .type = mod_string, .data = model },
        { .modID = MAKEFOURCC('u','s','c','a'), .type = mod_real, .data = &model_scale },
        { .modID = MAKEFOURCC('u','s','s','c'), .type = mod_real, .data = &selection_scale },
        { .modID = MAKEFOURCC('u','a','b','i'), .type = mod_abilityList, .data = abilities },
        { .modID = MAKEFOURCC('u','p','g','r'), .type = mod_upgradeList, .data = upgrades },
        { .modID = MAKEFOURCC('u','p','a','p'), .type = mod_string, .data = prevention },
        { .modID = MAKEFOURCC('u','s','n','d'), .type = mod_string, .data = sound },
        { .modID = MAKEFOURCC('u','f','m','a'), .type = mod_int, .data = &no_food },
    };
    unitData_t stash_object = {
        .originalUnitID = MAKEFOURCC('h','h','o','u'),
        .newUnitID = MAKEFOURCC('h','0','0','3'),
        .numbeOfModifications = sizeof(modifications) / sizeof(modifications[0]),
        .modifications = modifications,
    };
    mapInfo_t mapinfo = { .num_userCreatedUnits = 1, .userCreatedUnits = &stash_object };
    mapInfo_t const *previous;
    edict_t *stash;
    setup_test_world();
    previous = level.mapinfo;
    level.mapinfo = &mapinfo;
    G_SetMapUnitOverrides(&mapinfo);
    stash = alloc_test_unit(stash_object.newUnitID, 320.0f, -1728.0f);
    T_STREQ(stash->data.UnitProfile->name, name);
    T_STREQ(stash->data.UnitUI->modelFile, model);
    T_FEQ(stash->data.UnitUI->modelScale, 0.6f, 0.0001f);
    T_FEQ(stash->data.UnitUI->selectionScale, 2.0f, 0.0001f);
    T_STREQ(stash->data.UnitAbilities->abilList, abilities);
    T_ASSERT(G_ActorHasSkill(stash, "Aion"));
    T_ASSERT(G_ActorHasSkill(stash, "Avul"));
    T_STREQ(stash->data.UnitBalance->upgrades, upgrades);
    T_STREQ(stash->data.UnitUI->soundLabel, sound);
    T_STREQ(stash->data.UnitBalance->preventPlace, prevention);
    T_EQ(stash->data.UnitBalance->foodMade, 0);
    T_FEQ(stash->s.origin2.x, 320.0f, 0.001f);
    T_FEQ(stash->s.origin2.y, -1728.0f, 0.001f);
    /* An associated upgrade is not a researched-upgrade grant. */
    T_EQ(G_GetPlayerTechResearchedLevel(&game.clients[0], MAKEFOURCC('R','o','p','m')), 0);
    G_SetMapUnitOverrides(NULL);
    level.mapinfo = previous;
}

TEST(wc3_items, rexxar_stash_backpack_six_slots_and_live_inventory_refresh) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\n"
        "C;Y1;X6;K\"DataC1\"\nC;Y1;X7;K\"DataD1\"\nC;Y1;X8;K\"DataE1\"\n"
        "C;Y2;X1;K\"Aion\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K1\n"
        "C;Y2;X4;K2\nC;Y2;X5;K1\nC;Y2;X6;K0\nC;Y2;X7;K1\nC;Y2;X8;K1\nE\n";
    slkTestData_t *rows, *old_rows;
    uint32_t const backpack = MAKEFOURCC('R','o','p','m');
    uint32_t six = 6;
    unitModification_t slot_override = {
        .modID = MAKEFOURCC('i','n','v','1'), .type = mod_int,
        .level = 1, .dataPointer = 1, .data = &six,
    };
    unitData_t original_ability = {
        .originalUnitID = MAKEFOURCC('A','i','o','n'),
        .numbeOfModifications = 1, .modifications = &slot_override,
    };
    mapInfo_t mapinfo = {
        .fileFormat = 25, .num_originalAbilities = 1,
        .originalAbilities = &original_ability,
    };
    static UnitAbilities_t stash_abilities = { .abilList = "Aion,Avul" };
    mapInfo_t const *previous;
    edict_t *stash, *player, *item;
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;

    setup_test_world();
    previous = level.mapinfo;
    rows = parse_slk_string(slk);
    old_rows = G_SetSLKRows("AbilityData", rows);
    level.mapinfo = &mapinfo;
    stash = alloc_test_unit(MAKEFOURCC('h','h','o','u'), 0, 0);
    stash->s.player = 0;
    stash->data.UnitAbilities = &stash_abilities;
    player = &g_edicts[0];
    player->client->connected = true;
    player->client->ps.number = 0;
    G_SelectEntity(player->client, stash);
    T_EQ(G_InventoryCapacity(stash), 0); /* no researched Ropm */
    T_ASSERT(!G_InventoryCanDropItems(stash));
    T_ASSERT(!G_InventoryCanUseItems(stash));

    /* Without an authored W3A capacity override this remains two slots. */
    G_SetPlayerTechResearched(player->client, backpack, 1);
    T_EQ(G_InventoryCapacity(stash), 2);
    G_SetMapAbilityOverrides(&mapinfo);
    T_EQ(G_InventoryCapacity(stash), 6);
    T_ASSERT(!G_InventoryCanUseItems(stash));
    T_ASSERT(G_InventoryCanGetItems(stash));
    T_ASSERT(G_InventoryCanDropItems(stash));

    /* Changing researched tech while the stash is selected must publish a
     * fresh inventory layer, not just dirty its command card. */
    gi.Write = capture_inventory_refresh_write;
    gi.unicast = capture_inventory_refresh_unicast;
    reset_inventory_refresh_capture();
    G_SetPlayerTechResearched(player->client, backpack, 0);
    T_EQ(G_InventoryCapacity(stash), 0);
    T_ASSERT(inventory_refresh_saw_inventory_layer);
    T_ASSERT(inventory_refresh_unicast_count > 0);
    reset_inventory_refresh_capture();
    G_AddPlayerTechResearched(player->client, backpack, 1);
    T_EQ(G_InventoryCapacity(stash), 6);
    T_ASSERT(inventory_refresh_saw_inventory_layer);
    T_ASSERT(inventory_refresh_unicast_count > 0);
    gi.Write = old_write;
    gi.unicast = old_unicast;

    /* A hidden selected unit is never a valid inventory interaction target;
     * ShowUnit(true) makes the original world entity selectable again. */
    stash->s.renderfx |= RF_HIDDEN;
    T_ASSERT(!G_IsEntitySelected(player->client, stash));
    stash->s.renderfx &= ~RF_HIDDEN;
    T_ASSERT(G_IsEntitySelected(player->client, stash));

    /* Scripted additions to a building use ordinary inventory objects. */
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 0, 0);
    T_ASSERT(G_AddItemToSlot(stash, item, 5));
    T_ASSERT(G_InventoryItem(stash, 5) == item);
    T_ASSERT(G_GetItem(item)->carrier == stash);

    G_SetMapAbilityOverrides(NULL);
    G_SetSLKRows("AbilityData", old_rows);
    free_slk_rows(rows);
    level.mapinfo = previous;
}

TEST(wc3_items, roc_hero_without_authored_inventory_gets_default_ainv_capacity) {
    UnitAbilities_t no_inventory = { .abilList = "", .heroAbilList = "AHhb" };
    edict_t *hero;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    hero->data.UnitAbilities = &no_inventory;

    T_ASSERT(G_UnitIsHero(hero));
    T_EQ(G_InventoryCapacity(hero), 6);
}

TEST(wc3_items, tft_hero_without_authored_inventory_does_not_get_roc_default) {
    UnitAbilities_t no_inventory = { .abilList = "", .heroAbilList = "AHhb" };
    edict_t *hero;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 25;
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    hero->data.UnitAbilities = &no_inventory;

    T_ASSERT(G_UnitIsHero(hero));
    T_EQ(G_InventoryCapacity(hero), 0);
}

/* ROC AIa1/AIa3/AIa6 are agility bonuses, not inventory capacities. The real
 * archive has these in this order and has no AInv row. Use ROC column names. */
static const char roc_inventory_slk[] =
    "ID;PWXL;N;EBB;Y6;X3\n"
    "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"Data11\"\n"
    "C;Y2;X1;K\"AIa1\"\nC;Y2;X2;K\"AIab\"\nC;Y2;X3;K\"1\"\n"
    "C;Y3;X1;K\"AIa3\"\nC;Y3;X2;K\"AIab\"\nC;Y3;X3;K\"3\"\n"
    "C;Y4;X1;K\"AIa6\"\nC;Y4;X2;K\"AIab\"\nC;Y4;X3;K\"6\"\n"
    "C;Y5;X1;K\"Aiv4\"\nC;Y5;X2;K\"AInv\"\nC;Y5;X3;K\"4\"\n"
    "C;Y6;X1;K\"Aiv0\"\nC;Y6;X2;K\"AInv\"\nC;Y6;X3;K\"0\"\nE\n";

TEST(wc3_items, roc_hero_inventory_does_not_read_attribute_bonus_as_capacity) {
    UnitAbilities_t abilities[] = { { .abilList = "" }, { .abilList = "AInv" }, { .abilList = "AIa1" } };
    uint32_t capacity[3], image_count[3]; bool use[3], get[3], drop[3];
    slkTestData_t *rows = parse_slk_string(roc_inventory_slk), *old = G_SetSLKRows("AbilityData", rows);
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    setup_test_world();
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    edict_t *player = &g_edicts[0], *hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    player->client->ps.race = kPlayerRaceUndead; G_SelectEntity(player->client, hero);
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image;
    FOR_LOOP(i, 3) {
        hero->data.UnitAbilities = &abilities[i];
        capacity[i] = G_InventoryCapacity(hero);
        use[i] = G_InventoryCanUseItems(hero); get[i] = G_InventoryCanGetItems(hero); drop[i] = G_InventoryCanDropItems(hero);
        reset_inventory_panel_capture(); G_RefreshInventoryLayer(player);
        image_count[i] = inventory_panel_image_count;
    }
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
    FOR_LOOP(i, 3) {
        T_EQ(capacity[i], 6); T_EQ(image_count[i], 0); /* No blocked-slot texture requests. */
        T_ASSERT(use[i]); T_ASSERT(get[i]); T_ASSERT(drop[i]);
    }
}

TEST(wc3_items, attribute_bonus_does_not_grant_unit_inventory) {
    UnitAbilities_t abilities = { .abilList = "AIa6" };
    slkTestData_t *rows = parse_slk_string(roc_inventory_slk), *old = G_SetSLKRows("AbilityData", rows);
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    unit->data.UnitAbilities = &abilities;
    uint32_t capacity = G_InventoryCapacity(unit);
    bool use = G_InventoryCanUseItems(unit), get = G_InventoryCanGetItems(unit), drop = G_InventoryCanDropItems(unit);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
    T_EQ(capacity, 0); T_ASSERT(!use); T_ASSERT(!get); T_ASSERT(!drop);
}

TEST(wc3_items, roc_authored_inventory_capacity_overrides_hero_default_including_zero) {
    UnitAbilities_t abilities = { .abilList = "Aiv4" };
    slkTestData_t *rows = parse_slk_string(roc_inventory_slk), *old = G_SetSLKRows("AbilityData", rows);
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    edict_t *hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    hero->data.UnitAbilities = &abilities;
    uint32_t capacity = G_InventoryCapacity(hero);
    abilities.abilList = "Aiv0";
    uint32_t zero = G_InventoryCapacity(hero);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
    T_EQ(capacity, 4); T_EQ(zero, 0);
}

TEST(wc3_items, inventory_capacity_rejects_zero_and_clamps_above_storage_limit) {
    edict_t *zero = alloc_test_unit(MAKEFOURCC('H','0','0','2'), 0, 0);
    edict_t *oversized = alloc_test_unit(MAKEFOURCC('H','0','0','9'), 0, 0);

    T_EQ(G_InventoryCapacity(zero), 0);
    T_EQ(G_InventoryCapacity(oversized), MAX_INVENTORY);
}

TEST(wc3_items, pickup_respects_inventory_capacity_not_storage_size) {
    setup_test_world();
    edict_t *unit = alloc_test_unit(MAKEFOURCC('H','0','0','1'), 0, 0);
    edict_t *first = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    edict_t *second = make_item_test_world_item(MAKEFOURCC('r','d','e','2'), 64, 0);
    edict_t *extra = make_item_test_world_item(MAKEFOURCC('s','p','r','o'), 96, 0);

    unit->health.value = unit->health.max_value = 100;
    T_ASSERT(G_AddItemToSlot(unit, first, 0));
    T_ASSERT(G_AddItemToSlot(unit, second, 1));
    T_ASSERT(!G_AddItemToSlot(unit, extra, 2));
    T_EQ(G_FindFreeInventorySlot(unit), -1);
    T_ASSERT(G_GetItem(extra)->in_world);
}

TEST(wc3_items, pickup_sets_both_sides_of_inventory_state) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 64, 0);

    T_ASSERT(G_AddItemToSlot(unit, item, 2));
    T_ASSERT(G_InventoryItem(unit, 2) == item);
    T_ASSERT(G_GetItem(item)->carrier == unit);
    T_EQ(G_GetItem(item)->inventory_slot, 2);
    T_ASSERT(!G_GetItem(item) || !G_GetItem(item)->in_world);
    T_ASSERT(item->s.renderfx & RF_HIDDEN);
    T_ASSERT(item->svflags & SVF_NOCLIENT);
    T_NULL(item->area.prev);
}

TEST(wc3_items, pickup_uses_first_empty_slot) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *first = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    edict_t *second = make_item_test_world_item(MAKEFOURCC('r','d','e','2'), 64, 0);

    T_ASSERT(G_AddItemToSlot(unit, first, 0));
    unit->s.player = 0; /* score belongs to the owner at the time of acquisition */
    T_ASSERT(G_PickupItem(unit, second));
    T_ASSERT(G_InventoryItem(unit, 1) == second);
    T_EQ(G_GetItem(second)->inventory_slot, 1);
    T_EQ(game.clients[unit->s.player].score.values[WC3_PLAYER_SCORE_ITEMS_GAINED], 1);
}

TEST(wc3_items, unit_without_inventory_capability_rejects_item) {
    setup_test_world();
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);

    unit->health.value = unit->health.max_value = 100;
    T_ASSERT(!G_UnitHasInventory(unit));
    T_ASSERT(!G_PickupItem(unit, item));
    T_ASSERT(G_GetItem(item)->in_world);
    T_NULL(G_GetItem(item)->carrier);
}

TEST(wc3_items, full_inventory_leaves_item_in_world) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);

    FOR_LOOP(slot, MAX_INVENTORY) {
        edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(unit, item, slot));
    }
    edict_t *extra = make_item_test_world_item(MAKEFOURCC('r','d','e','2'), 96, 0);

    T_ASSERT(!G_PickupItem(unit, extra));
    T_ASSERT(G_GetItem(extra)->in_world);
    T_NULL(G_GetItem(extra)->carrier);
    T_EQ(G_GetItem(extra)->inventory_slot, -1);
    T_ASSERT(!(extra->s.renderfx & RF_HIDDEN));
    T_ASSERT(!(extra->svflags & SVF_NOCLIENT));
    T_NOT_NULL(extra->area.prev);
}

TEST(wc3_items, gold_powerup_uses_authored_grant_without_inventory_slot) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\n"
        "C;Y2;X1;K\"AIgo\"\nC;Y2;X2;K\"AIgo\"\nC;Y2;X3;K\"1\"\nC;Y2;X4;K\"237\"\nE\n";
    static ItemData_t gold_data = { .abilList = "AIgo", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *unit;
    edict_t *item;
    gameClient_t *owner;
    void (*saved_write)(pfWriteType_t, void const *) = gi.Write;
    void (*saved_multicast)(vec3_t const *, multicast_t) = gi.multicast;
    void (*saved_unicast)(edict_t *) = gi.unicast;
    int (*saved_font)(cstring_t, uint32_t) = game_test_media.FontIndex;
    gameClient_t *saved_entity_client = g_edicts[0].client;
    bool const saved_connected = game.clients[0].connected;
    gameClient_t *ally = &game.clients[1];
    gameClient_t *saved_ally_entity_client = g_edicts[1].client;
    bool const saved_ally_connected = ally->connected;
    uint32_t const saved_ally_number = ally->ps.number;
    uint16_t saved_ally_alliance;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    G_InitUnitOrders(unit);
    unit->svflags |= SVF_MONSTER;
    unit->targtype = TARG_GROUND;
    owner = G_GetPlayerClientByNumber(0);
    T_NOT_NULL(owner);
    if (!owner) {
        G_SetSLKRows("AbilityData", old);
        free_slk_rows(rows);
        return;
    }
    owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 100;
    FOR_LOOP(slot, G_InventoryCapacity(unit)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(unit, held, slot));
    }
    item = make_item_test_world_item(MAKEFOURCC('p','g','o','l'), 32, 0);
    item->data.ItemData = &gold_data;

    T_ASSERT(G_CanPickupItem(unit, item));
    T_ASSERT(G_InventoryCanUseItems(unit));
    T_STREQ(G_ItemAbilityList(item), "AIgo");
    T_EQ(FindAbilityForCommand("AIgo")->proc, CAbilityItemGold);
    T_FEQ(S_SpellData(MAKEFOURCC('A','I','g','o'), 1, 1), 237.0f, 0.01f);
    memset(&pickup_text_capture, 0, sizeof(pickup_text_capture));
    saved_ally_alliance = level.alliances[1][0];
    level.alliances[1][0] = (1u << ALLIANCE_PASSIVE) |
                             (1u << ALLIANCE_SHARED_ADVANCED_CONTROL);
    ally->ps.number = 1;
    ally->connected = true;
    g_edicts[1].client = ally;
    g_edicts[0].client = owner;
    owner->connected = true;
    gi.Write = pickup_text_write;
    gi.multicast = pickup_text_multicast;
    gi.unicast = pickup_text_unicast;
    game_test_media.FontIndex = pickup_text_font;

    T_ASSERT(G_PickupItem(unit, item));
    T_EQ(pickup_text_capture.unicasts, 2);
    T_ASSERT(pickup_text_capture.recipients[0] == &g_edicts[0]);
    T_ASSERT(pickup_text_capture.recipients[1] == &g_edicts[1]);
    T_EQ(pickup_text_capture.multicasts, 0);
    T_ASSERT(pickup_text_capture.recipient == &g_edicts[1]);
    T_STREQ(pickup_text_capture.text, "+237");
    gi.Write = saved_write;
    gi.multicast = saved_multicast;
    gi.unicast = saved_unicast;
    game_test_media.FontIndex = saved_font;
    g_edicts[0].client = saved_entity_client;
    owner->connected = saved_connected;
    g_edicts[1].client = saved_ally_entity_client;
    ally->connected = saved_ally_connected;
    ally->ps.number = saved_ally_number;
    level.alliances[1][0] = saved_ally_alliance;
    T_EQ(owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 337);
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    T_EQ(G_GetItem(item)->charges, 0);
    T_NULL(G_GetItem(item)->carrier);
    T_EQ(G_GetItem(item)->inventory_slot, -1);
    T_ASSERT(G_FindFreeInventorySlot(unit) < 0);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, gold_powerup_negative_data_drains_and_clamps_at_zero) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\n"
        "C;Y2;X1;K\"AIgo\"\nC;Y2;X2;K\"AIgo\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"-237\"\nE\n";
    static ItemData_t gold_data = { .abilList = "AIgo", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *unit, *item;
    gameClient_t *owner;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    G_InitUnitOrders(unit);
    unit->svflags |= SVF_MONSTER;
    unit->targtype = TARG_GROUND;
    owner = G_GetPlayerClientByNumber(0);
    T_NOT_NULL(owner);
    if (owner) {
        owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 100;
        item = make_item_test_world_item(MAKEFOURCC('p','g','o','l'), 32, 0);
        item->data.ItemData = &gold_data;
        T_ASSERT(G_PickupItem(unit, item));
        T_EQ(owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 0);
        T_ASSERT(G_GetItem(item)->pending_use_removal);
        T_EQ(G_GetItem(item)->charges, 0);
    }
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, lumber_powerup_uses_authored_grant_without_inventory_slot) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\n"
        "C;Y2;X1;K\"AIlu\"\nC;Y2;X2;K\"AIlu\"\nC;Y2;X3;K\"1\"\nC;Y2;X4;K\"237\"\nE\n";
    static ItemData_t lumber_data = { .abilList = "AIlu", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *unit, *item;
    gameClient_t *owner;
    void (*saved_write)(pfWriteType_t, void const *) = gi.Write;
    void (*saved_multicast)(vec3_t const *, multicast_t) = gi.multicast;
    void (*saved_unicast)(edict_t *) = gi.unicast;
    int (*saved_font)(cstring_t, uint32_t) = game_test_media.FontIndex;
    gameClient_t *saved_entity_client = g_edicts[0].client;
    bool const saved_connected = game.clients[0].connected;
    gameClient_t *ally = &game.clients[1];
    gameClient_t *saved_ally_entity_client = g_edicts[1].client;
    bool const saved_ally_connected = ally->connected;
    uint32_t const saved_ally_number = ally->ps.number;
    uint16_t saved_ally_alliance;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    G_InitUnitOrders(unit);
    unit->svflags |= SVF_MONSTER;
    unit->targtype = TARG_GROUND;
    owner = G_GetPlayerClientByNumber(0);
    T_NOT_NULL(owner);
    if (!owner) {
        G_SetSLKRows("AbilityData", old);
        free_slk_rows(rows);
        return;
    }
    owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
    owner->ps.stats[PLAYERSTATE_LUMBER_UPKEEP_RATE] = 50;
    FOR_LOOP(slot, G_InventoryCapacity(unit)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(unit, held, slot));
    }
    item = make_item_test_world_item(MAKEFOURCC('p','l','u','m'), 32, 0);
    item->data.ItemData = &lumber_data;
    T_ASSERT(G_CanPickupItem(unit, item));
    T_EQ(FindAbilityForCommand("AIlu")->proc, CAbilityItemLumber);
    T_FEQ(S_SpellData(MAKEFOURCC('A','I','l','u'), 1, 1), 237.0f, 0.01f);
    memset(&pickup_text_capture, 0, sizeof(pickup_text_capture));
    saved_ally_alliance = level.alliances[1][0];
    level.alliances[1][0] = (1u << ALLIANCE_PASSIVE) |
                             (1u << ALLIANCE_SHARED_ADVANCED_CONTROL);
    ally->ps.number = 1;
    ally->connected = true;
    g_edicts[1].client = ally;
    g_edicts[0].client = owner;
    owner->connected = true;
    gi.Write = pickup_text_write;
    gi.multicast = pickup_text_multicast;
    gi.unicast = pickup_text_unicast;
    game_test_media.FontIndex = pickup_text_font;

    T_ASSERT(G_PickupItem(unit, item));
    T_EQ(pickup_text_capture.unicasts, 2);
    T_ASSERT(pickup_text_capture.recipients[0] == &g_edicts[0]);
    T_ASSERT(pickup_text_capture.recipients[1] == &g_edicts[1]);
    T_EQ(pickup_text_capture.multicasts, 0);
    T_ASSERT(pickup_text_capture.recipient == &g_edicts[1]);
    T_STREQ(pickup_text_capture.text, "+237");
    T_EQ(owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 337);
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    T_EQ(G_GetItem(item)->charges, 0);
    T_NULL(G_GetItem(item)->carrier);
    T_EQ(G_GetItem(item)->inventory_slot, -1);
    T_ASSERT(G_FindFreeInventorySlot(unit) < 0);

    owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 65500;
    item = make_item_test_world_item(MAKEFOURCC('p','l','u','m'), 32, 0);
    item->data.ItemData = &lumber_data;
    T_ASSERT(G_PickupItem(unit, item));
    T_EQ(pickup_text_capture.unicasts, 4);
    T_EQ(pickup_text_capture.multicasts, 0);
    T_ASSERT(pickup_text_capture.recipients[2] == &g_edicts[0]);
    T_ASSERT(pickup_text_capture.recipients[3] == &g_edicts[1]);
    T_STREQ(pickup_text_capture.text, "+35");
    gi.Write = saved_write;
    gi.multicast = saved_multicast;
    gi.unicast = saved_unicast;
    game_test_media.FontIndex = saved_font;
    g_edicts[0].client = saved_entity_client;
    owner->connected = saved_connected;
    g_edicts[1].client = saved_ally_entity_client;
    ally->connected = saved_ally_connected;
    ally->ps.number = saved_ally_number;
    level.alliances[1][0] = saved_ally_alliance;
    T_EQ(owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], USHRT_MAX);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, lumber_powerup_negative_data_clamps_at_zero) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\n"
        "C;Y2;X1;K\"AIlu\"\nC;Y2;X2;K\"AIlu\"\nC;Y2;X3;K\"1\"\nC;Y2;X4;K\"-237\"\nE\n";
    static ItemData_t lumber_data = { .abilList = "AIlu", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *unit, *item;
    gameClient_t *owner;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    G_InitUnitOrders(unit);
    unit->svflags |= SVF_MONSTER;
    unit->targtype = TARG_GROUND;
    owner = G_GetPlayerClientByNumber(0);
    T_NOT_NULL(owner);
    if (owner) {
        owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
        item = make_item_test_world_item(MAKEFOURCC('p','l','u','m'), 32, 0);
        item->data.ItemData = &lumber_data;
        T_ASSERT(G_PickupItem(unit, item));
        T_EQ(owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 0);
        T_ASSERT(G_GetItem(item)->pending_use_removal);
    }
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, healing_rune_uses_authored_aoe_with_full_inventory) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"Area1\"\nC;Y1;X6;K\"targs1\"\n"
        "C;Y2;X1;K\"AIha\"\nC;Y2;X2;K\"AIha\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"237\"\nC;Y2;X5;K\"80\"\n"
        "C;Y2;X6;K\"friend,hero,nonhero,ground,air,organic\"\nE\n";
    static ItemData_t healing_data = { .abilList = "AIha", .powerup = true,
                                       .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *picker, *nearby, *distant, *mechanical, *rune;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    picker = make_item_test_inventory_unit(0, 0);
    nearby = make_item_test_inventory_unit(50, 0);
    distant = make_item_test_inventory_unit(100, 0);
    mechanical = make_item_test_inventory_unit(30, 0);
    picker->s.player = nearby->s.player = distant->s.player = mechanical->s.player = 0;
    G_InitUnitOrders(picker);
    picker->svflags |= SVF_MONSTER;
    G_InitUnitOrders(nearby);
    nearby->svflags |= SVF_MONSTER;
    G_InitUnitOrders(distant);
    distant->svflags |= SVF_MONSTER;
    G_InitUnitOrders(mechanical);
    mechanical->svflags |= SVF_MONSTER;
    picker->targtype = nearby->targtype = distant->targtype = TARG_GROUND;
    mechanical->targtype = TARG_MECHANICAL;
    picker->health.value = 25.0f;
    nearby->health.value = 50.0f;
    distant->health.value = 25.0f;
    mechanical->health.value = 25.0f;
    FOR_LOOP(slot, G_InventoryCapacity(picker)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(picker, held, slot));
    }
    rune = make_item_test_world_item(MAKEFOURCC('r','h','e','3'), 32, 0);
    rune->data.ItemData = &healing_data;
    T_EQ(FindAbilityForCommand("AIha")->proc, CAbilityItemHealAoe);
    T_ASSERT(G_PickupItem(picker, rune));
    T_FEQ(picker->health.value, 100.0f, 0.01f);
    T_FEQ(nearby->health.value, 100.0f, 0.01f);
    T_FEQ(distant->health.value, 25.0f, 0.01f);
    T_FEQ(mechanical->health.value, 25.0f, 0.01f);
    T_ASSERT(G_GetItem(rune)->pending_use_removal);
    T_EQ(G_GetItem(rune)->charges, 0);
    T_ASSERT(G_FindFreeInventorySlot(picker) < 0);

    /* An unwounded group still triggers normal powerup consumption. */
    picker->health.value = nearby->health.value = 100.0f;
    rune = make_item_test_world_item(MAKEFOURCC('r','h','e','3'), 32, 0);
    rune->data.ItemData = &healing_data;
    T_ASSERT(G_PickupItem(picker, rune));
    T_ASSERT(G_GetItem(rune)->pending_use_removal);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, mana_rune_restores_authored_aoe_without_inventory_slot) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y3;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"Area1\"\nC;Y1;X6;K\"targs1\"\n"
        "C;Y2;X1;K\"APmr\"\nC;Y2;X2;K\"APmr\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"125\"\nC;Y2;X5;K\"120\"\n"
        "C;Y2;X6;K\"friend,self,hero,nonhero,ground,air,organic\"\n"
        "C;Y3;X1;K\"APmg\"\nC;Y3;X2;K\"APmg\"\nC;Y3;X3;K\"1\"\n"
        "C;Y3;X4;K\"300\"\nC;Y3;X5;K\"120\"\n"
        "C;Y3;X6;K\"friend,self,hero,nonhero,ground,air,organic\"\nE\n";
    static ItemData_t rune_data = { .abilList = "APmr", .powerup = true,
                                    .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *picker, *nearby, *distant, *enemy, *mechanical, *rune;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    picker = make_item_test_inventory_unit(0, 0);
    nearby = make_item_test_inventory_unit(50, 0);
    distant = make_item_test_inventory_unit(150, 0);
    enemy = make_item_test_inventory_unit(30, 0);
    mechanical = make_item_test_inventory_unit(40, 0);
    picker->s.player = nearby->s.player = distant->s.player = mechanical->s.player = 0;
    enemy->s.player = 1;
    G_InitUnitOrders(picker);
    picker->svflags |= SVF_MONSTER;
    G_InitUnitOrders(nearby);
    nearby->svflags |= SVF_MONSTER;
    G_InitUnitOrders(distant);
    distant->svflags |= SVF_MONSTER;
    G_InitUnitOrders(enemy);
    enemy->svflags |= SVF_MONSTER;
    G_InitUnitOrders(mechanical);
    mechanical->svflags |= SVF_MONSTER;
    picker->targtype = nearby->targtype = distant->targtype = enemy->targtype = TARG_GROUND;
    mechanical->targtype = TARG_MECHANICAL;
    picker->mana.max_value = nearby->mana.max_value = distant->mana.max_value =
        enemy->mana.max_value = mechanical->mana.max_value = 500.0f;
    picker->mana.value = 10.0f;
    nearby->mana.value = 450.0f;
    distant->mana.value = enemy->mana.value = mechanical->mana.value = 10.0f;
    FOR_LOOP(slot, G_InventoryCapacity(picker)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(picker, held, slot));
    }
    rune = make_item_test_world_item(MAKEFOURCC('r','m','a','n'), 32, 0);
    rune->data.ItemData = &rune_data;
    T_EQ(FindAbilityForCommand("AImr")->proc, CAbilityItemManaAoe);
    T_EQ(FindAbilityForCommand("APmr")->proc, CAbilityItemManaAoe);
    T_EQ(FindAbilityForCommand("APmg")->proc, CAbilityItemManaAoe);
    T_ASSERT(G_PickupItem(picker, rune));
    T_FEQ(picker->mana.value, 135.0f, 0.01f);
    T_FEQ(nearby->mana.value, 500.0f, 0.01f);
    T_FEQ(distant->mana.value, 10.0f, 0.01f);
    T_FEQ(enemy->mana.value, 10.0f, 0.01f);
    T_FEQ(mechanical->mana.value, 10.0f, 0.01f);
    T_ASSERT(G_GetItem(rune)->pending_use_removal);
    T_EQ(G_GetItem(rune)->charges, 0);
    T_ASSERT(G_FindFreeInventorySlot(picker) < 0);

    /* The greater rune uses its own authored amount, not the smaller rune's. */
    rune_data.abilList = "APmg";
    picker->mana.value = 10.0f;
    rune = make_item_test_world_item(MAKEFOURCC('r','m','a','2'), 32, 0);
    rune->data.ItemData = &rune_data;
    T_ASSERT(G_PickupItem(picker, rune));
    T_FEQ(picker->mana.value, 310.0f, 0.01f);
    T_ASSERT(G_GetItem(rune)->pending_use_removal);

    /* Full mana does not leave a supported powerup sitting on the ground. */
    picker->mana.value = nearby->mana.value = 500.0f;
    rune = make_item_test_world_item(MAKEFOURCC('r','m','a','2'), 32, 0);
    rune->data.ItemData = &rune_data;
    T_ASSERT(G_PickupItem(picker, rune));
    T_ASSERT(G_GetItem(rune)->pending_use_removal);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, restoration_rune_restores_both_resources_from_authored_data) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\n"
        "C;Y1;X6;K\"Area1\"\nC;Y1;X7;K\"targs1\"\n"
        "C;Y2;X1;K\"AIra\"\nC;Y2;X2;K\"AIra\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"73\"\nC;Y2;X5;K\"41\"\nC;Y2;X6;K\"90\"\n"
        "C;Y2;X7;K\"friend,self,hero,nonhero,ground,air,organic\"\nE\n";
    static ItemData_t rune_data = { .abilList = "AIra", .powerup = true,
                                    .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *picker, *nearby, *distant, *enemy, *mechanical, *rune;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    picker = make_item_test_inventory_unit(0, 0);
    nearby = make_item_test_inventory_unit(50, 0);
    distant = make_item_test_inventory_unit(110, 0);
    enemy = make_item_test_inventory_unit(25, 0);
    mechanical = make_item_test_inventory_unit(35, 0);
    picker->s.player = nearby->s.player = distant->s.player = mechanical->s.player = 0;
    enemy->s.player = 1;
    G_InitUnitOrders(picker);
    picker->svflags |= SVF_MONSTER;
    G_InitUnitOrders(nearby);
    nearby->svflags |= SVF_MONSTER;
    G_InitUnitOrders(distant);
    distant->svflags |= SVF_MONSTER;
    G_InitUnitOrders(enemy);
    enemy->svflags |= SVF_MONSTER;
    G_InitUnitOrders(mechanical);
    mechanical->svflags |= SVF_MONSTER;
    picker->targtype = nearby->targtype = distant->targtype = enemy->targtype = TARG_GROUND;
    mechanical->targtype = TARG_MECHANICAL;
    picker->health.value = nearby->health.value = distant->health.value =
        enemy->health.value = mechanical->health.value = 20.0f;
    picker->mana.max_value = nearby->mana.max_value = distant->mana.max_value =
        enemy->mana.max_value = mechanical->mana.max_value = 100.0f;
    picker->mana.value = 5.0f;
    nearby->mana.value = 80.0f;
    distant->mana.value = enemy->mana.value = mechanical->mana.value = 5.0f;
    FOR_LOOP(slot, G_InventoryCapacity(picker)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(picker, held, slot));
    }
    rune = make_item_test_world_item(MAKEFOURCC('r','r','e','s'), 32, 0);
    rune->data.ItemData = &rune_data;
    T_EQ(FindAbilityForCommand("AIra")->proc, CAbilityItemRestoreAoe);
    T_ASSERT(G_PickupItem(picker, rune));
    T_FEQ(picker->health.value, 93.0f, 0.01f);
    T_FEQ(picker->mana.value, 46.0f, 0.01f);
    T_FEQ(nearby->health.value, 93.0f, 0.01f);
    T_FEQ(nearby->mana.value, 100.0f, 0.01f);
    T_FEQ(distant->health.value, 20.0f, 0.01f);
    T_FEQ(distant->mana.value, 5.0f, 0.01f);
    T_FEQ(enemy->health.value, 20.0f, 0.01f);
    T_FEQ(enemy->mana.value, 5.0f, 0.01f);
    T_FEQ(mechanical->health.value, 20.0f, 0.01f);
    T_FEQ(mechanical->mana.value, 5.0f, 0.01f);
    T_ASSERT(G_GetItem(rune)->pending_use_removal);
    T_EQ(G_GetItem(rune)->charges, 0);
    T_ASSERT(G_FindFreeInventorySlot(picker) < 0);

    picker->health.value = nearby->health.value = 100.0f;
    picker->mana.value = nearby->mana.value = 100.0f;
    rune = make_item_test_world_item(MAKEFOURCC('r','r','e','s'), 32, 0);
    rune->data.ItemData = &rune_data;
    T_ASSERT(G_PickupItem(picker, rune));
    T_ASSERT(G_GetItem(rune)->pending_use_removal);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, resurrection_rune_revives_authored_count_without_inventory_slot) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y3;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\nC;Y1;X6;K\"Area1\"\n"
        "C;Y2;X1;K\"APrl\"\nC;Y2;X2;K\"AHre\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"1\"\nC;Y2;X5;K\"0\"\nC;Y2;X6;K\"140\"\n"
        "C;Y3;X1;K\"APrr\"\nC;Y3;X2;K\"AHre\"\nC;Y3;X3;K\"1\"\n"
        "C;Y3;X4;K\"3\"\nC;Y3;X5;K\"0\"\nC;Y3;X6;K\"140\"\nE\n";
    static ItemData_t rune_data = { .abilList = "APrr", .powerup = true,
                                    .usable = true, .perishable = true };
    static UnitData_t corpse_data = { .deathType = UNIT_DEATH_TYPE_RAISE };
    static UnitBalance_t low_balance = { .level = 1 };
    static UnitBalance_t high_balance = { .level = 3 };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *picker, *near_low, *near_high, *third, *distant, *enemy, *rune;
    uint32_t charges_before;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    picker = make_item_test_inventory_unit(0, 0);
    picker->s.player = 0;
    G_InitUnitOrders(picker);
    picker->svflags |= SVF_MONSTER;
    picker->targtype = TARG_GROUND;
    FOR_LOOP(slot, G_InventoryCapacity(picker)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(picker, held, slot));
    }

#define MAKE_RES_CORPSE(var, x, owner_number, balance) do { \
    (var) = alloc_test_unit(MAKEFOURCC('h','f','o','o'), (x), 0); \
    (var)->s.player = (owner_number); \
    (var)->svflags |= SVF_MONSTER | SVF_DEADMONSTER; \
    (var)->targtype = TARG_GROUND; \
    (var)->data.UnitData = &corpse_data; \
    (var)->data.UnitBalance = (balance); \
    (var)->health.max_value = 100.0f; \
    (var)->health.value = 0.0f; \
} while (0)

    MAKE_RES_CORPSE(near_low, 20, 0, &low_balance);
    MAKE_RES_CORPSE(near_high, 100, 0, &high_balance);
    MAKE_RES_CORPSE(third, 120, 0, &low_balance);
    MAKE_RES_CORPSE(distant, 200, 0, &high_balance);
    MAKE_RES_CORPSE(enemy, 30, 1, &high_balance);
#undef MAKE_RES_CORPSE

    T_ASSERT(G_UnitIsRaisableCorpse(near_low));
    T_ASSERT(G_UnitIsRaisableCorpse(near_high));
    T_EQ(FindAbilityForCommand("APrl")->proc, CAbilityItemResurrection);
    T_EQ(FindAbilityForCommand("APrr")->proc, CAbilityItemResurrection);
    rune = make_item_test_world_item(MAKEFOURCC('r','r','e','2'), 32, 0);
    rune->data.ItemData = &rune_data;
    T_ASSERT(G_PickupItem(picker, rune));
    T_ASSERT(!M_IsDead(near_high));
    T_ASSERT(!M_IsDead(near_low));
    T_ASSERT(!M_IsDead(third));
    T_FEQ(near_high->health.value, near_high->health.max_value, 0.01f);
    T_ASSERT(M_IsDead(distant));
    T_ASSERT(M_IsDead(enemy));
    T_ASSERT(G_GetItem(rune)->pending_use_removal);
    T_EQ(G_GetItem(rune)->charges, 0);
    T_ASSERT(G_FindFreeInventorySlot(picker) < 0);

    /* With no eligible corpse, report failure and leave the rune on the ground. */
    rune = make_item_test_world_item(MAKEFOURCC('r','r','e','2'), 32, 0);
    rune->data.ItemData = &rune_data;
    charges_before = G_GetItem(rune)->charges;
    T_ASSERT(!G_PickupItem(picker, rune));
    T_ASSERT(G_GetItem(rune)->in_world);
    T_ASSERT(!G_GetItem(rune)->pending_use_removal);
    T_EQ(G_GetItem(rune)->charges, charges_before);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, resurrection_scroll_uses_inventory_click_to_revive_nearby_corpses) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X5\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"DataA1\"\n"
        "C;Y1;X4;K\"DataB1\"\nC;Y1;X5;K\"Area1\"\n"
        "C;Y2;X1;K\"AIrs\"\nC;Y2;X2;K\"AIrs\"\nC;Y2;X3;K\"6\"\n"
        "C;Y2;X4;K\"0\"\nC;Y2;X5;K\"160\"\nE\n";
    static ItemData_t scroll_data = { .abilList = "AIrs", .perishable = true, .usable = true };
    static UnitData_t corpse_data = { .deathType = UNIT_DEATH_TYPE_RAISE };
    static UnitBalance_t corpse_balance = { .level = 1 };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *hero, *scroll, *corpses[6];
    edict_t *player;
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    player = &g_edicts[0];
    player->client->ps.number = 0;
    hero = make_item_test_inventory_unit(0, 0);
    hero->s.player = 0;
    hero->spawn_time = level.time;
    G_InitUnitOrders(hero);
    T_ASSERT(G_AddItemToSlot(hero, (scroll = make_item_test_world_item(MAKEFOURCC('s','r','e','s'), 8, 0)), 0));
    scroll->data.ItemData = &scroll_data;
    G_GetItem(scroll)->charges = 1;
    scroll->targtype = TARG_ITEM;
    G_SelectEntity(player->client, hero);
    FOR_LOOP(i, 6) {
        corpses[i] = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 24.0f + (float)i * 12.0f, 0);
        corpses[i]->s.player = 0;
        corpses[i]->svflags |= SVF_MONSTER | SVF_DEADMONSTER;
        corpses[i]->targtype = TARG_GROUND;
        corpses[i]->data.UnitData = &corpse_data;
        corpses[i]->data.UnitBalance = &corpse_balance;
        corpses[i]->health.max_value = 100;
        corpses[i]->health.value = 0;
    }
    T_EQ(FindAbilityForCommand("AIrs")->proc, CAbilityItemResurrection);
    G_UseItem(hero, 0);
    FOR_LOOP(i, 6) T_ASSERT(!M_IsDead(corpses[i]));
    T_ASSERT(G_GetItem(scroll)->pending_use_removal);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

/* TFT Rune of Shielding: stock zero-duration BNss is an armed charge, not
 * timed immunity; target enumeration uses authored Area and flags. */
TEST(wc3_items, shielding_rune_arms_eligible_allies_with_full_inventory) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"BuffID1\"\nC;Y1;X5;K\"Area1\"\nC;Y1;X6;K\"targs1\"\n"
        "C;Y1;X7;K\"Dur1\"\n"
        "C;Y2;X1;K\"ANse\"\nC;Y2;X2;K\"ANse\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"BNss\"\nC;Y2;X5;K\"110\"\n"
        "C;Y2;X6;K\"ground,air,friend,self\"\nC;Y2;X7;K\"0\"\nE\n";
    static ItemData_t data = { .abilList = "ANse", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *picker, *ally, *enemy, *outside, *rune;
    uint32_t const shield = MAKEFOURCC('B','N','s','s');

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    memset(level.alliances, 0, sizeof(level.alliances));
    picker = make_item_test_inventory_unit(0, 0);
    ally = make_item_test_inventory_unit(60, 0);
    enemy = make_item_test_inventory_unit(80, 0);
    outside = make_item_test_inventory_unit(200, 0);
    picker->s.player = ally->s.player = outside->s.player = 0;
    enemy->s.player = 1;
    G_InitUnitOrders(picker);
    picker->svflags |= SVF_MONSTER; ally->svflags |= SVF_MONSTER;
    G_InitUnitOrders(enemy);
    enemy->svflags |= SVF_MONSTER; outside->svflags |= SVF_MONSTER;
    picker->targtype = ally->targtype = enemy->targtype = outside->targtype = TARG_GROUND;
    FOR_LOOP(slot, G_InventoryCapacity(picker)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32 + slot, 0);
        T_ASSERT(G_AddItemToSlot(picker, held, slot));
    }
    T_EQ(FindAbilityForCommand("ANse")->proc, CAbilitySpellShieldAoe);
    rune = make_item_test_world_item(MAKEFOURCC('r','s','p','s'), 32, 0);
    rune->data.ItemData = &data;
    T_ASSERT(G_PickupItem(picker, rune));
    T_EQ(G_UnitStatusLevel(picker, shield), 1);
    T_EQ(G_UnitStatusLevel(ally, shield), 1);
    T_EQ(G_UnitStatusLevel(enemy, shield), 0);
    T_EQ(G_UnitStatusLevel(outside, shield), 0);
    T_EQ(unit_findstatus(ally, shield)->duration_ms, 0);
    T_ASSERT(unit_findstatus(ally, shield)->buff_flags & WC3_STATUS_BUFF_TARGET_ART);
    T_ASSERT(G_GetItem(rune)->pending_use_removal);
    T_ASSERT(G_FindFreeInventorySlot(picker) < 0);

    /* Reapplication refreshes a single charge rather than stacking. */
    rune = make_item_test_world_item(MAKEFOURCC('r','s','p','s'), 32, 0);
    rune->data.ItemData = &data;
    T_ASSERT(G_PickupItem(picker, rune));
    T_EQ(G_UnitStatusLevel(ally, shield), 1);
    T_ASSERT(unit_findstatus(ally, shield)->buff_flags & WC3_STATUS_BUFF_TARGET_ART);
    unit_removestatus(ally, unit_findstatus(ally, shield), STATUS_REMOVE_DISPEL);
    T_EQ(G_UnitStatusLevel(ally, shield), 0);
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

/* An enemy-only negative unit spell consumes exactly one charge. The same
 * guard must leave beneficial spells and physical nets untouched. */
TEST(wc3_items, shielding_rune_intercepts_hostile_unit_spells_only) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y4;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\n"
        "C;Y1;X3;K\"levels\"\nC;Y1;X4;K\"targs1\"\n"
        "C;Y2;X1;K\"Acri\"\nC;Y2;X2;K\"Acri\"\nC;Y2;X3;K\"1\"\nC;Y2;X4;K\"enemy,ground\"\n"
        "C;Y3;X1;K\"Ablo\"\nC;Y3;X2;K\"Ablo\"\nC;Y3;X3;K\"1\"\nC;Y3;X4;K\"friend,ground\"\n"
        "C;Y4;X1;K\"Aens\"\nC;Y4;X2;K\"Aens\"\nC;Y4;X3;K\"1\"\nC;Y4;X4;K\"enemy,ground\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *caster, *victim;
    uint32_t const shield = MAKEFOURCC('B','N','s','s');
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    memset(level.alliances, 0, sizeof(level.alliances));
    caster = make_item_test_inventory_unit(0, 0);
    victim = make_item_test_inventory_unit(50, 0);
    caster->s.player = 1; victim->s.player = 0;
    G_InitUnitOrders(caster);
    caster->svflags |= SVF_MONSTER; victim->svflags |= SVF_MONSTER;
    caster->targtype = victim->targtype = TARG_GROUND;
    unit_addstatus(victim, "BNss", 1);
    T_ASSERT(!S_TryBlockSpellShield(caster, MAKEFOURCC('A','b','l','o'), victim));
    T_ASSERT(!S_TryBlockSpellShield(caster, MAKEFOURCC('A','e','n','s'), victim));
    T_EQ(G_UnitStatusLevel(victim, shield), 1);
    T_ASSERT(S_TryBlockSpellShield(caster, MAKEFOURCC('A','c','r','i'), victim));
    T_EQ(G_UnitStatusLevel(victim, shield), 0);
    T_ASSERT(!S_TryBlockSpellShield(caster, MAKEFOURCC('A','c','r','i'), victim));
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, speed_powerup_applies_authored_status_and_movement_cap) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y3;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"Dur1\"\nC;Y1;X5;K\"HeroDur1\"\nC;Y1;X6;K\"BuffID1\"\nC;Y1;X7;K\"targs1\"\n"
        "C;Y1;X8;K\"Area1\"\nC;Y1;X9;K\"TargetArt\"\n"
        "C;Y2;X1;K\"AIsp\"\nC;Y2;X2;K\"AIsp\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"4.25\"\nC;Y2;X5;K\"9.5\"\nC;Y2;X6;K\"Bspx\"\nC;Y2;X7;K\"hero,ground\"\n"
        "C;Y3;X1;K\"APsa\"\nC;Y3;X2;K\"APsa\"\nC;Y3;X3;K\"1\"\n"
        "C;Y3;X4;K\"3.5\"\nC;Y3;X5;K\"7.5\"\nC;Y3;X6;K\"Bspx\"\nC;Y3;X7;K\"hero,ground\"\nC;Y3;X8;K\"90\"\n"
        "E\n";
    static ItemData_t speed_data = { .abilList = "AIsp", .powerup = true, .usable = true, .perishable = true };
    static ItemData_t rune_data = { .abilList = "APsa", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows, *old;
    edict_t *unit;
    edict_t *item;
    edict_t *recipient;
    heroabilitystatus_t *status;

    setup_test_world();
    rows = parse_slk_string(slk);
    old = G_SetSLKRows("AbilityData", rows);
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    G_InitUnitOrders(unit);
    unit->svflags |= SVF_MONSTER;
    unit->targtype = TARG_GROUND;
    item = make_item_test_world_item(MAKEFOURCC('p','s','p','d'), 32, 0);
    item->data.ItemData = &speed_data;
    game.constants.maxUnitSpeed = 431.0f;

    T_ASSERT(G_CanPickupItem(unit, item));
    T_ASSERT(G_InventoryCanUseItems(unit));
    T_STREQ(G_ItemAbilityList(item), "AIsp");
    T_EQ(FindAbilityForCommand("AIsp")->proc, CAbilityItemSpeed);
    T_EQ(FindAbilityForCommand("APsa")->proc, CAbilityItemSpeedAoe);
    T_ASSERT(G_PickupItem(unit, item));
    status = unit_findstatus(unit, MAKEFOURCC('B','s','p','x'));
    T_NOT_NULL(status);
    if (status) {
        T_EQ(status->duration_ms, 9500);
        T_EQ(status->data, MAKEFOURCC('A','I','s','p'));
        T_ASSERT(S_ItemSpeedActive(unit));
        T_FEQ(unit_movedistance(unit), 10.0f * 431.0f / (float)FRAMETIME, 0.01f);
        level.time = status->timestamp;
        unit_updatestatuses(unit);
        T_ASSERT(!S_ItemSpeedActive(unit));
    }
    T_ASSERT(G_GetItem(item)->pending_use_removal);

    recipient = make_item_test_inventory_unit(50, 0);
    recipient->s.player = 0;
    G_InitUnitOrders(recipient);
    recipient->svflags |= SVF_MONSTER;
    recipient->targtype = TARG_GROUND;
    item = make_item_test_world_item(MAKEFOURCC('p','r','s','p'), 0, 0);
    item->data.ItemData = &rune_data;
    T_ASSERT(G_PickupItem(unit, item));
    status = unit_findstatus(recipient, MAKEFOURCC('B','s','p','x'));
    T_NOT_NULL(status);
    if (status) {
        T_EQ(status->duration_ms, 7500);
        T_EQ(status->data, MAKEFOURCC('A','P','s','a'));
        T_ASSERT(S_ItemSpeedActive(recipient));
    }
    T_ASSERT(G_GetItem(item)->pending_use_removal);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, speed_powerup_without_valid_recipient_is_consumed) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"Dur1\"\nC;Y1;X5;K\"HeroDur1\"\nC;Y1;X6;K\"BuffID1\"\nC;Y1;X7;K\"targs1\"\n"
        "C;Y2;X1;K\"AIsp\"\nC;Y2;X2;K\"AIsp\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"4.25\"\nC;Y2;X5;K\"9.5\"\nC;Y2;X6;K\"Bspx\"\nC;Y2;X7;K\"organic\"\nE\n";
    static ItemData_t speed_data = { .abilList = "AIsp", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *picker, *item;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    picker = make_item_test_inventory_unit(0, 0);
    picker->s.player = 0;
    G_InitUnitOrders(picker);
    picker->svflags |= SVF_MONSTER;
    picker->targtype = TARG_MECHANICAL;
    item = make_item_test_world_item(MAKEFOURCC('p','s','p','d'), 32, 0);
    item->data.ItemData = &speed_data;

    T_ASSERT(G_PickupItem(picker, item));
    T_NULL(unit_findstatus(picker, MAKEFOURCC('B','s','p','x')));
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    T_NULL(G_GetItem(item)->carrier);
    T_EQ(G_GetItem(item)->inventory_slot, -1);
    FOR_LOOP(slot, G_InventoryCapacity(picker)) T_NULL(G_InventoryItem(picker, slot));

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, custom_speed_powerup_rawcode_gets_movement_cap) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"Dur1\"\nC;Y1;X5;K\"HeroDur1\"\nC;Y1;X6;K\"BuffID1\"\nC;Y1;X7;K\"targs1\"\n"
        "C;Y2;X1;K\"A0sp\"\nC;Y2;X2;K\"AIsp\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"6\"\nC;Y2;X5;K\"6\"\nC;Y2;X6;K\"Bspx\"\nC;Y2;X7;K\"hero,ground\"\nE\n";
    static ItemData_t speed_data = { .abilList = "A0sp", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *unit, *item;
    heroabilitystatus_t *status;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    G_InitUnitOrders(unit);
    unit->svflags |= SVF_MONSTER;
    unit->targtype = TARG_GROUND;
    item = make_item_test_world_item(MAKEFOURCC('p','s','p','d'), 32, 0);
    item->data.ItemData = &speed_data;
    game.constants.maxUnitSpeed = 431.0f;

    T_ASSERT(G_PickupItem(unit, item));
    status = unit_findstatus(unit, MAKEFOURCC('B','s','p','x'));
    T_NOT_NULL(status);
    if (status) T_EQ(status->data, MAKEFOURCC('A','0','s','p'));
    T_ASSERT(S_ItemSpeedActive(unit));
    T_FEQ(unit_movedistance(unit), 10.0f * 431.0f / (float)FRAMETIME, 0.01f);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

/* Tome registry flags do not turn ordinary carryable items into touch powerups.
 * Verify the real selection gate without relying on retail MPQ fixtures. */
TEST(wc3_items, tome_powerup_registry_respects_itemdata_flag) {
    static ItemData_t tome = { .abilList = "AIsm", .powerup = true, .usable = true };
    edict_t *unit, *item;
    setup_test_world();
    unit = make_item_test_inventory_unit(0, 0);
    item = make_item_test_world_item(MAKEFOURCC('t','s','t','r'), 32, 0);
    item->data.ItemData = &tome;
    T_NOT_NULL(S_ItemPowerup(unit, item).ability);
    tome.powerup = false;
    T_NULL(S_ItemPowerup(unit, item).ability);
    tome.powerup = true;
}

TEST(wc3_items, shimmerweed_powerup_without_ability_bypasses_inventory) {
    static ItemData_t shimmerweed = { .abilList = "_", .powerup = true,
        .usable = false, .perishable = false, .uses = 0 };
    edict_t *unit, *item;

    setup_test_world();
    unit = make_item_test_inventory_unit(0, 0);
    FOR_LOOP(slot, G_InventoryCapacity(unit)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(unit, held, slot));
    }
    item = make_item_test_world_item(MAKEFOURCC('s','h','w','d'), ITEM_PICKUP_RANGE + 100, 0);
    item->data.ItemData = &shimmerweed;
    T_ASSERT(G_OrderPickupItem(unit, item));
    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    T_EQ(G_GetItem(item)->charges, 0);
    T_ASSERT(!G_GetItem(item)->in_world);
    T_NULL(G_GetItem(item)->carrier);
    T_EQ(G_GetItem(item)->inventory_slot, -1);
    FOR_LOOP(slot, G_InventoryCapacity(unit)) T_ASSERT(G_InventoryItem(unit, slot) != item);
}

TEST(wc3_items, secret_level_powerup_uses_quest_pickup_path) {
    static ItemData_t quest = { .abilList = "_", .powerup = true,
        .usable = false, .perishable = false, .uses = 0 };
    edict_t *unit, *item;

    setup_test_world();
    unit = make_item_test_inventory_unit(0, 0);
    FOR_LOOP(slot, G_InventoryCapacity(unit)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(unit, held, slot));
    }
    item = make_item_test_world_item(MAKEFOURCC('s','c','l','p'), 32, 0);
    item->data.ItemData = &quest;
    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    T_EQ(G_GetItem(item)->charges, 0);
    T_NULL(G_GetItem(item)->carrier);
    FOR_LOOP(slot, G_InventoryCapacity(unit)) T_ASSERT(G_InventoryItem(unit, slot) != item);
}

TEST(wc3_items, full_inventory_order_pickup_accepts_only_powerups) {
    static ItemData_t speed_data = { .abilList = "APsa", .powerup = true, .usable = true, .perishable = true };
    edict_t *unit, *rune, *ordinary;

    setup_test_world();
    unit = make_item_test_inventory_unit(0, 0);
    FOR_LOOP(slot, G_InventoryCapacity(unit)) {
        edict_t *held = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32.0f + slot, 0);
        T_ASSERT(G_AddItemToSlot(unit, held, slot));
    }
    rune = make_item_test_world_item(MAKEFOURCC('p','r','s','p'), ITEM_PICKUP_RANGE + 100, 0);
    rune->data.ItemData = &speed_data;
    ordinary = make_item_test_world_item(MAKEFOURCC('r','d','e','2'), ITEM_PICKUP_RANGE + 100, 0);

    T_ASSERT(!G_OrderPickupItem(unit, ordinary));
    T_ASSERT(G_OrderPickupItem(unit, rune));
    T_ASSERT(unit->goalentity == rune);
}

TEST(wc3_items, reserved_client_connection_state_transitions_both_directions) {
    edict_t *player = &g_edicts[0];
    gameClient_t *client = player->client;

    T_NOT_NULL(client);
    T_ASSERT(!player->inuse);
    T_ASSERT(!client->connected);

    G_SetClientConnected(player, true);
    T_ASSERT(client->connected);

    G_SetClientConnected(player, false);
    T_ASSERT(!client->connected);
}

TEST(wc3_items, pickup_refreshes_inventory_for_connected_reserved_client_edict) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    edict_t *player;
    gameClient_t *client;
    edict_t *unit;
    edict_t *first;
    edict_t *second;
    bool first_picked;
    bool second_picked;
    uint32_t disconnected_unicasts;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    unit = make_item_test_inventory_unit(0, 0);
    first = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 32, 0);
    second = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 64, 0);
    SP_SpawnItem(first);
    SP_SpawnItem(second);
    gi.LinkEntity(first);
    gi.LinkEntity(second);

    T_NOT_NULL(client);
    T_ASSERT(!player->inuse);
    client->ps.number = 0;
    G_SelectEntity(client, unit);
    client->infopanel.entity = unit->s.number;

    G_SetClientConnected(player, false);
    reset_inventory_refresh_capture();
    gi.Write = capture_inventory_refresh_write;
    gi.unicast = capture_inventory_refresh_unicast;
    first_picked = G_PickupItem(unit, first);
    disconnected_unicasts = inventory_refresh_unicast_count;
    gi.Write = old_write;
    gi.unicast = old_unicast;

    G_SetClientConnected(player, true);
    reset_inventory_refresh_capture();
    gi.Write = capture_inventory_refresh_write;
    gi.unicast = capture_inventory_refresh_unicast;
    second_picked = G_PickupItem(unit, second);
    gi.Write = old_write;
    gi.unicast = old_unicast;

    T_ASSERT(first_picked);
    T_EQ(disconnected_unicasts, 0);
    T_ASSERT(second_picked);
    T_ASSERT(inventory_refresh_saw_inventory_layer);
    T_EQ(client->infopanel.entity, UINT32_MAX);
    T_ASSERT(!inventory_refresh_saw_other_layer);
    T_ASSERT(inventory_refresh_unicast_count > 0);
    T_ASSERT(inventory_refresh_unicast_target == player);
}

TEST(wc3_items, inventory_panel_uses_race_cover_when_selected_unit_has_no_inventory) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *peasant;
    gameClient_t *client;

    setup_test_world();
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    player = &g_edicts[0]; client = player->client;
    peasant = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    client->ps.race = kPlayerRaceHuman;
    G_SelectEntity(client, peasant);

    reset_inventory_refresh_capture(); reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image;
    G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;

    T_ASSERT(inventory_refresh_saw_inventory_layer);
    T_ASSERT(!inventory_refresh_saw_other_layer);
    T_EQ(inventory_panel_image_count, 1);
    T_STREQ(inventory_panel_images[0], "ConsoleInventoryCoverTexture");
    T_ASSERT(inventory_panel_frame_seen);
    T_EQ(inventory_panel_frame.flags.type, FT_TEXTURE);
    T_EQ(inventory_panel_frame.flags.alphaMode, BLEND_MODE_ALPHAKEY);
    T_EQ(inventory_panel_frame.tex.coord[0], 0);
    T_EQ(inventory_panel_frame.tex.coord[1], 0xff);
    T_EQ(inventory_panel_frame.tex.coord[2], (uint8_t)(0.380859375f * 0xff));
    T_EQ(inventory_panel_frame.tex.coord[3], 0xff);
    T_FEQ(inventory_panel_frame.size.width, 0.128f, 0.001f);
    T_FEQ(inventory_panel_frame.size.height, 0.175f, 0.001f);
    T_ASSERT(inventory_panel_frame.points.x[FPP_MAX].used);
    T_ASSERT(inventory_panel_frame.points.y[FPP_MAX].used);
    T_FEQ((float)inventory_panel_frame.points.x[FPP_MAX].offset / UI_FRAMEPOINT_SCALE - inventory_panel_frame.size.width,
          0.472f, 0.001f);
    T_FEQ(-(float)inventory_panel_frame.points.y[FPP_MAX].offset / UI_FRAMEPOINT_SCALE - inventory_panel_frame.size.height,
          0.425f, 0.001f);
}

TEST(wc3_items, inventory_panel_covers_inventory_of_selected_unit_without_control) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *hero;
    gameClient_t *client;

    setup_test_world();
    UI_ResetHud();
    player = &g_edicts[0]; client = player->client;
    hero = alloc_test_unit(MAKEFOURCC('H','m','t','m'), 0, 0);
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    hero->data.UnitBalance = &(UnitBalance_t){ .strength = 1 };
    hero->s.player = 1;
    client->ps.race = kPlayerRaceHuman;
    G_SelectEntity(client, hero);

    T_ASSERT(!G_UnitCanControl(client, hero));
    T_EQ(G_InventoryCapacity(hero), MAX_INVENTORY);
    reset_inventory_refresh_capture(); reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image;
    G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;

    T_EQ(inventory_panel_image_count, 1);
    T_STREQ(inventory_panel_images[0], "ConsoleInventoryCoverTexture");
}

TEST(wc3_items, footman_unit_inventory_stays_covered_until_human_backpack_is_researched) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *footman;
    gameClient_t *client;

    setup_test_world();
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    player = &g_edicts[0]; client = player->client;
    footman = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    client->ps.race = kPlayerRaceHuman;
    G_SelectEntity(client, footman);

    T_EQ(G_InventoryCapacity(footman), 0);
    reset_inventory_refresh_capture(); reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image;
    G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(inventory_panel_image_count, 1);
    T_STREQ(inventory_panel_images[0], "ConsoleInventoryCoverTexture");

    G_SetPlayerTechResearched(client, MAKEFOURCC('R','h','p','m'), 1);
    T_EQ(G_InventoryCapacity(footman), 2);
    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image;
    G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(inventory_panel_image_count, 4);
    FOR_LOOP(i, 4) T_STREQ(inventory_panel_images[i], "ConsoleInventoryNoCapacity");
}

TEST(wc3_items, human_backpack_carrier_cannot_use_item_abilities) {
    edict_t *player, *footman, *hero, *item;
    gameClient_t *client;

    setup_test_world();
    player = &g_edicts[0]; client = player->client;
    footman = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 64, 0);
    footman->s.player = hero->s.player = client->ps.number;
    footman->health.value = footman->health.max_value = 100.0f;
    hero->health.value = hero->health.max_value = 100.0f;

    G_SetPlayerTechResearched(client, MAKEFOURCC('R','h','p','m'), 1);
    T_EQ(G_InventoryCapacity(footman), 2);
    T_ASSERT(!G_InventoryCanUseItems(footman));
    T_ASSERT(G_InventoryCanUseItems(hero));

    item = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 32, 0);
    SP_SpawnItem(item); gi.LinkEntity(item);
    T_ASSERT(G_AddItemToSlot(footman, item, 0));
    T_EQ(G_ItemCharges(item), 1);
    T_ASSERT(!level.timeofday.false_time.active);

    {
        cstring_t command[] = { "inventory", "0" };
        G_ClientCommand(player, 2, command);
    }
    T_ASSERT(G_InventoryItem(footman, 0) == item);
    T_EQ(G_ItemCharges(item), 1);

    G_UseItem(footman, 0);

    T_ASSERT(G_InventoryItem(footman, 0) == item);
    T_EQ(G_ItemCharges(item), 1);
    T_ASSERT(!level.timeofday.false_time.active);
}

TEST(wc3_items, backpack_carrier_drops_items_on_death_but_hero_retains_them) {
    edict_t *player, *footman, *hero, *carried, *hero_item;
    gameClient_t *client;

    setup_test_world();
    player = &g_edicts[0]; client = player->client;
    footman = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    footman->s.player = client->ps.number;
    footman->health.value = footman->health.max_value = 100.0f;
    G_SetPlayerTechResearched(client, MAKEFOURCC('R','h','p','m'), 1);

    carried = alloc_test_unit(MAKEFOURCC('r','a','t','f'), 32, 0);
    SP_SpawnItem(carried); gi.LinkEntity(carried);
    T_ASSERT(G_AddItemToSlot(footman, carried, 0));
    unit_die(footman, NULL);
    T_NULL(G_InventoryItem(footman, 0));
    T_NULL(G_GetItem(carried)->carrier);
    T_EQ(G_GetItem(carried)->inventory_slot, -1);
    T_ASSERT(G_GetItem(carried)->in_world);
    T_ASSERT(!(carried->s.renderfx & RF_HIDDEN));
    T_ASSERT(!(carried->svflags & SVF_NOCLIENT));

    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 128, 0);
    hero->s.player = client->ps.number;
    hero->health.value = hero->health.max_value = 100.0f;
    hero_item = alloc_test_unit(MAKEFOURCC('r','a','t','f'), 160, 0);
    SP_SpawnItem(hero_item); gi.LinkEntity(hero_item);
    T_ASSERT(G_AddItemToSlot(hero, hero_item, 0));
    unit_die(hero, NULL);
    T_ASSERT(G_InventoryItem(hero, 0) == hero_item);
    T_ASSERT(G_GetItem(hero_item)->carrier == hero);
    T_ASSERT(!G_GetItem(hero_item) || !G_GetItem(hero_item)->in_world);
}

TEST(wc3_items, inventory_get_and_drop_flags_gate_orders_but_not_script_style_mutation) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y2;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"DataA1\"\n"
        "C;Y1;X4;K\"DataB1\"\nC;Y1;X5;K\"DataC1\"\nC;Y1;X6;K\"DataD1\"\nC;Y1;X7;K\"DataE1\"\n"
        "C;Y2;X1;K\"Agt0\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K\"2\"\n"
        "C;Y2;X4;K\"0\"\nC;Y2;X5;K\"1\"\nC;Y2;X6;K\"0\"\nC;Y2;X7;K\"0\"\nE\n";
    UnitAbilities_t abilities = { .abilList = "Agt0", .heroAbilList = "" };
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    edict_t *unit, *item;
    vec2_t destination = { 64.0f, 0.0f };

    setup_test_world();
    unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    unit->data.UnitAbilities = &abilities;
    unit->health.value = unit->health.max_value = 100.0f;
    unit->movetype = MOVETYPE_STEP;
    unit->stand = unit_stand;
    unit_stand(unit);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);

    T_EQ(G_InventoryCapacity(unit), 2);
    T_ASSERT(!G_InventoryCanGetItems(unit));
    T_ASSERT(!G_InventoryCanDropItems(unit));
    T_ASSERT(!G_OrderPickupItem(unit, item));

    /* UnitAddItem/UnitAddItemToSlot style script operations call the direct
     * mutation path and are intentionally not blocked by inv4. */
    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_InventoryItem(unit, 0) == item);

    /* Player drop orders respect inv5, while UnitRemoveItem-style direct
     * removal still uses the authoritative direct drop primitive. */
    T_ASSERT(!G_OrderDropItemAt(unit, item, &destination));
    T_ASSERT(G_InventoryItem(unit, 0) == item);
    T_ASSERT(G_DropItem(unit, 0));
    T_NULL(G_InventoryItem(unit, 0));
    T_ASSERT(G_GetItem(item)->in_world);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, inventory_panel_uses_local_player_race_not_selected_unit_race) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *peasant; gameClient_t *client;

    setup_test_world(); player = &g_edicts[0]; client = player->client;
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    peasant = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    client->ps.race = kPlayerRaceOrc; G_SelectEntity(client, peasant);
    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image; G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(inventory_panel_image_count, 1);
    T_STREQ(inventory_panel_images[0], "ConsoleInventoryCoverTexture");
}

TEST(wc3_items, inventory_panel_falls_back_to_default_skin_for_unknown_player_race) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *peasant; gameClient_t *client;

    setup_test_world(); player = &g_edicts[0]; client = player->client;
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    peasant = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    client->ps.race = kPlayerRaceNone; G_SelectEntity(client, peasant);
    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image; G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(inventory_panel_image_count, 1);
    T_STREQ(inventory_panel_images[0], "ConsoleInventoryCoverTexture");
}

TEST(wc3_items, inventory_panel_marks_only_slots_outside_reduced_capacity) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *unit; gameClient_t *client;

    setup_test_world(); player = &g_edicts[0]; client = player->client;
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    unit = alloc_test_unit(MAKEFOURCC('H','0','0','1'), 0, 0);
    client->ps.race = kPlayerRaceHuman; G_SelectEntity(client, unit);
    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image; G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(G_InventoryCapacity(unit), 2); T_EQ(inventory_panel_image_count, 4);
    FOR_LOOP(i, 4) T_STREQ(inventory_panel_images[i], "ConsoleInventoryNoCapacity");
}

TEST(wc3_items, inventory_panel_leaves_all_slots_visible_at_full_capacity) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *unit; gameClient_t *client;

    setup_test_world(); player = &g_edicts[0]; client = player->client;
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    unit = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    client->ps.race = kPlayerRaceHuman; G_SelectEntity(client, unit);
    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image; G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(G_InventoryCapacity(unit), MAX_INVENTORY); T_EQ(inventory_panel_image_count, 0);
}

TEST(wc3_items, multiselect_inventory_panel_follows_focused_selected_unit) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *peasant, *inventory_unit;
    gameClient_t *client;

    setup_test_world();
    UI_ResetHud(); // image counts assume an empty HUD texture cache, not one left by earlier tests
    player = &g_edicts[0]; client = player->client;
    peasant = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    inventory_unit = alloc_test_unit(MAKEFOURCC('H','0','0','1'), 32, 0);
    client->ps.race = kPlayerRaceHuman;
    G_ResetSelectionFocus(client);
    G_SelectEntity(client, peasant);
    G_SelectEntity(client, inventory_unit);

    T_ASSERT(G_GetMainSelectedUnit(client) == peasant);
    T_ASSERT(G_IsEntitySelected(client, peasant));
    T_ASSERT(G_IsEntitySelected(client, inventory_unit));

    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image; G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(inventory_panel_image_count, 1);
    T_STREQ(inventory_panel_images[0], "ConsoleInventoryCoverTexture");

    T_ASSERT(G_FocusSelectedUnit(client, inventory_unit));
    T_ASSERT(G_GetMainSelectedUnit(client) == inventory_unit);
    T_ASSERT(G_IsEntitySelected(client, peasant));
    T_ASSERT(G_IsEntitySelected(client, inventory_unit));

    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image; G_RefreshInventoryLayer(player);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_EQ(inventory_panel_image_count, 4);
    FOR_LOOP(i, 4)
        T_STREQ(inventory_panel_images[i], "ConsoleInventoryNoCapacity");
}

TEST(wc3_items, inventory_ui_resolves_scroll_metadata_and_charge) {
    gameInventoryItem_t items[MAX_INVENTORY];
    edict_t *unit;
    edict_t *item;
    uint8_t count;

    setup_test_world();
    unit = make_item_test_inventory_unit(0, 0);
    item = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 32, 0);
    SP_SpawnItem(item); gi.LinkEntity(item);

    T_ASSERT(G_PickupItem(unit, item));
    count = G_GetInventory(unit, items, MAX_INVENTORY);
    T_EQ(count, 1);
    T_EQ(items[0].slot, 0);
    T_EQ(items[0].charges, 1);
    T_STREQ(items[0].art, "TestUI\\Textures\\solid_white.blp");
    T_STREQ(items[0].tooltip, "Scroll of Protection");
    T_STREQ(items[0].ubertip, "Temporarily increases the armor of nearby units.");

    G_SetItemCharges(item, 0);
    count = G_GetInventory(unit, items, MAX_INVENTORY);
    T_EQ(count, 1);
    T_EQ(items[0].charges, 0);
}

TEST(wc3_items, wand_of_the_wind_charge_count_is_written_to_inventory_layer) {
    static ItemData_t wind_data = { .abilList = "AIcy", .uses = 3, .perishable = true };
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *player, *unit, *item;

    setup_test_world();
    player = &g_edicts[0];
    player->client->ps.number = 0;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    item = make_item_test_world_item(MAKEFOURCC('w','c','y','c'), 16, 0);
    item->data.ItemData = &wind_data;
    T_ASSERT(G_AddItemToSlot(unit, item, 0));
    G_SetItemCharges(item, 3);
    G_SelectEntity(player->client, unit);

    reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write;
    gi.unicast = capture_inventory_refresh_unicast;
    game_test_media.ImageIndex = capture_inventory_panel_image;
    G_RefreshInventoryLayer(player);
    gi.Write = old_write;
    gi.unicast = old_unicast;
    game_test_media.ImageIndex = old_image_index;

    T_ASSERT(inventory_panel_charge_three_seen);
}

TEST(wc3_items, inventory_item_carries_ability_cooldown_window) {
    static ItemData_t item_data = { .abilList = "AHtc", .cooldownID = "Aami" };
    gameInventoryItem_t items[MAX_INVENTORY];
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    edict_t *player, *unit, *item;
    gameClient_t *client;
    uint8_t count;
    const char ability_slk[] =
        "ID;PWXL;N;EBB;Y3;X5\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\n"
        "C;Y1;X3;K\"levels\"\nC;Y1;X4;K\"Cool1\"\n"
        "C;Y1;X5;K\"DataA1\"\n"
        "C;Y2;X1;K\"AInv\"\nC;Y2;X2;K\"AInv\"\n"
        "C;Y2;X3;K\"1\"\nC;Y2;X5;K\"6\"\n"
        "C;Y3;X1;K\"AHtc\"\nC;Y3;X2;K\"AHtc\"\n"
        "C;Y3;X3;K\"1\"\nC;Y3;X4;K\"20\"\nE\n";
    slkTestData_t *ability_rows, *old_abilities;

    setup_test_world();
    ability_rows = parse_slk_string(ability_slk);
    T_NOT_NULL(ability_rows);
    old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    player = &g_edicts[0]; client = player->client;
    client->ps.number = 0; G_SetClientConnected(player, true);
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = client->ps.number;
    G_SelectEntity(client, unit);
    item = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 32, 0);
    SP_SpawnItem(item); gi.LinkEntity(item);
    item->data.ItemData = &item_data;
    T_ASSERT(G_PickupItem(unit, item));
    reset_inventory_refresh_capture(); reset_inventory_panel_capture();
    gi.Write = capture_inventory_refresh_write; gi.unicast = capture_inventory_refresh_unicast;
    G_StartItemCooldown(unit, item, MAKEFOURCC('A','H','t','c'), 1);
    gi.Write = old_write; gi.unicast = old_unicast;
    T_ASSERT(inventory_refresh_saw_inventory_layer);
    T_ASSERT(inventory_panel_cooldown_frame_seen);
    T_FEQ(inventory_panel_cooldown_fraction, 1.0f, 0.001f);
    T_EQ(inventory_panel_cooldown_state.radialStartTime, G_Time());
    T_EQ(inventory_panel_cooldown_state.radialEndTime, G_Time() + 20000);

    count = G_GetInventory(unit, items, MAX_INVENTORY);
    T_EQ(count, 1);
    T_ASSERT(items[0].cooldown > 0.99f);
    T_EQ(items[0].cooldown_start_time, G_Time());
    T_EQ(items[0].cooldown_end_time, G_Time() + 20000);

    level.time += 10000;
    count = G_GetInventory(unit, items, MAX_INVENTORY);
    T_EQ(count, 1);
    T_FEQ(items[0].cooldown, 0.5f, 0.001f);
    T_EQ(items[0].cooldown_start_time, G_Time() - 10000);
    T_EQ(items[0].cooldown_end_time, G_Time() + 10000);

    S_SpellEndCooldown(unit, MAKEFOURCC('A','a','m','i'));
    item_data.ignoreCD = true;
    G_StartItemCooldown(unit, item, MAKEFOURCC('A','H','t','c'), 1);
    T_ASSERT(S_SpellCooldownReady(unit, MAKEFOURCC('A','a','m','i')));
    count = G_GetInventory(unit, items, MAX_INVENTORY);
    T_EQ(count, 1);
    T_FEQ(items[0].cooldown, 0.0f, 0.001f);
    T_EQ(items[0].cooldown_start_time, 0);
    T_EQ(items[0].cooldown_end_time, 0);
    G_SetSLKRows("AbilityData", old_abilities);
    free_slk_rows(ability_rows);
}

TEST(wc3_items, ancient_of_wonders_merchandise_uses_town_hall_tiers_in_ui_and_purchase) {
    static UnitProfile_t custom_profile = { .sellItems = "spro" };
    static UnitAbilities_t shop_abilities = { .abilList = "Apit", .heroAbilList = "" };
    edict_t *player;
    gameClient_t *client;
    edict_t *hero;
    edict_t *shop;
    edict_t *gate_shop;
    edict_t *custom_shop;
    edict_t *ages;
    gameCommandButton_t buttons[4];
    gameCommandButton_t gate_buttons[4];
    gameCommandButton_t custom_buttons[2];
    shopItemButtonsParams_t params;
    shopItemButtonsParams_t gate_params;
    shopItemButtonsParams_t custom_params;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.race = kPlayerRaceNightElf;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    hero = make_item_test_inventory_unit(100, 0);
    hero->s.player = 0;
    shop = alloc_test_unit(MAKEFOURCC('e','d','e','n'), 0, 0);
    T_NOT_NULL(shop->data.UnitProfile);
    T_NULL(shop->data.UnitProfile->sellItems);
    T_STREQ(shop->data.UnitProfile->makeItems, "moon,plcl,phea");
    shop->data.UnitAbilities = &shop_abilities;
    shop->s.player = 0;
    shop->collision = 32.0f;
    shop->spawn_time = G_Time();
    G_AddStock(shop);
    T_NOT_NULL(G_GetStock(shop));
    G_GetStock(shop)->item_slots = 11;
    gi.LinkEntity(shop);
    params = (shopItemButtonsParams_t){ .client = client, .shop = shop, .buttons = buttons, .max_buttons = 4 };

    T_EQ(G_GetShopItemButtons(&params), 3);
    T_STREQ(buttons[0].command, "moon");
    T_STREQ(buttons[1].command, "plcl");
    T_STREQ(buttons[2].command, "phea");
    T_ASSERT(!buttons[0].disabled);
    T_ASSERT(!buttons[1].disabled);
    T_ASSERT(buttons[2].disabled);
    T_ASSERT(strstr(buttons[2].ubertip, "Requires Tree of Ages") != NULL);
    T_ASSERT(!G_ShopPurchaseItem(player, shop, MAKEFOURCC('p','h','e','a')));
    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('m','o','o','n')));
    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('p','l','c','l')));
    T_EQ(G_InventoryItem(hero, 0)->class_id, MAKEFOURCC('m','o','o','n'));
    T_EQ(G_InventoryItem(hero, 1)->class_id, MAKEFOURCC('p','l','c','l'));

    gate_shop = alloc_test_unit(MAKEFOURCC('e','d','e','n'), 250, 0);
    gate_shop->data.UnitAbilities = &shop_abilities;
    gate_shop->s.player = 0;
    gate_shop->collision = 32.0f;
    gate_shop->spawn_time = G_Time();
    G_AddStock(gate_shop);
    T_NOT_NULL(G_GetStock(gate_shop));
    G_GetStock(gate_shop)->item_slots = 11;
    gi.LinkEntity(gate_shop);
    gate_params = (shopItemButtonsParams_t){
        .client = client, .shop = gate_shop, .buttons = gate_buttons, .max_buttons = 4
    };
    T_EQ(G_GetShopItemButtons(&gate_params), 3);
    T_ASSERT(!gate_buttons[0].disabled);
    T_ASSERT(!gate_buttons[1].disabled);
    T_ASSERT(gate_buttons[2].disabled);

    custom_shop = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 300, 0);
    custom_shop->data.UnitProfile = &custom_profile;
    custom_shop->data.UnitAbilities = &shop_abilities;
    custom_shop->s.player = 0;
    custom_shop->collision = 32.0f;
    custom_shop->spawn_time = G_Time();
    G_AddStock(custom_shop);
    T_NOT_NULL(G_GetStock(custom_shop));
    G_GetStock(custom_shop)->item_slots = 11;
    gi.LinkEntity(custom_shop);
    custom_params = (shopItemButtonsParams_t){
        .client = client, .shop = custom_shop, .buttons = custom_buttons, .max_buttons = 2
    };
    T_EQ(G_GetShopItemButtons(&custom_params), 1);
    T_STREQ(custom_buttons[0].command, "spro");
    T_ASSERT(!custom_buttons[0].disabled);

    ages = alloc_test_unit(MAKEFOURCC('e','t','o','a'), 64, 0);
    ages->s.player = 0;
    T_EQ(G_GetShopItemButtons(&gate_params), 3);
    T_ASSERT(!gate_buttons[0].disabled);
    T_ASSERT(!gate_buttons[1].disabled);
    T_ASSERT(!gate_buttons[2].disabled);
    T_ASSERT(G_ShopPurchaseItem(player, gate_shop, MAKEFOURCC('p','h','e','a')));
    T_EQ(G_InventoryItem(hero, 2)->class_id, MAKEFOURCC('p','h','e','a'));
}

TEST(wc3_items, malformed_item_requirement_fails_closed_for_ui_and_purchase) {
    static UnitProfile_t profile = { .sellItems = "bad1" };
    static UnitAbilities_t abilities = { .abilList = "Apit", .heroAbilList = "" };
    edict_t *player, *hero, *shop;
    gameCommandButton_t button[2];
    shopItemButtonsParams_t params;

    setup_test_world();
    player = &g_edicts[0];
    player->client->ps.number = 0;
    player->client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    hero = make_item_test_inventory_unit(0, 0);
    hero->s.player = 0;
    shop = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    shop->data.UnitProfile = &profile;
    shop->data.UnitAbilities = &abilities;
    shop->s.player = PLAYER_NEUTRAL_PASSIVE;
    shop->collision = 32.0f;
    shop->spawn_time = G_Time();
    G_AddStock(shop);
    T_NOT_NULL(G_GetStock(shop));
    G_GetStock(shop)->item_slots = 11;
    gi.LinkEntity(shop);
    params = (shopItemButtonsParams_t){
        .client = player->client, .shop = shop, .buttons = button, .max_buttons = 2
    };

    T_EQ(G_GetShopItemButtons(&params), 1);
    T_ASSERT(button[0].disabled);
    T_ASSERT(strstr(button[0].ubertip, "Invalid item requirement data") != NULL);
    T_ASSERT(!G_ShopPurchaseItem(player, shop, MAKEFOURCC('b','a','d','1')));
    T_EQ(G_GetStock(shop)->items[0].current, 1);
    T_NULL(G_InventoryItem(hero, 0));
}

TEST(wc3_items, neutral_shop_purchases_authored_item_into_nearby_hero_inventory) {
    edict_t *player;
    gameClient_t *client;
    edict_t *hero;
    edict_t *shop;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
    hero = make_item_test_inventory_unit(100, 0);
    hero->s.player = 0;
    shop = make_item_test_shop(0, 0);

    T_ASSERT(G_FindShopPatron(client, shop) == hero);
    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
    T_NOT_NULL(G_InventoryItem(hero, 0));
    T_EQ(G_InventoryItem(hero, 0)->class_id, MAKEFOURCC('s','p','r','o'));
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 350);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 75);
}

TEST(wc3_items, enemy_item_shop_does_not_gain_neutral_shop_access) {
    edict_t *player;
    gameClient_t *client;
    edict_t *hero;
    edict_t *shop;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    hero = make_item_test_inventory_unit(100, 0);
    hero->s.player = 0;
    shop = make_item_test_shop(0, 0);
    shop->s.player = 1;

    T_ASSERT(!G_CanUseItemShop(client, shop));
    T_NULL(G_FindShopPatron(client, shop));
}

TEST(wc3_items, neutral_shop_rejects_purchase_without_nearby_inventory_unit) {
    edict_t *player;
    gameClient_t *client;
    edict_t *hero;
    edict_t *shop;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
    hero = make_item_test_inventory_unit(900, 0);
    hero->s.player = 0;
    shop = make_item_test_shop(0, 0);

    T_NULL(G_FindShopPatron(client, shop));
    T_ASSERT(!G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 500);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 100);
    T_NULL(G_InventoryItem(hero, 0));
}

TEST(wc3_items, neutral_shop_stock_is_shared_and_replenishes_from_item_data) {
    edict_t *player;
    gameClient_t *client;
    edict_t *hero;
    edict_t *shop;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    hero = make_item_test_inventory_unit(100, 0);
    hero->s.player = 0;
    shop = make_item_test_shop(0, 0);

    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
    T_ASSERT(!G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
    level.time += 60000;
    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
}

TEST(wc3_items, neutral_item_shop_runtime_stock_override_is_immediate_and_replenishes) {
    static UnitAbilities_t abilities = { .abilList = "Apit,Asid", .heroAbilList = "" };
    edict_t *player;
    gameClient_t *client;
    edict_t *shop;
    gameCommandButton_t buttons[12];
    shopItemButtonsParams_t params;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    make_item_test_inventory_unit(100, 0)->s.player = 0;
    shop = make_item_test_shop(0, 0);
    shop->data.UnitAbilities = &abilities;
    params = (shopItemButtonsParams_t){ .client = client, .shop = shop, .buttons = buttons, .max_buttons = 12 };

    T_ASSERT(G_AddItemStock(shop, MAKEFOURCC('s','p','r','o'), 1, 1));
    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->items[0].current, 1);
    T_EQ(G_GetStock(shop)->items[0].maximum, 1);
    T_ASSERT(!buttons[0].disabled);

    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
    T_EQ(G_GetStock(shop)->items[0].current, 0);
    level.time += 60000;
    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->items[0].current, 1);
    T_ASSERT(!buttons[0].disabled);

    G_RemoveItemStock(shop, MAKEFOURCC('s','p','r','o'));
    T_EQ(G_GetShopButtons(&params), 0);
}

TEST(wc3_items, neutral_unit_shop_uses_non_inventory_patron_and_hires_immediately) {
    edict_t *player;
    gameClient_t *client;
    edict_t *patron;
    edict_t *shop;
    edict_t *hired = NULL;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 10;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED] = 0;
    patron = make_unit_shop_patron(100, 0, 0);
    shop = make_unit_test_shop(0, 0);
    {
        edict_t *nonunit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 20, 0);
        nonunit->s.player = 0;
        nonunit->collision = 8.0f;
        gi.LinkEntity(nonunit);
    }

    /* DataA1=137 is deliberately non-retail fixture data. DataB1=2 accepts
     * the non-inventory Peasant but not the closer non-unit edict. */
    T_FEQ(G_ShopActivationRadius(shop), 137.0f, 0.001f);
    T_EQ(G_FindUnitShopPatron(client, shop), patron);
    level.time += 3000;
    T_ASSERT(G_ShopPurchaseUnit(player, shop, MAKEFOURCC('n','m','e','r')));
    FILTER_EDICTS(unit, unit->inuse && unit != shop && unit != patron &&
                  unit->class_id == MAKEFOURCC('n','m','e','r') && unit->s.player == 0) {
        hired = unit;
        break;
    }
    T_NOT_NULL(hired);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 350);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 75);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED], 2);
    T_EQ(G_GetStock(shop)->unit_count, 1);
    T_EQ(G_GetStock(shop)->units[0].current, 0);
    T_EQ(client->score.values[WC3_PLAYER_SCORE_MERCS_HIRED], 1);
}

TEST(wc3_items, neutral_tavern_stocks_and_hires_hero_sellunits) {
    static char const unit_config[] =
        "[Nalc]\nArt=ReplaceableTextures\\CommandButtons\\BTNHeroPitLord.blp\n"
        "Buttonpos=0,0\nTip=Pit Lord\n"
        "[TALT]\nDependencyOr=halt,ogre,etol,unpl\n"
        "[TWN2]\nDependencyOr=hkee,ostr,etoa,unp1\n"
        "[TWN3]\nDependencyOr=hcas,ofrt,etem,unp2\n"
        "[halt]\nName=Altar of Kings\n"
        "[hkee]\nName=Keep\n";
    static char const ability_slk[] =
        "ID;PWXL;N;EBB;Y2;X5\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"DataA1\"\n"
        "C;Y1;X4;K\"DataB1\"\nC;Y1;X5;K\"levels\"\n"
        "C;Y2;X1;K\"Aneu\"\nC;Y2;X2;K\"Aneu\"\nC;Y2;X3;K450\nC;Y2;X4;K2\nC;Y2;X5;K1\nE\n";
    static char const unit_balance_slk[] =
        "ID;PWXL;N;EBB;Y2;X9\n"
        "C;Y1;X1;K\"unitBalanceID\"\nC;Y1;X2;K\"goldcost\"\nC;Y1;X3;K\"lumbercost\"\n"
        "C;Y1;X4;K\"fused\"\nC;Y1;X5;K\"stockMax\"\nC;Y1;X6;K\"stockRegen\"\n"
        "C;Y1;X7;K\"stockStart\"\nC;Y1;X8;K\"realHP\"\nC;Y1;X9;K\"STR\"\n"
        "C;Y2;X1;K\"Nalc\"\nC;Y2;X2;K425\nC;Y2;X3;K100\nC;Y2;X4;K5\n"
        "C;Y2;X5;K1\nC;Y2;X6;K1\nC;Y2;X7;K0\nC;Y2;X8;K500\nC;Y2;X9;K18\nE\n";
    static char const unit_ui_slk[] =
        "ID;PWXL;N;EBB;Y2;X3\n"
        "C;Y1;X1;K\"unitUIID\"\nC;Y1;X2;K\"file\"\nC;Y1;X3;K\"modelScale\"\n"
        "C;Y2;X1;K\"Nalc\"\nC;Y2;X2;K\"Units\\Creeps\\PitLord\\PitLord.mdx\"\nC;Y2;X3;K1\nE\n";
    static char const unit_data_slk[] =
        "ID;PWXL;N;EBB;Y5;X3\n"
        "C;Y1;X1;K\"unitID\"\nC;Y1;X2;K\"targType\"\nC;Y1;X3;K\"movetp\"\n"
        "C;Y2;X1;K\"Nalc\"\nC;Y2;X2;K\"ground\"\nC;Y2;X3;K\"foot\"\n"
        "C;Y3;X1;K\"hkee\"\nC;Y3;X2;K\"ground\"\nC;Y3;X3;K\"human\"\n"
        "C;Y4;X1;K\"hcas\"\nC;Y4;X2;K\"ground\"\nC;Y4;X3;K\"human\"\n"
        "C;Y5;X1;K\"halt\"\nC;Y5;X2;K\"ground\"\nC;Y5;X3;K\"human\"\nE\n";
    static char const unit_profile_slk[] =
        "ID;PWXL;N;EBB;Y5;X6\n"
        "C;Y1;X1;K\"\"\nC;Y1;X2;K\"Propernames\"\nC;Y1;X3;K\"Requires\"\n"
        "C;Y1;X4;K\"Requirescount\"\nC;Y1;X5;K\"Requires1\"\nC;Y1;X6;K\"Requires2\"\n"
        "C;Y2;X1;K\"Nalc\"\nC;Y2;X2;K\"Aegis, Thundar, Maiev\"\nC;Y2;X3;K\"TALT\"\n"
        "C;Y2;X4;K3\nC;Y2;X5;K\"TWN2,TALT\"\nC;Y2;X6;K\"TWN3,TALT\"\nE\n";
    static UnitAbilities_t const tavern_abilities = { .abilList = "Aneu,Asud" };
    static UnitProfile_t tavern_profile = { .sellUnits = "Nalc" };
    uint32_t const hero_id = MAKEFOURCC('N','a','l','c');
    edict_t *player, *patron, *tavern, *altar, *tier2, *tier3, *queued_hero, *hired = NULL;
    gameClient_t *client;
    gameCommandButton_t buttons[4];
    shopItemButtonsParams_t button_params;
    uint8_t button_count;
    slkTestData_t *ability_rows, *balance_rows, *ui_rows, *data_rows, *profile_rows;
    slkTestData_t *old_ability, *old_balance, *old_ui, *old_data, *old_profile;

    setup_test_world();
    ability_rows = parse_slk_string(ability_slk);
    balance_rows = parse_slk_string(unit_balance_slk);
    ui_rows = parse_slk_string(unit_ui_slk);
    data_rows = parse_slk_string(unit_data_slk);
    profile_rows = parse_slk_string(unit_profile_slk);
    old_ability = G_SetSLKRows("AbilityData", ability_rows);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    old_ui = G_SetSLKRows("UnitUI", ui_rows);
    old_data = G_SetSLKRows("UnitData", data_rows);
    old_profile = G_SetProfileRows(profile_rows);
    T_ASSERT(G_TestPushAbilityConfig(unit_config));
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.race = kPlayerRaceHuman;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 5000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 30;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED] = 0;
    patron = make_unit_shop_patron(100, 0, 0);
    tavern = alloc_test_unit(MAKEFOURCC('n','t','a','v'), 0, 0);
    tavern->data.UnitProfile = &tavern_profile;
    tavern->data.UnitAbilities = &tavern_abilities;
    tavern->s.player = PLAYER_NEUTRAL_PASSIVE;
    tavern->collision = 32.0f;
    tavern->spawn_time = G_Time();
    G_SetStockSlots(tavern, false, 11);
    gi.LinkEntity(tavern);
    T_ASSERT(G_ShopSellsUnit(tavern, hero_id));
    T_EQ(G_GetStock(tavern)->unit_count, 1);
    T_EQ(G_GetStock(tavern)->units[0].current, 1);
    T_ASSERT(!G_ShopPurchaseUnit(player, tavern, hero_id)); /* No Altar: TALT prerequisite. */
    G_SelectEntity(client, tavern);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer udg_SaleCount = 0\n"
        "endglobals\n"
        "function on_unit_sale takes nothing returns nothing\n"
        "  call BJassAssert(GetSoldUnit() != null, \"missing sold unit\")\n"
        "  call BJassAssert(GetUnitTypeId(GetSoldUnit()) == 'Nalc', \"wrong sold type\")\n"
        "  call BJassAssert(GetUnitTypeId(GetSellingUnit()) == 'ntav', \"wrong vendor\")\n"
        "  call BJassAssert(GetOwningPlayer(GetBuyingUnit()) == Player(0), \"wrong buyer\")\n"
        "  set udg_SaleCount = udg_SaleCount + 1\n"
        "endfunction\n"
        "function verify_sale takes nothing returns nothing\n"
        "  call BJassAssert(udg_SaleCount == 1, \"unit sale event did not fire\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger sold = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(sold, Player(PLAYER_NEUTRAL_PASSIVE), EVENT_PLAYER_UNIT_SELL, null)\n"
        "  call TriggerAddAction(sold, function on_unit_sale)\n"
        "endfunction\n"));
    button_params = MAKE(shopItemButtonsParams_t, .client = client, .shop = tavern,
                         .buttons = buttons, .max_buttons = 4);
    button_count = G_GetShopButtons(&button_params);
    T_EQ(button_count, 1);
    T_ASSERT(buttons[0].disabled);
    altar = alloc_test_unit(MAKEFOURCC('h','a','l','t'), 256, 0);
    altar->s.player = 0;
    T_ASSERT(G_ShopPurchaseUnit(player, tavern, hero_id));
    FILTER_EDICTS(unit, unit->inuse && unit != tavern && unit != patron &&
                  unit->class_id == hero_id && unit->s.player == 0) { hired = unit; break; }
    T_NOT_NULL(hired);
    if (hired) {
        T_ASSERT(G_UnitIsHero(hired));
        T_EQ(hired->unit_state->hero.level, 1);
        T_EQ(hired->unit_state->hero.skillpoints, 1);
        T_ASSERT(hired->unit_state->proper_name != NULL);
        T_ASSERT(!strcmp(hired->unit_state->proper_name, "Aegis") ||
                 !strcmp(hired->unit_state->proper_name, "Thundar") ||
                 !strcmp(hired->unit_state->proper_name, "Maiev"));
    }
    G_RunEvents(); jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_sale", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 4575);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 400);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED], 5);
    T_EQ(client->score.values[WC3_PLAYER_SCORE_MERCS_HIRED], 0);

    /* A Tavern remains selected while its unit stock is cooling down. When
     * the deadline expires, the server must dirty and rebuild the command
     * card so the refreshed stock count is visible without reselection. */
    G_SelectEntity(client, tavern);
    client->commands_dirty = false;
    level.time += 1000; // milliseconds; authored fixture stockRegen is one second
    G_UpdateSelectedShopStock(client);
    T_ASSERT(client->commands_dirty);
    T_EQ(G_GetStock(tavern)->units[0].current, 1);
    button_params = MAKE(shopItemButtonsParams_t, .client = client, .shop = tavern,
                         .buttons = buttons, .max_buttons = 4);
    button_count = G_GetShopButtons(&button_params);
    T_EQ(button_count, 1);
    T_EQ(buttons[0].number, 1u);
    T_ASSERT(buttons[0].disabled); /* Second hero needs Tier 2 plus an Altar. */
    T_ASSERT(!G_ShopPurchaseUnit(player, tavern, hero_id));
    tier2 = alloc_test_unit(MAKEFOURCC('h','k','e','e'), 320, 0);
    tier2->s.player = 0;
    G_SetPlayerTechMaxAllowed(client, hero_id, 1);
    T_ASSERT(!G_ShopPurchaseUnit(player, tavern, hero_id));
    button_count = G_GetShopButtons(&button_params);
    T_ASSERT(button_count && buttons[0].disabled);
    G_SetPlayerTechMaxAllowed(client, hero_id, -1);
    T_ASSERT(G_ShopPurchaseUnit(player, tavern, hero_id));

    T_ASSERT(G_AddUnitStock(tavern, hero_id, 1, 1));
    button_count = G_GetShopButtons(&button_params);
    T_EQ(button_count, 1);
    T_ASSERT(buttons[0].disabled); /* Third hero needs Tier 3 plus an Altar. */
    T_ASSERT(!G_ShopPurchaseUnit(player, tavern, hero_id));
    tier3 = alloc_test_unit(MAKEFOURCC('h','c','a','s'), 384, 0);
    tier3->s.player = 0;
    queued_hero = alloc_test_unit(hero_id, 384, 32);
    queued_hero->s.player = 0;
    G_SetUnitFlag(queued_hero, UNIT_FLAG_TRAINING, true);
    button_count = G_GetShopButtons(&button_params);
    T_ASSERT(button_count && buttons[0].disabled); /* A queued altar hero reserves the final slot. */
    T_ASSERT(!G_ShopPurchaseUnit(player, tavern, hero_id));
    G_FreeEdict(queued_hero); /* Cancelling training releases its reservation. */
    T_ASSERT(G_ShopPurchaseUnit(player, tavern, hero_id));

    T_ASSERT(G_AddUnitStock(tavern, hero_id, 1, 1));
    button_count = G_GetShopButtons(&button_params);
    T_EQ(button_count, 1);
    T_ASSERT(buttons[0].disabled); /* Three existing Heroes hit the player-wide cap. */
    T_ASSERT(!G_ShopPurchaseUnit(player, tavern, hero_id));

    G_TestPopAbilityConfig();
    G_SetSLKRows("UnitData", old_data); free_slk_rows(data_rows);
    G_SetProfileRows(old_profile); free_slk_rows(profile_rows);
    G_SetSLKRows("UnitUI", old_ui); free_slk_rows(ui_rows);
    G_SetSLKRows("UnitBalance", old_balance); free_slk_rows(balance_rows);
    G_SetSLKRows("AbilityData", old_ability); free_slk_rows(ability_rows);
}

TEST(wc3_items, map_custom_reward_stock_uses_base_item_art_in_shop_buttons) {
    static UnitAbilities_t const sell_items = { .abilList = "Asid", .heroAbilList = "" };
    static uint32_t const stock_ids[] = {
        MAKEFOURCC('I','0','0','0'), MAKEFOURCC('I','0','0','1'), MAKEFOURCC('I','0','0','2')
    };
    static uint32_t const base_ids[] = {
        MAKEFOURCC('f','r','h','g'), MAKEFOURCC('a','r','s','h'), MAKEFOURCC('b','l','b','a')
    };
    unitData_t custom_items[3] = {
        { .originalUnitID = MAKEFOURCC('f','r','h','g'), .newUnitID = MAKEFOURCC('I','0','0','0') },
        { .originalUnitID = MAKEFOURCC('a','r','s','h'), .newUnitID = MAKEFOURCC('I','0','0','1') },
        { .originalUnitID = MAKEFOURCC('b','l','b','a'), .newUnitID = MAKEFOURCC('I','0','0','2') },
    };
    mapInfo_t mapinfo = { .num_userCreatedItems = 3, .userCreatedItems = custom_items };
    mapInfo_t const *old_mapinfo;
    edict_t *player, *hero, *armory;
    gameCommandButton_t buttons[4];
    shopItemButtonsParams_t params;

    setup_test_world();
    player = &g_edicts[0];
    player->client->ps.number = 0;
    hero = make_item_test_inventory_unit(0, 0);
    hero->s.player = 0;
    armory = alloc_test_unit(MAKEFOURCC('o','0','0','1'), 0, 0);
    armory->data.UnitAbilities = &sell_items;
    armory->s.player = PLAYER_NEUTRAL_PASSIVE;
    armory->collision = 32.0f;
    armory->spawn_time = G_Time();
    G_SetStockSlots(armory, true, 11);
    gi.LinkEntity(armory);

    old_mapinfo = level.mapinfo;
    level.mapinfo = &mapinfo;
    G_SetMapUnitOverrides(&mapinfo);
    FOR_LOOP(i, 3) {
        T_EQ(G_ItemBaseID(stock_ids[i]), base_ids[i]);
        T_ASSERT(G_AddItemStock(armory, stock_ids[i], 1, 1));
    }
    params = (shopItemButtonsParams_t){
        .client = player->client, .shop = armory, .buttons = buttons, .max_buttons = 4
    };

    T_EQ(G_GetShopItemButtons(&params), 3);
    FOR_LOOP(i, 3) {
        char expected_code[5];
        memcpy(expected_code, &stock_ids[i], 4);
        expected_code[4] = '\0';
        T_STREQ(buttons[i].command, expected_code);
        T_STREQ(buttons[i].art, "TestUI\\Textures\\solid_white.blp");
        T_ASSERT(!buttons[i].disabled);
    }

    G_SetMapUnitOverrides(NULL);
    level.mapinfo = old_mapinfo;
}

TEST(wc3_items, map_custom_item_art_inheritance_cycle_falls_back_to_item_id) {
    unitData_t custom_items[] = {
        { .originalUnitID = MAKEFOURCC('I','0','0','1'), .newUnitID = MAKEFOURCC('I','0','0','0') },
        { .originalUnitID = MAKEFOURCC('I','0','0','0'), .newUnitID = MAKEFOURCC('I','0','0','1') },
    };
    mapInfo_t mapinfo = { .num_userCreatedItems = 2, .userCreatedItems = custom_items };
    mapInfo_t const *old_mapinfo;

    setup_test_world();
    old_mapinfo = level.mapinfo;
    level.mapinfo = &mapinfo;
    T_EQ(G_ItemBaseID(MAKEFOURCC('I','0','0','0')), MAKEFOURCC('I','0','0','0'));
    T_EQ(G_ItemBaseID(MAKEFOURCC('I','0','0','1')), MAKEFOURCC('I','0','0','1'));
    level.mapinfo = old_mapinfo;
}

TEST(wc3_items, map_created_reward_purchase_runs_sell_item_reward_flow) {
    static UnitAbilities_t const sell_items = { .abilList = "Asid", .heroAbilList = "" };
    static uint32_t const stock_ids[] = {
        MAKEFOURCC('I','0','0','0'), MAKEFOURCC('I','0','0','1'), MAKEFOURCC('I','0','0','2')
    };
    static uint32_t const base_ids[] = {
        MAKEFOURCC('f','r','h','g'), MAKEFOURCC('a','r','s','h'), MAKEFOURCC('b','l','b','a')
    };
    unitData_t custom_items[3] = {
        { .originalUnitID = MAKEFOURCC('f','r','h','g'), .newUnitID = MAKEFOURCC('I','0','0','0') },
        { .originalUnitID = MAKEFOURCC('a','r','s','h'), .newUnitID = MAKEFOURCC('I','0','0','1') },
        { .originalUnitID = MAKEFOURCC('b','l','b','a'), .newUnitID = MAKEFOURCC('I','0','0','2') },
    };
    mapInfo_t mapinfo = { .num_userCreatedItems = 3, .userCreatedItems = custom_items };
    mapInfo_t const *old_mapinfo;
    edict_t *player, *buyer, *armory;
    int32_t selected = 1; /* Arcanite Shield, matching OrcX01 I001. */
    bool got_reward = false;

    setup_test_world();
    player = &g_edicts[0];
    player->client->connected = true;
    player->client->ps.number = 0;
    player->client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;

    old_mapinfo = level.mapinfo;
    level.mapinfo = &mapinfo;
    G_SetMapUnitOverrides(&mapinfo);

    /* This is the OrcX01 EVENT_PLAYER_UNIT_SELL_ITEM reward action in a
     * compact fixture: remove all three placeholders, grant the matching
     * base item, then mark the quest complete. */
    T_ASSERT(run_test_jass(
        "globals\n"
        "  boolean udg_GameOver = false\n"
        "  integer udg_QuestHarpyThreatProgress = 4\n"
        "  quest rewardQuest = null\n"
        "  trigger completeTrigger = null\n"
        "endglobals\n"
        "function reward_condition takes nothing returns boolean\n"
        "  if udg_GameOver then\n"
        "    return false\n"
        "  endif\n"
        "  if udg_QuestHarpyThreatProgress != 4 then\n"
        "    return false\n"
        "  endif\n"
        "  return GetItemTypeId(GetSoldItem()) == 'I000' or GetItemTypeId(GetSoldItem()) == 'I001' or GetItemTypeId(GetSoldItem()) == 'I002'\n"
        "endfunction\n"
        "function reward_sold takes nothing returns nothing\n"
        "  local integer soldId = GetItemTypeId(GetSoldItem())\n"
        "  call DisableTrigger(GetTriggeringTrigger())\n"
        "  call RemoveItemFromStock(GetSellingUnit(), 'I000')\n"
        "  call RemoveItemFromStock(GetSellingUnit(), 'I001')\n"
        "  call RemoveItemFromStock(GetSellingUnit(), 'I002')\n"
        "  if soldId == 'I000' then\n"
        "    call UnitAddItemById(GetBuyingUnit(), 'frhg')\n"
        "  elseif soldId == 'I001' then\n"
        "    call UnitAddItemById(GetBuyingUnit(), 'arsh')\n"
        "  elseif soldId == 'I002' then\n"
        "    call UnitAddItemById(GetBuyingUnit(), 'blba')\n"
        "  endif\n"
        "  call TriggerExecute(completeTrigger)\n"
        "endfunction\n"
        "function complete_reward takes nothing returns nothing\n"
        "  if not udg_GameOver then\n"
        "    call QuestSetCompleted(rewardQuest, true)\n"
        "  endif\n"
        "endfunction\n"
        "function verify_reward takes nothing returns nothing\n"
        "  call BJassAssert(IsQuestCompleted(rewardQuest), \"reward purchase did not complete quest\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger sold = CreateTrigger()\n"
        "  set rewardQuest = CreateQuest()\n"
        "  set completeTrigger = CreateTrigger()\n"
        "  call TriggerAddAction(completeTrigger, function complete_reward)\n"
        "  call TriggerRegisterPlayerUnitEvent(sold, Player(PLAYER_NEUTRAL_PASSIVE), EVENT_PLAYER_UNIT_SELL_ITEM, null)\n"
        "  call TriggerAddCondition(sold, Condition(function reward_condition))\n"
        "  call TriggerAddAction(sold, function reward_sold)\n"
        "endfunction\n"));

    buyer = make_item_test_inventory_unit(0, 0);
    buyer->s.player = 0;
    armory = alloc_test_unit(MAKEFOURCC('o','0','0','1'), 0, 0);
    armory->s.player = PLAYER_NEUTRAL_PASSIVE;
    armory->data.UnitAbilities = &sell_items;
    armory->collision = 32.0f;
    armory->spawn_time = G_Time();
    armory->selected |= 1;
    player->client->connected = true;
    player->client->ps.number = 0;
    G_SelectEntity(player->client, armory);
    G_SetStockSlots(armory, true, 11);
    gi.LinkEntity(armory);
    FOR_LOOP(i, 3) T_ASSERT(G_AddItemStock(armory, stock_ids[i], 1, 1));
    T_ASSERT(G_FindShopPatron(player->client, armory) == buyer);
    T_ASSERT(G_ShopPurchaseItem(player, armory, stock_ids[selected]));
    player->client->commands_dirty = false;
    /* In the live frame the sell event is published during client-command
     * handling and dispatched next frame, after end-of-frame item cleanup. */
    G_RunConsumedItemFrees();
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(player->client->commands_dirty);
    jass_callbyname(level.vm, "verify_reward", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));

    T_EQ(G_GetStock(armory)->item_count, 0);
    T_ASSERT(player->client->commands_dirty);
    FOR_LOOP(i, MAX_INVENTORY) {
        if (G_InventoryItem(buyer, i) && G_InventoryItem(buyer, i)->class_id == base_ids[selected]) got_reward = true;
    }
    T_ASSERT(got_reward);

    G_SetMapUnitOverrides(NULL);
    level.mapinfo = old_mapinfo;
}

TEST(wc3_items, selected_neutral_shop_shows_and_clears_authored_patron_arrow) {
    static cstring_t const ability_config =
        "[Aneu]\nTargetArt=TestUI\\Models\\anim_projectile.mdx\n";
    gameClient_t *client;
    edict_t *player, *patron, *shop, *arrow = NULL;
    bool lingering = false;
    float const southeast_yaw = -0.78539816339f;

    reset_entities();
    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    patron = make_unit_shop_patron(100, 0, 0);
    patron->s.radius = 48.0f;
    shop = make_unit_test_shop(0, 0);
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    G_SelectEntity(client, shop);
    G_UpdateShopPatronEffect(client);

    FILTER_EDICTS(effect, effect->inuse &&
                  effect->status_effect_code == WC3_EFFECT_SHOP_PATRON_ARROW) {
        arrow = effect;
        break;
    }
    T_NOT_NULL(arrow);
    if (arrow) {
        T_EQ(arrow->goalentity, patron);
        T_EQ(arrow->owner, player);
        T_EQ(arrow->s.player, client->ps.number);
        T_ASSERT(arrow->svflags & SVF_OWNER_ONLY);
        T_EQ(arrow->s.model, G_RegisterModel("TestUI\\Models\\anim_projectile.mdx"));
        T_FEQ(arrow->wait, 120.0f, 0.001f);
        T_FEQ(arrow->s.angle, southeast_yaw, 0.001f);
        T_ASSERT(arrow->s.flags & EF_NOT_SELECTABLE);
        patron->s.angle = 1.25f;
        G_RunEntity(arrow);
        T_FEQ(arrow->s.angle, southeast_yaw, 0.001f);
        /* Moving the purchaser must retire the indicator even if no command
         * card was invalidated; returning into range recreates it. */
        patron->s.origin2.x = patron->s.origin.x = 5000.0f;
        level.time += 151;
        G_UpdateSelectedShopStock(client);
        T_ASSERT(!arrow->inuse);
        patron->s.origin2.x = patron->s.origin.x = 100.0f;
        level.time += 151;
        G_UpdateSelectedShopStock(client);
        arrow = NULL;
        FILTER_EDICTS(effect, effect->inuse &&
                      effect->status_effect_code == WC3_EFFECT_SHOP_PATRON_ARROW) {
            arrow = effect; break;
        }
        T_NOT_NULL(arrow);
        if (arrow) T_EQ(arrow->goalentity, patron);
    }

    G_DeselectEntity(client, shop);
    G_UpdateShopPatronEffect(client);
    T_ASSERT(!arrow || !arrow->inuse);
    FILTER_EDICTS(effect, effect->inuse &&
                  effect->status_effect_code == WC3_EFFECT_SHOP_PATRON_ARROW)
        lingering = true;
    T_ASSERT(!lingering);
    G_TestPopAbilityConfig();
}

/* Capture the command layer itself: a successful server-side purchase alone
 * does not guarantee the player can click a covered command. */
static struct {
    int x[12], y[12];
    unsigned count;
    bool move, stock;
} mobile_shop_card;

static void capture_mobile_shop(pfWriteType_t type, void const *value) {
    uiFrame_t const *frame = value;
    if (type != PF_UIFRAME || !frame || frame->flags.type != FT_COMMANDBUTTON) return;
    unsigned const i = mobile_shop_card.count++;
    if (i >= 12) return;
    mobile_shop_card.x[i] = frame->points.x[FPP_MIN].offset;
    mobile_shop_card.y[i] = frame->points.y[FPP_MIN].offset;
    if (!frame->onclick) return;
    if (!strcmp(frame->onclick, "button CmdMove")) mobile_shop_card.move = true;
    if (!strcmp(frame->onclick, "button nmer")) mobile_shop_card.stock = true;
}

TEST(wc3_items, mobile_shop_keeps_stock_and_move_separately_clickable) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    setup_test_world();
    edict_t *player = &g_edicts[0];
    gameClient_t *client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    make_unit_shop_patron(100, 0, 0);
    edict_t *shop = make_unit_test_shop(0, 0);
    shop->s.player = 0;
    T_ASSERT(G_AddUnitStock(shop, MAKEFOURCC('n','m','e','r'), 1, 1));
    G_SelectEntity(client, shop);
    memset(&mobile_shop_card, 0, sizeof(mobile_shop_card));
    gi.Write = capture_mobile_shop;
    Get_Commands_f(player);
    gi.Write = old_write;
    T_ASSERT(mobile_shop_card.move);
    T_ASSERT(mobile_shop_card.stock);
    T_ASSERT(mobile_shop_card.count >= 2 && mobile_shop_card.count <= 12);
    FOR_LOOP(i, MIN(12u, mobile_shop_card.count)) {
        FOR_LOOP(j, i) {
            T_ASSERT(mobile_shop_card.x[i] != mobile_shop_card.x[j] ||
                     mobile_shop_card.y[i] != mobile_shop_card.y[j]);
        }
    }
}

/* Custom sale actions can consume the purchased unit before reading its name.
 * Only this event's own sold unit remains readable, not other pending frees. */
TEST(wc3_items, mobile_shop_removed_sale_identity_lasts_only_for_its_action) {
    setup_test_world();
    edict_t *player = &g_edicts[0];
    gameClient_t *client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    make_unit_shop_patron(100, 0, 0);
    edict_t *shop = make_unit_test_shop(0, 0);
    T_ASSERT(G_AddUnitStock(shop, MAKEFOURCC('n','m','e','r'), 1, 1));
    T_ASSERT(run_test_jass(
        "globals\n"
        "  hashtable ht = null\n"
        "  integer soldType = 0\n"
        "  string soldName = \"\"\n"
        "endglobals\n"
        "function on_sale takes nothing returns nothing\n"
        "  local unit other = CreateUnit(Player(0), 'hpea', 64., 0., 0.)\n"
        "  call SaveUnitHandle(ht, 1, 1, GetSoldUnit())\n"
        "  call SaveUnitHandle(ht, 1, 2, other)\n"
        "  call RemoveUnit(other)\n"
        "  call RemoveUnit(LoadUnitHandle(ht, 1, 1))\n"
        "  set soldType = GetUnitTypeId(LoadUnitHandle(ht, 1, 1))\n"
        "  set soldName = GetUnitName(LoadUnitHandle(ht, 1, 1))\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 2) == null, \"unrelated removed unit revived\")\n"
        "  call BJassAssert(LoadItemHandle(ht, 1, 1) == null, \"removed unit aliased as item\")\n"
        "endfunction\n"
        "function verify_sale takes nothing returns nothing\n"
        "  call BJassAssert(soldType == 'nmer', \"missing sold type after RemoveUnit\")\n"
        "  call BJassAssert(soldName == GetObjectName('nmer'), \"missing sold name after RemoveUnit\")\n"
        "  call BJassAssert(LoadUnitHandle(ht, 1, 1) == null, \"removed unit escaped callback\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set ht = InitHashtable()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(PLAYER_NEUTRAL_PASSIVE), EVENT_PLAYER_UNIT_SELL, null)\n"
        "  call TriggerAddAction(t, function on_sale)\n"
        "endfunction\n"));
    T_ASSERT(G_ShopPurchaseUnit(player, shop, MAKEFOURCC('n','m','e','r')));
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    jass_callbyname(level.vm, "verify_sale", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_RunDeferredFrees();
    jass_callbyname(level.vm, "verify_sale", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_items, neutral_unit_shop_runtime_stock_override_is_immediate_and_replenishes) {
    edict_t *player;
    gameClient_t *client;
    edict_t *shop;
    gameCommandButton_t buttons[12];
    shopItemButtonsParams_t params;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    make_unit_shop_patron(100, 0, 0);
    shop = make_unit_test_shop(0, 0);
    params = (shopItemButtonsParams_t){ .client = client, .shop = shop, .buttons = buttons, .max_buttons = 12 };

    /* Campaign stock natives override the authored initial delay immediately. */
    T_ASSERT(G_AddUnitStock(shop, MAKEFOURCC('n','m','e','r'), 1, 1));
    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->units[0].current, 1);
    T_EQ(G_GetStock(shop)->units[0].maximum, 1);
    T_ASSERT(!buttons[0].disabled);

    T_ASSERT(G_ShopPurchaseUnit(player, shop, MAKEFOURCC('n','m','e','r')));
    T_EQ(G_GetStock(shop)->units[0].current, 0);
    level.time += 5000;
    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->units[0].current, 1);
    T_ASSERT(!buttons[0].disabled);

    G_RemoveUnitStock(shop, MAKEFOURCC('n','m','e','r'));
    T_EQ(G_GetShopButtons(&params), 0);
}

/* Dynamic sale slots belong to Asud. A profile entry (or a change to its
 * stock count) is not one of the runtime types added by a map. */
TEST(wc3_items, dynamic_unit_stock_does_not_lose_slots_to_profile_buttons) {
    uint32_t const fixed = MAKEFOURCC('n','m','e','r');
    uint32_t const first = MAKEFOURCC('h','p','e','a');
    uint32_t const second = MAKEFOURCC('h','f','o','o');
    setup_test_world();
    edict_t *shop = make_unit_test_shop(0, 0);
    G_SetStockSlots(shop, false, 1);
    T_ASSERT(G_AddUnitStock(shop, fixed, 2, 2));
    T_ASSERT(G_AddUnitStock(shop, first, 1, 1));
    T_ASSERT(G_ShopSellsUnit(shop, fixed));
    T_ASSERT(G_ShopSellsUnit(shop, first));
    T_ASSERT(G_AddUnitStock(shop, first, 2, 2));
    T_ASSERT(!G_AddUnitStock(shop, second, 1, 1));
    G_RemoveUnitStock(shop, fixed);
    T_ASSERT(!G_AddUnitStock(shop, second, 1, 1));
    T_ASSERT(G_AddUnitStock(shop, fixed, 1, 1));
    G_RemoveUnitStock(shop, first);
    T_ASSERT(G_AddUnitStock(shop, second, 1, 1));
    T_ASSERT(G_ShopSellsUnit(shop, second));
    T_ASSERT(!G_ShopSellsUnit(shop, first));
    G_SetStockSlots(shop, false, 0);
    T_ASSERT(!G_AddUnitStock(shop, first, 1, 1));
}

TEST(wc3_items, dynamic_unit_stock_excludes_unavailable_types_per_buyer) {
    uint32_t const id = MAKEFOURCC('n','m','e','r');
    gameCommandButton_t buttons[12];
    setup_test_world();
    edict_t *player = &g_edicts[0];
    gameClient_t *client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 10;
    make_unit_shop_patron(100, 0, 0);
    edict_t *shop = make_unit_test_shop(0, 0);
    shopItemButtonsParams_t view = { .client = client, .shop = shop, .buttons = buttons, .max_buttons = 12 };
    T_ASSERT(G_AddUnitStock(shop, id, 1, 1));
    T_EQ(G_GetShopButtons(&view), 1);
    T_ASSERT(!buttons[0].disabled);
    G_SetPlayerTechMaxAllowed(client, id, 0);
    T_EQ(G_GetShopButtons(&view), 0);
    T_ASSERT(!G_ShopPurchaseUnit(player, shop, id));
    T_EQ(G_GetStock(shop)->units[0].current, 1);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 500);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 100);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED], 0);
    /* The shared stock was not removed. Other players can still see it. */
    view.client = G_GetPlayerClientByNumber(1);
    T_NOT_NULL(view.client);
    if (view.client) T_EQ(G_GetShopButtons(&view), 1);
    view.client = client;
    G_SetPlayerTechMaxAllowed(client, id, -1);
    T_EQ(G_GetShopButtons(&view), 1);
    T_ASSERT(G_ShopPurchaseUnit(player, shop, id));
    T_EQ(G_GetShopButtons(&view), 1);
    T_ASSERT(buttons[0].disabled);
    T_EQ(G_GetStock(shop)->units[0].current, 0);
}

TEST(wc3_items, neutral_unit_shop_stock_delay_and_replenishment_are_shared) {
    edict_t *player;
    gameClient_t *client;
    edict_t *shop;
    gameCommandButton_t buttons[12];
    shopItemButtonsParams_t params;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    make_unit_shop_patron(100, 0, 0);
    shop = make_unit_test_shop(0, 0);
    params = (shopItemButtonsParams_t){ .client = client, .shop = shop, .buttons = buttons, .max_buttons = 12 };

    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->units[0].current, 0);
    T_ASSERT(buttons[0].disabled);
    level.time += 3000;
    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->units[0].current, 1);
    T_ASSERT(!buttons[0].disabled);
    level.time += 5000;
    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->units[0].current, 2);
    level.time += 5000;
    T_EQ(G_GetShopButtons(&params), 1);
    T_EQ(G_GetStock(shop)->units[0].current, 2);
}

TEST(wc3_items, neutral_unit_shop_food_failure_preserves_stock_and_resources) {
    edict_t *player;
    gameClient_t *client;
    edict_t *shop;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 1;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED] = 0;
    make_unit_shop_patron(100, 0, 0);
    shop = make_unit_test_shop(0, 0);
    level.time += 3000;

    T_ASSERT(!G_ShopPurchaseUnit(player, shop, MAKEFOURCC('n','m','e','r')));
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 500);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 100);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED], 0);
    T_EQ(G_GetStock(shop)->unit_count, 1);
    T_EQ(G_GetStock(shop)->units[0].current, 1);
}

TEST(wc3_items, neutral_shop_pawns_pawnable_item_at_misc_rate) {
    edict_t *player;
    gameClient_t *client;
    edict_t *hero;
    edict_t *shop;
    edict_t *item;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;
    hero = make_item_test_inventory_unit(100, 0);
    hero->s.player = 0;
    shop = make_item_test_shop(0, 0);

    T_ASSERT(G_ShopPurchaseItem(player, shop, MAKEFOURCC('s','p','r','o')));
    item = G_InventoryItem(hero, 0);
    T_NOT_NULL(item);
    T_ASSERT(G_ShopPawnItem(&(shopPawnItemParams_t){
        .clent = player, .shop = shop, .carrier = hero, .item = item }));
    T_NULL(G_InventoryItem(hero, 0));
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 425);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 88);
}

TEST(wc3_items, carried_charge_change_refreshes_inventory_and_same_value_is_noop) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    edict_t *player;
    gameClient_t *client;
    edict_t *unit;
    edict_t *item;

    setup_test_world();
    player = &g_edicts[0];
    client = player->client;
    unit = make_item_test_inventory_unit(0, 0);
    item = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 32, 0);
    SP_SpawnItem(item);
    gi.LinkEntity(item);

    T_NOT_NULL(client);
    client->ps.number = 0;
    G_SelectEntity(client, unit);

    /* Pick up while disconnected so the assertion below observes only the
     * charge-change refresh path. */
    G_SetClientConnected(player, false);
    T_ASSERT(G_PickupItem(unit, item));
    G_SetClientConnected(player, true);

    reset_inventory_refresh_capture();
    gi.Write = capture_inventory_refresh_write;
    gi.unicast = capture_inventory_refresh_unicast;
    G_SetItemCharges(item, 3);
    gi.Write = old_write;
    gi.unicast = old_unicast;

    T_EQ(G_ItemCharges(item), 3);
    T_ASSERT(inventory_refresh_saw_inventory_layer);
    T_ASSERT(!inventory_refresh_saw_other_layer);
    T_ASSERT(inventory_refresh_unicast_count > 0);
    T_ASSERT(inventory_refresh_unicast_target == player);

    reset_inventory_refresh_capture();
    gi.Write = capture_inventory_refresh_write;
    gi.unicast = capture_inventory_refresh_unicast;
    G_SetItemCharges(item, 3);
    gi.Write = old_write;
    gi.unicast = old_unicast;

    T_EQ(inventory_refresh_unicast_count, 0);
    T_ASSERT(!inventory_refresh_saw_inventory_layer);
}

TEST(wc3_items, perishable_success_consumes_charge_and_removes_at_zero) {
    ItemData_t perishable = { .perishable = true };
    edict_t *item;

    setup_test_world();
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 64, 0);
    item->data.ItemData = &perishable;
    G_AddItem(item);
    G_GetItem(item)->charges = 2;

    G_ConsumeItemCharge(item);
    T_ASSERT(item->inuse);
    T_EQ(G_GetItem(item)->charges, 1);

    G_ConsumeItemCharge(item);
    T_ASSERT(!item->inuse);
}

TEST(wc3_items, nonperishable_use_decrements_charges_but_keeps_item_at_zero) {
    ItemData_t reusable = { .perishable = false };
    edict_t *item;

    setup_test_world();
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 64, 0);
    item->data.ItemData = &reusable;
    G_AddItem(item);
    G_GetItem(item)->charges = 2;

    G_ConsumeItemCharge(item);
    T_ASSERT(item->inuse);
    T_EQ(G_GetItem(item)->charges, 1);

    G_ConsumeItemCharge(item);
    T_ASSERT(item->inuse);
    T_ASSERT(!G_GetItem(item) || G_GetItem(item)->charges == 0);
}

TEST(wc3_items, inventory_click_uses_itemdata_ability_list_and_applies_scroll) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    edict_t *clent;
    gameClient_t *client;
    edict_t *unit;
    edict_t *item;
    float base_armor;
    bool found_buff = false;
    cstring_t command[] = { "inventory", "0" };

    setup_test_world();
    clent = &g_edicts[0];
    client = clent->client;
    gi.Write = item_noop_write;
    gi.unicast = item_noop_unicast;

    unit = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    unit->s.player = client->ps.number;
    unit->svflags |= SVF_MONSTER;
    unit->targtype = TARG_GROUND;
    unit->unit_state->armor_value = 3.0f;
    base_armor = G_UnitArmorValue(unit);
    G_SelectEntity(client, unit);

    item = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 32, 0);
    SP_SpawnItem(item);
    gi.LinkEntity(item);
    T_STREQ(G_ItemAbilityList(item), "AIda");
    T_ASSERT(G_AddItemToSlot(unit, item, 0));

    G_ClientCommand(clent, 2, command);

    T_FEQ(G_UnitArmorValue(unit), base_armor + 2.0f, 0.01f);
    FOR_LOOP(i, MAX_UNIT_STATUSES) {
        if (unit->unit_state->statuses[i].level && unit->unit_state->statuses[i].code == MAKEFOURCC('B','d','e','f')) {
            found_buff = true;
            break;
        }
    }
    T_ASSERT(found_buff);
    T_NULL(G_InventoryItem(unit, 0));
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    G_RunEvents();
    G_RunConsumedItemFrees();
    T_ASSERT(!item->inuse);

    gi.Write = old_write;
    gi.unicast = old_unicast;
}

TEST(wc3_items, drop_preserves_item_charges) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(128, 256);
    edict_t *item = alloc_test_unit(MAKEFOURCC('s','p','r','o'), 64, 0);

    SP_SpawnItem(item); gi.LinkEntity(item);
    T_EQ(G_ItemCharges(item), 1);
    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_DropItem(unit, 0));
    T_EQ(G_ItemCharges(item), 1);
}

TEST(wc3_items, jass_item_charge_natives_use_runtime_item_state) {
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local item i = CreateItem('spro', 64.0, 64.0)\n"
        "  call BJassAssert(GetItemCharges(i) == 1, \"initial charges\")\n"
        "  call SetItemCharges(i, 3)\n"
        "  call BJassAssert(GetItemCharges(i) == 3, \"updated charges\")\n"
        "  call SetItemCharges(i, -1)\n"
        "  call BJassAssert(GetItemCharges(i) == 0, \"negative charges clamp\")\n"
        "endfunction\n"));
}

TEST(wc3_items, point_target_item_walks_into_range_then_places_at_clicked_point) {
    static char const ability_slk[] =
        "ID;PWXL;N;EBB;Y4;X14\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"targs\"\nC;Y1;X5;K\"Cost1\"\nC;Y1;X6;K\"Cool1\"\n"
        "C;Y1;X7;K\"Rng1\"\nC;Y1;X8;K\"Dur1\"\nC;Y1;X9;K\"HeroDur1\"\n"
        "C;Y1;X10;K\"DataA1\"\nC;Y1;X11;K\"DataB1\"\nC;Y1;X12;K\"DataC1\"\n"
        "C;Y1;X13;K\"DataD1\"\nC;Y1;X14;K\"UnitID1\"\n"
        "C;Y2;X1;K\"AInv\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X10;K\"6\"\nC;Y2;X12;K\"1\"\n"
        "C;Y3;X1;K\"AIpm\"\nC;Y3;X2;K\"AIpm\"\nC;Y3;X3;K\"1\"\n"
        "C;Y3;X4;K\"ground\"\nC;Y3;X5;K\"0\"\nC;Y3;X6;K\"0\"\n"
        "C;Y3;X7;K\"96\"\nC;Y3;X8;K\"0\"\nC;Y3;X14;K\"hfoo\"\n"
        "C;Y4;X1;K\"AOfs\"\nC;Y4;X2;K\"AOfs\"\nC;Y4;X3;K\"1\"\n"
        "C;Y4;X4;K\"ground,enemy\"\nC;Y4;X7;K\"500\"\nC;Y4;X8;K\"1\"\n"
        "C;Y4;X16;K\"128\"\nE\n";
    static UnitAbilities_t abilities = { .abilList = "AInv", .heroAbilList = "" };
    ItemData_t item_data = { .abilList = "AIpm", .uses = 4, .perishable = false };
    slkTestData_t *rows, *old;
    edict_t *player, *hero, *item, *mine = NULL, *approach = NULL;
    uint32_t hero_slot, item_slot;
    cstring_t const save_path = Test_TempPath("point-item-approach-save.bin");
    cstring_t far_click[] = { "point", "700", "0" };
    cstring_t replace_approach[] = { "button", "Amov" };
    cstring_t replace_click[] = { "point", "20", "0" };
    cstring_t another_far_click[] = { "point", "1300", "0" };
    cstring_t save_far_click[] = { "point", "620", "800" };
    cstring_t valid_click[] = { "point", "640", "0" };

    setup_test_world();
    rows = parse_slk_string(ability_slk); old = G_SetSLKRows("AbilityData", rows);
    player = &g_edicts[0]; player->client->ps.number = 0;
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    hero_slot = (uint32_t)(hero - g_edicts);
    hero->data.UnitAbilities = &abilities; hero->s.player = 0; hero->svflags |= SVF_MONSTER;
    hero->targtype = TARG_GROUND; hero->health.value = hero->health.max_value = 100;
    hero->think = monster_think; hero->stand = unit_stand; hero->movetype = MOVETYPE_STEP;
    hero->collision = 16.0f; unit_stand(hero); gi.LinkEntity(hero);
    hero->unit_state->ranks[0] = MAKE(heroability_t, .code = MAKEFOURCC('A','O','f','s'), .level = 1);
    item = make_item_test_world_item(MAKEFOURCC('g','o','b','m'), 0, 0);
    item_slot = (uint32_t)(item - g_edicts);
    G_AddItem(item);
    item->data.ItemData = &item_data; G_GetItem(item)->charges = 4; item->spawn_time = 1234;
    T_ASSERT(G_AddItemToSlot(hero, item, 0));
    G_SelectEntity(player->client, hero);

    G_UseItem(hero, 0);
    T_NOT_NULL(player->client->menu.on_location_selected);
    T_EQ(player->client->menu.ability_item, item);
    T_EQ(player->client->menu.ability_item_spawn_time, item->spawn_time);
    T_EQ(G_ItemCharges(item), 4);
    G_ClientCommand(player, 3, far_click);
    T_NULL(player->client->menu.on_location_selected);
    T_ASSERT(move_is_active_order_walk(hero));
    T_NOT_NULL(hero->goalentity);
    if (hero->goalentity) T_FEQ(hero->goalentity->s.origin2.x, 700.0f, 0.001f);
    T_EQ(G_ItemCharges(item), 4);
    FILTER_EDICTS(ent, ent->inuse && ent->owner == hero && G_GetChannel(ent) && G_GetChannel(ent)->source_item == item && ent->class_id == MAKEFOURCC('A','I','p','m')) {
        approach = ent; break;
    }
    T_NOT_NULL(approach);
    if (!approach) { G_SetSLKRows("AbilityData", old); free_slk_rows(rows); return; }
    T_FEQ(approach->s.origin2.x, 700.0f, 0.001f);

    /* Replacing the approach order cancels its deferred item cast. */
    G_ClientCommand(player, 2, replace_approach);
    G_ClientCommand(player, 3, replace_click);
    level.time += FRAMETIME;
    G_RunEntities();
    T_ASSERT(!approach->inuse);
    T_EQ(G_ItemCharges(item), 4);
    mine = NULL;
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o') && ent->owner == hero) {
        mine = ent; break;
    }
    T_NULL(mine);

    G_UseItem(hero, 0);
    G_ClientCommand(player, 3, far_click);
    T_NOT_NULL(hero->goalentity);
    if (hero->goalentity) T_FEQ(hero->goalentity->s.origin2.x, 700.0f, 0.001f);
    FILTER_EDICTS(ent, ent->inuse && ent->owner == hero && G_GetChannel(ent) && G_GetChannel(ent)->source_item == item && ent->class_id == MAKEFOURCC('A','I','p','m')) {
        approach = ent; break;
    }
    T_NOT_NULL(approach);
    if (!approach) { G_SetSLKRows("AbilityData", old); free_slk_rows(rows); return; }
    {
        float const start_x = hero->s.origin2.x;
        uint32_t frame;
        for (frame = 0; frame < 200 && approach->inuse; frame++) {
            level.time += FRAMETIME;
            G_RunEntities();
        }
        T_ASSERT(hero->s.origin2.x > start_x);
        T_ASSERT(frame < 200);
    }
    T_ASSERT(!approach->inuse);
    T_EQ(G_ItemCharges(item), 3);
    T_NULL(player->client->menu.ability_item);
    T_EQ(player->client->menu.ability_item_spawn_time, 0);
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o') && ent->owner == hero) {
        mine = ent; break;
    }
    T_NOT_NULL(mine);
    T_FEQ(mine->s.origin2.x, 700.0f, 0.001f);

    /* An accepted in-range point cast replaces an older deferred cast too. */
    G_UseItem(hero, 0);
    G_ClientCommand(player, 3, another_far_click);
    approach = NULL;
    FILTER_EDICTS(ent, ent->inuse && ent->owner == hero && G_GetChannel(ent) && G_GetChannel(ent)->source_item == item && ent->class_id == MAKEFOURCC('A','I','p','m')) {
        approach = ent; break;
    }
    T_NOT_NULL(approach);
    if (!approach) { G_SetSLKRows("AbilityData", old); free_slk_rows(rows); return; }
    T_ASSERT(move_is_active_order_walk(hero));
    T_FEQ(approach->s.origin2.x, 1300.0f, 0.001f);
    G_UseItem(hero, 0);
    G_ClientCommand(player, 3, valid_click);
    T_ASSERT(!approach->inuse);
    T_ASSERT(!move_is_active_order_walk(hero));
    T_EQ(G_ItemCharges(item), 2);
    T_NULL(player->client->menu.ability_item);
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o') && ent->owner == hero) {
        if (Vector2_distance(&ent->s.origin2, &(vec2_t){640, 0}) < 0.001f) mine = ent;
    }
    T_NOT_NULL(mine);
    for (uint32_t frame = 0; frame < 100; frame++) {
        level.time += FRAMETIME;
        G_RunEntities();
    }
    T_EQ(G_ItemCharges(item), 2);
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o') && ent->owner == hero) {
        T_ASSERT(Vector2_distance(&ent->s.origin2, &(vec2_t){1300, 0}) > 0.001f);
    }

    G_UseItem(hero, 0);
    G_ClientCommand(player, 3, save_far_click);
    approach = NULL;
    FILTER_EDICTS(ent, ent->inuse && ent->owner == hero && G_GetChannel(ent) && G_GetChannel(ent)->source_item == item &&
                  ent->class_id == MAKEFOURCC('A','I','p','m')) {
        approach = ent; break;
    }
    T_NOT_NULL(approach);
    if (approach) {
        uint32_t const approach_slot = (uint32_t)(approach - g_edicts);
        bool const saved = WriteGame(save_path);
        T_ASSERT(saved);
        if (saved && ReadGame(save_path)) {
            hero = &globals.edicts[hero_slot]; item = &globals.edicts[item_slot];
            approach = &globals.edicts[approach_slot];
            T_ASSERT(hero->goalentity == approach);
            T_ASSERT(approach->goalentity == approach);
            T_ASSERT(move_is_active_order_walk(hero));
            T_FEQ(approach->s.origin2.x, 620.0f, 0.001f);
            T_FEQ(approach->s.origin2.y, 800.0f, 0.001f);
            {
                float const start_y = hero->s.origin2.y;
                uint32_t frame;
                for (frame = 0; frame < 400 && approach->inuse; frame++) {
                    level.time += FRAMETIME;
                    G_RunEntities();
                }
                T_ASSERT(hero->s.origin2.y > start_y);
                T_ASSERT(frame < 400);
            }
            T_ASSERT(!approach->inuse);
            T_EQ(G_ItemCharges(item), 1);
            mine = NULL;
            FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','f','o','o') &&
                          ent->owner == hero && Vector2_distance(&ent->s.origin2, &(vec2_t){620, 800}) < 0.001f)
                mine = ent;
            T_NOT_NULL(mine);
            if (mine) {
                T_FEQ(mine->s.origin2.x, 620.0f, 0.001f);
                T_FEQ(mine->s.origin2.y, 800.0f, 0.001f);
            }
        } else if (saved) {
            T_ASSERT(false);
        }
    }

    remove(save_path);
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_items, pickup_event_detects_arthas_urn) {
    static UnitAbilities_t abilities = { .abilList = "AInv", .heroAbilList = "" };
    edict_t *arthas = NULL;
    edict_t *urn;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit arthas = null\n"
        "  quest urnQuest = null\n"
        "endglobals\n"
        "function on_pickup takes nothing returns nothing\n"
        "  if GetItemTypeId(GetManipulatedItem()) == 'ktrm' and GetManipulatingUnit() == arthas then\n"
        "    call QuestSetCompleted(urnQuest, true)\n"
        "  endif\n"
        "endfunction\n"
        "function verify_pickup takes nothing returns nothing\n"
        "  call BJassAssert(IsQuestCompleted(urnQuest), \"Arthas urn pickup did not complete the quest\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set arthas = CreateUnit(Player(3), 'Hpal', 64.0, 64.0, 0.0)\n"
        "  set urnQuest = CreateQuest()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(3), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(t, function on_pickup)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('H','p','a','l')) {
            arthas = g_edicts + i;
            break;
        }
    }
    T_NOT_NULL(arthas);
    arthas->data.UnitAbilities = &abilities;
    arthas->s.model = 1;
    arthas->movetype = MOVETYPE_STEP;
    arthas->collision = 16.0f;
    arthas->health.value = arthas->health.max_value = 100.0f;
    urn = make_item_test_world_item(MAKEFOURCC('k','t','r','m'), 64, 64);
    T_ASSERT(G_PickupItem(arthas, urn));
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verify_pickup", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

/* Stock Blizzard.j creates new loot rather than moving a carried item.
 * The synthetic MPQ provides only these real BJ wrappers and their native
 * dependencies; production loads Blizzard.j from the installed game archive. */
TEST(wc3_items, blizzard_unit_and_widget_drop_item_create_world_loot) {
    edict_t *unit = NULL, *unit_drop = NULL, *widget_drop = NULL, *item_widget_drop = NULL;
    uint32_t created = 0;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local unit source = CreateUnit(Player(0), 'Hpal', 128.0, 128.0, 0.0)\n"
        "  local item first = UnitDropItem(source, 'spro')\n"
        "  local item second = WidgetDropItem(source, 'ratf')\n"
        "  local item third = WidgetDropItem(first, 'rde2')\n"
        "  call BJassAssert(first != null, \"UnitDropItem failed to create a world item\")\n"
        "  call BJassAssert(second != null, \"WidgetDropItem failed to create a world item\")\n"
        "  call BJassAssert(third != null, \"WidgetDropItem rejected an item widget\")\n"
        "  call BJassAssert(first != second and second != third, \"drops reused a handle\")\n"
        "  call BJassAssert(GetItemDropID(first) == GetUnitTypeId(source), \"unit drop ID missing\")\n"
        "  call BJassAssert(GetItemDropID(second) == 0, \"widget drop got a unit drop ID\")\n"
        "  call BJassAssert(GetItemDropID(third) == 0, \"item widget drop got a unit drop ID\")\n"
        "  call BJassAssert(GetItemType(first) == ITEM_TYPE_CHARGED, \"itemtype enum equality failed\")\n"
        "  call BJassAssert(GetItemType(first) == ConvertItemType(1), \"itemtype values need value equality\")\n"
        "  call BJassAssert(GetItemLevel(first) == 1, \"authored item level lost\")\n"
        "  call BJassAssert(bj_stockAllowedCharged[1], \"unit drop did not update stock\")\n"
        "  call BJassAssert(not bj_stockAllowedPermanent[1], \"widget drop updated stock\")\n"
        "  call BJassAssert(GetItemX(first) >= 96.0 and GetItemX(first) <= 160.0, \"unit drop X out of range\")\n"
        "  call BJassAssert(GetItemY(first) >= 96.0 and GetItemY(first) <= 160.0, \"unit drop Y out of range\")\n"
        "  call BJassAssert(GetItemX(second) >= 96.0 and GetItemX(second) <= 160.0, \"widget drop X out of range\")\n"
        "  call BJassAssert(GetItemY(second) >= 96.0 and GetItemY(second) <= 160.0, \"widget drop Y out of range\")\n"
        "  call BJassAssert(GetItemX(third) >= GetItemX(first)-32.0 and GetItemX(third) <= GetItemX(first)+32.0, \"item-widget drop X out of range\")\n"
        "  call BJassAssert(GetItemY(third) >= GetItemY(first)-32.0 and GetItemY(third) <= GetItemY(first)+32.0, \"item-widget drop Y out of range\")\n"
        "  call BJassAssert(UnitDropItem(source, -1) == null, \"unit sentinel should return null\")\n"
        "  call BJassAssert(WidgetDropItem(source, -1) == null, \"widget sentinel should return null\")\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = g_edicts + i;
        if (!ent->inuse) continue;
        if (ent->class_id == MAKEFOURCC('H','p','a','l')) unit = ent;
        if (ent->class_id == MAKEFOURCC('s','p','r','o')) unit_drop = ent;
        if (ent->class_id == MAKEFOURCC('r','a','t','f')) widget_drop = ent;
        if (ent->class_id == MAKEFOURCC('r','d','e','2')) item_widget_drop = ent;
        if (G_IsItem(ent)) created++;
    }
    T_NOT_NULL(unit);
    T_NOT_NULL(unit_drop);
    T_NOT_NULL(widget_drop);
    T_NOT_NULL(item_widget_drop);
    T_EQ(created, 3);
    if (unit_drop && widget_drop && item_widget_drop) {
        T_ASSERT(G_GetItem(unit_drop)->in_world && G_GetItem(widget_drop)->in_world && G_GetItem(item_widget_drop)->in_world);
        T_NULL(G_GetItem(unit_drop)->carrier);
        T_NULL(G_GetItem(widget_drop)->carrier);
        T_NULL(G_GetItem(item_widget_drop)->carrier);
        T_EQ(G_GetItem(unit_drop)->drop_id, MAKEFOURCC('H','p','a','l'));
        T_EQ(G_GetItem(widget_drop)->drop_id, 0);
        T_EQ(G_GetItem(item_widget_drop)->drop_id, 0);
    }
}

/* The fixture common.j omits these declarations. Use the native ABI, not a
 * script replacement; ConvertItemType(4) is ITEM_TYPE_PURCHASABLE. */
TEST(wc3_items, jass_item_pawnable_defaults_and_overrides) {
    char const items[] =
        "ID;PWXL;N;EBB;Y3;X4\n"
        "C;Y1;X1;K\"itemID\"\nC;Y1;X2;K\"file\"\nC;Y1;X3;K\"class\"\nC;Y1;X4;K\"pawnable\"\n"
        "C;Y2;X1;K\"ip01\"\nC;Y2;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y2;X3;K\"Purchasable\"\nC;Y2;X4;K\"TRUE\"\n"
        "C;Y3;X1;K\"ip02\"\nC;Y3;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y3;X3;K\"Purchasable\"\nC;Y3;X4;K\"FALSE\"\nE\n";
    setup_test_world();
    slkTestData_t *rows = parse_slk_string(items), *old = G_SetSLKRows("ItemData", rows);
    T_NOT_NULL(old);
    if (!old) { free_slk_rows(rows); return; }
    T_ASSERT(G_ItemData(FS_SLKKey("ip01"))->pawnable);
    T_ASSERT(!G_ItemData(FS_SLKKey("ip02"))->pawnable);
    T_ASSERT(run_test_jass(
        "native IsItemPawnable takes item whichItem returns boolean\n"
        "native RemoveItem takes item whichItem returns nothing\n"
        "function main takes nothing returns nothing\n"
        "  local item a = CreateItem('ip01', 64., 64.)\n"
        "  local item b = CreateItem('ip02', 96., 64.)\n"
        "  local item other = CreateItem('ip01', 128., 64.)\n"
        "  call BJassAssert(a != null and b != null and other != null, \"test item creation\")\n"
        "  call BJassAssert(GetItemType(a) == ConvertItemType(4) and GetItemType(b) == ConvertItemType(4), \"purchasable class\")\n"
        "  call BJassAssert(IsItemPawnable(a) and not IsItemPawnable(b), \"authored defaults\")\n"
        "  call SetItemPawnable(a, false)\n"
        "  call SetItemPawnable(b, true)\n"
        "  call BJassAssert(not IsItemPawnable(a) and IsItemPawnable(b), \"both override directions\")\n"
        "  call BJassAssert(IsItemPawnable(other), \"no cross-instance override\")\n"
        "  call SetItemPawnable(a, true)\n"
        "  call BJassAssert(IsItemPawnable(a), \"latest override wins\")\n"
        "  call RemoveItem(a)\n"
        "  call SetItemPawnable(a, true)\n"
        "  call SetItemPawnable(null, true)\n"
        "  call BJassAssert(not IsItemPawnable(a) and not IsItemPawnable(null), \"invalid handles\")\n"
        "endfunction\n"));
    G_SetSLKRows("ItemData", old);
    free_slk_rows(rows);
}

/* The queued pickup callback must see the actual item, including ability-less
 * powerups retained until event dispatch. No resource or map logic here. */
TEST(wc3_items, jass_item_pawnable_in_pickup_event) {
    static ItemData_t const normal = { .file = "test.mdx", .itemClass = "Purchasable", .pawnable = true };
    static ItemData_t const powerup = { .file = "test.mdx", .itemClass = "Purchasable", .powerup = true };
    setup_test_world();
    T_ASSERT(run_test_jass(
        "native IsItemPawnable takes item whichItem returns boolean\n"
        "native GetManipulatedItem takes nothing returns item\n"
        "native RemoveItem takes item whichItem returns nothing\n"
        "globals\n"
        "  integer seen = 0\n"
        "endglobals\n"
        "function readPickup takes nothing returns nothing\n"
        "  local item picked = GetManipulatedItem()\n"
        "  if GetItemType(picked) == ConvertItemType(4) then\n"
        "    if IsItemPawnable(picked) then\n"
        "      set seen = seen * 10 + 1\n"
        "    else\n"
        "      set seen = seen * 10 + 2\n"
        "    endif\n"
        "    call RemoveItem(picked)\n"
        "  endif\n"
        "endfunction\n"
        "function verifyPickup takes nothing returns nothing\n"
        "  call BJassAssert(seen == 12, \"both item flags read in pickup order\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(3), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(t, function readPickup)\n"
        "endfunction\n"));
    edict_t *hero = make_item_test_inventory_unit(64, 64);
    hero->s.player = 3;
    edict_t *a = make_item_test_world_item(FS_SLKKey("ip03"), 64, 64);
    edict_t *b = make_item_test_world_item(FS_SLKKey("ip04"), 64, 64);
    a->data.ItemData = &normal;
    b->data.ItemData = &powerup;
    T_ASSERT(G_PickupItem(hero, a));
    T_ASSERT(G_PickupItem(hero, b));
    T_EQ(G_InventoryItem(hero, 0), a);
    T_ASSERT(G_ItemState(b) && G_ItemState(b)->pending_use_removal);
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(!G_IsItem(a) && !G_IsItem(b));
    T_NULL(G_InventoryItem(hero, 0));
    jass_callbyname(level.vm, "verifyPickup", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}

TEST(wc3_items, jass_set_item_drop_id_stores_unit_rawcode) {
    edict_t *item = NULL;
    edict_t *unit;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local item i = CreateItem('spro', 64.0, 64.0)\n"
        "  call SetItemDropID(i, 'hpea')\n"
        "  call BJassAssert(GetItemDropID(i) == 'hpea', \"GetItemDropID did not read the assigned rawcode\")\n"
        "  call SetItemDropID(i, 'hfoo')\n"
        "  call BJassAssert(GetItemDropID(i) == 'hfoo', \"GetItemDropID did not observe the overwrite\")\n"
        "  call SetItemDropID(null, 'hpea')\n"
        "  call BJassAssert(GetItemDropID(null) == 0, \"GetItemDropID(null) was not zero\")\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('s','p','r','o')) {
            item = g_edicts + i;
            break;
        }
    }
    T_NOT_NULL(item);
    T_EQ(G_GetItem(item)->drop_id, MAKEFOURCC('h','f','o','o'));
    unit = make_item_test_inventory_unit(64, 64);
    T_ASSERT(G_PickupItem(unit, item));
    T_EQ(G_InventoryItem(unit, 0), item);
    T_ASSERT(G_DropItem(unit, 0));
    T_EQ(G_GetItem(item)->drop_id, MAKEFOURCC('h','f','o','o'));
}

TEST(wc3_items, jass_set_item_drop_id_round_trips_save) {
    cstring_t path = Test_TempPath("wc3-item-drop-id.bin");
    edict_t *item = NULL;
    uint32_t index;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetItemDropID(CreateItem('spro', 64.0, 64.0), 'hfoo')\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == MAKEFOURCC('s','p','r','o')) {
            item = g_edicts + i;
            break;
        }
    }
    T_NOT_NULL(item);
    T_EQ(G_GetItem(item)->drop_id, MAKEFOURCC('h','f','o','o'));
    index = item->s.number;
    T_ASSERT(WriteGame(path));
    G_AddItem(item);
    G_GetItem(item)->drop_id = 0;
    T_ASSERT(ReadGame(path));
    T_EQ(G_GetItem(&g_edicts[index])->drop_id, MAKEFOURCC('h','f','o','o'));
    remove(path);
}

TEST(wc3_items, drop_restores_same_item_to_world) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(128, 256);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 64, 0);

    T_ASSERT(G_AddItemToSlot(unit, item, 3));
    T_ASSERT(G_DropItem(unit, 3));
    T_NULL(G_InventoryItem(unit, 3));
    T_NULL(G_GetItem(item)->carrier);
    T_EQ(G_GetItem(item)->inventory_slot, -1);
    T_ASSERT(G_GetItem(item)->in_world);
    T_FEQ(item->s.origin2.x, unit->s.origin2.x, 0.001f);
    T_FEQ(item->s.origin2.y, unit->s.origin2.y, 0.001f);
    T_ASSERT(!(item->s.renderfx & RF_HIDDEN));
    T_ASSERT(!(item->svflags & SVF_NOCLIENT));
    T_NOT_NULL(item->area.prev);
}

TEST(wc3_items, touch_order_world_item_enters_inventory_and_neutral_shop_stays_selectable) {
    char number[16];
    cstring_t select[] = { "select", number, "touch" };
    reset_entities();
    setup_test_world();
    edict_t *player = &g_edicts[0];
    gameClient_t *client = player->client;
    edict_t *hero = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), ITEM_PICKUP_RANGE - 1, 0);
    edict_t *shop = make_item_test_shop(100, 0);
    client->cursor_signal = false;
    memset(&client->menu, 0, sizeof(client->menu));
    hero->s.player = client->ps.number;
    hero->svflags |= SVF_MONSTER;
    shop->svflags |= SVF_MONSTER;
    G_SelectEntity(client, hero);
    snprintf(number, sizeof(number), "%u", (unsigned)item->s.number);
    G_ClientCommand(player, 3, select);
    T_ASSERT(G_GetMainSelectedUnit(client) == hero);
    T_ASSERT(hero->goalentity == item);
    T_NULL(G_InventoryItem(hero, 0));
    T_ASSERT(hero->currentmove && hero->currentmove->think);
    hero->currentmove->think(hero);
    T_ASSERT(G_InventoryItem(hero, 0) == item);
    T_ASSERT(G_CanUseItemShop(client, shop));
    snprintf(number, sizeof(number), "%u", (unsigned)shop->s.number);
    G_ClientCommand(player, 3, select);
    T_ASSERT(G_GetMainSelectedUnit(client) == shop);
    T_ASSERT(G_InventoryItem(hero, 0) == item);
    T_NULL(hero->goalentity);
}

TEST(wc3_items, pickup_order_waits_for_simulation_tick) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), ITEM_PICKUP_RANGE - 1, 0);

    T_ASSERT(unit_issuetargetorder(unit, "smart", item));
    T_NULL(G_InventoryItem(unit, 0));
    T_ASSERT(G_GetItem(item)->in_world);

    unit->currentmove->think(unit);

    T_ASSERT(G_InventoryItem(unit, 0) == item);
    T_ASSERT(!G_GetItem(item) || !G_GetItem(item)->in_world);
    T_NULL(unit->goalentity);
}

TEST(wc3_items, mixed_selection_smart_item_orders_roc_hero_even_when_nonhero_is_first) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    UnitAbilities_t no_inventory = { .abilList = "", .heroAbilList = "AHhb" };
    edict_t *clent;
    gameClient_t *client;
    edict_t *footman;
    edict_t *hero;
    edict_t *item;
    char item_number[16];
    cstring_t command[] = { "smart", item_number };

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->fileFormat = 24;
    clent = &g_edicts[0];
    client = clent->client;
    gi.Write = item_noop_write;
    gi.unicast = item_noop_unicast;

    /* Allocate the ordinary unit first so it is also the server's primary
     * selected unit. Smart target dispatch must still reach the later hero. */
    footman = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 32, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 96, 0);
    footman->s.player = hero->s.player = client->ps.number;
    footman->svflags |= SVF_MONSTER;
    hero->svflags |= SVF_MONSTER;
    hero->data.UnitAbilities = &no_inventory;
    footman->stand = unit_stand;
    hero->stand = unit_stand;
    unit_stand(footman);
    unit_stand(hero);
    G_SelectEntity(client, footman);
    G_SelectEntity(client, hero);
    snprintf(item_number, sizeof(item_number), "%u", (unsigned)item->s.number);

    G_ClientCommand(clent, 2, command);

    T_NULL(footman->goalentity);
    T_ASSERT(hero->goalentity == item);
    T_NOT_NULL(hero->currentmove);
    T_STREQ(hero->currentmove->animation, "walk");

    gi.Write = old_write;
    gi.unicast = old_unicast;
}

TEST(wc3_items, pickup_order_moves_and_revalidates_item) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), ITEM_PICKUP_RANGE + 100, 0);

    T_ASSERT(G_OrderPickupItem(unit, item));
    unit->currentmove->think(unit);
    T_ASSERT(G_GetItem(item)->in_world);
    T_ASSERT(unit->s.origin2.x > 0);

    G_AddItem(item);
    G_GetItem(item)->in_world = false;
    unit->currentmove->think(unit);
    T_NULL(unit->goalentity);
    T_NULL(G_InventoryItem(unit, 0));
    T_STREQ(unit->currentmove->animation, "stand");
}

/* A point route can cut the corner even when the moving carrier cannot.
 * Exercise the complete order, including collision and range validation. */
TEST(wc3_items, pickup_routes_carrier_around_static_corner) {
    enum { CELLS = 64 };
    uint8_t cells[CELLS * CELLS] = {0};
    setup_test_world();
    for (int y = 32; y < 40; ++y)
        for (int x = 8; x < 32; ++x)
            cells[x + y * CELLS] = 0x02;
    CM_SetupTestPathmap(CELLS, CELLS, cells);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = {0, 0}, .max = {2048, 2048}));

    edict_t *unit = make_item_test_inventory_unit(1041, 988);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 350, 1569);
    vec2_t const target = item->s.origin2;
    unit->unitinfo.MoveSpeed = 320.0f;
    uint8_t const flags = M_UnitStaticPathingFlags(unit);
    T_ASSERT(!CM_LineIsPathableForRadiusFlags(&unit->s.origin2, &target, unit->collision, flags));
    T_ASSERT(G_OrderPickupItem(unit, item));
    for (int i = 0; i < 120 && G_GetItem(item)->in_world; ++i) {
        vec2_t const start = unit->s.origin2;
        T_ASSERT(unit->goalentity == item);
        T_ASSERT(!G_InventoryItem(unit, 0));
        T_ASSERT(unit->currentmove && unit->currentmove->think);
        level.time += FRAMETIME;
        CM_ProcessPathJobs(4096);
        unit->currentmove->think(unit);
        T_ASSERT(CM_LineIsPathableForRadiusFlags(&start, &unit->s.origin2, unit->collision, flags));
        T_ASSERT(Vector2_distance(&start, &unit->s.origin2) <= unit_movedistance(unit) + 0.001f);
        if (Vector2_distance(&start, &target) > ITEM_PICKUP_RANGE)
            T_ASSERT(G_GetItem(item)->in_world);
    }
    T_ASSERT(!G_GetItem(item)->in_world);
    T_ASSERT(Vector2_distance(&unit->s.origin2, &target) <= ITEM_PICKUP_RANGE);
    T_ASSERT(G_InventoryItem(unit, 0) == item);
    T_NULL(unit->goalentity);
}

/* A carrier must be capable of retaliating for this test to exercise
 * the interruption, not just a harmless damage notification. */
TEST(wc3_items, pickup_survives_damage_but_not_a_new_attack_order) {
    static UnitWeapons_t const weapons = { .attacksEnabled = 1 };
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *attacker = make_item_test_inventory_unit(0, 128);
    edict_t *first = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), ITEM_PICKUP_RANGE + 6, 0);
    edict_t *second = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), ITEM_PICKUP_RANGE + 200, 0);
    unit->s.player = 0;
    attacker->s.player = PLAYER_NEUTRAL_AGGRESSIVE;
    unit->svflags |= SVF_MONSTER;
    attacker->svflags |= SVF_MONSTER;
    unit->targtype = attacker->targtype = TARG_GROUND;
    unit->data.UnitWeapons = &weapons;
    unit->unit_state->attack1.type = ATK_NORMAL;
    unit->unit_state->attack1.targetsAllowed = WC3_TARGET_FLAG_GROUND;
    T_ASSERT(S_AttackCanTarget(unit, attacker));
    T_ASSERT(G_OrderPickupItem(unit, first));
    umove_t *const pickup = unit->currentmove;
    T_Damage(unit, attacker, 9);
    T_FEQ(unit->health.value, 91.0f, 0.001f);
    T_ASSERT(unit->currentmove == pickup);
    T_ASSERT(unit->goalentity == first);
    T_ASSERT(G_GetItem(first)->in_world);
    for (int i = 0; i < 8 && unit->currentmove == pickup; ++i) {
        level.time += FRAMETIME;
        pickup->think(unit);
    }
    T_ASSERT(G_InventoryItem(unit, 0) == first);

    /* Once idle, an otherwise identical hit must still provoke retaliation. */
    T_Damage(unit, attacker, 9);
    T_FEQ(unit->health.value, 82.0f, 0.001f);
    T_ASSERT(unit->goalentity == attacker);
    T_ASSERT(unit->currentmove && unit->currentmove->proc == CAbilityAttack);

    T_ASSERT(G_OrderPickupItem(unit, second));
    T_ASSERT(unit->goalentity == second);
    T_ASSERT(S_OrderAttack(unit, attacker));
    T_ASSERT(unit->goalentity == attacker);
    T_ASSERT(unit->currentmove && unit->currentmove->proc == CAbilityAttack);
    T_ASSERT(G_GetItem(second)->in_world);
}

/* Positive widget HP alone is not a unit death lifecycle. Exercise an
 * item-enabled mask and bypass the order layer with direct damage too. */
TEST(wc3_items, widget_life_does_not_enable_unit_combat) {
    static ItemData_t const powerup = { .file = "test.mdx", .powerup = true };
    setup_test_world();
    edict_t *a = make_item_test_inventory_unit(0, 0);
    edict_t *b = make_item_test_inventory_unit(64, 0);
    edict_t *item = make_item_test_world_item(FS_SLKKey("spro"), 32, 0);
    a->s.player = 0;
    b->s.player = 1;
    a->svflags |= SVF_MONSTER;
    b->svflags |= SVF_MONSTER;
    a->targtype = b->targtype = TARG_GROUND;
    a->unit_state->attack1.type = ATK_NORMAL;
    a->unit_state->attack1.targetsAllowed = WC3_TARGET_FLAG_GROUND | WC3_TARGET_FLAG_ITEM;
    item->health.max_value = item->health.value = 37.0f;
    T_ASSERT(G_IsItem(item) && !item->die);
    T_ASSERT(S_AttackCanTarget(a, b));
    T_ASSERT(S_AttackHitAllowed(a, b, b));
    T_ASSERT(!S_AttackCanTarget(a, item));
    T_ASSERT(!S_AttackHitAllowed(a, b, item));
    unsigned const before = level.events.write;
    bool const queued = T_DamageReal(item, a, 1.0f);
    bool const scripted = T_ScriptDamage(item, a, 1.0f, NULL, NULL);
    T_ASSERT(!queued && !scripted);
    T_EQ(level.events.write, before);
    T_FEQ(item->health.value, 37, 0.001f);
    T_NULL(item->combatentity);
    T_NULL(a->combatentity);
    /* A failed non-lethal probe already proves the regression. Do not drive a
     * broken baseline into its known null die callback. */
    if (queued || scripted) return;
    T_ASSERT(!T_DamageReal(item, a, 100.0f));
    T_ASSERT(!T_ScriptDamage(item, a, 100.0f, NULL, NULL));
    T_ASSERT(G_IsItem(item) && G_ItemState(item)->in_world);
    T_ASSERT(G_PickupItem(b, item));
    T_ASSERT(!T_DamageReal(item, a, 100.0f));
    T_EQ(G_InventoryItem(b, 0), item);
    T_FEQ(item->health.value, 37, 0.001f);
    edict_t *used = make_item_test_world_item(FS_SLKKey("ig02"), 32, 0);
    used->data.ItemData = &powerup;
    used->health.max_value = used->health.value = 23.0f;
    T_ASSERT(G_PickupItem(b, used));
    T_ASSERT(G_ItemState(used) && G_ItemState(used)->pending_use_removal);
    T_ASSERT(!T_ScriptDamage(used, a, 100.0f, NULL, NULL));
    T_FEQ(used->health.value, 23, 0.001f);
    T_ASSERT(G_ItemState(used) && G_ItemState(used)->pending_use_removal);
}

TEST(wc3_items, widget_life_explicit_zero_survives_save) {
    char const items[] =
        "ID;PWXL;N;EBB;Y2;X3\n"
        "C;Y1;X1;K\"itemID\"\nC;Y1;X2;K\"file\"\nC;Y1;X3;K\"HP\"\n"
        "C;Y2;X1;K\"ig01\"\nC;Y2;X2;K\"TestUI\\Models\\anim_pulse.mdx\"\nC;Y2;X3;K73\nE\n";
    cstring_t path = Test_TempPath("wc3-item-widget-zero.bin");
    setup_test_world();
    slkTestData_t *rows = parse_slk_string(items), *old = G_SetSLKRows("ItemData", rows);
    T_NOT_NULL(old);
    if (!old) { free_slk_rows(rows); return; }
    bool const ready = run_test_jass(
        "globals\n"
        "  item sample = null\n"
        "endglobals\n"
        "function verifyZero takes nothing returns nothing\n"
        "  call BJassAssert(sample != null and GetWidgetLife(sample) == 0., \"do not substitute the default HP for an explicit zero\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set sample = CreateItem('ig01', 64., 64.)\n"
        "  call BJassAssert(sample != null, \"create item\")\n"
        "  call SetWidgetLife(sample, 39.)\n"
        "  call BJassAssert(GetWidgetLife(sample) == 39., \"positive item write\")\n"
        "  call SetWidgetLife(sample, 0.)\n"
        "  call verifyZero()\n"
        "endfunction\n");
    T_ASSERT(ready);
    edict_t *item = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].inuse && g_edicts[i].class_id == FS_SLKKey("ig01")) item = &g_edicts[i];
    }
    T_ASSERT(item && G_IsItem(item) && item->data.ItemData->HP == 73);
    if (ready && item) {
        uint32_t const index = item->s.number;
        bool const written = WriteGame(path);
        T_ASSERT(written);
        if (written) {
            item->health.value = 12;
            bool const loaded = ReadGame(path);
            T_ASSERT(loaded);
            if (loaded) {
                T_ASSERT(G_IsItem(&g_edicts[index]));
                T_FEQ(g_edicts[index].health.value, 0, 0.001f);
                jass_callbyname(level.vm, "verifyZero", true);
                jass_runevents(level.vm);
                T_ASSERT(!jass_rterror_pending(level.vm));
            }
            remove(path);
        }
    }
    G_SetSLKRows("ItemData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, point_drop_waits_for_simulation_tick) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    vec2_t destination = { ITEM_DROP_RANGE - 1.0f, 0.0f };

    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_OrderDropItemAt(unit, item, &destination));
    T_ASSERT(G_InventoryItem(unit, 0) == item);
    T_ASSERT(!G_GetItem(item) || !G_GetItem(item)->in_world);

    unit->currentmove->think(unit);

    T_NULL(G_InventoryItem(unit, 0));
    T_ASSERT(G_GetItem(item)->in_world);
    T_FEQ(item->s.origin2.x, destination.x, 0.001f);
    T_FEQ(item->s.origin2.y, destination.y, 0.001f);
    T_NULL(unit->orders->item_drop);
    T_NULL(unit->goalentity);
}

TEST(wc3_items, distant_point_drop_moves_before_releasing_item) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    vec2_t destination = { ITEM_DROP_RANGE + 200.0f, 0.0f };

    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_OrderDropItemAt(unit, item, &destination));
    unit->currentmove->think(unit);

    T_ASSERT(G_InventoryItem(unit, 0) == item);
    T_ASSERT(!G_GetItem(item) || !G_GetItem(item)->in_world);
    T_ASSERT(unit->s.origin2.x > 0.0f);
    T_ASSERT(unit->orders->item_drop == item);
    T_NOT_NULL(unit->goalentity);
}

TEST(wc3_items, point_drop_revalidates_carried_item) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    vec2_t destination = { ITEM_DROP_RANGE + 200.0f, 0.0f };

    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_OrderDropItemAt(unit, item, &destination));
    G_AddItem(item);
    G_GetItem(item)->carrier = NULL;
    unit->currentmove->think(unit);

    T_NULL(unit->orders->item_drop);
    T_NULL(unit->goalentity);
    T_STREQ(unit->currentmove->animation, "stand");
}

/* Generic handoff is used both by targeted item orders and by scripted
 * UnitAddItem when the item is already carried. None of these tests needs a
 * Rexxar-specific unit or game asset. */
TEST(wc3_items, carried_item_transfer_preserves_identity_and_charges) {
    edict_t *source, *recipient, *item;
    uint32_t old_charges = 3;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    recipient = make_item_test_inventory_unit(64, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 2));
    G_SetItemCharges(item, old_charges);
    T_ASSERT(G_TransferCarriedItem(recipient, item));
    T_NULL(G_InventoryItem(source, 2));
    T_ASSERT(G_InventoryItem(recipient, 0) == item);
    T_ASSERT(G_GetItem(item)->carrier == recipient);
    T_EQ(G_GetItem(item)->inventory_slot, 0);
    T_EQ(G_ItemCharges(item), old_charges);
    T_ASSERT(!G_GetItem(item)->in_world);
    T_ASSERT(item->s.renderfx & RF_HIDDEN);
    T_ASSERT(item->svflags & SVF_NOCLIENT);
    T_ASSERT(G_TransferCarriedItem(recipient, item));
    T_ASSERT(G_InventoryItem(recipient, 0) == item);
}

TEST(wc3_items, carried_item_transfer_full_recipient_is_atomic) {
    edict_t *source, *recipient, *item;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    recipient = make_item_test_inventory_unit(64, 0);
    FOR_LOOP(i, G_InventoryCapacity(recipient)) {
        edict_t *filler = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 30 + i, 0);
        T_ASSERT(G_AddItemToSlot(recipient, filler, i));
    }
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 12, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    T_ASSERT(!G_TransferCarriedItem(recipient, item));
    T_ASSERT(G_InventoryItem(source, 0) == item);
    T_ASSERT(G_GetItem(item)->carrier == source);
    T_EQ(G_GetItem(item)->inventory_slot, 0);
}

TEST(wc3_items, targeted_give_to_inventory_unit_finishes_on_tick) {
    edict_t *source, *recipient, *item;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    recipient = make_item_test_inventory_unit(64, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 24, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    T_ASSERT(G_OrderGiveItemTarget(source, item, recipient));
    T_ASSERT(G_InventoryItem(source, 0) == item); /* Pending orders do not teleport items. */
    source->currentmove->think(source);
    T_NULL(G_InventoryItem(source, 0));
    T_ASSERT(G_InventoryItem(recipient, 0) == item);
    T_NULL(source->orders->item_drop);
    T_NULL(source->goalentity);
}

static void inventory_drag_select_entity_queues_handoff_case(bool touch) {
    void (*saved_write)(pfWriteType_t, void const *) = gi.Write;
    void (*saved_unicast)(edict_t *) = gi.unicast;
    edict_t *source, *recipient, *item, *clent;
    gameClient_t *client;
    char target_number[32];
    cstring_t drag[] = { "itemdrag", "0" };
    cstring_t select[] = { "select", target_number };

    setup_test_world();
    gi.Write = item_noop_write;
    gi.unicast = item_noop_unicast;
    clent = &g_edicts[0];
    client = clent->client;
    source = make_item_test_inventory_unit(0, 0);
    recipient = make_item_test_inventory_unit(64, 0);
    source->s.player = recipient->s.player = client->ps.number;
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 24, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    G_SelectEntity(client, source);
    G_ClientCommand(clent, 2, drag);
    T_ASSERT(client->menu.dragged_item == item);
    snprintf(target_number, sizeof(target_number), "%u", recipient->s.number);
    if (touch) G_ClientCommand(clent, 5, (cstring_t[]){ "select", target_number, "touch", "320", "120" });
    else G_ClientCommand(clent, 2, select);
    T_ASSERT(source->orders->item_drop == item);
    T_ASSERT(source->goalentity == recipient);
    T_ASSERT(G_InventoryItem(source, 0) == item);
    source->currentmove->think(source);
    T_NULL(G_InventoryItem(source, 0));
    T_ASSERT(G_InventoryItem(recipient, 0) == item);
    gi.Write = saved_write;
    gi.unicast = saved_unicast;
}

TEST(wc3_items, inventory_drag_select_entity_queues_handoff) {
    inventory_drag_select_entity_queues_handoff_case(false);
}

TEST(wc3_items, touch_order_dragged_item_goes_to_recipient) {
    inventory_drag_select_entity_queues_handoff_case(true);
}

TEST(wc3_items, targeted_give_to_stationary_container) {
    edict_t *source, *container, *item;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    container = make_item_test_inventory_unit(80, 0);
    container->movetype = MOVETYPE_NONE;
    container->aiflags |= AI_IMMOBILE;
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 24, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    T_ASSERT(G_OrderGiveItemTarget(source, item, container));
    source->currentmove->think(source);
    T_ASSERT(G_InventoryItem(container, 0) == item);
    T_NULL(G_InventoryItem(source, 0));
}

TEST(wc3_items, stationary_inventory_giver_hands_off_only_in_range) {
    edict_t *source, *recipient, *item, *far_recipient, *far_item;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    source->movetype = MOVETYPE_NONE;
    source->aiflags |= AI_IMMOBILE;
    recipient = make_item_test_inventory_unit(64, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 12, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    T_ASSERT(G_OrderGiveItemTarget(source, item, recipient));
    T_NULL(G_InventoryItem(source, 0));
    T_ASSERT(G_InventoryItem(recipient, 0) == item);
    T_NULL(source->orders->item_drop);
    T_NULL(source->goalentity);

    far_recipient = make_item_test_inventory_unit(512, 0);
    far_item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 12, 0);
    T_ASSERT(G_AddItemToSlot(source, far_item, 0));
    T_ASSERT(!G_OrderGiveItemTarget(source, far_item, far_recipient));
    T_ASSERT(G_InventoryItem(source, 0) == far_item);
    T_NULL(source->orders->item_drop);
    T_NULL(source->goalentity);
}

TEST(wc3_items, targeted_give_full_container_drops_at_target) {
    edict_t *source, *recipient, *item;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    recipient = make_item_test_inventory_unit(64, 0);
    FOR_LOOP(i, G_InventoryCapacity(recipient)) {
        edict_t *filler = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 30 + i, 0);
        T_ASSERT(G_AddItemToSlot(recipient, filler, i));
    }
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 12, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    T_ASSERT(G_OrderGiveItemTarget(source, item, recipient));
    source->currentmove->think(source);
    T_NULL(G_InventoryItem(source, 0));
    T_NULL(G_GetItem(item)->carrier);
    T_ASSERT(G_GetItem(item)->in_world);
    T_ASSERT(Vector2_distance(&item->s.origin2, &recipient->s.origin2) <= ITEM_DROP_RANGE);
}

TEST(wc3_items, targeted_give_revalidates_cancelled_or_invalid_target) {
    edict_t *source, *recipient, *item;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    recipient = make_item_test_inventory_unit(1000, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 12, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    T_ASSERT(G_OrderGiveItemTarget(source, item, recipient));
    source->currentmove->think(source);
    T_ASSERT(G_InventoryItem(source, 0) == item);
    T_NULL(G_InventoryItem(recipient, 0));
    recipient->health.value = 0.0f;
    source->currentmove->think(source);
    T_ASSERT(G_InventoryItem(source, 0) == item);
    T_NULL(source->orders->item_drop);
    T_NULL(source->goalentity);
}

TEST(wc3_items, targeted_give_rejects_enemy_and_undroppable_item) {
    edict_t *source, *recipient, *item;
    uint16_t saved_alliance;

    setup_test_world();
    source = make_item_test_inventory_unit(0, 0);
    recipient = make_item_test_inventory_unit(64, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 12, 0);
    T_ASSERT(G_AddItemToSlot(source, item, 0));
    source->s.player = 0;
    recipient->s.player = 1;
    saved_alliance = level.alliances[0][1];
    level.alliances[0][1] = 0;
    T_ASSERT(!G_OrderGiveItemTarget(source, item, recipient));
    recipient->s.player = source->s.player;
    G_GetItem(item)->droppable_set = true;
    G_GetItem(item)->droppable = false;
    T_ASSERT(!G_OrderGiveItemTarget(source, item, recipient));
    G_GetItem(item)->droppable = true;
    {
        edict_t *world_item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 48, 0);
        T_ASSERT(!G_OrderGiveItemTarget(source, item, world_item));
        T_ASSERT(!G_TransferCarriedItem(world_item, item));
    }
    T_ASSERT(G_InventoryItem(source, 0) == item);
    level.alliances[0][1] = saved_alliance;
}

TEST(wc3_items, cancel_command_clears_point_drop_target_mode) {
    gameClient_t *client;
    edict_t *clent;
    edict_t *unit;
    edict_t *item;
    cstring_t command[] = { "cancel" };

    setup_test_world();
    clent = &g_edicts[0];
    client = clent->client;
    unit = make_item_test_inventory_unit(0, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    T_ASSERT(G_PickupItem(unit, item));
    client->menu.dragged_item = item;
    client->menu.on_entity_selected = item_test_target_callback;
    client->menu.on_location_selected = item_test_location_callback;

    G_ClientCommand(clent, 1, command);

    T_NULL(client->menu.dragged_item);
    T_NULL(client->menu.on_entity_selected);
    T_NULL(client->menu.on_location_selected);
    T_ASSERT(G_InventoryItem(unit, 0) == item);
}

/* Forced RemoveUnit must retire owned inventory items rather than leaving
 * live items pointing at a recyclable carrier edict. This is different from
 * the inventory ability's drop-on-death semantics. */
TEST(wc3_items, remove_unit_cleans_six_carried_items_without_world_drops) {
    edict_t *carrier, *items[MAX_INVENTORY];

    setup_test_world();
    carrier = make_item_test_inventory_unit(0, 0);
    T_EQ(G_InventoryCapacity(carrier), MAX_INVENTORY);
    FOR_LOOP(slot, MAX_INVENTORY) {
        items[slot] = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 16 + slot, 0);
        G_SetItemCharges(items[slot], slot + 2);
        T_ASSERT(G_AddItemToSlot(carrier, items[slot], slot));
    }
    G_DeferFreeEdict(carrier);
    /* RemoveUnit leaves the unit and inventory intact until its deferred
     * teardown; StoreUnit can still capture that state beforehand. */
    T_ASSERT(carrier->inuse);
    FOR_LOOP(slot, MAX_INVENTORY) T_ASSERT(G_InventoryItem(carrier, slot) == items[slot]);
    G_RunDeferredFrees();
    T_ASSERT(!carrier->inuse);
    FOR_LOOP(slot, MAX_INVENTORY) {
        T_ASSERT(!items[slot]->inuse);
        T_NULL(G_InventoryItem(carrier, slot));
    }
}

TEST(wc3_items, remove_unit_preserves_items_already_transferred_elsewhere) {
    edict_t *carrier, *survivor, *moved, *left;

    setup_test_world();
    carrier = make_item_test_inventory_unit(0, 0);
    survivor = make_item_test_inventory_unit(96, 0);
    moved = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 16, 0);
    left = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);
    T_ASSERT(G_AddItemToSlot(carrier, moved, 0));
    T_ASSERT(G_AddItemToSlot(carrier, left, 1));
    G_SetItemCharges(moved, 5);
    T_ASSERT(G_TransferCarriedItem(survivor, moved));
    G_FreeEdict(carrier);
    T_ASSERT(!carrier->inuse);
    T_ASSERT(!left->inuse);
    T_ASSERT(moved->inuse);
    T_ASSERT(G_InventoryItem(survivor, 0) == moved);
    T_ASSERT(G_GetItem(moved)->carrier == survivor);
    T_EQ(G_ItemCharges(moved), 5);
}

TEST(wc3_items, remove_unit_cleans_script_detached_item) {
    edict_t *carrier, *item;

    setup_test_world();
    carrier = make_item_test_inventory_unit(0, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 16, 0);
    T_ASSERT(G_AddItemToSlot(carrier, item, 0));
    T_ASSERT(G_DetachItemAtScripted(carrier, 0));
    T_NULL(G_InventoryItem(carrier, 0));
    T_ASSERT(G_GetItem(item)->carrier == carrier);
    T_EQ(G_GetItem(item)->inventory_slot, -1);
    G_FreeEdict(carrier);
    T_ASSERT(!carrier->inuse);
    T_ASSERT(!item->inuse);
}

TEST(wc3_items, remove_unit_severs_pending_consumed_item_carrier_link) {
    edict_t *carrier, *consumed;

    setup_test_world();
    carrier = make_item_test_inventory_unit(0, 0);
    consumed = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 16, 0);
    G_GetItem(consumed)->in_world = false;
    G_GetItem(consumed)->pending_use_removal = true;
    G_GetItem(consumed)->pending_use_carrier = carrier;
    G_GetItem(consumed)->pending_use_carrier_spawn_time = carrier->spawn_time;
    G_FreeEdict(carrier);
    T_ASSERT(consumed->inuse); /* Its JASS event may still own the handle. */
    T_NULL(G_GetItem(consumed)->pending_use_carrier);
    T_EQ(G_GetItem(consumed)->pending_use_carrier_spawn_time, 0);
    G_FreeEdict(consumed);
}

TEST(wc3_items, removing_carried_item_clears_slot) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 32, 0);

    T_ASSERT(G_PickupItem(unit, item));
    G_RemoveItem(item);

    T_NULL(G_InventoryItem(unit, 0));
    T_ASSERT(!item->inuse);
}

TEST(wc3_items, drop_at_rejects_slot_beyond_capacity) {
    /* G_DropItemAt must use G_InventoryCapacity, not MAX_INVENTORY, so that a
     * slot index in-range for the hard array but beyond the unit's authored
     * capacity is rejected cleanly instead of silently failing on item guard. */
    setup_test_world();
    edict_t *unit = alloc_test_unit(MAKEFOURCC('H','0','0','1'), 0, 0);
    unit->s.model = 1;
    unit->s.player = PLAYER_NEUTRAL_PASSIVE;
    unit->movetype = MOVETYPE_STEP;
    unit->health.value = 100.0f;
    unit->health.max_value = 100.0f;
    unit->stand = unit_stand;
    unit_stand(unit);
    gi.LinkEntity(unit);
    T_EQ(G_InventoryCapacity(unit), 2);

    edict_t *item0 = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 64, 0);
    edict_t *item1 = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 64, 32);
    T_ASSERT(G_AddItemToSlot(unit, item0, 0));
    T_ASSERT(G_AddItemToSlot(unit, item1, 1));

    vec2_t pos = MAKE(vec2_t, 0, 0);
    T_ASSERT(!G_DropItemAt(unit, 4, &pos));
    T_ASSERT(G_InventoryItem(unit, 0) == item0);
    T_ASSERT(G_InventoryItem(unit, 1) == item1);
}


TEST(wc3_items, soul_gem_abilities_are_registered_for_targeted_item_flow) {
    ability_t const *trap = FindAbilityForCommand("AIso");
    ability_t const *trapped = FindAbilityForCommand("Asou");

    T_NOT_NULL(trap);
    T_ASSERT(trap->proc == CAbilitySoulTrap);
    T_ASSERT(trap->flags & AB_SPELL);
    T_EQ(trap->target_type, SPELL_TARGET_UNIT);
    T_NOT_NULL(trapped);
    T_ASSERT(trapped->proc == CAbilitySoulTrapped);
    T_ASSERT(trapped->flags & AB_PASSIVE);
}

TEST(wc3_items, soul_gem_targets_grom_after_death_trigger_revives_him) {
    gameClient_t *client;
    edict_t *clent, *carrier, *grom, *gem;
    char number[16];
    cstring_t select[] = { "select", number };

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    level.alliances[0][1] = level.alliances[1][0] = 0;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit grom = null\n"
        "  location destination = null\n"
        "endglobals\n"
        "function grom_died takes nothing returns boolean\n"
        "  return GetDyingUnit() == grom\n"
        "endfunction\n"
        "function revive_grom takes nothing returns nothing\n"
        "  call BJassAssert(ReviveHeroLoc(grom, destination, false), \"death trigger failed to revive Grom\")\n"
        "  call PauseUnit(grom, true)\n"
        "endfunction\n"
        "function gem_used takes nothing returns nothing\n"
        "  call TriggerSleepAction(0.10)\n"
        "  call UnitAddItemById(GetManipulatingUnit(), 'soul')\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger died = CreateTrigger()\n"
        "  local trigger used = CreateTrigger()\n"
        "  set grom = CreateUnit(Player(1), 'Hpal', 256.0, 64.0, 0.0)\n"
        "  set destination = Location(96.0, 64.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(died, Player(1), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddCondition(died, Condition(function grom_died))\n"
        "  call TriggerAddAction(died, function revive_grom)\n"
        "  call TriggerRegisterPlayerUnitEvent(used, Player(0), EVENT_PLAYER_UNIT_USE_ITEM, null)\n"
        "  call TriggerAddAction(used, function gem_used)\n"
        "endfunction\n"));

    carrier = make_item_test_inventory_unit(64, 64);
    carrier->s.player = 0;
    G_InitUnitOrders(carrier);
    carrier->svflags |= SVF_MONSTER;
    grom = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 1) {
            grom = ent;
            break;
        }
    }
    T_NOT_NULL(grom);
    if (!grom) return;
    grom->targtype = TARG_GROUND; /* The Orc08 Opgh map unit is a ground Hero. */
    T_EQ((int)grom->s.origin2.x, 256);
    G_SetHealth(grom, 0.0f);
    unit_die(grom, NULL);
    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(!M_IsDead(grom));
    T_ASSERT(!(grom->svflags & SVF_DEADMONSTER));
    T_FEQ(grom->s.origin2.x, 96.0f, 0.001f);
    T_FEQ(grom->s.origin2.y, 64.0f, 0.001f);
    T_ASSERT(G_UnitHasFlag(grom, UNIT_FLAG_PAUSED));
    T_ASSERT(G_UnitIsWorldActive(grom));
    T_ASSERT(grom->svflags & SVF_MONSTER);
    T_EQ(grom->targtype, TARG_GROUND);
    T_ASSERT(S_SpellAllowsTarget(MAKEFOURCC('A','I','s','o'), carrier, grom));

    gem = make_item_test_world_item(MAKEFOURCC('g','s','o','u'), 64, 64);
    gem->data.ItemData = G_ItemData(MAKEFOURCC('g','s','o','u'));
    G_AddItem(gem);
    G_GetItem(gem)->charges = 1;
    T_ASSERT(G_AddItemToSlot(carrier, gem, 0));
    clent = G_GetPlayerEntityByNumber(0);
    client = clent->client;
    G_SelectEntity(client, carrier);
    G_UseItem(carrier, 0);
    T_NOT_NULL(client->menu.on_entity_selected);
    snprintf(number, sizeof(number), "%u", (unsigned)grom->s.number);
    G_ClientCommand(clent, 2, select);

    T_NULL(client->menu.on_entity_selected);
    T_ASSERT(grom->aiflags & AI_SOUL_TRAPPED);
    T_ASSERT(!M_IsDead(grom));
    T_ASSERT(grom->s.renderfx & RF_HIDDEN);
    T_ASSERT(G_GetSoulTrap(carrier)->head == grom);
    T_ASSERT(G_GetSoulTrap(grom)->carrier == carrier);
    T_ASSERT(G_GetItem(gem)->pending_use_removal);
    G_RunEvents(); jass_runevents(level.vm); G_RunConsumedItemFrees();
    level.time += 100; jass_runevents(level.vm); G_RunConsumedItemFrees();
    T_ASSERT(G_InventoryItem(carrier, 0) && G_InventoryItem(carrier, 0)->class_id == MAKEFOURCC('s','o','u','l'));
}

TEST(wc3_items, soul_gem_approach_is_cancelled_if_grom_dies_before_revival_dispatch) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y4;X12\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs\"\n"
        "C;Y1;X4;K\"Cost1\"\nC;Y1;X5;K\"Cool1\"\nC;Y1;X6;K\"Rng1\"\nC;Y1;X7;K\"levels\"\nC;Y1;X8;K\"DataA1\"\n"
        "C;Y1;X9;K\"DataB1\"\nC;Y1;X10;K\"DataC1\"\nC;Y1;X11;K\"DataD1\"\nC;Y1;X12;K\"DataE1\"\n"
        "C;Y2;X1;K\"AIso\"\nC;Y2;X2;K\"AIso\"\nC;Y2;X3;K\"enemy,ground,hero\"\n"
        "C;Y2;X4;K\"0\"\nC;Y2;X5;K\"0\"\nC;Y2;X6;K\"96\"\nC;Y2;X7;K\"1\"\n"
        "C;Y3;X1;K\"AInv\"\nC;Y3;X2;K\"AInv\"\nC;Y3;X8;K\"6\"\nC;Y3;X9;K\"0\"\n"
        "C;Y3;X10;K\"1\"\nC;Y3;X11;K\"1\"\nC;Y3;X12;K\"1\"\n"
        "C;Y4;X1;K\"Asou\"\nC;Y4;X2;K\"Asou\"\nC;Y4;X7;K\"1\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *old;
    gameClient_t *client;
    edict_t *clent, *carrier, *grom, *gem, *thinker;
    uint32_t thinker_slot;
    char number[16];
    cstring_t select[] = { "select", number };

    old = G_SetSLKRows("AbilityData", rows);
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    level.alliances[0][1] = level.alliances[1][0] = 0;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit grom = null\n"
        "  location destination = null\n"
        "endglobals\n"
        "function grom_died takes nothing returns boolean\n"
        "  return GetDyingUnit() == grom\n"
        "endfunction\n"
        "function revive_grom takes nothing returns nothing\n"
        "  call BJassAssert(ReviveHeroLoc(grom, destination, false), \"death trigger failed to revive Grom\")\n"
        "  call PauseUnit(grom, true)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger died = CreateTrigger()\n"
        "  set grom = CreateUnit(Player(1), 'Hpal', 1400.0, 64.0, 0.0)\n"
        "  set destination = Location(1400.0, 64.0)\n"
        "  call TriggerRegisterPlayerUnitEvent(died, Player(1), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddCondition(died, Condition(function grom_died))\n"
        "  call TriggerAddAction(died, function revive_grom)\n"
        "endfunction\n"));

    carrier = make_item_test_inventory_unit(64, 64);
    carrier->s.player = 0;
    G_InitUnitOrders(carrier);
    carrier->svflags |= SVF_MONSTER;
    grom = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 1) {
            grom = ent;
            break;
        }
    }
    T_NOT_NULL(grom);
    if (!grom) { G_SetSLKRows("AbilityData", old); free_slk_rows(rows); return; }
    grom->targtype = TARG_GROUND;
    gem = make_item_test_world_item(MAKEFOURCC('g','s','o','u'), 64, 64);
    gem->data.ItemData = G_ItemData(MAKEFOURCC('g','s','o','u'));
    G_AddItem(gem);
    G_GetItem(gem)->charges = 1;
    T_ASSERT(G_AddItemToSlot(carrier, gem, 0));

    clent = G_GetPlayerEntityByNumber(0);
    client = clent->client;
    G_SelectEntity(client, carrier);
    G_UseItem(carrier, 0);
    T_NOT_NULL(client->menu.on_entity_selected);
    snprintf(number, sizeof(number), "%u", (unsigned)grom->s.number);
    thinker_slot = globals.num_edicts;
    G_ClientCommand(clent, 2, select);
    thinker = &globals.edicts[thinker_slot];
    T_ASSERT(thinker->inuse && thinker->think == S_SpellTargetApproachThink);
    T_ASSERT(carrier->goalentity == grom);
    T_FEQ(S_SpellRange(MAKEFOURCC('A','I','s','o'), 1), 96.0f, 0.001f);
    T_ASSERT(Vector2_distance(&carrier->s.origin2, &grom->s.origin2) > S_SpellRange(MAKEFOURCC('A','I','s','o'), 1));

    G_SetHealth(grom, 0.0f);
    unit_die(grom, NULL);
    T_ASSERT(M_IsDead(grom));
    /* Model a frame where the approach check runs before the queued death-trigger revival. */
    thinker->think(thinker);
    T_ASSERT(!thinker->inuse);
    T_ASSERT(!(grom->aiflags & AI_SOUL_TRAPPED));
    T_ASSERT(G_InventoryItem(carrier, 0) == gem);
    T_ASSERT(!G_GetItem(gem) || !G_GetItem(gem)->pending_use_removal);

    G_RunEvents();
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(!M_IsDead(grom));
    T_ASSERT(G_UnitHasFlag(grom, UNIT_FLAG_PAUSED));
    T_ASSERT(G_UnitIsWorldActive(grom));
    T_ASSERT(!(grom->aiflags & AI_SOUL_TRAPPED));
    T_ASSERT(S_SpellAllowsTarget(MAKEFOURCC('A','I','s','o'), carrier, grom));
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_items, soul_gem_target_capture_keeps_live_hero_until_carrier_death) {
    gameClient_t *client;
    edict_t *clent, *carrier, *target, *target2, *gem, *gem2, *filled, *filled2, *existing_soul;
    uint32_t soul_count;
    char number[16];
    cstring_t select[] = { "select", number };

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    level.alliances[0][1] = level.alliances[1][0] = 0;
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer targetDeaths = 0\n"
        "endglobals\n"
        "function soul_gem_used takes nothing returns nothing\n"
        "  local item filled = null\n"
        "  call TriggerSleepAction(0.10)\n"
        "  set filled = UnitAddItemById(GetManipulatingUnit(), 'soul')\n"
        "  call SetItemDroppable(filled, false)\n"
        "endfunction\n"
        "function target_died takes nothing returns nothing\n"
        "  set targetDeaths = targetDeaths + 1\n"
        "endfunction\n"
        "function verify_no_target_death takes nothing returns nothing\n"
        "  call BJassAssert(targetDeaths == 0, \"Soul Trap fired a unit death event\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger used = CreateTrigger()\n"
        "  local trigger died = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(used, Player(0), EVENT_PLAYER_UNIT_USE_ITEM, null)\n"
        "  call TriggerAddAction(used, function soul_gem_used)\n"
        "  call TriggerRegisterPlayerUnitEvent(died, Player(1), EVENT_PLAYER_UNIT_DEATH, null)\n"
        "  call TriggerAddAction(died, function target_died)\n"
        "endfunction\n"));
    G_FowInit(); G_FowConnectPlayer(0); G_FowConnectPlayer(1); G_FowConnectPlayer(2);
    carrier = make_item_test_inventory_unit(64, 64);
    carrier->s.player = 0;
    G_InitUnitOrders(carrier);
    carrier->svflags |= SVF_MONSTER;
    existing_soul = make_item_test_world_item(MAKEFOURCC('s','o','u','l'), 64, 64);
    existing_soul->data.ItemData = G_ItemData(MAKEFOURCC('s','o','u','l'));
    T_ASSERT(G_AddItemToSlot(carrier, existing_soul, 0));
    target = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 96, 64);
    target->s.player = 1;
    target->svflags |= SVF_MONSTER;
    target->s.model = 1;
    target->targtype = TARG_GROUND;
    target->movetype = MOVETYPE_STEP;
    target->stand = unit_stand;
    unit_stand(target);
    gi.LinkEntity(target);
    gem = make_item_test_world_item(MAKEFOURCC('g','s','o','u'), 64, 64);
    gem->data.ItemData = G_ItemData(MAKEFOURCC('g','s','o','u'));
    G_AddItem(gem);
    G_GetItem(gem)->charges = 1;
    T_ASSERT(G_AddItemToSlot(carrier, gem, 1));

    clent = G_GetPlayerEntityByNumber(0);
    client = clent->client;
    G_SelectEntity(client, carrier);
    G_UseItem(carrier, 1);
    T_NOT_NULL(client->menu.on_entity_selected);
    snprintf(number, sizeof(number), "%u", (unsigned)target->s.number);
    G_ClientCommand(clent, 2, select);

    T_NULL(client->menu.on_entity_selected);
    T_NULL(client->menu.ability_item);
    T_EQ(client->menu.ability_item_spawn_time, 0);
    T_ASSERT(!M_IsDead(target));
    T_ASSERT(target->s.renderfx & RF_HIDDEN);
    T_ASSERT(G_InventoryItem(carrier, 0) == existing_soul);
    T_ASSERT(G_GetItem(gem)->pending_use_removal);
    G_FowUpdate();
    T_ASSERT(G_FowPlayerCanSeeEntity(1, carrier));
    T_ASSERT(!G_FowPlayerCanSeeEntity(2, carrier));
    T_EQ(level.fow.players[1].visible[G_FowWorldToCellY(carrier->s.origin2.y) * level.fow.width +
                                      G_FowWorldToCellX(carrier->s.origin2.x)], 0);
    G_RunEvents(); jass_runevents(level.vm); G_RunConsumedItemFrees();
    T_ASSERT(gem->inuse && G_GetItem(gem)->pending_use_removal);
    T_ASSERT(G_InventoryItem(carrier, 0) == existing_soul);
    level.time += 100; jass_runevents(level.vm); G_RunConsumedItemFrees();
    jass_callbyname(level.vm, "verify_no_target_death", true); jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    filled = G_InventoryItem(carrier, 1);
    T_ASSERT(filled && filled->class_id == MAKEFOURCC('s','o','u','l'));
    soul_count = 0;
    FOR_LOOP(i, G_InventoryCapacity(carrier))
        if (G_InventoryItem(carrier, i) && G_InventoryItem(carrier, i)->class_id == MAKEFOURCC('s','o','u','l')) soul_count++;
    T_EQ(soul_count, 2);
    T_ASSERT(!G_ItemDroppable(filled));
    T_NULL(G_GetItem(existing_soul)->soul_target);
    T_ASSERT(G_GetSoulTrap(target)->item != existing_soul);
    T_ASSERT(G_GetSoulTrap(target)->item == filled);
    T_ASSERT(G_GetItem(filled)->soul_target == target);
    T_EQ(carrier->vision->forced[1], 1);
    T_ASSERT(!G_DropItemAtScripted(carrier, 1, &carrier->s.origin2));
    target->s.player = 2; /* Forced visibility remains paired with capture-time owner. */

    target2 = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 128, 64);
    target2->s.player = 1; target2->svflags |= SVF_MONSTER; target2->s.model = 1;
    target2->targtype = TARG_GROUND; target2->movetype = MOVETYPE_STEP;
    target2->stand = unit_stand; unit_stand(target2); gi.LinkEntity(target2);
    gem2 = make_item_test_world_item(MAKEFOURCC('g','s','o','u'), 64, 64);
    gem2->data.ItemData = G_ItemData(MAKEFOURCC('g','s','o','u'));
    G_AddItem(gem2);
    G_GetItem(gem2)->charges = 1;
    T_ASSERT(G_AddItemToSlot(carrier, gem2, 2));
    G_UseItem(carrier, 2);
    T_NOT_NULL(client->menu.on_entity_selected);
    snprintf(number, sizeof(number), "%u", (unsigned)target2->s.number);
    G_ClientCommand(clent, 2, select);
    T_NULL(client->menu.on_entity_selected);
    T_ASSERT(target2->aiflags & AI_SOUL_TRAPPED);
    G_RunEvents(); jass_runevents(level.vm); G_RunConsumedItemFrees();
    T_ASSERT(gem2->inuse && G_GetItem(gem2)->pending_use_removal);
    T_NULL(G_InventoryItem(carrier, 2));
    level.time += 100; jass_runevents(level.vm); G_RunConsumedItemFrees();
    jass_callbyname(level.vm, "verify_no_target_death", true); jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    filled2 = G_InventoryItem(carrier, 2);
    T_ASSERT(filled2 && filled2->class_id == MAKEFOURCC('s','o','u','l'));
    soul_count = 0;
    FOR_LOOP(i, G_InventoryCapacity(carrier))
        if (G_InventoryItem(carrier, i) && G_InventoryItem(carrier, i)->class_id == MAKEFOURCC('s','o','u','l')) soul_count++;
    T_EQ(soul_count, 3);
    T_ASSERT(filled2 != filled);
    T_ASSERT(G_GetSoulTrap(target2)->item == filled2);
    T_ASSERT(G_GetItem(filled2)->soul_target == target2);
    T_EQ(carrier->vision->forced[1], 2);

    carrier->s.origin2 = MAKE(vec2_t, 192, 224);
    carrier->s.origin.x = 192;
    carrier->s.origin.y = 224;
    T_ASSERT(G_FowPlayerCanSeeEntity(1, carrier));
    G_SetHealth(carrier, 0.0f);
    unit_die(carrier, NULL);
    T_NULL(G_GetSoulTrap(carrier));
    T_NULL(G_GetSoulTrap(target));
    T_NULL(G_GetSoulTrap(target2));
    T_ASSERT(!M_IsDead(target));
    T_ASSERT(!(target->s.renderfx & RF_HIDDEN));
    T_FEQ(target->s.origin2.x, 192.0f, 0.001f);
    T_FEQ(target->s.origin2.y, 224.0f, 0.001f);
    T_ASSERT(!M_IsDead(target2));
    T_ASSERT(!(target2->s.renderfx & RF_HIDDEN));
    T_FEQ(target2->s.origin2.x, 192.0f, 0.001f);
    T_FEQ(target2->s.origin2.y, 224.0f, 0.001f);
    T_ASSERT(!filled->inuse);
    T_ASSERT(!filled2->inuse);
    T_EQ(carrier->vision->forced[1], 0);
    T_EQ(carrier->vision->forced[2], 0);
    T_ASSERT(!G_UnitIsForcedVisibleToPlayer(carrier, 1));
    G_FowShutdown();
}

TEST(wc3_items, soul_gem_rejects_nonhero_from_authored_target_mask) {
    gameClient_t *client;
    edict_t *clent, *carrier, *target, *gem;
    char number[16];
    cstring_t select[] = { "select", number };

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    level.alliances[0][1] = level.alliances[1][0] = 0;
    carrier = make_item_test_inventory_unit(64, 64);
    carrier->s.player = 0;
    G_InitUnitOrders(carrier);
    carrier->svflags |= SVF_MONSTER;
    target = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 96, 64);
    target->s.player = 1;
    target->svflags |= SVF_MONSTER;
    target->s.model = 1;
    target->targtype = TARG_GROUND;
    gem = make_item_test_world_item(MAKEFOURCC('g','s','o','u'), 64, 64);
    gem->data.ItemData = G_ItemData(MAKEFOURCC('g','s','o','u'));
    G_AddItem(gem);
    G_GetItem(gem)->charges = 1;
    T_ASSERT(G_AddItemToSlot(carrier, gem, 0));

    clent = G_GetPlayerEntityByNumber(0);
    client = clent->client;
    G_SelectEntity(client, carrier);
    G_UseItem(carrier, 0);
    T_NOT_NULL(client->menu.on_entity_selected);
    snprintf(number, sizeof(number), "%u", (unsigned)target->s.number);
    G_ClientCommand(clent, 2, select);
    T_NOT_NULL(client->menu.on_entity_selected);
    T_ASSERT(G_InventoryItem(carrier, 0) == gem);
    T_EQ(G_GetItem(gem)->charges, 1);
    T_NULL(G_GetSoulTrap(target));
    T_ASSERT(!(target->s.renderfx & RF_HIDDEN));
}

/* Authored possession without a capture must not allocate relationship state. */
TEST(wc3_items, unused_soul_trap_state_stays_absent) {
    setup_test_world();
    edict_t *unit = make_item_test_inventory_unit(64, 64);
    T_NULL(G_GetSoulTrap(unit));
    T_ASSERT(G_ActorAddSkill(unit, MAKEFOURCC('A','s','o','u')));
    S_UnitAbilityEvent(unit, A_DISABLE);
    T_NULL(G_GetSoulTrap(unit));
    G_FreeEdict(unit);
    T_NULL(G_GetSoulTrap(unit));
}

TEST(wc3_items, soul_trap_remove_target_cleans_bound_item) {
    edict_t *carrier, *target, *filled;
    uint32_t const asou = MAKEFOURCC('A','s','o','u');

    setup_test_world();
    carrier = make_item_test_inventory_unit(64, 64);
    target = make_item_test_inventory_unit(96, 64);
    carrier->s.player = 0;
    target->s.player = 1;
    T_ASSERT(G_ActorAddSkill(carrier, asou));
    T_ASSERT(G_ActorAddSkill(target, asou));
    G_AddSoulTrap(carrier);
    G_AddSoulTrap(target);
    G_GetSoulTrap(carrier)->possession_added = true;
    filled = make_item_test_world_item(MAKEFOURCC('s','o','u','l'), 64, 64);
    filled->data.ItemData = G_ItemData(MAKEFOURCC('s','o','u','l'));
    T_ASSERT(G_AddItemToSlot(carrier, filled, 0));

    G_GetSoulTrap(carrier)->head = target;
    G_GetSoulTrap(carrier)->head_spawn_time = target->spawn_time;
    G_GetSoulTrap(target)->carrier = carrier;
    G_GetSoulTrap(target)->carrier_spawn_time = carrier->spawn_time;
    G_GetSoulTrap(target)->viewer = target->s.player;
    G_AddUnitForcedVisibility(carrier, target->s.player);
    G_GetSoulTrap(target)->item = filled;
    G_GetSoulTrap(target)->item_spawn_time = filled->spawn_time;
    target->aiflags |= AI_SOUL_TRAPPED;
    target->s.renderfx |= RF_HIDDEN;
    target->svflags |= SVF_NOCLIENT;
    target->s.flags |= EF_NOT_SELECTABLE;
    G_AddItem(filled);
    G_GetItem(filled)->soul_target = target;
    G_GetItem(filled)->soul_target_spawn_time = target->spawn_time;

    T_ASSERT(G_UnitIsForcedVisibleToPlayer(carrier, 1));
    G_FreeEdict(target);

    T_ASSERT(!target->inuse);
    T_NULL(G_GetSoulTrap(carrier));
    T_ASSERT(!G_ActorHasSkill(carrier, "Asou"));
    T_NULL(G_InventoryItem(carrier, 0));
    T_ASSERT(!filled->inuse);
    T_ASSERT(!G_UnitIsForcedVisibleToPlayer(carrier, 1));
}

TEST(wc3_items, soul_gem_pending_approach_round_trips_save) {
    const char slk[] =
        "ID;PWXL;N;EBB;Y4;X12\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"targs\"\n"
        "C;Y1;X4;K\"Cost1\"\nC;Y1;X5;K\"Cool1\"\nC;Y1;X6;K\"Rng1\"\nC;Y1;X7;K\"levels\"\nC;Y1;X8;K\"DataA1\"\n"
        "C;Y1;X9;K\"DataB1\"\nC;Y1;X10;K\"DataC1\"\nC;Y1;X11;K\"DataD1\"\nC;Y1;X12;K\"DataE1\"\n"
        "C;Y2;X1;K\"AIso\"\nC;Y2;X2;K\"AIso\"\nC;Y2;X3;K\"enemy,ground,hero\"\n"
        "C;Y2;X4;K\"0\"\nC;Y2;X5;K\"0\"\nC;Y2;X6;K\"96\"\nC;Y2;X7;K\"1\"\n"
        "C;Y3;X1;K\"AInv\"\nC;Y3;X2;K\"AInv\"\nC;Y3;X8;K\"6\"\nC;Y3;X9;K\"0\"\n"
        "C;Y3;X10;K\"1\"\nC;Y3;X11;K\"1\"\nC;Y3;X12;K\"1\"\n"
        "C;Y4;X1;K\"Asou\"\nC;Y4;X2;K\"Asou\"\nC;Y4;X7;K\"1\"\nE\n";
    cstring_t const path = Test_TempPath("wc3-soul-gem-approach-save.bin");
    slkTestData_t *rows = parse_slk_string(slk), *old = G_SetSLKRows("AbilityData", rows);
    gameClient_t *client;
    edict_t *clent, *carrier, *target, *gem, *thinker;
    uint32_t thinker_slot;
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    char number[16];
    cstring_t select[] = { "select", number };

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    memset(level.alliances, 0, sizeof(level.alliances));
    G_FowInit(); G_FowConnectPlayer(0); G_FowConnectPlayer(1);
    carrier = make_item_test_inventory_unit(64, 64);
    carrier->s.player = 0; carrier->svflags |= SVF_MONSTER;
    target = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 512, 64);
    target->s.player = 1; target->svflags |= SVF_MONSTER; target->s.model = 1;
    target->targtype = TARG_GROUND; target->movetype = MOVETYPE_STEP;
    target->stand = unit_stand; unit_stand(target); gi.LinkEntity(target);
    gem = make_item_test_world_item(MAKEFOURCC('g','s','o','u'), 64, 64);
    gem->data.ItemData = G_ItemData(MAKEFOURCC('g','s','o','u'));
    G_AddItem(gem);
    G_GetItem(gem)->charges = 1;
    T_ASSERT(G_AddItemToSlot(carrier, gem, 0));

    clent = G_GetPlayerEntityByNumber(0); client = clent->client;
    gi.Write = item_noop_write; gi.unicast = item_noop_unicast;
    G_SelectEntity(client, carrier); G_UseItem(carrier, 0);
    T_ASSERT(G_IsEntitySelected(client, carrier));
    T_ASSERT(G_InventoryCanUseItems(carrier));
    T_STREQ(G_ItemAbilityList(gem), "AIso");
    T_FEQ(S_SpellRange(MAKEFOURCC('A','I','s','o'), 1), 96.0f, 0.001f);
    T_NOT_NULL(client->menu.on_entity_selected);
    if (!client->menu.on_entity_selected) goto cleanup_soul_approach_save;
    snprintf(number, sizeof(number), "%u", (unsigned)target->s.number);
    thinker_slot = globals.num_edicts;
    G_ClientCommand(clent, 2, select);
    thinker = &globals.edicts[thinker_slot];
    T_ASSERT(thinker->inuse && thinker->think);
    T_ASSERT(G_GetChannel(thinker)->source_item == gem);
    T_EQ(G_GetChannel(thinker)->owner_spawn_time, carrier->spawn_time);
    T_EQ(G_GetChannel(thinker)->target_spawn_time, target->spawn_time);

    bool const saved = WriteGame(path);
    T_ASSERT(saved);
    if (saved) {
        /* g_save.c checks the append-only v47 roster identity directly; this
         * round trip verifies the pending thinker pointer and its payload. */
        thinker->think = NULL; G_GetChannel(thinker)->source_item = NULL;
        T_ASSERT(ReadGame(path));
        thinker = &globals.edicts[thinker_slot];
        T_NOT_NULL(thinker->think);
        T_EQ(thinker->think, S_SpellTargetApproachThink);
        T_ASSERT(G_GetChannel(thinker)->source_item == gem);
        T_EQ(G_GetChannel(thinker)->owner_spawn_time, carrier->spawn_time);
        T_EQ(G_GetChannel(thinker)->target_spawn_time, target->spawn_time);
        carrier->s.origin2.x = carrier->s.origin.x = 480.0f;
        if (thinker->think) thinker->think(thinker);
        T_ASSERT(!thinker->inuse);
        T_ASSERT(target->aiflags & AI_SOUL_TRAPPED);
    }

cleanup_soul_approach_save:
    gi.Write = old_write; gi.unicast = old_unicast;
    remove(path);
    G_FowShutdown();
    G_SetSLKRows("AbilityData", old); free_slk_rows(rows);
}

TEST(wc3_items, set_item_droppable_blocks_manual_drop_but_not_scripted_move) {
    edict_t *carrier = NULL;
    edict_t *item = NULL;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit carrier = null\n"
        "  item gem = null\n"
        "endglobals\n"
        "function scripted_drop takes nothing returns nothing\n"
        "  call UnitDropItemPoint(carrier, gem, 128.0, 64.0)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set carrier = CreateUnit(Player(0), 'Hpal', 64.0, 64.0, 0.0)\n"
        "  set gem = CreateItem('spro', 64.0, 64.0)\n"
        "  call UnitAddItem(carrier, gem)\n"
        "  call SetItemDroppable(gem, false)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = g_edicts + i;
        if (!ent->inuse) continue;
        if (!carrier && ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 0) carrier = ent;
        if (!item && G_IsItem(ent) && ent->class_id == MAKEFOURCC('s','p','r','o')) item = ent;
    }
    T_NOT_NULL(carrier);
    T_NOT_NULL(item);
    T_ASSERT(G_GetItem(item)->carrier == carrier);
    T_ASSERT(!G_ItemDroppable(item));
    T_ASSERT(!G_DropItem(carrier, (uint32_t)G_GetItem(item)->inventory_slot));
    T_ASSERT(G_GetItem(item)->carrier == carrier);

    jass_callbyname(level.vm, "scripted_drop", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_NULL(G_GetItem(item)->carrier);
    T_ASSERT(G_GetItem(item)->in_world);
}

TEST(wc3_items, orc08_scripted_soul_slot_swap_keeps_item_bound_to_carrier) {
    edict_t *carrier = NULL, *other = NULL, *target = NULL, *soul = NULL;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  unit carrier = null\n"
        "  unit other = null\n"
        "  item soul = null\n"
        "  item emptyGem = null\n"
        "endglobals\n"
        "function swap_soul_slot takes nothing returns nothing\n"
        "  call UnitRemoveItem(carrier, soul)\n"
        "  call BJassAssert(not UnitHasItem(carrier, soul), \"UnitRemoveItem left filled Soul in its slot\")\n"
        "  set emptyGem = CreateItem('gsou', 64.0, 64.0)\n"
        "  call BJassAssert(UnitAddItem(carrier, emptyGem), \"empty gem did not occupy freed slot\")\n"
        "  call BJassAssert(not UnitAddItem(other, soul), \"filled Soul transferred to another carrier\")\n"
        "  call BJassAssert(UnitAddItem(carrier, soul), \"filled Soul did not return to its carrier\")\n"
        "  call BJassAssert(not IsItemVisible(soul), \"filled Soul became a world item during slot swap\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set carrier = CreateUnit(Player(0), 'Hpal', 64.0, 64.0, 0.0)\n"
        "  set other = CreateUnit(Player(0), 'Hpal', 96.0, 64.0, 0.0)\n"
        "  set soul = CreateItem('soul', 64.0, 64.0)\n"
        "  call UnitAddItem(carrier, soul)\n"
        "  call SetItemDroppable(soul, false)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = globals.edicts + i;
        if (!ent->inuse) continue;
        if (ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 0) {
            if (!carrier) carrier = ent;
            else if (!other) other = ent;
        } else if (ent->class_id == MAKEFOURCC('s','o','u','l')) soul = ent;
        else if (ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 1) target = ent;
    }
    /* Bind this test item to a live trapped target as capture does. */
    if (!target) target = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 512.0f, 64.0f);
    T_NOT_NULL(carrier); T_NOT_NULL(other); T_NOT_NULL(soul); T_NOT_NULL(target);
    if (!carrier || !other || !soul || !target) return;
    target->s.player = 1;
    target->aiflags |= AI_SOUL_TRAPPED;
    G_AddSoulTrap(carrier);
    G_AddSoulTrap(target);
    G_GetSoulTrap(target)->carrier = carrier;
    G_GetSoulTrap(target)->carrier_spawn_time = carrier->spawn_time;
    G_GetSoulTrap(carrier)->head = target;
    G_GetSoulTrap(carrier)->head_spawn_time = target->spawn_time;
    G_GetSoulTrap(target)->item = soul;
    G_GetSoulTrap(target)->item_spawn_time = soul->spawn_time;
    G_AddItem(soul);
    G_GetItem(soul)->soul_target = target;
    G_GetItem(soul)->soul_target_spawn_time = target->spawn_time;
    T_ASSERT(G_ActorAddSkill(carrier, MAKEFOURCC('A','s','o','u')));

    jass_callbyname(level.vm, "swap_soul_slot", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(soul->inuse);
    T_ASSERT(G_GetItem(soul)->carrier == carrier);
    T_EQ(G_GetItem(soul)->inventory_slot, 1);
    T_ASSERT(G_InventoryItem(carrier, 1) == soul);
    T_ASSERT(!G_GetItem(soul) || !G_GetItem(soul)->in_world);
}

TEST(wc3_items, missing_item_data_does_not_make_item_droppable) {
    edict_t *item;

    setup_test_world();
    item = alloc_test_unit(MAKEFOURCC('z','z','z','z'), 32.0f, 32.0f);
    item->targtype = TARG_ITEM;
    G_AddItem(item);
    G_GetItem(item)->in_world = true;
    G_GetItem(item)->inventory_slot = -1;
    item->data.ItemData = NULL;
    T_EQ(G_ItemData(item->class_id)->id, 0);
    T_ASSERT(!G_ItemDroppable(item));
}

/* Two same-type automatic pickups arrive for one hero before the same script
 * pass. The first pickup action removes its item; the second leaves it live.
 * Conditions still run at dispatch. Only the live source may start USE actions. */
TEST(wc3_items, powerup_pickup_removal_prunes_only_its_pending_auto_uses) {
    static ItemData_t const rune = {
        .abilList = "AIgo", .level = 1, .powerup = true, .usable = true, .perishable = true, .uses = 1
    };
    setup_test_world();
    bool const ready = run_test_jass(
        "native GetManipulatedItem takes nothing returns item\n"
        "native RemoveItem takes item whichItem returns nothing\n"
        "native SetUnitUserData takes unit whichUnit, integer data returns nothing\n"
        "globals\n"
        "  unit carrier\n"
        "  integer checked = 0\n"
        "  integer trace = 0\n"
        "endglobals\n"
        "function checkUse takes nothing returns boolean\n"
        "  set checked = checked + 1\n"
        "  call SetUnitUserData(carrier, checked)\n"
        "  return GetItemLevel(GetManipulatedItem()) == 1\n"
        "endfunction\n"
        "function recordStep takes integer n returns nothing\n"
        "  set trace = trace * 10 + n\n"
        "  call SetUnitUserData(carrier, trace)\n"
        "endfunction\n"
        "function onPickup takes nothing returns nothing\n"
        "  local item it = GetManipulatedItem()\n"
        "  call recordStep(GetItemUserData(it))\n"
        "  if GetItemUserData(it) == 1 then\n"
        "    call RemoveItem(it)\n"
        "  endif\n"
        "endfunction\n"
        "function onPlayerUse takes nothing returns nothing\n"
        "  if GetItemUserData(GetManipulatedItem()) == 2 then\n"
        "    call recordStep(3)\n"
        "  else\n"
        "    call recordStep(8)\n"
        "  endif\n"
        "endfunction\n"
        "function onUnitUse takes nothing returns nothing\n"
        "  if GetItemUserData(GetManipulatedItem()) == 2 then\n"
        "    call recordStep(4)\n"
        "  else\n"
        "    call recordStep(9)\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger pickup = CreateTrigger()\n"
        "  local trigger playerUse = CreateTrigger()\n"
        "  local trigger unitUse = CreateTrigger()\n"
        "  set carrier = CreateUnit(Player(0), 'Hpal', 64., 64., 0.)\n"
        "  call TriggerRegisterPlayerUnitEvent(pickup, Player(0), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(pickup, function onPickup)\n"
        "  call TriggerRegisterPlayerUnitEvent(playerUse, Player(0), EVENT_PLAYER_UNIT_USE_ITEM, null)\n"
        "  call TriggerAddCondition(playerUse, Condition(function checkUse))\n"
        "  call TriggerAddAction(playerUse, function onPlayerUse)\n"
        "  call TriggerRegisterUnitEvent(unitUse, carrier, ConvertUnitEvent(87))\n"
        "  call TriggerAddCondition(unitUse, Condition(function checkUse))\n"
        "  call TriggerAddAction(unitUse, function onUnitUse)\n"
        "endfunction\n");
    T_ASSERT(ready);
    if (!ready) return;
    edict_t *hero = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = &g_edicts[i];
        if (ent->inuse && ent->class_id == FS_SLKKey("Hpal") && ent->s.player == 0) { hero = ent; break; }
    }
    T_NOT_NULL(hero);
    if (!hero) return;
    edict_t *first = make_item_test_world_item(FS_SLKKey("pgol"), 64, 64);
    edict_t *second = make_item_test_world_item(FS_SLKKey("pgol"), 72, 64);
    first->data.ItemData = second->data.ItemData = &rune;
    G_GetItem(first)->user_data = 1;
    G_GetItem(second)->user_data = 2;
    T_ASSERT(G_PickupItem(hero, first));
    T_ASSERT(G_PickupItem(hero, second));
    T_ASSERT(G_GetItem(first)->pending_use_removal && G_GetItem(second)->pending_use_removal);
    G_RunEvents();
    T_EQ(hero->user_data, 4); /* Both conditions saw both items before actions. */
    T_ASSERT(G_IsItem(first) && G_IsItem(second));
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_ASSERT(!G_IsItem(first) && G_IsItem(second));
    /* 1,2: pickups; 3,4: live player/unit uses. 8/9 report stale dispatch. */
    T_EQ(hero->user_data, 1234);
    G_RunConsumedItemFrees();
    T_ASSERT(!G_IsItem(first) && !G_IsItem(second));
}

TEST(wc3_items, consumed_perishable_keeps_manipulated_item_through_sleep) {
    static ItemData_t soul_data = { .perishable = true, .droppable = true, .file = "test.mdx" };
    edict_t *carrier = NULL;
    edict_t *item;

    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  quest soulQuest = null\n"
        "endglobals\n"
        "function soul_gem_condition takes nothing returns boolean\n"
        "  return GetItemTypeId(GetManipulatedItem()) == 'gsou'\n"
        "endfunction\n"
        "function soul_gem_action takes nothing returns nothing\n"
        "  call TriggerSleepAction(0.0)\n"
        "  call BJassAssert(GetItemTypeId(GetManipulatedItem()) == 'gsou', \"manipulated item lost across sleep\")\n"
        "  call QuestSetCompleted(soulQuest, true)\n"
        "endfunction\n"
        "function verify_soul_gem takes nothing returns nothing\n"
        "  call BJassAssert(IsQuestCompleted(soulQuest), \"Soul Gem use event did not complete\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local unit u = CreateUnit(Player(0), 'Hpal', 64.0, 64.0, 0.0)\n"
        "  set soulQuest = CreateQuest()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_USE_ITEM, null)\n"
        "  call TriggerAddCondition(t, Condition(function soul_gem_condition))\n"
        "  call TriggerAddAction(t, function soul_gem_action)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = g_edicts + i;
        if (ent->inuse && ent->class_id == MAKEFOURCC('H','p','a','l') && ent->s.player == 0) {
            carrier = ent;
            break;
        }
    }
    T_NOT_NULL(carrier);
    item = make_item_test_world_item(MAKEFOURCC('g','s','o','u'), 64, 64);
    item->data.ItemData = &soul_data;
    G_AddItem(item);
    G_GetItem(item)->charges = 1;
    T_ASSERT(G_AddItemToSlot(carrier, item, 0));

    G_CompleteItemUse(carrier, item);
    T_NULL(G_InventoryItem(carrier, 0));
    T_ASSERT(item->inuse);
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    T_ASSERT(!G_GetItem(item) || G_GetItem(item)->charges == 0);

    G_RunEvents();
    jass_runevents(level.vm);
    G_RunConsumedItemFrees();
    T_ASSERT(item->inuse);
    T_ASSERT(G_GetItem(item)->pending_use_removal);

    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    jass_callbyname(level.vm, "verify_soul_gem", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_RunConsumedItemFrees();
    T_ASSERT(!item->inuse);
}


static int item_cursor_test_image(cstring_t path) { (void)path; return 73; }

TEST(wc3_cursor, inventory_drag_publishes_icon_and_clears_after_cancel_or_removal) {
    setup_test_world();
    void (*write)(pfWriteType_t, void const *) = gi.Write;
    void (*unicast)(edict_t *) = gi.unicast;
    gi.Write = item_noop_write; gi.unicast = item_noop_unicast;
    edict_t *clent = &g_edicts[0];
    gameClient_t *client = clent->client;
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = client->ps.number;
    G_SelectEntity(client, unit);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('s','p','r','o'), 32, 0);
    T_ASSERT(G_PickupItem(unit, item));
    cstring_t drag[] = {"itemdrag", "0"}, cancel[] = {"cancel"};
    G_ClientCommand(clent, 2, drag);
    T_ASSERT(client->menu.dragged_item == item);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 2);
    gameInventoryItem_t info;
    T_ASSERT(G_BuildInventoryItem(unit, item, 0, &info));
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_IMAGE], GI_ImageIndex(&gi, info.art));
    /* Signal must preserve the actual inventory instance and both drop callbacks. */
    stbIniCache_t saved_skin = game.config.map_skin;
    int (*saved_image_index)(cstring_t) = game_test_media.ImageIndex;
    game.config.map_skin = (stbIniCache_t){0};
    T_ASSERT(Stb_IniCacheLoadBuffer(&game.config.map_skin,
        "[CustomSkin]\nTeamColors=7\nTeamColor=TestColors\\Color\n"));
    game_test_media.ImageIndex = item_cursor_test_image;
    cstring_t signal[] = {"signal"};
    G_ClientCommand(clent, 1, signal);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 3);
    T_ASSERT(client->menu.dragged_item == item);
    G_ClientCommand(clent, 1, cancel);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 2);
    T_ASSERT(client->menu.dragged_item == item);
    T_NOT_NULL(client->menu.on_entity_selected);
    T_NOT_NULL(client->menu.on_location_selected);
    game_test_media.ImageIndex = saved_image_index;
    Stb_IniCacheFree(&game.config.map_skin); game.config.map_skin = saved_skin;
    G_ClientCommand(clent, 1, cancel);
    T_NULL(client->menu.dragged_item);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 0);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_IMAGE], 0);
    G_ClientCommand(clent, 2, drag);
    cstring_t point[] = {"point", "24", "0"};
    G_ClientCommand(clent, 3, point);
    T_NULL(client->menu.dragged_item);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 0);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_IMAGE], 0);
    T_ASSERT(G_InventoryItem(unit, 0) == item); /* Drop order awaits simulation. */
    unit->currentmove->think(unit);
    T_ASSERT(G_GetItem(item)->in_world);
    T_ASSERT(G_PickupItem(unit, item));
    G_ClientCommand(clent, 2, drag);
    /* Same address with a new lifetime must never show/operate on a recycled item. */
    item->spawn_time++;
    UI_UpdateCursorPresentation(client);
    T_NULL(G_GetDraggedItem(client));
    T_NULL(client->menu.on_entity_selected);
    T_NULL(client->menu.on_location_selected);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 0);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_IMAGE], 0);
    G_ClientCommand(clent, 1, cancel);
    G_ClientCommand(clent, 2, drag);
    G_RemoveItem(item);
    UI_UpdateCursorPresentation(client);
    T_NULL(G_GetDraggedItem(client));
    T_NULL(client->menu.on_entity_selected);
    T_NULL(client->menu.on_location_selected);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 0);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_IMAGE], 0);
    G_ClientCommand(clent, 1, cancel);
    cstring_t attack[] = {"button", "CmdAttack"};
    G_ClientCommand(clent, 2, attack);
    T_NOT_NULL(client->menu.on_entity_selected);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 1);
    G_ClientCommand(clent, 1, cancel);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_INTERACTION], 0);
    gi.Write = write; gi.unicast = unicast;
}


/* The active handoff order carries two edict references and an umove_t.
 * Both must survive a full snapshot before the giver completes the approach. */
TEST(wc3_items, targeted_give_order_survives_full_game_save_load) {
    cstring_t filename = Test_TempPath("wc3-item-handoff-inflight.sav");
    edict_t *giver, *receiver, *item;

    reset_entities();
    setup_test_world();
    giver = make_item_test_inventory_unit(0, 0);
    receiver = make_item_test_inventory_unit(64, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 24, 0);
    T_ASSERT(G_AddItemToSlot(giver, item, 0));
    T_ASSERT(G_OrderGiveItemTarget(giver, item, receiver));
    T_ASSERT(WriteGame(filename));
    /* These transient changes are discarded by the restored save. */
    giver->goalentity = NULL;
    giver->orders->item_drop = NULL;
    T_ASSERT(ReadGame(filename));
    T_ASSERT(giver->goalentity == receiver);
    T_ASSERT(giver->orders->item_drop == item);
    T_NOT_NULL(giver->currentmove);
    T_ASSERT(G_InventoryItem(giver, 0) == item);
    if (giver->currentmove && giver->currentmove->think)
        giver->currentmove->think(giver);
    T_NULL(G_InventoryItem(giver, 0));
    T_ASSERT(G_InventoryItem(receiver, 0) == item);
    T_NULL(giver->orders->item_drop);
    T_NULL(giver->goalentity);
    remove(filename);
}

/* A zero-slot inventory can still collect auto-usable powerups, but it does
 * not acquire a regular item slot. inv3 must be enabled for consumption. */
TEST(wc3_items, zero_slot_inventory_consumes_powerups_but_not_regular_items) {
    static ItemData_t rune_data = {
        .abilList = "APsa", .powerup = true, .usable = true, .perishable = true
    };
    static ItemData_t quest_data = { .abilList = "_", .powerup = true };
    static char const ability_slk[] =
        "ID;PWXL;N;EBB;Y2;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\n"
        "C;Y1;X6;K\"DataC1\"\nC;Y1;X7;K\"DataD1\"\nC;Y1;X8;K\"DataE1\"\n"
        "C;Y2;X1;K\"AInv\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K1\n"
        "C;Y2;X4;K0\nC;Y2;X5;K0\nC;Y2;X6;K1\nC;Y2;X7;K1\nC;Y2;X8;K1\nE\n";
    slkTestData_t *rows, *old_rows;
    mapInfo_t tft = { .fileFormat = 25 };
    mapInfo_t const *old_map;
    edict_t *unit, *rune, *quest, *ordinary;

    setup_test_world();
    old_map = level.mapinfo;
    rows = parse_slk_string(ability_slk);
    old_rows = G_SetSLKRows("AbilityData", rows);
    level.mapinfo = &tft;
    unit = make_item_test_inventory_unit(0, 0);
    unit->s.player = 0;
    T_EQ(G_InventoryCapacity(unit), 0);
    T_ASSERT(G_InventoryCanUseItems(unit));
    T_ASSERT(G_InventoryCanGetItems(unit));
    ordinary = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), 16, 0);
    T_ASSERT(!G_CanPickupItem(unit, ordinary));
    T_ASSERT(!G_PickupItem(unit, ordinary));
    T_ASSERT(G_GetItem(ordinary)->in_world);

    rune = make_item_test_world_item(MAKEFOURCC('p','r','s','p'), 16, 0);
    rune->data.ItemData = &rune_data;
    T_ASSERT(G_CanPickupItem(unit, rune));
    T_ASSERT(G_PickupItem(unit, rune));
    T_ASSERT(G_GetItem(rune)->pending_use_removal);
    T_EQ(G_InventoryCapacity(unit), 0);

    quest = make_item_test_world_item(MAKEFOURCC('s','h','w','d'), 16, 0);
    quest->data.ItemData = &quest_data;
    T_ASSERT(G_CanPickupItem(unit, quest));
    T_ASSERT(G_PickupItem(unit, quest));
    T_ASSERT(G_GetItem(quest)->pending_use_removal);
    T_NULL(G_GetItem(quest)->carrier);

    G_SetSLKRows("AbilityData", old_rows);
    free_slk_rows(rows);
    level.mapinfo = old_map;
}

TEST(wc3_items, inventory_without_use_permission_carries_runes_and_quest_items) {
    static ItemData_t rune_data = {
        .abilList = "APsa", .powerup = true, .usable = true, .perishable = true
    };
    static ItemData_t quest_data = { .abilList = "_", .powerup = true };
    static char const ability_slk[] =
        "ID;PWXL;N;EBB;Y2;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\n"
        "C;Y1;X6;K\"DataC1\"\nC;Y1;X7;K\"DataD1\"\nC;Y1;X8;K\"DataE1\"\n"
        "C;Y2;X1;K\"AInv\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K1\n"
        "C;Y2;X4;K2\nC;Y2;X5;K1\nC;Y2;X6;K0\nC;Y2;X7;K1\nC;Y2;X8;K1\nE\n";
    slkTestData_t *rows, *old_rows;
    mapInfo_t tft = { .fileFormat = 25 };
    mapInfo_t const *old_map;
    edict_t *unit, *rune, *quest, *third;

    setup_test_world();
    old_map = level.mapinfo;
    rows = parse_slk_string(ability_slk);
    old_rows = G_SetSLKRows("AbilityData", rows);
    level.mapinfo = &tft;
    unit = make_item_test_inventory_unit(0, 0);
    T_EQ(G_InventoryCapacity(unit), 2);
    T_ASSERT(!G_InventoryCanUseItems(unit));

    rune = make_item_test_world_item(MAKEFOURCC('p','r','s','p'), 16, 0);
    rune->data.ItemData = &rune_data;
    G_SetItemCharges(rune, 3);
    T_ASSERT(G_OrderPickupItem(unit, rune));
    T_ASSERT(G_PickupItem(unit, rune));
    T_ASSERT(G_InventoryItem(unit, 0) == rune);
    T_ASSERT(!G_GetItem(rune)->pending_use_removal);
    T_EQ(G_ItemCharges(rune), 3);

    quest = make_item_test_world_item(MAKEFOURCC('s','h','w','d'), 16, 0);
    quest->data.ItemData = &quest_data;
    T_ASSERT(G_PickupItem(unit, quest));
    T_ASSERT(G_InventoryItem(unit, 1) == quest);
    T_ASSERT(!G_GetItem(quest)->pending_use_removal);

    third = make_item_test_world_item(MAKEFOURCC('p','r','s','p'), 16, 0);
    third->data.ItemData = &rune_data;
    T_ASSERT(!G_OrderPickupItem(unit, third));
    T_ASSERT(!G_PickupItem(unit, third));
    T_ASSERT(G_GetItem(third)->in_world);
    T_NULL(G_GetItem(third)->carrier);

    G_SetSLKRows("AbilityData", old_rows);
    free_slk_rows(rows);
    level.mapinfo = old_map;
}

TEST(wc3_items, pickup_approach_rechecks_inv4_after_ability_change) {
    static UnitAbilities_t no_pickup = { .abilList = "A0nc" };
    static char const ability_slk[] =
        "ID;PWXL;N;EBB;Y3;X8\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\n"
        "C;Y1;X6;K\"DataC1\"\nC;Y1;X7;K\"DataD1\"\nC;Y1;X8;K\"DataE1\"\n"
        "C;Y2;X1;K\"AInv\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K1\n"
        "C;Y2;X4;K2\nC;Y2;X5;K0\nC;Y2;X6;K1\nC;Y2;X7;K1\nC;Y2;X8;K1\n"
        "C;Y3;X1;K\"A0nc\"\nC;Y3;X2;K\"AInv\"\nC;Y3;X3;K1\n"
        "C;Y3;X4;K2\nC;Y3;X5;K0\nC;Y3;X6;K1\nC;Y3;X7;K0\nC;Y3;X8;K1\nE\n";
    slkTestData_t *rows, *old_rows;
    mapInfo_t tft = { .fileFormat = 25 };
    mapInfo_t const *old_map;
    edict_t *unit, *item;

    setup_test_world();
    old_map = level.mapinfo;
    rows = parse_slk_string(ability_slk);
    old_rows = G_SetSLKRows("AbilityData", rows);
    level.mapinfo = &tft;
    unit = make_item_test_inventory_unit(0, 0);
    item = make_item_test_world_item(MAKEFOURCC('r','a','t','f'), ITEM_PICKUP_RANGE + 200, 0);
    T_ASSERT(G_OrderPickupItem(unit, item));
    T_ASSERT(unit->goalentity == item);
    unit->data.UnitAbilities = &no_pickup;
    T_EQ(G_InventoryCapacity(unit), 2);
    T_ASSERT(!G_InventoryCanGetItems(unit));
    T_NOT_NULL(unit->currentmove);
    if (unit->currentmove && unit->currentmove->think) unit->currentmove->think(unit);
    T_NULL(unit->goalentity);
    T_ASSERT(G_GetItem(item)->in_world);
    T_NULL(G_GetItem(item)->carrier);

    G_SetSLKRows("AbilityData", old_rows);
    free_slk_rows(rows);
    level.mapinfo = old_map;
}

TEST(wc3_items, jass_item_player_and_drop_on_death_flags) {
    edict_t *item = NULL;
    setup_test_world();
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  local item i = CreateItem('spro', 64.0, 64.0)\n"
        "  call SetItemPlayer(i, Player(2), false)\n"
        "  call BJassAssert(GetItemPlayer(i) == Player(2), \"item ownership did not change\")\n"
        "  call SetItemDropOnDeath(i, true)\n"
        "endfunction\n"));
    FOR_LOOP(i, globals.num_edicts) {
        if (G_IsItem(&globals.edicts[i]) && globals.edicts[i].class_id == MAKEFOURCC('s','p','r','o')) {
            item = &globals.edicts[i];
            break;
        }
    }
    T_NOT_NULL(item);
    if (item) {
        T_EQ(item->s.player, 2);
        T_ASSERT(G_GetItem(item)->drop_on_death_set);
        T_ASSERT(G_GetItem(item)->drop_on_death);
    }
}

TEST(wc3_items, glyph_powerups_grant_authored_upgrade_levels) {
    const char ability_slk[] =
        "ID;PWXL;N;EBB;Y4;X6\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"UnitID1\"\nC;Y1;X6;K\"DataC1\"\n"
        "C;Y2;X1;K\"AIgf\"\nC;Y2;X2;K\"AIgf\"\nC;Y2;X3;K1\n"
        "C;Y2;X4;K2\nC;Y2;X5;K\"Rgf1\"\n"
        "C;Y3;X1;K\"AIgu\"\nC;Y3;X2;K\"AIgu\"\nC;Y3;X3;K1\n"
        "C;Y3;X4;K1\nC;Y3;X5;K\"Rgu1\"\n"
        "C;Y4;X1;K\"AInv\"\nC;Y4;X2;K\"AInv\"\nC;Y4;X3;K1\n"
        "C;Y4;X4;K6\nC;Y4;X6;K1\nE\n";
    const char upgrade_slk[] =
        "ID;PWXL;N;EBB;Y3;X3\n"
        "C;Y1;X1;K\"upgradeid\"\nC;Y1;X2;K\"class\"\nC;Y1;X3;K\"maxlevel\"\n"
        "C;Y2;X1;K\"Rgf1\"\nC;Y2;X2;K\"armor\"\nC;Y2;X3;K3\n"
        "C;Y3;X1;K\"Rgu1\"\nC;Y3;X2;K\"vision\"\nC;Y3;X3;K2\nE\n";
    static ItemData_t fortification = { .abilList = "AIgf", .powerup = true, .usable = true, .perishable = true };
    static ItemData_t ultravision = { .abilList = "AIgu", .powerup = true, .usable = true, .perishable = true };
    slkTestData_t *ability_rows, *upgrade_rows, *old_abilities, *old_upgrades;
    edict_t *picker, *item;
    gameClient_t *client = &game.clients[0];

    setup_test_world();
    ability_rows = parse_slk_string(ability_slk);
    upgrade_rows = parse_slk_string(upgrade_slk);
    old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    old_upgrades = G_SetSLKRows("UpgradeData", upgrade_rows);
    ((mapInfo_t *)level.mapinfo)->fileFormat = 25;
    memset(client->tech, 0, sizeof(client->tech));
    picker = make_item_test_inventory_unit(0, 0);
    picker->s.player = 0;
    G_InitUnitOrders(picker);
    picker->svflags |= SVF_MONSTER;
    picker->targtype = TARG_GROUND;
    item = make_item_test_world_item(MAKEFOURCC('g','f','o','r'), 32, 0);
    item->data.ItemData = &fortification;
    T_EQ(S_ItemPowerup(picker, item).code, MAKEFOURCC('A','I','g','f'));
    T_EQ(G_AbilityLevel(MAKEFOURCC('A','I','g','f'), 1)->unitID, MAKEFOURCC('R','g','f','1'));
    T_ASSERT(G_PickupItem(picker, item));
    T_EQ(G_GetPlayerTechResearchedLevel(client, MAKEFOURCC('R','g','f','1')), 2);
    T_ASSERT(G_GetItem(item)->pending_use_removal);

    item = make_item_test_world_item(MAKEFOURCC('g','u','v','i'), 32, 0);
    item->data.ItemData = &ultravision;
    T_ASSERT(G_PickupItem(picker, item));
    T_EQ(G_GetPlayerTechResearchedLevel(client, MAKEFOURCC('R','g','u','1')), 1);
    T_ASSERT(G_GetItem(item)->pending_use_removal);

    G_SetSLKRows("UpgradeData", old_upgrades);
    G_SetSLKRows("AbilityData", old_abilities);
    free_slk_rows(upgrade_rows);
    free_slk_rows(ability_rows);
}


TEST(wc3_items, rune_rebirth_requires_original_monster_identity) {
    const char ability_slk[] =
        "ID;PWXL;N;EBB;Y3;X7\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"DataA1\"\nC;Y1;X5;K\"DataB1\"\n"
        "C;Y1;X6;K\"DataC1\"\nC;Y1;X7;K\"DataD1\"\n"
        "C;Y2;X1;K\"AIrb\"\nC;Y2;X2;K\"AIrb\"\nC;Y2;X3;K1\nE\n"
        "C;Y3;X1;K\"AInv\"\nC;Y3;X2;K\"AInv\"\nC;Y3;X3;K1\n"
        "C;Y3;X4;K6\nC;Y3;X6;K1\nC;Y3;X7;K1\nE\n";
    static ItemData_t rune_data = {
        .abilList = "AIrb", .powerup = true, .usable = true, .perishable = true
    };
    slkTestData_t *rows, *old_rows;
    edict_t *collector, *rune;

    setup_test_world();
    rows = parse_slk_string(ability_slk);
    old_rows = G_SetSLKRows("AbilityData", rows);
    collector = make_item_test_inventory_unit(0, 0);
    collector->s.player = 0;
    collector->targtype = TARG_GROUND;
    rune = make_item_test_world_item(MAKEFOURCC('r','r','e','b'), 32, 0);
    rune->data.ItemData = &rune_data;
    T_EQ(S_ItemPowerup(collector, rune).code, MAKEFOURCC('A','I','r','b'));
    T_ASSERT(!G_PickupItem(collector, rune));
    T_ASSERT(G_GetItem(rune)->in_world);
    T_ASSERT(!G_GetItem(rune)->pending_use_removal);

    /* A stale or invalid SetItemDropID must not create a random unit. */
    G_GetItem(rune)->drop_id = MAKEFOURCC('Z','Z','Z','Z');
    T_ASSERT(!G_PickupItem(collector, rune));
    T_ASSERT(G_GetItem(rune)->in_world);
    G_SetSLKRows("AbilityData", old_rows);
    free_slk_rows(rows);
}


TEST(wc3_jungle, script_only_powerup_exposes_charges_until_pickup_callback) {
    static ItemData_t token = { .abilList = "_", .powerup = true, .perishable = true, .uses = 1 };
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer copied = -1\n"
        "endglobals\n"
        "function OnPickup takes nothing returns nothing\n"
        "  set copied = GetItemCharges(GetManipulatedItem())\n"
        "endfunction\n"
        "function CheckPickup takes nothing returns nothing\n"
        "  call BJassAssert(copied == 3, \"pickup trigger must see the actual stack\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(t, function OnPickup)\n"
        "endfunction\n"));
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('s','h','w','d'), 40, 0);
    unit->s.player = 0;
    item->data.ItemData = &token;
    G_SetItemCharges(item, 3);
    T_ASSERT(G_PickupItem(unit, item));
    T_ASSERT(G_GetItem(item)->pending_use_removal);
    T_ASSERT(!G_CanPickupItem(unit, item));
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "CheckPickup", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
    G_RunConsumedItemFrees();
    T_ASSERT(!item->inuse || !G_GetItem(item));
}

TEST(wc3_jungle, use_trigger_can_restore_last_charge_without_second_pickup) {
    static ItemData_t charge = { .abilList = "_", .perishable = true, .uses = 1 };
    setup_test_world();
    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer seen = 0\n"
        "endglobals\n"
        "function OnUse takes nothing returns nothing\n"
        "  local item it = GetManipulatedItem()\n"
        "  call SetItemCharges(it, GetItemCharges(it)+1)\n"
        "endfunction\n"
        "function OnReceive takes nothing returns nothing\n"
        "  set seen = seen+1\n"
        "endfunction\n"
        "function VerifyUse takes nothing returns nothing\n"
        "  call BJassAssert(seen == 1, \"restoring charges is not a new pickup\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  local trigger p = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(t, Player(0), EVENT_PLAYER_UNIT_USE_ITEM, null)\n"
        "  call TriggerAddAction(t, function OnUse)\n"
        "  call TriggerRegisterPlayerUnitEvent(p, Player(0), EVENT_PLAYER_UNIT_PICKUP_ITEM, null)\n"
        "  call TriggerAddAction(p, function OnReceive)\n"
        "endfunction\n"));
    edict_t *unit = make_item_test_inventory_unit(0, 0);
    edict_t *item = make_item_test_world_item(MAKEFOURCC('s','p','r','o'), 30, 0);
    unit->s.player = 0;
    item->data.ItemData = &charge;
    G_SetItemCharges(item, 1);
    T_ASSERT(G_AddItemToSlot(unit, item, 1));
    G_CompleteItemUse(unit, item);
    T_NULL(G_InventoryItem(unit, 1));
    G_RunEvents();
    jass_runevents(level.vm);
    G_RunConsumedItemFrees();
    T_ASSERT(G_InventoryItem(unit, 1) == item);
    T_EQ(G_ItemCharges(item), 1);
    T_ASSERT(!G_CanPickupItem(unit, item));
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyUse", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));
}
#endif /* BZ_TESTS */
