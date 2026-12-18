#ifdef BZ_TESTS
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#if defined(__APPLE__) && TARGET_OS_IOS
#include "test.h"
#include "../g_local.h"
#include "../hud/hud_local.h"

edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void reset_entities(void);
void setup_test_world(void);
bool run_test_jass(cstring_t src);

/* The fixture MPQ has no legacy stat widgets. WriteLegacyUnitStats writes
 * colors through these four labels, even when running without a renderer.
 * Provide the real frame type and discard only outgoing test packets. */
static struct game_import touch_camera_import;
static gameTestMedia_t touch_camera_media;
static InfoPanelUnitDetail_t touch_camera_panel;
static frameDef_t touch_camera_labels[4];

static void touch_camera_write(pfWriteType_t type, void const *value) { (void)type; (void)value; }
static void touch_camera_unicast(edict_t *ent) { (void)ent; }
static int touch_camera_image(cstring_t name) { (void)name; return 1; }
static int touch_camera_font(cstring_t name, uint32_t size) { (void)name; (void)size; return 1; }
static bool touch_camera_enabled;
static bool touch_camera_orders;

static cstring_t touch_camera_cvar(cstring_t name, cstring_t fallback) {
    if (!strcmp(name, "cl_touch_orders")) return touch_camera_orders ? "1" : "0";
    if (!strcmp(name, "wc3_touch_follow")) return touch_camera_enabled ? "1" : "0";
    return touch_camera_import.CvarString ? touch_camera_import.CvarString(name, fallback) : fallback;
}

static edict_t *touch_camera_setup(void) {
    reset_entities();
    setup_test_world();
    touch_camera_import = gi;
    touch_camera_media = game_test_media;
    touch_camera_panel = hud.unit;
    gi.Write = touch_camera_write;
    gi.unicast = touch_camera_unicast;
    game_test_media.ImageIndex = touch_camera_image;
    game_test_media.FontIndex = touch_camera_font;
    FOR_LOOP(i, 4) UI_InitFrame(touch_camera_labels + i, FT_STRING);
    hud.unit.IconValue1 = touch_camera_labels;
    hud.unit.IconValue2 = touch_camera_labels + 1;
    hud.unit.IconValue3 = touch_camera_labels + 2;
    hud.unit.IconValue4 = touch_camera_labels + 3;
    touch_camera_enabled = true;
    gi.CvarString = touch_camera_cvar;
    /* The sole viewer occupies slot zero but plays as map player one. */
    game.clients[0].ps.number = 1;
    game.clients[1].ps.number = 0;
    game.clients[0].ps.client_ui_state = CLIENT_UI_GAME;
    game.clients[0].camera.state.target_distance = 1820.0f;
    game.clients[0].camera.state.z_offset = 33.0f;
    G_SetClientConnected(g_edicts, true);
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\nendfunction\n"));
    level.started = level.scriptsStarted = true;
    level.time = 1000;
    edict_t *hero = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 300, 400);
    hero->svflags |= SVF_MONSTER;
    hero->s.player = 1;
    T_ASSERT(G_UnitShowsHeroShortcut(game.clients, hero));
    return hero;
}

static void touch_camera_end(void) {
    G_SetClientConnected(g_edicts, false);
    game.clients[0].ps.number = 0;
    game.clients[1].ps.number = 1;
    level.started = level.scriptsStarted = false;
    hud.unit = touch_camera_panel;
    game_test_media = touch_camera_media;
    gi = touch_camera_import;
}

/* Check the published snapshot, not a request flag or the selection alone. */
static void touch_camera_frame(float x, float y) {
    level.time += FRAMETIME;
    globals.RunFrame();
    vec3_t const pos = game.clients[0].ps.vieworigin;
    if (fabsf(pos.x - x) > 0.001f || fabsf(pos.y - y) > 0.001f)
        fprintf(stderr, "touch camera frame=%u got=(%.1f,%.1f) expected=(%.1f,%.1f)\n",
                level.framenum, pos.x, pos.y, x, y);
    T_FEQ(pos.x, x, 0.001f);
    T_FEQ(pos.y, y, 0.001f);
}

static void touch_camera_button(cstring_t name, edict_t const *hero) {
    char number[16];
    snprintf(number, sizeof(number), "%u", (unsigned)hero->s.number);
    globals.ClientCommand(g_edicts, 2, (cstring_t[]){ name, number });
}

static uint32_t touch_camera_alerts;
static void touch_camera_config(uint32_t key, cstring_t text) { (void)key; (void)text; }
static void touch_camera_ping(edict_t *cl, vec2_t const *where, float duration, color32_t color, uint32_t flags) {
    (void)where; (void)duration; (void)color; (void)flags;
    if (cl == g_edicts) ++touch_camera_alerts;
}

