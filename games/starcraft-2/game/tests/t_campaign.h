/* Optional real retail campaign startup and MapInit coverage. */
#include "shared/test.h"

TEST(sc2_campaign, retail_mapinit_executes_registered_trigger) {
    T_ASSERT(sc2_level.vm != NULL);
    if (!sc2_level.vm) return;
    uint32_t missing_before = jass_missingcount(sc2_level.vm);
    T_ASSERT(jass_hasfunction(sc2_level.vm, "gt_Initialization_Func"));
    galaxy_fire_mapinit(sc2_level.vm);
    T_EQ(jass_missingcount(sc2_level.vm), missing_before);
    T_ASSERT(SC2_HUD_DialogControlLastCreated() > 0);
    if (jass_rterror_pending(sc2_level.vm)) {
        cstring_t message = jass_rterror_message(sc2_level.vm);
        fprintf(stderr, "sc2_campaign: MapInit callback reached blocker: %s\n", message);
        T_ASSERT(false);
        jass_rterror_clear(sc2_level.vm);
    }
}

TEST(sc2_campaign, dialog_controls_use_retail_layout_and_player_positions) {
    jass_t *vm = sc2_level.vm;
    T_ASSERT(vm != NULL);
    if (!vm) return;
    /* The prior MapInit test reports and clears its known unsupported-native error. */
    if (jass_rterror_pending(vm)) jass_rterror_clear(vm);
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
