/* Optional real retail campaign startup and MapInit coverage. */
#include "shared/test.h"
#include "games/starcraft-2/game/hud/hud_sync_frame.h"
#include <sys/stat.h>
#include <unistd.h>

TEST(sc2_map, optional_tzeratul02_region_and_doodad_id_fixture) {
    cstring_t path = getenv("SC2_RETAIL_TZERATUL02_MAP");
    if (!path || !*path) return;
    T_ASSERT(SC2_MapLoad(path));
    sc2MapRegion_t const *region = SC2_MapRegionById(83);
    sc2MapObject_t const *doodad = SC2_MapDoodadById(83);
    T_NOT_NULL(region);
    T_NOT_NULL(doodad);
    if (doodad) T_STREQ(doodad->name, "TerrainObjectZhakulLibraryLargeDoodad");
    sc2Map_t const *map = SC2_MapCurrent();
    uint32_t circles=0, rects=0, diamonds=0, negatives=0;
    for (uint32_t i=0;i<map->num_region_shapes;i++) {
        circles += map->region_shapes[i].kind == 2;
        rects += map->region_shapes[i].kind == 1;
        diamonds += map->region_shapes[i].kind == 3;
        negatives += !map->region_shapes[i].positive;
    }
    T_ASSERT(map->num_regions == 92 && circles == 310 && rects == 2 && diamonds == 0 && negatives == 0);
    SC2_InitGalaxyHost();
    T_ASSERT(sc2_galaxy_doodad_from_id && sc2_galaxy_doodad_from_id(83) == doodad);
    T_NULL(sc2_galaxy_doodad_from_id ? sc2_galaxy_doodad_from_id(99999) : NULL);
    SC2_MapShutdown();
}

TEST(sc2_sound_retail, asset_lengths_cover_real_asset_arrays) {
    T_STREQ(SC2_MapCatalogProfile(), "swarmstory");
    static cstring_t const breath_id = "UI_LowHealthWarning_BreathLoop";
    static cstring_t const heartbeat_id = "UI_LowHealthWarning_HeartBeatLoop";
    for (int asset = 0; asset < 5; asset++) {
        cstring_t path = SC2_MapResolveSound(breath_id, asset);
        T_NOT_NULL(path);
        if (path) T_ASSERT(*path != '\0');
        float length = SC2_MapSoundLength(breath_id, asset);
        T_ASSERT(length > 0.0f && length < 60.0f);
    }
    for (int asset = 0; asset < 3; asset++) {
        cstring_t path = SC2_MapResolveSound(heartbeat_id, asset);
        T_NOT_NULL(path);
        if (path) T_ASSERT(*path != '\0');
        float length = SC2_MapSoundLength(heartbeat_id, asset);
        T_ASSERT(length > 0.0f && length < 60.0f);
    }
    T_STREQ(SC2_MapResolveSound(breath_id, 5), "");
    T_STREQ(SC2_MapResolveSound(heartbeat_id, 3), "");
}

static uint32_t sc2_userdata_test_fail(jass_t *vm) {
    jass_rterror(vm, jass_checkstring(vm, 1));
    return 0;
}
static jassModule_t const sc2_userdata_test_natives[] = {
    { "TestFail", sc2_userdata_test_fail },
    { NULL, NULL },
};

static int32_t sc2_challenge_score_captured;
static uint32_t sc2_challenge_score_capture(jass_t *vm) {
    sc2_challenge_score_captured=jass_checkinteger(vm,1);
    return 0;
}
static jassModule_t const sc2_challenge_score_natives[] = {
    { "CaptureChallengeScore", sc2_challenge_score_capture },
    { NULL, NULL },
};

TEST(sc2_ui, challenge_high_score_roundtrips_through_bank) {
    char bank_dir[1024];
    snprintf(bank_dir,sizeof(bank_dir),"%s",Test_TempPath(""));
    char const *old_bank_dir=getenv("SC2_BANK_DIR");
    char saved_bank_dir[1024]="";
    if(old_bank_dir)snprintf(saved_bank_dir,sizeof(saved_bank_dir),"%s",old_bank_dir);
    setenv("SC2_BANK_DIR",bank_dir,1);
    SC2_InitGalaxyHost();galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,
        .natives=sc2_challenge_score_natives,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate();
    T_NOT_NULL(vm);
    if(vm) {
        char script[]="void probe(){UISetChallengeHighScore(PlayerGroupSingle(1),\"UiworldProbe\",9182);"
            "CaptureChallengeScore(UIGetChallengeHighScore(1,\"UiworldProbe\"));}"
            "void reload_probe(){CaptureChallengeScore(UIGetChallengeHighScore(1,\"UiworldProbe\"));}";
        T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY));
        sc2_challenge_score_captured=-1;
        jass_callbyname(vm,"probe",false);
        T_ASSERT(!jass_rterror_pending(vm));
        T_EQ(sc2_challenge_score_captured,9182);
        jass_close(vm);
    }
    galaxy_reset();SC2_InitGalaxyHost();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,
        .natives=sc2_challenge_score_natives,.galaxy_natives=galaxy_get_natives()});
    vm=jass_newstate();T_NOT_NULL(vm);
    if(vm) {
        char script[]="void reload_probe(){CaptureChallengeScore(UIGetChallengeHighScore(1,\"UiworldProbe\"));}";
        T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY));
        sc2_challenge_score_captured=-1;
        jass_callbyname(vm,"reload_probe",false);
        T_ASSERT(!jass_rterror_pending(vm));
        T_EQ(sc2_challenge_score_captured,9182);
        jass_close(vm);
    }
    galaxy_reset();
    if(old_bank_dir)setenv("SC2_BANK_DIR",saved_bank_dir,1);else unsetenv("SC2_BANK_DIR");
}