/* The automatic camera must not suppress or introduce attack alerts: the
 * existing UI sound picker can consume rand() even with a single variant. */
TEST(wc3_touch_camera, passive_tracking_preserves_attack_alert_decisions) {
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    float const range = game.constants.attackNotifyRange;
    float const delay = game.constants.attackNotifyDelay;
    game.constants.attackNotifyRange = 1250.0f;
    game.constants.attackNotifyDelay = 0.0f;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeComputer;
    gi.MinimapPing = touch_camera_ping;
    gi.configstring = touch_camera_config;
    G_SelectEntity(client, hero);
    touch_camera_frame(300, 400);
    hero->s.origin2 = (vec2_t){ 940, 940 };
    touch_camera_frame(940, 940);
    edict_t *attacker = alloc_test_unit(MAKEFOURCC('o','g','r','u'), 984, 940);
    attacker->s.player = 0;
    touch_camera_alerts = 0;
    G_WC3_AttackAlert(hero, attacker); /* 1329 units from the original focus. */
    T_EQ(touch_camera_alerts, 1);
    edict_t *ally = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 5, 5);
    ally->s.player = 1;
    touch_camera_alerts = 0;
    G_WC3_AttackAlert(ally, attacker);
    T_EQ(touch_camera_alerts, 0);
    inputCmd_t focus = { .action = BZ_INPUT_FOCUS, .focus = { 940, 940 } };
    globals.ClientInput(g_edicts, &focus);
    touch_camera_frame(940, 940);
    touch_camera_alerts = 0;
    G_WC3_AttackAlert(hero, attacker); /* explicit focus now owns the decision */
    T_EQ(touch_camera_alerts, 0);
    G_WC3_AttackAlert(ally, attacker);
    T_EQ(touch_camera_alerts, 1);
    game.constants.attackNotifyRange = range;
    game.constants.attackNotifyDelay = delay;
    touch_camera_end();
}

TEST(wc3_touch_camera, alert_origin_survives_subject_loss_until_authored_pan) {
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    float const range = game.constants.attackNotifyRange;
    float const delay = game.constants.attackNotifyDelay;
    game.constants.attackNotifyRange = 1250.0f;
    game.constants.attackNotifyDelay = 0.0f;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeComputer;
    gi.MinimapPing = touch_camera_ping;
    gi.configstring = touch_camera_config;
    G_SelectEntity(client, hero);
    touch_camera_frame(300, 400);
    hero->s.origin2 = (vec2_t){ 940, 940 };
    touch_camera_frame(940, 940);
    edict_t *attacker = alloc_test_unit(MAKEFOURCC('o','g','r','u'), 32, 5);
    edict_t *other = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 5, 5);
    attacker->s.player = 0;
    other->s.player = 1;
    other->svflags |= SVF_MONSTER;
    G_DeselectEntity(client, hero);
    G_SelectEntity(client, other);
    touch_camera_frame(940, 940);
    touch_camera_alerts = 0;
    G_WC3_AttackAlert(other, attacker);
    T_EQ(touch_camera_alerts, 0);
    hero->health.value = 0;
    touch_camera_frame(940, 940);
    T_ASSERT(G_IsEntitySelected(client, other));
    touch_camera_alerts = 0;
    G_WC3_AttackAlert(other, attacker); /* no new explicit focus on death */
    T_EQ(touch_camera_alerts, 0);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PanCameraToTimed(912., 936., 0.)\n"
        "endfunction\n"));
    hero->health.value = hero->health.max_value;
    hero->s.origin2 = (vec2_t){ 912, 936 };
    G_DeselectEntity(client, other);
    G_SelectEntity(client, hero);
    touch_camera_frame(912, 936);
    hero->s.origin2 = (vec2_t){ 300, 400 };
    touch_camera_frame(300, 400);
    touch_camera_alerts = 0;
    G_WC3_AttackAlert(other, attacker); /* script's new alert point is far */
    T_EQ(touch_camera_alerts, 1);
    game.constants.attackNotifyRange = range;
    game.constants.attackNotifyDelay = delay;
    touch_camera_end();
}

/* SV_RestoreSaveFile spawns a new world before ReadGame. Drop the local
 * touch session between write and read so its old anchor cannot mask a
 * serialized automatic offset. Exercise the normal save path, not a mock. */
