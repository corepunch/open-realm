/* Optional real retail campaign startup and MapInit coverage. */
#include "shared/test.h"

static uiFrame_t sc2_campaign_frames[16];
static uint32_t sc2_campaign_frame_count;
static void sc2_campaign_capture_write(pfWriteType_t type, void const *value) {
    if (type == PF_UIFRAME && sc2_campaign_frame_count < 16)
        sc2_campaign_frames[sc2_campaign_frame_count++] = *(uiFrame_t const *)value;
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
    if (!control) {
        SC2_HUD_DialogControlsReset();
        return;
    }
    T_ASSERT(SC2_HUD_DialogSetVisible(dialog, 1, true));
    T_ASSERT(SC2_HUD_DialogControlSetSize(control, 1, 150, 28));
    T_ASSERT(SC2_HUD_DialogControlSetText(control, 1, "Player one"));
    T_ASSERT(SC2_HUD_DialogSetVisible(dialog, 2, true));
    T_ASSERT(SC2_HUD_DialogControlSetSize(control, 2, 170, 32));
    T_ASSERT(SC2_HUD_DialogControlSetText(control, 2, "Player two"));

    struct game_import saved = gi;
    edict_t client = { .client = &sc2_clients[0] };
    gi.Write = sc2_campaign_capture_write;
    sc2BaseFrame_t *root = SC2_LayoutFindFrameByType(SC2_FRAMETYPE_GAME_UI);
    T_NOT_NULL(root);
    if (root) SC2_HUD_ReserveAncestors(frames, root);
    SC2_HUD_ReserveDialogControls(frames, count);
    SC2_HUD_SetActivePlayer(1);
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_WriteDialogControls(&client, frames, count);
    SC2_HUD_WriteEnd(NULL);
    T_ASSERT(sc2_campaign_frame_count >= 2);
    bool player_one_text = false, player_one_size = false;
    uint32_t child_wire_number = 0;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++) {
        if (sc2_campaign_frames[i].text && !strcmp(sc2_campaign_frames[i].text, "Player one")) {
            player_one_text = true;
            child_wire_number = sc2_campaign_frames[i].number;
            player_one_size = sc2_campaign_frames[i].size.width == 150 &&
                              sc2_campaign_frames[i].size.height == 28;
        }
    }
    T_ASSERT(player_one_text);
    T_ASSERT(player_one_size);

    SC2_HUD_SetActivePlayer(2);
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
    SC2_HUD_WriteDialogControls(&client, frames, count);
    SC2_HUD_WriteEnd(NULL);
    bool player_two_text = false, player_two_size = false;
    for (uint32_t i = 0; i < sc2_campaign_frame_count; i++) {
        if (sc2_campaign_frames[i].text && !strcmp(sc2_campaign_frames[i].text, "Player two")) {
            player_two_text = true;
            player_two_size = sc2_campaign_frames[i].size.width == 170 &&
                              sc2_campaign_frames[i].size.height == 32;
        }
    }
    T_ASSERT(player_two_text);
    T_ASSERT(player_two_size);

    T_ASSERT(SC2_HUD_DialogDestroy(dialog));
    SC2_HUD_SetActivePlayer(1);
    sc2_campaign_frame_count = 0;
    SC2_HUD_WriteStart(LAYER_BACKGROUND);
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
    SC2_HUD_DialogControlsReset();
}

TEST(sc2_campaign, retail_mapinit_executes_registered_trigger) {
    T_ASSERT(sc2_level.vm != NULL);
    if (!sc2_level.vm) return;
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
        "UnitTypeTestAttribute", "UnitTestState", "UnitSetCustomValue" };
    bool available = true;
    for (uint32_t i = 0; i < sizeof(natives) / sizeof(natives[0]); ++i) {
        if (!jass_hasfunction(vm, natives[i])) available = false;
    }
    T_ASSERT(available);
    if (!available) return;

    uint32_t first_edict = globals.num_edicts;
    char script[] =
        "void sc2_retail_unit_type_probe(){"
        "unit c=UnitGroupUnit(UnitCreate(1,\"Changeling\",0,1,Point(4.0,4.0),0.0),1);"
        "unit m=UnitGroupUnit(UnitCreate(1,\"Marine\",0,1,Point(6.0,4.0),0.0),1);"
        "if(c!=null){int result=0;"
        "if(UnitTypeTestFlag(\"SCV\",3)){result+=1;}"
        "if(UnitTypeTestFlag(\"Marine\",2)){result+=2;}"
        "if(UnitTypeTestFlag(\"Marine\",3)){result+=4;}"
        "if(UnitTypeTestAttribute(\"Marine\",2)){result+=8;}"
        "if(UnitTypeTestAttribute(\"SCV\",7)){result+=16;}"
        "if(UnitTestState(c,38)){result+=32;} if(UnitTestState(m,38)){result+=64;}"
        "UnitSetCustomValue(c,63,result);}}";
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

    SC2_HUD_DialogControlsReset();
    char script[] =
        "void sc2_dialog_positions(){"
        "int c=DialogControlHookupStandard(12,\"UIContainer/FullscreenUpperContainer/ObjectivePanel\");"
        "DialogControlSetPosition(c,PlayerGroupSingle(1),0,0,30);"
        "DialogControlSetPosition(c,PlayerGroupSingle(2),2,11,30);"
        "}"
        "void sc2_dialog_bad_path(){DialogControlHookupStandard(12,\"UIContainer/FullscreenUpperContainer/MissingPanel\");}";
    bool const loaded = jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY);
    T_ASSERT(loaded);
    T_ASSERT(!jass_rterror_pending(vm));
    if (!loaded || jass_rterror_pending(vm)) return;
    if (!jass_rterror_pending(vm)) jass_callbyname(vm, "sc2_dialog_positions", false);
    T_ASSERT(!jass_rterror_pending(vm));
    int32_t control = SC2_HUD_DialogControlLastCreated();
    T_ASSERT(control > 0);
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
        T_ASSERT(player_one.points.x[FPP_MIN].used);
        T_EQ(player_one.points.x[FPP_MIN].targetPos, FPP_MIN);
        T_EQ(player_one.points.y[FPP_MIN].offset, (int16_t)(-30.0f * UI_FRAMEPOINT_SCALE));
        T_ASSERT(player_two.points.x[FPP_MAX].used);
        T_EQ(player_two.points.x[FPP_MAX].targetPos, FPP_MAX);
        T_EQ(player_two.points.x[FPP_MAX].offset, (int16_t)(11.0f * UI_FRAMEPOINT_SCALE));
        T_EQ(player_two.points.y[FPP_MIN].offset, (int16_t)(-30.0f * UI_FRAMEPOINT_SCALE));
    }

    jass_callbyname(vm, "sc2_dialog_bad_path", false);
    T_ASSERT(jass_rterror_pending(vm));
    jass_rterror_clear(vm);
    SC2_HUD_DialogControlsReset();
    T_EQ(SC2_HUD_DialogControlLastCreated(), 0);
    T_ASSERT(!SC2_HUD_DialogControlSetPosition(control, 1, 0, 0, 30));
}