TEST(sc2_userdata, swarmstory_maps_catalog_uses_retail_fields_and_arrays) {
    char value[256];
    T_STREQ(SC2_MapCatalogProfile(), "swarmstory");
    T_ASSERT(SC2_MapUserDataFieldCount("Maps") >= 20);
    T_ASSERT(SC2_MapUserDataInstanceCount("Maps") >= 35);
    T_ASSERT(SC2_MapUserDataFieldType("Maps", "Pitch") == 5);
    T_ASSERT(SC2_MapUserDataFieldValueCount("Maps", "CompletionAchievementTerms") == 4);
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "Pitch", 0, value, sizeof(value)));
    T_STREQ(value, "zPitch_Lab01");
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "CompletionAchievementTerms", 1, value, sizeof(value)));
    T_STREQ(value, "Swarm20Normal_ZLab01");
    T_ASSERT(SC2_MapUserDataGet("Maps", "[Default]", "BestTime", 0, value, sizeof(value)));
    T_STREQ(value, "-1");
    T_ASSERT(SC2_MapUserDataFieldModifiable("Maps", "BestTime"));
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "BestTime", 0, value, sizeof(value)));
    T_STREQ(value, "-1");
    T_ASSERT(SC2_MapUserDataSet("Maps", "ZLab1", "BestTime", 0, "77"));
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "BestTime", 0, value, sizeof(value)));
    T_STREQ(value, "77");
    T_ASSERT(!SC2_MapUserDataReset("Maps", "ZLab1", "BestTime", 4));
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "BestTime", 0, value, sizeof(value)));
    T_STREQ(value, "77");
    T_ASSERT(SC2_MapUserDataReset("Maps", "ZLab1", "BestTime", 0));
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "BestTime", 0, value, sizeof(value)));
    T_STREQ(value, "-1");
    T_ASSERT(SC2_MapUserDataSet("Maps", "ZLab1", "BestTime", 3, "88"));
    T_ASSERT(SC2_MapUserDataReset("Maps", "ZLab1", "BestTime", 3));
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "BestTime", 3, value, sizeof(value)));
    T_STREQ(value, "-1");
    T_ASSERT(!SC2_MapUserDataGet("Maps", "MissingInstance", "BestTime", 0, value, sizeof(value)));
    T_ASSERT(SC2_MapUserDataInstanceExists("Maps", "[Default]"));
    T_ASSERT(SC2_MapUserDataGet("Planets", "Char", "Active", 0, value, sizeof(value)));
    T_STREQ(value, "0");

    char bank_dir[1024];
    snprintf(bank_dir, sizeof(bank_dir), "%s", Test_TempPath(""));
    char const *old_bank_dir = getenv("SC2_BANK_DIR");
    char saved_bank_dir[1024] = "";
    if (old_bank_dir) snprintf(saved_bank_dir, sizeof(saved_bank_dir), "%s", old_bank_dir);
    setenv("SC2_BANK_DIR", bank_dir, 1);
    SC2_InitGalaxyHost();
    galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.natives=sc2_userdata_test_natives,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm = jass_newstate();
    T_NOT_NULL(vm);
    if (!vm) return;
    char script[] =
        "native int UserDataInstanceCount(string inType);"
        "native string UserDataInstance(string inType, int inIndex);"
        "native int UserDataFieldCount(string inType);"
        "native int UserDataFieldType(string inType, string inField);"
        "native int UserDataFieldValueCount(string inType, string inField);"
        "native string UserDataGetGameLink(string inType, string inInstance, string inField, int inIndex);"
        "native int UserDataGetInt(string inType, string inInstance, string inField, int inIndex);"
        "native void UserDataSetInt(string inType, string inInstance, string inField, int inIndex, int inValue);"
        "native void UserDataResetValue(string inType, string inInstance, string inField, int inIndex);"
        "native bank BankLoad(string inName, int inPlayer);"
        "native void BankSave(bank inBank);"
        "native void UserDataSaveInstance(string inType, string inInstance, bank inBank, string inSection);"
        "native void UserDataLoadInstance(string inType, string inInstance, bank inBank, string inSection);"
        "native void TestFail(string message);"
        "void main() {"
        "if (UserDataInstanceCount(\"Maps\") < 35 || UserDataInstance(\"Maps\", 1) != \"[Default]\") { TestFail(\"instance selectors\"); }"
        "if (UserDataFieldCount(\"Maps\") < 20 || UserDataFieldType(\"Maps\", \"Pitch\") != 5 || UserDataFieldValueCount(\"Maps\", \"CompletionAchievementTerms\") != 4) { TestFail(\"field selectors\"); }"
        "if (UserDataGetGameLink(\"Maps\", \"ZLab1\", \"Pitch\", 1) != \"zPitch_Lab01\") { TestFail(\"retail game link\"); }"
        "if (UserDataGetInt(\"Maps\", \"ZLab1\", \"BestTime\", 1) != -1) { TestFail(\"default value\"); }"
        "bank b = BankLoad(\"userdata_probe\", 1);"
        "UserDataSetInt(\"Maps\", \"ZLab1\", \"BestTime\", 1, 77);"
        "UserDataSaveInstance(\"Maps\", \"ZLab1\", b, \"probe\");"
        "UserDataSetInt(\"Maps\", \"ZLab1\", \"BestTime\", 1, 99);"
        "UserDataLoadInstance(\"Maps\", \"ZLab1\", b, \"probe\");"
        "if (UserDataGetInt(\"Maps\", \"ZLab1\", \"BestTime\", 1) != 77) { TestFail(\"bank round trip\"); }"
        "UserDataResetValue(\"Maps\", \"ZLab1\", \"BestTime\", 1);"
        "if (UserDataGetInt(\"Maps\", \"ZLab1\", \"BestTime\", 1) != -1) { TestFail(\"reset fallback\"); }"
        "if (UserDataGetInt(\"Planets\", \"\", \"Active\", 1) != 0) { TestFail(\"empty reference default starts at zero\"); }"
        "UserDataSetInt(\"Planets\", \"\", \"Active\", 1, 1);"
        "if (UserDataGetInt(\"Planets\", \"\", \"Active\", 1) != 1) { TestFail(\"empty reference maps to authored default\"); }"
        "if (UserDataGetInt(\"Planets\", \"[Default]\", \"Active\", 1) != 0) { TestFail(\"empty reference must not mutate authored default\"); }"
        "if (UserDataGetInt(\"Planets\", \"Char\", \"Active\", 1) != 0) { TestFail(\"unwritten planet row stays zero\"); }"
        "UserDataResetValue(\"Planets\", \"\", \"Active\", 1);"
        "if (UserDataGetInt(\"Planets\", \"\", \"Active\", 1) != 0) { TestFail(\"empty reference reset to default zero\"); }"
        "if (UserDataGetInt(\"Planets\", \"[Default]\", \"Active\", 1) != 0) { TestFail(\"empty reset must not mutate authored default\"); }"
        "if (UserDataGetInt(\"Planets\", \"Char\", \"Active\", 1) != 0) { TestFail(\"planet row stays zero after default reset\"); }"
        "BankSave(b);"
        "}";
    T_ASSERT(jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY));
    jass_callbyname(vm, "main", false);
    T_ASSERT(!jass_rterror_pending(vm));
    T_ASSERT(SC2_MapUserDataGet("Maps", "ZLab1", "BestTime", 0, value, sizeof(value)));
    T_STREQ(value, "-1");
    jass_close(vm);
    galaxy_reset();
    if (old_bank_dir) setenv("SC2_BANK_DIR", saved_bank_dir, 1); else unsetenv("SC2_BANK_DIR");
}

TEST(sc2_nova_userdata, campaign_map_template_reads_schema_default) {
    char value[64];
    T_ASSERT(!SC2_MapUserDataGet("Maps", "CampaignMap", "Internal", 0, value, sizeof(value)));
    (void)SC2_MapCatalogEntryCount(74);
    T_ASSERT(!SC2_MapUserDataGet("Maps", "CampaignMap", "Internal", 0, value, sizeof(value)));
    SC2_InitGalaxyHost();
    galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.natives=sc2_userdata_test_natives,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm = jass_newstate();
    T_NOT_NULL(vm);
    if (!vm) return;
    char script[] =
        "native string CatalogFieldValueGet(int catalog, string entry, string field, int player);"
        "native string UserDataInstanceFromReference(string reference);"
        "native int UserDataGetInt(string type, string instance, string field, int index);"
        "native string UserDataGetUpgrade(string type, string instance, string field, int index);"
        "native string UserDataGetGameLink(string type, string instance, string field, int index);"
        "native string UserDataGetString(string type, string instance, string field, int index);"
        "native void TestFail(string message);"
        "void main() { string ref = CatalogFieldValueGet(53, \"CampaignMap\", \"UserReference\", 16);"
        "if (ref != \"Maps;CampaignMap\") { TestFail(\"template reference expansion\"); }"
        "string instance = UserDataInstanceFromReference(ref);"
        "if (UserDataGetInt(\"Maps\", instance, \"Internal\", 1) != 0) { TestFail(\"catalog template reads authored default\"); }"
        "if (UserDataGetUpgrade(\"CampaignPerk\", \"[Default]\", \"Upgrade\", 1) != null) { TestFail(\"empty upgrade is null\"); }"
        "if (UserDataGetGameLink(\"CampaignPerk\", \"[Default]\", \"RequiredMission\", 1) != null) { TestFail(\"empty game link is null\"); }"
        "if (UserDataGetString(\"Scenes\", \"[Default]\", \"Notes\", 1) != \"\" || UserDataGetString(\"Scenes\", \"[Default]\", \"Notes\", 1) == null) { TestFail(\"empty string stays a string\"); } }";
    T_ASSERT(jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY));
    jass_callbyname(vm, "main", false);
    T_ASSERT(!jass_rterror_pending(vm));
    T_STREQ(SC2_MapCatalogProfile(), "novastory");
    T_ASSERT(SC2_MapCatalogEntryDefault(53, "CampaignMap"));
    T_ASSERT(SC2_MapUserDataInstanceExists("Maps", "[Default]"));
    T_ASSERT(!SC2_MapUserDataInstanceExists("Maps", "CampaignMap"));
    T_ASSERT(SC2_MapUserDataGet("Maps", "CampaignMap", "Internal", 0, value, sizeof(value)));
    T_STREQ(value, "0");
    T_ASSERT(!SC2_MapUserDataGet("Maps", "MissingInstance", "Internal", 0, value, sizeof(value)));
    T_ASSERT(!SC2_MapUserDataGet("Maps", "CampaignMap", "UnknownField", 0, value, sizeof(value)));
    T_ASSERT(!SC2_MapUserDataGet("Maps", "CampaignMap", "Internal", 1, value, sizeof(value)));
    jass_close(vm);
    galaxy_reset();
}

typedef struct {
    pfWriteType_t type;
    int32_t integer;
    float real;
    vec3_t position;
    char string[128];
} sc2TextTagWireWrite_t;
static sc2TextTagWireWrite_t sc2_texttag_wire_writes[64];
static uint32_t sc2_texttag_wire_write_count, sc2_texttag_wire_multicast_count;
static int32_t sc2_texttag_wire_font(cstring_t name, uint32_t size) {
    return name && size ? 3 : 0;
}
static void sc2_texttag_wire_write(pfWriteType_t type, void const *value) {
    if (!value || sc2_texttag_wire_write_count >=
        sizeof(sc2_texttag_wire_writes) / sizeof(sc2_texttag_wire_writes[0])) return;
    sc2TextTagWireWrite_t *write = &sc2_texttag_wire_writes[sc2_texttag_wire_write_count++];
    *write = (sc2TextTagWireWrite_t){ .type = type };
    switch (type) {
        case PF_BYTE: case PF_SHORT: case PF_LONG: memcpy(&write->integer, value, sizeof(write->integer)); break;
        case PF_FLOAT: memcpy(&write->real, value, sizeof(write->real)); break;
        case PF_POSITION: memcpy(&write->position, value, sizeof(write->position)); break;
        case PF_STRING: strlcpy(write->string, value, sizeof(write->string)); break;
        default: break;
    }
}
static void sc2_texttag_wire_multicast(vec3_t const *origin, multicast_t to) {
    (void)origin; (void)to; sc2_texttag_wire_multicast_count++;
}