static void touch_camera_save_roundtrip(bool manual) {
    cstring_t const filename = Test_TempPath(manual ? "wc3-touch-manual.bin" : "wc3-touch-follow.bin");
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    G_SelectEntity(client, hero);
    touch_camera_frame(300, 400);
    hero->s.origin2 = (vec2_t){940, 940};
    touch_camera_frame(940, 940);
    if (manual) {
        /* Even a manual focus coincident with the last automatic sample wins. */
        inputCmd_t focus = { .action = BZ_INPUT_FOCUS, .focus = {940, 940} };
        globals.ClientInput(g_edicts, &focus);
        touch_camera_frame(940, 940);
    }
    float const expected = manual ? 940.0f : 0.0f;
    vec2_t const before = G_AttackAlertFocus(client);
    T_FEQ(before.x, expected, 0.001f);
    T_FEQ(before.y, expected, 0.001f);
    /* reset_entities binds the viewer but leaves its edict unused. A live
     * viewer record must participate in the actual entity round trip. */
    g_edicts->inuse = true;
    bool const wrote = WriteGame(filename);
    T_ASSERT(wrote);
    /* Saving cannot move the live camera or its player entity. */
    T_FEQ(client->camera.state.position.x, 940, 0.001f);
    T_FEQ(client->ps.vieworigin.y, 940, 0.001f);
    T_FEQ(g_edicts->s.origin.x, 940, 0.001f);
    G_SetClientConnected(g_edicts, false);
    bool const loaded = wrote && ReadGame(filename);
    if (wrote) remove(filename);
    T_ASSERT(loaded);
    if (loaded) {
        T_ASSERT(g_edicts->inuse && g_edicts->client == client);
        vec2_t const after = G_AttackAlertFocus(client);
        T_FEQ(after.x, before.x, 0.001f);
        T_FEQ(after.y, before.y, 0.001f);
        T_FEQ(client->camera.state.position.x, expected, 0.001f);
        T_FEQ(client->camera.old_state.position.y, expected, 0.001f);
        T_FEQ(client->ps.vieworigin.x, expected, 0.001f);
        T_FEQ(client->ps.vieworigin.y, expected, 0.001f);
        T_FEQ(g_edicts->s.origin.x, expected, 0.001f);
        T_FEQ(g_edicts->s.origin.y, expected, 0.001f);
        T_FEQ(client->ps.distance, 1820, 0.001f);
        T_FEQ(client->ps.vieworigin.z - client->camera.target_height, 33, 0.001f);
        T_FEQ(hero->s.origin.x, 940, 0.001f);
        T_FEQ(hero->s.origin.y, 940, 0.001f);
    }
    touch_camera_end();
}

TEST(wc3_touch_camera, save_omits_passive_follow_displacement) {
    touch_camera_save_roundtrip(false);
}

TEST(wc3_touch_camera, save_preserves_explicit_coincident_focus) {
    touch_camera_save_roundtrip(true);
}

TEST(wc3_touch_camera, maps_viewer_and_tracks_only_live_playable_focus) {
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    touch_camera_frame(0, 0); /* no selection, even if a Hero already exists */
    G_SelectEntity(client, hero);
    touch_camera_enabled = false;
    touch_camera_frame(0, 0);
    touch_camera_enabled = true;
    G_SetClientConnected(g_edicts + 1, true);
    touch_camera_frame(0, 0);
    G_SetClientConnected(g_edicts + 1, false);
    touch_camera_frame(300, 400);
    hero->s.origin2 = (vec2_t){ 425, 275 };
    touch_camera_frame(425, 275);
    T_FEQ(client->ps.distance, 1820, 0.001f);
    T_FEQ(client->ps.vieworigin.z - client->camera.target_height, 33, 0.001f);
    T_NULL(client->camera.target_controller);
    T_FEQ(game.clients[1].ps.vieworigin.x, 0, 0.001f);
    G_SetCameraBounds((float[]){ -500, -500, 500, 500, -500, 500, 500, -500 });
    hero->s.origin2 = (vec2_t){ 540, 305 };
    touch_camera_frame(500, 305);
    hero->health.value = 0;
    hero->s.origin2 = (vec2_t){ 42, 75 };
    touch_camera_frame(500, 305);
    T_ASSERT(!G_IsEntitySelected(client, hero));
    edict_t *proxy = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 19, 55);
    UnitUI_t ui = *proxy->data.UnitUI;
    ui.hideHeroMinimap = true;
    proxy->data.UnitUI = &ui;
    proxy->svflags |= SVF_MONSTER;
    proxy->s.player = 1;
    G_SelectEntity(client, proxy);
    touch_camera_frame(500, 305);
    G_DeselectEntity(client, proxy);
    hero->health.value = hero->health.max_value;
    G_SelectEntity(client, hero);
    touch_camera_frame(42, 75);
    G_DeselectEntity(client, hero);
    ui.hideHeroMinimap = false;
    proxy->s.player = 0;
    level.alliances[1][0] = (1u << ALLIANCE_PASSIVE) | (1u << ALLIANCE_SHARED_CONTROL);
    G_SelectEntity(client, proxy);
    T_ASSERT(G_UnitShowsHeroShortcut(client, proxy));
    touch_camera_frame(42, 75);
    proxy->s.player = 1;
    G_SelectEntity(client, proxy);
    touch_camera_frame(19, 55);
    touch_camera_end();
}

