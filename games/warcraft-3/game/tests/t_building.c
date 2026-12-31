#ifdef BZ_TESTS
#include "test.h"
#include <stdlib.h>
#include "../g_local.h"
#include "../hud/hud_local.h"
#include "../skills/s_skills.h"
#include "jass/jass.h"

edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void setup_test_world(void);
void reset_entities(void);
void setup_test_pathmap(uint32_t width, uint32_t height, uint8_t const *cells);
void repair_build_primary(edict_t *ent, edict_t *building);
void repair_build_legacy(edict_t *ent, edict_t *building);
void attack_melee(edict_t *ent);
void build_build(edict_t *ent);
void ai_train_build(edict_t *ent);
void S_ResolveAttackHit(edict_t *attacker, edict_t *target, int damage);
bool build_menu_send_builder(edict_t *clent, vec2_t const *location);
void build_menu_selectlocation(edict_t *ent, uint32_t building_id);
slkTestData_t *parse_slk_string(char const *slk_text);
void free_slk_rows(slkTestData_t *rows);
bool run_test_jass(cstring_t src);

static uint32_t building_stand_calls;
static uiFrame_t building_command_frame;
static uiCommandButton_t building_command_state;
static bool building_command_frame_seen;
static uiFrame_t building_command_number_frame;
static uiLabel_t building_command_number_label;
static char building_command_number_text[16];
static bool building_command_number_seen;
static bool building_cursor_opcode_seen;
static bool building_cursor_clear_seen;
static bool building_cursor_entity_seen;
static uint32_t building_cursor_player;
static uint16_t building_cursor_effect_flags;
static PATHSTR building_image_path;
static uint32_t building_queue_frame_count;
static uint16_t building_queue_buildtimer;
static uint8_t building_queue_numitems;
static uint32_t building_queue_starttime;
static uint32_t building_queue_endtime;
static uint16_t building_queue_item_flags;
static float building_queue_progress;
static PATHSTR building_sound_path;
static uint32_t building_commandbar_layouts;
static int32_t building_last_byte;

static int building_test_sound_index(cstring_t path) {
    snprintf(building_sound_path, sizeof(building_sound_path), "%s", path ? path : "");
    return 91;
}
static int building_test_sound_index_alias(cstring_t path, cstring_t alias) { (void)alias; return building_test_sound_index(path); }


static void building_test_stand(edict_t *ent) {
    (void)ent;
    building_stand_calls++;
}

static int building_test_image_index(cstring_t name) {
    snprintf(building_image_path, sizeof(building_image_path), "%s", name);
    return 1;
}

static void building_capture_write(pfWriteType_t type, void const *value) {
    if (!value) return;
    if (type == PF_UIFRAME) {
        uiFrame_t const *frame = value;
        if (frame->flags.type == FT_SPRITE) return; /* autocast overlay; do not overwrite command capture */
        if (frame->flags.type == FT_STRING && frame->text && frame->buffer.size == sizeof(uiLabel_t)) {
            building_command_number_frame = *frame;
            building_command_number_label = *(uiLabel_t const *)frame->buffer.data;
            snprintf(building_command_number_text, sizeof(building_command_number_text), "%s", frame->text);
            building_command_number_seen = true;
        } else {
            building_command_frame = *frame;
            memset(&building_command_state, 0, sizeof(building_command_state));
            if (frame->buffer.size == sizeof(building_command_state) && frame->buffer.data)
                building_command_state = *(uiCommandButton_t const *)frame->buffer.data;
            building_command_frame_seen = true;
        }
        return;
    }
    if (type == PF_BYTE) {
        building_cursor_opcode_seen = *(int32_t const *)value == svc_cursor;
        return;
    }
    if (type == PF_ENTITY && building_cursor_opcode_seen) {
        entityState_t const *cursor = value;
        building_cursor_clear_seen = cursor->model == 0;
        if (cursor->model != 0) {
            building_cursor_entity_seen = true;
            building_cursor_player = cursor->player;
            building_cursor_effect_flags = cursor->effect_flags;
        }
        building_cursor_opcode_seen = false;
    }
}

static void building_queue_capture_write(pfWriteType_t type, void const *value) {
    uiFrame_t const *frame;
    uiBuildQueue_t const *queue;

    if (type != PF_UIFRAME || !value) return;
    frame = value;
    if (frame->flags.type != FT_BUILDQUEUE || !frame->buffer.data ||
        frame->buffer.size < sizeof(uiBuildQueue_t) + sizeof(uiBuildQueueItem_t)) return;
    queue = frame->buffer.data;
    building_queue_frame_count++;
    building_queue_buildtimer = queue->buildtimer;
    building_queue_numitems = queue->numitems;
    building_queue_starttime = queue->items[0].starttime;
    building_queue_endtime = queue->items[0].endtime;
    building_queue_item_flags = queue->items[0].flags;
    building_queue_progress = queue->items[0].progress;
}

static void building_test_unicast(edict_t *ent) { (void)ent; }

static cstring_t building_freezing_breath_roc_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "fs_expansion") ? "0" : fallback;
}

static cstring_t building_freezing_breath_tft_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "fs_expansion") ? "1" : fallback;
}

static bool building_find_command(gameCommandButton_t const *buttons, uint8_t count,
                                 cstring_t command, gameCommandButton_t *out) {
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, command)) {
        if (out) *out = buttons[i];
        return true;
    }
    return false;
}

TEST(wc3_building, meat_wagon_research_indicators_are_borderless_and_dim_until_unlocked) {
    static UnitAbilities_t const abilities = { .abilList = "Apts,Aexh" };
    static UnitBalance_t const balance = { .upgrades = "" };
    static char const theme_data[] = "[Default]\nCommandButtonDisabledArtPath=ReplaceableTextures\\CommandButtonsDisabled\\\n";
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    stbIniCache_t old_theme = game.config.theme;
    gameClient_t *old_ui_client = ui_current_client;
    gameClient_t *client;
    edict_t *wagon;
    gameCommandButton_t buttons[16], disease, exhume;
    uint8_t count;
    stbIniCache_t custom = {0};
    playerTechState_t old_tech[MAX_PLAYER_TECH_STATE];

    reset_entities(); setup_test_world();
    client = &game.clients[0]; client->ps.number = 0;
    memcpy(old_tech, client->tech, sizeof(old_tech));
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, MAKEFOURCC('R','u','p','c'), 1);
    G_SetPlayerTechMaxAllowed(client, MAKEFOURCC('R','u','e','x'), 1);
    T_ASSERT(Stb_IniCacheLoadBuffer(&custom, theme_data));
    wagon = alloc_test_unit(MAKEFOURCC('u','m','t','w'), 64, 64);
    wagon->s.player = 0;
    wagon->data.UnitAbilities = &abilities;
    wagon->data.UnitBalance = &balance;
    wagon->unit_state->ranks[0] = MAKE(heroability_t, .code = MAKEFOURCC('A','p','t','s'), .level = 1);
    wagon->unit_state->ranks[1] = MAKE(heroability_t, .code = MAKEFOURCC('A','e','x','h'), .level = 1);
    count = G_GetCommandButtons(wagon, buttons, 16);
    T_ASSERT(building_find_command(buttons, count, "Apts", &disease));
    T_ASSERT(building_find_command(buttons, count, "Aexh", &exhume));
    T_ASSERT(disease.indicator && disease.disabled && disease.indicator_dimmed);
    T_ASSERT(exhume.indicator && exhume.disabled && exhume.indicator_dimmed);
    T_NOT_NULL(strstr(disease.ubertip, "Requires:"));
    T_NOT_NULL(strstr(disease.ubertip, "Disease Cloud"));
    T_NOT_NULL(strstr(exhume.ubertip, "Requires:"));
    T_NOT_NULL(strstr(exhume.ubertip, "Exhume Corpses"));

    /* Serialization must keep these as plain textures and choose authored
     * disabled art only while the corresponding research remains locked. */
    game.config.theme = custom;
    UI_SetCurrentClient(client);
    G_SelectEntity(client, wagon);
    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    building_command_frame_seen = false;
    UI_WriteCommandButtonFrame(&disease);
    T_ASSERT(building_command_frame_seen);
    T_EQ(building_command_frame.flags.type, FT_TEXTURE);
    T_STREQ(building_image_path, "ReplaceableTextures\\CommandButtonsDisabled\\DISBTNPlagueCloud.blp");
    building_command_frame_seen = false;
    UI_WriteCommandButtonFrame(&exhume);
    T_ASSERT(building_command_frame_seen);
    T_EQ(building_command_frame.flags.type, FT_TEXTURE);

    G_SetPlayerTechResearched(client, MAKEFOURCC('R','u','p','c'), 1);
    G_SetPlayerTechResearched(client, MAKEFOURCC('R','u','e','x'), 1);
    count = G_GetCommandButtons(wagon, buttons, 16);
    T_ASSERT(building_find_command(buttons, count, "Apts", &disease));
    T_ASSERT(building_find_command(buttons, count, "Aexh", &exhume));
    T_ASSERT(disease.indicator && !disease.indicator_dimmed);
    T_ASSERT(exhume.indicator && !exhume.indicator_dimmed);
    T_ASSERT(!strstr(disease.ubertip, "Requires:"));
    T_ASSERT(!strstr(exhume.ubertip, "Requires:"));
    UI_WriteCommandButtonFrame(&disease);
    T_STREQ(building_image_path, disease.art);
    UI_WriteCommandButtonFrame(&exhume);
    T_STREQ(building_image_path, exhume.art);

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
    UI_SetCurrentClient(old_ui_client);
    memcpy(client->tech, old_tech, sizeof(old_tech));
    game.config.theme = old_theme;
    Stb_IniCacheFree(&custom);
}

/* Counts svc_layout payloads that open the command bar: the only writer of
 * that pair during spell targeting setup is UI_AddCancelButton. */
static void building_layout_capture_write(pfWriteType_t type, void const *value) {
    int32_t byte;
    if (type != PF_BYTE || !value) { building_last_byte = -1; return; }
    byte = *(int32_t const *)value;
    if (building_last_byte == svc_layout && byte == LAYER_COMMANDBAR) building_commandbar_layouts++;
    building_last_byte = byte;
}

static cstring_t building_all_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_build_all") ? "1" : fallback;
}

static const char building_repair_slk[] =
    "ID;PWXL;N;E\n"
    "B;X9;Y5;D0\n"
    "C;X1;Y1;K\"alias\"\n"
    "C;X2;K\"code\"\n"
    "C;X3;K\"DataA1\"\n"
    "C;X4;K\"DataB1\"\n"
    "C;X5;K\"DataC1\"\n"
    "C;X6;K\"DataD1\"\n"
    "C;X7;K\"DataE1\"\n"
    "C;X8;K\"Rng1\"\n"
    "C;X9;K\"targs1\"\n"
    "C;X1;Y2;K\"Arep\"\n"
    "C;X2;K\"Arep\"\n"
    "C;X3;K1\n"
    "C;X4;K1\n"
    "C;X5;K0.5\n"
    "C;X6;K0.5\n"
    "C;X7;K0\n"
    "C;X8;K128\n"
    "C;X9;K\"ground,structure,friend\"\n"
    "C;X1;Y3;K\"Aren\"\n"
    "C;X2;K\"Aren\"\n"
    "C;X3;K1\n"
    "C;X4;K2\n"
    "C;X5;K0\n"
    "C;X6;K0\n"
    "C;X7;K0\n"
    "C;X8;K128\n"
    "C;X9;K\"ground,structure,friend\"\n"
    "C;X1;Y4;K\"Arst\"\n"
    "C;X2;K\"Arst\"\n"
    "C;X3;K0.75\n"
    "C;X4;K1\n"
    "C;X5;K0\n"
    "C;X6;K0\n"
    "C;X7;K0\n"
    "C;X8;K96\n"
    "C;X9;K\"ground,structure,friend\"\n"
    "C;X1;Y5;K\"Ahrp\"\n"
    "C;X2;K\"Arep\"\n"
    "C;X3;K0.35\n"
    "C;X4;K1.5\n"
    "C;X5;K0\n"
    "C;X6;K0.15\n"
    "C;X7;K0\n"
    "C;X8;K50\n"
    "C;X9;K\"ground,structure,friend,mechanical,nonancient\"\n"
    "E\n";

static cstring_t const building_repair_stock_targets =
    "ground,air,structure,mechanical,friend,nonancient,invulnerable,vulnerable";
static cstring_t const building_renew_stock_targets =
    "ground,air,structure,mechanical,friend,invulnerable,vulnerable";

static const char building_liquid_fire_slk[] =
    "ID;PWXL;N;EBB;Y3;X8\n"
    "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
    "C;Y1;X4;K\"Dur1\"\nC;Y1;X5;K\"DataA1\"\nC;Y1;X6;K\"DataC1\"\n"
    "C;Y1;X7;K\"BuffID1\"\nC;Y1;X8;K\"targs1\"\n"
    "C;Y2;X1;K\"Aliq\"\nC;Y2;X2;K\"Aliq\"\nC;Y2;X3;K1\n"
    "C;Y2;X4;K3\nC;Y2;X5;K8\nC;Y2;X6;K0.8\nC;Y2;X7;K\"Bliq\"\n"
    "C;Y3;X1;K\"Aren\"\nC;Y3;X2;K\"Aren\"\nC;Y3;X3;K1\n"
    "C;Y3;X8;K\"ground,air,structure,mechanical,friend,nonancient,vulnerable\"\nE\n";

static slkTestData_t *building_install_liquid_fire_slk(slkTestData_t **rows_out) {
    slkTestData_t *rows = parse_slk_string(building_liquid_fire_slk);
    slkTestData_t *old = G_SetSLKRows("AbilityData", rows);
    if (rows_out) *rows_out = rows;
    return old;
}

static void building_restore_liquid_fire_slk(slkTestData_t *old, slkTestData_t *rows) {
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

static const char building_upgrade_slk[] =
    "ID;PWXL;N;E\n"
    "B;X18;Y13;D0\n"
    "C;X1;Y1;K\"upgradeid\"\n"
    "C;X2;K\"class\"\n"
    "C;X3;K\"maxlevel\"\n"
    "C;X4;K\"goldbase\"\n"
    "C;X5;K\"goldmod\"\n"
    "C;X6;K\"lumberbase\"\n"
    "C;X7;K\"lumbermod\"\n"
    "C;X8;K\"timebase\"\n"
    "C;X9;K\"timemod\"\n"
    "C;X10;K\"effect1\"\n"
    "C;X11;K\"base1\"\n"
    "C;X12;K\"mod1\"\n"
    "C;X13;K\"code1\"\n"
    "C;X14;K\"effect2\"\n"
    "C;X15;K\"base2\"\n"
    "C;X16;K\"mod2\"\n"
    "C;X17;K\"code2\"\n"
    "C;X18;K\"comments\"\n"
    "C;X1;Y2;K\"Rhme\"\n"
    "C;X2;K\"melee\"\n"
    "C;X3;K3\n"
    "C;X4;K100\n"
    "C;X5;K75\n"
    "C;X6;K50\n"
    "C;X7;K125\n"
    "C;X8;K60\n"
    "C;X9;K15\n"
    "C;X10;K\"ratd\"\n"
    "C;X11;K1\n"
    "C;X12;K1\n"
    "C;X13;K\"hfoo\"\n"
    "C;X1;Y8;K\"Rhst\"\n"
    "C;X2;K\"caster\"\n"
    "C;X3;K2\n"
    "C;X10;K\"rmnx\"\n"
    "C;X11;K100\n"
    "C;X12;K100\n"
    "C;X13;K\"hsor\"\n"
    "C;X14;K\"rmnr\"\n"
    "C;X15;K0.325\n"
    "C;X16;K0.325\n"
    "C;X17;K\"hsor\"\n"
    "C;X1;Y3;K\"Rhar\"\n"
    "C;X2;K\"armor\"\n"
    "C;X3;K3\n"
    "C;X4;K125\n"
    "C;X5;K25\n"
    "C;X6;K75\n"
    "C;X7;K100\n"
    "C;X8;K60\n"
    "C;X9;K15\n"
    "C;X10;K\"rarm\"\n"
    "C;X11;K0\n"
    "C;X12;K0\n"
    "C;X1;Y4;K\"Rhra\"\n"
    "C;X2;K\"ranged\"\n"
    "C;X3;K3\n"
    "C;X10;K\"ratd\"\n"
    "C;X11;K1\n"
    "C;X12;K1\n"
    "C;X1;Y5;K\"Rhla\"\n"
    "C;X2;K\"armor\"\n"
    "C;X3;K3\n"
    "C;X10;K\"rarm\"\n"
    "C;X11;K0\n"
    "C;X12;K0\n"
    "C;X1;Y6;K\"Rhac\"\n"
    "C;X2;K\"armor\"\n"
    "C;X3;K3\n"
    "C;X10;K\"rarm\"\n"
    "C;X11;K0\n"
    "C;X12;K0\n"
    "C;X1;Y7;K\"Rhat\"\n"
    "C;X2;K\"melee\"\n"
    "C;X3;K3\n"
    "C;X10;K\"ratx\"\n"
    "C;X11;K2\n"
    "C;X12;K1\n"
    "C;X1;Y9;K\"Rhri\"\n"
    "C;X2;K\"range\"\n"
    "C;X3;K3\n"
    "C;X10;K\"ratr\"\n"
    "C;X11;K137\n"
    "C;X12;K11\n"
    "C;X1;Y10;K\"Rhan\"\n"
    "C;X2;K\"health\"\n"
    "C;X3;K3\n"
    "C;X10;K\"rhpx\"\n"
    "C;X11;K73\n"
    "C;X12;K17\n"
    "C;X1;Y11;K\"Rhde\"\n"
    "C;X2;K\"ability\"\n"
    "C;X3;K1\n"
    "C;X10;K\"rlev\"\n"
    "C;X11;K0\n"
    "C;X12;K0\n"
    "C;X13;K\"Adef\"\n"
    "C;X14;K\"rlev\"\n"
    "C;X15;K0\n"
    "C;X16;K0\n"
    "C;X17;K\"Amic\"\n"
    "C;X1;Y12;K\"Ruac\"\n"
    "C;X2;K\"ability\"\n"
    "C;X3;K1\n"
    "C;X10;K\"_\"\n"
    "C;X18;K\"undead ghoul cannibalize\"\n"
    "C;X1;Y13;K\"Redt\"\n"
    "C;X2;K\"caster\"\n"
    "C;X3;K2\n"
    "C;X10;K\"rmnx\"\n"
    "C;X11;K100\n"
    "C;X12;K100\n"
    "C;X13;K\"edot\"\n"
    "C;X14;K\"rmnr\"\n"
    "C;X15;K0.325\n"
    "C;X16;K0.325\n"
    "C;X17;K\"edot\"\n"
    "E\n";

/* Night Elf ranged upgrades use the same generic ratr/ratx path as other
 * research. These two retail rawcodes have dedicated fixture rows so tests
 * exercise both the researcher and the unit-side Upgrades Used opt-in without
 * loading the developer's Warcraft archives. The bonus values here are
 * authored object-data values, not engine constants. */
static const char building_nightelf_ranged_upgrade_slk[] =
    "ID;PWXL;N;E\n"
    "B;X10;Y3;D0\n"
    "C;X1;Y1;K\"upgradeid\"\n"
    "C;X2;K\"maxlevel\"\n"
    "C;X3;K\"goldbase\"\n"
    "C;X4;K\"lumberbase\"\n"
    "C;X5;K\"timebase\"\n"
    "C;X6;K\"effect1\"\n"
    "C;X7;K\"base1\"\n"
    "C;X8;K\"mod1\"\n"
    "C;X9;K\"class\"\n"
    "C;X10;K\"used\"\n"
    "C;X1;Y2;K\"Reib\"\n"
    "C;X2;K1\n"
    "C;X3;K50\n"
    "C;X4;K100\n"
    "C;X5;K35\n"
    "C;X6;K\"ratr\"\n"
    "C;X7;K200\n"
    "C;X8;K0\n"
    "C;X9;K\"range\"\n"
    "C;X10;K1\n"
    "C;X1;Y3;K\"Remk\"\n"
    "C;X2;K1\n"
    "C;X3;K100\n"
    "C;X4;K175\n"
    "C;X5;K40\n"
    "C;X6;K\"ratx\"\n"
    "C;X7;K4\n"
    "C;X8;K0\n"
    "C;X9;K\"range\"\n"
    "C;X10;K1\n"
    "E\n";

/* Synthetic upgrade values intentionally differ from stock Nature's Blessing.
 * The same effect slots work for RoC and TFT UpgradeData column names. */
static const char building_natures_blessing_upgrade_slk[] =
    "ID;PWXL;N;E\n"
    "B;X11;Y3;D0\n"
    "C;X1;Y1;K\"upgradeid\"\n"
    "C;X2;K\"maxlevel\"\n"
    "C;X3;K\"effect1\"\n"
    "C;X4;K\"base1\"\n"
    "C;X5;K\"mod1\"\n"
    "C;X6;K\"effect2\"\n"
    "C;X7;K\"base2\"\n"
    "C;X8;K\"mod2\"\n"
    "C;X9;K\"used\"\n"
    "C;X10;K\"class\"\n"
    "C;X11;K\"race\"\n"
    "C;X1;Y2;K\"Renb\"\n"
    "C;X2;K2\n"
    "C;X3;K\"rarm\"\n"
    "C;X6;K\"rmvx\"\n"
    "C;X7;K37\n"
    "C;X8;K11\n"
    "C;X9;K1\n"
    "C;X10;K\"armor\"\n"
    "C;X11;K\"nightelf\"\n"
    "C;X1;Y3;K\"Rmv2\"\n"
    "C;X2;K2\n"
    "C;X3;K\"rmov\"\n"
    "C;X4;K0.175\n"
    "C;X5;K0.075\n"
    "C;X9;K1\n"
    "E\n";

static const char building_dependency_ability_slk[] =
    "ID;PWXL;N;E\n"
    "B;X4;Y3;D0\n"
    "C;X1;Y1;K\"alias\"\n"
    "C;X3;K\"checkDep\"\n"
    "C;X4;K\"comments\"\n"
    "C;X1;Y2;K\"Acan\"\n"
    "C;X3;K1\n"
    "C;X4;K\"Cannibalize\"\n"
    "C;X1;Y3;K\"Axyz\"\n"
    "C;X3;K1\n"
    "C;X4;K\"Cannibalize\"\n"
    "E\n";

/* These stock caster abilities and upgrades are absent from the compact test
 * archive. Install rows so the research gate tests exercise parsed game data. */
static const char building_caster_ability_slk[] =
    "ID;PWXL;N;E\n"
    "B;X4;Y18;D0\n"
    "C;X1;Y1;K\"alias\"\n"
    "C;X2;K\"code\"\n"
    "C;X3;K\"checkDep\"\n"
    "C;X4;K\"comments\"\n"
    "C;X1;Y2;K\"Aivs\"\nC;X2;K\"Aivs\"\nC;X3;K1\nC;X4;K\"Invisibility\"\n"
    "C;X1;Y3;K\"Aply\"\nC;X2;K\"Aply\"\nC;X3;K1\nC;X4;K\"Polymorph\"\n"
    "C;X1;Y4;K\"Adis\"\nC;X2;K\"Adis\"\nC;X3;K1\nC;X4;K\"Dispel Magic\"\n"
    "C;X1;Y5;K\"Ainf\"\nC;X2;K\"Ainf\"\nC;X3;K1\nC;X4;K\"Inner Fire\"\n"
    "C;X1;Y6;K\"Auhf\"\nC;X2;K\"Auhf\"\nC;X3;K1\nC;X4;K\"Unholy Frenzy\"\n"
    "C;X1;Y7;K\"Acri\"\nC;X2;K\"Acri\"\nC;X3;K1\nC;X4;K\"Cripple\"\n"
    "C;X1;Y8;K\"Aam2\"\nC;X2;K\"Aam2\"\nC;X3;K1\nC;X4;K\"Anti-Magic Shell\"\n"
    "C;X1;Y9;K\"Aps2\"\nC;X2;K\"Aps2\"\nC;X3;K1\nC;X4;K\"Possession\"\n"
    "C;X1;Y10;K\"Aams\"\nC;X2;K\"Aams\"\nC;X3;K1\nC;X4;K\"Anti-magic Shield\"\n"
    "C;X1;Y11;K\"Apos\"\nC;X2;K\"Apos\"\nC;X3;K1\nC;X4;K\"Possession\"\n"
    "C;X1;Y12;K\"Ablo\"\nC;X2;K\"Ablo\"\nC;X3;K1\nC;X4;K\"Bloodlust\"\n"
    "C;X1;Y13;K\"Asta\"\nC;X2;K\"Asta\"\nC;X3;K1\nC;X4;K\"Stasis Trap\"\n"
    "C;X1;Y14;K\"Ahwd\"\nC;X2;K\"Ahwd\"\nC;X3;K1\nC;X4;K\"Healing Ward\"\n"
    "C;X1;Y15;K\"Alsh\"\nC;X2;K\"Alsh\"\nC;X3;K1\nC;X4;K\"Lightning Shield\"\n"
    "C;X1;Y16;K\"Arej\"\nC;X2;K\"Arej\"\nC;X3;K1\nC;X4;K\"Rejuvenation\"\n"
    "C;X1;Y17;K\"Abrf\"\nC;X2;K\"Abrf\"\nC;X3;K1\nC;X4;K\"Bear Form\"\n"
    "C;X1;Y18;K\"Aadm\"\nC;X2;K\"Aadm\"\nC;X3;K1\nC;X4;K\"Abolish Magic\"\n"
    "E\n";

static const char building_caster_upgrade_slk[] =
    "ID;PWXL;N;E\n"
    "B;X3;Y9;D0\n"
    "C;X1;Y1;K\"upgradeid\"\nC;X3;K\"maxlevel\"\n"
    "C;X1;Y2;K\"Rhst\"\nC;X3;K2\n"
    "C;X1;Y3;K\"Rhpt\"\nC;X3;K2\n"
    "C;X1;Y4;K\"Rune\"\nC;X3;K2\n"
    "C;X1;Y5;K\"Ruba\"\nC;X3;K2\n"
    "C;X1;Y6;K\"Rowd\"\nC;X3;K2\n"
    "C;X1;Y7;K\"Rost\"\nC;X3;K2\n"
    "C;X1;Y8;K\"Redc\"\nC;X3;K2\n"
    "C;X1;Y9;K\"Resi\"\nC;X3;K1\n"
    "E\n";

typedef struct {
    slkTestData_t *old_abilities;
    slkTestData_t *old_upgrades;
    slkTestData_t *abilities;
    slkTestData_t *upgrades;
} buildingCasterRows_t;

static buildingCasterRows_t building_install_caster_data(void) {
    buildingCasterRows_t rows = {0};
    rows.abilities = parse_slk_string(building_caster_ability_slk);
    rows.upgrades = parse_slk_string(building_caster_upgrade_slk);
    rows.old_abilities = G_SetSLKRows("AbilityData", rows.abilities);
    rows.old_upgrades = G_SetSLKRows("UpgradeData", rows.upgrades);
    return rows;
}

static void building_restore_caster_data(buildingCasterRows_t rows) {
    G_SetSLKRows("UpgradeData", rows.old_upgrades);
    G_SetSLKRows("AbilityData", rows.old_abilities);
    free_slk_rows(rows.upgrades);
    free_slk_rows(rows.abilities);
}

static slkTestData_t *building_install_upgrade_data(slkTestData_t **rows_out) {
    slkTestData_t *rows = parse_slk_string(building_upgrade_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    if (rows_out) *rows_out = rows;
    return old;
}

static void building_restore_upgrade_data(slkTestData_t *old, slkTestData_t *rows) {
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

static const char building_morph_balance_slk[] =
    "ID;PWXL;N;E\n"
    "B;X8;Y3;D0\n"
    "C;X1;Y1;K\"unitBalanceID\"\n"
    "C;X2;K\"goldcost\"\n"
    "C;X3;K\"lumbercost\"\n"
    "C;X4;K\"realHP\"\n"
    "C;X5;K\"bldtm\"\n"
    "C;X6;K\"fused\"\n"
    "C;X7;K\"fmade\"\n"
    "C;X8;K\"isbldg\"\n"
    "C;X1;Y2;K\"hbar\"\n"
    "C;X2;K100\n"
    "C;X3;K50\n"
    "C;X4;K1000\n"
    "C;X5;K60\n"
    "C;X6;K2\n"
    "C;X7;K12\n"
    "C;X8;K1\n"
    "C;X1;Y3;K\"otrb\"\n"
    "C;X2;K320\n"
    "C;X3;K210\n"
    "C;X4;K1500\n"
    "C;X5;K140\n"
    "C;X6;K3\n"
    "C;X7;K14\n"
    "C;X8;K1\n"
    "E\n";

static const char building_morph_ui_slk[] =
    "ID;PWXL;N;E\n"
    "B;X4;Y3;D0\n"
    "C;X1;Y1;K\"unitUIID\"\n"
    "C;X2;K\"isbldg\"\n"
    "C;X4;K\"file\"\n"
    "C;X1;Y2;K\"hbar\"\n"
    "C;X2;K1\n"
    "C;X4;K\"UI\\Glues\\SpriteLayers\\TopLeftPanel.mdx\"\n"
    "C;X1;Y3;K\"otrb\"\n"
    "C;X2;K1\n"
    "C;X4;K\"UI\\Glues\\SpriteLayers\\TopLeftPanel.mdx\"\n"
    "E\n";

typedef struct {
    slkTestData_t *old_balance;
    slkTestData_t *old_ui;
    slkTestData_t *balance_rows;
    slkTestData_t *ui_rows;
} buildingMorphRows_t;

static buildingMorphRows_t building_install_morph_data(void) {
    buildingMorphRows_t rows = {0};
    rows.balance_rows = parse_slk_string(building_morph_balance_slk);
    rows.ui_rows = parse_slk_string(building_morph_ui_slk);
    rows.old_balance = G_SetSLKRows("UnitBalance", rows.balance_rows);
    rows.old_ui = G_SetSLKRows("UnitUI", rows.ui_rows);
    return rows;
}

/* The upgrade footprint fixture is served through the normal game-file API so
 * G_TransformUnitType loads it through SP_SpawnUnit just like a retail row. */
#pragma pack(push, 1)
typedef struct {
    uint8_t id_length, colormap_type, image_type;
    uint16_t colormap_index, colormap_length;
    uint8_t colormap_size;
    uint16_t x_origin, y_origin, width, height;
    uint8_t pixel_size, attributes;
} building_test_tga_header_t;
#pragma pack(pop)

static handle_t building_upgrade_footprint_read(cstring_t path, uint32_t *size) {
    building_test_tga_header_t header = { .image_type = 3, .width = 16, .height = 16, .pixel_size = 8 };
    size_t const bytes = sizeof(header) + 16 * 16;
    uint8_t *data;
    if (!path || strcmp(path, "test-townhall-large.tga")) return NULL;
    data = malloc(bytes);
    if (!data) return NULL;
    memcpy(data, &header, sizeof(header));
    memset(data + sizeof(header), 0xff, 16 * 16);
    *size = (uint32_t)bytes;
    return data;
}
static bool building_upgrade_footprint_read_access(cstring_t path, gameAssetMode_t mode, gameAssetIO_t *io) {
    if (mode != GAME_ASSET_READ || !io) return false;
    io->bytes = building_upgrade_footprint_read(path, &io->size);
    return io->bytes != NULL;
}


static void building_restore_morph_data(buildingMorphRows_t rows) {
    G_SetSLKRows("UnitUI", rows.old_ui);
    G_SetSLKRows("UnitBalance", rows.old_balance);
    free_slk_rows(rows.ui_rows);
    free_slk_rows(rows.balance_rows);
}

static slkTestData_t *building_install_repair_data(slkTestData_t **rows_out) {
    slkTestData_t *rows = parse_slk_string(building_repair_slk);
    slkTestData_t *old = G_SetSLKRows("AbilityData", rows);
    if (rows_out) *rows_out = rows;
    return old;
}

static void building_restore_repair_data(slkTestData_t *old, slkTestData_t *rows) {
    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, draenei_saboteur_liquid_fire_damages_buildings_and_slows_attacks) {
    static UnitAbilities_t const saboteur_abilities = { .abilList = "Aliq" };
    slkTestData_t *rows, *old;
    edict_t *saboteur, *building;
    float health_after_hit;
    uint32_t normal_attack_interval, liquid_fire_attack_interval;

    reset_entities();
    setup_test_world();
    old = building_install_liquid_fire_slk(&rows);
    saboteur = alloc_test_unit(MAKEFOURCC('n','d','s','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    saboteur->data.UnitAbilities = (UnitAbilities_t *)&saboteur_abilities;
    saboteur->s.player = 0;
    building->s.player = PLAYER_NEUTRAL_AGGRESSIVE;
    saboteur->unit_state->attack1.type = ATK_CHAOS;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;
    building->unit_state->attack1.type = ATK_CHAOS;
    building->unit_state->attack1.cooldown = 2.0f;
    building->unit_state->attack1.damagePoint = 0.5f;
    T_EQ(G_UnitAbilityLevel(saboteur, MAKEFOURCC('A','l','i','q')), 1);

    attack_melee(building);
    normal_attack_interval = building->unit_state->attack_cooldown_end_time - G_Time();
    S_ResolveAttackHit(saboteur, building, 1);

    T_EQ(G_UnitStatusLevel(building, FS_SLKKey("Bliq")), 1);
    T_FEQ(S_CreepAttackSpeedReduction(building), 0.8f, 0.001f);
    attack_melee(building);
    liquid_fire_attack_interval = building->unit_state->attack_cooldown_end_time - G_Time();
    T_EQ(normal_attack_interval, 2000);
    T_ASSERT(liquid_fire_attack_interval >= 10000 && liquid_fire_attack_interval <= 10001);
    health_after_hit = building->health.value;
    level.time += 1000;
    unit_updatestatuses(building);
    T_FEQ(building->health.value, health_after_hit - 8.0f, 0.01f);

    building_restore_liquid_fire_slk(old, rows);
}

TEST(wc3_building, troll_batrider_liquid_fire_damages_and_disables_enemy_buildings) {
    static UnitAbilities_t const batrider_abilities = { .abilList = "Aliq" };
    slkTestData_t *rows, *old;
    edict_t *batrider, *enemy_building, *neutral_building, *friendly_building;
    float enemy_health;
    uint32_t normal_interval, slowed_interval;

    reset_entities();
    setup_test_world();
    memset(level.alliances, 0, sizeof(level.alliances));
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    old = building_install_liquid_fire_slk(&rows);
    batrider = alloc_test_unit(MAKEFOURCC('o','t','b','r'), 0, 0);
    enemy_building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    neutral_building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 128, 0);
    friendly_building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 192, 0);
    batrider->data.UnitAbilities = (UnitAbilities_t *)&batrider_abilities;
    batrider->s.player = 0;
    enemy_building->s.player = 1;
    neutral_building->s.player = PLAYER_NEUTRAL_AGGRESSIVE;
    friendly_building->s.player = 0;
    enemy_building->health.value = neutral_building->health.value =
        friendly_building->health.value = 1000.0f;
    enemy_building->health.max_value = neutral_building->health.max_value =
        friendly_building->health.max_value = 1000.0f;
    enemy_building->s.flags |= EF_BUILDING;
    neutral_building->s.flags |= EF_BUILDING;
    friendly_building->s.flags |= EF_BUILDING;
    enemy_building->targtype = neutral_building->targtype =
        friendly_building->targtype = TARG_STRUCTURE;
    enemy_building->unit_state->attack1.cooldown = 2.0f;
    enemy_building->unit_state->attack1.damagePoint = 0.5f;

    T_EQ(G_UnitAbilityLevel(batrider, MAKEFOURCC('A','l','i','q')), 1);
    attack_melee(enemy_building);
    normal_interval = enemy_building->unit_state->attack_cooldown_end_time - G_Time();
    T_EQ(G_UnitAbilityLevel(batrider, MAKEFOURCC('A','l','i','q')), 1);
    S_ResolveAttackHit(batrider, enemy_building, 1);
    S_ResolveAttackHit(batrider, neutral_building, 1);
    S_ResolveAttackHit(batrider, friendly_building, 1);

    T_EQ(G_UnitStatusLevel(enemy_building, FS_SLKKey("Bliq")), 1);
    T_EQ(G_UnitStatusLevel(neutral_building, FS_SLKKey("Bliq")), 1);
    T_EQ(G_UnitStatusLevel(friendly_building, FS_SLKKey("Bliq")), 0);
    T_FEQ(S_CreepAttackSpeedReduction(enemy_building), 0.8f, 0.001f);
    attack_melee(enemy_building);
    slowed_interval = enemy_building->unit_state->attack_cooldown_end_time - G_Time();
    T_EQ(normal_interval, 2000);
    T_ASSERT(slowed_interval >= 10000 && slowed_interval <= 10001);

    enemy_health = enemy_building->health.value;
    level.time += 1000;
    unit_updatestatuses(enemy_building);
    T_FEQ(enemy_building->health.value, enemy_health - 8.0f, 0.01f);
    level.time += 2000;
    unit_updatestatuses(enemy_building);
    T_EQ(G_UnitStatusLevel(enemy_building, FS_SLKKey("Bliq")), 0);
    T_FEQ(S_CreepAttackSpeedReduction(enemy_building), 0.0f, 0.001f);

    building_restore_liquid_fire_slk(old, rows);
}

TEST(wc3_building, troll_batrider_liquid_fire_prevents_repairing_affected_buildings) {
    static UnitAbilities_t const batrider_abilities = { .abilList = "Aliq" };
    static UnitAbilities_t const worker_abilities = { .abilList = "Aren" };
    slkTestData_t *rows, *old;
    edict_t *batrider, *worker, *building;

    reset_entities();
    setup_test_world();
    old = building_install_liquid_fire_slk(&rows);
    batrider = alloc_test_unit(MAKEFOURCC('o','t','b','r'), 0, 0);
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 128, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    batrider->data.UnitAbilities = (UnitAbilities_t *)&batrider_abilities;
    worker->data.UnitAbilities = (UnitAbilities_t *)&worker_abilities;
    batrider->s.player = 0;
    worker->s.player = building->s.player = 1;
    batrider->unit_state->attack1.type = ATK_CHAOS;
    building->health.max_value = 1000.0f;
    building->health.value = 900.0f;

    building->s.player = PLAYER_NEUTRAL_AGGRESSIVE;
    S_CreepAttackOnHit(batrider, building);
    building->s.player = worker->s.player;

    T_EQ(G_UnitStatusLevel(building, FS_SLKKey("Bliq")), 1);
    T_ASSERT(!S_RepairSmart(worker, building));
    T_NULL(worker->build);
    level.time += 3000;
    unit_updatestatuses(building);
    T_EQ(G_UnitStatusLevel(building, FS_SLKKey("Bliq")), 0);
    T_ASSERT(S_RepairSmart(worker, building));

    building_restore_liquid_fire_slk(old, rows);
}

TEST(wc3_building, tiny_structure_resolves_stock_endpoints_and_great_hall_by_race) {
    const char ability_slk[] =
        "ID;PWXL;N;EBB;Y9;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\nC;Y1;X4;K\"UnitID1\"\n"
        "C;Y2;X1;K\"AIbl\"\nC;Y2;X2;K\"AIbl\"\nC;Y2;X3;K1\nC;Y2;X4;K\"hcas\"\n"
        "C;Y3;X1;K\"AIbg\"\nC;Y3;X2;K\"AIbl\"\nC;Y3;X3;K1\nC;Y3;X4;K\"htow\"\n"
        "C;Y4;X1;K\"AIbt\"\nC;Y4;X2;K\"AIbl\"\nC;Y4;X3;K1\nC;Y4;X4;K\"hwtw\"\n"
        "C;Y5;X1;K\"AIbb\"\nC;Y5;X2;K\"AIbl\"\nC;Y5;X3;K1\nC;Y5;X4;K\"hbla\"\n"
        "C;Y6;X1;K\"AIbf\"\nC;Y6;X2;K\"AIbl\"\nC;Y6;X3;K1\nC;Y6;X4;K\"hhou\"\n"
        "C;Y7;X1;K\"AIbr\"\nC;Y7;X2;K\"AIbl\"\nC;Y7;X3;K1\nC;Y7;X4;K\"hlum\"\n"
        "C;Y8;X1;K\"AIbs\"\nC;Y8;X2;K\"AIbl\"\nC;Y8;X3;K1\nC;Y8;X4;K\"hbar\"\n"
        "C;Y9;X1;K\"AIbh\"\nC;Y9;X2;K\"AIbl\"\nC;Y9;X3;K1\nC;Y9;X4;K\"halt\"\nE\n";
    const char missing_unit_id_slk[] =
        "ID;PWXL;N;EBB;Y2;X3\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y2;X1;K\"AIbg\"\nC;Y2;X2;K\"AIbl\"\nC;Y2;X3;K1\nE\n";
    uint32_t const great_hall = MAKEFOURCC('A','I','b','g');
    uint32_t const great_hall_races[] = {
        MAKEFOURCC('h','t','o','w'), MAKEFOURCC('o','g','r','e'),
        MAKEFOURCC('u','n','p','l'), MAKEFOURCC('e','t','o','l')
    };
    uint32_t const races[] = {
        kPlayerRaceHuman, kPlayerRaceOrc, kPlayerRaceUndead, kPlayerRaceNightElf
    };
    uint32_t const codes[] = {
        MAKEFOURCC('A','I','b','l'), MAKEFOURCC('A','I','b','t'),
        MAKEFOURCC('A','I','b','b'), MAKEFOURCC('A','I','b','f'),
        MAKEFOURCC('A','I','b','r'), MAKEFOURCC('A','I','b','s'),
        MAKEFOURCC('A','I','b','h')
    };
    uint32_t const structures[] = {
        MAKEFOURCC('h','c','a','s'), MAKEFOURCC('h','w','t','w'),
        MAKEFOURCC('h','b','l','a'), MAKEFOURCC('h','h','o','u'),
        MAKEFOURCC('h','l','u','m'), MAKEFOURCC('h','b','a','r'),
        MAKEFOURCC('h','a','l','t')
    };
    slkTestData_t *rows, *old;
    slkTestData_t *missing_rows, *saved_rows;
    edict_t *caster;

    setup_test_world();
    rows = parse_slk_string(ability_slk);
    old = G_SetSLKRows("AbilityData", rows);
    caster = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0.0f, 0.0f);
    caster->s.player = 0;
    for (uint32_t race = 0; race < sizeof(races) / sizeof(races[0]); race++) {
        game.clients[0].ps.race = races[race];
        T_EQ(S_TinyStructureUnitId(caster, great_hall, 1), great_hall_races[race]);
        T_EQ(S_TinyStructureUnitId(caster, codes[0], 1), structures[0]);
    }
    for (uint32_t i = 1; i < sizeof(codes) / sizeof(codes[0]); i++)
        T_EQ(S_TinyStructureUnitId(caster, codes[i], 1), structures[i]);

    /* Missing authored endpoints stay unresolved; race handling must not
     * silently invent a building type. */
    missing_rows = parse_slk_string(missing_unit_id_slk);
    saved_rows = G_SetSLKRows("AbilityData", missing_rows);
    T_EQ(S_TinyStructureUnitId(caster, great_hall, 1), 0);
    G_SetSLKRows("AbilityData", saved_rows);
    free_slk_rows(missing_rows);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, hud_texture_paths_are_authored_per_recipient) {
    stbIniCache_t old = game.config.theme, custom = {0};
    gameClient_t *previous = ui_current_client;
    gameClient_t client = { .ps.race = kPlayerRaceHuman };
    int (*old_index)(cstring_t) = game_test_media.ImageIndex;
    PATHSTR old_key, old_name;
    bool old_dec = hud.image_decorated[1];
    strcpy(old_key, hud.image_key[1]); strcpy(old_name, hud.image_name[1]);
    T_ASSERT(Stb_IniCacheLoad(&custom, "TestData\\HudSkin.txt"));
    game.config.theme = custom; game_test_media.ImageIndex = building_test_image_index;
    hud.image_key[1][0] = 0; UI_SetCurrentClient(&client);
    uint32_t image = UI_LoadTexture("Background", true);
    T_STREQ(building_image_path, "Human.blp");
    T_EQ(UI_LiveImage(image), 1); T_STREQ(building_image_path, "Human.blp");
    T_STREQ(hud.image_key[image], "Background");
    client.ps.race = kPlayerRaceOrc;
    T_EQ(UI_LiveImage(image), 1); T_STREQ(building_image_path, "Orc.blp");
    UI_SetCurrentClient(NULL);
    T_EQ(UI_LiveImage(image), 1); T_STREQ(building_image_path, "Default.blp");
    T_STREQ(UI_ThemeImagePath("ConsoleTexture05"), "Custom05.blp");
    T_STREQ(UI_ThemeImagePath("ConsoleTexture06"), "Custom06.blp");
    T_STREQ(UI_ThemeImagePath("UI\\Textures\\fixed.blp"), "UI\\Textures\\fixed.blp");
    strcpy(hud.image_key[1], old_key); strcpy(hud.image_name[1], old_name); hud.image_decorated[1] = old_dec;
    UI_SetCurrentClient(previous); game_test_media.ImageIndex = old_index; game.config.theme = old; Stb_IniCacheFree(&custom);
}

TEST(wc3_building, construction_and_upgrade_keep_progress_queue_transport) {
    gameClient_t *client = &game.clients[0];
    edict_t *building;
    UnitBalance_t balance;
    umove_t birth = { .animation = "birth", .think = ai_birth };
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;

    setup_test_world();
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    balance = *building->data.UnitBalance;
    balance.buildTime = 100;
    building->data.UnitBalance = &balance;
    building->s.player = client->ps.number;
    building->build = building;
    G_AddConstruction(building);
    building->currentmove = &birth;
    building->health.value = building->health.max_value * 0.5f;
    gi.Write = building_queue_capture_write;
    game_test_media.ImageIndex = building_test_image_index;

    /* The active construction hides queue slots but must still publish the
     * FT_BUILDQUEUE payload that drives the client progress bar. */
    building_queue_frame_count = 0;
    UI_WriteStart(LAYER_INFOPANEL);
    UI_WriteBuildQueue(building, client);
    T_EQ(building_queue_frame_count, 1);
    T_EQ(building_queue_numitems, 1);
    T_ASSERT(building_queue_buildtimer != 0);
    T_ASSERT(building_queue_endtime > building_queue_starttime);

    building->build = NULL;
    G_FreeConstruction(building);
    building->currentmove = NULL;
    G_AddResearch(building);
    G_GetResearch(building)->upgrade = building->class_id;
    G_GetResearch(building)->duration = 100.0f;
    G_GetResearch(building)->progress = 50.0f;

    /* In-place upgrades use the same transport even though their waiting
     * queue backdrop is hidden. */
    building_queue_frame_count = 0;
    UI_WriteStart(LAYER_INFOPANEL);
    UI_WriteBuildQueue(building, client);
    T_EQ(building_queue_frame_count, 1);
    T_EQ(building_queue_numitems, 1);
    T_ASSERT(building_queue_buildtimer != 0);
    T_ASSERT(building_queue_endtime > building_queue_starttime);

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, selected_building_rebuilds_info_panel_for_construction_and_upgrade) {
    gameClient_t *client = &game.clients[0];
    edict_t *player = &g_edicts[0];
    edict_t *building;
    UnitBalance_t balance;
    umove_t birth = { .animation = "birth", .think = ai_birth };
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;

    reset_entities();
    setup_test_world();
    player->client = client;
    client->connected = true;
    client->ps.number = 0;
    building = alloc_test_unit(MAKEFOURCC('h', 'b', 'a', 'r'), 0, 0);
    balance = *building->data.UnitBalance;
    balance.isBuilding = true;
    balance.buildTime = 100;
    building->data.UnitBalance = &balance;
    building->s.player = client->ps.number;
    G_SelectEntity(client, building);

    /* This is the cache state of an ordinary selected-unit panel immediately
     * before the selected building enters construction. */
    client->infopanel.entity = building->s.number;
    client->infopanel.count = (int32_t)building->health.value;
    client->infopanel.xp = 0;
    building->build = building;
    G_AddConstruction(building);
    building->currentmove = &birth;
    G_InvalidateUnitInfoPanel(building);
    T_ASSERT(G_GetMainSelectedUnit(client) == building);
    T_ASSERT(UI_TestUsesBuildingQueuePanel(client, building));

    building_queue_frame_count = 0;
    gi.Write = building_queue_capture_write;
    gi.unicast = building_test_unicast;
    game_test_media.ImageIndex = building_test_image_index;
    G_RefreshInfoPanel(player);
    T_EQ(building_queue_frame_count, 1);

    building->build = NULL;
    G_FreeConstruction(building);
    building->currentmove = NULL;
    G_AddResearch(building);
    G_GetResearch(building)->upgrade = building->class_id;
    G_GetResearch(building)->duration = 100.0f;
    G_GetResearch(building)->progress = 50.0f;
    G_InvalidateUnitInfoPanel(building);

    building_queue_frame_count = 0;
    G_RefreshInfoPanel(player);
    T_EQ(building_queue_frame_count, 1);

    gi.Write = old_write;
    gi.unicast = old_unicast;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, unsummoning_refreshes_training_queue_progress_panel) {
    gameClient_t *client = &game.clients[0];
    edict_t *player = &g_edicts[0];
    edict_t *building;
    edict_t *trainee;
    UnitBalance_t balance;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;

    reset_entities();
    setup_test_world();
    player->client = client;
    client->connected = true;
    client->ps.number = 0;
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    trainee = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    balance = *building->data.UnitBalance;
    balance.isBuilding = true;
    balance.buildTime = 100;
    building->data.UnitBalance = &balance;
    building->s.player = trainee->s.player = client->ps.number;
    building->build = trainee;
    G_SetUnitFlag(trainee, UNIT_FLAG_TRAINING, true);
    G_AddFood(trainee);
    G_GetFood(trainee)->used = 1;
    trainee->health.max_value = 100.0f;
    trainee->health.value = 50.0f;
    building->unit_state->statuses[0] = (heroabilitystatus_t){
        .code = MAKEFOURCC('B','u','n','s'), .level = 1 };
    G_SelectEntity(client, building);
    client->infopanel.entity = 0;
    client->infopanel.count = -1;

    building_queue_frame_count = 0;
    gi.Write = building_queue_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    G_RefreshInfoPanel(player);
    T_EQ(building_queue_frame_count, 1);
    level.time += 1000;
    G_RefreshInfoPanel(player);
    T_EQ(building_queue_frame_count, 2);
    T_ASSERT(building_queue_endtime > building_queue_starttime);

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, freezing_breath_attack_pauses_enemy_production_for_authored_duration) {
    static UnitAbilities_t frost_wyrm_abilities = { .abilList = "Afrz" };
    static char const ability_slk[] =
        "ID;PWXL;N;EBB;Y2;X4\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\n"
        "C;Y1;X3;K\"Dur1\"\nC;Y1;X4;K\"BuffID1\"\n"
        "C;Y2;X1;K\"Afrz\"\nC;Y2;X2;K\"Afrz\"\n"
        "C;Y2;X3;K\"5\"\nC;Y2;X4;K\"Bfrz\"\nE\n";
    static char const buff_slk[] =
        "ID;PWXL;N;EBB;Y2;X3\n"
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"TargetArt\"\nC;Y1;X3;K\"EffectArt\"\n"
        "C;Y2;X1;K\"Bfrz\"\nC;Y2;X2;K\"TestUI\\\\Models\\\\freezing-breath-target.mdx\"\nE\n";
    static char const buff_config[] =
        "[Bfrz]\nTargetArt=TestUI\\Models\\freezing-breath-target.mdx\n";
    slkTestData_t *rows, *old;
    slkTestData_t *buff_rows, *old_buff;
    edict_t *attacker, *building, *trainee, *target_effect = NULL;
    gameClient_t *enemy_client;
    UnitBalance_t trainee_balance = { .buildTime = 100, .foodUsed = 0 };
    heroabilitystatus_t *frozen;
    int (*old_model_index)(cstring_t) = game_test_media.ModelIndex;

    reset_entities(); setup_test_world();
    rows = parse_slk_string(ability_slk);
    old = G_SetSLKRows("AbilityData", rows);
    buff_rows = parse_slk_string(buff_slk);
    old_buff = G_SetSLKRows("AbilityBuffData", buff_rows);
    T_ASSERT(G_TestPushAbilityConfig(buff_config));
    game_test_media.ModelIndex = building_test_image_index;
    enemy_client = &game.clients[1];
    enemy_client->connected = true;
    enemy_client->ps.number = 1;
    enemy_client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    memset(level.alliances, 0, sizeof(level.alliances));
    attacker = alloc_test_unit(MAKEFOURCC('u','u','f','w'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    trainee = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    attacker->data.UnitAbilities = &frost_wyrm_abilities;
    attacker->s.player = 0;
    building->s.player = trainee->s.player = 1;
    building->s.flags |= EF_BUILDING;
    building->svflags |= SVF_MONSTER;
    building->health.value = building->health.max_value = 1000.0f;
    building->build = trainee;
    trainee->data.UnitBalance = &trainee_balance;
    trainee->health.value = 25.0f;
    trainee->health.max_value = 100.0f;
    G_SetUnitFlag(trainee, UNIT_FLAG_TRAINING, true);

    T_EQ(G_UnitAbilityLevel(attacker, MAKEFOURCC('A','f','r','z')), 1u);
    T_FEQ(S_SpellDuration(MAKEFOURCC('A','f','r','z'), 1, false), 5.0f, 0.001f);
    T_STREQ(S_SpellBuffId(MAKEFOURCC('A','f','r','z'), 1), "Bfrz");
    T_ASSERT(S_SpellIsEnemy(attacker, building));
    S_ResolveAttackHit(attacker, building, 10);
    T_ASSERT(building->health.value < 1000.0f);
    T_NULL(unit_findstatus(building, MAKEFOURCC('B','f','r','z')));
    T_ASSERT(!S_UnitIsFreezingBreathFrozen(building));

    G_SetPlayerTechResearched(&game.clients[0], MAKEFOURCC('R','u','f','b'), 1);
    S_ResolveAttackHit(attacker, building, 10);
    frozen = unit_findstatus(building, MAKEFOURCC('B','f','r','z'));
    T_NOT_NULL(frozen);
    T_EQ(frozen ? frozen->timestamp : 0u, G_Time() + 5000u);
    T_ASSERT(S_UnitIsFreezingBreathFrozen(building));
    FILTER_EDICTS(effect, effect->inuse && effect->goalentity == building && effect->s.model)
        target_effect = effect;
    T_NOT_NULL(target_effect);
    if (target_effect) T_STREQ(building_image_path, "TestUI\\Models\\freezing-breath-target.mdx");

    ai_train_build(building);
    T_FEQ(trainee->health.value, 25.0f, 0.001f);

    level.time += 5000;
    unit_updatestatuses(building);
    T_ASSERT(!S_UnitIsFreezingBreathFrozen(building));
    ai_train_build(building);
    T_ASSERT(trainee->health.value > 25.0f);

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
    G_SetSLKRows("AbilityBuffData", old_buff);
    free_slk_rows(buff_rows);
    G_TestPopAbilityConfig();
    game_test_media.ModelIndex = old_model_index;
}

TEST(wc3_building, freezing_breath_indicator_is_disabled_until_researched) {
    static UnitAbilities_t const abilities = { .abilList = "Afrz" };
    static UnitBalance_t const balance = { .upgrades = "" };
    gameClient_t *client;
    edict_t *wyrm;
    gameCommandButton_t buttons[16], freezing_breath;
    uint8_t count;
    playerTechState_t old_tech[MAX_PLAYER_TECH_STATE];
    uint32_t const research = MAKEFOURCC('R','u','f','b');
    cstring_t (*previous_cvar)(cstring_t, cstring_t) = gi.CvarString;
    cstring_t (*test_cvar)(cstring_t, cstring_t) = NULL;
    static cstring_t const ability_config =
        "[Afrz]\nArt=ReplaceableTextures\\CommandButtons\\BTNFrostWyrm.blp\n"
        "Buttonpos=0,2\nTip=Freezing Breath\nUbertip=Halts enemy buildings.\n"
        "[Rufb]\nName=Freezing Breath\nTip=Research Freezing |cffffcc00B|rreath\n";

    reset_entities(); setup_test_world();
    client = &game.clients[0]; client->ps.number = 0;
    memcpy(old_tech, client->tech, sizeof(old_tech));
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, research, 1);
    wyrm = alloc_test_unit(MAKEFOURCC('u','u','f','w'), 64, 64);
    wyrm->s.player = 0;
    wyrm->data.UnitAbilities = &abilities;
    wyrm->data.UnitBalance = &balance;
    T_ASSERT(G_TestPushAbilityConfig(ability_config));

    test_cvar = building_freezing_breath_roc_cvar;
    gi.CvarString = test_cvar;
    count = G_GetCommandButtons(wyrm, buttons, 16);
    T_ASSERT(!building_find_command(buttons, count, "Afrz", NULL));
    test_cvar = building_freezing_breath_tft_cvar;
    gi.CvarString = test_cvar;
    count = G_GetCommandButtons(wyrm, buttons, 16);
    T_ASSERT(building_find_command(buttons, count, "Afrz", &freezing_breath));
    T_ASSERT(freezing_breath.indicator && freezing_breath.disabled &&
             freezing_breath.indicator_dimmed);
    T_NOT_NULL(strstr(freezing_breath.ubertip, "Requires:"));
    T_NOT_NULL(strstr(freezing_breath.ubertip, "Freezing Breath"));
    T_NOT_NULL(strstr(freezing_breath.ubertip, " - Freezing Breath|r"));

    G_SetPlayerTechResearched(client, research, 1);
    count = G_GetCommandButtons(wyrm, buttons, 16);
    T_ASSERT(building_find_command(buttons, count, "Afrz", &freezing_breath));
    T_ASSERT(freezing_breath.indicator && !freezing_breath.disabled &&
             !freezing_breath.indicator_dimmed);
    T_ASSERT(!strstr(freezing_breath.ubertip, "Requires:"));

    memcpy(client->tech, old_tech, sizeof(old_tech));
    gi.CvarString = previous_cvar;
    G_TestPopAbilityConfig();
}

TEST(wc3_building, demolisher_burning_oil_indicator_is_disabled_until_researched) {
    static UnitAbilities_t const abilities = { .abilList = "Abof" };
    static UnitBalance_t const balance = { .upgrades = "Robf" };
    static cstring_t const ability_config =
        "[Abof]\nArt=ReplaceableTextures\\PassiveButtons\\PASBTNFireRocks.blp\n"
        "Buttonpos=0,2\nTip=Burning Oil\nUbertip=Burns enemy units that cross the impact area.\n"
        "[Robf]\nName=Burning Oil\nTip=Research Burning Oil\n";
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *owner;
    edict_t *demolisher;
    gameCommandButton_t buttons[16], oil;
    uint8_t count;
    playerTechState_t old_tech[MAX_PLAYER_TECH_STATE];
    uint32_t const research = MAKEFOURCC('R','o','b','f');

    reset_entities(); setup_test_world();
    owner = &game.clients[0]; owner->ps.number = 0;
    memcpy(old_tech, owner->tech, sizeof(old_tech)); memset(owner->tech, 0, sizeof(owner->tech));
    G_SetPlayerTechMaxAllowed(owner, research, 1);
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    gi.CvarString = building_freezing_breath_roc_cvar;
    demolisher = alloc_test_unit(MAKEFOURCC('o','c','a','t'), 64, 64);
    demolisher->s.player = 0; demolisher->data.UnitAbilities = (UnitAbilities_t *)&abilities;
    demolisher->data.UnitBalance = (UnitBalance_t *)&balance;
    count = G_GetCommandButtons(demolisher, buttons, 16);
    T_ASSERT(!building_find_command(buttons, count, "Abof", NULL));

    gi.CvarString = building_freezing_breath_tft_cvar;
    count = G_GetCommandButtons(demolisher, buttons, 16);
    T_ASSERT(building_find_command(buttons, count, "Abof", &oil));
    T_ASSERT(oil.indicator && oil.disabled && oil.indicator_dimmed);
    T_NOT_NULL(strstr(oil.ubertip, "Requires:"));
    T_NOT_NULL(strstr(oil.ubertip, "Burning Oil"));

    G_SetPlayerTechResearched(owner, research, 1);
    count = G_GetCommandButtons(demolisher, buttons, 16);
    T_ASSERT(building_find_command(buttons, count, "Abof", &oil));
    T_ASSERT(oil.indicator && !oil.disabled && !oil.indicator_dimmed);
    T_ASSERT(!strstr(oil.ubertip, "Requires:"));

    memcpy(owner->tech, old_tech, sizeof(old_tech));
    gi.CvarString = old_cvar;
    G_TestPopAbilityConfig();
}

TEST(wc3_building, player_tech_state_tracks_max_and_researched_levels) {
    gameClient_t *client = &game.clients[0];
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    T_EQ(G_GetPlayerTechMaxAllowed(client, barracks), -1);
    T_EQ(G_GetPlayerTechResearchedLevel(client, barracks), 0);

    G_SetPlayerTechMaxAllowed(client, barracks, 2);
    G_SetPlayerTechResearched(client, barracks, 1);
    G_AddPlayerTechResearched(client, barracks, 2);

    T_EQ(G_GetPlayerTechMaxAllowed(client, barracks), 2);
    T_EQ(G_GetPlayerTechResearchedLevel(client, barracks), 3);
    T_ASSERT(client->commands_dirty);

    G_SetPlayerTechMaxAllowed(client, barracks, -1);
    T_EQ(G_GetPlayerTechMaxAllowed(client, barracks), -1);
}

TEST(wc3_building, building_upgrade_uses_relative_unit_costs_and_cancel_restores_state) {
    gameClient_t *client = &game.clients[0];
    uint32_t const source_id = MAKEFOURCC('h','b','a','r');
    uint32_t const target_id = MAKEFOURCC('o','t','r','b');
    UnitProfile_t profile = { .upgrade = "otrb" };
    buildingMorphRows_t rows;
    edict_t *building;
    int32_t gold = 0, lumber = 0, food = 0;
    char reason[128];
    buildingUpgradeCommandParams_t params;

    setup_test_world();
    rows = building_install_morph_data();
    building = alloc_test_unit(source_id, 0, 0);
    building->data.UnitProfile = &profile;
    building->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 10;
    G_SetUnitFoodUsed(building, 2);
    G_SetUnitFoodMade(building, 12);
    memset(client->tech, 0, sizeof(client->tech));
    level.events.read = level.events.write = 0;

    G_GetBuildingUpgradeCosts(&(buildingUpgradeCostParams_t){
        .building = building, .unit_id = target_id, .gold = &gold, .lumber = &lumber, .food = &food });
    T_EQ(gold, 220);
    T_EQ(lumber, 160);
    T_EQ(food, 1);
    params = (buildingUpgradeCommandParams_t){
        .client = client, .producer = building, .unit_id = target_id, .reason = reason, .reason_size = sizeof(reason) };
    T_EQ(G_GetBuildingUpgradeCommandState(&params), BUILD_COMMAND_AVAILABLE);

    T_ASSERT(!UI_TestUsesBuildingQueuePanel(client, building));
    T_ASSERT(G_StartBuildingUpgrade(building, target_id));
    T_ASSERT(G_BuildingUpgradeActive(building));
    T_ASSERT(UI_TestUsesBuildingQueuePanel(client, building));
    T_EQ(building->class_id, source_id);
    T_EQ(G_GetResearch(building)->upgrade, target_id);
    T_FEQ(G_GetResearch(building)->duration, 140.0f, 0.001f);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 280);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 340);
    T_EQ(G_GetFood(building)->used, 3);
    T_EQ(G_GetPlayerTechInProgress(client, target_id), 1);
    T_ASSERT(building->aiflags & AI_HOLD_FRAME);
    T_EQ(level.events.write, 2);
    T_EQ(level.events.queue[0].type, EVENT_PLAYER_UNIT_UPGRADE_START);
    T_EQ(level.events.queue[1].type, EVENT_UNIT_UPGRADE_START);

    T_ASSERT(G_CancelBuildingUpgrade(building));
    T_ASSERT(!G_BuildingUpgradeActive(building));
    T_ASSERT(!UI_TestUsesBuildingQueuePanel(client, building));
    T_EQ(building->class_id, source_id);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 500);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 500);
    T_EQ(G_GetFood(building)->used, 2);
    T_EQ(G_GetPlayerTechInProgress(client, target_id), 0);
    T_ASSERT(!(building->aiflags & AI_HOLD_FRAME));
    T_EQ(level.events.write, 4);
    T_EQ(level.events.queue[2].type, EVENT_PLAYER_UNIT_UPGRADE_CANCEL);
    T_EQ(level.events.queue[3].type, EVENT_UNIT_UPGRADE_CANCEL);

    building_restore_morph_data(rows);
}

TEST(wc3_building, instant_build_cheat_completes_building_upgrade_on_next_frame) {
    gameClient_t *client = &game.clients[0];
    uint32_t const source_id = MAKEFOURCC('h','b','a','r');
    uint32_t const target_id = MAKEFOURCC('o','t','r','b');
    UnitProfile_t profile = { .upgrade = "otrb" };
    buildingMorphRows_t rows;
    edict_t *building;

    setup_test_world();
    rows = building_install_morph_data();
    building = alloc_test_unit(source_id, 64, 64);
    building->data.UnitProfile = &profile;
    building->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    client->cheat_instant_build = true;
    memset(client->tech, 0, sizeof(client->tech));

    T_ASSERT(G_StartBuildingUpgrade(building, target_id));
    T_ASSERT(G_BuildingUpgradeActive(building));
    T_FEQ(G_GetResearch(building)->progress, 0.0f, 0.001f);

    G_RunBuildingUpgradeFrame(building);

    T_ASSERT(!G_BuildingUpgradeActive(building));
    T_EQ(building->class_id, target_id);
    T_EQ(G_GetPlayerTechInProgress(client, target_id), 0);

    client->cheat_instant_build = false;
    building_restore_morph_data(rows);
}

TEST(wc3_building, building_upgrade_completion_morphs_in_place_and_preserves_health_ratio) {
    gameClient_t *client = &game.clients[0];
    uint32_t const source_id = MAKEFOURCC('h','b','a','r');
    uint32_t const target_id = MAKEFOURCC('o','t','r','b');
    UnitProfile_t profile = { .upgrade = "otrb" };
    buildingMorphRows_t rows;
    edict_t *building;
    edict_t *identity;

    setup_test_world();
    rows = building_install_morph_data();
    building = alloc_test_unit(source_id, 64, 64);
    identity = building;
    building->data.UnitProfile = &profile;
    building->s.player = client->ps.number;
    building->health.value = 500.0f;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    G_SetUnitFoodUsed(building, 2);
    G_SetUnitFoodMade(building, 12);
    memset(client->tech, 0, sizeof(client->tech));
    level.events.read = level.events.write = 0;

    T_ASSERT(G_StartBuildingUpgrade(building, target_id));
    G_AddResearch(building);
    G_GetResearch(building)->progress = G_GetResearch(building)->duration;
    G_RunBuildingUpgradeFrame(building);

    T_ASSERT(building == identity);
    T_ASSERT(!G_BuildingUpgradeActive(building));
    T_EQ(building->class_id, target_id);
    T_FEQ(building->health.max_value, 1500.0f, 0.001f);
    T_FEQ(building->health.value, 750.0f, 0.001f);
    T_EQ(G_GetFood(building)->used, 3);
    T_EQ(G_GetFood(building)->made, 14);
    T_EQ(G_GetPlayerTechInProgress(client, target_id), 0);
    T_EQ(G_GetPlayerTechCountValue(client, target_id), 1);
    T_EQ(level.events.write, 4);
    T_EQ(level.events.queue[2].type, EVENT_PLAYER_UNIT_UPGRADE_FINISH);
    T_EQ(level.events.queue[3].type, EVENT_UNIT_UPGRADE_FINISH);

    building_restore_morph_data(rows);
}

/* When an upgrade grows the authored pathing footprint, multiple adjacent
 * units must get distinct legal exits after the in-place morph. */
TEST(wc3_building, building_upgrade_growth_displaces_multiple_occupants) {
    gameClient_t *client = &game.clients[0];
    uint32_t const source_id = MAKEFOURCC('h','b','a','r');
    uint32_t const target_id = MAKEFOURCC('o','t','r','b');
    static UnitProfile_t const profile = { .upgrade = "otrb" };
    static uint8_t pathmap[128 * 128];
    static const char unit_data_slk[] =
        "ID;PWXL;N;EBB;Y3;X2\n"
        "C;Y1;X1;K\"unitID\"\nC;Y1;X2;K\"pathTex\"\n"
        "C;Y2;X1;K\"otrb\"\nC;Y2;X2;K\"test-townhall-large.tga\"\n"
        "C;Y3;X1;K\"hfoo\"\nE\n";
    __typeof__(gi.AccessAsset) old_read_file = gi.AccessAsset;
    buildingMorphRows_t morph_rows;
    slkTestData_t *unit_rows, *old_unit_rows;
    edict_t *building, *units[4], *flyer;
    vec2_t const positions[4] = { { 40, 0 }, { -40, 0 }, { 0, 40 }, { 0, -40 } };

    setup_test_world();
    memset(pathmap, 0, sizeof(pathmap));
    setup_test_pathmap(128, 128, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = { -2048.0f, -2048.0f },
                                  .max = { 2048.0f, 2048.0f }));
    morph_rows = building_install_morph_data();
    unit_rows = parse_slk_string(unit_data_slk);
    old_unit_rows = G_SetSLKRows("UnitData", unit_rows);
    gi.AccessAsset = building_upgrade_footprint_read_access;

    building = alloc_test_unit(source_id, 0, 0);
    building->data.UnitProfile = &profile;
    building->s.player = client->ps.number;
    building->health.value = building->health.max_value = 1000.0f;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    memset(client->tech, 0, sizeof(client->tech));

    FOR_LOOP(i, 4) {
        units[i] = alloc_test_unit(MAKEFOURCC('h','f','o','o'), positions[i].x, positions[i].y);
        units[i]->s.player = client->ps.number;
        units[i]->svflags |= SVF_MONSTER;
        units[i]->s.model = 1;
        units[i]->movetype = MOVETYPE_STEP;
        units[i]->collision = 16.0f;
        gi.LinkEntity(units[i]);
    }
    flyer = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    flyer->svflags |= SVF_MONSTER;
    flyer->movetype = MOVETYPE_STEP;
    flyer->aiflags |= AI_FLYING;
    flyer->collision = 16.0f;
    gi.LinkEntity(flyer);
    gi.LinkEntity(building);
    CM_BakeStaticObstacles();

    T_ASSERT(G_StartBuildingUpgrade(building, target_id));
    G_GetResearch(building)->progress = G_GetResearch(building)->duration;
    G_RunBuildingUpgradeFrame(building);
    T_EQ(building->class_id, target_id);
    /* A ground footprint must not teleport units in the air collision layer. */
    T_FEQ(flyer->s.origin2.x, 0.0f, 0.001f);
    T_FEQ(flyer->s.origin2.y, 0.0f, 0.001f);
    FOR_LOOP(i, 4) {
        T_ASSERT(CM_DistanceToPathingFootprint(building, &units[i]->s.origin2) >= units[i]->collision);
        FOR_LOOP(j, i) {
            T_ASSERT(Vector2_distance(&units[i]->s.origin2, &units[j]->s.origin2) >=
                     units[i]->collision + units[j]->collision);
        }
    }

    if (building->pathtex) {
        gi.MemFree(building->pathtex);
        building->pathtex = NULL;
    }
    gi.AccessAsset = old_read_file;
    G_SetSLKRows("UnitData", old_unit_rows);
    free_slk_rows(unit_rows);
    building_restore_morph_data(morph_rows);
}

TEST(wc3_building, research_state_uses_upgrade_cost_progression_and_player_lock) {
    gameClient_t *client = &game.clients[0];
    edict_t *producer = alloc_test_unit(MAKEFOURCC('h','b','l','a'), 0, 0);
    UnitProfile_t profile = { .researches = "Rhme" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const upgrade = MAKEFOURCC('R','h','m','e');
    int32_t next_level = 0;
    char reason[128];

    memset(client->tech, 0, sizeof(client->tech));
    producer->data.UnitProfile = &profile;
    producer->s.flags |= EF_BUILDING;
    producer->runtime.flags |= UNIT_BALANCE_BUILDING;
    producer->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;

    T_EQ(G_GetResearchCommandState(client, producer, upgrade, &next_level, reason, sizeof(reason)),
         BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 1);
    T_EQ(G_UpgradeGoldCost(upgrade, 1), 100);
    T_EQ(G_UpgradeLumberCost(upgrade, 1), 50);
    T_FEQ(G_UpgradeResearchTime(upgrade, 1), 60.0f, 0.001f);
    T_EQ(G_UpgradeData(upgrade)->effect[0], MAKEFOURCC('r','a','t','d'));
    T_EQ(G_UpgradeData(upgrade)->effectCode[0], MAKEFOURCC('h','f','o','o'));

    G_SetPlayerTechResearched(client, upgrade, 1);
    T_EQ(G_GetResearchCommandState(client, producer, upgrade, &next_level, reason, sizeof(reason)),
         BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 2);
    T_EQ(G_UpgradeGoldCost(upgrade, 2), 175);
    T_EQ(G_UpgradeLumberCost(upgrade, 2), 175);
    T_FEQ(G_UpgradeResearchTime(upgrade, 2), 75.0f, 0.001f);

    G_AddPlayerTechInProgress(client, upgrade, 1);
    T_EQ(G_GetResearchCommandState(client, producer, upgrade, &next_level, reason, sizeof(reason)),
         BUILD_COMMAND_HIDDEN);
    G_AddPlayerTechInProgress(client, upgrade, -1);

    G_SetPlayerTechResearched(client, upgrade, 3);
    T_EQ(G_GetResearchCommandState(client, producer, upgrade, &next_level, reason, sizeof(reason)),
         BUILD_COMMAND_HIDDEN);

    G_SetPlayerTechResearched(client, upgrade, 0);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, research_tooltip_formats_next_level_resource_costs) {
    gameClient_t *client = &game.clients[0];
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const upgrade = MAKEFOURCC('R','h','m','e');
    char tooltip[1024];
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;

    memset(client->tech, 0, sizeof(client->tech));
    game_test_media.ImageIndex = building_test_image_index;
    UI_SetCurrentClient(client);

    UI_FormatTooltip("Rhme", "Iron Forged Swords", "Upgrade melee damage.", 0,
                     tooltip, sizeof(tooltip));
    T_NOT_NULL(strstr(tooltip, "<Icon,1> 100   <Icon,1> 50   "));

    G_SetPlayerTechResearched(client, upgrade, 1);
    UI_FormatTooltip("Rhme", "Steel Forged Swords", "Upgrade melee damage.", 0,
                     tooltip, sizeof(tooltip));
    /* Level 2 is 175 gold / 175 lumber in the fixture; both values must
     * follow the requested player's researched level rather than UnitBalance
     * or a global default. */
    T_EQ(G_UpgradeLumberCost(upgrade, 2), 175);
    T_NOT_NULL(strstr(tooltip, "<Icon,1> 175   <Icon,1> 175   "));

    UI_SetCurrentClient(NULL);
    game_test_media.ImageIndex = old_image_index;
    G_SetPlayerTechResearched(client, upgrade, 0);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, queued_research_charges_locks_and_cancel_refunds) {
    gameClient_t *client = &game.clients[0];
    edict_t *producer = alloc_test_unit(MAKEFOURCC('h','b','l','a'), 0, 0);
    UnitProfile_t profile = { .researches = "Rhme" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const upgrade = MAKEFOURCC('R','h','m','e');

    memset(client->tech, 0, sizeof(client->tech));
    producer->data.UnitProfile = &profile;
    producer->s.flags |= EF_BUILDING;
    producer->runtime.flags |= UNIT_BALANCE_BUILDING;
    producer->s.player = client->ps.number;
    producer->stand = building_test_stand;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 500;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 500;

    T_ASSERT(G_QueueResearch(producer, upgrade));
    T_NOT_NULL(producer->build);
    T_ASSERT(G_GetResearch(producer->build)->upgrade != 0);
    T_EQ(G_GetResearch(producer->build)->upgrade, upgrade);
    T_EQ(G_GetResearch(producer->build)->level, 1);
    T_EQ(G_GetPlayerTechInProgress(client, upgrade), 1);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 400);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 450);

    T_ASSERT(G_CancelTrainingQueueItem(producer, 0, true));
    T_NULL(producer->build);
    T_EQ(G_GetPlayerTechInProgress(client, upgrade), 0);
    T_EQ(G_GetPlayerTechResearchedLevel(client, upgrade), 0);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 500);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 500);

    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, production_uses_work_animation) {
    edict_t *producer;

    setup_test_world();
    producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);

    TrainSetBuildMove(producer);

    T_NOT_NULL(producer->currentmove);
    T_STREQ(producer->currentmove->animation, "stand work");
}

TEST(wc3_building, instant_build_cheat_completes_research_on_next_tick) {
    gameClient_t *client = &game.clients[0];
    edict_t *producer;
    UnitProfile_t profile = { .researches = "Rhme" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old;
    uint32_t const upgrade = MAKEFOURCC('R','h','m','e');

    setup_test_world();
    producer = alloc_test_unit(MAKEFOURCC('h','b','l','a'), 0, 0);
    producer->s.flags |= EF_BUILDING;
    producer->runtime.flags |= UNIT_BALANCE_BUILDING;
    old = building_install_upgrade_data(&rows);
    memset(client->tech, 0, sizeof(client->tech));
    producer->data.UnitProfile = &profile;
    producer->s.player = client->ps.number;
    producer->stand = building_test_stand;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    client->connected = false;
    client->cheat_instant_build = true;

    T_ASSERT(G_QueueResearch(producer, upgrade));
    T_NOT_NULL(producer->build);
    T_ASSERT(G_GetResearch(producer->build)->duration > 0.0f);
    T_NOT_NULL(producer->currentmove);
    T_NOT_NULL(producer->currentmove->think);

    producer->currentmove->think(producer);

    T_NULL(producer->build);
    T_EQ(G_GetPlayerTechInProgress(client, upgrade), 0);
    T_EQ(G_GetPlayerTechResearchedLevel(client, upgrade), 1);

    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, research_events_publish_producer_and_rawcode_context) {
    gameClient_t *client = &game.clients[0];
    edict_t *producer;
    UnitProfile_t profile = { .researches = "Rhme" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old;
    uint32_t const upgrade = MAKEFOURCC('R','h','m','e');

    setup_test_world();
    producer = alloc_test_unit(MAKEFOURCC('h','b','l','a'), 0, 0);
    producer->s.flags |= EF_BUILDING;
    producer->runtime.flags |= UNIT_BALANCE_BUILDING;
    old = building_install_upgrade_data(&rows);
    memset(client->tech, 0, sizeof(client->tech));
    producer->data.UnitProfile = &profile;
    producer->s.player = client->ps.number;
    producer->stand = building_test_stand;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    client->connected = false; /* suppress HUD/audio presentation in this engine/JASS contract test */
    level.events.read = level.events.write = 0;

    T_ASSERT(run_test_jass(
        "globals\n"
        "  integer researchStarts = 0\n"
        "  integer researchCancels = 0\n"
        "  integer researchFinishes = 0\n"
        "endglobals\n"
        "function CheckResearchContext takes nothing returns nothing\n"
        "  call BJassAssert(GetUnitTypeId(GetResearchingUnit()) == 'hbla', \"researching unit must be producer\")\n"
        "  call BJassAssert(GetResearched() == 'Rhme', \"research callback must expose upgrade rawcode\")\n"
        "endfunction\n"
        "function OnResearchStart takes nothing returns nothing\n"
        "  call CheckResearchContext()\n"
        "  set researchStarts = researchStarts + 1\n"
        "endfunction\n"
        "function OnResearchCancel takes nothing returns nothing\n"
        "  call CheckResearchContext()\n"
        "  set researchCancels = researchCancels + 1\n"
        "endfunction\n"
        "function OnResearchFinish takes nothing returns nothing\n"
        "  call CheckResearchContext()\n"
        "  set researchFinishes = researchFinishes + 1\n"
        "endfunction\n"
        "function VerifyStart takes nothing returns nothing\n"
        "  call BJassAssert(researchStarts == 1, \"research start must fire once\")\n"
        "  call BJassAssert(researchCancels == 0, \"research cancel fired early\")\n"
        "  call BJassAssert(researchFinishes == 0, \"research finish fired early\")\n"
        "endfunction\n"
        "function VerifyCancel takes nothing returns nothing\n"
        "  call BJassAssert(researchStarts == 1, \"unexpected extra research start\")\n"
        "  call BJassAssert(researchCancels == 1, \"research cancel must fire once\")\n"
        "  call BJassAssert(researchFinishes == 0, \"research finish fired on cancel\")\n"
        "endfunction\n"
        "function VerifyFinish takes nothing returns nothing\n"
        "  call BJassAssert(researchStarts == 2, \"second research start missing\")\n"
        "  call BJassAssert(researchCancels == 1, \"unexpected extra research cancel\")\n"
        "  call BJassAssert(researchFinishes == 1, \"research finish must fire once\")\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger startTrig = CreateTrigger()\n"
        "  local trigger cancelTrig = CreateTrigger()\n"
        "  local trigger finishTrig = CreateTrigger()\n"
        "  call TriggerRegisterPlayerUnitEvent(startTrig, Player(0), EVENT_PLAYER_UNIT_RESEARCH_START, null)\n"
        "  call TriggerRegisterPlayerUnitEvent(cancelTrig, Player(0), EVENT_PLAYER_UNIT_RESEARCH_CANCEL, null)\n"
        "  call TriggerRegisterPlayerUnitEvent(finishTrig, Player(0), EVENT_PLAYER_UNIT_RESEARCH_FINISH, null)\n"
        "  call TriggerAddAction(startTrig, function OnResearchStart)\n"
        "  call TriggerAddAction(cancelTrig, function OnResearchCancel)\n"
        "  call TriggerAddAction(finishTrig, function OnResearchFinish)\n"
        "endfunction\n"));

    T_ASSERT(G_QueueResearch(producer, upgrade));
    T_EQ(level.events.write, 2);
    T_EQ(level.events.queue[0].type, EVENT_PLAYER_UNIT_RESEARCH_START);
    T_EQ(level.events.queue[1].type, EVENT_UNIT_RESEARCH_START);
    T_ASSERT(level.events.queue[0].edict == producer && level.events.queue[1].edict == producer);
    T_EQ((uint32_t)level.events.queue[0].value, upgrade);
    T_EQ((uint32_t)level.events.queue[1].value, upgrade);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyStart", false);
    T_ASSERT(!jass_rterror_pending(level.vm));

    T_ASSERT(G_CancelTrainingQueueItem(producer, 0, true));
    T_EQ(level.events.write, 4);
    T_EQ(level.events.queue[2].type, EVENT_PLAYER_UNIT_RESEARCH_CANCEL);
    T_EQ(level.events.queue[3].type, EVENT_UNIT_RESEARCH_CANCEL);
    T_EQ((uint32_t)level.events.queue[2].value, upgrade);
    T_EQ((uint32_t)level.events.queue[3].value, upgrade);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyCancel", false);
    T_ASSERT(!jass_rterror_pending(level.vm));

    T_ASSERT(G_QueueResearch(producer, upgrade));
    T_EQ(level.events.write, 6);
    T_EQ(level.events.queue[4].type, EVENT_PLAYER_UNIT_RESEARCH_START);
    T_EQ(level.events.queue[5].type, EVENT_UNIT_RESEARCH_START);
    G_RunEvents();
    jass_runevents(level.vm);
    T_NOT_NULL(producer->build);
    G_AddResearch(producer->build);
    G_GetResearch(producer->build)->duration = 0.0f;
    T_NOT_NULL(producer->currentmove);
    T_NOT_NULL(producer->currentmove->think);
    producer->currentmove->think(producer);
    T_EQ(level.events.write, 8);
    T_EQ(level.events.queue[6].type, EVENT_PLAYER_UNIT_RESEARCH_FINISH);
    T_EQ(level.events.queue[7].type, EVENT_UNIT_RESEARCH_FINISH);
    T_EQ((uint32_t)level.events.queue[6].value, upgrade);
    T_EQ((uint32_t)level.events.queue[7].value, upgrade);
    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "VerifyFinish", false);
    T_ASSERT(!jass_rterror_pending(level.vm));
    T_EQ(G_GetPlayerTechResearchedLevel(client, upgrade), 1);

    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_blacksmith_effects_update_existing_and_future_units) {
    gameClient_t *client = &game.clients[0];
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *future;
    UnitBalance_t balance = {
        .upgrades = "Rhme,Rhar",
        .armorPerUpgrade = 2.0f
    };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const weapon = MAKEFOURCC('R','h','m','e');
    uint32_t const armor = MAKEFOURCC('R','h','a','r');

    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->unit_state->attack1.numberOfDice = 2;
    unit->unit_state->armor_value = 3.0f;

    G_SetPlayerTechResearched(client, weapon, 1);
    T_EQ(unit->unit_state->attack1.numberOfDice, 3);
    G_SetPlayerTechResearched(client, weapon, 2);
    T_EQ(unit->unit_state->attack1.numberOfDice, 4);

    G_SetPlayerTechResearched(client, armor, 1);
    T_FEQ(unit->unit_state->armor_value, 5.0f, 0.001f);
    G_SetPlayerTechResearched(client, armor, 2);
    T_FEQ(unit->unit_state->armor_value, 7.0f, 0.001f);

    future = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    future->s.player = client->ps.number;
    future->data.UnitBalance = &balance;
    future->unit_state->attack1.numberOfDice = 2;
    future->unit_state->armor_value = 3.0f;
    G_ApplyPlayerUpgradesToUnit(future);
    T_EQ(future->unit_state->attack1.numberOfDice, 4);
    T_FEQ(future->unit_state->armor_value, 7.0f, 0.001f);

    G_SetPlayerTechResearched(client, weapon, 0);
    G_SetPlayerTechResearched(client, armor, 0);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_attack_damage_effect_tracks_level_delta) {
    gameClient_t *client = &game.clients[0];
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    UnitBalance_t balance = { .upgrades = "Rhat" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const attack_damage = MAKEFOURCC('R','h','a','t');

    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->unit_state->attack1.numberOfDice = 1;
    unit->unit_state->attack1.damageBase = 10;
    unit->unit_state->attack2.numberOfDice = 1;
    unit->unit_state->attack2.damageBase = 20;

    G_SetPlayerTechResearched(client, attack_damage, 1);
    T_EQ(unit->unit_state->attack1.damageBase, 12);
    T_EQ(unit->unit_state->attack2.damageBase, 22);
    T_FEQ(unit->unit_state->attack1.permanentDamageBonus, 2.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.permanentDamageBonus, 2.0f, 0.001f);

    G_SetPlayerTechResearched(client, attack_damage, 3);
    T_EQ(unit->unit_state->attack1.damageBase, 14);
    T_EQ(unit->unit_state->attack2.damageBase, 24);
    T_FEQ(unit->unit_state->attack1.permanentDamageBonus, 4.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.permanentDamageBonus, 4.0f, 0.001f);

    G_SetPlayerTechResearched(client, attack_damage, 0);
    T_EQ(unit->unit_state->attack1.damageBase, 10);
    T_EQ(unit->unit_state->attack2.damageBase, 20);
    T_FEQ(unit->unit_state->attack1.permanentDamageBonus, 0.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.permanentDamageBonus, 0.0f, 0.001f);

    building_restore_upgrade_data(old, rows);
}

/* Apply Attack Upgrade Bonus (ratt) uses the unit's dmgUp1/dmgUp2, not the
 * upgrade's base/mod cells. Keep an independent flat ratx grant installed. */
TEST(wc3_building, researched_attack_upgrade_amount_is_per_weapon) {
    static char const slk[] =
        "ID;PWXL;N;E\nB;X8;Y3;D0\n"
        "C;X1;Y1;K\"upgradeid\"\nC;X2;K\"maxlevel\"\nC;X3;K\"effect1\"\n"
        "C;X4;K\"base1\"\nC;X5;K\"mod1\"\nC;X6;K\"effect2\"\n"
        "C;X7;K\"base2\"\nC;X8;K\"mod2\"\n"
        "C;X1;Y2;K\"Rt01\"\nC;X2;K3\nC;X3;K\"rarm\"\n"
        "C;X6;K\"ratt\"\nC;X7;K5\nC;X8;K5\n"
        "C;X1;Y3;K\"Rt02\"\nC;X2;K3\nC;X3;K\"ratx\"\nC;X4;K2\nC;X5;K1\nE\n";
    static UnitBalance_t const balance = { .upgrades = "Rt01,Rt02", .armorPerUpgrade = 2.0f };
    static UnitBalance_t const unrelated = { .upgrades = "Rt02" };
    static UnitWeapons_t const weapons = {
        .attacksEnabled = 3, .attack1.damageUpgradeAmount = 3, .attack2.damageUpgradeAmount = 11
    };
    static UnitWeapons_t const secondary = { .attacksEnabled = 3, .attack2.damageUpgradeAmount = 11 };
    gameClient_t *client = &game.clients[0];
    uint32_t const upgrade = MAKEFOURCC('R','t','0','1'), flat = MAKEFOURCC('R','t','0','2');
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *other = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32, 0);
    edict_t *future;

    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = other->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    other->data.UnitBalance = &unrelated;
    unit->data.UnitWeapons = other->data.UnitWeapons = &weapons;
    unit->unit_state->attack1.numberOfDice = other->unit_state->attack1.numberOfDice = 1;
    unit->unit_state->attack2.numberOfDice = 1;
    unit->unit_state->attack1.damageBase = other->unit_state->attack1.damageBase = 20;
    unit->unit_state->attack2.damageBase = 12;
    G_SetPlayerTechResearched(client, flat, 1);
    G_AddPlayerTechResearched(client, upgrade, 1);
    T_EQ(unit->unit_state->attack1.damageBase, 25);
    T_EQ(unit->unit_state->attack2.damageBase, 25);
    T_EQ(other->unit_state->attack1.damageBase, 22);
    G_SetPlayerTechResearched(client, upgrade, 3);
    G_SetPlayerTechResearched(client, upgrade, 3);
    T_EQ(unit->unit_state->attack1.damageBase, 31);
    T_EQ(unit->unit_state->attack2.damageBase, 47);
    T_EQ(unit->unit_state->attack1.numberOfDice, 1);
    T_EQ(unit->unit_state->attack2.numberOfDice, 1);
    T_FEQ(unit->unit_state->attack1.permanentDamageBonus, 11.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.permanentDamageBonus, 35.0f, 0.001f);
    T_FEQ(unit->unit_state->armor_value, 6.0f, 0.001f);

    /* With no dmgUp1 cell, the nonzero effect2 base/mod must not introduce
     * a bonus on attack 1, even for a unit created after the research. */
    future = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    future->s.player = client->ps.number;
    future->data.UnitBalance = &balance;
    future->data.UnitWeapons = &secondary;
    future->unit_state->attack1.numberOfDice = future->unit_state->attack2.numberOfDice = 1;
    future->unit_state->attack1.damageBase = 44;
    future->unit_state->attack2.damageBase = 12;
    G_ApplyPlayerUpgradesToUnit(future);
    T_EQ(future->unit_state->attack1.damageBase, 46);
    T_EQ(future->unit_state->attack2.damageBase, 47);
    G_AddPlayerTechResearched(client, upgrade, -2);
    T_EQ(future->unit_state->attack1.damageBase, 46);
    T_EQ(future->unit_state->attack2.damageBase, 25);
    G_SetPlayerTechResearched(client, upgrade, 0);
    T_EQ(unit->unit_state->attack1.damageBase, 22);
    T_EQ(unit->unit_state->attack2.damageBase, 14);
    G_SetPlayerTechResearched(client, flat, 0);
    T_EQ(future->unit_state->attack1.damageBase, 44);
    T_EQ(future->unit_state->attack2.damageBase, 12);
    T_FEQ(unit->unit_state->attack1.permanentDamageBonus, 0.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.permanentDamageBonus, 0.0f, 0.001f);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_attack_range_effect_updates_existing_and_future_units) {
    gameClient_t *client = &game.clients[0];
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','r','i','f'), 0, 0);
    edict_t *future;
    UnitBalance_t balance = { .upgrades = "Rhri" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const long_rifles = MAKEFOURCC('R','h','r','i');

    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->unit_state->attack1.numberOfDice = 1;
    unit->unit_state->attack1.range = 400.0f;
    unit->unit_state->attack2.numberOfDice = 1;
    unit->unit_state->attack2.range = 250.0f;

    G_SetPlayerTechResearched(client, long_rifles, 1);
    T_FEQ(unit->unit_state->attack1.range, 537.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.range, 387.0f, 0.001f);

    G_SetPlayerTechResearched(client, long_rifles, 3);
    T_FEQ(unit->unit_state->attack1.range, 559.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.range, 409.0f, 0.001f);

    future = alloc_test_unit(MAKEFOURCC('h','r','i','f'), 0, 0);
    future->s.player = client->ps.number;
    future->data.UnitBalance = &balance;
    future->unit_state->attack1.numberOfDice = 1;
    future->unit_state->attack1.range = 400.0f;
    G_ApplyPlayerUpgradesToUnit(future);
    T_FEQ(future->unit_state->attack1.range, 559.0f, 0.001f);

    G_SetPlayerTechResearched(client, long_rifles, 0);
    T_FEQ(unit->unit_state->attack1.range, 400.0f, 0.001f);
    T_FEQ(unit->unit_state->attack2.range, 250.0f, 0.001f);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, natures_blessing_applies_armor_and_flat_speed_to_existing_and_future_units) {
    uint32_t const blessing = MAKEFOURCC('R','e','n','b');
    gameClient_t *owner = &game.clients[0];
    edict_t *ancient, *protector, *treant, *unaffected, *future;
    UnitBalance_t ordinary = { .upgrades = "Renb", .speed = 60.0f, .armorPerUpgrade = 5.0f };
    UnitBalance_t protector_data = { .upgrades = "Renb", .speed = 60.0f, .armorPerUpgrade = 2.0f };
    UnitBalance_t treant_data = { .upgrades = "Renb", .speed = 220.0f, .armorPerUpgrade = 5.0f };
    UnitBalance_t other_data = { .upgrades = "", .speed = 190.0f, .armorPerUpgrade = 1.0f };
    slkTestData_t *rows = parse_slk_string(building_natures_blessing_upgrade_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);

    reset_entities(); setup_test_world();
    owner->ps.number = 0;
    memset(owner->tech, 0, sizeof(owner->tech));
    ancient = alloc_test_unit(MAKEFOURCC('e','t','o','l'), 0, 0);
    protector = alloc_test_unit(MAKEFOURCC('e','a','p','r'), 128, 0);
    treant = alloc_test_unit(MAKEFOURCC('e','f','o','n'), 256, 0);
    unaffected = alloc_test_unit(MAKEFOURCC('e','w','s','p'), 384, 0);
    ancient->s.player = protector->s.player = treant->s.player = unaffected->s.player = 0;
    ancient->data.UnitBalance = &ordinary;
    protector->data.UnitBalance = &protector_data;
    treant->data.UnitBalance = &treant_data;
    unaffected->data.UnitBalance = &other_data;
    ancient->unitinfo.MoveSpeed = protector->unitinfo.MoveSpeed = 60.0f;
    treant->unitinfo.MoveSpeed = 220.0f;
    unaffected->unitinfo.MoveSpeed = 190.0f;
    ancient->unit_state->armor_value = protector->unit_state->armor_value = 2.0f;
    treant->unit_state->armor_value = unaffected->unit_state->armor_value = 0.0f;
    /* Research must not make a rooted Ancient movable. */
    ancient->aiflags |= AI_IMMOBILE;
    ancient->movetype = MOVETYPE_NONE;

    G_SetPlayerTechResearched(owner, blessing, 1);
    T_FEQ(ancient->unit_state->armor_value, 7.0f, 0.001f);
    T_FEQ(protector->unit_state->armor_value, 4.0f, 0.001f);
    T_FEQ(treant->unit_state->armor_value, 5.0f, 0.001f);
    T_FEQ(ancient->unitinfo.MoveSpeed, 97.0f, 0.001f);
    T_FEQ(protector->unitinfo.MoveSpeed, 97.0f, 0.001f);
    T_FEQ(treant->unitinfo.MoveSpeed, 257.0f, 0.001f);
    T_FEQ(unaffected->unitinfo.MoveSpeed, 190.0f, 0.001f);
    T_FEQ(unaffected->unit_state->armor_value, 0.0f, 0.001f);
    T_ASSERT(ancient->aiflags & AI_IMMOBILE);
    T_EQ(ancient->movetype, MOVETYPE_NONE);
    /* The Move ability must consume upgraded speed as soon as the Ancient
     * becomes mobile; its rooted movement lock remains independent. */
    ancient->aiflags &= ~AI_IMMOBILE;
    ancient->movetype = MOVETYPE_STEP;
    T_FEQ(unit_movedistance(ancient), 97.0f * 10.0f / FRAMETIME, 0.001f);

    future = alloc_test_unit(MAKEFOURCC('e','t','o','l'), 512, 0);
    future->s.player = 0;
    future->data.UnitBalance = &ordinary;
    future->unitinfo.MoveSpeed = 60.0f;
    future->unit_state->armor_value = 2.0f;
    G_ApplyPlayerUpgradesToUnit(future);
    T_FEQ(future->unit_state->armor_value, 7.0f, 0.001f);
    T_FEQ(future->unitinfo.MoveSpeed, 97.0f, 0.001f);

    G_SetPlayerTechResearched(owner, blessing, 2);
    T_FEQ(ancient->unitinfo.MoveSpeed, 108.0f, 0.001f);
    T_FEQ(future->unitinfo.MoveSpeed, 108.0f, 0.001f);
    G_SetPlayerTechResearched(owner, blessing, 0);
    T_FEQ(ancient->unitinfo.MoveSpeed, 60.0f, 0.001f);
    T_FEQ(protector->unit_state->armor_value, 2.0f, 0.001f);
    T_FEQ(treant->unit_state->armor_value, 0.0f, 0.001f);
    T_FEQ(future->unitinfo.MoveSpeed, 60.0f, 0.001f);
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, movement_percent_upgrade_is_based_on_authored_speed_not_current_speed) {
    uint32_t const research = MAKEFOURCC('R','m','v','2');
    gameClient_t *owner = &game.clients[0];
    UnitBalance_t balance = { .upgrades = "Rmv2", .speed = 180.0f };
    edict_t *unit;
    slkTestData_t *rows = parse_slk_string(building_natures_blessing_upgrade_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);

    reset_entities(); setup_test_world();
    owner->ps.number = 0;
    memset(owner->tech, 0, sizeof(owner->tech));
    unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    unit->s.player = 0;
    unit->data.UnitBalance = &balance;
    unit->unitinfo.MoveSpeed = 210.0f; /* another independent 30-speed modifier */
    G_SetPlayerTechResearched(owner, research, 1);
    T_FEQ(unit->unitinfo.MoveSpeed, 242.0f, 0.001f); /* round(180 * .175) = 32 */
    G_SetPlayerTechResearched(owner, research, 2);
    T_FEQ(unit->unitinfo.MoveSpeed, 255.0f, 0.001f); /* round(180 * .25) = 45 */
    G_SetPlayerTechResearched(owner, research, 1);
    T_FEQ(unit->unitinfo.MoveSpeed, 242.0f, 0.001f);
    G_SetPlayerTechResearched(owner, research, 0);
    T_FEQ(unit->unitinfo.MoveSpeed, 210.0f, 0.001f);
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, captured_ancient_exchanges_player_research_modifiers) {
    uint32_t const blessing = MAKEFOURCC('R','e','n','b');
    gameClient_t *first = &game.clients[0], *second = &game.clients[1];
    UnitBalance_t balance = { .upgrades = "Renb", .speed = 60.0f, .armorPerUpgrade = 2.0f };
    slkTestData_t *rows = parse_slk_string(building_natures_blessing_upgrade_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    edict_t *ancient;

    reset_entities(); setup_test_world();
    first->ps.number = 0; second->ps.number = 1;
    memset(first->tech, 0, sizeof(first->tech));
    memset(second->tech, 0, sizeof(second->tech));
    ancient = alloc_test_unit(MAKEFOURCC('e','a','p','r'), 0, 0);
    ancient->s.player = 0;
    ancient->data.UnitBalance = &balance;
    ancient->unitinfo.MoveSpeed = 60.0f;
    ancient->unit_state->armor_value = 1.0f;
    G_SetPlayerTechResearched(first, blessing, 1);
    G_SetPlayerTechResearched(second, blessing, 2);
    T_FEQ(ancient->unitinfo.MoveSpeed, 97.0f, 0.001f);
    G_SetUnitPlayer(ancient, 1);
    T_FEQ(ancient->unitinfo.MoveSpeed, 108.0f, 0.001f);
    T_FEQ(ancient->unit_state->armor_value, 5.0f, 0.001f);
    G_SetUnitPlayer(ancient, 0);
    T_FEQ(ancient->unitinfo.MoveSpeed, 97.0f, 0.001f);
    T_FEQ(ancient->unit_state->armor_value, 3.0f, 0.001f);
    G_SetUnitPlayer(ancient, PLAYER_NEUTRAL_AGGRESSIVE);
    T_FEQ(ancient->unitinfo.MoveSpeed, 60.0f, 0.001f);
    T_FEQ(ancient->unit_state->armor_value, 1.0f, 0.001f);
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, nightelf_improved_bows_and_marksmanship_affect_only_opted_in_units) {
    gameClient_t *owner = &game.clients[0];
    edict_t *archer, *rider, *huntress, *future, *future_rider;
    UnitBalance_t ranged_balance = { .upgrades = "Reib,Remk" };
    UnitBalance_t huntress_balance = { .upgrades = "Remg,Resc" };
    slkTestData_t *rows = parse_slk_string(building_nightelf_ranged_upgrade_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    uint32_t const bows = MAKEFOURCC('R','e','i','b');
    uint32_t const marksmanship = MAKEFOURCC('R','e','m','k');

    setup_test_world();
    memset(owner->tech, 0, sizeof(owner->tech));
    archer = alloc_test_unit(MAKEFOURCC('e','a','r','c'), 0, 0);
    rider = alloc_test_unit(MAKEFOURCC('e','h','p','r'), 128, 0);
    huntress = alloc_test_unit(MAKEFOURCC('e','s','e','n'), 256, 0);
    archer->s.player = rider->s.player = huntress->s.player = owner->ps.number;
    archer->data.UnitBalance = rider->data.UnitBalance = &ranged_balance;
    huntress->data.UnitBalance = &huntress_balance;
    archer->runtime.acquisition_range = 800.0f;
    archer->unit_state->attack1.numberOfDice = 1;
    archer->unit_state->attack1.range = 500.0f;
    archer->unit_state->attack1.damageBase = 16;
    /* The generic effect must also update an authored second attack. */
    archer->unit_state->attack2.numberOfDice = 1;
    archer->unit_state->attack2.range = 450.0f;
    archer->unit_state->attack2.damageBase = 19;
    rider->unit_state->attack1.numberOfDice = 1;
    rider->unit_state->attack1.range = 400.0f;
    rider->unit_state->attack1.damageBase = 18;
    huntress->unit_state->attack1.numberOfDice = 1;
    huntress->unit_state->attack1.range = 225.0f;
    huntress->unit_state->attack1.damageBase = 15;

    T_EQ(G_UpgradeData(bows)->effect[0], MAKEFOURCC('r','a','t','r'));
    T_EQ(G_UpgradeData(marksmanship)->effect[0], MAKEFOURCC('r','a','t','x'));
    G_SetPlayerTechResearched(owner, bows, 1);
    G_SetPlayerTechResearched(owner, marksmanship, 1);
    T_FEQ(archer->unit_state->attack1.range, 700.0f, 0.001f);
    T_FEQ(archer->runtime.acquisition_range, 800.0f, 0.001f);
    T_FEQ(archer->unit_state->attack2.range, 650.0f, 0.001f);
    T_EQ(archer->unit_state->attack1.damageBase, 20);
    T_EQ(archer->unit_state->attack2.damageBase, 23);
    T_FEQ(rider->unit_state->attack1.range, 600.0f, 0.001f);
    T_EQ(rider->unit_state->attack1.damageBase, 22);
    T_FEQ(huntress->unit_state->attack1.range, 225.0f, 0.001f);
    T_EQ(huntress->unit_state->attack1.damageBase, 15);

    future = alloc_test_unit(MAKEFOURCC('e','a','r','c'), 384, 0);
    future->s.player = owner->ps.number;
    future->data.UnitBalance = &ranged_balance;
    future->unit_state->attack1.numberOfDice = 1;
    future->unit_state->attack1.range = 500.0f;
    future->unit_state->attack1.damageBase = 16;
    G_ApplyPlayerUpgradesToUnit(future);
    T_FEQ(future->unit_state->attack1.range, 700.0f, 0.001f);
    T_EQ(future->unit_state->attack1.damageBase, 20);
    T_FEQ(future->unit_state->attack1.permanentDamageBonus, 4.0f, 0.001f);
    future_rider = alloc_test_unit(MAKEFOURCC('e','h','p','r'), 448, 0);
    future_rider->s.player = owner->ps.number;
    future_rider->data.UnitBalance = &ranged_balance;
    future_rider->unit_state->attack1.numberOfDice = 1;
    future_rider->unit_state->attack1.range = 400.0f;
    future_rider->unit_state->attack1.damageBase = 18;
    G_ApplyPlayerUpgradesToUnit(future_rider);
    T_FEQ(future_rider->unit_state->attack1.range, 600.0f, 0.001f);
    T_EQ(future_rider->unit_state->attack1.damageBase, 22);

    /* JASS may revoke either upgrade independently; the other survives. */
    G_SetPlayerTechResearched(owner, bows, 0);
    T_FEQ(archer->unit_state->attack1.range, 500.0f, 0.001f);
    T_FEQ(rider->unit_state->attack1.range, 400.0f, 0.001f);
    T_EQ(archer->unit_state->attack1.damageBase, 20);
    G_SetPlayerTechResearched(owner, marksmanship, 0);
    T_EQ(archer->unit_state->attack1.damageBase, 16);
    T_EQ(rider->unit_state->attack1.damageBase, 18);
    T_FEQ(future->unit_state->attack1.permanentDamageBonus, 0.0f, 0.001f);
    T_FEQ(future_rider->unit_state->attack1.range, 400.0f, 0.001f);
    T_EQ(future_rider->unit_state->attack1.damageBase, 18);
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, nightelf_ranged_research_queue_completes_both_upgrade_effects) {
    gameClient_t *owner = &game.clients[0];
    edict_t *producer, *archer;
    UnitProfile_t profile = { .researches = "Reib,Remk" };
    UnitBalance_t balance = { .upgrades = "Reib,Remk" };
    slkTestData_t *rows = parse_slk_string(building_nightelf_ranged_upgrade_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    uint32_t const bows = MAKEFOURCC('R','e','i','b');
    uint32_t const marksmanship = MAKEFOURCC('R','e','m','k');
    int32_t next_level = 0;
    char reason[128];

    setup_test_world();
    memset(owner->tech, 0, sizeof(owner->tech));
    producer = alloc_test_unit(MAKEFOURCC('e','a','o','w'), 0, 0);
    producer->s.flags |= EF_BUILDING;
    producer->runtime.flags |= UNIT_BALANCE_BUILDING;
    producer->s.player = owner->ps.number;
    producer->data.UnitProfile = &profile;
    producer->stand = building_test_stand;
    archer = alloc_test_unit(MAKEFOURCC('e','a','r','c'), 64, 0);
    archer->s.player = owner->ps.number;
    archer->data.UnitBalance = &balance;
    archer->unit_state->attack1.numberOfDice = 1;
    archer->unit_state->attack1.range = 500.0f;
    archer->unit_state->attack1.damageBase = 16;
    owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    owner->connected = false;
    owner->cheat_instant_build = true;

    T_EQ(G_GetResearchCommandState(owner, producer, bows, &next_level, reason, sizeof(reason)),
         BUILD_COMMAND_AVAILABLE);
    T_EQ(G_GetResearchCommandState(owner, producer, marksmanship, &next_level, reason, sizeof(reason)),
         BUILD_COMMAND_AVAILABLE);
    T_ASSERT(G_QueueResearch(producer, bows));
    T_FEQ(archer->unit_state->attack1.range, 500.0f, 0.001f);
    T_NOT_NULL(producer->currentmove);
    T_NOT_NULL(producer->currentmove->think);
    producer->currentmove->think(producer);
    T_EQ(G_GetPlayerTechResearchedLevel(owner, bows), 1);
    T_FEQ(archer->unit_state->attack1.range, 700.0f, 0.001f);

    T_ASSERT(G_QueueResearch(producer, marksmanship));
    T_EQ(archer->unit_state->attack1.damageBase, 16);
    T_NOT_NULL(producer->currentmove);
    T_NOT_NULL(producer->currentmove->think);
    producer->currentmove->think(producer);
    T_EQ(G_GetPlayerTechResearchedLevel(owner, marksmanship), 1);
    T_EQ(archer->unit_state->attack1.damageBase, 20);
    T_EQ(owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 850);
    T_EQ(owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 725);

    owner->cheat_instant_build = false;
    G_SetPlayerTechResearched(owner, bows, 0);
    G_SetPlayerTechResearched(owner, marksmanship, 0);
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

/* A mixed upgrade can name the percent effect in any slot. The second
 * fixture uses distinct base/mod values to catch accidental per-level bases. */
static char const building_percent_life_slk[] =
    "ID;PWXL;N;E\nB;X6;Y3;D0\n"
    "C;X1;Y1;K\"upgradeid\"\nC;X2;K\"maxlevel\"\nC;X3;K\"effect3\"\n"
    "C;X4;K\"base3\"\nC;X5;K\"mod3\"\nC;X6;K\"used\"\n"
    "C;X1;Y2;K\"Rhp1\"\nC;X2;K3\nC;X3;K\"rhpo\"\nC;X4;K0.25\nC;X5;K0.25\nC;X6;K1\n"
    "C;X1;Y3;K\"Rhp2\"\nC;X2;K3\nC;X3;K\"rhpo\"\nC;X4;K0.125\nC;X5;K0.25\nC;X6;K1\nE\n";

TEST(wc3_building, researched_hit_points_percent_uses_type_hp_and_rounds_life) {
    static UnitBalance_t const balance = { .upgrades = "Rhp1", .baseHealth = 325, .maxHealth = 325 };
    static UnitBalance_t const half = { .upgrades = "Rhp1", .baseHealth = 210, .maxHealth = 210 };
    uint32_t const id = MAKEFOURCC('R','h','p','1');
    setup_test_world();
    gameClient_t *owner = &game.clients[0];
    slkTestData_t *rows = parse_slk_string(building_percent_life_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *hurt = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32, 0);
    edict_t *future;
    unit->s.player = hurt->s.player = owner->ps.number;
    unit->data.UnitBalance = &balance;
    hurt->data.UnitBalance = &half;
    unit->health.value = unit->health.max_value = 325;
    hurt->health.value = hurt->health.max_value = 210;
    G_ApplyPermanentMaxHealthBonus(unit, 560);
    G_ApplyPermanentMaxHealthBonus(hurt, 60);
    G_SetHealth(hurt, 135);
    T_FEQ(owner->jass.handicap, 1.0f, 0.001f);
    G_AddPlayerTechResearched(owner, id, 1);
    T_FEQ(unit->health.max_value, 966, 0.001f); /* 885 + round(325 / 4), not 885 + round(885 / 4) */
    T_FEQ(unit->health.value, 966, 0.001f);
    T_FEQ(unit->unit_state->permanent_health_bonus, 641, 0.001f);
    T_FEQ(hurt->health.max_value, 323, 0.001f); /* 270 + 53 */
    T_FEQ(hurt->health.value, 162, 0.001f);     /* old ratio 1/2, not +53 */
    G_SetPlayerTechResearched(owner, id, 1);
    T_FEQ(hurt->health.max_value, 323, 0.001f);

    future = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    future->s.player = owner->ps.number;
    future->data.UnitBalance = &balance;
    future->health.value = future->health.max_value = 325;
    G_ApplyPlayerUpgradesToUnit(future);
    T_FEQ(future->health.max_value, 406, 0.001f);
    T_FEQ(future->health.value, 406, 0.001f);
    G_SetHealth(future, 0);
    G_SetHealth(unit, 1);
    G_SetPlayerTechResearched(owner, id, 0);
    T_FEQ(future->health.max_value, 325, 0.001f);
    T_FEQ(future->health.value, 0, 0.001f);
    T_FEQ(unit->health.max_value, 885, 0.001f);
    T_FEQ(unit->health.value, 1, 0.001f);
    T_FEQ(hurt->health.max_value, 271, 0.001f); /* floor(-52.5 + 0.5) = -52 */
    T_FEQ(hurt->health.value, 136, 0.001f);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_hit_points_percent_scales_hp_before_level_delta) {
    static UnitBalance_t const balance = { .upgrades = "Rhp2", .baseHealth = 211, .maxHealth = 211 };
    static UnitBalance_t const excluded = { .upgrades = "", .baseHealth = 211, .maxHealth = 211 };
    uint32_t const id = MAKEFOURCC('R','h','p','2');
    setup_test_world();
    gameClient_t *owner = &game.clients[0];
    slkTestData_t *rows = parse_slk_string(building_percent_life_slk);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *other = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 32, 0);
    unit->s.player = other->s.player = owner->ps.number;
    unit->data.UnitBalance = &balance;
    other->data.UnitBalance = &excluded;
    unit->health.value = unit->health.max_value = 211;
    other->health.value = other->health.max_value = 211;
    owner->jass.handicap = 0.5f;
    owner->jass.handicap_xp = 3.0f;
    G_ApplyTemporaryMaxHealthBonus(unit, 100);
    G_SetPlayerTechResearched(owner, id, 1);
    T_FEQ(unit->health.max_value, 324, 0.001f); /* 311 + round(106 * .125) */
    G_AddPlayerTechResearched(owner, id, 1);
    T_FEQ(unit->health.max_value, 351, 0.001f); /* +round(106 * .25) */
    T_FEQ(unit->unit_state->temporary_health_bonus, 100, 0.001f);
    T_FEQ(unit->unit_state->permanent_health_bonus, 40, 0.001f);
    T_FEQ(other->health.max_value, 211, 0.001f);
    G_SetPlayerTechResearched(owner, id, 0);
    T_FEQ(unit->health.max_value, 311, 0.001f);
    owner->jass.handicap = owner->jass.handicap_xp = 1.0f;
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_hit_points_effect_preserves_health_ratio) {
    gameClient_t *client = &game.clients[0];
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','k','n','i'), 0, 0);
    edict_t *future;
    UnitBalance_t balance = { .upgrades = "Rhan" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const animal_war_training = MAKEFOURCC('R','h','a','n');

    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->health.max_value = 100.0f;
    unit->health.value = 50.0f;

    G_SetPlayerTechResearched(client, animal_war_training, 1);
    T_FEQ(unit->health.max_value, 173.0f, 0.001f);
    T_FEQ(unit->health.value, 86.5f, 0.001f);
    T_FEQ(unit->unit_state->permanent_health_bonus, 73.0f, 0.001f);

    G_SetPlayerTechResearched(client, animal_war_training, 2);
    T_FEQ(unit->health.max_value, 190.0f, 0.001f);
    T_FEQ(unit->health.value, 95.0f, 0.001f);
    T_FEQ(unit->unit_state->permanent_health_bonus, 90.0f, 0.001f);

    future = alloc_test_unit(MAKEFOURCC('h','k','n','i'), 0, 0);
    future->s.player = client->ps.number;
    future->data.UnitBalance = &balance;
    future->health.max_value = 200.0f;
    future->health.value = 100.0f;
    G_ApplyPlayerUpgradesToUnit(future);
    T_FEQ(future->health.max_value, 290.0f, 0.001f);
    T_FEQ(future->health.value, 145.0f, 0.001f);
    T_FEQ(future->unit_state->permanent_health_bonus, 90.0f, 0.001f);

    G_SetPlayerTechResearched(client, animal_war_training, 0);
    T_FEQ(unit->health.max_value, 100.0f, 0.001f);
    T_FEQ(unit->health.value, 50.0f, 0.001f);
    T_FEQ(unit->unit_state->permanent_health_bonus, 0.0f, 0.001f);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_spell_level_effect_gates_and_levels_unit_ability) {
    static const char ability_slk[] =
        "ID;PWXL;N;E\nB;X2;Y3;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\n"
        "C;X1;Y2;K\"Adef\"\nC;X2;K\"Adef\"\n"
        "C;X1;Y3;K\"Amic\"\nC;X2;K\"Amic\"\nE\n";
    gameClient_t *client = &game.clients[0];
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    UnitBalance_t balance = { .upgrades = "Rhde" };
    UnitAbilities_t abilities = { .abilList = "Adef", .heroAbilList = "" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    slkTestData_t *ability_rows = parse_slk_string(ability_slk);
    slkTestData_t *old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    uint32_t const defend_research = MAKEFOURCC('R','h','d','e');
    uint32_t const defend = MAKEFOURCC('A','d','e','f');

    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->data.UnitAbilities = &abilities;

    T_EQ(G_UnitAbilityLevel(unit, defend), 1);
    T_ASSERT(!G_UnitAbilityResearchAvailable(unit, defend));

    G_SetPlayerTechResearched(client, defend_research, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(unit, defend));
    T_EQ(G_UnitAbilityLevel(unit, defend), 2);

    G_SetPlayerTechResearched(client, defend_research, 0);
    T_ASSERT(!G_UnitAbilityResearchAvailable(unit, defend));
    T_EQ(G_UnitAbilityLevel(unit, defend), 1);

    G_SetSLKRows("AbilityData", old_abilities);
    free_slk_rows(ability_rows);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, unresearched_unit_ability_remains_visible_but_disabled) {
    gameClient_t *client;
    edict_t *unit;
    UnitBalance_t balance = { .upgrades = "Rhde" };
    UnitAbilities_t abilities = { .abilList = "Amic" };
    gameCommandButton_t buttons[16];
    slkTestData_t *rows = NULL, *old;
    uint32_t defend_research = MAKEFOURCC('R','h','d','e');
    uint8_t count;
    bool found;

    setup_test_world();
    old = building_install_upgrade_data(&rows);
    client = &game.clients[0];
    unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->data.UnitAbilities = &abilities;
    memset(client->tech, 0, sizeof(client->tech));

    count = G_GetCommandButtons(unit, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Amic")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(client, defend_research, 1);
    count = G_GetCommandButtons(unit, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Amic")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetPlayerAbilityAvailable(client, FS_SLKKey("Amic"), false);
    count = G_GetCommandButtons(unit, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Amic")) found = true;
    T_ASSERT(!found);

    G_SetPlayerAbilityAvailable(client, FS_SLKKey("Amic"), true);
    count = G_GetCommandButtons(unit, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Amic")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);

    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, destroyer_form_requires_researched_rusp_before_casting) {
    static char const ability_slk[] =
        "ID;PWXL;N;E\nB;X32;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X10;K\"checkDep\"\n"
        "C;X11;K\"levels\"\nC;X23;K\"DataA1\"\nC;X32;K\"UnitID1\"\n"
        "C;X1;Y2;K\"Aave\"\nC;X2;K\"Aave\"\nC;X10;K1\nC;X11;K1\n"
        "C;X23;K\"uobs\"\nC;X32;K\"ubsp\"\nE\n";
    static char const upgrade_slk[] =
        "ID;PWXL;N;E\nB;X3;Y2;D0\n"
        "C;X1;Y1;K\"upgradeid\"\nC;X2;K\"class\"\nC;X3;K\"maxlevel\"\n"
        "C;X1;Y2;K\"Rusp\"\nC;X2;K\"undead\"\nC;X3;K1\nE\n";
    static char const balance_slk[] =
        "ID;PWXL;N;E\nB;X50;Y3;D0\n"
        "C;X1;Y1;K\"unitBalanceID\"\nC;X2;K\"goldcost\"\n"
        "C;X3;K\"lumbercost\"\nC;X4;K\"fused\"\nC;X50;K\"upgrades\"\n"
        "C;X1;Y2;K\"uobs\"\nC;X2;K200\nC;X3;K35\nC;X4;K3\nC;X50;K\"Rusp,Rguv\"\n"
        "C;X1;Y3;K\"ubsp\"\nC;X2;K200\nC;X3;K35\nC;X4;K3\nE\n";
    static char const ability_config[] =
        "[Aave]\nArt=BTNDestroyerForm.blp\nButtonpos=3,0\nTip=Destroyer Form\n";
    static UnitAbilities_t const abilities = { .abilList = "Aave" };
    UnitBalance_t source_balance = {
        .id = MAKEFOURCC('u','o','b','s'), .goldCost = 200,
        .lumberCost = 35, .foodUsed = 3, .upgrades = "Rusp,Rguv"
    };
    slkTestData_t *ability_rows, *old_abilities;
    slkTestData_t *upgrade_rows, *old_upgrades;
    slkTestData_t *balance_rows, *old_balance;
    gameClient_t *owner;
    edict_t *statue;
    abilityitem_t item;
    abilityCall_t call;
    gameCommandButton_t buttons[16];
    uint8_t count;
    bool found = false;
    uint32_t const destroyer_form = MAKEFOURCC('A','a','v','e');
    uint32_t const research = MAKEFOURCC('R','u','s','p');

    reset_entities(); setup_test_world();
    ability_rows = parse_slk_string(ability_slk);
    old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    upgrade_rows = parse_slk_string(upgrade_slk);
    old_upgrades = G_SetSLKRows("UpgradeData", upgrade_rows);
    balance_rows = parse_slk_string(balance_slk);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    owner = &game.clients[0];
    memset(owner->tech, 0, sizeof(owner->tech));
    owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    owner->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 20;
    G_SetPlayerTechMaxAllowed(owner, research, 1);
    statue = alloc_test_unit(MAKEFOURCC('u','o','b','s'), 0, 0);
    statue->s.player = owner->ps.number;
    statue->data.UnitAbilities = (UnitAbilities_t *)&abilities;
    statue->data.UnitBalance = &source_balance;
    statue->mana.value = 100.0f;
    item = S_AbilityItem(destroyer_form);
    call = MAKE(abilityCall_t, .item = &item,
                .target = &(spellTarget_t){ .type = SPELL_TARGET_NONE });

    T_ASSERT(G_UnitAbilityResearchVisible(statue, destroyer_form));
    T_ASSERT(!G_UnitAbilityResearchAvailable(statue, destroyer_form));
    count = G_GetCommandButtons(statue, buttons, 16);
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aave")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);
    T_ASSERT(!S_CastNoTargetSpell(statue, destroyer_form));
    T_ASSERT(!S_AbilityMessage(statue, A_VALIDATE, &call));
    T_EQ(statue->class_id, MAKEFOURCC('u','o','b','s'));

    G_SetPlayerTechResearched(owner, research, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(statue, destroyer_form));
    T_ASSERT(S_AbilityMessage(statue, A_VALIDATE, &call));
    count = G_GetCommandButtons(statue, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aave")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);

    G_TestPopAbilityConfig();
    G_SetSLKRows("UnitBalance", old_balance); free_slk_rows(balance_rows);
    G_SetSLKRows("UpgradeData", old_upgrades); free_slk_rows(upgrade_rows);
    G_SetSLKRows("AbilityData", old_abilities); free_slk_rows(ability_rows);
}

TEST(wc3_building, passive_true_sight_and_spell_immunity_show_disabled_indicators) {
    static UnitAbilities_t const effect_abilities = {
        .abilList = "Agyv,Atru,Adtg,Amim,ACmi,ACm2,ACm3"
    };
    static UnitAbilities_t const owl_abilities = { .abilList = "Adtg" };
    static cstring_t const expected[] = { "Agyv", "Atru", "Amim", "ACmi", "ACm2", "ACm3" };
    gameCommandButton_t buttons[16];
    edict_t *unit, *owl;
    uint8_t count, found_count = 0;

    reset_entities();
    setup_test_world();
    unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    unit->data.UnitAbilities = (UnitAbilities_t *)&effect_abilities;
    count = G_GetCommandButtons(unit, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, sizeof(expected) / sizeof(expected[0])) {
        bool found = false;
        FOR_LOOP(j, count) if (!strcmp(buttons[j].command, expected[i])) {
            found = true;
            T_ASSERT(buttons[j].disabled);
        }
        T_ASSERT(found);
        found_count += found;
    }
    T_EQ(found_count, sizeof(expected) / sizeof(expected[0]));

    owl = alloc_test_unit(MAKEFOURCC('n','o','w','l'), 64, 0);
    owl->data.UnitAbilities = (UnitAbilities_t *)&owl_abilities;
    count = G_GetCommandButtons(owl, buttons, sizeof(buttons) / sizeof(buttons[0]));
    {
        bool found_true_sight = false;
        FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Atru")) {
            found_true_sight = true;
            T_ASSERT(buttons[i].disabled);
        }
        T_ASSERT(found_true_sight);
    }
}

TEST(wc3_building, dryad_slow_poison_shows_disabled_passive_indicator) {
    static UnitAbilities_t const dryad_abilities = { .abilList = "Aadm,Amim,Aspo,Aien,Ault" };
    gameCommandButton_t buttons[16];
    edict_t *dryad;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    dryad = alloc_test_unit(MAKEFOURCC('e','d','r','y'), 0, 0);
    dryad->data.UnitAbilities = (UnitAbilities_t *)&dryad_abilities;
    count = G_GetCommandButtons(dryad, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aspo")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
        T_STREQ(buttons[i].art, "ReplaceableTextures\\PassiveButtons\\PASBTNSlowPoison.blp");
    }
    T_ASSERT(found);
}

TEST(wc3_building, dragon_turtle_spiked_shell_shows_disabled_passive_indicator) {
    static UnitAbilities_t const dragon_turtle_abilities = {
        .abilList = "ACc2,ACdv,Advc,ANt2"
    };
    static cstring_t const ability_config =
        "[ANt2]\nArt=ReplaceableTextures\\PassiveButtons\\PASBTNThornShield.blp\n"
        "Buttonpos=2,2\nTip=Spiked Shell\n";
    gameCommandButton_t buttons[16];
    edict_t *dragon_turtle;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    dragon_turtle = alloc_test_unit(MAKEFOURCC('n','t','r','d'), 0, 0);
    dragon_turtle->data.UnitAbilities = (UnitAbilities_t *)&dragon_turtle_abilities;
    count = G_GetCommandButtons(dragon_turtle, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "ANt2")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
        T_STREQ(buttons[i].art, "ReplaceableTextures\\PassiveButtons\\PASBTNThornShield.blp");
        T_STREQ(buttons[i].tooltip, "Spiked Shell");
    }
    T_ASSERT(found);
    G_TestPopAbilityConfig();
}

TEST(wc3_building, dragon_turtle_hardened_skin_shows_disabled_passive_indicator) {
    static UnitAbilities_t const dragon_turtle_abilities = { .abilList = "Ansk" };
    static cstring_t const ability_config =
        "[Ansk]\nArt=ReplaceableTextures\\PassiveButtons\\PASBTNHardenedSkin.blp\n"
        "Buttonpos=2,2\nTip=Hardened Skin\n";
    gameCommandButton_t buttons[16];
    edict_t *dragon_turtle;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    dragon_turtle = alloc_test_unit(MAKEFOURCC('n','t','r','d'), 0, 0);
    dragon_turtle->data.UnitAbilities = (UnitAbilities_t *)&dragon_turtle_abilities;
    count = G_GetCommandButtons(dragon_turtle, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Ansk")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
        T_STREQ(buttons[i].art, "ReplaceableTextures\\PassiveButtons\\PASBTNHardenedSkin.blp");
        T_STREQ(buttons[i].tooltip, "Hardened Skin");
    }
    T_ASSERT(found);
    G_TestPopAbilityConfig();
}

TEST(wc3_building, destroyer_command_card_keeps_all_four_retail_abilities) {
    static char const abilities_slk[] =
        "ID;PWXL;N;EBB;Y2;X4\n"
        "C;Y1;X1;K\"Aave\"\nC;Y1;X2;K\"DataA1\"\n"
        "C;Y1;X3;K\"UnitID1\"\nC;Y1;X4;K\"levels\"\n"
        "C;Y2;X1;K\"Aave\"\nC;Y2;X2;K\"uobs\"\n"
        "C;Y2;X3;K\"ubsp\"\nC;Y2;X4;K\"1\"\nE\n";
    static char const balance_slk[] =
        "ID;PWXL;N;EBB;Y3;X1\n"
        "C;Y1;X1;K\"unitBalanceID\"\n"
        "C;Y2;X1;K\"uobs\"\nC;Y3;X1;K\"ubsp\"\nE\n";
    static char const ability_config[] =
        "[Aave]\nArt=BTNDestroyerForm.blp\nButtonpos=3,0\nTip=Destroyer Form\n"
        "[Advm]\nArt=BTNDevourMagic.blp\nButtonpos=0,2\nTip=Devour Magic\n"
        "[Afak]\nArt=BTNOrbOfDeathOn.blp\nButtonpos=1,2\nTip=Orb of Annihilation\n"
        "[Aabs]\nArt=BTNAbsorbMana.blp\nTip=Absorb Mana\n"
        "[ACmi]\nArt=PASBTNMagicImmunity.blp\nButtonpos=2,2\nTip=Spell Immunity\n";
    static UnitAbilities_t const destroyer_abilities = {
        .abilList = "Advm,Afak,Aave,Aabs,ACmi"
    };
    slkTestData_t *ability_rows, *old_abilities;
    slkTestData_t *balance_rows, *old_balance;
    UnitBalance_t destroyer_balance = { .id = MAKEFOURCC('u','b','s','p') };
    gameCommandButton_t buttons[16];
    edict_t *destroyer;
    uint8_t count;
    bool has_devour = false, has_orb = false, has_immunity = false, has_absorb = false;
    bool has_morph = false;

    reset_entities(); setup_test_world();
    ability_rows = parse_slk_string(abilities_slk);
    old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    balance_rows = parse_slk_string(balance_slk);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    destroyer = alloc_test_unit(MAKEFOURCC('u','b','s','p'), 0, 0);
    destroyer->data.UnitAbilities = (UnitAbilities_t *)&destroyer_abilities;
    destroyer->data.UnitBalance = &destroyer_balance;
    count = G_GetCommandButtons(destroyer, buttons, 16);
    FOR_LOOP(i, count) {
        if (!strcmp(buttons[i].command, "Advm")) {
            has_devour = true;
            T_EQ(buttons[i].x, 0);
            T_EQ(buttons[i].y, 2);
        }
        if (!strcmp(buttons[i].command, "Afak")) {
            has_orb = true;
            T_EQ(buttons[i].x, 1);
            T_EQ(buttons[i].y, 2);
        }
        if (!strcmp(buttons[i].command, "ACmi")) {
            has_immunity = true;
            T_EQ(buttons[i].x, 2);
            T_EQ(buttons[i].y, 2);
        }
        if (!strcmp(buttons[i].command, "Aabs")) {
            has_absorb = true;
            T_EQ(buttons[i].x, 3);
            T_EQ(buttons[i].y, 2);
        }
        has_morph |= !strcmp(buttons[i].command, "Aave");
    }
    T_ASSERT(has_devour);
    T_ASSERT(has_orb);
    T_ASSERT(has_immunity);
    T_ASSERT(has_absorb);
    T_ASSERT(!has_morph);
    G_TestPopAbilityConfig();
    G_SetSLKRows("AbilityData", old_abilities); free_slk_rows(ability_rows);
    G_SetSLKRows("UnitBalance", old_balance); free_slk_rows(balance_rows);
}

TEST(wc3_building, naga_royal_guard_resistant_skin_shows_disabled_passive_indicator) {
    static UnitAbilities_t const naga_royal_guard_abilities = {
        .abilList = "ACsk"
    };
    static cstring_t const ability_config =
        "[ACsk]\nArt=ReplaceableTextures\\PassiveButtons\\PASBTNResistantSkin.blp\n"
        "Buttonpos=2,2\nTip=Resistant Skin\n";
    gameCommandButton_t buttons[16];
    edict_t *naga_royal_guard;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    naga_royal_guard = alloc_test_unit(MAKEFOURCC('n','n','r','g'), 0, 0);
    naga_royal_guard->data.UnitAbilities = (UnitAbilities_t *)&naga_royal_guard_abilities;
    count = G_GetCommandButtons(naga_royal_guard, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "ACsk")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
        T_STREQ(buttons[i].art, "ReplaceableTextures\\PassiveButtons\\PASBTNResistantSkin.blp");
        T_STREQ(buttons[i].tooltip, "Resistant Skin");
    }
    T_ASSERT(found);
    G_TestPopAbilityConfig();
}

TEST(wc3_building, spell_breaker_feedback_shows_disabled_passive_indicator) {
    static UnitAbilities_t const spell_breaker_abilities = { .abilList = "Afbk" };
    gameCommandButton_t buttons[16];
    edict_t *spell_breaker;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    spell_breaker = alloc_test_unit(MAKEFOURCC('h','s','p','t'), 0, 0);
    spell_breaker->data.UnitAbilities = (UnitAbilities_t *)&spell_breaker_abilities;
    count = G_GetCommandButtons(spell_breaker, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Afbk")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);
}

TEST(wc3_building, draenei_elite_assassin_critical_strike_shows_disabled_passive_indicator) {
    static UnitAbilities_t const assassin_abilities = { .abilList = "ACct" };
    gameCommandButton_t buttons[16];
    edict_t *assassin;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    assassin = alloc_test_unit(MAKEFOURCC('n','d','e','a'), 0, 0);
    assassin->data.UnitAbilities = (UnitAbilities_t *)&assassin_abilities;
    count = G_GetCommandButtons(assassin, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "ACct")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
        T_STREQ(buttons[i].art, "ReplaceableTextures\\CommandButtons\\BTNCriticalStrike.blp");
        T_STREQ(buttons[i].tooltip, "Critical Strike");
    }
    T_ASSERT(found);
}

TEST(wc3_building, draenei_saboteur_liquid_fire_shows_disabled_passive_indicator) {
    static UnitAbilities_t const saboteur_abilities = { .abilList = "Aliq" };
    gameCommandButton_t buttons[16];
    edict_t *saboteur;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    saboteur = alloc_test_unit(MAKEFOURCC('n','d','s','a'), 0, 0);
    saboteur->data.UnitAbilities = (UnitAbilities_t *)&saboteur_abilities;
    count = G_GetCommandButtons(saboteur, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aliq")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
        T_STREQ(buttons[i].art, "ReplaceableTextures\\CommandButtons\\BTNLiquidFire.blp");
        T_STREQ(buttons[i].tooltip, "Liquid Fire");
    }
    T_ASSERT(found);
}

TEST(wc3_building, draenei_saboteur_healing_wave_is_an_enabled_command) {
    static UnitAbilities_t const saboteur_abilities = { .abilList = "Aliq,Ashm,AChv" };
    static cstring_t const ability_config =
        "[AChV]\nArt=ReplaceableTextures\\CommandButtons\\BTNHealingWave.blp\n"
        "Buttonpos=0,2\n"
        "[AChv]\nTip=Healing Wave\n"
        "Ubertip=Calls forth a wave of healing energy that bounces up to <AChv,DataB1> times, healing <AChv,DataA1> damage on the primary target. Each jump heals less damage.\n";
    gameCommandButton_t buttons[16];
    edict_t *saboteur;
    uint8_t count;
    bool found = false;
    bool found_hide = false;

    reset_entities();
    setup_test_world();
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    saboteur = alloc_test_unit(MAKEFOURCC('n','d','s','a'), 0, 0);
    saboteur->data.UnitAbilities = (UnitAbilities_t *)&saboteur_abilities;
    count = G_GetCommandButtons(saboteur, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "AChv")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
        T_STREQ(buttons[i].art, "ReplaceableTextures\\CommandButtons\\BTNHealingWave.blp");
        T_STREQ(buttons[i].tooltip, "Healing Wave");
        T_NOT_NULL(strstr(buttons[i].ubertip,
                          "Calls forth a wave of healing energy that bounces up to "));
        T_NOT_NULL(strstr(buttons[i].ubertip, "Each jump heals less damage."));
        T_EQ(buttons[i].x, 0);
        T_EQ(buttons[i].y, 2);
    }
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Ashm")) {
        found_hide = true;
        T_ASSERT(buttons[i].art[0]);
    }
    T_ASSERT(found);
    T_ASSERT(found_hide);
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "AChv")) {
        FOR_LOOP(j, count) if (!strcmp(buttons[j].command, "Ashm")) {
            T_ASSERT(buttons[i].x != buttons[j].x || buttons[i].y != buttons[j].y);
        }
    }
    G_TestPopAbilityConfig();
}

TEST(wc3_building, percent_tooltip_placeholders_expand_from_ability_data) {
    static UnitAbilities_t const unit_abilities = { .abilList = "Aspo" };
    static cstring_t const ability_config =
        "[Aspo]\nArt=ReplaceableTextures\\PassiveButtons\\PASBTNSlowPoison.blp\n"
        "Buttonpos=1,2\n"
        "Ubertip=\"A poison attack that deals <Aspo,DataA1> damage per second, and slows the target enemy's movement by <Aspo,DataB1,%>% and attack by <Aspo,DataC1,%>% for <Aspo,Dur1> seconds.\"\n";
    static char const ability_slk[] =
        "ID;PWXL;N;E\nB;X7;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"levels\"\n"
        "C;X4;K\"DataA1\"\nC;X5;K\"DataB1\"\nC;X6;K\"DataC1\"\nC;X7;K\"Dur1\"\n"
        "C;X1;Y2;K\"Aspo\"\nC;X2;K\"Aspo\"\nC;X3;K1\n"
        "C;X4;K4\nC;X5;K0.5\nC;X6;K0.25\nC;X7;K5\nE\n";
    gameCommandButton_t buttons[16];
    edict_t *unit;
    slkTestData_t *rows = parse_slk_string(ability_slk);
    slkTestData_t *old_rows;
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    old_rows = G_SetSLKRows("AbilityData", rows);
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    unit = alloc_test_unit(MAKEFOURCC('n','d','s','a'), 0, 0);
    unit->data.UnitAbilities = (UnitAbilities_t *)&unit_abilities;
    count = G_GetCommandButtons(unit, buttons, sizeof(buttons) / sizeof(buttons[0]));
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aspo")) {
        found = true;
        T_STREQ(buttons[i].ubertip,
                "A poison attack that deals 4 damage per second, and slows the target enemy's movement by 50% and attack by 25% for 5 seconds.");
    }
    T_ASSERT(found);
    G_TestPopAbilityConfig();
    G_SetSLKRows("AbilityData", old_rows);
    free_slk_rows(rows);
}

TEST(wc3_building, naga_production_buttons_have_distinct_command_card_cells) {
    static uint32_t const producers[] = {
        MAKEFOURCC('n','n','t','t'), MAKEFOURCC('n','n','s','g'), MAKEFOURCC('n','n','s','a')
    };
    static cstring_t const expected_trains[] = {
        "nmpe,nnmg", "nmyr,nsnp,nhyc", "nnsw,nwgs"
    };
    gameClient_t *client;
    gameCommandButton_t buttons[16];
    UnitData_t naga_unit_data = { .race = "naga" };
    static char const profile_slk[] =
        "ID;PWXL;N;E\nB;X2;Y4;D0\n"
        "C;X1;Y1;K\"id\"\nC;X2;K\"Trains\"\n"
        "C;X1;Y2;K\"nntt\"\nC;X2;K\"nmpe,nnmg\"\n"
        "C;X1;Y3;K\"nnsg\"\nC;X2;K\"nmyr,nsnp,nhyc\"\n"
        "C;X1;Y4;K\"nnsa\"\nC;X2;K\"nnsw,nwgs\"\nE\n";
    slkTestData_t *profile_rows, *old_profile_rows;

    setup_test_world();
    profile_rows = parse_slk_string(profile_slk);
    old_profile_rows = G_SetProfileRows(profile_rows);
    client = &game.clients[0];
    client->connected = true;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    for (uint32_t p = 0; p < sizeof(producers) / sizeof(producers[0]); p++) {
        edict_t *producer = alloc_test_unit(producers[p], 0.0f, 0.0f);
        UnitProfile_t const *profile = G_UnitProfile(producers[p]);
        uint8_t count;
        producer->data.UnitData = &naga_unit_data;
        producer->s.player = client->ps.number;
        T_STREQ(profile->trains, expected_trains[p]);
        count = G_GetCommandButtons(producer, buttons, sizeof(buttons) / sizeof(buttons[0]));

        char expected[4][5] = {{0}};
        uint32_t expected_count = 0;
        cstring_t cursor = expected_trains[p];
        while (*cursor && expected_count < sizeof(expected) / sizeof(expected[0])) {
            uint32_t n = 0;
            while (*cursor && *cursor != ',' && n < 4) expected[expected_count][n++] = *cursor++;
            if (*cursor == ',') cursor++;
            if (n == 4) expected_count++;
        }
        for (uint32_t i = 0; i < expected_count; i++) {
            bool found = false;
            FOR_LOOP(j, count) {
                if (!strcmp(buttons[j].command, expected[i])) {
                    found = true;
                    break;
                }
            }
            T_ASSERT(found);
        }
        FOR_LOOP(i, count) FOR_LOOP(j, i) {
            T_ASSERT(buttons[i].x != buttons[j].x || buttons[i].y != buttons[j].y);
        }
    }
    G_SetProfileRows(old_profile_rows);
    free_slk_rows(profile_rows);
}

TEST(wc3_building, orc_barracks_demolisher_does_not_overlap_grunt) {
    static char const profile_slk[] =
        "ID;PWXL;N;E\nB;X2;Y6;D0\n"
        "C;X1;Y1;K\"id\"\nC;X2;K\"Trains\"\n"
        "C;X1;Y2;K\"obar\"\nC;X2;K\"ogru,ohun,otbk,ocat\"\n"
        "C;X1;Y3;K\"ogru\"\nC;X1;Y4;K\"ohun\"\n"
        "C;X1;Y5;K\"otbk\"\nC;X1;Y6;K\"ocat\"\nE\n";
    static char const ability_config[] =
        "[ogru]\nArt=BTNGrunt.blp\nButtonpos=0,0\n"
        "[ohun]\nArt=BTNHeadhunter.blp\nButtonpos=1,0\n"
        "[otbk]\nArt=BTNTaurenBerserker.blp\nButtonpos=2,0\n"
        "[ocat]\nArt=BTNDemolisher.blp\nButtonpos=0,0\n";
    slkTestData_t *profile_rows = parse_slk_string(profile_slk);
    slkTestData_t *old_profile = G_SetProfileRows(profile_rows);
    gameClient_t *client;
    edict_t *barracks;
    gameCommandButton_t buttons[16], grunt, demolisher;
    uint8_t count;

    setup_test_world();
    client = &game.clients[0];
    client->connected = true;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    barracks = alloc_test_unit(MAKEFOURCC('o','b','a','r'), 0, 0);
    barracks->s.player = client->ps.number;
    T_ASSERT(G_TestPushAbilityConfig(ability_config));

    count = G_GetCommandButtons(barracks, buttons, 16);
    T_ASSERT(building_find_command(buttons, count, "ogru", &grunt));
    T_ASSERT(building_find_command(buttons, count, "ocat", &demolisher));
    T_ASSERT(grunt.x != demolisher.x || grunt.y != demolisher.y);

    G_TestPopAbilityConfig();
    G_SetProfileRows(old_profile);
    free_slk_rows(profile_rows);
}

TEST(wc3_building, setplayerabilityavailable_hides_human05_polymorph_command) {
    gameClient_t *client;
    edict_t *sorceress;
    UnitAbilities_t abilities = { .abilList = "Aply" };
    gameCommandButton_t buttons[16];
    uint8_t count;
    bool found;

    setup_test_world();
    client = &game.clients[0];
    client->ps.number = 0;
    sorceress = alloc_test_unit(MAKEFOURCC('h','s','o','r'), 0, 0);
    sorceress->s.player = client->ps.number;
    sorceress->data.UnitAbilities = &abilities;

    count = G_GetCommandButtons(sorceress, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) found = true;
    T_ASSERT(found);

    G_SetPlayerAbilityAvailable(client, FS_SLKKey("Aply"), false);
    {
        abilityitem_t item = S_AbilityItem(FS_SLKKey("Aply"));
        abilityCall_t call = MAKE(abilityCall_t, .item = &item);
        T_ASSERT(!S_AbilityMessage(sorceress, A_EXECUTE, &call));
        T_ASSERT(!S_AbilityMessage(sorceress, A_ORDER, &call));
    }
    count = G_GetCommandButtons(sorceress, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) found = true;
    T_ASSERT(!found);

    G_SetPlayerAbilityAvailable(client, FS_SLKKey("Aply"), true);
    count = G_GetCommandButtons(sorceress, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) found = true;
    T_ASSERT(found);
}

TEST(wc3_building, player_ability_availability_does_not_leak_to_unmapped_owner) {
    gameClient_t *fallback;
    edict_t *unit;
    UnitAbilities_t abilities = { .abilList = "Aply" };
    gameCommandButton_t buttons[16];
    uint8_t count;
    bool found;

    setup_test_world();
    fallback = &game.clients[MAX_PLAYERS - 1];
    unit = alloc_test_unit(MAKEFOURCC('h','s','o','r'), 0, 0);
    unit->s.player = MAX_PLAYERS; /* intentionally not mapped to a real client */
    unit->data.UnitAbilities = &abilities;

    G_SetPlayerAbilityAvailable(fallback, FS_SLKKey("Aply"), false);
    T_ASSERT(G_IsUnitAbilityAvailable(unit, FS_SLKKey("Aply")));
    count = G_GetCommandButtons(unit, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) found = true;
    T_ASSERT(found);
    G_SetPlayerAbilityAvailable(fallback, FS_SLKKey("Aply"), true);
}

TEST(wc3_building, player_ability_availability_grows_past_initial_capacity) {
    static char const digits[] = "0123456789";
    enum { ABILITY_COUNT = 96 };
    gameClient_t *client;
    uint32_t abilities[ABILITY_COUNT];

    setup_test_world();
    client = &game.clients[0];
    for (uint32_t i = 0; i < ABILITY_COUNT; i++) {
        abilities[i] = MAKEFOURCC('A', '0', digits[i / 10], digits[i % 10]);
        G_SetPlayerAbilityAvailable(client, abilities[i], false);
        T_ASSERT(!G_IsPlayerAbilityAvailable(client, abilities[i]));
    }
    T_EQ(client->jass.disabled_ability_count, (uint32_t)ABILITY_COUNT);
    T_ASSERT(client->jass.disabled_ability_capacity >= ABILITY_COUNT);

    G_SetPlayerAbilityAvailable(client, abilities[32], false);
    T_EQ(client->jass.disabled_ability_count, (uint32_t)ABILITY_COUNT);
    G_SetPlayerAbilityAvailable(client, abilities[32], true);
    T_ASSERT(G_IsPlayerAbilityAvailable(client, abilities[32]));
    T_ASSERT(!G_IsPlayerAbilityAvailable(client, abilities[95]));

    FOR_LOOP(i, ABILITY_COUNT) G_SetPlayerAbilityAvailable(client, abilities[i], true);
    T_EQ(client->jass.disabled_ability_count, 0u);
}

TEST(wc3_building, caster_training_gates_sorceress_and_priest_spell_tiers) {
    buildingCasterRows_t caster_rows;
    gameClient_t *client;
    edict_t *sorceress, *priest;
    UnitBalance_t sorceress_balance = { .upgrades = "Rhst" };
    UnitBalance_t priest_balance = { .upgrades = "Rhpt" };
    UnitAbilities_t sorceress_abilities = { .abilList = "Aivs,Aply" };
    UnitAbilities_t priest_abilities = { .abilList = "Adis,Ainf" };
    gameCommandButton_t buttons[16];
    uint32_t invisibility = MAKEFOURCC('A','i','v','s');
    uint32_t polymorph = MAKEFOURCC('A','p','l','y');
    uint32_t dispel = MAKEFOURCC('A','d','i','s');
    uint32_t inner_fire = MAKEFOURCC('A','i','n','f');
    uint32_t sorceress_training = MAKEFOURCC('R','h','s','t');
    uint32_t priest_training = MAKEFOURCC('R','h','p','t');
    uint8_t count;
    bool found;

    setup_test_world();
    caster_rows = building_install_caster_data();
    client = &game.clients[0];
    client->ps.number = 0;
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, MAKEFOURCC('R','h','s','t'), 1);
    G_SetPlayerTechMaxAllowed(client, MAKEFOURCC('R','h','p','t'), 1);
    sorceress = alloc_test_unit(MAKEFOURCC('h','s','o','r'), 0, 0);
    sorceress->s.player = client->ps.number;
    sorceress->data.UnitBalance = &sorceress_balance;
    sorceress->data.UnitAbilities = &sorceress_abilities;
    priest = alloc_test_unit(MAKEFOURCC('h','m','p','r'), 64, 0);
    priest->s.player = client->ps.number;
    priest->data.UnitBalance = &priest_balance;
    priest->data.UnitAbilities = &priest_abilities;

    count = G_GetCommandButtons(sorceress, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aivs")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) found = true;
    T_ASSERT(!found);

    count = G_GetCommandButtons(priest, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Adis")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Ainf")) found = true;
    T_ASSERT(!found);

    G_SetPlayerTechMaxAllowed(client, sorceress_training, 1);
    G_SetPlayerTechMaxAllowed(client, priest_training, 1);
    T_ASSERT(G_UnitAbilityResearchVisible(sorceress, invisibility));
    T_ASSERT(!G_UnitAbilityResearchVisible(sorceress, polymorph));
    T_ASSERT(G_UnitAbilityResearchVisible(priest, dispel));
    T_ASSERT(!G_UnitAbilityResearchVisible(priest, inner_fire));
    G_SetPlayerTechResearched(client, sorceress_training, 1);
    G_SetPlayerTechResearched(client, priest_training, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(sorceress, invisibility));
    T_ASSERT(G_UnitAbilityResearchAvailable(priest, dispel));
    G_SetPlayerTechResearched(client, sorceress_training, 0);
    G_SetPlayerTechResearched(client, priest_training, 0);

    G_SetPlayerTechMaxAllowed(client, sorceress_training, 2);
    G_SetPlayerTechMaxAllowed(client, priest_training, 2);
    T_ASSERT(G_UnitAbilityResearchVisible(sorceress, polymorph));
    T_ASSERT(!G_UnitAbilityResearchAvailable(sorceress, polymorph));
    T_ASSERT(G_UnitAbilityResearchVisible(priest, inner_fire));
    T_ASSERT(!G_UnitAbilityResearchAvailable(priest, inner_fire));
    count = G_GetCommandButtons(sorceress, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);
    count = G_GetCommandButtons(priest, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Ainf")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);
    {
        abilityitem_t item = S_AbilityItem(polymorph);
        abilityCall_t call = MAKE(abilityCall_t, .item = &item);
        T_ASSERT(!S_AbilityMessage(sorceress, A_EXECUTE, &call));
    }

    G_SetPlayerTechResearched(client, sorceress_training, 2);
    G_SetPlayerTechResearched(client, priest_training, 2);
    T_ASSERT(G_UnitAbilityResearchAvailable(sorceress, polymorph));
    T_ASSERT(G_UnitAbilityResearchAvailable(priest, inner_fire));
    count = G_GetCommandButtons(sorceress, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);
    count = G_GetCommandButtons(priest, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Ainf")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);

    /* A completed tier remains unusable when the map lowers its maximum. */
    G_SetPlayerTechMaxAllowed(client, sorceress_training, 1);
    G_SetPlayerTechMaxAllowed(client, priest_training, 1);
    T_ASSERT(!G_UnitAbilityResearchVisible(sorceress, polymorph));
    T_ASSERT(!G_UnitAbilityResearchAvailable(sorceress, polymorph));
    T_ASSERT(!G_UnitAbilityResearchVisible(priest, inner_fire));
    T_ASSERT(!G_UnitAbilityResearchAvailable(priest, inner_fire));
    {
        abilityitem_t item = S_AbilityItem(polymorph);
        abilityCall_t call = MAKE(abilityCall_t, .item = &item);
        T_ASSERT(!S_AbilityMessage(sorceress, A_EXECUTE, &call));
    }
    count = G_GetCommandButtons(sorceress, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Aply")) found = true;
    T_ASSERT(!found);

    G_SetPlayerTechMaxAllowed(client, sorceress_training, 2);
    G_SetPlayerTechMaxAllowed(client, priest_training, 2);
    G_SetPlayerTechResearched(client, sorceress_training, 0);
    G_SetPlayerTechResearched(client, priest_training, 0);
    G_SetPlayerTechMaxAllowed(client, sorceress_training, -1);
    G_SetPlayerTechMaxAllowed(client, priest_training, -1);
    building_restore_caster_data(caster_rows);
}

TEST(wc3_building, undead_caster_training_gates_banshee_and_necromancer_tiers) {
    buildingCasterRows_t caster_rows;
    gameClient_t *client;
    edict_t *banshee, *necromancer;
    gameCommandButton_t buttons[16];
    uint8_t count;
    UnitBalance_t banshee_balance = { .upgrades = "Ruba" };
    UnitBalance_t necromancer_balance = { .upgrades = "Rune" };
    UnitAbilities_t banshee_abilities = { .abilList = "Aam2,Aps2,Aams,Apos" };
    UnitAbilities_t necromancer_abilities = { .abilList = "Auhf,Acri" };
    uint32_t const banshee_training = MAKEFOURCC('R','u','b','a');
    uint32_t const necromancer_training = MAKEFOURCC('R','u','n','e');

    setup_test_world();
    caster_rows = building_install_caster_data();
    client = &game.clients[0];
    client->ps.number = 0;
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, banshee_training, 1);
    G_SetPlayerTechMaxAllowed(client, necromancer_training, 1);

    banshee = alloc_test_unit(MAKEFOURCC('u','b','a','n'), 64, 0);
    banshee->s.player = client->ps.number;
    banshee->data.UnitBalance = &banshee_balance;
    banshee->data.UnitAbilities = &banshee_abilities;
    necromancer = alloc_test_unit(MAKEFOURCC('u','n','e','c'), 128, 0);
    necromancer->s.player = client->ps.number;
    necromancer->data.UnitBalance = &necromancer_balance;
    necromancer->data.UnitAbilities = &necromancer_abilities;

    T_ASSERT(G_UnitAbilityResearchVisible(banshee, MAKEFOURCC('A','a','m','2')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','a','m','2')));
    T_ASSERT(G_UnitAbilityResearchVisible(banshee, MAKEFOURCC('A','a','m','s')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','a','m','s')));
    T_ASSERT(!G_UnitAbilityResearchVisible(banshee, MAKEFOURCC('A','p','s','2')));
    T_ASSERT(!G_UnitAbilityResearchVisible(banshee, MAKEFOURCC('A','p','o','s')));
    T_ASSERT(G_UnitAbilityResearchVisible(necromancer, MAKEFOURCC('A','u','h','f')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(necromancer, MAKEFOURCC('A','u','h','f')));
    T_ASSERT(!G_UnitAbilityResearchVisible(necromancer, MAKEFOURCC('A','c','r','i')));
    count = G_GetCommandButtons(necromancer, buttons, 16);
    {
        bool found = false;
        FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Auhf")) {
            found = true;
            T_ASSERT(buttons[i].disabled);
            T_NOT_NULL(strstr(buttons[i].ubertip, "Requires:"));
            T_NOT_NULL(strstr(buttons[i].ubertip, "Necromancer Adept Training"));
        }
        T_ASSERT(found);
    }

    G_SetPlayerTechResearched(client, banshee_training, 1);
    G_SetPlayerTechResearched(client, necromancer_training, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','a','m','2')));
    T_ASSERT(G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','a','m','s')));
    T_ASSERT(G_UnitAbilityResearchAvailable(necromancer, MAKEFOURCC('A','u','h','f')));
    count = G_GetCommandButtons(necromancer, buttons, 16);
    {
        bool found = false;
        FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Auhf")) {
            found = true;
            T_ASSERT(!buttons[i].disabled);
            T_ASSERT(!strstr(buttons[i].ubertip, "Requires:"));
        }
        T_ASSERT(found);
    }

    G_SetPlayerTechMaxAllowed(client, banshee_training, 2);
    G_SetPlayerTechMaxAllowed(client, necromancer_training, 2);
    T_ASSERT(G_UnitAbilityResearchVisible(banshee, MAKEFOURCC('A','p','s','2')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','p','s','2')));
    T_ASSERT(G_UnitAbilityResearchVisible(banshee, MAKEFOURCC('A','p','o','s')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','p','o','s')));
    T_ASSERT(G_UnitAbilityResearchVisible(necromancer, MAKEFOURCC('A','c','r','i')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(necromancer, MAKEFOURCC('A','c','r','i')));
    G_SetPlayerTechResearched(client, banshee_training, 2);
    G_SetPlayerTechResearched(client, necromancer_training, 2);
    T_ASSERT(G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','p','s','2')));
    T_ASSERT(G_UnitAbilityResearchAvailable(banshee, MAKEFOURCC('A','p','o','s')));
    T_ASSERT(G_UnitAbilityResearchAvailable(necromancer, MAKEFOURCC('A','c','r','i')));

    G_SetPlayerTechResearched(client, banshee_training, 0);
    G_SetPlayerTechResearched(client, necromancer_training, 0);
    G_SetPlayerTechMaxAllowed(client, banshee_training, -1);
    G_SetPlayerTechMaxAllowed(client, necromancer_training, -1);
    building_restore_caster_data(caster_rows);
}

TEST(wc3_building, orc_caster_training_gates_shaman_and_witch_doctor_spells) {
    buildingCasterRows_t caster_rows;
    gameClient_t *client;
    edict_t *shaman, *witch_doctor, *spirit_lodge;
    UnitBalance_t shaman_balance = { .upgrades = "Rost" };
    UnitBalance_t witch_doctor_balance = { .upgrades = "Rowd" };
    UnitAbilities_t shaman_abilities = { .abilList = "Ablo,Alsh,Apg2,Aion" };
    UnitAbilities_t witch_doctor_abilities = { .abilList = "Aeye,Ahwd,Asta,Aion" };
    UnitProfile_t spirit_lodge_profile = { .researches = "Rowd,Rost" };
    uint32_t const shaman_training = MAKEFOURCC('R','o','s','t');
    uint32_t const witch_doctor_training = MAKEFOURCC('R','o','w','d');
    int32_t next_level;
    char reason[128];

    setup_test_world();
    caster_rows = building_install_caster_data();
    client = &game.clients[0];
    client->ps.number = 0;
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, shaman_training, 1);
    G_SetPlayerTechMaxAllowed(client, witch_doctor_training, 1);
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;

    spirit_lodge = alloc_test_unit(MAKEFOURCC('o','s','l','d'), 0, 0);
    spirit_lodge->s.player = client->ps.number;
    spirit_lodge->s.flags |= EF_BUILDING;
    spirit_lodge->runtime.flags |= UNIT_BALANCE_BUILDING;
    spirit_lodge->data.UnitProfile = &spirit_lodge_profile;
    T_ASSERT(G_ProducerCanResearch(spirit_lodge, witch_doctor_training));
    T_ASSERT(G_ProducerCanResearch(spirit_lodge, shaman_training));
    T_EQ(G_GetResearchCommandState(client, spirit_lodge, witch_doctor_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 1);
    T_EQ(G_GetResearchCommandState(client, spirit_lodge, shaman_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 1);

    shaman = alloc_test_unit(MAKEFOURCC('o','s','h','m'), 64, 0);
    shaman->s.player = client->ps.number;
    shaman->data.UnitBalance = &shaman_balance;
    shaman->data.UnitAbilities = &shaman_abilities;
    witch_doctor = alloc_test_unit(MAKEFOURCC('o','d','o','c'), 128, 0);
    witch_doctor->s.player = client->ps.number;
    witch_doctor->data.UnitBalance = &witch_doctor_balance;
    witch_doctor->data.UnitAbilities = &witch_doctor_abilities;

    T_ASSERT(G_UnitAbilityResearchVisible(shaman, MAKEFOURCC('A','l','s','h')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(shaman, MAKEFOURCC('A','l','s','h')));
    T_ASSERT(!G_UnitAbilityResearchVisible(shaman, MAKEFOURCC('A','b','l','o')));
    T_ASSERT(G_UnitAbilityResearchVisible(witch_doctor, MAKEFOURCC('A','s','t','a')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(witch_doctor, MAKEFOURCC('A','s','t','a')));
    T_ASSERT(!G_UnitAbilityResearchVisible(witch_doctor, MAKEFOURCC('A','h','w','d')));

    G_SetPlayerTechResearched(client, shaman_training, 1);
    G_SetPlayerTechResearched(client, witch_doctor_training, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(shaman, MAKEFOURCC('A','l','s','h')));
    T_ASSERT(G_UnitAbilityResearchAvailable(witch_doctor, MAKEFOURCC('A','s','t','a')));
    T_EQ(G_GetResearchCommandState(client, spirit_lodge, witch_doctor_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_HIDDEN);
    G_SetPlayerTechMaxAllowed(client, witch_doctor_training, 2);
    T_EQ(G_GetResearchCommandState(client, spirit_lodge, witch_doctor_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 2);
    G_SetPlayerTechMaxAllowed(client, shaman_training, 2);
    T_EQ(G_GetResearchCommandState(client, spirit_lodge, shaman_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 2);
    T_ASSERT(G_UnitAbilityResearchVisible(shaman, MAKEFOURCC('A','b','l','o')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(shaman, MAKEFOURCC('A','b','l','o')));

    T_ASSERT(G_UnitAbilityResearchVisible(witch_doctor, MAKEFOURCC('A','h','w','d')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(witch_doctor, MAKEFOURCC('A','h','w','d')));
    G_SetPlayerTechResearched(client, witch_doctor_training, 2);
    T_ASSERT(G_UnitAbilityResearchAvailable(witch_doctor, MAKEFOURCC('A','h','w','d')));
    G_SetPlayerTechResearched(client, shaman_training, 2);
    T_ASSERT(G_UnitAbilityResearchAvailable(shaman, MAKEFOURCC('A','b','l','o')));
    T_EQ(G_GetResearchCommandState(client, spirit_lodge, witch_doctor_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_HIDDEN);

    G_SetPlayerTechResearched(client, shaman_training, 0);
    G_SetPlayerTechResearched(client, witch_doctor_training, 0);
    G_SetPlayerTechMaxAllowed(client, shaman_training, -1);
    G_SetPlayerTechMaxAllowed(client, witch_doctor_training, -1);
    building_restore_caster_data(caster_rows);
}

TEST(wc3_building, troll_berserker_research_transforms_existing_headhunters) {
    static char const upgrade_slk[] =
        "ID;PWXL;N;E\nB;X11;Y2;D0\n"
        "C;X1;Y1;K\"upgradeid\"\nC;X2;K\"used\"\nC;X3;K\"maxlevel\"\n"
        "C;X4;K\"effect1\"\nC;X5;K\"base1\"\nC;X6;K\"mod1\"\nC;X7;K\"code1\"\n"
        "C;X8;K\"effect2\"\nC;X9;K\"base2\"\nC;X10;K\"mod2\"\nC;X11;K\"code2\"\n"
        "C;X1;Y2;K\"Robk\"\nC;X2;K1\nC;X3;K1\n"
        "C;X4;K\"rtma\"\nC;X5;K1\nC;X7;K\"ohun\"\n"
        "C;X8;K\"rtma\"\nC;X9;K-1\nC;X11;K\"otbk\"\nE\n";
    static char const balance_slk[] =
        "ID;PWXL;N;E\nB;X2;Y3;D0\n"
        "C;X1;Y1;K\"unitBalanceID\"\nC;X2;K\"upgrades\"\n"
        "C;X1;Y2;K\"ohun\"\nC;X2;K\"Robk\"\n"
        "C;X1;Y3;K\"otbk\"\nC;X2;K\"Rxxx\"\nE\n";
    static char const ui_slk[] =
        "ID;PWXL;N;E\nB;X3;Y3;D0\n"
        "C;X1;Y1;K\"unitUIID\"\nC;X2;K\"file\"\nC;X3;K\"modelScale\"\n"
        "C;X1;Y2;K\"ohun\"\nC;X2;K\"Units\\\\Orc\\\\HeadHunter\\\\HeadHunter.mdx\"\nC;X3;K1\n"
        "C;X1;Y3;K\"otbk\"\nC;X2;K\"Units\\\\Orc\\\\TrollBerserker\\\\TrollBerserker.mdx\"\nC;X3;K1\nE\n";
    slkTestData_t *upgrade_rows, *old_upgrades;
    slkTestData_t *balance_rows, *old_balance, *ui_rows, *old_ui;
    UnitBalance_t headhunter_balance = { .upgrades = "Robk" };
    UnitBalance_t ordinary_balance = { .upgrades = "Rxxx" };
    gameClient_t *owner;
    edict_t *headhunter, *ordinary_headhunter;
    uint32_t const berserker_research = MAKEFOURCC('R','o','b','k');

    reset_entities();
    setup_test_world();
    upgrade_rows = parse_slk_string(upgrade_slk);
    old_upgrades = G_SetSLKRows("UpgradeData", upgrade_rows);
    balance_rows = parse_slk_string(balance_slk);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    ui_rows = parse_slk_string(ui_slk);
    old_ui = G_SetSLKRows("UnitUI", ui_rows);
    owner = &game.clients[0];
    memset(owner->tech, 0, sizeof(owner->tech));
    owner->ps.number = 0;
    headhunter = alloc_test_unit(MAKEFOURCC('o','h','u','n'), 0, 0);
    headhunter->s.player = owner->ps.number;
    headhunter->data.UnitBalance = &headhunter_balance;
    ordinary_headhunter = alloc_test_unit(MAKEFOURCC('o','h','u','n'), 64, 0);
    ordinary_headhunter->s.player = owner->ps.number;
    ordinary_headhunter->data.UnitBalance = &ordinary_balance;

    T_EQ(G_UpgradeData(berserker_research)->effect[0], MAKEFOURCC('r','t','m','a'));
    T_EQ(G_UpgradeData(berserker_research)->effectCode[0], MAKEFOURCC('o','h','u','n'));
    T_EQ(G_UpgradeData(berserker_research)->effect[1], MAKEFOURCC('r','t','m','a'));
    T_EQ(G_UpgradeData(berserker_research)->effectCode[1], MAKEFOURCC('o','t','b','k'));
    T_ASSERT(G_UnitUsesUpgrade(headhunter, berserker_research));
    T_ASSERT(!G_UnitUsesUpgrade(ordinary_headhunter, berserker_research));
    T_EQ(headhunter->class_id, MAKEFOURCC('o','h','u','n'));
    T_EQ(ordinary_headhunter->class_id, MAKEFOURCC('o','h','u','n'));

    G_SetPlayerTechResearched(owner, berserker_research, 1);

    T_EQ(headhunter->class_id, MAKEFOURCC('o','t','b','k'));
    T_EQ(ordinary_headhunter->class_id, MAKEFOURCC('o','h','u','n'));
    T_ASSERT(headhunter->inuse);

    G_SetPlayerTechResearched(owner, berserker_research, 0);
    G_SetSLKRows("UnitUI", old_ui); free_slk_rows(ui_rows);
    G_SetSLKRows("UnitBalance", old_balance); free_slk_rows(balance_rows);
    G_SetSLKRows("UpgradeData", old_upgrades);
    free_slk_rows(upgrade_rows);
}

TEST(wc3_building, night_elf_caster_training_gates_druid_and_dryad_spells) {
    buildingCasterRows_t caster_rows;
    gameClient_t *client;
    edict_t *druid, *dryad, *ancient_lore;
    UnitBalance_t druid_balance = { .upgrades = "Redc,Reuv,Repm,Reeb" };
    UnitBalance_t dryad_balance = { .upgrades = "Resw,Rerh,Resi,Reuv,Repm" };
    UnitAbilities_t druid_abilities = { .abilList = "Arej,Abrf" };
    UnitAbilities_t dryad_abilities = { .abilList = "Aadm" };
    UnitProfile_t ancient_lore_profile = { .researches = "Resi,Redc" };
    uint32_t const druid_training = MAKEFOURCC('R','e','d','c');
    uint32_t const dryad_training = MAKEFOURCC('R','e','s','i');
    int32_t next_level;
    char reason[128];

    setup_test_world();
    caster_rows = building_install_caster_data();
    client = &game.clients[0];
    client->ps.number = 0;
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, druid_training, 1);
    G_SetPlayerTechMaxAllowed(client, dryad_training, 1);
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 1000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 1000;

    ancient_lore = alloc_test_unit(MAKEFOURCC('e','a','o','e'), 0, 0);
    ancient_lore->s.player = client->ps.number;
    ancient_lore->s.flags |= EF_BUILDING;
    ancient_lore->runtime.flags |= UNIT_BALANCE_BUILDING;
    ancient_lore->data.UnitProfile = &ancient_lore_profile;
    T_ASSERT(G_ProducerCanResearch(ancient_lore, druid_training));
    T_ASSERT(G_ProducerCanResearch(ancient_lore, dryad_training));
    T_EQ(G_GetResearchCommandState(client, ancient_lore, druid_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 1);
    T_EQ(G_GetResearchCommandState(client, ancient_lore, dryad_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 1);

    druid = alloc_test_unit(MAKEFOURCC('e','d','o','c'), 64, 0);
    druid->s.player = client->ps.number;
    druid->data.UnitBalance = &druid_balance;
    druid->data.UnitAbilities = &druid_abilities;
    dryad = alloc_test_unit(MAKEFOURCC('e','d','r','y'), 128, 0);
    dryad->s.player = client->ps.number;
    dryad->data.UnitBalance = &dryad_balance;
    dryad->data.UnitAbilities = &dryad_abilities;

    T_ASSERT(G_UnitAbilityResearchVisible(druid, MAKEFOURCC('A','r','e','j')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(druid, MAKEFOURCC('A','r','e','j')));
    T_ASSERT(!G_UnitAbilityResearchVisible(druid, MAKEFOURCC('A','b','r','f')));
    T_ASSERT(G_UnitAbilityResearchVisible(dryad, MAKEFOURCC('A','a','d','m')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(dryad, MAKEFOURCC('A','a','d','m')));

    G_SetPlayerTechResearched(client, druid_training, 1);
    G_SetPlayerTechResearched(client, dryad_training, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(druid, MAKEFOURCC('A','r','e','j')));
    T_ASSERT(G_UnitAbilityResearchAvailable(dryad, MAKEFOURCC('A','a','d','m')));
    T_EQ(G_GetResearchCommandState(client, ancient_lore, druid_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_HIDDEN);

    G_SetPlayerTechMaxAllowed(client, druid_training, 2);
    T_EQ(G_GetResearchCommandState(client, ancient_lore, druid_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(next_level, 2);
    T_ASSERT(G_UnitAbilityResearchVisible(druid, MAKEFOURCC('A','b','r','f')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(druid, MAKEFOURCC('A','b','r','f')));
    G_SetPlayerTechResearched(client, druid_training, 2);
    T_ASSERT(G_UnitAbilityResearchAvailable(druid, MAKEFOURCC('A','b','r','f')));
    T_EQ(G_GetResearchCommandState(client, ancient_lore, druid_training,
                                   &next_level, reason, sizeof(reason)), BUILD_COMMAND_HIDDEN);

    G_SetPlayerTechResearched(client, druid_training, 0);
    G_SetPlayerTechResearched(client, dryad_training, 0);
    G_SetPlayerTechMaxAllowed(client, druid_training, -1);
    G_SetPlayerTechMaxAllowed(client, dryad_training, -1);
    building_restore_caster_data(caster_rows);
}

TEST(wc3_building, druid_of_talon_adept_training_unlocks_storm_crow_and_mana) {
    static const char ability_slk[] =
        "ID;PWXL;N;E\nB;X3;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"checkDep\"\n"
        "C;X1;Y2;K\"Arav\"\nC;X2;K\"Arav\"\nC;X3;K1\nE\n";
    gameClient_t *client;
    edict_t *talon;
    UnitBalance_t balance = { .upgrades = "Redt", .manaRegen = 0.0f };
    UnitAbilities_t abilities = { .abilList = "Arav" };
    slkTestData_t *upgrade_rows = NULL, *old_upgrades;
    slkTestData_t *ability_rows = parse_slk_string(ability_slk), *old_abilities;
    uint32_t const training = MAKEFOURCC('R','e','d','t');
    uint32_t const storm_crow = MAKEFOURCC('A','r','a','v');

    setup_test_world();
    old_upgrades = building_install_upgrade_data(&upgrade_rows);
    old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    client = &game.clients[0];
    client->ps.number = 0;
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, training, 2);
    talon = alloc_test_unit(MAKEFOURCC('e','d','o','t'), 0, 0);
    talon->s.player = client->ps.number;
    talon->data.UnitBalance = &balance;
    talon->data.UnitAbilities = &abilities;
    talon->mana.max_value = 0.0f;
    talon->mana.value = 0.0f;

    T_ASSERT(G_UnitAbilityResearchVisible(talon, storm_crow));
    T_ASSERT(!G_UnitAbilityResearchAvailable(talon, storm_crow));

    G_SetPlayerTechResearched(client, training, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(talon, storm_crow));
    T_FEQ(talon->mana.max_value, 100.0f, 0.001f);
    T_FEQ(talon->unit_state->mana_regen_bonus, 0.325f, 0.001f);

    G_SetPlayerTechResearched(client, training, 2);
    T_FEQ(talon->mana.max_value, 200.0f, 0.001f);
    T_FEQ(talon->unit_state->mana_regen_bonus, 0.65f, 0.001f);

    G_SetPlayerTechResearched(client, training, 0);
    G_SetPlayerTechMaxAllowed(client, training, -1);
    G_SetSLKRows("AbilityData", old_abilities);
    free_slk_rows(ability_rows);
    building_restore_upgrade_data(old_upgrades, upgrade_rows);
}

TEST(wc3_building, druid_of_talon_cyclone_requires_master_training) {
    static const char ability_slk[] =
        "ID;PWXL;N;E\nB;X3;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"checkDep\"\n"
        "C;X1;Y2;K\"Acyc\"\nC;X2;K\"Acyc\"\nC;X3;K1\nE\n";
    static UnitAbilities_t const talon_abilities = { .abilList = "Acyc" };
    static cstring_t const ability_config =
        "[Acyc]\nArt=ReplaceableTextures\\CommandButtons\\BTNCyclone.blp\n"
        "Buttonpos=1,2\nTip=Cyclone\n";
    gameClient_t *client;
    edict_t *talon;
    UnitBalance_t balance = { .upgrades = "Redt" };
    slkTestData_t *upgrade_rows = NULL, *old_upgrades;
    slkTestData_t *ability_rows = parse_slk_string(ability_slk), *old_abilities;
    uint32_t const training = MAKEFOURCC('R','e','d','t');
    uint32_t const cyclone = MAKEFOURCC('A','c','y','c');
    gameCommandButton_t buttons[16];
    uint8_t count;
    bool found;

    setup_test_world();
    old_upgrades = building_install_upgrade_data(&upgrade_rows);
    old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    client = &game.clients[0];
    client->ps.number = 0;
    memset(client->tech, 0, sizeof(client->tech));
    G_SetPlayerTechMaxAllowed(client, training, 2);
    talon = alloc_test_unit(MAKEFOURCC('e','d','o','t'), 0, 0);
    talon->s.player = client->ps.number;
    talon->data.UnitBalance = &balance;
    talon->data.UnitAbilities = &talon_abilities;
    T_ASSERT(G_TestPushAbilityConfig(ability_config));

    T_ASSERT(G_UnitAbilityResearchVisible(talon, cyclone));
    T_ASSERT(!G_UnitAbilityResearchAvailable(talon, cyclone));
    count = G_GetCommandButtons(talon, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Acyc")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(client, training, 1);
    T_ASSERT(!G_UnitAbilityResearchAvailable(talon, cyclone));
    count = G_GetCommandButtons(talon, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Acyc")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(client, training, 2);
    T_ASSERT(G_UnitAbilityResearchAvailable(talon, cyclone));
    count = G_GetCommandButtons(talon, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Acyc")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(client, training, 0);
    G_SetPlayerTechMaxAllowed(client, training, -1);
    G_TestPopAbilityConfig();
    G_SetSLKRows("AbilityData", old_abilities);
    free_slk_rows(ability_rows);
    building_restore_upgrade_data(old_upgrades, upgrade_rows);
}

TEST(wc3_building, rlev_dependency_uses_custom_upgrade_and_ability_rawcodes) {
    static const char upgrade_slk[] =
        "ID;PWXL;N;E\nB;X13;Y2;D0\n"
        "C;X1;Y1;K\"upgradeid\"\nC;X3;K\"maxlevel\"\n"
        "C;X10;K\"effect1\"\nC;X13;K\"code1\"\n"
        "C;X1;Y2;K\"Rxyz\"\nC;X3;K2\nC;X10;K\"rlev\"\nC;X13;K\"Axyz\"\nE\n";
    static const char ability_slk[] =
        "ID;PWXL;N;E\nB;X2;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\n"
        "C;X1;Y2;K\"Axyz\"\nC;X2;K\"Axyz\"\nE\n";
    UnitBalance_t balance = { .upgrades = "Rxyz" };
    UnitAbilities_t abilities = { .abilList = "Axyz" };
    edict_t *unit;
    slkTestData_t *rows = parse_slk_string(upgrade_slk), *old;
    slkTestData_t *ability_rows = parse_slk_string(ability_slk), *old_ability;
    uint32_t const training = MAKEFOURCC('R','x','y','z');
    uint32_t const custom_ability = MAKEFOURCC('A','x','y','z');

    setup_test_world();
    old = G_SetSLKRows("UpgradeData", rows);
    old_ability = G_SetSLKRows("AbilityData", ability_rows);
    unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    unit->s.player = game.clients[0].ps.number;
    unit->data.UnitBalance = &balance;
    unit->data.UnitAbilities = &abilities;
    T_ASSERT(!G_UnitAbilityResearchAvailable(unit, custom_ability));
    G_SetPlayerTechResearched(&game.clients[0], training, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(unit, custom_ability));
    G_SetPlayerTechResearched(&game.clients[0], training, 0);
    G_SetSLKRows("AbilityData", old_ability);
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(ability_rows);
    free_slk_rows(rows);
}

TEST(wc3_building, mountain_giant_skin_indicators_follow_research_state) {
    static char const upgrade_slk[] =
        "ID;PWXL;N;E\nB;X8;Y3;D0\n"
        "C;X1;Y1;K\"upgradeid\"\nC;X3;K\"maxlevel\"\nC;X6;K\"used\"\n"
        "C;X1;Y2;K\"Rehs\"\nC;X3;K1\nC;X6;K1\n"
        "C;X1;Y3;K\"Rers\"\nC;X3;K1\nC;X6;K1\nE\n";
    static char const ability_slk[] =
        "ID;PWXL;N;E\nB;X2;Y3;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\n"
        "C;X1;Y2;K\"Assk\"\nC;X2;K\"Assk\"\n"
        "C;X1;Y3;K\"Arsk\"\nC;X2;K\"Arsk\"\nE\n";
    static char const config[] =
        "[Assk]\nArt=BTN\nButtonpos=0,0\nTip=Hardened Skin\n"
        "[Arsk]\nArt=BTN\nButtonpos=1,0\nTip=Resistant Skin\n";
    UnitBalance_t balance = { .upgrades = "Rehs,Rers" };
    UnitAbilities_t abilities = { .abilList = "Assk,Arsk" };
    slkTestData_t *upgrades = parse_slk_string(upgrade_slk), *old_upgrades;
    slkTestData_t *ability_rows = parse_slk_string(ability_slk), *old_abilities;
    gameCommandButton_t buttons[16];
    edict_t *giant;
    uint8_t count;
    bool hardened, resistant;

    reset_entities(); setup_test_world();
    old_upgrades = G_SetSLKRows("UpgradeData", upgrades);
    old_abilities = G_SetSLKRows("AbilityData", ability_rows);
    T_ASSERT(G_TestPushAbilityConfig(config));
    game.clients[0].ps.number = 0;
    memset(game.clients[0].tech, 0, sizeof(game.clients[0].tech));
    giant = alloc_test_unit(MAKEFOURCC('e','m','t','g'), 0, 0);
    giant->s.player = 0;
    giant->data.UnitBalance = &balance;
    giant->data.UnitAbilities = &abilities;

    count = G_GetCommandButtons(giant, buttons, 16);
    hardened = resistant = false;
    FOR_LOOP(i, count) {
        if (!strcmp(buttons[i].command, "Assk")) { hardened = true; T_ASSERT(buttons[i].disabled && buttons[i].indicator_dimmed); }
        if (!strcmp(buttons[i].command, "Arsk")) { resistant = true; T_ASSERT(buttons[i].disabled && buttons[i].indicator_dimmed); }
    }
    T_ASSERT(hardened && resistant);
    G_SetPlayerTechResearched(&game.clients[0], MAKEFOURCC('R','e','h','s'), 1);
    G_SetPlayerTechResearched(&game.clients[0], MAKEFOURCC('R','e','r','s'), 1);
    count = G_GetCommandButtons(giant, buttons, 16);
    hardened = resistant = false;
    FOR_LOOP(i, count) {
        if (!strcmp(buttons[i].command, "Assk")) { hardened = true; T_ASSERT(buttons[i].disabled && !buttons[i].indicator_dimmed); }
        if (!strcmp(buttons[i].command, "Arsk")) { resistant = true; T_ASSERT(buttons[i].disabled && !buttons[i].indicator_dimmed); }
    }
    T_ASSERT(hardened && resistant);
    G_TestPopAbilityConfig();
    G_SetSLKRows("AbilityData", old_abilities); free_slk_rows(ability_rows);
    G_SetSLKRows("UpgradeData", old_upgrades); free_slk_rows(upgrades);
}

TEST(wc3_building, training_research_state_does_not_leak_to_unmapped_owner) {
    buildingCasterRows_t caster_rows;
    gameClient_t *fallback;
    edict_t *unit;
    UnitBalance_t balance = { .upgrades = "Rhst" };
    uint32_t const invisibility = MAKEFOURCC('A','i','v','s');
    uint32_t const training = MAKEFOURCC('R','h','s','t');

    setup_test_world();
    caster_rows = building_install_caster_data();
    fallback = &game.clients[MAX_PLAYERS - 1];
    unit = alloc_test_unit(MAKEFOURCC('h','s','o','r'), 0, 0);
    unit->s.player = MAX_PLAYERS;
    unit->data.UnitBalance = &balance;
    G_SetPlayerTechResearched(fallback, training, 1);
    T_ASSERT(!G_UnitAbilityResearchAvailable(unit, invisibility));
    G_SetPlayerTechResearched(fallback, training, 0);
    building_restore_caster_data(caster_rows);
}

TEST(wc3_building, town_hall_and_tree_of_life_show_train_and_upgrade_buttons) {
    static const char balance_slk[] =
        "ID;PWXL;N;E\nB;X5;Y7;D0\n"
        "C;X1;Y1;K\"unitBalanceID\"\nC;X2;K\"realHP\"\n"
        "C;X3;K\"goldcost\"\nC;X4;K\"lumbercost\"\nC;X5;K\"isbldg\"\n"
        "C;X1;Y2;K\"htow\"\nC;X2;K1000\nC;X5;K1\n"
        "C;X1;Y3;K\"hpea\"\nC;X2;K250\n"
        "C;X1;Y4;K\"hkee\"\nC;X2;K1400\nC;X5;K1\n"
        "C;X1;Y5;K\"etol\"\nC;X2;K1300\nC;X5;K1\n"
        "C;X1;Y6;K\"ewsp\"\nC;X2;K120\n"
        "C;X1;Y7;K\"etoa\"\nC;X2;K1600\nC;X5;K1\nE\n";
    static const char ui_slk[] =
        "ID;PWXL;N;E\nB;X3;Y5;D0\n"
        "C;X1;Y1;K\"unitUIID\"\nC;X2;K\"isbldg\"\nC;X3;K\"file\"\n"
        "C;X1;Y2;K\"htow\"\nC;X2;K1\nC;X3;K\"TestUI\\\\Models\\\\ui_panel.mdx\"\n"
        "C;X1;Y3;K\"hkee\"\nC;X2;K1\nC;X3;K\"TestUI\\\\Models\\\\ui_panel.mdx\"\n"
        "C;X1;Y4;K\"etol\"\nC;X2;K1\nC;X3;K\"TestUI\\\\Models\\\\ui_panel.mdx\"\n"
        "C;X1;Y5;K\"etoa\"\nC;X2;K1\nC;X3;K\"TestUI\\\\Models\\\\ui_panel.mdx\"\nE\n";
    static const char profile_slk[] =
        "ID;PWXL;N;E\nB;X3;Y5;D0\n"
        "C;X1;Y1;K\"id\"\nC;X2;K\"Trains\"\nC;X3;K\"Upgrade\"\n"
        "C;X1;Y2;K\"htow\"\nC;X2;K\"hpea\"\nC;X3;K\"hkee\"\n"
        "C;X1;Y3;K\"hpea\"\nC;X1;Y4;K\"hkee\"\n"
        "C;X1;Y5;K\"etol\"\nC;X2;K\"ewsp\"\nC;X3;K\"etoa\"\n"
        "C;X1;Y6;K\"ewsp\"\nC;X1;Y7;K\"etoa\"\nE\n";
    uint32_t const town_hall_id = MAKEFOURCC('h','t','o','w');
    uint32_t const tree_id = MAKEFOURCC('e','t','o','l');
    uint32_t const peasant_id = MAKEFOURCC('h','p','e','a');
    uint32_t const keep_id = MAKEFOURCC('h','k','e','e');
    uint32_t const wisp_id = MAKEFOURCC('e','w','s','p');
    uint32_t const ages_id = MAKEFOURCC('e','t','o','a');
    gameClient_t *client;
    edict_t *town_hall, *tree;
    /* Aent precedes Aro1 so rooting eligibility performs a nested ability-list
     * scan while the HUD is consuming this same parser's segment buffer. */
    UnitAbilities_t tree_abilities = { .abilList = "Aent,Aro1" };
    umove_t birth = { .think = ai_birth };
    gameCommandButton_t buttons[16];
    slkTestData_t *balance_rows, *old_balance, *ui_rows, *old_ui, *profile_rows, *old_profile;
    uint8_t count;
    bool found_train, found_upgrade;

    setup_test_world();
    balance_rows = parse_slk_string(balance_slk);
    ui_rows = parse_slk_string(ui_slk);
    profile_rows = parse_slk_string(profile_slk);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    old_ui = G_SetSLKRows("UnitUI", ui_rows);
    old_profile = G_SetProfileRows(profile_rows);
    client = &game.clients[0];
    client->connected = true;
    client->ps.number = 0;
    town_hall = alloc_test_unit(town_hall_id, 0, 0);
    tree = alloc_test_unit(tree_id, 128, 0);
    town_hall->s.player = tree->s.player = client->ps.number;
    town_hall->data.UnitProfile = (UnitProfile_t *)G_UnitProfile(town_hall_id);
    tree->data.UnitProfile = (UnitProfile_t *)G_UnitProfile(tree_id);
    tree->data.UnitAbilities = &tree_abilities;
    tree->s.flags |= EF_BUILDING;
    tree->aiflags |= AI_IMMOBILE;
    town_hall->currentmove = tree->currentmove = &birth;

    T_ASSERT(G_ProducerCanTrain(town_hall, peasant_id));
    T_ASSERT(G_ProducerCanUpgrade(town_hall, keep_id));
    count = G_GetCommandButtons(town_hall, buttons, 16);
    found_train = found_upgrade = false;
    FOR_LOOP(i, count) {
        if (!strcmp(buttons[i].command, "hpea")) found_train = true;
        if (!strcmp(buttons[i].command, "hkee")) found_upgrade = true;
    }
    T_ASSERT(found_train);
    T_ASSERT(found_upgrade);

    T_ASSERT(S_AncientIsRooted(tree));
    T_STREQ(G_UnitProfile(tree_id)->trains, "ewsp");
    T_STREQ(G_UnitProfile(tree_id)->upgrade, "etoa");
    T_ASSERT(G_ProducerCanTrain(tree, wisp_id));
    T_ASSERT(G_ProducerCanUpgrade(tree, ages_id));
    T_EQ(G_GetTrainCommandState(client, tree, wisp_id, NULL, 0), BUILD_COMMAND_AVAILABLE);
    T_EQ(G_GetBuildingUpgradeCommandState(&(buildingUpgradeCommandParams_t){
        .client = client, .producer = tree, .unit_id = ages_id }), BUILD_COMMAND_AVAILABLE);
    count = G_GetCommandButtons(tree, buttons, 16);
    found_train = found_upgrade = false;
    FOR_LOOP(i, count) {
        if (!strcmp(buttons[i].command, "ewsp")) found_train = true;
        if (!strcmp(buttons[i].command, "etoa")) found_upgrade = true;
    }
    T_ASSERT(found_train);
    T_ASSERT(found_upgrade);

    G_SetSLKRows("UnitUI", old_ui);
    G_SetSLKRows("UnitBalance", old_balance);
    G_SetProfileRows(old_profile);
    free_slk_rows(ui_rows);
    free_slk_rows(balance_rows);
    free_slk_rows(profile_rows);
}

static void building_assert_tree_attachment_art(edict_t *tree, cstring_t animation_props) {
    uint32_t const atol = MAKEFOURCC('A','t','o','l');
    uint32_t const expected[3] = {
        G_RegisterModel("TestUI\\Models\\anim_pulse.mdx"),
        G_RegisterModel("TestUI\\Models\\anim_projectile.mdx"),
        G_RegisterModel("Buildings\\Other\\ElvenFishVillageBuildingRuined2\\ElvenFishVillageBuildingRuined2.mdx")
    };
    uint32_t found[3] = {0};
    T_ASSERT(expected[0] && expected[1] && expected[2]);
    FILTER_EDICTS(effect, effect->status_effect_code == atol && effect->goalentity == tree) {
        bool matched = false;
        T_STREQ(effect->animation_props, animation_props);
        T_STREQ(effect->animation_request, "birth");
        FOR_LOOP(i, 3) if (effect->s.model == expected[i]) { found[i]++; matched = true; }
        T_ASSERT(matched);
    }
    T_EQ(found[0], 1);
    T_EQ(found[1], 1);
    T_EQ(found[2], 1);
}

TEST(wc3_building, tree_of_life_attachments_refresh_with_upgrade_animation_properties) {
    static cstring_t const ability_config =
        "[Atol]\n"
        "Targetart=TestUI\\Models\\anim_pulse.mdx,TestUI\\Models\\anim_projectile.mdx,Buildings\\Other\\ElvenFishVillageBuildingRuined2\\ElvenFishVillageBuildingRuined2.mdx\n"
        "Targetattachcount=3\nTargetattach=origin\n"
        "Targetattach1=hand,left\nTargetattach2=hand,right\n";
    static UnitAbilities_t const abilities = { .abilList = "Atol" };
    static UnitProfile_t const life = { .attachmentAnimProps = "large" };
    static UnitProfile_t const ages = { .attachmentAnimProps = "upgrade,first,large" };
    static UnitProfile_t const eternity = { .attachmentAnimProps = "upgrade,second,large" };
    uint32_t const atol = MAKEFOURCC('A','t','o','l');
    edict_t *tree;

    reset_entities();
    setup_test_world();
    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    tree = alloc_test_unit(MAKEFOURCC('e','t','o','l'), 64.0f, 64.0f);
    tree->svflags |= SVF_MONSTER;
    tree->data.UnitAbilities = &abilities;
    tree->data.UnitProfile = &life;
    globals.num_edicts = MAX(globals.num_edicts, (uint32_t)(tree - globals.edicts + 1));

    S_UnitAbilityEvent(tree, A_UNIT_INIT);
    building_assert_tree_attachment_art(tree, "large");

    /* G_TransformUnitType dispatches A_UNIT_INIT after rebinding to the new
     * UnitProfile. The passive must replace old art so attached models select
     * the authored tier-specific Birth/Stand sequence family. */
    tree->data.UnitProfile = &ages;
    S_UnitAbilityEvent(tree, A_UNIT_INIT);
    building_assert_tree_attachment_art(tree, "upgrade,first,large");

    tree->data.UnitProfile = &eternity;
    S_UnitAbilityEvent(tree, A_UNIT_INIT);
    building_assert_tree_attachment_art(tree, "upgrade,second,large");

    S_DisableAbility(tree, atol);
    {
        uint32_t count = 0;
        FILTER_EDICTS(effect, effect->status_effect_code == atol && effect->goalentity == tree) count++;
        T_EQ(count, 0);
    }
    G_TestPopAbilityConfig();
}

TEST(wc3_building, gate_only_dependency_disables_cannibalize_until_researched) {
    gameClient_t *client;
    edict_t *unit;
    UnitBalance_t balance = { .upgrades = "Ruac" };
    UnitAbilities_t abilities = { .abilList = "Acan" };
    gameCommandButton_t buttons[16];
    slkTestData_t *rows = NULL, *old, *ability_rows, *old_ability;
    uint32_t const cannibalize_research = MAKEFOURCC('R','u','a','c');
    uint32_t const cannibalize = MAKEFOURCC('A','c','a','n');
    uint8_t count;
    bool found;

    setup_test_world();
    old = building_install_upgrade_data(&rows);
    ability_rows = parse_slk_string(building_dependency_ability_slk);
    old_ability = G_SetSLKRows("AbilityData", ability_rows);
    client = &game.clients[0];
    unit = alloc_test_unit(MAKEFOURCC('u','g','h','o'), 0, 0);
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->data.UnitAbilities = &abilities;
    memset(client->tech, 0, sizeof(client->tech));

    T_ASSERT(!G_UnitAbilityResearchAvailable(unit, cannibalize));
    /* Shared comment words cannot create a relation for an unrelated rawcode. */
    T_ASSERT(G_UnitAbilityResearchAvailable(unit, MAKEFOURCC('A','x','y','z')));
    count = G_GetCommandButtons(unit, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Acan")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(client, cannibalize_research, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(unit, cannibalize));
    count = G_GetCommandButtons(unit, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Acan")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetSLKRows("AbilityData", old_ability);
    free_slk_rows(ability_rows);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_caster_mana_effects_update_existing_units) {
    gameClient_t *client = &game.clients[0];
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','s','o','r'), 0, 0);
    UnitBalance_t balance = { .upgrades = "Rhst", .manaRegen = 0.5f };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const training = MAKEFOURCC('R','h','s','t');

    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->mana.max_value = 200.0f;
    unit->mana.value = 0.0f;

    G_SetPlayerTechResearched(client, training, 1);
    T_FEQ(unit->mana.max_value, 300.0f, 0.001f);
    T_FEQ(unit->mana.value, 100.0f, 0.001f);
    T_FEQ(unit->unit_state->mana_regen_bonus, 0.325f, 0.001f);

    G_SetPlayerTechResearched(client, training, 2);
    T_FEQ(unit->mana.max_value, 400.0f, 0.001f);
    T_FEQ(unit->mana.value, 200.0f, 0.001f);
    T_FEQ(unit->unit_state->mana_regen_bonus, 0.65f, 0.001f);

    G_SetPlayerTechResearched(client, training, 0);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, researched_mana_survives_hero_recompute_with_item_bonus) {
    gameClient_t *client = &game.clients[0];
    edict_t *unit, *future;
    UnitBalance_t balance;
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const training = MAKEFOURCC('R','h','s','t');

    setup_test_world();
    unit = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    balance = *unit->data.UnitBalance;
    balance.maxMana = 200.0f;
    balance.upgrades = "Rhst";
    memset(client->tech, 0, sizeof(client->tech));
    unit->s.player = client->ps.number;
    unit->data.UnitBalance = &balance;
    unit->unit_state->hero.intel = balance.intelligence;
    unit->mana.max_value = 200.0f;
    unit->mana.value = 0.0f;

    G_SetPlayerTechResearched(client, training, 1);
    T_FEQ(unit->mana.max_value, 300.0f, 0.001f);
    G_ApplyTemporaryMaxManaBonus(unit, 50.0f);
    T_FEQ(unit->mana.max_value, 350.0f, 0.001f);

    future = alloc_test_unit(MAKEFOURCC('H','p','a','l'), 0, 0);
    future->s.player = client->ps.number;
    future->data.UnitBalance = &balance;
    future->unit_state->hero.intel = balance.intelligence;
    future->mana.max_value = 200.0f;
    G_RecomputeHeroStats(future);
    G_ApplyPlayerUpgradesToUnit(future);
    T_FEQ(future->mana.max_value, 300.0f, 0.001f);

    unit->unit_state->hero.intel++;
    G_RecomputeHeroStats(unit);
    T_FEQ(unit->mana.max_value, 365.0f, 0.001f);

    G_SetPlayerTechResearched(client, training, 0);
    T_FEQ(unit->mana.max_value, 265.0f, 0.001f);
    T_FEQ(future->mana.max_value, 200.0f, 0.001f);
    G_ApplyTemporaryMaxManaBonus(unit, -50.0f);
    T_FEQ(unit->mana.max_value, 215.0f, 0.001f);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, status_upgrade_families_follow_unit_upgrades_used) {
    gameClient_t *client = &game.clients[0];
    edict_t *footman = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 0, 0);
    edict_t *rifleman = alloc_test_unit(MAKEFOURCC('h','r','i','f'), 0, 0);
    edict_t *building = alloc_test_unit(MAKEFOURCC('h','b','l','a'), 0, 0);
    edict_t *peasant = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    UnitBalance_t footman_balance = { .upgrades = "Rhme,Rhar" };
    UnitBalance_t rifleman_balance = { .upgrades = "Rhla,Rhra,Rhri,Rhpm,Rguv" };
    UnitBalance_t building_balance = { .upgrades = "Rhac,Rgfo" };
    UnitBalance_t peasant_balance = { .upgrades = "Rhlh,Rguv" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    uint32_t const melee = MAKEFOURCC('R','h','m','e');
    uint32_t const heavy_armor = MAKEFOURCC('R','h','a','r');
    uint32_t const ranged = MAKEFOURCC('R','h','r','a');
    uint32_t const light_armor = MAKEFOURCC('R','h','l','a');
    uint32_t const building_armor = MAKEFOURCC('R','h','a','c');

    memset(client->tech, 0, sizeof(client->tech));
    footman->data.UnitBalance = &footman_balance;
    rifleman->data.UnitBalance = &rifleman_balance;
    building->data.UnitBalance = &building_balance;
    peasant->data.UnitBalance = &peasant_balance;

    T_EQ(G_GetUnitUpgradeForClass(footman, "melee"), melee);
    T_EQ(G_GetUnitUpgradeForClass(footman, "armor"), heavy_armor);
    T_EQ(G_GetUnitUpgradeForClass(rifleman, "ranged"), ranged);
    T_EQ(G_GetUnitUpgradeForClass(rifleman, "armor"), light_armor);
    T_EQ(G_GetUnitUpgradeForClass(building, "armor"), building_armor);
    T_EQ(G_GetUnitUpgradeForClass(building, "melee"), 0);
    T_EQ(G_GetUnitUpgradeForClass(peasant, "melee"), 0);
    T_EQ(G_GetUnitUpgradeForClass(peasant, "armor"), 0);

    G_SetPlayerTechResearched(client, heavy_armor, 1);
    T_EQ(G_GetPlayerTechResearchedLevel(client, heavy_armor), 1);
    T_EQ(G_GetPlayerTechResearchedLevel(client, building_armor), 0);
    T_EQ(G_GetPlayerTechResearchedLevel(client, light_armor), 0);

    G_SetPlayerTechResearched(client, heavy_armor, 0);
    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, tech_count_includes_owned_structures_and_research) {
    gameClient_t *client = &game.clients[0];
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    edict_t *building = alloc_test_unit(barracks, 0, 0);

    building->s.player = client->ps.number;
    building->svflags |= SVF_MONSTER;
    G_SetPlayerTechResearched(client, barracks, 1);

    T_EQ(G_GetPlayerTechCountValue(client, barracks), 2);

    building->svflags |= SVF_DEADMONSTER;
    T_EQ(G_GetPlayerTechCountValue(client, barracks), 1);
}

TEST(wc3_building, building_charge_checks_and_deducts_resources) {
    gameClient_t *client = &game.clients[0];
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    UnitBalance_t const *balance = G_UnitBalance(barracks);

    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = balance->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = balance->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED] = 0;

    T_ASSERT(G_ChargeBuilding(client, barracks));
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 0);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 0);
}

TEST(wc3_building, build_command_state_covers_available_hidden_unaffordable_and_absent) {
    gameClient_t *client = &game.clients[0];
    edict_t *worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    UnitProfile_t worker_profile = { .builds = "hbar" };
    char reason[128];

    worker->data.UnitProfile = &worker_profile;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_EQ(G_GetBuildCommandState(client, worker, barracks, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    G_SetPlayerTechMaxAllowed(client, barracks, 0);
    T_EQ(G_GetBuildCommandState(client, worker, barracks, reason, sizeof(reason)), BUILD_COMMAND_HIDDEN);

    memset(client->tech, 0, sizeof(client->tech));
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 0;
    T_EQ(G_GetBuildCommandState(client, worker, barracks, reason, sizeof(reason)), BUILD_COMMAND_UNAFFORDABLE);
    T_STREQ(reason, "Nogold");

    worker_profile.builds = "hfoo";
    T_EQ(G_GetBuildCommandState(client, worker, barracks, reason, sizeof(reason)), BUILD_COMMAND_ABSENT);
}

TEST(wc3_building, mobile_builders_keep_race_build_menu_button) {
    static char const balance_slk[] =
        "ID;PWXL;N;E\nB;X2;Y5;D0\n"
        "C;X1;Y1;K\"unitBalanceID\"\nC;X2;K\"isbldg\"\n"
        "C;X1;Y2;K\"hbar\"\nC;X2;K1\n"
        "C;X1;Y3;K\"obar\"\nC;X2;K1\n"
        "C;X1;Y4;K\"uzig\"\nC;X2;K1\n"
        "C;X1;Y5;K\"earc\"\nC;X2;K1\nE\n";
    static char const profile_slk[] =
        "ID;PWXL;N;EBB;Y5;X2\n"
        "C;Y1;X1;K\"id\"\nC;Y1;X2;K\"Builds\"\n"
        "C;Y2;X1;K\"hpea\"\nC;Y2;X2;K\"hbar\"\n"
        "C;Y3;X1;K\"opeo\"\nC;Y3;X2;K\"obar\"\n"
        "C;Y4;X1;K\"uaco\"\nC;Y4;X2;K\"uzig\"\n"
        "C;Y5;X1;K\"ewsp\"\nC;Y5;X2;K\"earc\"\nE\n";
    uint32_t const builders[] = {
        MAKEFOURCC('h','p','e','a'), MAKEFOURCC('o','p','e','o'),
        MAKEFOURCC('u','a','c','o'), MAKEFOURCC('e','w','s','p')
    };
    uint32_t const builders_count = sizeof(builders) / sizeof(builders[0]);
    slkTestData_t *balance_rows = parse_slk_string(balance_slk);
    slkTestData_t *old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    slkTestData_t *rows = parse_slk_string(profile_slk);
    slkTestData_t *old = G_SetProfileRows(rows);

    setup_test_world();
    game.clients[0].connected = true;
    game.clients[0].ps.number = 0;
    FOR_LOOP(i, builders_count) {
        edict_t *worker = alloc_test_unit(builders[i], 0.0f, 0.0f);
        worker->data.UnitProfile = (UnitProfile_t *)G_UnitProfile(builders[i]);
        worker->s.player = game.clients[0].ps.number;
        T_ASSERT(!(worker->runtime.flags & UNIT_BALANCE_BUILDING));
        T_ASSERT(G_UnitHasBuildMenu(worker));
    }

    G_SetProfileRows(old);
    G_SetSLKRows("UnitBalance", old_balance);
    free_slk_rows(rows);
    free_slk_rows(balance_rows);
}

TEST(wc3_building, build_menu_button_is_hidden_when_every_build_is_hidden) {
    static char const profile_slk[] =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"id\"\nC;Y1;X2;K\"Builds\"\n"
        "C;Y2;X1;K\"hpea\"\nC;Y2;X2;K\"hbar\"\nE\n";
    gameClient_t *client = &game.clients[0];
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    slkTestData_t *rows = parse_slk_string(profile_slk);
    slkTestData_t *old = G_SetProfileRows(rows);
    gameCommandButton_t buttons[16];
    uint32_t const button_capacity = sizeof(buttons) / sizeof(buttons[0]);
    edict_t *worker;
    uint8_t count;
    bool found_build = false;

    setup_test_world();
    client->ps.number = 0;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0.0f, 0.0f);
    worker->s.player = client->ps.number;
    G_SetPlayerTechMaxAllowed(client, barracks, 0);

    T_EQ(G_GetBuildCommandState(client, worker, barracks, NULL, 0), BUILD_COMMAND_HIDDEN);
    T_ASSERT(!G_UnitHasBuildMenu(worker));
    count = G_GetCommandButtons(worker, buttons, button_capacity);
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "CmdBuild")) found_build = true;
    T_ASSERT(!found_build);

    G_SetPlayerTechMaxAllowed(client, barracks, -1);
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 0;
    T_EQ(G_GetBuildCommandState(client, worker, barracks, NULL, 0), BUILD_COMMAND_UNAFFORDABLE);
    T_ASSERT(G_UnitHasBuildMenu(worker));

    G_SetProfileRows(old);
    free_slk_rows(rows);
}

TEST(wc3_building, race_building_commands_use_producer_profile_state) {
    uint32_t const producers[] = {
        MAKEFOURCC('h','b','a','r'), MAKEFOURCC('o','b','a','r'),
        MAKEFOURCC('u','z','i','g'), MAKEFOURCC('e','a','r','c')
    };
    uint32_t const producers_count = sizeof(producers) / sizeof(producers[0]);
    UnitProfile_t profile = { .trains = "hfoo", .researches = "Rhme" };

    setup_test_world();
    FOR_LOOP(i, producers_count) {
        edict_t *producer = alloc_test_unit(producers[i], 0.0f, 0.0f);
        producer->data.UnitProfile = &profile;
        /* A unit's authored producer profile remains the source for its
         * command card. EF_BUILDING is the live structure presentation bit;
         * it can change during Ancient mode transitions and must not erase
         * unrelated race building commands. Ancient availability is gated
         * separately by Root state. */
        producer->s.flags &= ~EF_BUILDING;
        T_ASSERT(G_ProducerCanTrain(producer, MAKEFOURCC('h','f','o','o')));
        T_ASSERT(G_ProducerCanResearch(producer, MAKEFOURCC('R','h','m','e')));
    }
}

TEST(wc3_building, upgraded_buildings_satisfy_predecessor_requirements) {
    static const char profile_slk[] =
        "C;Y1;X1;K\"id\"\n"
        "C;Y1;X2;K\"Upgrade\"\n"
        "C;Y1;X3;K\"Requires\"\n"
        "C;Y2;X1;K\"htow\"\n"
        "C;Y2;X2;K\"hkee\"\n"
        "C;Y3;X1;K\"hkee\"\n"
        "C;Y3;X2;K\"hcas\"\n"
        "C;Y4;X1;K\"hcas\"\n"
        "C;Y5;X1;K\"hbar\"\n"
        "C;Y5;X3;K\"htow\"\n"
        "E\n";
    gameClient_t *client = &game.clients[0];
    edict_t *worker, *keep, *castle;
    UnitProfile_t worker_profile = { .builds = "hbar" };
    slkTestData_t *profile_rows = parse_slk_string(profile_slk);
    slkTestData_t *old_profile = G_SetProfileRows(profile_rows);
    uint32_t const blacksmith = MAKEFOURCC('h','b','a','r');
    char reason[128];

    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitProfile = &worker_profile;
    worker->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 60000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 60000;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_EQ(G_GetBuildCommandState(client, worker, blacksmith, reason, sizeof(reason)), BUILD_COMMAND_DISABLED);
    T_STREQ(reason, "Requires htow");

    keep = alloc_test_unit(MAKEFOURCC('h','k','e','e'), 0, 0);
    keep->s.player = client->ps.number;
    T_EQ(G_GetBuildCommandState(client, worker, blacksmith, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    keep->inuse = false;
    castle = alloc_test_unit(MAKEFOURCC('h','c','a','s'), 0, 0);
    castle->s.player = client->ps.number;
    T_EQ(G_GetBuildCommandState(client, worker, blacksmith, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    castle->inuse = false;
    G_SetProfileRows(old_profile);
    free_slk_rows(profile_rows);
}

TEST(wc3_building, train_command_state_uses_trains_list_and_player_maximum) {
    gameClient_t *client = &game.clients[0];
    edict_t *producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    uint32_t const trainee = MAKEFOURCC('u','0','0','1');
    UnitProfile_t producer_profile = { .trains = "u001" };
    char reason[128];

    producer->data.UnitProfile = &producer_profile;
    producer->s.player = client->ps.number;

    T_ASSERT(G_ProducerCanTrain(producer, trainee));
    T_EQ(G_GetTrainCommandState(client, producer, trainee, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    G_SetPlayerTechMaxAllowed(client, trainee, 0);
    T_EQ(G_GetTrainCommandState(client, producer, trainee, reason, sizeof(reason)), BUILD_COMMAND_HIDDEN);

    G_SetPlayerTechMaxAllowed(client, trainee, -1);
    T_EQ(G_GetTrainCommandState(client, producer, trainee, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    producer_profile.trains = "u002";
    T_EQ(G_GetTrainCommandState(client, producer, trainee, reason, sizeof(reason)), BUILD_COMMAND_ABSENT);
}

TEST(wc3_building, hero_train_requirements_follow_owner_hero_tiers) {
    static char const requirement_names[] = "[hkee]\nName=Keep\n[hcas]\nName=Castle\n";
    static const char balance_slk[] =
        "C;Y1;X1;K\"unitBalanceID\"\n"
        "C;Y1;X2;K\"STR\"\n"
        "C;Y2;X1;K\"H001\"\n"
        "C;Y2;X2;K1\n"
        "E\n";
    static const char profile_slk[] =
        "C;Y1;X1;K\"id\"\n"
        "C;Y1;X2;K\"Requirescount\"\n"
        "C;Y1;X3;K\"Requires1\"\n"
        "C;Y1;X4;K\"Requires2\"\n"
        "C;Y2;X1;K\"H001\"\n"
        "C;Y2;X2;K\"3\"\n"
        "C;Y2;X3;K\"hkee\"\n"
        "C;Y2;X4;K\"hcas\"\n"
        "E\n";
    gameClient_t *client = &game.clients[0];
    edict_t *producer, *second_producer, *hero1, *hero2, *hero3, *keep, *castle;
    UnitProfile_t producer_profile = { .trains = "H001" };
    slkTestData_t *balance_rows = parse_slk_string(balance_slk);
    slkTestData_t *profile_rows = parse_slk_string(profile_slk);
    slkTestData_t *old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    slkTestData_t *old_profile = G_SetProfileRows(profile_rows);
    uint32_t const hero = MAKEFOURCC('H','0','0','1');
    char reason[128];

    T_ASSERT(G_TestPushAbilityConfig(requirement_names));

    producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    producer->data.UnitProfile = &producer_profile;
    producer->s.player = client->ps.number;
    second_producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    second_producer->data.UnitProfile = &producer_profile;
    second_producer->s.player = client->ps.number;
    T_EQ(G_GetTrainCommandState(client, producer, hero, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    hero1 = alloc_test_unit(hero, 0, 0); hero1->s.player = client->ps.number;
    T_EQ(G_GetTrainCommandState(client, producer, hero, reason, sizeof(reason)), BUILD_COMMAND_DISABLED);
    T_STREQ(reason, "Requires Keep");

    keep = alloc_test_unit(MAKEFOURCC('h','k','e','e'), 0, 0); keep->s.player = client->ps.number;
    T_EQ(G_GetTrainCommandState(client, producer, hero, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    hero2 = alloc_test_unit(hero, 0, 0); hero2->s.player = client->ps.number;
    T_EQ(G_GetTrainCommandState(client, producer, hero, reason, sizeof(reason)), BUILD_COMMAND_DISABLED);
    T_STREQ(reason, "Requires Castle");

    castle = alloc_test_unit(MAKEFOURCC('h','c','a','s'), 0, 0); castle->s.player = client->ps.number;
    T_EQ(G_GetTrainCommandState(client, producer, hero, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    hero3 = alloc_test_unit(hero, 0, 0); hero3->s.player = client->ps.number;
    /* An accepted trainee reserves a slot toward the player-wide cap before
     * it finishes, even though it must not advance the completed-hero tier. */
    G_SetUnitFlag(hero3, UNIT_FLAG_TRAINING, true);
    producer->build = hero3;
    T_EQ(G_GetTrainCommandState(client, producer, hero, reason, sizeof(reason)), BUILD_COMMAND_DISABLED);
    T_STREQ(reason, "Maximum of 3 Heroes reached.");
    T_EQ(G_GetTrainCommandState(client, second_producer, hero, reason, sizeof(reason)), BUILD_COMMAND_DISABLED);
    T_STREQ(reason, "Maximum of 3 Heroes reached.");
    T_ASSERT(!G_HeroRecruitmentAllowed(client, hero, reason, sizeof(reason)));
    T_STREQ(reason, "Maximum of 3 Heroes reached.");
    T_ASSERT(G_CancelTrainingQueueItem(producer, 0, true));
    T_EQ(G_GetTrainCommandState(client, producer, hero, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_EQ(G_GetTrainCommandState(client, second_producer, hero, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);
    T_ASSERT(G_HeroRecruitmentAllowed(client, hero, reason, sizeof(reason)));

    G_TestPopAbilityConfig();
    G_SetProfileRows(old_profile); G_SetSLKRows("UnitBalance", old_balance);
    free_slk_rows(profile_rows); free_slk_rows(balance_rows);
}

TEST(wc3_building, train_command_state_reports_food_shortage) {
    gameClient_t *client = &game.clients[0];
    edict_t *producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    uint32_t const trainee = MAKEFOURCC('h','f','o','o');
    UnitBalance_t const *balance = G_UnitBalance(trainee);
    UnitProfile_t producer_profile = { .trains = "hfoo" };
    cstring_t (*saved_cvar)(cstring_t, cstring_t) = gi.CvarString;
    char reason[128];

    producer->data.UnitProfile = &producer_profile;
    producer->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = balance->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = balance->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = MAX(0, balance->foodUsed - 1);
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_USED] = 0;
    gi.CvarString = building_all_cvar;

    T_ASSERT(balance->foodUsed > 0);
    T_EQ(G_GetTrainCommandState(client, producer, trainee, reason, sizeof(reason)), BUILD_COMMAND_UNAFFORDABLE);
    T_STREQ(reason, "Nofood");

    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = balance->foodUsed;
    T_EQ(G_GetTrainCommandState(client, producer, trainee, reason, sizeof(reason)), BUILD_COMMAND_AVAILABLE);

    gi.CvarString = saved_cvar;
}

TEST(wc3_building, build_all_cvar_bypasses_training_tech_gates_but_not_trains_list) {
    cstring_t (*old_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *client = &game.clients[0];
    edict_t *producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    uint32_t const trainee = MAKEFOURCC('u','0','0','1');
    UnitProfile_t producer_profile = { .trains = "u001" };

    producer->data.UnitProfile = &producer_profile;
    producer->s.player = client->ps.number;
    G_SetPlayerTechMaxAllowed(client, trainee, 0);

    gi.CvarString = building_all_cvar;
    T_EQ(G_GetTrainCommandState(client, producer, trainee, NULL, 0), BUILD_COMMAND_AVAILABLE);

    producer_profile.trains = "u002";
    T_EQ(G_GetTrainCommandState(client, producer, trainee, NULL, 0), BUILD_COMMAND_ABSENT);
    gi.CvarString = old_cvar;
}

TEST(wc3_building, queued_training_counts_against_player_tech_maximum) {
    gameClient_t *client = &game.clients[0];
    edict_t *producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    edict_t *queued = alloc_test_unit(MAKEFOURCC('u','0','0','1'), 0, 0);
    uint32_t const trainee = MAKEFOURCC('u','0','0','1');
    UnitProfile_t producer_profile = { .trains = "u001" };

    producer->data.UnitProfile = &producer_profile;
    producer->s.player = client->ps.number;
    queued->s.player = client->ps.number;
    G_SetUnitFlag(queued, UNIT_FLAG_TRAINING, true);
    G_SetPlayerTechMaxAllowed(client, trainee, 1);

    T_EQ(G_GetPlayerTechCountValue(client, trainee), 1);
    T_EQ(G_GetTrainCommandState(client, producer, trainee, NULL, 0), BUILD_COMMAND_HIDDEN);
}

TEST(wc3_building, shared_controller_command_card_invalidates_with_owner_state) {
    gameClient_t *owner = &game.clients[0];
    gameClient_t *viewer = &game.clients[1];
    edict_t *producer;

    setup_test_world();
    owner->connected = viewer->connected = true;
    producer = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    producer->s.player = owner->ps.number;
    producer->selected |= 1 << viewer->ps.number;
    G_SetPlayerAlliance(&viewer->ps, &owner->ps, ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(&viewer->ps, &owner->ps, ALLIANCE_SHARED_CONTROL, true);
    owner->commands_dirty = viewer->commands_dirty = false;

    G_InvalidateCommands(owner);
    T_ASSERT(owner->commands_dirty);
    T_ASSERT(viewer->commands_dirty);
}

TEST(wc3_building, advanced_control_grant_and_revoke_dirty_viewer_card) {
    gameClient_t *owner = &game.clients[0];
    gameClient_t *viewer = &game.clients[1];
    uint32_t const original = level.alliances[viewer->ps.number][owner->ps.number];
    bool const was_connected = viewer->connected;
    bool const was_dirty = viewer->commands_dirty;

    viewer->connected = true;
    level.alliances[viewer->ps.number][owner->ps.number] = (1u << ALLIANCE_PASSIVE) |
        (1u << ALLIANCE_SHARED_CONTROL);
    viewer->commands_dirty = false;

    G_SetPlayerAlliance(&viewer->ps, &owner->ps, ALLIANCE_SHARED_ADVANCED_CONTROL, true);
    T_ASSERT(viewer->commands_dirty);
    viewer->commands_dirty = false;
    G_SetPlayerAlliance(&viewer->ps, &owner->ps, ALLIANCE_SHARED_ADVANCED_CONTROL, false);
    T_ASSERT(viewer->commands_dirty);
    viewer->commands_dirty = false;
    G_SetPlayerAlliance(&viewer->ps, &owner->ps, ALLIANCE_SHARED_ADVANCED_CONTROL, false);
    T_ASSERT(!viewer->commands_dirty);

    level.alliances[viewer->ps.number][owner->ps.number] = original;
    viewer->connected = was_connected;
    viewer->commands_dirty = was_dirty;
}

/* Shared-control fixtures: client 0 owns the units, client 1 is the allied
 * viewer.  Captured command buttons are keyed by their registered art so a
 * disabled (DIS-skinned) button can still be matched to its command. */
#define SHARED_MAX_BUTTONS 24 // FT_COMMANDBUTTON frames one command card can emit
#define SHARED_MAX_IMAGES 64  // distinct image registrations one capture tracks

typedef struct {
    gameClient_t *owner;
    gameClient_t *viewer;
    edict_t *owner_ent;
    edict_t *viewer_ent;
} sharedControlFixture_t;

static PATHSTR shared_image_paths[SHARED_MAX_IMAGES];
static uint32_t shared_image_count;
static uint32_t shared_button_image[SHARED_MAX_BUTTONS];
static float shared_button_x[SHARED_MAX_BUTTONS];
static float shared_button_y[SHARED_MAX_BUTTONS];
static bool shared_button_has_onclick[SHARED_MAX_BUTTONS];
static char shared_button_onclick[SHARED_MAX_BUTTONS][64];
static uint32_t shared_button_count;
static uint32_t shared_cancel_train_targets;

static int shared_image_index(cstring_t name) {
    FOR_LOOP(i, shared_image_count) if (!strcmp(shared_image_paths[i], name)) return (int)i + 1;
    if (shared_image_count >= SHARED_MAX_IMAGES) return 0;
    snprintf(shared_image_paths[shared_image_count], sizeof(shared_image_paths[0]), "%s", name);
    return (int)++shared_image_count;
}

static void shared_reset_capture(void) {
    memset(shared_image_paths, 0, sizeof(shared_image_paths));
    memset(shared_button_image, 0, sizeof(shared_button_image));
    memset(shared_button_x, 0, sizeof(shared_button_x));
    memset(shared_button_y, 0, sizeof(shared_button_y));
    memset(shared_button_has_onclick, 0, sizeof(shared_button_has_onclick));
    memset(shared_button_onclick, 0, sizeof(shared_button_onclick));
    shared_image_count = shared_button_count = shared_cancel_train_targets = 0;
}

static void shared_capture_write(pfWriteType_t type, void const *value) {
    uiFrame_t const *frame;
    if (type != PF_UIFRAME || !value) return;
    frame = value;
    if (frame->flags.type == FT_COMMANDBUTTON && shared_button_count < SHARED_MAX_BUTTONS) {
        shared_button_image[shared_button_count] = frame->tex.index;
        /* Serialized points are int16 UI_FRAMEPOINT_SCALE units, y negated. */
        shared_button_x[shared_button_count] = (float)frame->points.x[FPP_MIN].offset / UI_FRAMEPOINT_SCALE;
        shared_button_y[shared_button_count] = -(float)frame->points.y[FPP_MIN].offset / UI_FRAMEPOINT_SCALE;
        shared_button_has_onclick[shared_button_count] = frame->onclick != NULL;
        snprintf(shared_button_onclick[shared_button_count], sizeof(shared_button_onclick[0]),
                 "%s", frame->onclick ? frame->onclick : "");
        shared_button_count++;
    } else if (frame->flags.type == FT_SIMPLEFRAME &&
               (frame->flagsvalue & UIFLAG_GAMEPAD_QUEUE_ITEM)) {
        shared_cancel_train_targets++;
    }
}

/* Captured button authored at command-card cell (x, y); the fixture gives
 * every command the same art, so the cell is the identity.  Mirrors the
 * UI_WriteCommandButtonFrame grid origin and pitch. */
static int shared_button_for_cell(uint8_t x, uint8_t y) {
    float const fx = 0.6175f + (float)x * 0.0434f;
    float const fy = 0.4660f + (float)y * 0.0440f;
    float const eps = 1.5f / UI_FRAMEPOINT_SCALE; /* int16 quantization */
    FOR_LOOP(i, shared_button_count)
        if (fabsf(shared_button_x[i] - fx) < eps && fabsf(shared_button_y[i] - fy) < eps) return (int)i;
    return -1;
}

static sharedControlFixture_t shared_control_fixture(bool advanced) {
    sharedControlFixture_t f = { &game.clients[0], &game.clients[1], &g_edicts[0], &g_edicts[1] };
    setup_test_world();
    G_SetClientConnected(f.owner_ent, true);
    G_SetClientConnected(f.viewer_ent, true);
    f.owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 10000;
    f.owner->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 10000;
    f.owner->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    G_SetPlayerAlliance(&f.viewer->ps, &f.owner->ps, ALLIANCE_PASSIVE, true);
    G_SetPlayerAlliance(&f.viewer->ps, &f.owner->ps, ALLIANCE_SHARED_CONTROL, true);
    G_SetPlayerAlliance(&f.viewer->ps, &f.owner->ps, ALLIANCE_SHARED_ADVANCED_CONTROL, advanced);
    return f;
}

static edict_t *shared_owned_unit(sharedControlFixture_t const *f, uint32_t class_id, UnitProfile_t *profile) {
    edict_t *unit = alloc_test_unit(class_id, 0.0f, 0.0f);
    unit->data.UnitProfile = profile;
    unit->s.player = f->owner->ps.number;
    G_SelectEntity(f->viewer, unit);
    return unit;
}

static void shared_check_build_menu_button(bool advanced) {
    /* G_UnitHasBuildMenu reads the profile table, not the entity's row. */
    static char const profile_slk[] =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"id\"\nC;Y1;X2;K\"Builds\"\n"
        "C;Y2;X1;K\"hpea\"\nC;Y2;X2;K\"hbar\"\nE\n";
    slkTestData_t *rows = parse_slk_string(profile_slk);
    slkTestData_t *old_rows = G_SetProfileRows(rows);
    sharedControlFixture_t f = shared_control_fixture(advanced);
    UnitProfile_t profile = { .builds = "hbar" };
    gameCommandButton_t buttons[12];
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *worker = shared_owned_unit(&f, MAKEFOURCC('h','p','e','a'), &profile);
    gameCommandButton_t const *build = NULL;
    int index;

    T_ASSERT(G_UnitHasBuildMenu(worker));
    FOR_LOOP(i, G_GetCommandButtons(worker, buttons, 12))
        if (!strcmp(buttons[i].command, STR_CmdBuild)) build = &buttons[i];
    T_NOT_NULL(build);
    if (!build) { G_SetProfileRows(old_rows); free_slk_rows(rows); return; }

    shared_reset_capture();
    gi.Write = shared_capture_write;
    game_test_media.ImageIndex = shared_image_index;
    Get_Commands_f(f.viewer_ent);
    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;

    /* The Build submenu spends the owner's resources (ui_builds is gated on
     * advanced sharing), so the card must agree with that authority. */
    index = shared_button_for_cell(build->x, build->y);
    T_ASSERT(index >= 0);
    if (index >= 0) {
        T_EQ(shared_button_has_onclick[index], advanced);
        if (advanced) T_STREQ(shared_button_onclick[index], "button " STR_CmdBuild);
        else T_NOT_NULL(strstr(shared_image_paths[shared_button_image[index] - 1], "DIS"));
    }
    G_SetProfileRows(old_rows);
    free_slk_rows(rows);
}

TEST(wc3_building, basic_control_ally_sees_build_menu_disabled) { shared_check_build_menu_button(false); }
TEST(wc3_building, advanced_control_ally_sees_build_menu_enabled) { shared_check_build_menu_button(true); }

static void shared_check_queue_cancel_targets(bool advanced) {
    sharedControlFixture_t f = shared_control_fixture(advanced);
    UnitProfile_t profile = { .trains = "hpea" };
    UnitBalance_t balance;
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *barracks = shared_owned_unit(&f, MAKEFOURCC('h','b','a','r'), &profile);

    /* The fixture Barracks row carries no building flag; the queue panel needs one. */
    balance = *barracks->data.UnitBalance;
    balance.isBuilding = true;
    barracks->data.UnitBalance = &balance;
    T_ASSERT(SP_TrainUnit(barracks, MAKEFOURCC('h','p','e','a')));
    T_ASSERT(SP_TrainUnit(barracks, MAKEFOURCC('h','p','e','a')));
    T_EQ(G_ProductionQueueCount(barracks), 2);
    T_ASSERT(UI_TestUsesBuildingQueuePanel(f.viewer, barracks));

    gi.Write = shared_capture_write;
    game_test_media.ImageIndex = shared_image_index;
    /* The owner always gets one cancel target per queued item. */
    shared_reset_capture();
    UI_SendInfoPanel(f.owner_ent, &barracks, 1);
    T_EQ(shared_cancel_train_targets, 2);
    /* CancelTrain is denied server-side without advanced sharing, so the
     * viewer's panel offers the hit targets only when the command would work. */
    shared_reset_capture();
    UI_SendInfoPanel(f.viewer_ent, &barracks, 1);
    T_EQ(shared_cancel_train_targets, advanced ? 2 : 0);
    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, basic_control_ally_sees_no_queue_cancel_targets) { shared_check_queue_cancel_targets(false); }
TEST(wc3_building, advanced_control_ally_sees_queue_cancel_targets) { shared_check_queue_cancel_targets(true); }

static void shared_check_spending_commands(bool advanced) {
    sharedControlFixture_t f = shared_control_fixture(advanced);
    UnitProfile_t profile = { .trains = "hpea", .researches = "Rhme" };
    slkTestData_t *rows = NULL;
    slkTestData_t *old = building_install_upgrade_data(&rows);
    edict_t *barracks;
    uint32_t gold, queued;

    memset(f.owner->tech, 0, sizeof(f.owner->tech));
    barracks = shared_owned_unit(&f, MAKEFOURCC('h','b','a','r'), &profile);
    T_ASSERT(G_UnitCanControl(f.viewer, barracks));
    T_EQ(G_UnitCanSpendResources(f.viewer, barracks), advanced);
    gold = f.owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD];

    G_ClientCommand(f.viewer_ent, 2, (cstring_t[]){ "button", "hpea" });
    T_EQ(G_ProductionQueueCount(barracks), advanced ? 1 : 0);
    G_ClientCommand(f.viewer_ent, 2, (cstring_t[]){ "research", "Rhme" });
    T_EQ(G_ProductionQueueCount(barracks), advanced ? 2 : 0);
    if (advanced) T_ASSERT(f.owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD] < gold);
    else T_EQ(f.owner->ps.stats[PLAYERSTATE_RESOURCE_GOLD], gold);

    /* The owner's own production can only be cancelled with advanced sharing. */
    T_ASSERT(SP_TrainUnit(barracks, MAKEFOURCC('h','p','e','a')));
    queued = G_ProductionQueueCount(barracks);
    G_ClientCommand(f.viewer_ent, 2, (cstring_t[]){ "canceltrain", "0" });
    T_EQ(G_ProductionQueueCount(barracks), advanced ? queued - 1 : queued);

    building_restore_upgrade_data(old, rows);
}

TEST(wc3_building, basic_control_ally_commands_cannot_spend_owner_resources) { shared_check_spending_commands(false); }
TEST(wc3_building, advanced_control_ally_commands_spend_owner_resources) { shared_check_spending_commands(true); }

TEST(wc3_building, enable_user_ui_does_not_block_build_command_button) {
    edict_t *clent = &g_edicts[0];
    gameClient_t *client = clent->client;
    edict_t *worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    UnitProfile_t worker_profile = { .builds = "hbar" };
    cstring_t button[] = { "button", "CmdBuild" };

    setup_test_world();
    worker->data.UnitProfile = &worker_profile;
    worker->s.player = client->ps.number;
    client->no_ui = true;
    client->menu.cmdbutton = NULL;
    G_SelectEntity(client, worker);

    G_ClientCommand(clent, 2, button);

    T_NOT_NULL(client->menu.cmdbutton);
    client->no_ui = false;
}

TEST(wc3_building, disabled_command_button_is_inert_and_available_button_is_clickable) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    gameCommandButton_t button;

    memset(&button, 0, sizeof(button));
    snprintf(button.command, sizeof(button.command), "CmdBuild");
    snprintf(button.art, sizeof(button.art), "ReplaceableTextures\\CommandButtons\\BTNWorkshop.blp");
    button.hotkey = 'B';
    button.x = 0;
    button.y = 0;

    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;

    building_command_frame_seen = false;
    button.disabled = 1;
    UI_WriteCommandButtonFrame(&button);
    T_ASSERT(building_command_frame_seen);
    T_EQ(building_command_frame.flags.type, FT_COMMANDBUTTON);
    T_EQ(building_command_frame.hotkey, 0);
    T_NULL(building_command_frame.onclick);
    T_EQ(building_command_frame.color.r, 255);
    T_EQ(building_command_frame.color.g, 255);
    T_EQ(building_command_frame.color.b, 255);
    T_EQ(building_command_frame.tex.index, 1);
    T_STREQ(building_image_path, "ReplaceableTextures\\CommandButtonsDisabled\\DISBTNWorkshop.blp");

    building_command_frame_seen = false;
    button.disabled = 0;
    UI_WriteCommandButtonFrame(&button);
    T_ASSERT(building_command_frame_seen);
    T_EQ(building_command_frame.hotkey, 'B');
    T_NOT_NULL(building_command_frame.onclick);
    T_STREQ(building_image_path, button.art);

    /* Warsmash also accepts a basename without a directory. */
    snprintf(button.art, sizeof(button.art), "BTNWorkshop.blp");
    button.disabled = 1;
    UI_WriteCommandButtonFrame(&button);
    T_STREQ(building_image_path, "ReplaceableTextures\\CommandButtonsDisabled\\DISBTNWorkshop.blp");

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, disabled_command_button_rejects_missing_skin_and_overlong_path) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    stbIniCache_t theme = game.config.theme;
    gameCommandButton_t button = { .disabled = 1, .art = "BTNWorkshop.blp" };

    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    game.config.theme = (stbIniCache_t){ 0 };
    building_image_path[0] = '\0';
    UI_WriteCommandButtonFrame(&button);
    T_EQ(building_command_frame.tex.index, 0);
    T_STREQ(building_image_path, "");

    game.config.theme = theme;
    memset(button.art, 'x', sizeof(button.art) - 1);
    button.art[sizeof(button.art) - 1] = '\0';
    UI_WriteCommandButtonFrame(&button);
    T_EQ(building_command_frame.tex.index, 0);
    T_STREQ(building_image_path, "");

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, command_button_serializes_radial_cooldown_window) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    gameCommandButton_t button = {
        .art = "test", .cooldown = 0.75f,
        .cooldown_start_time = 1000, .cooldown_end_time = 5000
    };

    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    building_command_frame_seen = false;
    UI_WriteCommandButtonFrame(&button);

    T_ASSERT(building_command_frame_seen);
    T_FEQ(building_command_frame.value, 0.75f, 0.001f);
    T_ASSERT(building_command_frame.flagsvalue & UIFLAG_RADIAL_SHADE);
    T_EQ(building_command_state.radialStartTime, 1000);
    T_EQ(building_command_state.radialEndTime, 5000);

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, command_button_serializes_secondary_autocast_command_and_state) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    gameCommandButton_t button;

    memset(&button, 0, sizeof(button));
    snprintf(button.command, sizeof(button.command), "Arep");
    snprintf(button.alternate, sizeof(button.alternate), "autocast Arep");
    snprintf(button.art, sizeof(button.art), "test");
    button.alternate_active = 1;

    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    building_command_frame_seen = false;

    UI_WriteCommandButtonFrame(&button);

    T_ASSERT(building_command_frame_seen);
    T_STREQ(building_command_frame.onclick, "button Arep");
    T_STREQ(building_command_frame.text, "autocast Arep");
    T_ASSERT(building_command_frame.flagsvalue & UIFLAG_ALTERNATE_ACTIVE);

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, command_button_serializes_engaged_edge_glow_without_autocast_state) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    gameCommandButton_t button = { .art = "test", .engaged = 1 };

    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    building_command_frame_seen = false;
    UI_WriteCommandButtonFrame(&button);

    T_ASSERT(building_command_frame_seen);
    T_ASSERT(building_command_frame.flagsvalue & UIFLAG_ABILITY_ENGAGED);
    T_ASSERT(!(building_command_frame.flagsvalue & UIFLAG_ALTERNATE_ACTIVE));
    T_ASSERT(!(building_command_frame.flagsvalue & UIFLAG_ALERT_RED_PULSE));

    button.engaged = 0;
    button.alternate_active = 0;
    UI_WriteCommandButtonFrame(&button);
    T_ASSERT(!(building_command_frame.flagsvalue & UIFLAG_ABILITY_ENGAGED));
    button.engaged = 1;
    UI_WriteCommandButtonFrame(&button);
    T_ASSERT(building_command_frame.flagsvalue & UIFLAG_ABILITY_ENGAGED);
    T_ASSERT(!(building_command_frame.flagsvalue & UIFLAG_ALERT_RED_PULSE));

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}


TEST(wc3_building, command_button_geometry_matches_warcraft_grid) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    gameCommandButton_t button;

    memset(&button, 0, sizeof(button));
    snprintf(button.command, sizeof(button.command), "CmdBuild");
    snprintf(button.art, sizeof(button.art), "test");
    button.x = 3;
    button.y = 2;

    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    building_command_frame_seen = false;

    UI_WriteCommandButtonFrame(&button);

    T_ASSERT(building_command_frame_seen);
    T_FEQ((float)building_command_frame.points.x[FPP_MIN].offset / UI_FRAMEPOINT_SCALE,
          0.7477f, 0.0001f);
    T_FEQ(-(float)building_command_frame.points.y[FPP_MIN].offset / UI_FRAMEPOINT_SCALE,
          0.5540f, 0.0001f);
    T_FEQ(building_command_frame.size.width, 0.039f, 0.0001f);
    T_FEQ(building_command_frame.size.height, 0.039f, 0.0001f);

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, command_button_number_draws_bottom_right_overlay) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    gameCommandButton_t button;

    memset(&button, 0, sizeof(button));
    snprintf(button.command, sizeof(button.command), "CmdSelectSkill");
    snprintf(button.art, sizeof(button.art), "test");
    button.x = 0;
    button.y = 0;
    button.number = 1;

    gi.Write = building_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    building_command_frame_seen = false;
    building_command_number_seen = false;
    building_command_number_text[0] = '\0';

    UI_WriteCommandButtonFrame(&button);

    T_ASSERT(building_command_frame_seen);
    T_ASSERT(building_command_number_seen);
    T_EQ(building_command_number_frame.flags.type, FT_STRING);
    T_STREQ(building_command_number_text, "1");
    T_EQ(building_command_number_label.textalignx, FONT_JUSTIFYRIGHT);
    T_EQ(building_command_number_label.textaligny, FONT_JUSTIFYBOTTOM);

    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}

TEST(wc3_building, tech_state_default_values_do_not_consume_slots) {
    gameClient_t *client = &game.clients[0];

    memset(client->tech, 0, sizeof(client->tech));
    /* Default max_allowed (-1/unlimited) and researched/in-progress 0 must not
     * allocate entries; NightElfX02 issues 137 distinct non-default techs and
     * must not lose slots to default-valued writes. */
    G_SetPlayerTechMaxAllowed(client, 0x43000001u, -1);
    G_SetPlayerTechResearched(client, 0x43000002u, 0);
    G_AddPlayerTechResearched(client, 0x43000003u, 0);
    G_AddPlayerTechInProgress(client, 0x43000004u, 0);
    T_EQ(G_GetPlayerTechMaxAllowed(client, 0x43000001u), -1);
    T_EQ(G_GetPlayerTechResearchedLevel(client, 0x43000002u), 0);
    /* A full table of real entries must still fit after the default writes. */
    FOR_LOOP(i, MAX_PLAYER_TECH_STATE) {
        uint32_t const techid = 0x44000000u + i + 1;
        G_SetPlayerTechMaxAllowed(client, techid, 2);
    }
    FOR_LOOP(i, MAX_PLAYER_TECH_STATE) {
        uint32_t const techid = 0x44000000u + i + 1;
        T_EQ(G_GetPlayerTechMaxAllowed(client, techid), 2);
    }
}

TEST(wc3_building, tech_state_capacity_is_bounded_without_clobbering_existing_entries) {
    gameClient_t *client = &game.clients[0];

    FOR_LOOP(i, MAX_PLAYER_TECH_STATE) {
        uint32_t const techid = 0x41000000u + i + 1;
        G_SetPlayerTechMaxAllowed(client, techid, (int32_t)i);
    }
    FOR_LOOP(i, MAX_PLAYER_TECH_STATE) {
        uint32_t const techid = 0x41000000u + i + 1;
        T_EQ(G_GetPlayerTechMaxAllowed(client, techid), (int32_t)i);
    }

    G_SetPlayerTechMaxAllowed(client, 0x42000001u, 7);
    T_EQ(G_GetPlayerTechMaxAllowed(client, 0x42000001u), -1);
    T_EQ(G_GetPlayerTechMaxAllowed(client, 0x41000001u), 0);
}

TEST(wc3_building, building_charge_rejects_short_gold_and_refund_restores_resources) {
    gameClient_t *client = &game.clients[0];
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    UnitBalance_t const *balance = G_UnitBalance(barracks);

    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = MAX(0, balance->goldCost - 1);
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = balance->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    T_ASSERT(!G_ChargeBuilding(client, barracks));

    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = balance->goldCost;
    T_ASSERT(G_ChargeBuilding(client, barracks));
    G_RefundBuilding(client, barracks);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], balance->goldCost);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], balance->lumberCost);
}

TEST(wc3_building, placement_accepts_open_ground_rejects_live_unit_and_map_edge) {
    edict_t *builder;
    edict_t *worker;
    edict_t *blocker;
    UnitAbilities_t abilities = { .abilList = "Arep" };
    vec2_t requested = { 64.0f, 64.0f };
    vec2_t snapped;
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 64.0f, 64.0f);
    builder->data.UnitAbilities = &abilities;
    builder->svflags |= SVF_MONSTER;
    builder->collision = 16.0f;

    T_EQ(G_EvaluateBuildPlacement(builder, barracks, &requested, &snapped), PLACE_OK);

    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), snapped.x, snapped.y);
    worker->data.UnitAbilities = &abilities;
    worker->svflags |= SVF_MONSTER;
    worker->movetype = MOVETYPE_STEP;
    worker->collision = 16.0f;
    T_EQ(G_EvaluateBuildPlacement(builder, barracks, &requested, &snapped), PLACE_OK);

    blocker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), snapped.x, snapped.y);
    blocker->svflags |= SVF_MONSTER;
    blocker->collision = 16.0f;
    T_EQ(G_EvaluateBuildPlacement(builder, barracks, &requested, &snapped), PLACE_UNIT_BLOCKED);

    requested = (vec2_t){ 100000.0f, 100000.0f };
    T_EQ(G_EvaluateBuildPlacement(builder, barracks, &requested, &snapped), PLACE_OUT_OF_BOUNDS);
}

TEST(wc3_building, gold_return_building_respects_gold_mine_exclusion_radius) {
    edict_t *builder;
    edict_t *mine;
    UnitAbilities_t mine_abilities = { .abilList = "Abgm" };
    vec2_t requested = { 0.0f, 0.0f };
    vec2_t snapped;
    uint32_t const gold_return_building = MAKEFOURCC('h','T','S','T');
    uint32_t const ordinary_building = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -128.0f, 0.0f);
    mine = alloc_test_unit(MAKEFOURCC('n','T','S','T'),
                           WC3_GOLD_MINE_MIN_DISTANCE - 1.0f, 0.0f);
    mine->data.UnitAbilities = &mine_abilities;

    T_ASSERT(S_UnitTypeReturnsGold(gold_return_building));
    T_ASSERT(S_GoldMineIsMine(mine));
    T_EQ(G_EvaluateBuildPlacement(builder, gold_return_building, &requested, &snapped),
         PLACE_TOO_CLOSE_TO_GOLD_MINE);
    T_EQ(G_EvaluateBuildPlacement(builder, ordinary_building, &requested, &snapped), PLACE_OK);

    mine->s.origin2.x = WC3_GOLD_MINE_MIN_DISTANCE;
    mine->s.origin.x = mine->s.origin2.x;
    T_EQ(G_EvaluateBuildPlacement(builder, gold_return_building, &requested, &snapped), PLACE_OK);
}

TEST(wc3_building, placement_flags_treat_slk_sentinel_as_empty) {
    T_EQ(G_PlacementFlags(NULL), 0);
    T_EQ(G_PlacementFlags("_"), 0);
    T_ASSERT(G_PlacementFlags("unwalkable") & WC3_PATH_UNWALKABLE);
}

TEST(wc3_building, placement_flags_decode_warsmash_pathing_predicates) {
    uint8_t const flags = G_PlacementFlags("unflyable, blockvision, unfloat, unamph");
    T_ASSERT(flags & CM_PATHING_UNFLYABLE);
    T_ASSERT(flags & WC3_PATH_BLOCKVISION);
    T_ASSERT(flags & WC3_PATH_UNFLOAT);
    T_ASSERT(flags & WC3_PATH_UNAMPH);
}

TEST(wc3_building, placement_unamph_is_compound_walk_and_swim_blocker) {
    uint8_t const land = CM_PATHING_UNSWIMMABLE;
    uint8_t const water = CM_PATHING_UNWALKABLE;
    uint8_t const neither = CM_PATHING_UNWALKABLE | CM_PATHING_UNSWIMMABLE;

    T_ASSERT(!G_PlacementPathingPrevented(land, WC3_PATH_UNAMPH, false));
    T_ASSERT(!G_PlacementPathingPrevented(water, WC3_PATH_UNAMPH, false));
    T_ASSERT(G_PlacementPathingPrevented(neither, WC3_PATH_UNAMPH, false));
    T_ASSERT(!G_PlacementPathingRequired(land, WC3_PATH_UNAMPH));
    T_ASSERT(!G_PlacementPathingRequired(water, WC3_PATH_UNAMPH));
    T_ASSERT(G_PlacementPathingRequired(neither, WC3_PATH_UNAMPH));
}

TEST(wc3_building, naga_shallow_override_only_clears_unbuildable_on_water) {
    uint8_t const unbuildable = WC3_PATH_UNBUILDABLE | WC3_PATH_NAGA_SHALLOW;
    uint8_t const blocked_cliff = WC3_PATH_UNBUILDABLE | CM_PATHING_UNFLYABLE |
                                  WC3_PATH_NAGA_SHALLOW;

    T_ASSERT(!G_PlacementPathingPrevented(WC3_PATH_UNBUILDABLE, unbuildable, true));
    T_ASSERT(G_PlacementPathingPrevented(WC3_PATH_UNBUILDABLE, unbuildable, false));
    T_ASSERT(G_PlacementPathingPrevented(WC3_PATH_UNBUILDABLE | CM_PATHING_UNFLYABLE,
                                         blocked_cliff, true));
}

static void building_set_test_water_surface(bool present) {
    war3mapVertex_t *vertices = (war3mapVertex_t *)world.map->vertices;
    uint16_t const waterlevel = present ? (uint16_t)(0x2000 + 4 * 32) : 0;
    CM_W3SetWaterHeight(0.0f);
    FOR_LOOP(i, world.map->width * world.map->height) vertices[i].waterlevel = waterlevel;
}

TEST(wc3_building, naga_structures_allow_land_and_shallow_but_reject_deep_water) {
    enum { CELLS = 512 };
    static uint8_t pathmap[CELLS * CELLS];
    static cstring_t const data_slk =
        "ID;PWXL;N;EBB;Y7;X2\n"
        "C;Y1;X1;K\"unitID\"\nC;Y1;X2;K\"race\"\n"
        "C;Y2;X1;K\"nntt\"\nC;Y2;X2;K\"naga\"\n"
        "C;Y3;X1;K\"nnfm\"\nC;Y3;X2;K\"naga\"\n"
        "C;Y4;X1;K\"nnsg\"\nC;Y4;X2;K\"naga\"\n"
        "C;Y5;X1;K\"nnsa\"\nC;Y5;X2;K\"naga\"\n"
        "C;Y6;X1;K\"nntg\"\nC;Y6;X2;K\"naga\"\n"
        "C;Y7;X1;K\"nnad\"\nC;Y7;X2;K\"naga\"\n"
        "E\n";
    static cstring_t const balance_slk =
        "ID;PWXL;N;EBB;Y7;X2\n"
        "C;Y1;X1;K\"unitBalanceID\"\nC;Y1;X2;K\"isbldg\"\n"
        "C;Y2;X1;K\"nntt\"\nC;Y2;X2;K1\n"
        "C;Y3;X1;K\"nnfm\"\nC;Y3;X2;K1\n"
        "C;Y4;X1;K\"nnsg\"\nC;Y4;X2;K1\n"
        "C;Y5;X1;K\"nnsa\"\nC;Y5;X2;K1\n"
        "C;Y6;X1;K\"nntg\"\nC;Y6;X2;K1\n"
        "C;Y7;X1;K\"nnad\"\nC;Y7;X2;K1\n"
        "E\n";
    static uint32_t const naga_buildings[] = {
        MAKEFOURCC('n','n','t','t'), MAKEFOURCC('n','n','f','m'),
        MAKEFOURCC('n','n','s','g'), MAKEFOURCC('n','n','s','a'),
        MAKEFOURCC('n','n','t','g'), MAKEFOURCC('n','n','a','d')
    };
    slkTestData_t *data_rows, *balance_rows;
    slkTestData_t *old_data, *old_balance;
    slkTestData_t *new_data, *new_balance;
    uint8_t prevented = 0, required = 0;
    vec2_t const requested = { 64.0f, 64.0f };
    edict_t *builder;

    setup_test_world();
    data_rows = parse_slk_string(data_slk);
    balance_rows = parse_slk_string(balance_slk);
    old_data = G_SetSLKRows("UnitData", data_rows);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    builder = alloc_test_unit(MAKEFOURCC('n','m','p','e'), -128.0f, -128.0f);
    for (uint32_t i = 0; i < sizeof(naga_buildings) / sizeof(naga_buildings[0]); i++) {
        uint32_t const building = naga_buildings[i];
        G_GetBuildPlacementPathingFlags(building, &prevented, &required);
        T_ASSERT(prevented & WC3_PATH_UNBUILDABLE);
        T_ASSERT(prevented & WC3_PATH_UNAMPH);
        T_ASSERT(!(prevented & WC3_PATH_UNWALKABLE));
        T_ASSERT(prevented & WC3_PATH_NAGA_SHALLOW);
        T_EQ(required, 0);

        building_set_test_water_surface(false);
        memset(pathmap, CM_PATHING_UNSWIMMABLE, sizeof(pathmap));
        setup_test_pathmap(CELLS, CELLS, pathmap);
        T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, NULL), PLACE_OK);

        /* Retail shallow-water WPM cells include both UNWALKABLE and
         * UNBUILDABLE, but remain swimmable. */
        building_set_test_water_surface(true);
        memset(pathmap, CM_PATHING_UNWALKABLE | WC3_PATH_UNBUILDABLE, sizeof(pathmap));
        setup_test_pathmap(CELLS, CELLS, pathmap);
        T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, NULL), PLACE_OK);

        memset(pathmap, CM_PATHING_UNWALKABLE | WC3_PATH_UNBUILDABLE | CM_PATHING_UNSWIMMABLE,
               sizeof(pathmap));
        setup_test_pathmap(CELLS, CELLS, pathmap);
        T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, NULL), PLACE_TERRAIN_BLOCKED);

        memset(pathmap, CM_PATHING_UNWALKABLE | WC3_PATH_UNBUILDABLE | CM_PATHING_UNFLYABLE,
               sizeof(pathmap));
        setup_test_pathmap(CELLS, CELLS, pathmap);
        T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, NULL), PLACE_TERRAIN_BLOCKED);

        memset(pathmap, WC3_PATH_UNBUILDABLE, sizeof(pathmap));
        building_set_test_water_surface(false);
        setup_test_pathmap(CELLS, CELLS, pathmap);
        T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, NULL), PLACE_TERRAIN_BLOCKED);
    }

    new_balance = G_SetSLKRows("UnitBalance", old_balance);
    new_data = G_SetSLKRows("UnitData", old_data);
    free_slk_rows(new_balance);
    free_slk_rows(new_data);
}

TEST(wc3_building, melee_race_buildings_reject_naga_shallow_water_cells) {
    enum { CELLS = 512 };
    static uint8_t pathmap[CELLS * CELLS];
    static cstring_t const data_slk =
        "ID;PWXL;N;EBB;Y5;X2\n"
        "C;Y1;X1;K\"unitID\"\nC;Y1;X2;K\"race\"\n"
        "C;Y2;X1;K\"hbar\"\nC;Y2;X2;K\"human\"\n"
        "C;Y3;X1;K\"obar\"\nC;Y3;X2;K\"orc\"\n"
        "C;Y4;X1;K\"usep\"\nC;Y4;X2;K\"undead\"\n"
        "C;Y5;X1;K\"eaom\"\nC;Y5;X2;K\"nightelf\"\n"
        "E\n";
    static cstring_t const balance_slk =
        "ID;PWXL;N;EBB;Y5;X2\n"
        "C;Y1;X1;K\"unitBalanceID\"\nC;Y1;X2;K\"isbldg\"\n"
        "C;Y2;X1;K\"hbar\"\nC;Y2;X2;K1\n"
        "C;Y3;X1;K\"obar\"\nC;Y3;X2;K1\n"
        "C;Y4;X1;K\"usep\"\nC;Y4;X2;K1\n"
        "C;Y5;X1;K\"eaom\"\nC;Y5;X2;K1\n"
        "E\n";
    static struct {
        uint32_t building;
        cstring_t race;
    } const melee_buildings[] = {
        { MAKEFOURCC('h','b','a','r'), STR_HUMAN },
        { MAKEFOURCC('o','b','a','r'), STR_ORC },
        { MAKEFOURCC('u','s','e','p'), STR_UNDEAD },
        { MAKEFOURCC('e','a','o','m'), STR_NIGHTELF }
    };
    slkTestData_t *data_rows, *balance_rows;
    slkTestData_t *old_data, *old_balance;
    slkTestData_t *new_data, *new_balance;
    vec2_t const requested = { 64.0f, 64.0f };
    uint8_t prevented = 0, required = 0;
    edict_t *builder;

    setup_test_world();
    data_rows = parse_slk_string(data_slk);
    balance_rows = parse_slk_string(balance_slk);
    old_data = G_SetSLKRows("UnitData", data_rows);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -128.0f, -128.0f);

    building_set_test_water_surface(true);
    memset(pathmap, CM_PATHING_UNWALKABLE | WC3_PATH_UNBUILDABLE, sizeof(pathmap));
    setup_test_pathmap(CELLS, CELLS, pathmap);
    for (uint32_t i = 0; i < sizeof(melee_buildings) / sizeof(melee_buildings[0]); i++) {
        uint32_t const building = melee_buildings[i].building;
        UnitData_t const *data = G_UnitData(building);

        T_ASSERT(G_UnitIsBuilding(building));
        T_STREQ(data->race, melee_buildings[i].race);
        G_GetBuildPlacementPathingFlags(building, &prevented, &required);
        T_ASSERT(prevented & WC3_PATH_UNWALKABLE);
        T_ASSERT(prevented & WC3_PATH_UNBUILDABLE);
        T_ASSERT(!(prevented & WC3_PATH_NAGA_SHALLOW));
        T_EQ(required, 0);
        T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, NULL),
             PLACE_TERRAIN_BLOCKED);
    }

    new_balance = G_SetSLKRows("UnitBalance", old_balance);
    new_data = G_SetSLKRows("UnitData", old_data);
    free_slk_rows(new_balance);
    free_slk_rows(new_data);
}

TEST(wc3_building, placement_unfloat_uses_unswimmable_channel) {
    T_ASSERT(G_PlacementPathingPrevented(CM_PATHING_UNSWIMMABLE, WC3_PATH_UNFLOAT, false));
    T_ASSERT(!G_PlacementPathingPrevented(CM_PATHING_UNWALKABLE, WC3_PATH_UNFLOAT, false));
    T_ASSERT(G_PlacementPathingRequired(CM_PATHING_UNSWIMMABLE, WC3_PATH_UNFLOAT));
    T_ASSERT(!G_PlacementPathingRequired(CM_PATHING_UNWALKABLE, WC3_PATH_UNFLOAT));
}

TEST(wc3_building, blight_required_placement_tracks_runtime_blight) {
    static const char balance_slk[] =
        "C;Y1;X1;K\"unitBalanceID\"\n"
        "C;Y1;X2;K\"isbldg\"\n"
        "C;Y1;X3;K\"requirePlace\"\n"
        "C;Y1;X4;K\"preventPlace\"\n"
        "C;Y2;X1;K\"uBlt\"\n"
        "C;Y2;X2;K1\n"
        "C;Y2;X3;K\"blighted\"\n"
        "C;Y2;X4;K\"_\"\n"
        "C;Y3;X1;K\"uNoB\"\n"
        "C;Y3;X2;K1\n"
        "C;Y3;X3;K\"_\"\n"
        "C;Y3;X4;K\"blighted\"\n"
        "E\n";
    uint32_t const building = MAKEFOURCC('u','B','l','t');
    uint32_t const anti_blight = MAKEFOURCC('u','N','o','B');
    vec2_t requested = { 32.0f, 32.0f }, snapped;
    slkTestData_t *rows;
    slkTestData_t *old;
    edict_t *builder;

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('u','a','c','o'), -128.0f, -128.0f);
    rows = parse_slk_string(balance_slk); old = G_SetSLKRows("UnitBalance", rows);
    T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, &snapped), PLACE_REQUIRES_BLIGHT);
    T_EQ(G_EvaluateBuildPlacement(builder, anti_blight, &requested, &snapped), PLACE_OK);
    G_SetBlightPoint(&requested, true);
    T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, &snapped), PLACE_OK);
    T_EQ(G_EvaluateBuildPlacement(builder, anti_blight, &requested, &snapped), PLACE_TERRAIN_BLOCKED);
    G_SetBlightPoint(&requested, false);
    T_EQ(G_EvaluateBuildPlacement(builder, building, &requested, &snapped), PLACE_REQUIRES_BLIGHT);

    G_SetSLKRows("UnitBalance", old); free_slk_rows(rows);
}

TEST(wc3_building, placement_preview_uses_authoritative_pathing_flags) {
    uint8_t prevented = 0, required = 0;
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    G_GetBuildPlacementPathingFlags(barracks, &prevented, &required);
    T_ASSERT(prevented & WC3_PATH_UNWALKABLE);
    T_ASSERT(prevented & WC3_PATH_UNBUILDABLE);
}

TEST(wc3_building, spawned_unit_exports_gameplay_collision_radius) {
    edict_t *unit;

    setup_test_world();
    unit = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0.0f, 0.0f);
    /* alloc_test_unit() binds object data but deliberately does not run the
     * production spawn initializer.  Exercise SP_SpawnUnit() here because it
     * is the code that resolves collisionSize and exports it to entityState_t.
     * Use hpea because the generated ROC/TFT test data explicitly guarantees
     * its gameplay collision radius (16); the hfoo fixture does not. */
    SP_SpawnUnit(unit);
    T_FEQ(unit->collision, 16.0f, 0.001f);
    T_FEQ(unit->s.collision, 16.0f, 0.001f);
}

TEST(wc3_building, shared_build_order_uses_authoritative_validation) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    UnitProfile_t profile = { .builds = "hbar" };
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -128, -128);
    builder->s.player = client->ps.number; builder->data.UnitProfile = &profile;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(G_IssueBuildOrder(builder, barracks, &point));
    T_EQ(builder->orders->build_project, barracks); T_NOT_NULL(builder->goalentity);
    T_ASSERT(!G_IssueBuildOrder(builder, MAKEFOURCC('h','f','o','o'), &point));
}

/* Build orders install their own walk without G_IssueUnitPointOrder; they must still retire a Stop guard point. */
TEST(wc3_building, build_order_clears_stop_guard) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    UnitProfile_t profile = { .builds = "hbar" };
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -128, -128);
    builder->s.player = client->ps.number; builder->data.UnitProfile = &profile;
    builder->stand = unit_stand;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    order_stop(builder);
    T_ASSERT(builder->orders->guard_state == GUARD_IDLE);

    T_ASSERT(G_IssueBuildOrder(builder, barracks, &point));

    T_EQ(builder->orders->build_project, barracks);
    T_ASSERT(builder->orders->guard_state == GUARD_NONE);
}

/* Human04's opening sends these three preplaced Peasants to the centres of
 * BuildFarm (-1360,-4608), BuildBarracks (-1744,-3536), and BuildTownHall
 * (-2208,-4048).  Keep the authored starts, region-entry order, and build
 * centers here. Retail's Construction Site Indicator is non-blocking, so the
 * Barracks peasant may occupy the Town Hall footprint without cancelling it. */
TEST(wc3_building, human04_opening_positions_keep_townhall_build) {
    enum { CELLS = 512 };
    static uint8_t pathmap[CELLS * CELLS];
    static UnitProfile_t const profile = { .builds = "hhou,hbar,htow" };
    static UnitAbilities_t const abilities = { .abilList = "Arep" };
    static UnitData_t const worker_data = { .moveTypeName = "foot", .race = STR_HUMAN };
    edict_t *farm, *barracks, *townhall;
    vec2_t const farm_point = { -1360.0f, -4608.0f };
    vec2_t const barracks_point = { -1744.0f, -3536.0f };
    vec2_t const townhall_point = { -2208.0f, -4048.0f };
    edict_t *workers[3];
    uint32_t const worker_ids[3] = {
        MAKEFOURCC('h','p','e','a'), MAKEFOURCC('h','p','e','a'), MAKEFOURCC('h','p','e','a')
    };
    vec2_t const starts[3] = {
        { -3709.839f, -6104.534f },
        { -3814.181f, -6050.230f },
        { -3692.568f, -5993.369f }
    };
    vec2_t const points[3] = { farm_point, barracks_point, townhall_point };
    vec2_t const region_min[3] = {
        { -1440.0f, -4768.0f }, { -1856.0f, -3648.0f }, { -2336.0f, -4192.0f }
    };
    vec2_t const region_max[3] = {
        { -1280.0f, -4448.0f }, { -1632.0f, -3424.0f }, { -2080.0f, -3904.0f }
    };
    uint32_t const buildings[3] = {
        MAKEFOURCC('h','h','o','u'), MAKEFOURCC('h','b','a','r'), MAKEFOURCC('h','t','o','w')
    };
    bool issued[3] = { false, false, false };
    bool barracks_spawned = false;
    bool townhall_spawned = false;
    gameClient_t *client;

    setup_test_world();
    memset(pathmap, 0, sizeof(pathmap));
    setup_test_pathmap(CELLS, CELLS, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = { -8192.0f, -8192.0f },
                                  .max = { 8192.0f, 8192.0f }));
    client = &game.clients[0];
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 10000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 10000;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    FOR_LOOP(i, 3) {
        workers[i] = alloc_test_unit(worker_ids[i], starts[i].x, starts[i].y);
        workers[i]->s.player = client->ps.number;
        workers[i]->svflags |= SVF_MONSTER;
        workers[i]->movetype = MOVETYPE_STEP;
        workers[i]->stand = unit_stand;
        workers[i]->think = monster_think;
        workers[i]->collision = 16.0f;
        workers[i]->data.UnitData = &worker_data;
        workers[i]->data.UnitProfile = &profile;
        workers[i]->data.UnitAbilities = &abilities;
        gi.LinkEntity(workers[i]);
    }
    farm = workers[0]; barracks = workers[1]; townhall = workers[2];

    FOR_LOOP(i, 3)
        T_EQ(G_GetBuildCommandState(client, workers[i], buildings[i], NULL, 0), BUILD_COMMAND_AVAILABLE);

    FOR_LOOP(i, 3) order_move(workers[i], Waypoint_add(&points[i]));

    T_ASSERT(run_test_jass("function main takes nothing returns nothing\nendfunction\n"));
    level.started = true;
    level.scriptsStarted = true;
    FOR_LOOP(frame, 240) {
        globals.RunFrame();
        FOR_LOOP(i, 3) {
            if (issued[i] || workers[i]->s.origin2.x < region_min[i].x ||
                workers[i]->s.origin2.x > region_max[i].x ||
                workers[i]->s.origin2.y < region_min[i].y ||
                workers[i]->s.origin2.y > region_max[i].y) continue;
            issued[i] = true;
            if (i == 2) {
                /* Leave the mobile Barracks peasant in the Town Hall footprint.
                 * Retail accepts the order and displaces it when construction
                 * materializes; it is not a placement-time hard blocker. */
                edict_t *const barracks_goal = workers[1]->goalentity;
                vec2_t const before_preview = workers[1]->s.origin2;
                workers[1]->s.origin2 = points[i];
                gi.LinkEntity(workers[1]);
                T_ASSERT(G_IssueBuildOrder(workers[i], buildings[i], &points[i]));
                T_NOT_NULL(workers[i]->orders->build_preview);
                T_ASSERT(workers[i]->orders->build_preview->svflags & SVF_OWNER_ONLY);
                T_EQ(workers[i]->orders->build_preview->s.player, workers[i]->s.player);
                T_ASSERT(Vector2_distance(&workers[1]->s.origin2, &before_preview) > 1.0f);
                T_ASSERT(workers[1]->goalentity == barracks_goal);
                T_ASSERT(move_is_active_order_walk(workers[1]));
                T_ASSERT(workers[i]->orders->build_preview->aiflags & AI_HOLD_FRAME);
                T_STREQ(workers[i]->orders->build_preview->animation_request, "stand");
                if (workers[i]->orders->build_preview->animation) {
                    T_ASSERT(G_AnimationHasPrimary(workers[i]->orders->build_preview->animation, "stand"));
                    T_EQ(workers[i]->orders->build_preview->s.frame,
                         workers[i]->orders->build_preview->animation->interval[0]);
                }
                T_ASSERT(G_UnitHasFlag(workers[i]->orders->build_preview, UNIT_FLAG_VERTEX_COLOR_SET));
                T_EQ(workers[i]->orders->build_preview->vertex_color.r, 255);
                T_EQ(workers[i]->orders->build_preview->vertex_color.g, 255);
                T_EQ(workers[i]->orders->build_preview->vertex_color.b, 255);
                T_EQ(workers[i]->orders->build_preview->vertex_color.a, 128);
            } else {
                T_ASSERT(G_IssueBuildOrder(workers[i], buildings[i], &points[i]));
            }
        }
    }

    FOR_LOOP(i, 3) T_ASSERT(issued[i]);
    T_ASSERT(!farm->orders->build_project);
    T_ASSERT(!barracks->orders->build_project);
    T_ASSERT(!townhall->orders->build_project);
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == buildings[1])
            barracks_spawned = true;
    FOR_LOOP(i, globals.num_edicts)
        if (g_edicts[i].inuse && g_edicts[i].class_id == buildings[2])
            townhall_spawned = true;
    T_ASSERT(barracks_spawned);
    T_ASSERT(townhall_spawned);
}

TEST(wc3_building, construction_blocks_after_site_indicator) {
    enum { CELLS = 64 };
    static uint8_t pathmap[CELLS * CELLS];
    size_t const pathtex_size = sizeof(pathTex_t) + sizeof(color32_t);
    edict_t *building;
    pathTex_t *pathtex;
    vec2_t point = { 0.0f, 0.0f };

    setup_test_world();
    memset(pathmap, 0, sizeof(pathmap));
    setup_test_pathmap(CELLS, CELLS, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = { -1024.0f, -1024.0f },
                                  .max = { 1024.0f, 1024.0f }));
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), point.x, point.y);
    building->s.flags |= EF_BUILDING | EF_NOT_SELECTABLE;
    pathtex = gi.MemAlloc(pathtex_size);
    memset(pathtex, 0, pathtex_size);
    pathtex->width = pathtex->height = 1;
    pathtex->map[0].b = 0xff;
    building->pathtex = pathtex;
    gi.LinkEntity(building);
    CM_BakeStaticObstacles();
    T_ASSERT(CM_PointIsPathableForRadius(&point, 0.0f));

    building->s.flags &= ~EF_NOT_SELECTABLE;
    G_AddConstruction(building);
    CM_BakeStaticObstacles();
    T_ASSERT(!CM_PointIsPathableForRadius(&point, 0.0f));
    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

/* A construction can invalidate the old straight route while a second worker
 * is still travelling to its later build site.  This is the Human04 failure:
 * the worker is in the reservation/approach lane, not yet overlapping the
 * Town Hall footprint, and must be displaced without consuming its move order. */
TEST(wc3_building, construction_displacement_preserves_later_build_route) {
    enum { CELLS = 128, FOOTPRINT = 9 };
    static uint8_t pathmap[CELLS * CELLS];
    size_t const pathtex_size = sizeof(pathTex_t) + FOOTPRINT * FOOTPRINT * sizeof(color32_t);
    edict_t *builder, *worker, *building, *waypoint;
    pathTex_t *pathtex;
    vec2_t const building_point = { 0.0f, 0.0f };
    vec2_t const worker_start = { 0.0f, -192.0f };
    vec2_t const later_build = { 0.0f, 512.0f };
    vec2_t before_displace, after_first_step;
    float normal_step;

    setup_test_world();
    memset(pathmap, 0, sizeof(pathmap));
    setup_test_pathmap(CELLS, CELLS, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = { -2048.0f, -2048.0f },
                                  .max = { 2048.0f, 2048.0f }));
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -512.0f, -512.0f);
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), worker_start.x, worker_start.y);
    building = alloc_test_unit(MAKEFOURCC('h','t','o','w'), building_point.x, building_point.y);
    builder->s.player = worker->s.player = building->s.player = game.clients[0].ps.number;
    builder->svflags |= SVF_MONSTER; worker->svflags |= SVF_MONSTER; building->svflags |= SVF_MONSTER;
    builder->stand = worker->stand = building->stand = unit_stand;
    worker->movetype = MOVETYPE_STEP; worker->think = monster_think; worker->collision = 16.0f;
    building->s.flags |= EF_BUILDING | EF_NOT_SELECTABLE;
    pathtex = gi.MemAlloc(pathtex_size);
    memset(pathtex, 0, pathtex_size);
    pathtex->width = pathtex->height = FOOTPRINT;
    FOR_LOOP(i, FOOTPRINT * FOOTPRINT) pathtex->map[i].b = 0xff;
    building->pathtex = pathtex;
    normal_step = unit_movedistance(worker);
    gi.LinkEntity(builder); gi.LinkEntity(worker); gi.LinkEntity(building);
    CM_BakeStaticObstacles();

    waypoint = Waypoint_add(&later_build);
    order_move(worker, waypoint);
    before_displace = worker->s.origin2;
    T_ASSERT(G_DisplaceBuildOccupants(builder, building));
    T_FEQ(worker->s.origin2.x, before_displace.x, 0.001f);
    T_FEQ(worker->s.origin2.y, before_displace.y, 0.001f);
    T_ASSERT(move_displacement_active(worker));
    T_STREQ(worker->animation_request, "walk");
    T_ASSERT(worker->goalentity == waypoint);
    T_ASSERT(move_is_active_order_walk(worker));

    building->s.flags &= ~EF_NOT_SELECTABLE;
    T_ASSERT(G_StartHumanConstruction(builder, building));
    T_ASSERT(!CM_PointIsPathableForRadius(&building_point, 0.0f));
    T_ASSERT(worker->goalentity == waypoint);
    T_ASSERT(move_is_active_order_walk(worker));
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\nendfunction\n"));
    level.started = true;
    level.scriptsStarted = true;
    globals.RunFrame();
    after_first_step = worker->s.origin2;
    T_FEQ(Vector2_distance(&after_first_step, &before_displace), normal_step, 0.001f);
    /* Sample mid-displacement. The route-heading stepper covers the 192-unit exit in about eight 27-unit
     * steps, so the old eight-frame sample sat on the arrival threshold and flipped with libm rounding. */
    FOR_LOOP(frame, 3) globals.RunFrame();
    T_ASSERT(Vector2_distance(&worker->s.origin2, &before_displace) > 1.0f);
    T_ASSERT(move_displacement_active(worker));
    T_STREQ(worker->animation_request, "walk");
    FOR_LOOP(frame, 240) globals.RunFrame();
    T_ASSERT(Vector2_distance(&worker->s.origin2, &later_build) <= worker->collision + 64.0f);
    T_ASSERT(!move_displacement_active(worker));
    T_ASSERT(worker->goalentity == waypoint);
    T_FEQ(waypoint->s.origin2.x, later_build.x, 0.001f);
    T_FEQ(waypoint->s.origin2.y, later_build.y, 0.001f);

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

TEST(wc3_building, construction_start_and_completion_clear_occupants) {
    enum { CELLS = 128, FOOTPRINT = 9 };
    static uint8_t pathmap[CELLS * CELLS];
    size_t const pathtex_size = sizeof(pathTex_t) + FOOTPRINT * FOOTPRINT * sizeof(color32_t);
    edict_t *builder, *occupant, *occupant2, *building;
    pathTex_t *pathtex;
    vec2_t const center = { 0.0f, 0.0f };

    setup_test_world();
    memset(pathmap, 0, sizeof(pathmap));
    setup_test_pathmap(CELLS, CELLS, pathmap);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = { -2048.0f, -2048.0f },
                                  .max = { 2048.0f, 2048.0f }));
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -512.0f, -512.0f);
    occupant = alloc_test_unit(MAKEFOURCC('h','f','o','o'), center.x, center.y);
    occupant2 = alloc_test_unit(MAKEFOURCC('h','f','o','o'), center.x, center.y);
    building = alloc_test_unit(MAKEFOURCC('h','t','o','w'), center.x, center.y);
    occupant->svflags |= SVF_MONSTER;
    occupant->s.model = 1;
    occupant->movetype = MOVETYPE_STEP;
    occupant->collision = 16.0f;
    occupant2->svflags |= SVF_MONSTER;
    occupant2->s.model = 1;
    occupant2->movetype = MOVETYPE_STEP;
    occupant2->collision = 16.0f;
    building->s.flags |= EF_BUILDING | EF_NOT_SELECTABLE;
    building->stand = unit_stand;
    pathtex = gi.MemAlloc(pathtex_size);
    memset(pathtex, 0, pathtex_size);
    pathtex->width = pathtex->height = FOOTPRINT;
    FOR_LOOP(i, FOOTPRINT * FOOTPRINT) pathtex->map[i].b = 0xff;
    building->pathtex = pathtex;
    gi.LinkEntity(builder); gi.LinkEntity(occupant); gi.LinkEntity(occupant2); gi.LinkEntity(building);
    CM_BakeStaticObstacles();

    T_ASSERT(G_StartHumanConstruction(builder, building));
    T_ASSERT(Vector2_distance(&occupant->s.origin2, &center) >= occupant->collision);
    T_ASSERT(Vector2_distance(&occupant2->s.origin2, &center) >= occupant2->collision);
    T_ASSERT(Vector2_distance(&occupant->s.origin2, &occupant2->s.origin2) >=
             occupant->collision + occupant2->collision);

    /* Walk-through construction allows a unit to enter again. Completion
     * must clear it after the finished footprint has been baked. */
    occupant->s.origin2 = center;
    occupant->s.origin.x = center.x;
    occupant->s.origin.y = center.y;
    gi.LinkEntity(occupant);
    occupant2->s.origin2 = center;
    occupant2->s.origin.x = center.x;
    occupant2->s.origin.y = center.y;
    gi.LinkEntity(occupant2);
    G_CompleteConstruction(building);
    T_ASSERT(Vector2_distance(&occupant->s.origin2, &center) >= occupant->collision);
    T_ASSERT(Vector2_distance(&occupant2->s.origin2, &center) >= occupant2->collision);
    T_ASSERT(Vector2_distance(&occupant->s.origin2, &occupant2->s.origin2) >=
             occupant->collision + occupant2->collision);

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

TEST(wc3_building, acolyte_places_haunted_mine_on_off_grid_gold_mine) {
    gameClient_t *client = &game.clients[0];
    edict_t *worker, *mine;
    UnitProfile_t profile = { .builds = "ugol" };
    vec2_t requested = { 101.0f, 99.0f }, snapped;
    uint32_t const haunted = MAKEFOURCC('u','g','o','l');

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('u','a','c','o'), 0.0f, 0.0f);
    mine = alloc_test_unit(MAKEFOURCC('n','g','o','l'), 100.0f, 100.0f);
    worker->s.player = client->ps.number;
    worker->data.UnitProfile = &profile;
    mine->s.player = PLAYER_NEUTRAL_PASSIVE;
    mine->resources = 12500;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_EQ(G_EvaluateBuildPlacement(worker, haunted, &requested, &snapped), PLACE_OK);
    T_FEQ(snapped.x, mine->s.origin2.x, 0.001f);
    T_FEQ(snapped.y, mine->s.origin2.y, 0.001f);
    T_ASSERT(G_IssueBuildOrder(worker, haunted, &requested));
    T_NOT_NULL(worker->goalentity);
    T_FEQ(worker->goalentity->s.origin2.x, mine->s.origin2.x, 0.001f);
    T_FEQ(worker->goalentity->s.origin2.y, mine->s.origin2.y, 0.001f);
}

TEST(wc3_building, shared_build_order_releases_builder_from_gold_mine) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder, *mine;
    UnitProfile_t profile = { .builds = "hbar" };
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -128, -128);
    mine = alloc_test_unit(MAKEFOURCC('n','g','o','l'), -64, -64);
    builder->s.player = client->ps.number; builder->data.UnitProfile = &profile;
    G_AddGoldMine(builder);
    G_GetGoldMine(builder)->mine = mine; G_GetGoldMine(builder)->mine_spawn_time = mine->spawn_time;
    G_SetUnitFlag(builder, UNIT_FLAG_INVULNERABLE, true); builder->s.renderfx |= RF_HIDDEN; G_AddGoldMine(mine); G_GetGoldMine(mine)->occupants = 1;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(G_IssueBuildOrder(builder, barracks, &point));
    T_ASSERT(!S_GoldMineWorkerIsInside(builder)); T_EQ((G_GetGoldMine(mine) ? G_GetGoldMine(mine)->occupants : 0), 0);
    T_ASSERT(!(builder->s.renderfx & RF_HIDDEN)); T_ASSERT(!G_UnitHasFlag(builder, UNIT_FLAG_INVULNERABLE));
    T_EQ(builder->orders->build_project, barracks); T_NOT_NULL(builder->goalentity);
}

TEST(wc3_building, building_snap_without_authored_pathing_uses_32_unit_grid) {
    vec2_t point = { 47.0f, 79.0f };

    G_SnapBuildingPoint(MAKEFOURCC('h','p','e','a'), &point);

    T_FEQ(point.x, 32.0f, 0.001f);
    T_FEQ(point.y, 64.0f, 0.001f);
}

TEST(wc3_building, human_construction_start_sets_explicit_state_and_start_life) {
    edict_t *builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);

    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;

    T_ASSERT(!G_StartHumanConstruction(builder, builder));
    T_ASSERT(G_StartHumanConstruction(builder, building));
    T_ASSERT(G_GetConstruction(building));
    T_ASSERT(G_GetConstruction(building)->paused);
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_HUMAN);
    T_ASSERT(G_GetConstruction(building)->primary_builder == builder);
    T_FEQ(G_GetConstruction(building)->progress, 0.0f, 0.001f);
    T_ASSERT(!G_GetConstruction(building) || !G_GetConstruction(building)->paid);
    T_ASSERT(!G_GetConstruction(building) || G_GetConstruction(building)->payer == 0);
    T_ASSERT(!G_GetConstruction(building) || G_GetConstruction(building)->gold == 0);
    T_ASSERT(!G_GetConstruction(building) || G_GetConstruction(building)->lumber == 0);
    T_ASSERT(building->aiflags & AI_HOLD_FRAME);
    T_FEQ(building->health.value, 100.0f, 0.001f);
}

TEST(wc3_building, human_birth_emission_tracks_active_repair_not_assigned_workers) {
    UnitAbilities_t abilities = { .abilList = "Arep" };
    edict_t *worker, *building;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    /* Ensure the primary starts in work range after the footprint relocation. */
    ((AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','p')))->level[0].range = 500.0f;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->stand = unit_stand;
    worker->collision = 16.0f;
    worker->s.player = 0;
    building->s.player = 0;
    building->collision = 32.0f;
    building->svflags |= SVF_MONSTER;
    building->health.max_value = building->health.value = 1000.0f;

    T_ASSERT(G_StartHumanConstruction(worker, building));
    T_ASSERT(building->s.flags & EF_MDX_EMISSION_PAUSED);
    T_ASSERT(building->s.flags & EF_MDX_ANIMATION_PAUSED);
    G_RunConstructionFrame(building);
    T_ASSERT(building->s.flags & EF_MDX_EMISSION_PAUSED);

    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','p')));
    /* The primary Peasant is relocated to the footprint edge. Its work move
     * (not merely a queued/walking Repair order) enables Birth emission. */
    T_ASSERT(S_RepairWorkerAdvancingHumanConstruction(worker, building));
    G_RunConstructionFrame(building);
    T_ASSERT(!(building->s.flags & EF_MDX_EMISSION_PAUSED));
    T_ASSERT(!(building->s.flags & EF_MDX_ANIMATION_PAUSED));

    G_SetUnitFlag(worker, UNIT_FLAG_PAUSED, true);
    G_RunConstructionFrame(building);
    T_ASSERT(building->s.flags & EF_MDX_EMISSION_PAUSED);
    T_ASSERT(building->s.flags & EF_MDX_ANIMATION_PAUSED);
    G_SetUnitFlag(worker, UNIT_FLAG_PAUSED, false);
    G_RunConstructionFrame(building);
    T_ASSERT(!(building->s.flags & EF_MDX_EMISSION_PAUSED));
    T_ASSERT(!(building->s.flags & EF_MDX_ANIMATION_PAUSED));

    S_CancelRepair(worker); /* a replacement Move/Stop retires this worker */
    unit_stand(worker);
    G_RunConstructionFrame(building);
    T_ASSERT(building->s.flags & EF_MDX_EMISSION_PAUSED);
    T_ASSERT(building->s.flags & EF_MDX_ANIMATION_PAUSED);
    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','p')));
    G_RunConstructionFrame(building);
    T_ASSERT(!(building->s.flags & EF_MDX_EMISSION_PAUSED));
    T_ASSERT(!(building->s.flags & EF_MDX_ANIMATION_PAUSED));

    G_StopConstruction(building);
    T_ASSERT(!(building->s.flags & EF_MDX_EMISSION_PAUSED));
    T_ASSERT(!(building->s.flags & EF_MDX_ANIMATION_PAUSED));
    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, moving_repair_worker_suspends_human_construction) {
    UnitAbilities_t abilities = { .abilList = "Arep" };
    edict_t *worker, *building;
    slkTestData_t *rows, *old_abilities;
    vec2_t move_target = { 384.0f, 0.0f };
    UnitBalance_t building_balance;
    gameQueueItem_t queue[1];
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    float progress, health;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    ((AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','p')))->level[0].range = 500.0f;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->stand = unit_stand;
    worker->collision = 16.0f;
    worker->s.player = 0;
    worker->movetype = MOVETYPE_STEP;
    worker->unitinfo.MoveSpeed = 190.0f;
    building->s.player = 0;
    building->collision = 32.0f;
    building->svflags |= SVF_MONSTER;
    building->health.max_value = building->health.value = 1000.0f;
    building_balance = *building->data.UnitBalance;
    building_balance.buildTime = 350;
    building->data.UnitBalance = &building_balance;

    T_ASSERT(G_StartHumanConstruction(worker, building));
    building->build = building; /* queue self-link drives the selected-building panel */
    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','p')));
    T_ASSERT(S_RepairWorkerAdvancingHumanConstruction(worker, building));
    worker->currentmove->think(worker);
    T_ASSERT(G_GetConstruction(building)->progress > 0.0f);
    progress = G_GetConstruction(building)->progress;
    health = building->health.value;

    /* Exercise the player-facing Move order path. It must retire the Repair
     * work move before the worker can tick construction again. */
    T_ASSERT(G_IssueUnitPointOrder(worker, "move", &move_target, false, 0, 0.0f));
    T_ASSERT(!S_RepairWorkerAdvancingHumanConstruction(worker, building));
    T_ASSERT(!G_GetBuildwork(worker) || !G_GetBuildwork(worker)->ability);
    worker->currentmove->think(worker);
    G_RunConstructionFrame(building);

    T_FEQ(G_GetConstruction(building)->progress, progress, 0.001f);
    T_FEQ(building->health.value, health, 0.001f);
    T_ASSERT(building->s.flags & EF_MDX_EMISSION_PAUSED);
    T_EQ(G_GetBuildQueue(building, queue, 1), 1);
    T_ASSERT(queue[0].flags & UI_BUILDQUEUE_ITEM_PAUSED);
    T_FEQ(queue[0].progress, progress / (building_balance.buildTime * 1000.0f), 0.0001f);
    building_queue_frame_count = 0;
    gi.Write = building_queue_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    UI_WriteStart(LAYER_INFOPANEL);
    UI_WriteBuildQueue(building, &game.clients[0]);
    T_EQ(building_queue_frame_count, 1);
    T_ASSERT(building_queue_item_flags & UI_BUILDQUEUE_ITEM_PAUSED);
    T_FEQ(building_queue_progress, progress / (building_balance.buildTime * 1000.0f), 0.0001f);
    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
    level.time += 1000;
    T_EQ(G_GetBuildQueue(building, queue, 1), 1);
    T_ASSERT(queue[0].flags & UI_BUILDQUEUE_ITEM_PAUSED);
    T_FEQ(queue[0].progress, progress / (building_balance.buildTime * 1000.0f), 0.0001f);
    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, construction_sound_label_drives_snapshot_loop_until_stop) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "B;X4;Y2;D0\n"
        "C;Y1;X1;K\"SoundLabel\"\n"
        "C;Y1;X2;K\"FileNames\"\n"
        "C;Y1;X3;K\"DirectoryBase\"\n"
        "C;Y1;X4;K\"Volume\"\n"
        "C;Y2;X1;K\"BuildingConstructionLoop\"\n"
        "C;Y2;X2;K\"loop.wav\"\n"
        "C;Y2;X3;K\"Sound\\Buildings\\\"\n"
        "C;Y2;X4;K\"96\"\n"
        "E\n";
    UnitProfile_t profile = { .buildingSoundLabel = "BuildingConstructionLoop" };
    edict_t *builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *old_rows = G_SetSLKRows("AmbienceSounds", rows);
    int (*old_soundindex)(cstring_t) = game_test_media.SoundIndex;
    __typeof__(game_test_media.SoundIndexAlias) old_sound_alias = game_test_media.SoundIndexAlias;

    building->data.UnitProfile = &profile;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;
    building_sound_path[0] = '\0';
    game_test_media.SoundIndex = building_test_sound_index; game_test_media.SoundIndexAlias = building_test_sound_index_alias;
    G_ResetSoundPresentationState();

    T_ASSERT(G_StartHumanConstruction(builder, building));
    T_EQ(building->s.sound, 91);
    T_STREQ(building_sound_path, "Sound\\Buildings\\loop.wav");
    T_FEQ(G_SoundIndexVolume(91), 96.0f / 127.0f, 0.001f);

    G_StopConstruction(building);
    T_NULL(G_GetConstruction(building));
    T_EQ(building->s.sound, 0);

    T_ASSERT(G_StartHumanConstruction(builder, building));
    T_NOT_NULL(G_GetConstruction(building));
    T_FEQ(G_GetConstruction(building)->progress, 0.0f, 0.001f);
    T_ASSERT(!G_GetConstruction(building)->paid);
    T_EQ(building->s.sound, 91);
    G_StopConstruction(building);
    T_NULL(G_GetConstruction(building));

    game_test_media.SoundIndex = old_soundindex; game_test_media.SoundIndexAlias = old_sound_alias;
    G_SetSLKRows("AmbienceSounds", old_rows); free_slk_rows(rows);
}

TEST(wc3_building, instant_build_cheat_completes_started_human_construction_on_next_frame) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    edict_t *building;
    UnitBalance_t balance;

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);
    balance = *building->data.UnitBalance;
    balance.buildTime = 60;
    building->data.UnitBalance = &balance;
    building->s.player = client->ps.number;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;
    client->cheat_instant_build = true;

    T_ASSERT(G_StartHumanConstruction(builder, building));
    T_ASSERT(G_GetConstruction(building));
    T_ASSERT(G_GetConstruction(building)->paused);

    G_RunConstructionFrame(building);

    T_ASSERT(!G_GetConstruction(building));
    T_FEQ(building->health.value, building->health.max_value, 0.001f);

    client->cheat_instant_build = false;
}

TEST(wc3_building, instant_build_cheat_completes_autonomous_construction_on_next_frame) {
    gameClient_t *client = &game.clients[0];
    edict_t *worker;
    edict_t *building;
    UnitBalance_t balance;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);
    balance = *building->data.UnitBalance;
    balance.buildTime = 60;
    building->data.UnitBalance = &balance;
    building->s.player = client->ps.number;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;
    client->cheat_instant_build = true;

    T_ASSERT(G_StartOrcConstruction(worker, building));
    T_ASSERT(G_GetConstruction(building));

    G_RunConstructionFrame(building);

    T_ASSERT(!G_GetConstruction(building));
    T_FEQ(building->health.value, building->health.max_value, 0.001f);
    T_NULL(worker->build);

    client->cheat_instant_build = false;
}

TEST(wc3_building, removing_construction_releases_repair_worker) {
    edict_t *builder;
    edict_t *building;

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;
    T_ASSERT(G_StartHumanConstruction(builder, building));
    /* Keep this lifecycle test independent of the optional Repair SLK fixture. */
    builder->build = building;
    buildwork_t *work = G_AddBuildwork(builder);
    work->ability = MAKEFOURCC('A','r','e','p');
    work->primary = true;
    G_AddConstruction(building);
    G_GetConstruction(building)->primary_builder = builder;
    T_ASSERT(builder->build == building);

    G_FreeEdict(building);
    T_NULL(builder->build);
    T_ASSERT(!G_GetBuildwork(builder) || G_GetBuildwork(builder)->ability == 0);
}

TEST(wc3_building, orc_construction_hides_worker_and_progresses_autonomously) {
    edict_t *worker;
    edict_t *building;
    UnitBalance_t balance;
    float hp_before;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    balance = *building->data.UnitBalance;
    balance.buildTime = 10;
    building->data.UnitBalance = &balance;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;

    T_ASSERT(G_StartOrcConstruction(worker, building));
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_ORC);
    T_ASSERT(G_GetConstruction(building));
    T_ASSERT(!G_GetConstruction(building) || !G_GetConstruction(building)->paused);
    T_ASSERT(G_GetConstruction(building)->worker == worker);
    T_ASSERT(G_GetConstruction(building)->worker_inside);
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);
    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_INVULNERABLE));
    T_ASSERT(worker->build == building);
    T_FEQ(building->health.value, 100.0f, 0.001f);

    hp_before = building->health.value;
    G_RunConstructionFrame(building);
    T_FEQ(G_GetConstruction(building)->progress, (float)FRAMETIME, 0.001f);
    T_ASSERT(building->health.value > hp_before);
    T_ASSERT(building->health.value < building->health.max_value);
}

TEST(wc3_building, naga_construction_hides_worker_and_progresses_autonomously) {
    edict_t *worker;
    edict_t *building;
    UnitBalance_t balance;
    float hp_before;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    balance = *building->data.UnitBalance;
    balance.buildTime = 10;
    building->data.UnitBalance = &balance;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;

    T_ASSERT(G_StartNagaConstruction(worker, building));
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_NAGA);
    T_ASSERT(!G_GetConstruction(building)->paused);
    T_ASSERT(G_GetConstruction(building)->worker == worker);
    T_ASSERT(G_GetConstruction(building)->worker_inside);
    T_ASSERT(!G_GetConstruction(building)->consumes_worker);
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);
    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_INVULNERABLE));
    T_FEQ(building->health.value, 100.0f, 0.001f);

    hp_before = building->health.value;
    G_RunConstructionFrame(building);
    T_FEQ(G_GetConstruction(building)->progress, (float)FRAMETIME, 0.001f);
    T_ASSERT(building->health.value > hp_before);
}

TEST(wc3_building, naga_build_dispatch_uses_worker_inside_construction) {
    gameClient_t *client = &game.clients[0];
    UnitData_t worker_data;
    UnitProfile_t profile = { .builds = "hbar" };
    edict_t *worker, *building = NULL;
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h', 'b', 'a', 'r');

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), -128.0f, -128.0f);
    worker_data = *worker->data.UnitData;
    worker_data.race = STR_NAGA;
    worker->data.UnitData = &worker_data;
    worker->data.UnitProfile = &profile;
    worker->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(G_IssueBuildOrder(worker, barracks, &point));
    worker->s.origin2 = worker->goalentity->s.origin2;
    build_build(worker);
    FILTER_EDICTS(ent, ent->inuse && ent->s.class_id == barracks && ent != worker) building = ent;
    T_NOT_NULL(building);
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_NAGA);
    T_ASSERT(G_GetConstruction(building)->worker == worker);
    T_ASSERT(G_GetConstruction(building)->worker_inside);
}

TEST(wc3_building, naga_build_custom_alias_resolves_to_agbu_semantics) {
    static const char ability_slk[] =
        "ID;PWXL;N;E\nB;X2;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\n"
        "C;X1;Y2;K\"A0NB\"\nC;X2;K\"AGbu\"\nE\n";
    UnitAbilities_t abilities = { .abilList = "A0NB" };
    slkTestData_t *rows = parse_slk_string(ability_slk);
    slkTestData_t *old = G_SetSLKRows("AbilityData", rows);
    edict_t *worker;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), 0, 0);
    worker->data.UnitAbilities = &abilities;

    T_EQ(G_AbilityCode(MAKEFOURCC('A', '0', 'N', 'B')), BZ_NAGA_BUILD);
    T_ASSERT(build_actor_has_base_ability(worker, BZ_NAGA_BUILD));

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, naga_build_ability_overrides_non_naga_race_dispatch) {
    gameClient_t *client = &game.clients[0];
    UnitData_t worker_data;
    UnitProfile_t profile = { .builds = "hbar" };
    UnitAbilities_t abilities = { .abilList = "AGbu" };
    edict_t *worker, *building = NULL;
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h', 'b', 'a', 'r');

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), -128.0f, -128.0f);
    worker_data = *worker->data.UnitData;
    worker_data.race = STR_HUMAN;
    worker->data.UnitData = &worker_data;
    worker->data.UnitProfile = &profile;
    worker->data.UnitAbilities = &abilities;
    worker->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(G_IssueBuildOrder(worker, barracks, &point));
    worker->s.origin2 = worker->goalentity->s.origin2;
    build_build(worker);
    FILTER_EDICTS(ent, ent->inuse && ent->s.class_id == barracks && ent != worker) building = ent;
    T_NOT_NULL(building);
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_NAGA);
}

TEST(wc3_building, orc_build_dispatch_hides_peon_with_shared_repair_ability) {
    gameClient_t *client = &game.clients[0];
    UnitData_t worker_data;
    UnitProfile_t profile = { .builds = "hbar" };
    UnitAbilities_t abilities = { .abilList = "Arep" };
    edict_t *worker, *building = NULL;
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h', 'b', 'a', 'r');

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), -128.0f, -128.0f);
    worker_data = *worker->data.UnitData;
    worker_data.race = STR_ORC;
    worker->data.UnitData = &worker_data;
    worker->data.UnitProfile = &profile;
    worker->data.UnitAbilities = &abilities;
    worker->s.player = client->ps.number;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(G_IssueBuildOrder(worker, barracks, &point));
    worker->s.origin2 = worker->goalentity->s.origin2;
    build_build(worker);
    FILTER_EDICTS(ent, ent->inuse && ent->s.class_id == barracks && ent != worker) building = ent;
    T_NOT_NULL(building);
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_ORC);
    T_ASSERT(G_GetConstruction(building)->worker == worker);
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);
}

TEST(wc3_building, legacy_custom_worker_construction_progresses_from_zero_health) {
    gameClient_t *client = &game.clients[0];
    UnitData_t worker_data;
    UnitBalance_t building_balance;
    UnitProfile_t profile = { .builds = "hbar" };
    edict_t *worker, *building;
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h', 'b', 'a', 'r');

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), -128.0f, -128.0f);
    worker_data = *worker->data.UnitData;
    worker_data.race = "custom";
    worker->data.UnitData = &worker_data;
    worker->data.UnitProfile = &profile;
    worker->s.player = client->ps.number;
    worker->stand = unit_stand;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(G_IssueBuildOrder(worker, barracks, &point));
    worker->s.origin2 = worker->goalentity->s.origin2;
    build_build(worker);
    building = worker->build;
    T_NOT_NULL(building);
    if (building) {
        building_balance = *building->data.UnitBalance;
        building_balance.buildTime = 1000;
        building->data.UnitBalance = &building_balance;
    }
    T_ASSERT(building && building->build == building);
    T_ASSERT(building && M_IsDead(building));
    T_ASSERT(worker->currentmove && worker->currentmove->think);
    T_ASSERT(building && building->data.UnitBalance && building->data.UnitBalance->buildTime > 0);
    T_ASSERT(building && building->health.max_value > 0.0f);

    if (worker->currentmove && worker->currentmove->think)
        worker->currentmove->think(worker);
    T_ASSERT(building && !M_IsDead(building));
    T_ASSERT(building && building->health.value > 0.0f);
}

TEST(wc3_building, removing_orc_construction_releases_internal_worker) {
    edict_t *worker;
    edict_t *building;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->stand = unit_stand;

    T_ASSERT(G_StartOrcConstruction(worker, building));
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);
    G_FreeEdict(building);

    T_ASSERT(!building->inuse);
    T_ASSERT(worker->inuse);
    T_ASSERT(!(worker->s.renderfx & RF_HIDDEN));
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_INVULNERABLE));
    T_NULL(worker->build);
    T_NULL(worker->goalentity);
}

TEST(wc3_building, orc_construction_restores_worker_state_after_cancel) {
    edict_t *worker;
    edict_t *building;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h', 'b', 'a', 'r'), 64, 0);
    G_SetUnitFlag(worker, UNIT_FLAG_PAUSED, true);
    G_SetUnitFlag(worker, UNIT_FLAG_INVULNERABLE, true);
    worker->s.renderfx |= RF_HIDDEN;

    T_ASSERT(G_StartOrcConstruction(worker, building));
    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_INVULNERABLE));
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);
    G_StopConstruction(building);

    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_ASSERT(G_UnitHasFlag(worker, UNIT_FLAG_INVULNERABLE));
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);
}

TEST(wc3_building, undead_construction_releases_summoner_and_keeps_progressing) {
    edict_t *worker;
    edict_t *building;
    UnitBalance_t balance;
    uint32_t release_time;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    balance = *building->data.UnitBalance;
    balance.buildTime = 60;
    building->data.UnitBalance = &balance;
    level.time = 1000;

    T_ASSERT(G_StartUndeadConstruction(worker, building));
    release_time = G_GetConstruction(building)->worker_release_time;
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_UNDEAD);
    T_ASSERT(G_GetConstruction(building)->worker == worker);
    T_ASSERT(!G_GetConstruction(building) || !G_GetConstruction(building)->worker_inside);
    T_ASSERT(!(worker->s.renderfx & RF_HIDDEN));
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_INVULNERABLE));
    T_ASSERT(release_time > level.time);

    level.time = release_time;
    G_RunConstructionFrame(building);
    T_ASSERT(G_GetConstruction(building));
    T_NULL(G_GetConstruction(building)->worker);
    T_NULL(worker->build);
    T_NULL(worker->goalentity);
    T_FEQ(G_GetConstruction(building)->progress, (float)FRAMETIME, 0.001f);
}

TEST(wc3_building, acolyte_builds_ziggurat_then_can_move_away) {
    static char const unsummon_ability_slk[] =
        "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
        "C;Y1;X4;K\"targs\"\nC;Y1;X5;K\"Cost1\"\nC;Y1;X6;K\"Cool1\"\n"
        "C;Y1;X7;K\"Rng1\"\nC;Y1;X8;K\"DataA1\"\nC;Y1;X9;K\"DataB1\"\n"
        "C;Y2;X1;K\"Auns\"\nC;Y2;X2;K\"Auns\"\nC;Y2;X3;K\"1\"\n"
        "C;Y2;X4;K\"structure,player\"\nC;Y2;X5;K\"15\"\nC;Y2;X6;K\"0\"\n"
        "C;Y2;X7;K\"0\"\nC;Y2;X8;K\"0.25\"\nC;Y2;X9;K\"80\"\nE\n";
    static char const ziggurat_balance_slk[] =
        "C;Y1;X1;K\"unitBalanceID\"\n"
        "C;Y1;X2;K\"goldcost\"\nC;Y1;X3;K\"lumbercost\"\n"
        "C;Y1;X4;K\"realHP\"\nC;Y1;X5;K\"bldtm\"\n"
        "C;Y1;X6;K\"fused\"\nC;Y1;X7;K\"fmade\"\n"
        "C;Y1;X8;K\"isbldg\"\n"
        "C;Y2;X1;K\"uzig\"\nC;Y2;X2;K100\nC;Y2;X3;K50\n"
        "C;Y2;X4;K1000\nC;Y2;X5;K60\nC;Y2;X6;K0\n"
        "C;Y2;X7;K0\nC;Y2;X8;K1\nE\n";
    gameClient_t *client;
    UnitData_t acolyte_data;
    UnitProfile_t acolyte_profile = { .builds = "uzig" };
    UnitBalance_t ziggurat_balance;
    edict_t *acolyte, *ziggurat = NULL;
    slkTestData_t *ability_rows, *old_ability, *balance_rows, *old_balance;
    vec2_t const build_point = { 64.0f, 0.0f };
    vec2_t const move_point = { -128.0f, 0.0f };
    uint32_t const acolyte_id = MAKEFOURCC('u', 'a', 'c', 'o');
    uint32_t const ziggurat_id = MAKEFOURCC('u', 'z', 'i', 'g');

    setup_test_world();
    client = &game.clients[0];
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 10000;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 10000;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    acolyte = alloc_test_unit(acolyte_id, 0.0f, 0.0f);
    ability_rows = parse_slk_string(unsummon_ability_slk);
    old_ability = G_SetSLKRows("AbilityData", ability_rows);
    balance_rows = parse_slk_string(ziggurat_balance_slk);
    old_balance = G_SetSLKRows("UnitBalance", balance_rows);
    acolyte_data = *acolyte->data.UnitData;
    acolyte_data.race = STR_UNDEAD;
    acolyte->data.UnitData = &acolyte_data;
    acolyte->data.UnitProfile = &acolyte_profile;
    T_ASSERT(G_UnitIsBuilding(ziggurat_id));
    T_ASSERT(G_WorkerCanBuild(acolyte, ziggurat_id));
    acolyte->s.player = client->ps.number;
    acolyte->svflags |= SVF_MONSTER;
    acolyte->movetype = MOVETYPE_STEP;
    acolyte->stand = unit_stand;
    acolyte->think = monster_think;
    acolyte->collision = 16.0f;
    acolyte->unitinfo.MoveSpeed = 190.0f;
    gi.LinkEntity(acolyte);

    T_ASSERT(G_IssueBuildOrder(acolyte, ziggurat_id, &build_point));
    FOR_LOOP(i, 120) {
        level.time += FRAMETIME;
        G_RunEntities();
        CM_ProcessPathJobs(65536);
        if (!ziggurat) FILTER_EDICTS(ent, ent->inuse && ent->class_id == ziggurat_id) {
            ziggurat = ent;
            ziggurat_balance = *ent->data.UnitBalance;
            ziggurat_balance.buildTime = 1;
            ent->data.UnitBalance = &ziggurat_balance;
            G_InitUnitOrders(ent);
            ent->svflags |= SVF_MONSTER;
            ent->health.max_value = 1000.0f;
            ent->health.value = ent->health.max_value;
            break;
        }
    }
    T_NOT_NULL(ziggurat);
    if (!ziggurat) {
        G_SetSLKRows("AbilityData", old_ability);
        free_slk_rows(ability_rows);
        G_SetSLKRows("UnitBalance", old_balance);
        free_slk_rows(balance_rows);
        return;
    }
    FOR_LOOP(i, 20) {
        level.time += FRAMETIME;
        G_RunEntities();
        CM_ProcessPathJobs(65536);
        if (!G_GetConstruction(ziggurat)) break;
    }
    T_ASSERT(!G_GetConstruction(ziggurat));
    T_ASSERT(acolyte->inuse);
    T_NULL(acolyte->build);
    T_ASSERT(acolyte->goalentity && acolyte->goalentity->s.origin2.x == build_point.x);
    T_ASSERT(!(acolyte->s.renderfx & RF_HIDDEN));
    T_ASSERT(!G_UnitHasFlag(acolyte, UNIT_FLAG_PAUSED));
    T_ASSERT(!G_UnitHasFlag(acolyte, UNIT_FLAG_INVULNERABLE));

    order_move(acolyte, Waypoint_add(&move_point));
    FOR_LOOP(i, 20) {
        level.time += FRAMETIME;
        G_RunEntities();
        CM_ProcessPathJobs(65536);
        if (acolyte->s.origin2.x < -64.0f) break;
    }
    T_ASSERT(acolyte->s.origin2.x < -64.0f);
    T_ASSERT(acolyte->goalentity == NULL || acolyte->goalentity->s.origin2.x < -64.0f);

    acolyte->unit_state->ranks[0] = MAKE(heroability_t, .code = MAKEFOURCC('A','u','n','s'), .level = 1);
    acolyte->mana.value = acolyte->mana.max_value = 100.0f;
    ziggurat->s.player = client->ps.number;
    G_InitUnitOrders(ziggurat);
    ziggurat->svflags |= SVF_MONSTER;
    ziggurat->s.flags |= EF_BUILDING;
    ziggurat->targtype = TARG_STRUCTURE;
    ziggurat->die = unit_die;
    T_EQ(G_UnitAbilityLevel(acolyte, MAKEFOURCC('A','u','n','s')), 1);
    T_ASSERT(ziggurat->inuse);
    T_ASSERT(!M_IsDead(ziggurat));
    T_ASSERT(!S_UnitSpellImmune(ziggurat));
    T_ASSERT(S_SpellIsFriend(acolyte, ziggurat));
    T_ASSERT(S_SpellAllowsTarget(MAKEFOURCC('A','u','n','s'), acolyte, ziggurat));
    T_ASSERT(S_CastUnitTargetSpell(acolyte, MAKEFOURCC('A','u','n','s'), ziggurat));
    FOR_LOOP(i, 40) {
        level.time += FRAMETIME;
        G_RunEntities();
        CM_ProcessPathJobs(65536);
        if (G_UnitStatusLevel(ziggurat, MAKEFOURCC('B','u','n','s'))) break;
    }
    T_ASSERT(G_UnitStatusLevel(ziggurat, MAKEFOURCC('B','u','n','s')));
    T_ASSERT(ziggurat->health.value < ziggurat->health.max_value);
    G_SetSLKRows("AbilityData", old_ability);
    free_slk_rows(ability_rows);
    G_SetSLKRows("UnitBalance", old_balance);
    free_slk_rows(balance_rows);
}

TEST(wc3_building, cancelling_undead_construction_releases_summoner) {
    edict_t *worker;
    edict_t *building;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h', 'b', 'a', 'r'), 64, 0);
    T_ASSERT(G_StartUndeadConstruction(worker, building));
    T_ASSERT(G_GetConstruction(building)->worker == worker);

    G_StopConstruction(building);
    T_NULL(G_GetConstruction(building));
    T_NULL(worker->build);
    T_NULL(worker->goalentity);
}

TEST(wc3_building, night_elf_ancient_cancel_restores_wisp_and_food) {
    edict_t *worker;
    edict_t *building;
    UnitBalance_t worker_balance;
    UnitBalance_t building_balance;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker_balance = *worker->data.UnitBalance;
    worker_balance.foodUsed = 2;
    worker->data.UnitBalance = &worker_balance;
    building_balance = *building->data.UnitBalance;
    building_balance.type = "ancient";
    building_balance.buildTime = 60;
    building->data.UnitBalance = &building_balance;
    G_SetUnitFoodUsed(worker, worker_balance.foodUsed);

    T_ASSERT(G_StartNightElfConstruction(worker, building));
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_NIGHTELF);
    T_ASSERT(G_GetConstruction(building)->consumes_worker);
    T_ASSERT(!G_GetFood(worker) || G_GetFood(worker)->used == 0);
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);

    G_StopConstruction(building);
    T_ASSERT(worker->inuse);
    T_ASSERT(!(worker->s.renderfx & RF_HIDDEN));
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_EQ(G_GetFood(worker)->used, worker_balance.foodUsed);
    T_NULL(G_GetConstruction(building));
}

TEST(wc3_building, night_elf_ancient_completion_consumes_wisp) {
    gameClient_t *saved_client;
    edict_t *worker;
    edict_t *building;
    UnitBalance_t building_balance;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    building_balance = *building->data.UnitBalance;
    building_balance.type = "ancient";
    building->data.UnitBalance = &building_balance;
    building->stand = building_test_stand;
    building_stand_calls = 0;

    T_ASSERT(G_StartNightElfConstruction(worker, building));
    T_ASSERT(G_GetConstruction(building)->consumes_worker);
    saved_client = g_edicts[0].client;
    g_edicts[0].client = NULL;
    G_CompleteConstruction(building);
    g_edicts[0].client = saved_client;

    T_ASSERT(!worker->inuse);
    T_NULL(G_GetConstruction(building));
    T_EQ(building_stand_calls, 1);
}

TEST(wc3_building, night_elf_non_ancient_completion_releases_wisp) {
    edict_t *worker;
    edict_t *building;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h', 'b', 'a', 'r'), 64, 0);
    building->stand = building_test_stand;
    T_ASSERT(G_StartNightElfConstruction(worker, building));
    T_ASSERT(!G_GetConstruction(building) || !G_GetConstruction(building)->consumes_worker);
    T_ASSERT(worker->s.renderfx & RF_HIDDEN);

    G_CompleteConstruction(building);
    T_ASSERT(worker->inuse);
    T_ASSERT(!(worker->s.renderfx & RF_HIDDEN));
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_NULL(worker->build);
    T_NULL(worker->goalentity);
}

TEST(wc3_building, cancelling_night_elf_non_ancient_construction_releases_wisp) {
    edict_t *worker;
    edict_t *building;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h', 'p', 'e', 'a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h', 'b', 'a', 'r'), 64, 0);
    T_ASSERT(G_StartNightElfConstruction(worker, building));
    G_StopConstruction(building);

    T_ASSERT(worker->inuse);
    T_ASSERT(!(worker->s.renderfx & RF_HIDDEN));
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_PAUSED));
    T_NULL(worker->build);
    T_NULL(worker->goalentity);
}

TEST(wc3_building, cancel_build_command_resolves_to_shared_cancel_handler) {
    T_EQ(FindAbilityForCommand(STR_CmdCancelBuild)->proc, FindAbilityForCommand(STR_CmdCancel)->proc);
}

TEST(wc3_building, replacing_pre_spawn_build_order_clears_project) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    UnitProfile_t profile = { .builds = "hbar" };
    vec2_t point = { 64.0f, 64.0f };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -128, -128);
    builder->s.player = client->ps.number;
    builder->data.UnitProfile = &profile;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;

    T_ASSERT(G_IssueBuildOrder(builder, barracks, &point));
    T_EQ(builder->orders->build_project, barracks);
    unit_stand(builder);
    T_EQ(builder->orders->build_project, 0);
}

TEST(wc3_building, cancel_human_construction_refunds_releases_and_publishes) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Arep" };
    UnitBalance_t balance;
    slkTestData_t *rows, *old_abilities;
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(barracks, 64, 0);
    builder->data.UnitAbilities = &abilities;
    builder->stand = unit_stand;
    builder->collision = 16.0f;
    builder->s.player = client->ps.number;
    building->s.player = client->ps.number;
    building->svflags |= SVF_MONSTER;
    building->stand = unit_stand;
    balance = *building->data.UnitBalance;
    balance.goldCost = 100;
    balance.lumberCost = 80;
    balance.foodUsed = 2;
    building->data.UnitBalance = &balance;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;

    T_ASSERT(G_StartHumanConstruction(builder, building));
    G_AddConstruction(building);
    G_GetConstruction(building)->paid = true;
    G_GetConstruction(building)->payer = client->ps.number;
    G_GetConstruction(building)->gold = balance.goldCost;
    G_GetConstruction(building)->lumber = balance.lumberCost;
    building->build = building;
    G_SetUnitFoodUsed(building, balance.foodUsed);
    repair_build_primary(builder, building);
    T_ASSERT(builder->build == building);
    T_EQ(G_GetPlayerTechCountValue(client, barracks), 1);

    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 0;
    level.events.read = level.events.write = 0;

    T_ASSERT(G_CancelStructureConstruction(building));

    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 75);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 60);
    T_ASSERT(building->svflags & SVF_DEADMONSTER);
    T_NULL(G_GetConstruction(building));
    T_NULL(building->build);
    T_NULL(builder->build);
    T_ASSERT(!G_GetBuildwork(builder) || G_GetBuildwork(builder)->ability == 0);
    T_ASSERT(!G_GetFood(building) || G_GetFood(building)->used == 0);
    T_EQ(G_GetPlayerTechCountValue(client, barracks), 0);
    T_EQ(level.events.write, 4);
    T_EQ(level.events.queue[0].type, EVENT_PLAYER_UNIT_CONSTRUCT_CANCEL);
    T_EQ(level.events.queue[1].type, EVENT_UNIT_CONSTRUCT_CANCEL);
    T_EQ(level.events.queue[2].type, EVENT_UNIT_DEATH);
    T_EQ(level.events.queue[3].type, EVENT_PLAYER_UNIT_DEATH);
    T_ASSERT(level.events.queue[0].edict == building);
    T_ASSERT(!G_CancelStructureConstruction(building));
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 75);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 60);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, cancel_human_construction_without_payment_does_not_refund) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    edict_t *building;

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    builder->s.player = client->ps.number;
    building->s.player = client->ps.number;
    building->svflags |= SVF_MONSTER;
    building->stand = unit_stand;
    T_ASSERT(G_StartHumanConstruction(builder, building));
    building->build = building;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 7;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 9;

    T_ASSERT(G_CancelStructureConstruction(building));

    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 7);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 9);
    T_ASSERT(building->svflags & SVF_DEADMONSTER);
}

TEST(wc3_building, cancel_command_cancels_selected_spawned_construction) {
    edict_t *clent;
    gameClient_t *client;
    edict_t *building;
    bool was_connected;

    setup_test_world();
    clent = &g_edicts[0];
    client = clent->client;
    was_connected = client->connected;
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    building->s.player = client->ps.number;
    building->svflags |= SVF_MONSTER;
    building->stand = unit_stand;
    G_AddConstruction(building);
    G_GetConstruction(building)->paid = true;
    G_GetConstruction(building)->payer = client->ps.number;
    G_GetConstruction(building)->gold = 100;
    G_GetConstruction(building)->lumber = 80;
    building->build = building;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 0;
    G_SelectEntity(client, building);
    client->connected = false;

    CMD_CancelCommand(clent);

    T_ASSERT(building->svflags & SVF_DEADMONSTER);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 75);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 60);
    client->connected = was_connected;
}

TEST(wc3_building, dead_building_releases_baked_static_pathing) {
    edict_t *building;
    pathTex_t *pathtex;
    vec2_t point = { 0.0f, 0.0f };
    size_t const pathtex_size = sizeof(*pathtex) + sizeof(color32_t);

    setup_test_world();
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), point.x, point.y);
    building->svflags |= SVF_MONSTER;
    building->stand = unit_stand;
    pathtex = gi.MemAlloc(pathtex_size);
    memset(pathtex, 0, pathtex_size);
    pathtex->width = 1;
    pathtex->height = 1;
    pathtex->map[0].b = 0xff;
    building->pathtex = pathtex;
    gi.LinkEntity(building);
    CM_BakeStaticObstacles();

    T_ASSERT(!CM_PointIsPathableForRadius(&point, 0.0f));
    unit_die(building, NULL);
    T_ASSERT(CM_PointIsPathableForRadius(&point, 0.0f));

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

TEST(wc3_building, legacy_orc_burrow_completion_publishes_construct_finish_and_grants_food) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder;
    edict_t *building;
    UnitBalance_t balance;
    gameClient_t *saved_client;

    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('o','p','e','o'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('o','t','r','b'), 64, 0);
    balance = *building->data.UnitBalance;
    builder->s.player = client->ps.number;
    builder->stand = unit_stand;
    builder->collision = 16.0f;
    building->s.player = client->ps.number;
    building->svflags |= SVF_MONSTER;
    building->stand = building_test_stand;
    building->collision = 32.0f;
    balance.buildTime = 1;
    balance.foodMade = 10;
    building->data.UnitBalance = &balance;
    building->health.max_value = 1000.0f;
    building->health.value = 999.0f;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 0;
    level.events.read = level.events.write = 0;
    building_stand_calls = 0;

    repair_build_legacy(builder, building);
    building->build = building;
    T_ASSERT(builder->build == building);
    T_ASSERT(building->build == building);

    /* Avoid HUD/FDF refresh in this engine-level test while preserving the
     * owning game client used for food accounting. */
    saved_client = g_edicts[0].client;
    g_edicts[0].client = NULL;
    builder->currentmove->think(builder);
    g_edicts[0].client = saved_client;

    T_NULL(builder->build);
    T_NULL(building->build);
    T_EQ(building_stand_calls, 1);
    T_FEQ(building->health.value, building->health.max_value, 0.001f);
    T_EQ(G_GetFood(building)->made, 10);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP], 10);
    T_EQ(level.events.write, 2);
    T_EQ(level.events.queue[0].type, EVENT_PLAYER_UNIT_CONSTRUCT_FINISH);
    T_ASSERT(level.events.queue[0].edict == building);
    T_EQ(level.events.queue[1].type, EVENT_UNIT_CONSTRUCT_FINISH);
    T_ASSERT(level.events.queue[1].edict == building);
}

TEST(wc3_building, completing_construction_clears_state_publishes_once_and_grants_food_once) {
    gameClient_t *client = &game.clients[0];
    edict_t *builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);
    UnitBalance_t balance = *building->data.UnitBalance;

    balance.foodMade = 6;
    building->data.UnitBalance = &balance;
    building->s.player = client->ps.number;
    building->health.max_value = 1000.0f;
    building->health.value = 400.0f;
    G_AddConstruction(building);
    G_GetConstruction(building)->paused = true;
    G_GetConstruction(building)->type = CONSTRUCTION_HUMAN;
    G_GetConstruction(building)->primary_builder = builder;
    G_GetConstruction(building)->progress = 500.0f;
    G_GetConstruction(building)->paid = true;
    G_GetConstruction(building)->payer = client->ps.number;
    G_GetConstruction(building)->gold = 100;
    G_GetConstruction(building)->lumber = 50;
    building->aiflags |= AI_HOLD_FRAME;
    building->s.sound = 91;
    building->stand = building_test_stand;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 10;
    level.events.write = 0;
    level.events.read = 0;
    building_stand_calls = 0;

    {
        /* Prevent G_CompleteConstruction from invoking HUD refresh (which
         * requires FDF/UI state unavailable in tests) by hiding the player
         * entity from G_GetPlayerEntityByNumber while the call runs. */
        gameClient_t *saved_client = g_edicts[0].client;
        g_edicts[0].client = NULL;
        G_CompleteConstruction(building);
        g_edicts[0].client = saved_client;
    }

    T_NULL(G_GetConstruction(building));
    T_ASSERT(!(building->aiflags & AI_HOLD_FRAME));
    T_EQ(building->s.sound, 0);
    T_FEQ(building->health.value, building->health.max_value, 0.001f);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP], 16);
    T_EQ(G_GetFood(building)->made, 6);
    T_EQ(building_stand_calls, 1);
    T_EQ(client->score.values[WC3_PLAYER_SCORE_STRUCT_BUILT], 1);
    T_ASSERT(building->sound->owner_pending != 0);
    T_EQ(level.events.write, 2);
    T_EQ(level.events.queue[0].type, EVENT_PLAYER_UNIT_CONSTRUCT_FINISH);
    T_ASSERT(level.events.queue[0].edict == building);
    T_EQ(level.events.queue[1].type, EVENT_UNIT_CONSTRUCT_FINISH);
    T_ASSERT(level.events.queue[1].edict == building);

    G_CompleteConstruction(building);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP], 16);
    T_EQ(client->score.values[WC3_PLAYER_SCORE_STRUCT_BUILT], 1);
    T_EQ(building_stand_calls, 1);
    T_EQ(level.events.write, 2);
}

TEST(wc3_building, legacy_construction_death_clears_snapshot_loop) {
    setup_test_world();
    edict_t *building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);

    building->build = building;
    building->s.sound = 91;
    unit_die(building, NULL);

    T_EQ(building->s.sound, 0);
}

TEST(wc3_building, plain_build_error_text_is_not_resolved_as_trigger_string_zero) {
    mapTrigStr_t zero = { .id = 0 };

    snprintf(zero.text, sizeof(zero.text), "Human02");
    ((mapInfo_t *)level.mapinfo)->strings = &zero;

    T_STREQ(G_LevelString("Unable to build there."), "Unable to build there.");
    T_STREQ(G_LevelString("TRIGSTR_0"), "Human02");
    T_STREQ(G_LevelString("TRIGSTR_bad"), "TRIGSTR_bad");
}

TEST(wc3_building, human_repair_capability_comes_from_unit_ability_list) {
    edict_t *worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    UnitAbilities_t human_repair = { .abilList = "Arep" };
    UnitAbilities_t generic_repair = { .abilList = "Aren" };

    worker->data.UnitAbilities = &human_repair;
    T_ASSERT(G_UnitHasHumanRepair(worker));

    worker->data.UnitAbilities = &generic_repair;
    T_ASSERT(!G_UnitHasHumanRepair(worker));

    worker->data.UnitAbilities = NULL;
    T_ASSERT(!G_UnitHasHumanRepair(worker));
}

/* Construction used to teleport the primary builder to the first ring exit of
 * the just-baked footprint, which the player sees as a horizontal jump.  The
 * builder now stays exactly where its accepted build order ended and works from
 * its own site: Repair range is measured against the authored footprint, so a
 * worker standing inside the footprint is already in range. */
TEST(wc3_building, human_builder_works_from_inside_its_own_construction_site) {
    enum { FOOTPRINT_W = 10, FOOTPRINT_H = 10 };
    edict_t *builder;
    edict_t *building;
    pathTex_t *pathtex;
    UnitAbilities_t abilities = { .abilList = "Arep" };
    slkTestData_t *rows, *old_abilities;
    size_t const pathtex_size = sizeof(*pathtex) +
                                FOOTPRINT_W * FOOTPRINT_H * sizeof(color32_t);
    vec2_t const start = { 0.0f, 0.0f };
    animation_t birth = { .name = "birth", .interval = { 1000, 3000 } };
    UnitBalance_t balance;
    float progress, health;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), start.x, start.y);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), start.x, start.y);
    balance = *building->data.UnitBalance;
    balance.buildTime = 60;
    building->data.UnitBalance = &balance;
    builder->data.UnitAbilities = &abilities;
    builder->collision = 16.0f;
    builder->s.model = 1;
    builder->stand = unit_stand;
    building->s.model = 1;
    building->movetype = MOVETYPE_NONE;
    building->svflags |= SVF_MONSTER;
    building->s.flags |= EF_BUILDING;
    building->health.max_value = 1200.0f;
    building->health.value = 1200.0f;
    building->stand = unit_stand;

    pathtex = gi.MemAlloc(pathtex_size);
    memset(pathtex, 0, pathtex_size);
    pathtex->width = FOOTPRINT_W;
    pathtex->height = FOOTPRINT_H;
    FOR_LOOP(i, FOOTPRINT_W * FOOTPRINT_H) pathtex->map[i].b = 0xff;
    building->pathtex = pathtex;

    gi.LinkEntity(builder);
    gi.LinkEntity(building);
    CM_BakeStaticObstacles();
    T_ASSERT(!CM_PointIsPathableForRadius(&start, builder->collision));

    building->animation = &birth;
    T_ASSERT(G_StartHumanConstruction(builder, building));
    repair_build_primary(builder, building);

    T_ASSERT(builder->build == building);
    T_ASSERT(G_GetConstruction(building)->primary_builder == builder);
    /* No relocation: the worker is still on the site it walked to. */
    T_FEQ(builder->s.origin2.x, start.x, 0.001f);
    T_FEQ(builder->s.origin2.y, start.y, 0.001f);
    T_STREQ(builder->currentmove->animation, "stand work");

    /* The builder contributes construction progress from inside the site. */
    progress = G_GetConstruction(building)->progress;
    health = building->health.value;
    FOR_LOOP(i, 4) builder->currentmove->think(builder);
    T_ASSERT(G_GetConstruction(building)->progress > progress);
    T_ASSERT(building->health.value > health);

    building->pathtex = NULL;
    gi.MemFree(pathtex);
    building_restore_repair_data(old_abilities, rows);
}

/* The builder may stay inside the baked site, so a later order out of it must
 * not deadlock on static pathing: the mover walks to the nearest legal point
 * before ordinary routing resumes. */
TEST(wc3_building, human_builder_walks_out_of_its_own_construction_site) {
    enum { FOOTPRINT_W = 10, FOOTPRINT_H = 10 };
    edict_t *builder;
    edict_t *building;
    pathTex_t *pathtex;
    UnitAbilities_t abilities = { .abilList = "Arep" };
    slkTestData_t *rows, *old_abilities;
    size_t const pathtex_size = sizeof(*pathtex) +
                                FOOTPRINT_W * FOOTPRINT_H * sizeof(color32_t);

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    builder = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0.0f, 0.0f);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0.0f, 0.0f);
    builder->data.UnitAbilities = &abilities;
    builder->collision = 16.0f;
    builder->s.model = 1;
    builder->movetype = MOVETYPE_STEP;
    builder->stand = unit_stand;
    building->s.model = 1;
    building->movetype = MOVETYPE_NONE;
    building->svflags |= SVF_MONSTER;
    building->s.flags |= EF_BUILDING;
    building->health.max_value = 1200.0f;
    building->health.value = 1200.0f;
    building->stand = unit_stand;

    pathtex = gi.MemAlloc(pathtex_size);
    memset(pathtex, 0, pathtex_size);
    pathtex->width = FOOTPRINT_W;
    pathtex->height = FOOTPRINT_H;
    FOR_LOOP(i, FOOTPRINT_W * FOOTPRINT_H) pathtex->map[i].b = 0xff;
    building->pathtex = pathtex;

    gi.LinkEntity(builder);
    gi.LinkEntity(building);
    CM_BakeStaticObstacles();
    T_ASSERT(G_StartHumanConstruction(builder, building));
    repair_build_primary(builder, building);
    T_ASSERT(builder->build == building);

    {
        vec2_t dest = { 512.0f, 0.0f };
        T_ASSERT(unit_issueorder(builder, "move", &dest));
        FOR_LOOP(i, 40) {
            CM_ProcessPathJobs(65536);
            if (!builder->currentmove || !builder->currentmove->think) break;
            builder->currentmove->think(builder);
        }
    }

    T_ASSERT(CM_PointIsPathableForRadius(&builder->s.origin2, builder->collision));
    T_ASSERT(builder->s.origin2.x > 200.0f);

    building->pathtex = NULL;
    gi.MemFree(pathtex);
    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, completed_repair_uses_repair_time_ratios_and_fractional_costs) {
    gameClient_t *client = &game.clients[0];
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    UnitBalance_t balance;
    gameClient_t *saved_client;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    worker->s.player = client->ps.number;
    building->s.player = client->ps.number;
    balance = *building->data.UnitBalance;
    balance.reptm = 10;
    balance.buildTime = 100;
    balance.goldRep = 5;
    balance.lumberRep = 3;
    building->data.UnitBalance = &balance;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    building->svflags |= SVF_MONSTER;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 100;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;

    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    T_NOT_NULL(worker->currentmove);
    T_STREQ(worker->currentmove->animation, "stand work");

    saved_client = g_edicts[0].client;
    g_edicts[0].client = NULL;
    FOR_LOOP(i, 20) worker->currentmove->think(worker);
    g_edicts[0].client = saved_client;

    /* Aren fixture: DataA=1, DataB=2, reptm=10. Over two seconds the
     * building gains 400 HP. Costs accumulate at 1 gold/sec and 0.6
     * lumber/sec, proving sub-unit tick costs are retained. buildTime=100
     * also proves reptm wins as the completed-repair duration source. */
    T_FEQ(building->health.value, 900.0f, 0.001f);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_GOLD], 98);
    T_EQ(client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER], 99);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, militia_blocks_build_and_harvest_until_inactive) {
    UnitProfile_t profile = { .builds = "hbar" };
    UnitAbilities_t abilities = { .abilList = "Ahar" };
    edict_t *worker;
    militia_t *militia;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitProfile = &profile;
    worker->data.UnitAbilities = &abilities;
    T_ASSERT(G_WorkerCanBuild(worker, MAKEFOURCC('h','b','a','r')));
    T_ASSERT(S_HarvestCanLumber(worker));
    T_ASSERT(S_HarvestCanGold(worker));
    militia = G_AddMilitia(worker);
    militia->active = true;
    T_ASSERT(!G_WorkerCanBuild(worker, MAKEFOURCC('h','b','a','r')));
    T_ASSERT(!S_HarvestCanLumber(worker));
    T_ASSERT(!S_HarvestCanGold(worker));
    militia->active = false;
    T_ASSERT(G_WorkerCanBuild(worker, MAKEFOURCC('h','b','a','r')));
    T_ASSERT(S_HarvestCanLumber(worker));
    T_ASSERT(S_HarvestCanGold(worker));
}

TEST(wc3_building, roc_peasant_aliased_repair_order_repairs_damaged_structure) {
    static char const roc_repair_slk[] =
        "ID;PWXL;N;E\n"
        "B;X23;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\nC;X2;K\"code\"\nC;X3;K\"uberAlias\"\n"
        "C;X4;K\"comments\"\nC;X5;K\"useInEditor\"\nC;X6;K\"hero\"\n"
        "C;X7;K\"item\"\nC;X8;K\"sort\"\nC;X9;K\"checkDep\"\n"
        "C;X10;K\"levels\"\nC;X11;K\"reqLevel\"\nC;X12;K\"targs\"\n"
        "C;X13;K\"Cast1\"\nC;X14;K\"Dur1\"\nC;X15;K\"HeroDur1\"\n"
        "C;X16;K\"Cool1\"\nC;X17;K\"Cost1\"\nC;X18;K\"Area1\"\n"
        "C;X19;K\"Rng1\"\nC;X20;K\"Data11\"\nC;X21;K\"Data12\"\n"
        "C;X22;K\"Data13\"\nC;X23;K\"Data14\"\n"
        "C;X1;Y2;K\"Ahrp\"\nC;X2;K\"Arep\"\nC;X3;K\"Arep\"\n"
        "C;X4;K\"Repair (Human)\"\nC;X5;K1\nC;X6;K0\nC;X7;K0\n"
        "C;X8;K\"unit\"\nC;X9;K1\nC;X10;K1\nC;X11;K0\n"
        "C;X12;K\"mechanical,friend,nonancient\"\nC;X13;K0\nC;X14;K0\n"
        "C;X15;K0\nC;X16;K0\nC;X17;K0\nC;X18;K0\nC;X19;K50\n"
        "C;X20;K0.35\nC;X21;K1.5\nC;X22;K0\nC;X23;K0.15\n"
        "E\n";
    gameClient_t *client = &game.clients[0];
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Ahrp" };
    UnitBalance_t balance;
    slkTestData_t *rows = parse_slk_string(roc_repair_slk);
    slkTestData_t *old_abilities = G_SetSLKRows("AbilityData", rows);

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    worker->s.player = client->ps.number;
    building->s.player = client->ps.number;
    balance = *building->data.UnitBalance;
    balance.reptm = 10;
    balance.buildTime = 100;
    balance.goldRep = 5;
    balance.lumberRep = 3;
    building->data.UnitBalance = &balance;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    building->svflags |= SVF_MONSTER;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 100;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;

    T_ASSERT(G_UnitHasHumanRepair(worker));
    G_AddMilitia(worker)->active = true;
    T_ASSERT(!S_OrderRepair(worker, building, MAKEFOURCC('A','h','r','p')));
    T_NULL(G_GetBuildwork(worker));
    G_GetMilitia(worker)->active = false;
    T_FEQ(G_AbilityData(MAKEFOURCC('A','h','r','p'))->level[0].data[0].number, 0.35f, 0.001f);
    T_FEQ(G_AbilityData(MAKEFOURCC('A','h','r','p'))->level[0].data[1].number, 1.5f, 0.001f);
#if BZ_COMPAT_WORKAROUNDS
    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','h','r','p')));
    T_EQ(G_GetBuildwork(worker)->ability, MAKEFOURCC('A','h','r','p'));
    T_NOT_NULL(worker->currentmove);
    if (worker->currentmove) T_STREQ(worker->currentmove->animation, "stand work");

    gameClient_t *saved_client = g_edicts[0].client;
    g_edicts[0].client = NULL;
    if (worker->currentmove && worker->currentmove->think) worker->currentmove->think(worker);
    g_edicts[0].client = saved_client;
    T_ASSERT(building->health.value > 500.0f);
#else
    /* Without the RoC exception, the authored mask excludes structures. */
    T_ASSERT(!S_OrderRepair(worker, building, MAKEFOURCC('A','h','r','p')));
    T_NULL(G_GetBuildwork(worker));
    T_FEQ(building->health.value, 500.0f, 0.001f);
#endif

    G_SetSLKRows("AbilityData", old_abilities);
    free_slk_rows(rows);
}

TEST(wc3_building, repair_accepts_authored_mechanical_unit_and_rejects_organic_unit) {
    edict_t *worker;
    edict_t *mechanical;
    edict_t *organic;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    AbilityData_t *repair;
    UnitBalance_t mechanical_balance;
    UnitBalance_t organic_balance;
    UnitData_t mechanical_data;
    UnitData_t organic_data;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    repair = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','n'));
    T_NOT_NULL(repair);
    repair->level[0].targs = building_repair_stock_targets;

    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    mechanical = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    organic = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 64);
    worker->data.UnitAbilities = &abilities;
    worker->collision = 16.0f;
    worker->stand = unit_stand;

    mechanical_balance = *mechanical->data.UnitBalance;
    mechanical_balance.type = "mechanical";
    mechanical_balance.reptm = 10;
    mechanical_balance.goldRep = 0;
    mechanical_balance.lumberRep = 0;
    mechanical->data.UnitBalance = &mechanical_balance;
    mechanical_data = *mechanical->data.UnitData;
    mechanical_data.moveTypeName = "foot";
    mechanical->data.UnitData = &mechanical_data;
    mechanical->targtype = TARG_GROUND;
    mechanical->s.player = worker->s.player;
    mechanical->collision = 16.0f;
    mechanical->health.max_value = 1000.0f;
    mechanical->health.value = 500.0f;

    organic_balance = *organic->data.UnitBalance;
    organic_balance.type = "";
    organic_balance.reptm = 10;
    organic->data.UnitBalance = &organic_balance;
    organic_data = *organic->data.UnitData;
    organic_data.unitClassification = "";
    organic_data.moveTypeName = "foot";
    organic->data.UnitData = &organic_data;
    organic->targtype = TARG_GROUND;
    organic->s.player = worker->s.player;
    organic->collision = 16.0f;
    organic->health.max_value = 1000.0f;
    organic->health.value = 500.0f;

    T_ASSERT(S_OrderRepair(worker, mechanical, MAKEFOURCC('A','r','e','n')));
    T_ASSERT(worker->build == mechanical);
    T_STREQ(worker->currentmove->animation, "stand work");
    worker->currentmove->think(worker);
    T_ASSERT(mechanical->health.value > 500.0f);

    unit_stand(worker);
    T_ASSERT(!S_OrderRepair(worker, organic, MAKEFOURCC('A','r','e','n')));
    T_NULL(worker->build);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_mobile_unit_requires_mechanical_target_mask) {
    edict_t *worker;
    edict_t *mechanical;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    UnitBalance_t balance;
    UnitData_t data;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    mechanical = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    balance = *mechanical->data.UnitBalance;
    balance.type = "mechanical";
    balance.reptm = 10;
    mechanical->data.UnitBalance = &balance;
    data = *mechanical->data.UnitData;
    data.moveTypeName = "foot";
    mechanical->data.UnitData = &data;
    mechanical->targtype = TARG_GROUND;
    mechanical->s.player = worker->s.player;
    mechanical->health.max_value = 1000.0f;
    mechanical->health.value = 500.0f;

    /* The synthetic Aren row intentionally omits mechanical from targs. A
     * mobile unit must not become repairable merely because its classification
     * says mechanical; the Repair row must authorize that category too. */
    T_ASSERT(!S_OrderRepair(worker, mechanical, MAKEFOURCC('A','r','e','n')));

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_friend_target_allows_allied_completed_structure) {
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    memset(level.alliances, 0, sizeof(level.alliances));
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->s.player = 0;
    building->s.player = 1;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;

    T_ASSERT(!S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    level.alliances[0][1] |= 1u << ALLIANCE_PASSIVE;
    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    T_ASSERT(worker->build == building);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, allied_repair_does_not_take_over_active_human_construction) {
    edict_t *primary;
    edict_t *ally;
    edict_t *building;
    UnitAbilities_t human_repair = { .abilList = "Arep" };
    AbilityData_t *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    memset(level.alliances, 0, sizeof(level.alliances));
    level.alliances[1][0] |= 1u << ALLIANCE_PASSIVE;

    repair = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','p'));
    T_NOT_NULL(repair);
    repair->level[0].targs = building_repair_stock_targets;

    primary = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    ally = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 64, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 96, 0);
    primary->data.UnitAbilities = &human_repair;
    ally->data.UnitAbilities = &human_repair;
    primary->s.player = building->s.player = 0;
    ally->s.player = 1;

    T_ASSERT(G_StartHumanConstruction(primary, building));
    T_ASSERT(G_GetConstruction(building)->primary_builder == primary);
    T_ASSERT(!S_OrderRepair(ally, building, MAKEFOURCC('A','r','e','p')));
    T_ASSERT(G_GetConstruction(building)->primary_builder == primary);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_datae_adds_range_only_for_floating_mechanical_units) {
    edict_t *worker;
    edict_t *floating;
    edict_t *ground;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    AbilityData_t *repair;
    UnitBalance_t floating_balance;
    UnitBalance_t ground_balance;
    UnitData_t floating_data;
    UnitData_t ground_data;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    repair = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','n'));
    T_NOT_NULL(repair);
    repair->level[0].targs = building_repair_stock_targets;
    repair->level[0].range = 50.0f;
    repair->level[0].data[4].number = 75.0f;

    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    floating = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 130, 0);
    ground = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 130, 64);
    worker->data.UnitAbilities = &abilities;
    worker->stand = unit_stand;
    worker->collision = 16.0f;

    floating_balance = *floating->data.UnitBalance;
    floating_balance.type = "mechanical";
    floating_balance.reptm = 10;
    floating->data.UnitBalance = &floating_balance;
    floating_data = *floating->data.UnitData;
    floating_data.moveTypeName = "float";
    floating->data.UnitData = &floating_data;
    floating->targtype = TARG_GROUND;
    floating->s.player = worker->s.player;
    floating->collision = 16.0f;
    floating->health.max_value = 1000.0f;
    floating->health.value = 500.0f;

    ground_balance = *ground->data.UnitBalance;
    ground_balance.type = "mechanical";
    ground_balance.reptm = 10;
    ground->data.UnitBalance = &ground_balance;
    ground_data = *ground->data.UnitData;
    ground_data.moveTypeName = "foot";
    ground->data.UnitData = &ground_data;
    ground->targtype = TARG_GROUND;
    ground->s.player = worker->s.player;
    ground->collision = 16.0f;
    ground->health.max_value = 1000.0f;
    ground->health.value = 500.0f;

    /* 130 > 16+16+50, but 130 <= 16+16+50+75. */
    T_ASSERT(S_OrderRepair(worker, floating, MAKEFOURCC('A','r','e','n')));
    T_STREQ(worker->currentmove->animation, "stand work");

    unit_stand(worker);
    T_ASSERT(S_OrderRepair(worker, ground, MAKEFOURCC('A','r','e','n')));
    T_STREQ(worker->currentmove->animation, "walk");

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_nonancient_mask_rejects_ancient_but_renew_can_accept_it) {
    edict_t *worker;
    edict_t *ancient;
    UnitAbilities_t abilities = { .abilList = "Arep,Arst" };
    AbilityData_t *repair;
    AbilityData_t *renew;
    UnitBalance_t balance;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    repair = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','p'));
    renew = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','s','t'));
    T_NOT_NULL(repair);
    T_NOT_NULL(renew);
    repair->level[0].targs = building_repair_stock_targets;
    renew->level[0].targs = building_renew_stock_targets;

    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    ancient = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    balance = *ancient->data.UnitBalance;
    balance.type = "ancient";
    balance.reptm = 10;
    ancient->data.UnitBalance = &balance;
    ancient->s.player = worker->s.player;
    ancient->health.max_value = 1000.0f;
    ancient->health.value = 500.0f;

    T_ASSERT(!S_OrderRepair(worker, ancient, MAKEFOURCC('A','r','e','p')));
    T_ASSERT(S_OrderRepair(worker, ancient, MAKEFOURCC('A','r','s','t')));
    T_ASSERT(worker->build == ancient);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_order_walks_to_remote_target_without_teleporting) {
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    vec2_t start;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -256, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 256, 0);
    worker->data.UnitAbilities = &abilities;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    building->svflags |= SVF_MONSTER;
    building->s.player = worker->s.player;
    start = worker->s.origin2;

    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    T_FEQ(worker->s.origin2.x, start.x, 0.001f);
    T_FEQ(worker->s.origin2.y, start.y, 0.001f);
    T_ASSERT(worker->goalentity == building);
    T_STREQ(worker->currentmove->animation, "walk");

    unit_stand(worker);
    T_ASSERT(!G_GetBuildwork(worker) || G_GetBuildwork(worker)->ability == 0);
    T_NULL(worker->build);
    T_NULL(worker->goalentity);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_button_then_target_issues_repair_order) {
    edict_t *clent = &g_edicts[0];
    gameClient_t *client = clent->client;
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Arep" };
    slkTestData_t *rows, *old_abilities;
    char target_number[16];
    cstring_t button[] = { "button", "Arep" };
    cstring_t select_target[] = { "select", target_number };

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    building->svflags |= SVF_MONSTER;
    building->targtype = TARG_STRUCTURE;
    worker->s.player = client->ps.number;
    building->s.player = client->ps.number;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    snprintf(target_number, sizeof(target_number), "%u", (unsigned)building->s.number);
    G_SelectEntity(client, worker);

    G_ClientCommand(clent, 2, button);
    T_NOT_NULL(client->menu.on_entity_selected);
    T_EQ(client->menu.ability_code, MAKEFOURCC('A','r','e','p'));
    T_ASSERT(client->menu.supports_order_queue);

    G_ClientCommand(clent, 2, select_target);

    T_ASSERT(worker->build == building);
    T_EQ(G_GetBuildwork(worker)->ability, MAKEFOURCC('A','r','e','p'));
    T_NOT_NULL(worker->currentmove);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, spawn_initializes_authored_default_repair_autocast) {
    UnitAbilities_t abilities = {
        .abilList = "Aren",
        .defaultActiveAbility = MAKEFOURCC('A','r','e','n')
    };
    gameCommandButton_t button;
    edict_t *worker;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitAbilities = &abilities;

    SP_SpawnUnit(worker);

    T_EQ(worker->unit_state->autocast, MAKEFOURCC('A','r','e','n'));
    T_ASSERT(worker->aiflags & AI_AUTOCAST_ACTIVE);
    T_ASSERT(worker->aiflags & AI_AUTOCAST_REPAIR);
    T_ASSERT(G_UnitAutocastIsOn(worker, MAKEFOURCC('A','r','e','n')));
    T_ASSERT(G_BuildCommandButton(worker, "Aren", false, 0, &button));
    T_EQ(button.alternate_active, 1);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, spawn_without_default_active_repair_stays_disabled) {
    UnitAbilities_t abilities = { .abilList = "Aren" };
    gameCommandButton_t button;
    edict_t *worker, *building;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 96, 0);
    worker->data.UnitAbilities = &abilities;
    building->s.player = worker->s.player;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;

    SP_SpawnUnit(worker);
    worker->runtime.acquisition_range = 400.0f;
    gi.LinkEntity(worker);
    gi.LinkEntity(building);

    T_EQ(worker->unit_state->autocast, 0);
    T_ASSERT(!(worker->aiflags & AI_AUTOCAST_ACTIVE));
    T_ASSERT(!(worker->aiflags & AI_AUTOCAST_REPAIR));
    T_ASSERT(!G_UnitAutocastIsOn(worker, MAKEFOURCC('A','r','e','n')));
    T_ASSERT(!G_TryUnitAutocast(worker));
    T_NULL(worker->build);
    T_ASSERT(G_BuildCommandButton(worker, "Aren", false, 0, &button));
    T_EQ(button.alternate_active, 0);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, default_self_rally_does_not_autorepair_producer) {
    UnitBalance_t worker_balance = { .buildTime = 0, .foodUsed = 0, .foodMade = 0 };
    UnitAbilities_t worker_abilities = { .abilList = "Arep" };
    UnitProfile_t producer_profile = { .trains = "hpea" };
    bool old_instant_build;
    edict_t *worker, *producer;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    game.clients[0].ps.number = 0;
    old_instant_build = game.clients[0].cheat_instant_build;
    game.clients[0].cheat_instant_build = true;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    producer = alloc_test_unit(MAKEFOURCC('h','t','o','w'), 64, 0);
    worker->data.UnitAbilities = &worker_abilities;
    worker->s.player = game.clients[0].ps.number;
    producer->data.UnitProfile = &producer_profile;
    producer->s.flags |= EF_BUILDING;
    producer->svflags |= SVF_MONSTER;
    producer->s.player = worker->s.player;
    producer->targtype = TARG_STRUCTURE;
    producer->collision = 32.0f;
    producer->movetype = MOVETYPE_NONE;
    producer->stand = unit_stand;
    producer->health.max_value = 1000.0f;
    producer->health.value = 500.0f;
    worker->data.UnitBalance = &worker_balance;
    worker->collision = 16.0f;
    worker->stand = unit_stand;
    G_SetUnitFlag(worker, UNIT_FLAG_TRAINING, true);
    worker->s.renderfx |= RF_HIDDEN;
    producer->build = worker;

    /* The unit starts production with Auto Repair off. Completion must not
     * Smart-interact with the damaged producer as though it were a rally order. */
    SP_SpawnUnit(worker);
    T_EQ(worker->unit_state->autocast, 0);
    T_ASSERT(!(worker->aiflags & AI_AUTOCAST_REPAIR));
    ai_train_build(producer);
    T_ASSERT(!G_UnitHasFlag(worker, UNIT_FLAG_TRAINING));
    T_ASSERT(!(worker->s.renderfx & RF_HIDDEN));
    T_EQ(worker->unit_state->autocast, 0);
    T_ASSERT(!(worker->aiflags & AI_AUTOCAST_REPAIR));
    T_FEQ(producer->health.value, 500.0f, 0.01f);
    T_NULL(worker->orders->follow_target);
    T_ASSERT(worker->build != producer);
    T_ASSERT(worker->goalentity != producer);
    T_ASSERT(!G_GetBuildwork(worker) || G_GetBuildwork(worker)->ability == 0);

    game.clients[0].cheat_instant_build = old_instant_build;
    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_autocast_toggle_is_unit_state) {
    edict_t *worker;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitAbilities = &abilities;
    repair = FindAbilityForCommand("Aren");

    T_NOT_NULL(repair);
    T_ASSERT(!G_UnitAutocastIsOn(worker, FS_SLKKey(repair->classname)));
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    T_ASSERT(worker->aiflags & AI_AUTOCAST_REPAIR);
    T_ASSERT(worker->aiflags & AI_AUTOCAST_ACTIVE);
    T_ASSERT(G_UnitAutocastIsOn(worker, FS_SLKKey(repair->classname)));
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), false));
    T_ASSERT(!(worker->aiflags & AI_AUTOCAST_REPAIR));
    T_ASSERT(!(worker->aiflags & AI_AUTOCAST_ACTIVE));
    T_ASSERT(!G_UnitAutocastIsOn(worker, FS_SLKKey(repair->classname)));

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, autocast_command_updates_only_focused_unit_type_subgroup) {
    UnitAbilities_t abilities = { .abilList = "Aren" };
    cstring_t command[] = { "autocast", "Aren" };
    uint32_t const code = MAKEFOURCC('A','r','e','n');
    slkTestData_t *rows, *old_abilities;
    edict_t *first, *second, *other_type;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    first = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    second = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 32, 0);
    other_type = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64, 0);
    edict_t *units[] = { first, second, other_type };
    FOR_LOOP(i, sizeof(units) / sizeof(units[0])) {
        units[i]->data.UnitAbilities = &abilities;
        units[i]->s.player = 0;
        units[i]->selected = 1;
    }
    T_ASSERT(G_FocusSelectedUnit(game.clients, first));

    G_ClientCommand(g_edicts, 2, command);
    T_ASSERT(G_UnitAutocastIsOn(first, code));
    T_ASSERT(G_UnitAutocastIsOn(second, code));
    T_ASSERT(!G_UnitAutocastIsOn(other_type, code));

    G_ClientCommand(g_edicts, 2, command);
    T_ASSERT(!G_UnitAutocastIsOn(first, code));
    T_ASSERT(!G_UnitAutocastIsOn(second, code));
    T_ASSERT(!G_UnitAutocastIsOn(other_type, code));
    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, autocast_mixed_focused_subgroup_displays_off_and_normalizes_on) {
    UnitAbilities_t abilities = { .abilList = "Aren" };
    cstring_t command[] = { "autocast", "Aren" };
    uint32_t const code = MAKEFOURCC('A','r','e','n');
    gameCommandButton_t button;
    slkTestData_t *rows, *old_abilities;
    edict_t *first, *second;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    first = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    second = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 32, 0);
    edict_t *units[] = { first, second };
    FOR_LOOP(i, sizeof(units) / sizeof(units[0])) {
        units[i]->data.UnitAbilities = &abilities;
        units[i]->s.player = 0;
        units[i]->selected = 1;
    }
    T_ASSERT(G_FocusSelectedUnit(game.clients, first));
    T_ASSERT(G_SetUnitAutocast(first, code, true));
    T_ASSERT(!G_UnitAutocastIsOn(second, code));

    T_ASSERT(G_BuildCommandButton(first, "Aren", false, 0, &button));
    T_EQ(button.alternate_active, 0);

    G_ClientCommand(g_edicts, 2, command);
    T_ASSERT(G_UnitAutocastIsOn(first, code));
    T_ASSERT(G_UnitAutocastIsOn(second, code));
    T_ASSERT(G_BuildCommandButton(first, "Aren", false, 0, &button));
    T_EQ(button.alternate_active, 1);

    G_ClientCommand(g_edicts, 2, command);
    T_ASSERT(!G_UnitAutocastIsOn(first, code));
    T_ASSERT(!G_UnitAutocastIsOn(second, code));
    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repairon_and_repairoff_immediate_orders_toggle_without_starting_repair) {
    edict_t *worker;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitAbilities = &abilities;
    repair = FindAbilityForCommand("Aren");

    T_NOT_NULL(repair);
    T_EQ(G_OrderId("repair"), 852024);
    T_EQ(G_OrderId("repairon"), 852025);
    T_EQ(G_OrderId("repairoff"), 852026);
    T_STREQ(G_OrderId2String(852024), "repair");
    T_STREQ(G_OrderId2String(852025), "repairon");
    T_STREQ(G_OrderId2String(852026), "repairoff");
    T_ASSERT(unit_issueimmediateorder(worker, G_OrderId2String(852025)));
    T_ASSERT(G_UnitAutocastIsOn(worker, FS_SLKKey(repair->classname)));
    T_NULL(worker->build);
    T_ASSERT(unit_issueimmediateorder(worker, G_OrderId2String(852026)));
    T_ASSERT(!G_UnitAutocastIsOn(worker, FS_SLKKey(repair->classname)));
    T_NULL(worker->build);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_command_button_exposes_autocast_secondary_command) {
    edict_t *worker;
    UnitAbilities_t abilities = { .abilList = "Arep" };
    gameCommandButton_t button;
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitAbilities = &abilities;
    repair = FindAbilityForCommand("Arep");

    T_NOT_NULL(repair);
    T_ASSERT(G_BuildCommandButton(worker, "Arep", false, 0, &button));
    T_STREQ(button.alternate, "autocast Arep");
    T_EQ(button.alternate_active, 0);

    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    T_ASSERT(G_BuildCommandButton(worker, "Arep", false, 0, &button));
    T_STREQ(button.alternate, "autocast Arep");
    T_EQ(button.alternate_active, 1);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, roc_peasant_repair_button_uses_aliased_repair_presentation) {
    static char const roc_human_repair[] =
        "ID;PWXL;N;E\n"
        "B;X2;Y2;D0\n"
        "C;X1;Y1;K\"alias\"\n"
        "C;X2;K\"code\"\n"
        "C;X1;Y2;K\"Ahrp\"\n"
        "C;X2;K\"Arep\"\n"
        "E\n";
    UnitAbilities_t abilities = { .abilList = "Ahrp" };
    gameCommandButton_t button;
    slkTestData_t *rows = parse_slk_string(roc_human_repair);
    slkTestData_t *old = G_SetSLKRows("AbilityData", rows);
    edict_t *worker;

    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitAbilities = &abilities;

    bool const built = G_BuildCommandButton(worker, "Ahrp", false, 0, &button);
    T_STREQ(button.command, "Ahrp");
#if BZ_COMPAT_WORKAROUNDS
    T_ASSERT(built);
    T_ASSERT(button.art[0] != '\0');
#else
    T_ASSERT(!built);
    T_EQ(button.art[0], '\0');
#endif

    G_SetSLKRows("AbilityData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, repair_autocast_chooses_nearest_valid_damaged_building) {
    edict_t *worker;
    edict_t *near_building;
    edict_t *far_building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    near_building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 96, 0);
    far_building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 256, 0);
    worker->data.UnitAbilities = &abilities;
    worker->runtime.acquisition_range = 400.0f;
    worker->collision = 16.0f;
    near_building->collision = far_building->collision = 32.0f;
    near_building->s.player = far_building->s.player = worker->s.player;
    near_building->health.max_value = far_building->health.max_value = 1000.0f;
    near_building->health.value = 900.0f;
    far_building->health.value = 100.0f;
    gi.LinkEntity(worker);
    gi.LinkEntity(near_building);
    gi.LinkEntity(far_building);
    repair = FindAbilityForCommand("Aren");

    T_NOT_NULL(repair);
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    T_ASSERT(G_TryUnitAutocast(worker));
    T_ASSERT(worker->build == near_building);
    T_ASSERT(worker->build != far_building);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_autocast_can_choose_damaged_mechanical_unit) {
    edict_t *worker;
    edict_t *mechanical;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    AbilityData_t *repair_data;
    ability_t const *repair;
    UnitBalance_t balance;
    UnitData_t data;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    repair_data = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','n'));
    T_NOT_NULL(repair_data);
    repair_data->level[0].targs = building_repair_stock_targets;

    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    mechanical = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 96, 0);
    worker->data.UnitAbilities = &abilities;
    worker->runtime.acquisition_range = 400.0f;
    worker->collision = 16.0f;

    balance = *mechanical->data.UnitBalance;
    balance.type = "mechanical";
    balance.reptm = 10;
    mechanical->data.UnitBalance = &balance;
    data = *mechanical->data.UnitData;
    data.moveTypeName = "foot";
    mechanical->data.UnitData = &data;
    mechanical->targtype = TARG_GROUND;
    mechanical->s.player = worker->s.player;
    mechanical->collision = 16.0f;
    mechanical->health.max_value = 1000.0f;
    mechanical->health.value = 500.0f;

    gi.LinkEntity(worker);
    gi.LinkEntity(mechanical);
    repair = FindAbilityForCommand("Aren");
    T_NOT_NULL(repair);
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    T_ASSERT(G_TryUnitAutocast(worker));
    T_ASSERT(worker->build == mechanical);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_autocast_uses_collision_aware_nearest_valid_distance) {
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 410, 0);
    worker->data.UnitAbilities = &abilities;
    worker->runtime.acquisition_range = 400.0f;
    worker->collision = 16.0f;
    building->collision = 64.0f;
    building->s.player = worker->s.player;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    gi.LinkEntity(worker);
    gi.LinkEntity(building);
    repair = FindAbilityForCommand("Aren");

    T_NOT_NULL(repair);
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    /* Center distance is 410 (> uacq 400), but edge distance is only 330.
     * Warsmash expands from the caster collision rectangle and compares unit
     * edge distance, so the nearby building remains a valid acquisition. */
    T_ASSERT(G_TryUnitAutocast(worker));
    T_ASSERT(worker->build == building);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, moving_away_while_repairing_preserves_replacement_goal) {
    edict_t *worker;
    edict_t *building;
    edict_t *waypoint;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;
    vec2_t destination = { 512.0f, 0.0f };

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->stand = unit_stand;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    building->s.player = worker->s.player;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    gi.LinkEntity(worker);
    gi.LinkEntity(building);
    repair = FindAbilityForCommand("Aren");

    T_NOT_NULL(repair);
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    T_ASSERT(worker->build == building);
    T_NE(G_GetBuildwork(worker)->ability, 0);

    waypoint = Waypoint_add(&destination);
    T_NOT_NULL(waypoint);
    order_move(worker, waypoint);

    T_ASSERT(worker->goalentity == waypoint);
    T_NULL(worker->build);
    T_ASSERT(!G_GetBuildwork(worker) || G_GetBuildwork(worker)->ability == 0);
    T_ASSERT(worker->aiflags & AI_AUTOCAST_REPAIR);
    T_ASSERT(worker->aiflags & AI_AUTOCAST_ACTIVE);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, idle_acquisition_prefers_auto_repair_over_auto_attack) {
    edict_t *worker;
    edict_t *building;
    edict_t *enemy;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;
    uint32_t stagger;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 160, 0);
    enemy = alloc_test_unit(MAKEFOURCC('o','g','r','u'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->svflags |= SVF_MONSTER;
    worker->runtime.acquisition_range = 400.0f;
    worker->unit_state->attack1.cooldown = 1.0f;
    worker->unit_state->attack1.damageBase = 1;
    building->s.player = worker->s.player;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    enemy->s.player = 1;
    enemy->svflags |= SVF_MONSTER;
    gi.LinkEntity(worker);
    gi.LinkEntity(building);
    gi.LinkEntity(enemy);
    repair = FindAbilityForCommand("Aren");

    T_NOT_NULL(repair);
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    stagger = (uint32_t)(worker - g_edicts) % 300;
    level.time = (300 - stagger) % 300;
    ai_stand(worker);

    T_ASSERT(worker->build == building);
    T_ASSERT(worker->goalentity == building);
    T_ASSERT(worker->goalentity != enemy);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, idle_acquisition_without_autocast_still_auto_attacks) {
    edict_t *worker;
    edict_t *enemy;
    uint32_t stagger;

    setup_test_world();
    ((mapInfo_t *)level.mapinfo)->players[0].playerType = kPlayerTypeHuman;
    ((mapInfo_t *)level.mapinfo)->players[1].playerType = kPlayerTypeHuman;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    enemy = alloc_test_unit(MAKEFOURCC('o','g','r','u'), 64, 0);
    worker->svflags |= SVF_MONSTER;
    worker->runtime.acquisition_range = 400.0f;
    worker->unit_state->attack1.type = ATK_NORMAL;
    worker->unit_state->attack1.cooldown = 1.0f;
    worker->unit_state->attack1.damageBase = 1;
    worker->unit_state->attack1.targetsAllowed = WC3_TARGET_FLAG_GROUND;
    enemy->s.player = 1;
    enemy->svflags |= SVF_MONSTER;
    enemy->targtype = TARG_GROUND;
    gi.LinkEntity(worker);
    gi.LinkEntity(enemy);

    stagger = (uint32_t)(worker - g_edicts) % 300;
    level.time = (300 - stagger) % 300;
    ai_stand(worker);

    T_ASSERT(worker->goalentity == enemy);
}

TEST(wc3_building, repair_autocast_ignores_full_health_nearer_building) {
    edict_t *worker;
    edict_t *full_building;
    edict_t *damaged_building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    ability_t const *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    full_building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    damaged_building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 192, 0);
    worker->data.UnitAbilities = &abilities;
    worker->runtime.acquisition_range = 400.0f;
    worker->collision = 16.0f;
    full_building->collision = damaged_building->collision = 32.0f;
    full_building->s.player = damaged_building->s.player = worker->s.player;
    full_building->health.max_value = full_building->health.value = 1000.0f;
    damaged_building->health.max_value = 1000.0f;
    damaged_building->health.value = 500.0f;
    gi.LinkEntity(worker);
    gi.LinkEntity(full_building);
    gi.LinkEntity(damaged_building);
    repair = FindAbilityForCommand("Aren");

    T_NOT_NULL(repair);
    T_ASSERT(G_SetUnitAutocast(worker, FS_SLKKey(repair->classname), true));
    T_ASSERT(G_TryUnitAutocast(worker));
    T_ASSERT(worker->build == damaged_building);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, normal_target_order_routes_repair_through_repair_behavior) {
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    building->s.player = worker->s.player;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;

    T_ASSERT(G_IssueUnitTargetOrder(worker, "repair", building, false, worker->s.player));
    T_ASSERT(worker->build == building);
    T_EQ(G_GetBuildwork(worker)->ability, MAKEFOURCC('A','r','e','n'));

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, smart_order_repairs_damaged_owned_building) {
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    building->svflags |= SVF_MONSTER;
    building->s.player = worker->s.player;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;

    T_ASSERT(unit_issuetargetorder(worker, "smart", building));
    T_NE(G_GetBuildwork(worker)->ability, 0);
    T_ASSERT(worker->build == building);
    T_STREQ(worker->currentmove->animation, "stand work");

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_stops_and_releases_state_when_target_dies) {
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    worker->data.UnitAbilities = &abilities;
    worker->stand = unit_stand;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    building->svflags |= SVF_MONSTER;
    building->s.player = worker->s.player;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;

    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    building->health.value = 0.0f;
    worker->currentmove->think(worker);

    T_ASSERT(!G_GetBuildwork(worker) || G_GetBuildwork(worker)->ability == 0);
    T_NULL(worker->build);
    T_NULL(worker->goalentity);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, standard_repair_rejects_construction_and_human_requires_paused_state) {
    edict_t *human;
    edict_t *standard;
    edict_t *building;
    UnitAbilities_t human_abilities = { .abilList = "Arep" };
    UnitAbilities_t standard_abilities = { .abilList = "Aren" };
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    human = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    standard = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 32);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    human->data.UnitAbilities = &human_abilities;
    standard->data.UnitAbilities = &standard_abilities;
    human->s.player = 0;
    standard->s.player = 0;
    building->s.player = 0;
    building->health.max_value = 1000.0f;
    building->health.value = 100.0f;
    building->svflags |= SVF_MONSTER;
    G_AddConstruction(building);
    G_GetConstruction(building)->paused = true;
    G_GetConstruction(building)->type = CONSTRUCTION_ORC;

    T_ASSERT(!S_OrderRepair(standard, building, MAKEFOURCC('A','r','e','n')));
    T_ASSERT(!S_OrderRepair(human, building, MAKEFOURCC('A','r','e','p')));
    G_GetConstruction(building)->type = CONSTRUCTION_HUMAN;
    G_GetConstruction(building)->paused = false;
    T_ASSERT(!S_OrderRepair(human, building, MAKEFOURCC('A','r','e','p')));

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, placement_cursor_uses_configured_player_color) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    gameClient_t *client;
    edict_t *worker;
    UnitProfile_t worker_profile = { .builds = "hbar" };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');

    reset_entities();
    setup_test_world();
    clent = &g_edicts[0];
    client = &game.clients[0];
    clent->inuse = true;
    clent->client = client;
    client->connected = true;
    client->ps.number = 0;
    client->ps.color = 6;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    worker->data.UnitProfile = &worker_profile;
    worker->s.player = 0;
    worker->svflags |= SVF_MONSTER;
    G_SelectEntity(client, worker);

    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    building_cursor_entity_seen = false;
    building_cursor_player = MAX_PLAYERS;
    building_cursor_effect_flags = 0;
    gi.Write = building_capture_write;
    build_menu_selectlocation(clent, barracks);
    gi.Write = old_write;

    T_ASSERT(building_cursor_entity_seen);
    T_EQ(building_cursor_player, 0);
    T_EQ((building_cursor_effect_flags & EFX_TEAM_COLOR_MASK) >> EFX_TEAM_COLOR_SHIFT, 7);
}

static edict_t *building_queued_build_preview(edict_t *worker, uint32_t queue_offset) {
    unitOrder_t const *queued;
    uint32_t slot;

    if (!worker || queue_offset >= worker->orders->queue.count) return NULL;
    slot = (worker->orders->queue.head + queue_offset) % MAX_UNIT_ORDER_QUEUE;
    queued = &worker->orders->queue.entries[slot];
    if (queued->target_type != UNIT_ORDER_TARGET_BUILD || !queued->target_number ||
        queued->target_number >= globals.num_edicts) {
        return NULL;
    }
    if (!g_edicts[queued->target_number].inuse ||
        g_edicts[queued->target_number].spawn_time != queued->target_spawn_time) {
        return NULL;
    }
    return &g_edicts[queued->target_number];
}

static edict_t *building_begin_barracks_placement(edict_t * *out_clent) {
    static UnitProfile_t const worker_profile = { .builds = "hbar" };
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    edict_t *clent;
    gameClient_t *client;
    edict_t *worker;

    setup_test_world();
    clent = &g_edicts[0];
    client = clent->client;
    clent->inuse = true;
    client->connected = true;
    client->ps.number = 0;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = G_UnitBalance(barracks)->goldCost * 4;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = G_UnitBalance(barracks)->lumberCost * 4;
    client->ps.stats[PLAYERSTATE_RESOURCE_FOOD_CAP] = 100;
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -256, -256);
    worker->data.UnitProfile = &worker_profile;
    worker->s.player = 0;
    worker->svflags |= SVF_MONSTER;
    worker->stand = unit_stand;
    G_SelectEntity(client, worker);
    build_menu_selectlocation(clent, barracks);
    if (out_clent) *out_clent = clent;
    return worker;
}

TEST(wc3_building, build_placement_enables_shift_queue_targeting) {
    edict_t *clent;

    building_begin_barracks_placement(&clent);

    T_ASSERT(clent->client->menu.supports_order_queue);
    T_ASSERT(clent->client->menu.on_location_selected == build_menu_send_builder);
    T_ASSERT(!clent->client->menu.order_queue_chained);
}

TEST(wc3_building, repeat_build_opens_build_menu_without_an_existing_build_order) {
    static char const profile_slk[] =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"id\"\nC;Y1;X2;K\"Builds\"\n"
        "C;Y2;X1;K\"hpea\"\nC;Y2;X2;K\"hbar\"\nE\n";
    slkTestData_t *rows, *old_rows;
    edict_t *clent;
    cstring_t repeat[] = { "repeatlastspell" };

    building_begin_barracks_placement(&clent);
    rows = parse_slk_string(profile_slk);
    old_rows = G_SetProfileRows(rows);
    /* A previously cast spell remains recorded, but choosing this building is newer. */
    clent->client->last_spell_code = MAKEFOURCC('A','H','h','b');
    T_ASSERT(G_CancelBuildPlacement(clent));
    T_NULL(clent->client->menu.on_location_selected);
    T_ASSERT(G_UnitHasBuildMenu(G_GetMainSelectedUnit(clent->client)));
    G_ClientCommand(clent, 1, repeat);

    T_EQ(clent->client->menu.cmdbutton, build_menu_selectlocation);
    T_NULL(clent->client->menu.on_location_selected);
    T_EQ(clent->client->menu.build_project, 0);
    G_SetProfileRows(old_rows);
    free_slk_rows(rows);
}

TEST(wc3_building, repeat_build_opens_first_selected_builder_menu_without_history) {
    static char const profile_slk[] =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"id\"\nC;Y1;X2;K\"Builds\"\n"
        "C;Y2;X1;K\"hpea\"\nC;Y2;X2;K\"hbar\"\nE\n";
    slkTestData_t *rows, *old_rows;
    edict_t *clent;
    cstring_t repeat[] = { "repeatlastspell" };

    building_begin_barracks_placement(&clent);
    rows = parse_slk_string(profile_slk);
    old_rows = G_SetProfileRows(rows);
    T_ASSERT(G_CancelBuildPlacement(clent));
    clent->client->repeat_action = CLIENT_REPEAT_ACTION_NONE;
    clent->client->last_building_code = 0;
    T_ASSERT(G_UnitHasBuildMenu(G_GetMainSelectedUnit(clent->client)));

    G_ClientCommand(clent, 1, repeat);

    T_EQ(clent->client->menu.cmdbutton, build_menu_selectlocation);
    T_NULL(clent->client->menu.on_location_selected);
    T_EQ(clent->client->menu.build_project, 0);
    G_SetProfileRows(old_rows);
    free_slk_rows(rows);
}

TEST(wc3_building, repeat_build_queues_after_existing_build_order_for_same_selection) {
    static char const profile_slk[] =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"id\"\nC;Y1;X2;K\"Builds\"\n"
        "C;Y2;X1;K\"hpea\"\nC;Y2;X2;K\"hbar\"\nE\n";
    slkTestData_t *rows, *old_rows;
    edict_t *clent;
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    cstring_t repeat[] = { "repeatlastspell" };
    cstring_t point[] = { "point", "512", "64" };
    vec2_t active_point = { 64.0f, 64.0f };
    edict_t *worker = building_begin_barracks_placement(&clent);

    rows = parse_slk_string(profile_slk);
    old_rows = G_SetProfileRows(rows);
    T_ASSERT(G_CancelBuildPlacement(clent));
    T_ASSERT(G_IssueBuildOrder(worker, barracks, &active_point));
    T_EQ(clent->client->last_build_builder, worker->s.number);
    T_EQ(clent->client->last_build_selection_count, 1);
    T_EQ(clent->client->last_build_selection[0], worker->s.number);
    G_ClientCommand(clent, 1, repeat);

    T_EQ(clent->client->menu.build_project, barracks);
    T_ASSERT(clent->client->menu.on_location_selected == build_menu_send_builder);
    T_ASSERT(clent->client->repeat_build_order_queued);
    G_ClientCommand(clent, 3, point);
    T_EQ(G_UnitQueuedOrderCount(worker), 1);
    T_EQ(worker->orders->build_project, barracks);
    T_ASSERT(!clent->client->repeat_build_order_queued);
    T_NULL(clent->client->menu.on_location_selected);
    G_SetProfileRows(old_rows);
    free_slk_rows(rows);
}

TEST(wc3_building, repeat_build_opens_new_selected_builder_menu) {
    static char const profile_slk[] =
        "ID;PWXL;N;EBB;Y2;X2\n"
        "C;Y1;X1;K\"id\"\nC;Y1;X2;K\"Builds\"\n"
        "C;Y2;X1;K\"hpea\"\nC;Y2;X2;K\"hbar\"\nE\n";
    slkTestData_t *rows, *old_rows;
    static UnitProfile_t const worker_profile = { .builds = "hbar" };
    edict_t *clent;
    gameClient_t *client;
    edict_t *first, *second;
    cstring_t repeat[] = { "repeatlastspell" };

    first = building_begin_barracks_placement(&clent);
    rows = parse_slk_string(profile_slk);
    old_rows = G_SetProfileRows(rows);
    client = clent->client;
    T_ASSERT(G_CancelBuildPlacement(clent));
    second = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 128, -256);
    second->data.UnitProfile = &worker_profile;
    second->s.player = client->ps.number;
    second->svflags |= SVF_MONSTER;
    second->stand = unit_stand;
    G_DeselectEntity(client, first);
    G_SelectEntity(client, second);
    T_ASSERT(G_UnitHasBuildMenu(G_GetMainSelectedUnit(client)));

    G_ClientCommand(clent, 1, repeat);

    T_EQ(G_GetMainSelectedUnit(client), second);
    T_EQ(client->menu.cmdbutton, build_menu_selectlocation);
    T_NULL(client->menu.on_location_selected);
    T_EQ(client->menu.build_project, 0);
    G_SetProfileRows(old_rows);
    free_slk_rows(rows);
}

TEST(wc3_building, normal_build_click_clears_placement_overlay) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    cstring_t command[] = { "point", "64", "64" };

    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    G_ClientCommand(clent, 3, command);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(clent->client->menu.on_location_selected);
    T_ASSERT(building_cursor_clear_seen);
    T_EQ(worker->orders->build_project, MAKEFOURCC('h','b','a','r'));
}

TEST(wc3_building, shift_build_click_keeps_overlay_and_queues_followup_site) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    cstring_t first[] = { "point", "64", "64", "queue" };
    cstring_t second[] = { "point", "512", "64", "queue" };

    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    G_ClientCommand(clent, 4, first);

    T_EQ(clent->client->menu.build_project, barracks);
    T_ASSERT(clent->client->menu.on_location_selected == build_menu_send_builder);
    T_ASSERT(clent->client->menu.order_queue_chained);
    T_ASSERT(!building_cursor_clear_seen);
    T_EQ(worker->orders->build_project, barracks);
    T_EQ(G_UnitQueuedOrderCount(worker), 0);

    G_ClientCommand(clent, 4, second);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, barracks);
    T_ASSERT(clent->client->menu.on_location_selected == build_menu_send_builder);
    T_ASSERT(!building_cursor_clear_seen);
    T_EQ(G_UnitQueuedOrderCount(worker), 1);
    T_EQ(worker->orders->queue.entries[worker->orders->queue.head].target_type, UNIT_ORDER_TARGET_BUILD);
    T_EQ(worker->orders->queue.entries[worker->orders->queue.head].order_id, barracks);
    T_FEQ(worker->orders->queue.entries[worker->orders->queue.head].point.x, 512.0f, 0.01f);
    T_FEQ(worker->orders->queue.entries[worker->orders->queue.head].point.y, 64.0f, 0.01f);
    {
        edict_t *preview = building_queued_build_preview(worker, 0);
        T_NOT_NULL(preview);
        T_ASSERT(preview != worker->orders->build_preview);
        T_EQ(preview->class_id, barracks);
        T_EQ(preview->s.player, worker->s.player);
        T_ASSERT(preview->svflags & SVF_OWNER_ONLY);
        T_ASSERT(preview->s.flags & EF_NOT_SELECTABLE);
        T_FEQ(preview->s.origin2.x, 512.0f, 0.01f);
        T_FEQ(preview->s.origin2.y, 64.0f, 0.01f);
        T_ASSERT(G_UnitHasFlag(preview, UNIT_FLAG_VERTEX_COLOR_SET));
        T_EQ(preview->vertex_color.a, 128);
    }
}

TEST(wc3_building, clearing_build_queue_removes_only_queued_placeholders) {
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    cstring_t first[] = { "point", "64", "64", "queue" };
    cstring_t second[] = { "point", "512", "64", "queue" };
    edict_t *active_preview;
    edict_t *queued_preview;
    uint32_t queued_spawn_time;

    G_ClientCommand(clent, 4, first);
    G_ClientCommand(clent, 4, second);
    active_preview = worker->orders->build_preview;
    queued_preview = building_queued_build_preview(worker, 0);
    T_NOT_NULL(active_preview);
    T_NOT_NULL(queued_preview);
    queued_spawn_time = queued_preview->spawn_time;

    G_ClearUnitOrderQueue(worker);

    T_EQ(G_UnitQueuedOrderCount(worker), 0);
    T_ASSERT(active_preview->inuse);
    T_ASSERT(worker->orders->build_preview == active_preview);
    T_ASSERT(!queued_preview->inuse || queued_preview->spawn_time != queued_spawn_time);
}

TEST(wc3_building, starting_queued_build_replaces_queued_placeholder_with_active_indicator) {
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    cstring_t first[] = { "point", "64", "64", "queue" };
    cstring_t second[] = { "point", "512", "64", "queue" };
    edict_t *queued_preview;
    uint32_t queued_spawn_time;

    G_ClientCommand(clent, 4, first);
    G_ClientCommand(clent, 4, second);
    queued_preview = building_queued_build_preview(worker, 0);
    T_NOT_NULL(queued_preview);
    queued_spawn_time = queued_preview->spawn_time;

    /* Simulate completion/cancellation of the current pre-spawn leg; the
     * normal stand edge then starts the next queued construction order. */
    G_ClearBuildPreview(worker);
    worker->orders->build_project = 0;
    T_ASSERT(G_UnitStartNextQueuedOrder(worker));

    T_EQ(G_UnitQueuedOrderCount(worker), 0);
    T_ASSERT(!queued_preview->inuse || queued_preview->spawn_time != queued_spawn_time);
    T_NOT_NULL(worker->orders->build_preview);
    T_ASSERT(worker->orders->build_preview != queued_preview);
    T_FEQ(worker->orders->build_preview->s.origin2.x, 512.0f, 0.01f);
    T_FEQ(worker->orders->build_preview->s.origin2.y, 64.0f, 0.01f);
}

TEST(wc3_building, scheduler_starts_queued_build_after_current_move_completes) {
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    vec2_t const move_target = { 0.0f, 0.0f };
    cstring_t build[] = { "point", "512", "64", "queue" };
    edict_t *queued_preview;
    uint32_t queued_spawn_time;

    worker->movetype = MOVETYPE_STEP;
    worker->think = monster_think;
    worker->unitinfo.MoveSpeed = 190.0f;
    T_ASSERT(G_IssueUnitPointOrder(worker, "move", &move_target, false, 0, 0.0f));
    G_ClientCommand(clent, 4, build);
    queued_preview = building_queued_build_preview(worker, 0);
    T_NOT_NULL(queued_preview);
    if (!queued_preview) return;
    queued_spawn_time = queued_preview ? queued_preview->spawn_time : 0;
    T_NOT_NULL(worker->goalentity);
    T_NOT_NULL(worker->currentmove);
    if (!worker->currentmove) return;
    T_STREQ(worker->currentmove->animation, "walk");
    T_ASSERT(G_UnitHasActiveOrder(worker));
    T_EQ(G_UnitQueuedOrderCount(worker), 1);

    FOR_LOOP(i, 120) {
        level.time += FRAMETIME;
        G_RunEntities();
        CM_ProcessPathJobs(65536);
        if (!G_UnitQueuedOrderCount(worker)) break;
    }

    T_EQ(G_UnitQueuedOrderCount(worker), 0);
    T_EQ(worker->orders->build_project, barracks);
    T_NOT_NULL(worker->orders->build_preview);
    if (!worker->orders->build_preview) return;
    T_ASSERT(worker->orders->build_preview != queued_preview);
    T_FEQ(worker->orders->build_preview->s.origin2.x, 512.0f, 0.01f);
    T_FEQ(worker->orders->build_preview->s.origin2.y, 64.0f, 0.01f);
    T_ASSERT(!queued_preview->inuse || queued_preview->spawn_time != queued_spawn_time);
}

TEST(wc3_building, scheduler_discards_queued_build_that_loses_its_resources) {
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    vec2_t const move_target = { 0.0f, 0.0f };
    cstring_t build[] = { "point", "512", "64", "queue" };
    edict_t *queued_preview;
    uint32_t queued_spawn_time;

    worker->movetype = MOVETYPE_STEP;
    worker->think = monster_think;
    worker->unitinfo.MoveSpeed = 190.0f;
    T_ASSERT(G_IssueUnitPointOrder(worker, "move", &move_target, false, 0, 0.0f));
    G_ClientCommand(clent, 4, build);
    queued_preview = building_queued_build_preview(worker, 0);
    T_NOT_NULL(queued_preview);
    if (!queued_preview) return;
    queued_spawn_time = queued_preview ? queued_preview->spawn_time : 0;
    T_NOT_NULL(worker->goalentity);
    T_NOT_NULL(worker->currentmove);
    if (!worker->currentmove) return;
    T_STREQ(worker->currentmove->animation, "walk");
    T_ASSERT(G_UnitHasActiveOrder(worker));
    T_EQ(G_UnitQueuedOrderCount(worker), 1);
    clent->client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 0;
    clent->client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 0;

    FOR_LOOP(i, 120) {
        level.time += FRAMETIME;
        G_RunEntities();
        CM_ProcessPathJobs(65536);
        if (!G_UnitQueuedOrderCount(worker)) break;
    }

    T_EQ(G_UnitQueuedOrderCount(worker), 0);
    T_EQ(worker->orders->build_project, 0);
    T_NULL(worker->orders->build_preview);
    T_ASSERT(!queued_preview->inuse || queued_preview->spawn_time != queued_spawn_time);
}

TEST(wc3_building, build_preview_does_not_reveal_fog_before_construction_starts) {
    vec2_t const worker_point = { -512.0f, -512.0f };
    vec2_t const site_point = { 512.0f, 512.0f };
    edict_t *worker, *preview, *building;

    reset_entities();
    setup_test_world();
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = { -2048.0f, -2048.0f },
                                  .max = { 2048.0f, 2048.0f }));
    G_FowInit();
    G_FowConnectPlayer(0);
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), worker_point.x, worker_point.y);
    worker->s.player = 0;
    worker->svflags |= SVF_MONSTER;
    worker->runtime.sight_radius.day = 96.0f;
    worker->runtime.sight_radius.night = 96.0f;
    preview = G_CreateBuildPreview(worker, MAKEFOURCC('h','b','a','r'), &site_point);
    T_NOT_NULL(preview);
    if (!preview) {
        G_FowShutdown();
        return;
    }

    G_FowUpdate();
    T_FEQ(preview->runtime.sight_radius.day, 0.0f, 0.001f);
    T_FEQ(preview->runtime.sight_radius.night, 0.0f, 0.001f);
    T_ASSERT(!G_FowPointIsVisible(0, &site_point));

    /* The real building edict appears only when construction begins and owns
     * the normal building sight radius from this point onward. */
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), site_point.x, site_point.y);
    building->s.player = 0;
    building->runtime.sight_radius.day = 192.0f;
    building->runtime.sight_radius.night = 192.0f;
    T_ASSERT(G_StartHumanConstruction(worker, building));
    G_FowUpdate();
    T_ASSERT(G_FowPointIsVisible(0, &site_point));

    G_FreeEdict(preview);
    G_StopConstruction(building);
    G_FowShutdown();
}

TEST(wc3_building, queued_build_payload_and_indicator_survive_save_load) {
    cstring_t filename = Test_TempPath("wc3-save-queued-build.bin");
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    vec2_t const point = { 512.0f, 64.0f };
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    edict_t *preview = G_CreateBuildPreview(worker, barracks, &point);
    uint32_t const worker_number = worker->s.number;
    uint32_t const preview_number = preview ? preview->s.number : 0;
    uint32_t const preview_spawn_time = preview ? preview->spawn_time : 0;

    T_ASSERT(preview != NULL);
    if (!preview) return;
    T_ASSERT(G_QueueUnitOrder(worker, "build", UNIT_ORDER_TARGET_BUILD, &point,
                              preview, clent->client->ps.number, 0.0f, barracks));
    strlcpy(level.map_path, "Maps\\Campaign\\QueuedBuildSaveTest.w3m", sizeof(level.map_path));
    T_ASSERT(WriteGame(filename));

    memset(&worker->orders->queue, 0, sizeof(worker->orders->queue));
    preview->inuse = false;
    T_ASSERT(ReadGame(filename));
    worker = g_edicts + worker_number;
    preview = g_edicts + preview_number;
    T_EQ(G_UnitQueuedOrderCount(worker), 1);
    T_EQ(worker->orders->queue.entries[worker->orders->queue.head].target_type, UNIT_ORDER_TARGET_BUILD);
    T_EQ(worker->orders->queue.entries[worker->orders->queue.head].order_id, barracks);
    T_EQ(worker->orders->queue.entries[worker->orders->queue.head].target_number, preview_number);
    T_EQ(worker->orders->queue.entries[worker->orders->queue.head].target_spawn_time, preview_spawn_time);
    T_ASSERT(preview->inuse);
    G_ClearUnitOrderQueue(worker);
    T_EQ(G_UnitQueuedOrderCount(worker), 0);
    T_ASSERT(!preview->inuse || preview->spawn_time != preview_spawn_time);
    remove(filename);
}

TEST(wc3_building, removing_active_preview_detaches_worker_before_slot_reuse) {
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    cstring_t point[] = { "point", "64", "64" };
    G_ClientCommand(clent, 3, point);
    edict_t *preview = worker->orders->build_preview;
    T_NOT_NULL(preview);
    if (!preview) return;
    G_FreeEdict(preview);
    T_NULL(worker->orders->build_preview);
    level.time += 1001;
    edict_t *replacement = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 300, 400);
    T_ASSERT(replacement == preview);
    G_FreeEdict(worker);
    T_ASSERT(replacement->inuse);
    T_NOT_NULL(replacement->unit_state);
}

TEST(wc3_building, removing_worker_clears_active_and_queued_build_placeholders) {
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    cstring_t first[] = { "point", "64", "64", "queue" };
    cstring_t second[] = { "point", "512", "64", "queue" };
    edict_t *active_preview;
    edict_t *queued_preview;
    uint32_t active_spawn_time, queued_spawn_time;

    G_ClientCommand(clent, 4, first);
    G_ClientCommand(clent, 4, second);
    active_preview = worker->orders->build_preview;
    queued_preview = building_queued_build_preview(worker, 0);
    T_NOT_NULL(active_preview);
    T_NOT_NULL(queued_preview);
    active_spawn_time = active_preview->spawn_time;
    queued_spawn_time = queued_preview->spawn_time;

    G_FreeEdict(worker);

    T_ASSERT(!active_preview->inuse || active_preview->spawn_time != active_spawn_time);
    T_ASSERT(!queued_preview->inuse || queued_preview->spawn_time != queued_spawn_time);
}

TEST(wc3_building, shift_release_before_success_does_not_cancel_build_overlay) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    cstring_t release[] = { "orderqueuerelease" };

    building_begin_barracks_placement(&clent);
    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    G_ClientCommand(clent, 1, release);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, barracks);
    T_ASSERT(clent->client->menu.on_location_selected == build_menu_send_builder);
    T_ASSERT(!building_cursor_clear_seen);
}

TEST(wc3_building, final_shift_release_clears_overlay_without_discarding_build_orders) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    cstring_t first[] = { "point", "64", "64", "queue" };
    cstring_t second[] = { "point", "512", "64", "queue" };
    cstring_t release[] = { "orderqueuerelease" };

    G_ClientCommand(clent, 4, first);
    G_ClientCommand(clent, 4, second);
    T_EQ(G_UnitQueuedOrderCount(worker), 1);
    edict_t *queued_preview = building_queued_build_preview(worker, 0);
    T_NOT_NULL(queued_preview);
    uint32_t const queued_preview_spawn_time = queued_preview->spawn_time;

    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    G_ClientCommand(clent, 1, release);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(clent->client->menu.on_location_selected);
    T_ASSERT(building_cursor_clear_seen);
    T_EQ(worker->orders->build_project, barracks);
    T_EQ(G_UnitQueuedOrderCount(worker), 1);
    T_ASSERT(queued_preview->inuse);
    T_EQ(queued_preview->spawn_time, queued_preview_spawn_time);
}

TEST(wc3_building, invalid_nonshift_build_click_keeps_overlay_armed) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    cstring_t command[] = { "point", "5000", "5000" };

    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    G_ClientCommand(clent, 3, command);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, barracks);
    T_ASSERT(clent->client->menu.on_location_selected == build_menu_send_builder);
    T_ASSERT(!clent->client->menu.order_queue_chained);
    T_ASSERT(!building_cursor_clear_seen);
    T_EQ(worker->orders->build_project, 0);
    T_EQ(G_UnitQueuedOrderCount(worker), 0);
}

TEST(wc3_building, invalid_shift_build_click_keeps_overlay_armed) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    uint32_t const barracks = MAKEFOURCC('h','b','a','r');
    cstring_t command[] = { "point", "5000", "5000", "queue" };

    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    G_ClientCommand(clent, 4, command);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, barracks);
    T_ASSERT(clent->client->menu.on_location_selected == build_menu_send_builder);
    T_ASSERT(!clent->client->menu.order_queue_chained);
    T_ASSERT(!building_cursor_clear_seen);
    T_EQ(worker->orders->build_project, 0);
    T_EQ(G_UnitQueuedOrderCount(worker), 0);
}

TEST(wc3_building, selection_replacement_cancels_build_overlay) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);
    edict_t *other = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 128, 128);
    char number[16];
    cstring_t command[] = { "select", number };

    other->s.player = 0;
    other->svflags |= SVF_MONSTER;
    snprintf(number, sizeof(number), "%u", (unsigned)other->s.number);
    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    G_ClientCommand(clent, 2, command);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(clent->client->menu.on_location_selected);
    T_ASSERT(building_cursor_clear_seen);
    T_ASSERT(!G_IsEntitySelected(clent->client, worker));
    T_ASSERT(G_IsEntitySelected(clent->client, other));
}

TEST(wc3_building, command_card_refresh_cancels_build_overlay) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;

    building_begin_barracks_placement(&clent);
    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    Get_Commands_f(clent);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(clent->client->menu.on_location_selected);
    T_ASSERT(building_cursor_clear_seen);
}

TEST(wc3_building, selected_worker_death_cancels_build_overlay) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent;
    edict_t *worker = building_begin_barracks_placement(&clent);

    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;
    unit_die(worker, NULL);
    gi.Write = old_write;

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(clent->client->menu.on_location_selected);
    T_ASSERT(building_cursor_clear_seen);
    T_ASSERT(!G_IsEntitySelected(clent->client, worker));
}

TEST(wc3_building, cancel_command_clears_active_build_placement_cursor) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent = &g_edicts[0];
    gameClient_t *client = clent->client;

    client->menu.on_location_selected = build_menu_send_builder;
    clent->client->menu.build_project = MAKEFOURCC('h','b','a','r');
    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;

    CMD_CancelCommand(clent);

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(client->menu.on_location_selected);
    T_ASSERT(building_cursor_clear_seen);

    gi.Write = old_write;
}

TEST(wc3_building, smartpoint_cancels_build_placement_without_moving_selected_worker) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent = &g_edicts[0];
    gameClient_t *client = clent->client;
    edict_t *worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    cstring_t command[] = { "smartpoint", "256", "256" };

    G_SelectEntity(client, worker);
    client->menu.on_location_selected = build_menu_send_builder;
    clent->client->menu.build_project = MAKEFOURCC('h','b','a','r');
    worker->goalentity = NULL;
    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;

    G_ClientCommand(clent, 3, command);

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(client->menu.on_location_selected);
    T_NULL(worker->goalentity);
    T_ASSERT(building_cursor_clear_seen);

    gi.Write = old_write;
}

TEST(wc3_building, smart_target_cancels_build_placement_before_issuing_order) {
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    edict_t *clent = &g_edicts[0];
    gameClient_t *client = clent->client;
    edict_t *worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    edict_t *target = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 128, 0);
    char target_number[16];
    cstring_t command[] = { "smart", target_number };

    snprintf(target_number, sizeof(target_number), "%u", (unsigned)target->s.number);
    G_SelectEntity(client, worker);
    client->menu.on_location_selected = build_menu_send_builder;
    clent->client->menu.build_project = MAKEFOURCC('h','b','a','r');
    worker->goalentity = NULL;
    building_cursor_opcode_seen = false;
    building_cursor_clear_seen = false;
    gi.Write = building_capture_write;

    G_ClientCommand(clent, 2, command);

    T_EQ(clent->client->menu.build_project, 0);
    T_NULL(client->menu.on_location_selected);
    T_NULL(worker->goalentity);
    T_ASSERT(building_cursor_clear_seen);

    gi.Write = old_write;
}


TEST(wc3_building, repair_order_from_stand_keeps_staged_target_and_walks) {
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), -256, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 256, 0);
    worker->data.UnitAbilities = &abilities;
    worker->stand = unit_stand;
    worker->collision = 16.0f;
    building->collision = 32.0f;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    building->svflags |= SVF_MONSTER;
    building->s.player = worker->s.player;

    /* Real spawned workers already have a stand move. Entering Repair from
     * that move must not make unit_setmove() cancel the newly staged state. */
    unit_stand(worker);
    T_NOT_NULL(worker->currentmove);
    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    T_EQ(G_GetBuildwork(worker)->ability, MAKEFOURCC('A','r','e','n'));
    T_ASSERT(worker->build == building);
    T_ASSERT(worker->goalentity == building);
    T_STREQ(worker->currentmove->animation, "walk");

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, repair_walk_handoff_requires_actual_contact) {
    gameClient_t *client = &game.clients[0];
    edict_t *worker;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Aren" };
    AbilityData_t *repair;
    UnitBalance_t balance;
    slkTestData_t *rows, *old_abilities;
    float interaction;
    float step;
    float hp_before;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    repair = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','n'));
    T_NOT_NULL(repair);
    repair->level[0].range = 50.0f;

    worker = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 200, 0);
    worker->data.UnitAbilities = &abilities;
    worker->stand = unit_stand;
    worker->collision = 16.0f;
    worker->unitinfo.MoveSpeed = 190.0f;
    worker->s.player = client->ps.number;
    building->collision = 32.0f;
    building->s.player = client->ps.number;
    building->svflags |= SVF_MONSTER;
    building->health.max_value = 1000.0f;
    building->health.value = 500.0f;
    /* The minimal hbar fixture has no repair/build duration. Give this test
     * an explicit Repair duration so its work tick exercises HP progression. */
    balance = *building->data.UnitBalance;
    balance.reptm = 10;
    balance.buildTime = 100;
    balance.goldRep = 5;
    balance.lumberRep = 3;
    building->data.UnitBalance = &balance;
    client->ps.stats[PLAYERSTATE_RESOURCE_GOLD] = 100;
    client->ps.stats[PLAYERSTATE_RESOURCE_LUMBER] = 100;

    T_ASSERT(S_OrderRepair(worker, building, MAKEFOURCC('A','r','e','n')));
    T_STREQ(worker->currentmove->animation, "walk");

    interaction = worker->collision + building->collision + repair->level[0].range;
    step = unit_movedistance(worker);
    worker->s.origin2.x = building->s.origin2.x - interaction - step * 0.5f;
    worker->s.origin2.y = building->s.origin2.y;
    gi.LinkEntity(worker);

    /* This is the runtime failure from Human02: close enough that one more
     * movement step will make contact, but not actually in Repair range yet.
     * The worker must take that step instead of starting/restarting work. */
    T_ASSERT(M_DistanceToGoal(worker) > interaction);
    T_ASSERT(M_DistanceToGoal(worker) <= interaction + step);
    worker->currentmove->think(worker);
    T_STREQ(worker->currentmove->animation, "walk");

    /* The movement tick has now crossed the interaction boundary.  The next
     * AI tick may enter work, and the following work tick must change HP. */
    T_ASSERT(M_DistanceToGoal(worker) <= interaction);
    worker->currentmove->think(worker);
    T_STREQ(worker->currentmove->animation, "stand work");
    hp_before = building->health.value;
    worker->currentmove->think(worker);
    T_ASSERT(building->health.value > hp_before);

    building_restore_repair_data(old_abilities, rows);
}

TEST(wc3_building, held_construction_birth_animation_tracks_progress) {
    edict_t *building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 64);
    UnitBalance_t balance = *building->data.UnitBalance;
    animation_t birth = {
        .name = "birth",
        .interval = { 1000, 3000 },
    };

    balance.buildTime = 10;
    building->data.UnitBalance = &balance;
    building->animation = &birth;
    G_AddConstruction(building);
    G_GetConstruction(building)->paused = true;
    building->aiflags |= AI_HOLD_FRAME;

    G_GetConstruction(building)->progress = 2500.0f;
    M_MoveFrame(building);
    T_EQ(building->s.frame, 1500);

    G_GetConstruction(building)->progress = 7500.0f;
    M_MoveFrame(building);
    T_EQ(building->s.frame, 2500);

    /* No progress means no visual drift while construction is paused. */
    M_MoveFrame(building);
    T_EQ(building->s.frame, 2500);
}

TEST(wc3_building, primary_human_builder_ignores_datad_but_extra_builder_requires_it) {
    edict_t *primary;
    edict_t *extra;
    edict_t *building;
    UnitAbilities_t abilities = { .abilList = "Arep" };
    AbilityData_t *repair;
    slkTestData_t *rows, *old_abilities;

    old_abilities = building_install_repair_data(&rows);
    setup_test_world();
    repair = (AbilityData_t *)G_AbilityData(MAKEFOURCC('A','r','e','p'));
    T_NOT_NULL(repair);
    repair->level[0].data[3].number = 0.0f;

    primary = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 0);
    extra = alloc_test_unit(MAKEFOURCC('h','p','e','a'), 0, 64);
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 64, 0);
    primary->data.UnitAbilities = &abilities;
    extra->data.UnitAbilities = &abilities;
    primary->stand = unit_stand;
    extra->stand = unit_stand;
    primary->collision = 16.0f;
    extra->collision = 16.0f;
    building->collision = 32.0f;
    primary->s.player = 0;
    extra->s.player = 0;
    building->s.player = 0;
    building->svflags |= SVF_MONSTER;
    building->health.max_value = 1000.0f;
    building->health.value = 1000.0f;

    T_ASSERT(G_StartHumanConstruction(primary, building));
    T_ASSERT(S_OrderRepair(primary, building, MAKEFOURCC('A','r','e','p')));
    T_ASSERT(G_GetBuildwork(primary)->primary);
    T_ASSERT(primary->build == building);
    T_ASSERT(G_GetConstruction(building)->primary_builder == primary);

    T_ASSERT(!S_OrderRepair(extra, building, MAKEFOURCC('A','r','e','p')));
    T_ASSERT(!G_GetBuildwork(extra) || G_GetBuildwork(extra)->ability == 0);
    T_NULL(extra->build);

    building_restore_repair_data(old_abilities, rows);
}

/* Stock Build Tiny data shape: the item carries one AbilityData alias whose
 * UnitID1 names the structure and Dur1 the autonomous build time. AIbt is a
 * zero-duration row and AIbg omits UnitID1 so the cursor cannot resolve. */
static char const building_tiny_ability_slk[] =
    "ID;PWXL;N;EBB;Y5;X14\n"
    "C;Y1;X1;K\"alias\"\nC;Y1;X2;K\"code\"\nC;Y1;X3;K\"levels\"\n"
    "C;Y1;X4;K\"targs\"\nC;Y1;X5;K\"Cost1\"\nC;Y1;X6;K\"Cool1\"\n"
    "C;Y1;X7;K\"Rng1\"\nC;Y1;X8;K\"Dur1\"\nC;Y1;X9;K\"HeroDur1\"\n"
    "C;Y1;X10;K\"DataA1\"\nC;Y1;X11;K\"DataB1\"\nC;Y1;X12;K\"DataC1\"\n"
    "C;Y1;X13;K\"DataD1\"\nC;Y1;X14;K\"UnitID1\"\n"
    "C;Y2;X1;K\"AInv\"\nC;Y2;X2;K\"AInv\"\nC;Y2;X3;K\"1\"\n"
    "C;Y2;X10;K\"6\"\nC;Y2;X12;K\"1\"\n"
    "C;Y3;X1;K\"AIbl\"\nC;Y3;X2;K\"AIbl\"\nC;Y3;X3;K\"1\"\n"
    "C;Y3;X4;K\"ground\"\nC;Y3;X5;K\"0\"\nC;Y3;X6;K\"0\"\n"
    "C;Y3;X7;K\"600\"\nC;Y3;X8;K\"3\"\nC;Y3;X14;K\"hbar\"\n"
    "C;Y4;X1;K\"AIbt\"\nC;Y4;X2;K\"AIbl\"\nC;Y4;X3;K\"1\"\n"
    "C;Y4;X4;K\"ground\"\nC;Y4;X7;K\"600\"\nC;Y4;X8;K\"0\"\nC;Y4;X14;K\"hbar\"\n"
    "C;Y5;X1;K\"AIbg\"\nC;Y5;X2;K\"AIbl\"\nC;Y5;X3;K\"1\"\n"
    "C;Y5;X4;K\"ground\"\nC;Y5;X7;K\"600\"\nC;Y5;X8;K\"3\"\nE\n";

typedef struct {
    edict_t *player, *hero, *item;
    slkTestData_t *rows, *old;
} buildingTinyFixture_t;

/* A selected inventory unit carrying one two-charge Tiny Structure item,
 * standing in cast range of the (64,64) footprint the tests place on. A
 * non-hero carrier keeps the headless info panel off the hero attribute
 * frames, which only exist once the HUD FDF is loaded. */
static buildingTinyFixture_t building_tiny_fixture(cstring_t ability) {
    static UnitAbilities_t const abilities = { .abilList = "AInv", .heroAbilList = "" };
    static ItemData_t item_data;
    buildingTinyFixture_t f;

    setup_test_world();
    f.rows = parse_slk_string(building_tiny_ability_slk);
    f.old = G_SetSLKRows("AbilityData", f.rows);
    f.player = &g_edicts[0]; f.player->client->ps.number = 0;
    f.hero = alloc_test_unit(MAKEFOURCC('h','f','o','o'), -200.0f, -200.0f);
    f.hero->data.UnitAbilities = &abilities; f.hero->s.player = 0; f.hero->svflags |= SVF_MONSTER;
    f.hero->targtype = TARG_GROUND; f.hero->health.value = f.hero->health.max_value = 100;
    f.hero->think = monster_think; f.hero->stand = unit_stand; f.hero->movetype = MOVETYPE_STEP;
    f.hero->collision = 16.0f; unit_stand(f.hero); gi.LinkEntity(f.hero);
    item_data = MAKE(ItemData_t, .abilList = ability, .uses = 2, .perishable = false);
    f.item = alloc_test_unit(MAKEFOURCC('s','t','w','p'), -200.0f, -200.0f);
    f.item->s.model = 1; f.item->movetype = MOVETYPE_NONE; f.item->targtype = TARG_ITEM;
    G_AddItem(f.item);
    G_GetItem(f.item)->carrier = NULL; G_GetItem(f.item)->inventory_slot = -1; G_GetItem(f.item)->in_world = true;
    f.item->data.ItemData = &item_data; G_GetItem(f.item)->charges = 2; f.item->spawn_time = 1234;
    gi.LinkEntity(f.item);
    T_ASSERT(G_AddItemToSlot(f.hero, f.item, 0));
    G_SelectEntity(f.player->client, f.hero);
    return f;
}

static void building_tiny_restore(buildingTinyFixture_t const *f) {
    G_SetSLKRows("AbilityData", f->old);
    free_slk_rows(f->rows);
}

static edict_t *building_find_tiny_structure(void) {
    FILTER_EDICTS(ent, ent->inuse && ent->class_id == MAKEFOURCC('h','b','a','r')) return ent;
    return NULL;
}

static uint32_t building_count_inuse_edicts(void) {
    uint32_t count = 0;
    FILTER_EDICTS(ent, ent->inuse) count++;
    return count;
}

TEST(wc3_building, tiny_structure_item_spawns_tiny_construction_and_completes_on_authored_duration) {
    buildingTinyFixture_t f = building_tiny_fixture("AIbl");
    cstring_t click[] = { "point", "64", "64" };
    edict_t *building;
    UnitBalance_t balance;

    G_UseItem(f.hero, 0);
    T_NOT_NULL(f.player->client->menu.on_location_selected);
    T_EQ(f.player->client->menu.ability_item, f.item);
    G_ClientCommand(f.player, 3, click);

    building = building_find_tiny_structure();
    T_NOT_NULL(building);
    if (!building) { building_tiny_restore(&f); return; }
    T_EQ(building->s.player, 0);
    T_NOT_NULL(G_GetConstruction(building));
    if (!G_GetConstruction(building)) { building_tiny_restore(&f); return; }
    T_EQ(G_GetConstruction(building)->type, CONSTRUCTION_TINY);
    T_FEQ(G_GetConstruction(building)->duration_ms, 3000.0f, 0.001f);
    T_ASSERT(building->build == building);
    T_ASSERT(building->health.value < building->health.max_value);
    /* Only a successful A_EXECUTE consumes the item; the targeting state is released with it. */
    T_EQ(G_ItemCharges(f.item), 1);
    T_NULL(f.player->client->menu.on_location_selected);
    T_NULL(f.player->client->menu.ability_item);

    /* The structure's normal build time must not drive the Tiny clock. */
    balance = *building->data.UnitBalance;
    balance.buildTime = 100;
    building->data.UnitBalance = &balance;
    T_ASSERT(run_test_jass("function main takes nothing returns nothing\nendfunction\n"));
    level.started = true;
    level.scriptsStarted = true;
    FOR_LOOP(frame, 15) globals.RunFrame();
    T_NOT_NULL(G_GetConstruction(building));
    if (G_GetConstruction(building)) T_FEQ(G_GetConstruction(building)->progress, 15.0f * FRAMETIME, 0.001f);
    FOR_LOOP(frame, 15) globals.RunFrame();
    T_ASSERT(building->inuse);
    T_NULL(G_GetConstruction(building));
    T_NULL(building->build);
    T_FEQ(building->health.value, building->health.max_value, 0.001f);
    building->data.UnitBalance = NULL;
    building_tiny_restore(&f);
}

TEST(wc3_building, tiny_structure_blocked_footprint_keeps_item_and_leaves_no_structure) {
    buildingTinyFixture_t f = building_tiny_fixture("AIbl");
    cstring_t click[] = { "point", "64", "64" };
    edict_t *blocker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 64.0f, 64.0f);
    uint32_t inuse;

    blocker->svflags |= SVF_MONSTER;
    blocker->collision = 16.0f;
    gi.LinkEntity(blocker);
    G_UseItem(f.hero, 0);
    T_NOT_NULL(f.player->client->menu.on_location_selected);
    inuse = building_count_inuse_edicts();
    G_ClientCommand(f.player, 3, click);
    T_NULL(building_find_tiny_structure());
    T_EQ(building_count_inuse_edicts(), inuse);
    T_EQ(G_ItemCharges(f.item), 2);
    building_tiny_restore(&f);
}

TEST(wc3_building, tiny_structure_zero_duration_completes_immediately) {
    buildingTinyFixture_t f = building_tiny_fixture("AIbt");
    cstring_t click[] = { "point", "64", "64" };
    edict_t *building;

    G_UseItem(f.hero, 0);
    G_ClientCommand(f.player, 3, click);
    building = building_find_tiny_structure();
    T_NOT_NULL(building);
    if (building) {
        T_NULL(G_GetConstruction(building));
        T_NULL(building->build);
        T_FEQ(building->health.value, building->health.max_value, 0.001f);
    }
    T_EQ(G_ItemCharges(f.item), 1);
    building_tiny_restore(&f);
}

/* An unresolvable Tiny cursor (AIbg without UnitID1) must not leave the
 * client in a half-open target mode where only a dead Cancel button exists. */
TEST(wc3_building, tiny_structure_without_cursor_adds_no_cancel_button) {
    buildingTinyFixture_t f = building_tiny_fixture("AIbg");
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    void (*old_unicast)(edict_t *) = gi.unicast;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;

    building_commandbar_layouts = 0; building_last_byte = -1;
    gi.Write = building_layout_capture_write; gi.unicast = building_test_unicast;
    game_test_media.ImageIndex = building_test_image_index;
    G_UseItem(f.hero, 0);
    gi.Write = old_write; gi.unicast = old_unicast; game_test_media.ImageIndex = old_image_index;
    T_NULL(f.player->client->menu.on_location_selected);
    T_NULL(f.player->client->menu.ability_item);
    T_EQ(building_commandbar_layouts, 0);
    T_EQ(G_ItemCharges(f.item), 2);
    building_tiny_restore(&f);
}

/* The info-panel build timer follows the Tiny clock, not the structure's buildTime. */
TEST(wc3_building, tiny_construction_queue_timer_uses_authored_duration) {
    gameClient_t *client = &game.clients[0];
    edict_t *building;
    UnitBalance_t balance;
    void (*old_write)(pfWriteType_t, void const *) = gi.Write;
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;

    setup_test_world();
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 0, 0);
    balance = *building->data.UnitBalance;
    balance.buildTime = 100;
    building->data.UnitBalance = &balance;
    building->s.player = client->ps.number;
    building->build = building;
    G_AddConstruction(building);
    G_GetConstruction(building)->type = CONSTRUCTION_TINY;
    G_GetConstruction(building)->duration_ms = 9000.0f;
    building->health.value = building->health.max_value * 0.5f;
    gi.Write = building_queue_capture_write;
    game_test_media.ImageIndex = building_test_image_index;
    building_queue_frame_count = 0;
    UI_WriteStart(LAYER_INFOPANEL);
    UI_WriteBuildQueue(building, client);
    T_EQ(building_queue_frame_count, 1);
    T_EQ(building_queue_numitems, 1);
    T_EQ(building_queue_endtime - building_queue_starttime, 9000);

    building->build = NULL;
    G_FreeConstruction(building);
    building->data.UnitBalance = NULL;
    gi.Write = old_write;
    game_test_media.ImageIndex = old_image_index;
}


/* Rosp is a player technology; a unit's authored Upgrades Used controls
 * whether stock barricades activate, and a directly granted Aspi with no
 * Rosp entry remains independent of the War Mill. */
static cstring_t building_spikes_modern_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_spiked_barricades_modern") ? "1" : fallback;
}

static cstring_t building_tft_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "fs_expansion") ? "1" : fallback;
}

static cstring_t building_roc_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "fs_expansion") ? "0" : fallback;
}

TEST(wc3_building, crypt_fiend_burrow_is_a_tft_research_gated_command) {
    static UnitAbilities_t const abilities = { .abilList = "Abur" };
    static cstring_t const ability_config =
        "[Abur]\nArt=ReplaceableTextures\\CommandButtons\\BTNBurrow.blp\n"
        "Buttonpos=0,2\nTip=Burrow\n"
        "[Rubu]\nName=Burrow\n";
    cstring_t (*previous_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *owner = &game.clients[0];
    playerTechState_t old_tech[MAX_PLAYER_TECH_STATE];
    edict_t *fiend;
    gameCommandButton_t buttons[16];
    uint32_t const burrow = MAKEFOURCC('A','b','u','r');
    uint32_t const research = MAKEFOURCC('R','u','b','u');
    uint8_t count;
    bool found;

    reset_entities(); setup_test_world();
    owner = &game.clients[0]; owner->ps.number = 0;
    memcpy(old_tech, owner->tech, sizeof(old_tech));
    memset(owner->tech, 0, sizeof(owner->tech));
    G_SetPlayerTechMaxAllowed(owner, research, 1);
    fiend = alloc_test_unit(MAKEFOURCC('u','c','r','y'), 0, 0);
    fiend->s.player = owner->ps.number;
    fiend->data.UnitAbilities = &abilities;
    fiend->unit_state->ranks[0] = MAKE(heroability_t, .code = burrow, .level = 1);
    T_ASSERT(G_TestPushAbilityConfig(ability_config));

    gi.CvarString = building_roc_cvar;
    T_ASSERT(!G_UnitAbilityResearchVisible(fiend, burrow));
    count = G_GetCommandButtons(fiend, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Abur")) found = true;
    T_ASSERT(!found);

    gi.CvarString = building_tft_cvar;
    T_ASSERT(G_UnitAbilityResearchVisible(fiend, burrow));
    T_ASSERT(!G_UnitAbilityResearchAvailable(fiend, burrow));
    count = G_GetCommandButtons(fiend, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Abur")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
        T_NOT_NULL(strstr(buttons[i].ubertip, "Requires:"));
        T_NOT_NULL(strstr(buttons[i].ubertip, "Burrow"));
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(owner, research, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(fiend, burrow));
    count = G_GetCommandButtons(fiend, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Abur")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
        T_ASSERT(!strstr(buttons[i].ubertip, "Requires:"));
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(owner, research, 0);
    G_SetPlayerTechMaxAllowed(owner, research, -1);
    G_TestPopAbilityConfig();
    gi.CvarString = previous_cvar;
    memcpy(owner->tech, old_tech, sizeof(old_tech));
}

TEST(wc3_building, tft_necromancer_raise_dead_is_available_before_skeletal_mastery) {
    static UnitAbilities_t const abilities = { .abilList = "Arai" };
    static UnitBalance_t const balance = { .upgrades = "Rusm" };
    static cstring_t const skeletal_mastery_slk =
        "ID;PWXL;N;EBB;Y2;X4\n"
        "C;Y1;X1;K\"upgradeid\"\nC;Y1;X2;K\"effect1\"\n"
        "C;Y1;X3;K\"code1\"\nC;Y1;X4;K\"maxlevel\"\n"
        "C;Y2;X1;K\"Rusm\"\nC;Y2;X2;K\"rlev\"\n"
        "C;Y2;X3;K\"Arai\"\nC;Y2;X4;K1\nE\n";
    static cstring_t const ability_config =
        "[Arai]\nArt=ReplaceableTextures\\CommandButtons\\BTNRaiseDead.blp\n"
        "Buttonpos=0,0\nTip=Raise Dead\n";
    cstring_t (*previous_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *owner;
    edict_t *necromancer;
    slkTestData_t *upgrade_rows = parse_slk_string(skeletal_mastery_slk);
    slkTestData_t *old_upgrade_rows;
    gameCommandButton_t buttons[16];
    uint32_t const skeletal_mastery = MAKEFOURCC('R','u','s','m');
    uint32_t const raise_dead = MAKEFOURCC('A','r','a','i');
    uint8_t count;
    bool found = false;

    reset_entities();
    setup_test_world();
    old_upgrade_rows = G_SetSLKRows("UpgradeData", upgrade_rows);
    owner = &game.clients[0];
    owner->ps.number = 0;
    G_SetPlayerTechMaxAllowed(owner, skeletal_mastery, 1);
    necromancer = alloc_test_unit(MAKEFOURCC('u','n','e','c'), 0, 0);
    necromancer->s.player = owner->ps.number;
    necromancer->data.UnitAbilities = (UnitAbilities_t *)&abilities;
    necromancer->data.UnitBalance = (UnitBalance_t *)&balance;
    gi.CvarString = building_tft_cvar;
    T_ASSERT(G_TestPushAbilityConfig(ability_config));

    T_EQ(G_UnitAbilityLevel(necromancer, raise_dead), 1u);
    T_ASSERT(G_UnitAbilityResearchVisible(necromancer, raise_dead));
    T_ASSERT(G_UnitAbilityResearchAvailable(necromancer, raise_dead));
    count = G_GetCommandButtons(necromancer, buttons, 16);
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Arai")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);

    /* Skeletal Mastery is still recognized as the ability's rank upgrade. */
    G_SetPlayerTechResearched(owner, skeletal_mastery, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(necromancer, raise_dead));
    T_EQ(G_UnitAbilityLevel(necromancer, raise_dead), 2u);

    G_SetPlayerTechResearched(owner, skeletal_mastery, 0);
    T_EQ(G_UnitAbilityLevel(necromancer, raise_dead), 1u);
    G_SetPlayerTechMaxAllowed(owner, skeletal_mastery, -1);
    G_TestPopAbilityConfig();
    gi.CvarString = previous_cvar;
    G_SetSLKRows("UpgradeData", old_upgrade_rows);
    free_slk_rows(upgrade_rows);
}

static cstring_t building_spikes_classic_cvar(cstring_t name, cstring_t fallback) {
    return !strcmp(name, "wc3_spiked_barricades_modern") ? "0" : fallback;
}

TEST(wc3_building, enchanted_crows_gates_faerie_fire_in_storm_crow_form) {
    static UnitAbilities_t const crow_abilities = { .abilList = "Afa2" };
    static UnitAbilities_t const talon_abilities = { .abilList = "Afae" };
    static cstring_t const ability_config =
        "[Afa2]\nArt=ReplaceableTextures\\CommandButtons\\BTNFaerieFire.blp\n"
        "Buttonpos=0,2\nTip=Faerie Fire\n";
    cstring_t (*previous_cvar)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *owner;
    edict_t *crow, *druid;
    gameCommandButton_t buttons[16];
    uint32_t const mark = MAKEFOURCC('R','e','e','c');
    uint8_t count;
    bool found;

    reset_entities();
    setup_test_world();
    owner = &game.clients[0];
    owner->ps.number = 0;
    memset(owner->tech, 0, sizeof(owner->tech));
    G_SetPlayerTechMaxAllowed(owner, mark, 1);
    crow = alloc_test_unit(MAKEFOURCC('e','d','t','m'), 0, 0);
    crow->s.player = owner->ps.number;
    crow->data.UnitAbilities = &crow_abilities;
    druid = alloc_test_unit(MAKEFOURCC('e','d','o','t'), 64, 0);
    druid->s.player = owner->ps.number;
    druid->data.UnitAbilities = &talon_abilities;

    T_ASSERT(G_TestPushAbilityConfig(ability_config));
    gi.CvarString = building_roc_cvar;
    T_ASSERT(!G_UnitAbilityResearchVisible(crow, MAKEFOURCC('A','f','a','2')));
    count = G_GetCommandButtons(crow, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Afa2")) found = true;
    T_ASSERT(!found);

    gi.CvarString = building_tft_cvar;
    T_ASSERT(G_UnitAbilityResearchVisible(crow, MAKEFOURCC('A','f','a','2')));
    T_ASSERT(!G_UnitAbilityResearchAvailable(crow, MAKEFOURCC('A','f','a','2')));
    count = G_GetCommandButtons(crow, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Afa2")) {
        found = true;
        T_ASSERT(buttons[i].disabled);
    }
    T_ASSERT(found);

    G_SetPlayerTechResearched(owner, mark, 1);
    T_ASSERT(G_UnitAbilityResearchAvailable(crow, MAKEFOURCC('A','f','a','2')));
    count = G_GetCommandButtons(crow, buttons, 16);
    found = false;
    FOR_LOOP(i, count) if (!strcmp(buttons[i].command, "Afa2")) {
        found = true;
        T_ASSERT(!buttons[i].disabled);
    }
    T_ASSERT(found);
    T_ASSERT(G_UnitAbilityResearchAvailable(druid, MAKEFOURCC('A','f','a','e')));

    G_SetPlayerTechResearched(owner, mark, 0);
    G_SetPlayerTechMaxAllowed(owner, mark, -1);
    G_TestPopAbilityConfig();
    gi.CvarString = previous_cvar;
}

TEST(wc3_building, spiked_barricades_research_uses_owner_tech_and_classic_upgrade_data) {
    static const char upgrades[] =
        "ID;PWXL;N;E\nB;X7;Y2;D0\n"
        "C;X1;Y1;K\"upgradeid\"\nC;X2;K\"maxlevel\"\n"
        "C;X3;K\"effect1\"\nC;X4;K\"base1\"\nC;X5;K\"mod1\"\n"
        "C;X6;K\"lumberbase\"\nC;X7;K\"lumbermod\"\n"
        "C;X1;Y2;K\"Rosp\"\nC;X2;K3\nC;X3;K\"rspi\"\n"
        "C;X4;K4\nC;X5;K6\nC;X6;K75\nC;X7;K100\nE\n";
    gameClient_t *owner = &game.clients[0], *other = &game.clients[1];
    cstring_t (*previous)(cstring_t, cstring_t) = gi.CvarString;
    edict_t *building = alloc_test_unit(MAKEFOURCC('o','b','a','r'), 0, 0);
    edict_t *future = alloc_test_unit(MAKEFOURCC('o','b','u','r'), 128, 0);
    UnitBalance_t balance = { .upgrades = "Rosp" };
    slkTestData_t *rows = parse_slk_string(upgrades);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);

    memset(owner->tech, 0, sizeof(owner->tech));
    memset(other->tech, 0, sizeof(other->tech));
    gi.CvarString = building_spikes_classic_cvar;
    T_ASSERT(!G_SpikedBarricadesModernEnabled());
    building->s.flags |= EF_BUILDING;
    future->s.flags |= EF_BUILDING;
    building->s.player = future->s.player = owner->ps.number;
    building->data.UnitBalance = future->data.UnitBalance = &balance;
    T_EQ(G_SpikedBarricadesResearchLevel(building), 0);
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 0, 0.001f);

    G_SetPlayerTechResearched(owner, MAKEFOURCC('R','o','s','p'), 1);
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 4, 0.001f);
    T_FEQ(S_SpikedBarricadesDamageReturn(future, 40), 4, 0.001f);
    G_SetPlayerTechResearched(owner, MAKEFOURCC('R','o','s','p'), 2);
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 10, 0.001f);
    G_SetPlayerTechResearched(owner, MAKEFOURCC('R','o','s','p'), 3);
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 16, 0.001f);

    /* Ownership is resolved from current player, without stale per-unit data. */
    building->s.player = other->ps.number;
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 0, 0.001f);
    building->s.player = owner->ps.number;
    G_SetPlayerTechResearched(owner, MAKEFOURCC('R','o','s','p'), 0);
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 0, 0.001f);
    T_EQ(G_UpgradeLumberCost(MAKEFOURCC('R','o','s','p'), 2), 175);

    gi.CvarString = previous;
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

TEST(wc3_building, spiked_barricades_modern_flag_is_opt_in) {
    static const char upgrades[] =
        "ID;PWXL;N;E\nB;X4;Y2;D0\n"
        "C;X1;Y1;K\"upgradeid\"\nC;X2;K\"maxlevel\"\n"
        "C;X3;K\"lumberbase\"\nC;X4;K\"lumbermod\"\n"
        "C;X1;Y2;K\"Rosp\"\nC;X2;K3\nC;X3;K75\nC;X4;K100\nE\n";
    cstring_t (*previous)(cstring_t, cstring_t) = gi.CvarString;
    gameClient_t *owner = &game.clients[0];
    edict_t *building = alloc_test_unit(MAKEFOURCC('o','b','a','r'), 0, 0);
    UnitBalance_t balance = { .upgrades = "Rosp" };
    UnitProfile_t profile = { .researches = "Rosp" };
    slkTestData_t *rows = parse_slk_string(upgrades);
    slkTestData_t *old = G_SetSLKRows("UpgradeData", rows);
    memset(owner->tech, 0, sizeof(owner->tech));
    building->s.player = owner->ps.number;
    building->s.flags |= EF_BUILDING;
    building->data.UnitBalance = &balance;
    building->data.UnitProfile = &profile;
    gi.CvarString = building_spikes_modern_cvar;
    T_ASSERT(G_SpikedBarricadesModernEnabled());
    G_SetPlayerTechResearched(owner, MAKEFOURCC('R','o','s','p'), 1);
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 13, 0.001f);
    G_SetPlayerTechResearched(owner, MAKEFOURCC('R','o','s','p'), 2);
    T_FEQ(S_SpikedBarricadesDamageReturn(building, 40), 25, 0.001f);
    T_EQ(G_UpgradeLumberCost(MAKEFOURCC('R','o','s','p'), 2), 100);
    /* The authoring file still allows classic level 3, but a modern match
     * must not offer a third research command. */
    T_EQ(G_GetResearchCommandState(owner, building, MAKEFOURCC('R','o','s','p'),
                                   NULL, NULL, 0), BUILD_COMMAND_HIDDEN);
    G_SetPlayerTechResearched(owner, MAKEFOURCC('R','o','s','p'), 0);
    gi.CvarString = previous;
    G_SetSLKRows("UpgradeData", old);
    free_slk_rows(rows);
}

#endif