TEST(sc2_campaign, text_tag_style_writer_preserves_base_payload_color_and_generation) {
    struct game_import saved = gi;
    gameTestMedia_t saved_media = game_test_media;
    gi.Write = sc2_texttag_wire_write;
    gi.multicast = sc2_texttag_wire_multicast;
    game_test_media.FontIndex = sc2_texttag_wire_font;
    sc2_texttag_wire_write_count = sc2_texttag_wire_multicast_count = 0;
    vec3_t origin = { 1.0f, 2.0f, 3.0f };
    uint32_t const generation = UINT32_C(0x12345678);
    T_ASSERT(SC2_HUD_EmitTextTag(7, generation, false, UINT32_C(0xa1b2c3d4), origin,
        42, 4.5f, "wire", UINT32_C(0x11223344), 16, 9000, 3000, 5.0f, -6.0f, true));
    T_EQ(sc2_texttag_wire_write_count, 17u);
    T_EQ(sc2_texttag_wire_multicast_count, 1u);
    T_EQ(sc2_texttag_wire_writes[0].integer, svc_temp_entity);
    T_EQ(sc2_texttag_wire_writes[1].integer, TE_TEXT_TAG);
    T_EQ(sc2_texttag_wire_writes[2].integer, 7);
    T_EQ((uint32_t)sc2_texttag_wire_writes[3].integer, generation);
    T_EQ((uint32_t)sc2_texttag_wire_writes[5].integer, UINT32_C(0xa1b2c3d4));
    T_STREQ(sc2_texttag_wire_writes[9].string, "wire");
    T_EQ((uint32_t)sc2_texttag_wire_writes[10].integer, UINT32_C(0x44332211));

    sc2TextTagStyleData_t style = {0};
    style.flags = TE_TEXT_TAG_STYLE_ACTIVE | TE_TEXT_TAG_STYLE_SHADOW | TE_TEXT_TAG_STYLE_BACKGROUND;
    style.align_h = 2; style.align_v = 1; style.text_align_h = 1; style.text_align_v = 2;
    style.max_width = 640.5f; style.max_height = 200.25f;
    style.background_color = UINT32_C(0x10203040); style.edge_color = UINT32_C(0xa0b0c0d0);
    style.background_border_x = 7.0f; style.background_border_y = 8.0f;
    style.background_offset_x = -3.0f; style.background_offset_y = 4.0f;
    style.gravity = 98.5f; style.background_transparency = 12.0f; style.edge_transparency = 34.0f;
    style.edge_x[0] = 11; style.edge_y[0] = -12;
    T_ASSERT(SC2_HUD_EmitTextTagStyle(7, generation, &style));
    T_EQ(sc2_texttag_wire_write_count, 50u);
    T_EQ(sc2_texttag_wire_multicast_count, 2u);
    T_EQ(sc2_texttag_wire_writes[17].integer, svc_temp_entity);
    T_EQ(sc2_texttag_wire_writes[18].integer, TE_TEXT_TAG_STYLE);
    T_EQ(sc2_texttag_wire_writes[19].integer, 7);
    T_EQ((uint32_t)sc2_texttag_wire_writes[20].integer, generation);
    T_EQ((uint32_t)sc2_texttag_wire_writes[28].integer, UINT32_C(0x40302010));
    T_EQ((uint32_t)sc2_texttag_wire_writes[29].integer, UINT32_C(0xd0c0b0a0));
    T_EQ(sc2_texttag_wire_writes[39].integer, 11);
    T_EQ(sc2_texttag_wire_writes[40].integer, -12);

    sc2_texttag_wire_write_count = 0;
    T_ASSERT(SC2_HUD_EmitTextTag(7, generation + 1, true, 0, origin, -1, 0, NULL,
        0, 0, 0, 0, 0, 0, false));
    T_EQ(sc2_texttag_wire_write_count, 5u);
    T_EQ((uint32_t)sc2_texttag_wire_writes[3].integer, generation + 1);
    T_EQ(sc2_texttag_wire_writes[4].integer, 0);
    T_EQ(sc2_texttag_wire_multicast_count, 3u);
    gi = saved; game_test_media = saved_media;
}

static uiFrame_t sc2_campaign_frames[512];
static uiListBox_t sc2_campaign_listboxes[512];
static char sc2_campaign_list_text[512][2049];
static uint32_t sc2_campaign_frame_count;
static uint32_t sc2_campaign_clock(void) { return sc2_test_time; }
static void sc2_campaign_capture_write(pfWriteType_t type, void const *value) {
    if (type != PF_UIFRAME || sc2_campaign_frame_count >= 512) return;
    uint32_t index = sc2_campaign_frame_count++;
    sc2_campaign_frames[index] = *(uiFrame_t const *)value;
    if (sc2_campaign_frames[index].flags.type == FT_LISTBOX) {
        uiFrame_t *frame = &sc2_campaign_frames[index];
        if (frame->buffer.data && frame->buffer.size >= sizeof(uiListBox_t)) {
            sc2_campaign_listboxes[index] = *(uiListBox_t const *)frame->buffer.data;
            frame->buffer.data = (handle_t)&sc2_campaign_listboxes[index];
        }
        if (frame->text) {
            strlcpy(sc2_campaign_list_text[index], frame->text, sizeof(sc2_campaign_list_text[index]));
            frame->text = sc2_campaign_list_text[index];
        }
    }
}