static bool touch_camera_point(edict_t *viewer, vec2_t const *point) {
    (void)viewer; (void)point; return true;
}

TEST(wc3_touch_camera, fixed_focus_is_an_authored_point_not_a_zero_position) {
    uint16_t const fixed = 1u << 2;
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    mapInfo_t *info = (mapInfo_t *)level.mapinfo;
    float saved[8];
    float const world[] = { -500, -500, 500, 500, -500, 500, 500, -500 };
    memcpy(saved, info->cameraBounds.bounds, sizeof(saved));
    memset(info->cameraBounds.bounds, 0, sizeof(saved));
    touch_camera_orders = true;
    G_SetCameraBounds((float[8]){ 0 });
    UI_UpdateCursorPresentation(client);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], 0);
    memcpy(info->cameraBounds.bounds, world, sizeof(world));
    G_SetCameraBounds((float[]){ 12, 0, 12, 400, 12, 0, 12, 400 });
    UI_UpdateCursorPresentation(client);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], 0);
    G_SetCameraBounds((float[]){ 12, 34, 12, 34, 12, 34, 12, 34 });
    UI_UpdateCursorPresentation(client);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], fixed);
    client->menu.on_location_selected = touch_camera_point;
    UI_UpdateCursorPresentation(client);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], fixed | CURSOR_INPUT_LOCATION_POINT);
    client->menu.on_location_selected = NULL;
    touch_camera_orders = false;
    UI_UpdateCursorPresentation(client);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], 0);
    touch_camera_orders = true;
    touch_camera_enabled = false;
    UI_UpdateCursorPresentation(client);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], 0);
    touch_camera_enabled = true;
    G_SetClientConnected(g_edicts + 1, true);
    UI_UpdateCursorPresentation(client);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], 0);
    G_SetClientConnected(g_edicts + 1, false);

    G_SetCameraBounds((float[8]){ 0 });
    G_SelectEntity(client, hero);
    touch_camera_frame(0, 0);
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], fixed);
    hero->s.origin2 = (vec2_t){ 305, 410 };
    touch_camera_frame(0, 0);
    G_SetCameraBounds(world);
    touch_camera_frame(305, 410); /* the selected Hero rejoins on unlock */
    T_EQ(client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], 0);
    globals.ClientInput(g_edicts, &(inputCmd_t){ .action = BZ_INPUT_FOCUS, .focus = { 71, 80 } });
    hero->s.origin2 = (vec2_t){ 315, 420 };
    touch_camera_frame(71, 80);
    touch_camera_button("herobutton", hero);
    touch_camera_frame(315, 420);

    touch_camera_orders = false;
    memcpy(info->cameraBounds.bounds, saved, sizeof(saved));
    G_SetCameraBounds(saved);
    touch_camera_end();
}

TEST(wc3_touch_camera, pan_stays_free_until_shortcut_or_portrait) {
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    inputCmd_t focus = { .action = BZ_INPUT_FOCUS, .focus = { 7, 88 } };
    G_SelectEntity(client, hero);
    touch_camera_frame(300, 400);
    globals.ClientInput(g_edicts, &focus); /* both touch pan and minimap */
    hero->s.origin2 = (vec2_t){ 385, 415 };
    FOR_LOOP(i, 6) touch_camera_frame(7, 88);
    touch_camera_button("herobutton", hero); /* already selected, single tap */
    touch_camera_frame(385, 415);
    touch_camera_button("herobutton", hero); /* second press cannot detach */
    hero->s.origin2 = (vec2_t){ 405, 425 };
    touch_camera_frame(405, 425);
    globals.ClientInput(g_edicts, &focus);
    touch_camera_frame(7, 88);
    touch_camera_button("+portraitcamera", hero);
    touch_camera_button("-portraitcamera", hero);
    hero->s.origin2 = (vec2_t){ 432, 482 };
    touch_camera_frame(432, 482);
    T_NULL(client->camera.target_controller);
    globals.ClientInput(g_edicts, &focus);
    touch_camera_frame(7, 88);
    G_SetClientConnected(g_edicts, false);
    G_SetClientConnected(g_edicts, true);
    touch_camera_frame(432, 482);
    touch_camera_end();
}