TEST(sc2_campaign, dynamic_dialog_serializes_player_state_and_destruction) {
    uint32_t count = 0;
    sc2BaseFrame_t *frames = SC2_HUD_EnsureLayout(&count);
    T_NOT_NULL(frames);
    if (!frames || !count) return;

    SC2_HUD_DialogControlsReset();
    T_ASSERT(SC2_HUD_DialogControlSetText(0, 1, ""));
    T_ASSERT(SC2_HUD_DialogControlSetVisible(0, 1, false));
    int32_t dialog = SC2_HUD_DialogCreate(220, 80, 4, 17, 9, false);
    T_ASSERT(dialog > 0);
    if (!dialog) return;
    int32_t control = SC2_HUD_DialogControlCreate(dialog, 1);
    T_ASSERT(control > 0);
    int32_t panel = SC2_HUD_DialogControlCreate(dialog, 12);
    int32_t nested = SC2_HUD_DialogControlCreateInPanel(panel, 1);
    int32_t nested_type = 0, nested_dialog = 0;
    T_ASSERT(panel > 0); T_ASSERT(nested > 0);
    T_EQ(SC2_HUD_DialogControlCreateInPanel(control, 1), 0);
    int32_t after_rejection = SC2_HUD_DialogControlCreateInPanel(panel, 1);
    T_EQ(after_rejection, nested + 1);
    T_ASSERT(SC2_HUD_DialogControlGetType(nested, &nested_type)); T_EQ(nested_type, 1);
    T_ASSERT(SC2_HUD_DialogControlGetDialog(nested, &nested_dialog)); T_EQ(nested_dialog, dialog);
    T_ASSERT(SC2_HUD_DialogControlSetSize(panel, 1, 319, 43));
    T_ASSERT(SC2_HUD_DialogControlSetSize(nested, 1, 317, 41));
    int32_t template_root = SC2_HUD_DialogControlCreateFromTemplate(dialog, 12,
        "StandardTemplates/StandardLargePanelTemplate");
    T_EQ(SC2_HUD_DialogControlCreateFromTemplate(dialog, 12,
        "WrongFamily/StandardLargePanelTemplate"), 0);
    int32_t template_panel = SC2_HUD_DialogControlCreateInPanelFromTemplate(panel, 12,
        "StandardTemplates/StandardLargePanelTemplate");
    int32_t template_child = 0;
    T_ASSERT(template_root > 0); T_ASSERT(template_panel > 0);
    T_ASSERT(SC2_HUD_DialogControlHookupInPanel(template_panel, 2, "BlackMaskImage", &template_child));
    T_ASSERT(SC2_HUD_DialogControlGetDialog(template_child, &nested_dialog)); T_EQ(nested_dialog, dialog);
    if (!control) {
        SC2_HUD_DialogControlsReset();
        return;
    }
    int32_t peer = SC2_HUD_DialogCreate(100, 40, 4, 0, 0, false);
    T_ASSERT(peer > 0);
    T_ASSERT(SC2_HUD_DialogSetTitle(peer, "Relative target"));
    T_ASSERT(SC2_HUD_DialogSetPositionRelative(dialog, 0, peer, 8, 7, 9));
    int32_t offset = 0;
    T_ASSERT(SC2_HUD_DialogGetOffset(dialog, false, &offset)); T_EQ(offset, 7);
    T_ASSERT(SC2_HUD_DialogGetOffset(dialog, true, &offset)); T_EQ(offset, 9);
    T_ASSERT(SC2_HUD_DialogControlSetPositionRelative(control, 1, 0, peer, 8, 3, 5));
    T_ASSERT(!SC2_HUD_DialogSetPositionRelative(peer, 0, control, 8, 0, 0));
    T_ASSERT(!SC2_HUD_DialogControlSetPositionRelative(control, 1, 0, control, 8, 0, 0));
    T_ASSERT(SC2_HUD_DialogSetTitle(dialog, "Layout probe"));
    T_ASSERT(SC2_HUD_DialogSetVisible(dialog, 1, true));
    bool dialog_visible = false;
    int32_t dialog_width = 0, dialog_height = 0, child_dialog = 0;
    T_ASSERT(SC2_HUD_DialogIsVisible(dialog, 1, &dialog_visible) && dialog_visible);
    T_ASSERT(SC2_HUD_DialogSetSize(dialog, 240, 90));
    T_ASSERT(SC2_HUD_DialogGetSize(dialog, &dialog_width, &dialog_height));
    T_EQ(dialog_width, 240); T_EQ(dialog_height, 90);
    T_ASSERT(SC2_HUD_DialogControlGetDialog(control, &child_dialog)); T_EQ(child_dialog, dialog);
    T_ASSERT(SC2_HUD_DialogControlSetSize(control, 1, 150, 28));
    T_ASSERT(SC2_HUD_DialogControlSetValue(control, 1, 0.75f));
    T_ASSERT(SC2_HUD_DialogControlSetPosition(control, 1, 8, 12, 15));
    T_ASSERT(SC2_HUD_DialogControlSetPositionRelative(control, 1, 8, peer, 8, 12, 15));
    struct game_import saved = gi;
    uint32_t saved_time = sc2_test_time;
    gi.GetTime = sc2_campaign_clock;
    sc2_test_time = 1000;
    T_ASSERT(SC2_HUD_DialogControlFadeTransparency(control, 1, 2.0f, 100.0f));
    T_ASSERT(SC2_HUD_DialogControlFadeTransparency(control, 2, 2.0f, 0.0f));
    T_ASSERT(SC2_HUD_DialogFadeActive(1));
    T_ASSERT(SC2_HUD_DialogFadeActive(2));
    sc2_test_time = 2000;
    T_ASSERT(SC2_HUD_DialogControlSetEnabled(control, 1, false));
    bool control_enabled = true;
    T_ASSERT(SC2_HUD_DialogControlIsEnabled(control, 1, &control_enabled));
    T_ASSERT(!control_enabled);
    T_ASSERT(SC2_HUD_DialogControlGetSize(control, 1, &dialog_width, &dialog_height));
    T_EQ(dialog_width, 150); T_EQ(dialog_height, 28);
    T_ASSERT(SC2_HUD_DialogControlIsVisible(control, 1, &dialog_visible) && dialog_visible);
    T_ASSERT(SC2_HUD_DialogControlSetText(control, 1, "Player one"));
    T_ASSERT(SC2_HUD_DialogSetVisible(dialog, 2, true));
    T_ASSERT(SC2_HUD_DialogControlSetSize(control, 2, 170, 32));
    T_ASSERT(SC2_HUD_DialogControlSetText(control, 2, "Player two"));

    edict_t client = { .client = &sc2_clients[0] };
    gi.Write = sc2_campaign_capture_write;
    sc2BaseFrame_t *root = SC2_LayoutFindFrameByType(SC2_FRAMETYPE_GAME_UI);
    T_NOT_NULL(root);
    if (root) SC2_HUD_ReserveAncestors(frames, root);
    SC2_HUD_SetActivePlayer(1);
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_ReserveDialogControls(frames, count);
    SC2_HUD_WriteDialogControls(&client, frames, count);
    SC2_HUD_WriteEnd(NULL);
    T_ASSERT(sc2_campaign_frame_count >= 2);
    bool player_one_text = false, player_one_size = false, player_one_value = false;
    bool player_one_fade = false, player_one_position = false;
    bool dialog_relative_position = false;
    uint32_t panel_wire_number = 0;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++)
        if (sc2_campaign_frames[i].flags.type == FT_FRAME && sc2_campaign_frames[i].size.width == 319 &&
            sc2_campaign_frames[i].size.height == 43) panel_wire_number = sc2_campaign_frames[i].number;
    bool nested_frame_serialized = false;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++)
        if (sc2_campaign_frames[i].flags.type == FT_TEXT && sc2_campaign_frames[i].size.width == 317 &&
            sc2_campaign_frames[i].size.height == 41 && sc2_campaign_frames[i].parent == panel_wire_number)
            nested_frame_serialized = true;
    T_ASSERT(nested_frame_serialized);
    uint32_t child_wire_number = 0, peer_wire_number = 0;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++)
        if (sc2_campaign_frames[i].text && !strcmp(sc2_campaign_frames[i].text, "Relative target"))
            peer_wire_number = sc2_campaign_frames[i].number;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++) {
        if (sc2_campaign_frames[i].text && !strcmp(sc2_campaign_frames[i].text, "Layout probe"))
            dialog_relative_position = sc2_campaign_frames[i].points.x[0].relativeTo == peer_wire_number &&
                sc2_campaign_frames[i].points.x[0].targetPos == 2;
        if (sc2_campaign_frames[i].text && !strcmp(sc2_campaign_frames[i].text, "Player one")) {
            player_one_text = true;
            child_wire_number = sc2_campaign_frames[i].number;
            player_one_size = sc2_campaign_frames[i].size.width == 150 &&
                              sc2_campaign_frames[i].size.height == 28;
            player_one_value = sc2_campaign_frames[i].value == 0.75f;
            player_one_fade = sc2_campaign_frames[i].color.a == 127 || sc2_campaign_frames[i].color.a == 128;
            player_one_position = sc2_campaign_frames[i].points.x[2].used &&
                sc2_campaign_frames[i].points.x[2].relativeTo == peer_wire_number &&
                sc2_campaign_frames[i].points.x[2].offset == (int16_t)(12 * UI_FRAMEPOINT_SCALE) &&
                sc2_campaign_frames[i].points.y[2].used &&
                sc2_campaign_frames[i].points.y[2].relativeTo == peer_wire_number &&
                sc2_campaign_frames[i].points.y[2].offset == (int16_t)(-15 * UI_FRAMEPOINT_SCALE);
        }
    }
    T_ASSERT(player_one_text);
    bool title_seen = false;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++)
        if (sc2_campaign_frames[i].text && !strcmp(sc2_campaign_frames[i].text, "Layout probe")) title_seen = true;
    T_ASSERT(title_seen);
    T_ASSERT(player_one_size);
    T_ASSERT(player_one_value);
    T_ASSERT(player_one_fade);
    T_ASSERT(player_one_position);
    T_ASSERT(dialog_relative_position);

    SC2_HUD_SetActivePlayer(2);
    sc2_test_time = 2000;
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_ReserveDialogControls(frames, count);
    SC2_HUD_WriteDialogControls(&client, frames, count);
    SC2_HUD_WriteEnd(NULL);
    bool player_two_text = false, player_two_size = false, player_two_fade = false;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++) {
        if (sc2_campaign_frames[i].text && !strcmp(sc2_campaign_frames[i].text, "Player two")) {
            player_two_text = true;
            player_two_size = sc2_campaign_frames[i].size.width == 170 &&
                              sc2_campaign_frames[i].size.height == 32;
            player_two_fade = sc2_campaign_frames[i].color.a == 255;
        }
    }
    T_ASSERT(player_two_text);
    T_ASSERT(player_two_size);
    T_ASSERT(player_two_fade);

    sc2_test_time = 3000;
    for (uint32_t player = 1; player <= 2; player++) {
        SC2_HUD_SetActivePlayer(player);
        sc2_campaign_frame_count = 0;
        SC2_HUD_WriteStart(LAYER_BACKGROUND);
        SC2_HUD_ReserveDialogControls(frames, count);
        SC2_HUD_WriteDialogControls(&client, frames, count);
        SC2_HUD_WriteEnd(NULL);
        T_ASSERT(!SC2_HUD_DialogFadeActive(player));
    }

    T_ASSERT(SC2_HUD_DialogDestroy(peer));
    T_ASSERT(!SC2_HUD_DialogSetPositionRelative(dialog, 0, peer, 8, 0, 0));
    T_ASSERT(SC2_HUD_DialogGetOffset(dialog, false, &offset)); T_EQ(offset, 7);
    T_ASSERT(SC2_HUD_DialogControlDestroy(panel));
    T_ASSERT(!SC2_HUD_DialogControlGetType(nested, &nested_type));
    T_ASSERT(!SC2_HUD_DialogControlGetType(after_rejection, &nested_type));
    T_ASSERT(!SC2_HUD_DialogControlGetType(template_panel, &nested_type));
    T_ASSERT(!SC2_HUD_DialogControlGetType(template_child, &nested_type));
    T_ASSERT(SC2_HUD_DialogDestroy(dialog));
    T_ASSERT(SC2_HUD_DialogDestroyAll());
    SC2_HUD_SetActivePlayer(1);
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_ReserveDialogControls(frames, count);
    SC2_HUD_WriteDialogControls(&client, frames, count);
    SC2_HUD_WriteEnd(NULL);
    bool hidden_child = false;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++)
        if (sc2_campaign_frames[i].number == child_wire_number &&
            sc2_campaign_frames[i].flags.type == FT_FRAME &&
            sc2_campaign_frames[i].color.a == 0) hidden_child = true;
    T_ASSERT(hidden_child);
    SC2_HUD_SetActivePlayer(UINT32_MAX);
    gi = saved;
    sc2_test_time = saved_time;
    SC2_HUD_DialogControlsReset();
}
TEST(sc2_campaign, map_startloc_points_are_retained_as_points) {
    sc2Map_t const *map=SC2_MapCurrent(); bool found=false;
    T_NOT_NULL(map); if(!map) return;
    for(uint32_t i=0;i<map->num_objects;i++) {
        sc2MapObject_t const *object=&map->objects[i];
        if(object->type==SC2_OBJECT_POINT && !strcasecmp(object->type_name,"StartLoc")) { found=true; break; }
    }
    T_ASSERT(found);
}
TEST(sc2_campaign_bank, delete_uses_retail_save_index_metadata) {
    cstring_t first=SC2_MapCampaignEntryForSaveIndex(0);
    cstring_t last=SC2_MapCampaignEntryForSaveIndex(5);
    T_NOT_NULL(first); T_NOT_NULL(last);
    if(!first || !last) return;
    T_STREQ(first,"WingsOfLiberty"); T_STREQ(last,"NovaDLC1");
    uint32_t count=SC2_MapCatalogFieldValueCount(19,last,"CampaignData.CampaignBanks",1);
    T_EQ(count,5);
    if(count!=5) return;
    char bank_dir[1024]; snprintf(bank_dir,sizeof(bank_dir),"%s",Test_TempPath("campaign-bank-delete"));
    mkdir(bank_dir,0700);
    char const *old_dir=getenv("SC2_BANK_DIR"); char saved_dir[1024]="";
    if(old_dir) snprintf(saved_dir,sizeof(saved_dir),"%s",old_dir);
    setenv("SC2_BANK_DIR",bank_dir,1);
    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate(); T_NOT_NULL(vm);
    if(vm) {
        char script[]="native void BankDeleteCampaignBanks(int p,int i); void remove_nova(){BankDeleteCampaignBanks(1,5);} void bad_index(){BankDeleteCampaignBanks(1,6);}";
        T_ASSERT(jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY));
        char paths[8][1024]; memset(paths,0,sizeof(paths));
        for(uint32_t i=0;i<count;i++) {
            char query[96]; snprintf(query,sizeof(query),"CampaignData.CampaignBanks[%u]",i);
            cstring_t name=SC2_MapCatalogFieldValue(19,last,query,1);
            T_NOT_NULL(name); if(!name) continue;
            snprintf(paths[i],sizeof(paths[i]),"%s/galaxy-bank-p1-%s.bank",bank_dir,name);
            FILE *f=fopen(paths[i],"wb"); T_NOT_NULL(f); if(f)fclose(f);
        }
        char preserve[1024],other_player[1024],first_bank[1024];
        cstring_t first_entry=SC2_MapCampaignEntryForSaveIndex(0);
        cstring_t first_name=SC2_MapCatalogFieldValue(19,first_entry,"CampaignData.CampaignBanks[0]",1);
        cstring_t nova_name=SC2_MapCatalogFieldValue(19,last,"CampaignData.CampaignBanks[0]",1);
        T_NOT_NULL(first_name); T_NOT_NULL(nova_name);
        if(!first_name || !nova_name) { jass_close(vm); galaxy_reset(); if(old_dir)setenv("SC2_BANK_DIR",saved_dir,1);else unsetenv("SC2_BANK_DIR"); return; }
        snprintf(preserve,sizeof(preserve),"%s/galaxy-bank-p1-unrelated.bank",bank_dir);
        snprintf(other_player,sizeof(other_player),"%s/galaxy-bank-p2-%s.bank",bank_dir,nova_name);
        snprintf(first_bank,sizeof(first_bank),"%s/galaxy-bank-p1-%s.bank",bank_dir,first_name);
        FILE *f=fopen(preserve,"wb");T_NOT_NULL(f);if(f)fclose(f);
        f=fopen(other_player,"wb");T_NOT_NULL(f);if(f)fclose(f);
        f=fopen(first_bank,"wb");T_NOT_NULL(f);if(f)fclose(f);
        jass_callbyname(vm,"remove_nova",false); T_ASSERT(!jass_rterror_pending(vm));
        for(uint32_t i=0;i<count;i++) if(paths[i][0]) T_ASSERT(access(paths[i],F_OK)!=0);
        T_ASSERT(access(preserve,F_OK)==0); T_ASSERT(access(other_player,F_OK)==0); T_ASSERT(access(first_bank,F_OK)==0);
        jass_callbyname(vm,"bad_index",false); T_ASSERT(jass_rterror_pending(vm)); jass_rterror_clear(vm);
        jass_close(vm);
        for(uint32_t i=0;i<count;i++) if(paths[i][0]) remove(paths[i]);
        remove(preserve);remove(other_player);remove(first_bank);
    }
    galaxy_reset();
    if(old_dir)setenv("SC2_BANK_DIR",saved_dir,1);else unsetenv("SC2_BANK_DIR");
}

TEST(sc2_campaign, retail_mapinit_executes_registered_trigger) {
    T_ASSERT(sc2_level.vm != NULL);
    if (!sc2_level.vm) return;
    T_ASSERT(jass_hasfunction(sc2_level.vm, "InitMap"));
    T_ASSERT(jass_hasfunction(sc2_level.vm, "InitLibs"));
    T_ASSERT(jass_hasfunction(sc2_level.vm, "libCamp_InitLib"));
    uint32_t missing_before = jass_missingcount(sc2_level.vm);
    T_ASSERT(jass_hasfunction(sc2_level.vm, "gt_Initialization_Func"));
    galaxy_fire_mapinit(sc2_level.vm);
    T_EQ(jass_missingcount(sc2_level.vm), missing_before);
    /* Retail initialization can run DebugBuyTechAverage before the campaign dialog
     * has ever been created. c_invalidDialogControlId is explicitly zero. */
    T_ASSERT(SC2_HUD_DialogControlLastCreated() > 0);
    if (jass_rterror_pending(sc2_level.vm)) {
        cstring_t message = jass_rterror_message(sc2_level.vm);
        fprintf(stderr, "sc2_campaign: MapInit callback reached blocker: %s\n", message);
        T_ASSERT(false);
        jass_rterror_clear(sc2_level.vm);
    }
}