TEST(wc3_touch_camera, yields_to_scripted_pan_controller_and_cinematic) {
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    G_SelectEntity(client, hero);
    touch_camera_frame(300, 400);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PanCameraToTimed(100., 200., 0.2)\n"
        "endfunction\n"));
    touch_camera_frame(200, 300);
    touch_camera_frame(100, 200);
    touch_camera_frame(100, 200);
    touch_camera_button("herobutton", hero);
    touch_camera_frame(300, 400);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraPosition(120., 222.)\n"
        "endfunction\n"));
    touch_camera_frame(120, 222);
    edict_t *subject = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 82, 21);
    subject->svflags |= SVF_MONSTER;
    client->camera.target_controller = subject;
    client->camera.target_offset = (vec2_t){ 1, 2 };
    touch_camera_frame(83, 23);
    touch_camera_button("herobutton", hero);
    touch_camera_frame(83, 23);
    T_ASSERT(client->camera.target_controller == subject);
    G_ClearCameraTarget(client, "test");
    client->no_control = true;
    client->ps.client_ui_state = CLIENT_UI_CINEMATIC;
    hero->s.origin2 = (vec2_t){ 495, 520 };
    touch_camera_frame(83, 23);
    client->no_control = false;
    client->ps.client_ui_state = CLIENT_UI_GAME;
    touch_camera_button("herobutton", hero);
    touch_camera_frame(495, 520);
    touch_camera_end();
}

/* A focus can arrive in the same input batch as a selection, before the
 * server publishes its first movement sample. Do not undo the later input. */
TEST(wc3_touch_camera, early_pan_and_rapid_shortcut_after_unit_switch) {
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    inputCmd_t focus = { .action = BZ_INPUT_FOCUS, .focus = { 75, 88 } };
    G_SelectEntity(client, hero);
    globals.ClientInput(g_edicts, &focus);
    touch_camera_frame(75, 88);
    touch_camera_button("herobutton", hero);
    touch_camera_frame(300, 400);
    edict_t *other = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 90, 80);
    other->svflags |= SVF_MONSTER;
    other->s.player = 1;
    G_DeselectEntity(client, hero);
    G_SelectEntity(client, other);
    hero->s.origin2 = (vec2_t){ 401, 420 };
    touch_camera_frame(300, 400);
    T_ASSERT(G_IsEntitySelected(client, other));
    /* Within the default double-click window, but another unit owns focus. */
    touch_camera_button("herobutton", hero);
    T_ASSERT(G_IsEntitySelected(client, hero));
    T_ASSERT(!G_IsEntitySelected(client, other));
    touch_camera_frame(401, 420);
    hero->s.origin2 = (vec2_t){ 450, 485 };
    touch_camera_frame(450, 485);
    G_DeselectEntity(client, hero);
    G_SelectEntity(client, other);
    client->camera.target_controller = other;
    touch_camera_button("herobutton", hero);
    T_ASSERT(client->camera.target_controller == other);
    touch_camera_frame(90, 80);
    touch_camera_end();
}

TEST(wc3_touch_camera, first_selection_yields_to_later_script_and_revival_rejoins) {
    edict_t *hero = touch_camera_setup();
    gameClient_t *client = game.clients;
    G_SelectEntity(client, hero);
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call SetCameraPosition(123., 222.)\n"
        "endfunction\n"));
    touch_camera_frame(123, 222);
    hero->s.origin2 = (vec2_t){ 450, 425 };
    touch_camera_frame(123, 222);
    touch_camera_button("herobutton", hero);
    touch_camera_frame(450, 425);
    inputCmd_t focus = { .action = BZ_INPUT_FOCUS, .focus = { 26, 18 } };
    globals.ClientInput(g_edicts, &focus);
    touch_camera_frame(26, 18);
    hero->health.value = 0;
    touch_camera_frame(26, 18);
    T_ASSERT(!G_IsEntitySelected(client, hero));
    T_ASSERT(run_test_jass(
        "function main takes nothing returns nothing\n"
        "  call PanCameraToTimed(40., 53., 0.)\n"
        "endfunction\n"));
    hero->health.value = hero->health.max_value;
    hero->s.origin2 = (vec2_t){ 40, 53 };
    G_SelectEntity(client, hero);
    touch_camera_frame(40, 53);
    hero->s.origin2 = (vec2_t){ 60, 65 };
    touch_camera_frame(60, 65);
    touch_camera_end();
}

#endif
#endif