TEST(sc2_campaign, conversation_catalog_and_optional_native_fields) {
    jass_t *vm = sc2_level.vm;
    T_NOT_NULL(vm);
    if (!vm) return;
    char const *index = SC2_MapConversationStateIndex("LabResearchCompleted", 2);
    T_NOT_NULL(index);
    if (!index) return;
    T_STREQ(index, "LabResearchCompleted|ResearchZ1_2");
    T_STREQ(SC2_MapConversationField(index, "MoviePath"), "Assets\\Textures\\research_fortifiedbunkercarapace.ogv");
    T_STREQ(SC2_MapConversationField(index, "Upgrade:Upgrade 1"), "FortifiedBunkerCarapace");
    T_STREQ(SC2_MapConversationField(index, "AbilCmd:Ability Command 1"), "UpgradeToFortifiedBunker");
    T_STREQ(SC2_MapConversationField(index, "AbilCmd:Ability Command 1:Cmd"), "1");
    T_ASSERT(SC2_MapConversationField(index, "Upgrade:Upgrade 2") == NULL);
    char const *first_research = SC2_MapConversationStateIndex("LabResearchUnlocked", 1);
    T_NOT_NULL(first_research);
    if (!first_research) return;
    T_STREQ(first_research, "LabResearchUnlocked|ResearchZ1_1");
    T_STREQ(SC2_MapConversationField(first_research, "MoviePath"), "Assets\\Textures\\research_shrikeautoturret.ogv");
    T_STREQ(SC2_MapConversationField("Hotspots|MarSaraTychus", "ImageEdge"), "Left");
    T_STREQ(SC2_MapConversationField("Hotspots|MarSaraTychus", "ImageAttach"), "Ref_StatusBar");
    cstring_t empty_ability = SC2_MapConversationField("Tech|Tech_Ghost_1", "AbilCmd:AC1");
    T_NOT_NULL(empty_ability);
    if (empty_ability) T_STREQ(empty_ability, "");
    char script[] =
        "native abilcmd ConversationDataStateAbilCmd(string stateIndex, string inInfoName);"
        "native string AbilityCommandGetAbility(abilcmd inCommand);"
        "native int AbilityCommandGetCommand(abilcmd inCommand);"
        "native string ConversationDataStateUpgrade(string stateIndex, string inInfoName);"
        "native string ConversationDataStateModel(string stateIndex, string inInfoName);"
        "native int ConversationDataStateImageEdge(string stateIndex);"
        "native string ConversationDataStateAttachPoint(string stateIndex);"
        "native void ConversationDataStateSetValue(string stateIndex, int value);"
        "native int ConversationDataStateGetValue(string stateIndex);"
        "native bank BankLoad(string inName, int inPlayer);"
        "native void ConversationDataSaveStateValue(string stateIndex, bank inBank, string inSection);"
        "native void ConversationDataLoadStateValue(string stateIndex, bank inBank, string inSection);"
        "native unit UnitGroupUnit(unitgroup inGroup, int inIndex);"
        "native unitgroup UnitCreate(int inCount, string inType, int inVariation, int inPlayer, point inPoint, fixed inFacing);"
        "native void UnitSetCustomValue(unit inUnit, int inIndex, fixed inValue);"
        "void sc2_conversation_probe(){int result=0;"
        "abilcmd c=ConversationDataStateAbilCmd(\"LabResearchCompleted|ResearchZ1_2\",\"Ability Command 1\");"
        "if(c!=null && AbilityCommandGetAbility(c)==\"UpgradeToFortifiedBunker\" && AbilityCommandGetCommand(c)==1){result+=1;}"
        "if(ConversationDataStateAbilCmd(\"LabResearchCompleted|ResearchZ1_1\",\"Ability Command 1\")==null){result+=2;}"
        "if(ConversationDataStateUpgrade(\"LabResearchCompleted|ResearchZ1_2\",\"Upgrade 1\")==\"FortifiedBunkerCarapace\"){result+=4;}"
        "if(ConversationDataStateUpgrade(\"LabResearchCompleted|ResearchZ1_2\",\"Upgrade 2\")==null){result+=8;}"
        "if(ConversationDataStateModel(\"LabResearchCompleted|ResearchZ1_2\",\"missing\")==null){result+=16;}"
        "if(ConversationDataStateImageEdge(\"Hotspots|MarSaraTychus\")==1 && ConversationDataStateAttachPoint(\"Hotspots|MarSaraTychus\")==\"Ref_StatusBar\"){result+=64;}"
        "if(ConversationDataStateAbilCmd(\"Tech|Tech_Ghost_1\",\"AC1\")==null){result+=128;}"
        "bank b=BankLoad(\"conversation_single_value_probe\",1);"
        "ConversationDataStateSetValue(\"LabResearchCompleted|ResearchZ1_2\",77);"
        "ConversationDataSaveStateValue(\"LabResearchCompleted|ResearchZ1_2\",b,\"probe\");"
        "ConversationDataStateSetValue(\"LabResearchCompleted|ResearchZ1_2\",99);"
        "ConversationDataLoadStateValue(\"LabResearchCompleted|ResearchZ1_2\",b,\"probe\");"
        "if(ConversationDataStateGetValue(\"LabResearchCompleted|ResearchZ1_2\")==77){result+=32;}"
        "unit u=UnitGroupUnit(UnitCreate(1,\"Marine\",0,1,Point(8.0,6.0),0.0),1);"
        "if(u!=null){UnitSetCustomValue(u,63,result);}}";
    bool loaded = jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY);
    T_ASSERT(loaded);
    if (!loaded || jass_rterror_pending(vm)) return;
    uint32_t first_edict = globals.num_edicts;
    jass_callbyname(vm, "sc2_conversation_probe", false);
    T_ASSERT(!jass_rterror_pending(vm));
    bool found_probe = false;
    for (uint32_t i = first_edict; i < globals.num_edicts; i++) {
        edict_t *ent = &sc2_edicts[i];
        if (ent->inuse && ent->unit.initialized && !strcasecmp(ent->unit.type, "Marine")) {
            found_probe = true;
            T_FEQ(ent->unit.custom[63], 255.0f, 0.001f);
            SC2_UnitRemove(ent);
            break;
        }
    }
    T_ASSERT(found_probe);
}

TEST(sc2_campaign, retail_terrain_natives_match_loaded_map) {
    jass_t *vm = sc2_level.vm;
    sc2Map_t *map = SC2_MapCurrent();
    T_ASSERT(vm != NULL);
    T_NOT_NULL(map);
    if (map) T_NOT_NULL(map->t3SyncCliffLevel);
    if (!vm || !map || !map->t3SyncCliffLevel) return;

    float x = 0.0f, y = 0.0f, air = 0.0f, ground = 0.0f;
    int32_t cliff = 0;
    bool found = false;
    for (uint32_t iy = 0; iy < map->t3SyncCliffLevel->height && !found; ++iy) {
        for (uint32_t ix = 0; ix < map->t3SyncCliffLevel->width; ++ix) {
            float sx = map->origin.x + (float)ix * map->cell_size;
            float sy = map->origin.y + (float)iy * map->cell_size;
            if (SC2_MapCliffLevelAtPoint(sx, sy, &cliff)) {
                x = sx; y = sy;
                air = SC2_MapAirHeightAtPoint(x, y);
                ground = SC2_MapHeightAtPoint(x, y);
                found = true;
                break;
            }
        }
    }
    T_ASSERT(found);
    if (!found) return;

    char script[768];
    snprintf(script, sizeof(script),
        "void sc2_retail_terrain_probe(){point p=Point(%.9g,%.9g);"
        "if(WorldHeight(c_heightMapAir,p)!=%.9g || WorldHeight(c_heightMapGround,p)!=%.9g ||"
        "CliffLevel(p)!=%d || PointPathingCliffLevel(p)!=%.1f){StringToFixed(\"terrain mismatch\");}}",
        x, y, air, ground, cliff, (float)cliff);
    T_ASSERT(jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY));
    T_ASSERT(jass_hasfunction(vm, "sc2_retail_terrain_probe"));
    if (jass_rterror_pending(vm)) jass_rterror_clear(vm);
    jass_callbyname(vm, "sc2_retail_terrain_probe", false);
    if (jass_rterror_pending(vm)) {
        fprintf(stderr, "sc2_campaign: retail terrain probe failed: %s\n", jass_rterror_message(vm));
        T_ASSERT(false);
        jass_rterror_clear(vm);
    }

    char glide[256];
    snprintf(glide, sizeof(glide),
        "void sc2_retail_glide_probe(){point p=Point(%.9g,%.9g);WorldHeight(1,p);}", x, y);
    T_ASSERT(jass_dobuffer_ex(vm, glide, JASS_MODE_GALAXY));
    T_ASSERT(jass_hasfunction(vm, "sc2_retail_glide_probe"));
    jass_callbyname(vm, "sc2_retail_glide_probe", false);
    T_ASSERT(jass_rterror_pending(vm));
    jass_rterror_clear(vm);
}

TEST(sc2_campaign, retail_unit_type_flags_and_changeling_state_match_catalog) {
    jass_t *vm = sc2_level.vm;
    T_ASSERT(vm != NULL);
    if (!vm) return;
    T_ASSERT(!jass_rterror_pending(vm));
    if (jass_rterror_pending(vm)) return;
    cstring_t const natives[] = { "UnitCreate", "UnitGroupUnit", "UnitTypeTestFlag",
        "UnitTypeTestAttribute", "UnitTypeFromString", "UnitTestState", "UnitSetCustomValue" };
    bool available = true;
    for (uint32_t i = 0; i < sizeof(natives) / sizeof(natives[0]); ++i) {
        if (!jass_hasfunction(vm, natives[i])) available = false;
    }
    T_ASSERT(available);
    if (!available) return;

    sc2TechAction_t const *scv_command=SC2_MapTechUnitProducerAt("SCV",0);
    T_NOT_NULL(scv_command);
    if (!scv_command) return;
    T_ASSERT(scv_command->value_mask&SC2_TECH_VALUE_COMMAND_INDEX);
    bool scv_output=false;
    for (uint32_t i=0;i<scv_command->output_count;i++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(scv_command,i);
        if (output && !strcmp(output->unit_id,"SCV")) scv_output=true;
    }
    T_ASSERT(scv_output);
    T_ASSERT(SC2_TechTreeActionCount("CommandCenter")==SC2_MapTechActionCount("CommandCenter"));
    sc2TechAction_t const *cc_action=SC2_MapTechAction("CommandCenter",0);
    T_NOT_NULL(cc_action);
    if (cc_action) {
        bool cc_scv_output=false;
        for (uint32_t i=0;i<cc_action->output_count;i++) {
            sc2TechOutput_t const *output=SC2_MapTechActionOutput(cc_action,i);
            if (output && !strcmp(output->unit_id,"SCV")) cc_scv_output=true;
        }
        T_ASSERT(cc_scv_output);
    }

    uint32_t first_edict = globals.num_edicts;
    char script[2048];
    snprintf(script,sizeof(script),
        "void sc2_retail_unit_type_probe(){"
        "unit c=UnitGroupUnit(UnitCreate(1,\"Changeling\",0,1,Point(4.0,4.0),0.0),1);"
        "unit m=UnitGroupUnit(UnitCreate(1,\"Marine\",0,1,Point(6.0,4.0),0.0),1);"
        "int techResult=0;"
        "if(UnitTypeFromString(\"SCV\")!=null){techResult+=1;}"
        "if(UnitTypeFromString(\"\")==null){techResult+=2;}"
        "if(UnitTypeFromString(\"NoSuchUnit\")==null){techResult+=4;}"
        "bool foundSCV=false;int seenOutputs=0;int i=0;"
        "for(;i<TechTreeUnitProducesUnitCount(\"CommandCenter\");i+=1){"
        "seenOutputs+=1;if(TechTreeUnitProducesUnit(\"CommandCenter\",i)==\"SCV\"){foundSCV=true;}}"
        "if(foundSCV){techResult+=8;}"
        "if(TechTreeUnitProducedAbilCmdCount(\"SCV\")>0){techResult+=16;}"
        "abilcmd produced=TechTreeUnitProducedAbilCmd(\"SCV\",0);"
        "if(AbilityCommandGetAbility(produced)==\"%s\"&&AbilityCommandGetCommand(produced)==%d){techResult+=32;}"
        "if(c!=null){UnitSetCustomValue(c,60,seenOutputs);UnitSetCustomValue(c,62,techResult);int result=0;"
        "if(UnitTypeTestFlag(\"SCV\",3)){result+=1;}"
        "if(UnitTypeTestFlag(\"Marine\",2)){result+=2;}"
        "if(UnitTypeTestFlag(\"Marine\",3)){result+=4;}"
        "if(UnitTypeTestAttribute(\"Marine\",2)){result+=8;}"
        "if(UnitTypeTestAttribute(\"SCV\",7)){result+=16;}"
        "if(UnitTestState(c,38)){result+=32;} if(UnitTestState(m,38)){result+=64;}"
        "UnitSetCustomValue(c,63,result);}}",scv_command->ability_id,scv_command->command_index);
    bool loaded = jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY);
    T_ASSERT(loaded);
    T_ASSERT(!jass_rterror_pending(vm));
    if (!loaded || jass_rterror_pending(vm)) return;
    bool probe_available = jass_hasfunction(vm, "sc2_retail_unit_type_probe");
    T_ASSERT(probe_available);
    if (!probe_available) return;
    jass_callbyname(vm, "sc2_retail_unit_type_probe", false);
    if (jass_rterror_pending(vm)) {
        fprintf(stderr, "sc2_campaign: retail unit flag probe failed: %s\n", jass_rterror_message(vm));
        T_ASSERT(false);
        jass_rterror_clear(vm);
    }

    bool found_changeling = false;
    for (uint32_t i = first_edict; i < globals.num_edicts; ++i) {
        edict_t *ent = &sc2_edicts[i];
        if (!ent->inuse || !ent->unit.initialized) continue;
        if (!strcasecmp(ent->unit.type, "Changeling")) {
            found_changeling = true;
            T_FEQ(ent->unit.custom[60], 4.0f, 0.001f);
            T_FEQ(ent->unit.custom[62], 63.0f, 0.001f);
            T_FEQ(ent->unit.custom[63], 43.0f, 0.001f);
        }
        if (!strcasecmp(ent->unit.type, "Changeling") || !strcasecmp(ent->unit.type, "Marine")) {
            SC2_UnitRemove(ent);
        }
    }
    T_ASSERT(found_changeling);
}

TEST(sc2_campaign, dialog_controls_use_retail_layout_and_player_positions) {
    jass_t *vm = sc2_level.vm;
    T_ASSERT(vm != NULL);
    if (!vm) return;
    T_ASSERT(!jass_rterror_pending(vm));
    if (jass_rterror_pending(vm)) return;
    uint32_t count = 0;
    sc2BaseFrame_t *frames = SC2_HUD_EnsureLayout(&count);
    T_NOT_NULL(frames);
    T_ASSERT(count > 0);
    if (!frames || !count) return;
    edict_t client = { .client = &sc2_clients[0] };

    SC2_HUD_DialogControlsReset();
    bool initial_visible[2][2] = {{false}};
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(1, 3, &initial_visible[0][0]));
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(2, 3, &initial_visible[0][1]));
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(1, 5, &initial_visible[1][0]));
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(2, 5, &initial_visible[1][1]));
    char script[] =
        "void sc2_dialog_positions(){"
        "int c=DialogControlHookupStandard(12,\"UIContainer/FullscreenUpperContainer/ObjectivePanel\");"
        "DialogControlSetPosition(c,PlayerGroupSingle(1),0,0,30);"
        "DialogControlSetPosition(c,PlayerGroupSingle(2),2,11,30);"
        "UISetFrameVisible(PlayerGroupAll(),3,true);UISetFrameVisible(PlayerGroupAll(),5,true);"
        "UISetFrameVisible(PlayerGroupSingle(1),3,false);"
        "UISetFrameVisible(PlayerGroupSingle(1),5,false);"
        "}"
        "void sc2_dialog_items(){int c=DialogControlLastCreated();int t=DialogControlGetType(c);"
        "int n=DialogControlGetItemCount(c,1);int s=DialogControlGetSelectedItem(c,1);"
        "DialogControlRemoveItem(c,PlayerGroupSingle(1),0);DialogControlSelectItem(c,PlayerGroupSingle(1),0);"
        "DialogControlClearSelectedItem(c,PlayerGroupSingle(2));DialogControlRemoveAllItems(c,PlayerGroupSingle(2));}"
        "void sc2_dialog_bad_path(){DialogControlHookupStandard(12,\"UIContainer/FullscreenUpperContainer/MissingPanel\");}";
    bool const loaded = jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY);
    T_ASSERT(loaded);
    T_ASSERT(!jass_rterror_pending(vm));
    if (!loaded || jass_rterror_pending(vm)) return;
    if (!jass_rterror_pending(vm)) jass_callbyname(vm, "sc2_dialog_positions", false);
    T_ASSERT(!jass_rterror_pending(vm));
    bool visible = false;
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(1, 3, &visible)); T_ASSERT(!visible);
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(2, 3, &visible)); T_ASSERT(visible);
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(1, 5, &visible)); T_ASSERT(!visible);
    T_ASSERT(SC2_HUD_GetSyncFrameVisible(2, 5, &visible)); T_ASSERT(visible);
    int32_t control = SC2_HUD_DialogControlLastCreated();
    T_ASSERT(control > 0);
    int32_t hookup = 0;
    T_ASSERT(SC2_HUD_DialogControlHookup(12, "UIContainer\\FullscreenUpperContainer\\ObjectivePanel", &hookup));
    T_EQ(hookup, control);
    T_ASSERT(SC2_HUD_DialogControlHookup(12, "$parent/$parent/GameResultDialog", &hookup));
    T_ASSERT(!SC2_HUD_DialogControlHookup(12, "$parent/$parent/$parent/GameResultDialog", &hookup));
    T_ASSERT(SC2_HUD_DialogControlHookup(3, "UIContainer/ConsoleUIContainer/ArmyButton", &hookup));
    T_ASSERT(SC2_HUD_DialogControlSetPosition(control, 1, 0, 0, 30));
    T_ASSERT(SC2_HUD_DialogControlSetPosition(control, 2, 2, 11, 30));

    sc2BaseFrame_t *panel = SC2_LayoutFindFrameByName("ObjectivePanel");
    T_NOT_NULL(panel);
    if (panel) {
        uiFrame_t player_one = {0}, player_two = {0};
        SC2_HUD_WriteStart(LAYER_BACKGROUND);
        SC2_HUD_SetActivePlayer(1);
        T_ASSERT(SC2_HUD_BuildFrameForWrite(panel, &player_one));
        SC2_HUD_WriteEnd(NULL);
        SC2_HUD_WriteStart(LAYER_BACKGROUND);
        SC2_HUD_SetActivePlayer(2);
        T_ASSERT(SC2_HUD_BuildFrameForWrite(panel, &player_two));
        SC2_HUD_WriteEnd(NULL);
        SC2_HUD_SetActivePlayer(UINT32_MAX);
        T_EQ(player_one.color.a, 0);
        T_ASSERT(player_two.color.a > 0);
        T_ASSERT(player_one.points.x[FPP_MIN].used);
        T_EQ(player_one.points.x[FPP_MIN].targetPos, FPP_MIN);
        T_EQ(player_one.points.y[FPP_MIN].offset, (int16_t)(-30.0f * UI_FRAMEPOINT_SCALE));
        T_ASSERT(player_two.points.x[FPP_MAX].used);
        T_EQ(player_two.points.x[FPP_MAX].targetPos, FPP_MAX);
        T_EQ(player_two.points.x[FPP_MAX].offset, (int16_t)(11.0f * UI_FRAMEPOINT_SCALE));
        T_EQ(player_two.points.y[FPP_MIN].offset, (int16_t)(-30.0f * UI_FRAMEPOINT_SCALE));
    }

    uint32_t layout_count = 0;
    sc2BaseFrame_t *layout = SC2_HUD_EnsureLayout(&layout_count);
    sc2BaseFrame_t *resource = SC2_LayoutFindFrameByName("ResourcePanel");
    cstring_t supply_names[] = { "SupplyLabel", "SupplyBackground", "SupplyIcon" };
    if (layout && resource) for (uint32_t n = 0; n < sizeof(supply_names) / sizeof(*supply_names); n++) {
        bool tested = false;
        for (uint32_t i = 0; i < layout_count; i++) {
            if (!layout[i].name || strcasecmp(layout[i].name, supply_names[n])) continue;
            uint32_t parent = layout[i].parent_index;
            bool under_resource = false;
            while (parent < layout_count) {
                if (parent == resource->number) { under_resource = true; break; }
                parent = layout[parent].parent_index;
            }
            if (!under_resource) continue;
            uiFrame_t player_one = {0}, player_two = {0};
            SC2_HUD_WriteStart(LAYER_BACKGROUND); SC2_HUD_SetActivePlayer(1);
            T_ASSERT(SC2_HUD_BuildFrameForWrite(&layout[i], &player_one)); SC2_HUD_WriteEnd(NULL);
            SC2_HUD_WriteStart(LAYER_BACKGROUND); SC2_HUD_SetActivePlayer(2);
            T_ASSERT(SC2_HUD_BuildFrameForWrite(&layout[i], &player_two)); SC2_HUD_WriteEnd(NULL);
            SC2_HUD_SetActivePlayer(UINT32_MAX);
            if (player_one.flags.type != FT_FRAME || player_one.color.a != 0 || player_one.tex.index != 0 ||
                player_one.text || player_one.buffer.size || player_two.flags.type != layout[i].type)
                fprintf(stderr, "sync visibility frame %s num=%u index=%u ui_flags=%08x alpha=%u/%u types=%u/%u expected=%u\n",
                    supply_names[n], layout[i].number, i, layout[i].ui_flags,
                    player_one.color.a, player_two.color.a, player_one.flags.type,
                    player_two.flags.type, layout[i].type);
            T_EQ(player_one.flags.type, FT_FRAME); T_EQ(player_one.color.a, 0);
            T_EQ(player_one.tex.index, 0); T_NULL(player_one.text); T_EQ(player_one.buffer.size, 0);
            T_EQ(player_two.flags.type, layout[i].type);
            tested = true; break;
        }
        T_ASSERT(tested);
    }

    int32_t list_dialog=SC2_HUD_DialogCreate(180,100,4,0,0,false);
    int32_t list=SC2_HUD_DialogControlCreate(list_dialog,5), list_type=0, item_count=0, selected_item=-2;
    T_ASSERT(list_dialog>0); T_ASSERT(list>0);
    T_ASSERT(SC2_HUD_DialogSetVisible(list_dialog,1,true));
    gi.Write=sc2_campaign_capture_write;
    T_ASSERT(SC2_HUD_DialogControlGetType(list,&list_type)); T_EQ(list_type,5);
    T_ASSERT(SC2_HUD_DialogControlAddItem(list,1,"First"));
    T_ASSERT(SC2_HUD_DialogControlAddItem(list,1,"Second"));
    T_ASSERT(SC2_HUD_DialogControlAddItem(list,2,"Other player"));
    T_ASSERT(SC2_HUD_DialogControlSelectItem(list,1,1));
    SC2_HUD_SetActivePlayer(1);
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_ReserveDialogControls(frames, count);
    SC2_HUD_WriteDialogControls(&client, frames, count);
    SC2_HUD_WriteEnd(NULL);
    bool list_serialized = false;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++) {
        uiFrame_t const *frame = &sc2_campaign_frames[i];
        if (frame->flags.type == FT_LISTBOX && frame->text && !strcmp(frame->text, "First\nSecond\n")) {
            uiListBox_t const *wire = frame->buffer.data;
            list_serialized = wire && wire->selectedIndex == 1 &&
                frame->buffer.size == sizeof(*wire);
        }
    }
    T_ASSERT(list_serialized);
    jass_callbyname(vm,"sc2_dialog_items",false); T_ASSERT(!jass_rterror_pending(vm));
    T_ASSERT(SC2_HUD_DialogControlGetItemState(list,1,&item_count,&selected_item));
    T_EQ(item_count,1); T_EQ(selected_item,0);
    T_ASSERT(SC2_HUD_DialogControlGetItemState(list,2,&item_count,&selected_item));
    T_EQ(item_count,0); T_EQ(selected_item,-1);
    T_ASSERT(SC2_HUD_DialogControlClearSelectedItem(list,1));
    T_ASSERT(SC2_HUD_DialogControlRemoveAllItems(list,1));
    T_ASSERT(SC2_HUD_DialogControlGetItemState(list,1,&item_count,&selected_item));
    T_EQ(item_count,0); T_EQ(selected_item,-1);

    int32_t long_list=SC2_HUD_DialogControlCreate(list_dialog,5);
    char item_text[256]; memset(item_text, 'x', sizeof(item_text)-1); item_text[sizeof(item_text)-1]='\0';
    for (int i=0; i<8; i++) T_ASSERT(SC2_HUD_DialogControlAddItem(long_list,1,item_text));
    T_ASSERT(!SC2_HUD_DialogControlAddItem(long_list,1,"x"));
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_ReserveDialogControls(frames, count);
    SC2_HUD_WriteDialogControls(&client, frames, count);
    SC2_HUD_WriteEnd(NULL);
    bool full_list_serialized=false;
    for (uint32_t i=0; i<sc2_campaign_frame_count; i++) {
        uiFrame_t const *frame=&sc2_campaign_frames[i];
        if (frame->flags.type==FT_LISTBOX && frame->text && strlen(frame->text)==2048) {
            uint32_t newlines=0;
            for (cstring_t p=frame->text; *p; p++) if (*p=='\n') newlines++;
            full_list_serialized=newlines==8 && frame->buffer.size==sizeof(uiListBox_t);
        }
    }
    T_ASSERT(full_list_serialized);

    T_ASSERT(SC2_HUD_SetChallengeMode(1,true));
    T_ASSERT(SC2_HUD_SetChallengeScoreText(1,"UiworldProbe","Best score 9182"));
    sc2_campaign_frame_count=0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_SetActivePlayer(1);
    SC2_HUD_WriteChallengeUI(&client,frames,count);
    sc2BaseFrame_t *challenge_button=SC2_LayoutFindFrameByName("ChallengeButton");
    T_NOT_NULL(challenge_button);
    bool challenge_button_visible=false;
    if (challenge_button) {
        uiFrame_t serialized_button={0};
        T_ASSERT(SC2_HUD_BuildFrameForWrite(challenge_button,&serialized_button));
        for (uint32_t i=0;i<sc2_campaign_frame_count;i++)
            if (sc2_campaign_frames[i].number==serialized_button.number) {
                challenge_button_visible=sc2_campaign_frames[i].flags.type==FT_FRAME &&
                    sc2_campaign_frames[i].color.a>0;
            }
    }
    SC2_HUD_WriteEnd(NULL);
    SC2_HUD_SetActivePlayer(UINT32_MAX);
    bool challenge_score_visible=false,challenge_name_visible=false;
    for(uint32_t i=0;i<sc2_campaign_frame_count;i++) {
        uiFrame_t const *frame=&sc2_campaign_frames[i];
        if(frame->text&&!strcmp(frame->text,"Best score 9182"))challenge_score_visible=true;
        if(frame->text&&!strcmp(frame->text,"UiworldProbe"))challenge_name_visible=true;
    }
    T_ASSERT(challenge_button_visible);
    T_ASSERT(challenge_score_visible);
    T_ASSERT(challenge_name_visible);
    T_ASSERT(SC2_HUD_SetChallengeMode(1,false));
    sc2_campaign_frame_count=0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_SetActivePlayer(1);
    SC2_HUD_WriteChallengeUI(&client,frames,count);
    challenge_button=SC2_LayoutFindFrameByName("ChallengeButton");
    bool challenge_button_hidden=false;
    if (challenge_button) {
        uiFrame_t serialized_button={0};
        T_ASSERT(SC2_HUD_BuildFrameForWrite(challenge_button,&serialized_button));
        for (uint32_t i=0;i<sc2_campaign_frame_count;i++)
            if (sc2_campaign_frames[i].number==serialized_button.number)
                challenge_button_hidden=sc2_campaign_frames[i].flags.type==FT_FRAME &&
                    sc2_campaign_frames[i].color.a==0;
    }
    SC2_HUD_WriteEnd(NULL);
    SC2_HUD_SetActivePlayer(UINT32_MAX);
    T_ASSERT(challenge_button_hidden);
    SC2_HUD_SetActivePlayer(UINT32_MAX);
    T_ASSERT(SC2_HUD_DialogControlDestroyAll(list_dialog));
    T_ASSERT(SC2_HUD_DialogDestroy(list_dialog));

    T_ASSERT(SC2_HUD_SetSyncFrameVisible(1, 3, initial_visible[0][0]));
    T_ASSERT(SC2_HUD_SetSyncFrameVisible(2, 3, initial_visible[0][1]));
    T_ASSERT(SC2_HUD_SetSyncFrameVisible(1, 5, initial_visible[1][0]));
    T_ASSERT(SC2_HUD_SetSyncFrameVisible(2, 5, initial_visible[1][1]));

    jass_callbyname(vm, "sc2_dialog_bad_path", false);
    T_ASSERT(jass_rterror_pending(vm));
    jass_rterror_clear(vm);
    SC2_HUD_DialogControlsReset();
    T_EQ(SC2_HUD_DialogControlLastCreated(), 0);
    T_ASSERT(!SC2_HUD_DialogControlSetPosition(control, 1, 0, 0, 30));
}
