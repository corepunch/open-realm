TEST(galaxy, vm_authored_initmap_runs_library_globals_and_triggers) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "native void TestFail(string message); int phase=0; int mapStarted=0;\n"
        "void InitLibs(){phase=1;}\n"
        "void InitGlobals(){if(phase!=1){TestFail(\"InitLibs order\");} phase=2;}\n"
        "void InitTriggers(){if(phase!=2){TestFail(\"InitGlobals order\");} phase=3;}\n"
        "void InitMap(){InitLibs(); InitGlobals(); InitTriggers(); if(phase!=3){TestFail(\"InitTriggers order\");} mapStarted=1;}\n"
        "void verify(){if(phase!=3||mapStarted!=1){TestFail(\"InitMap did not run\");}}\n"
        "void main(){}\n"));
    galaxy_start(s.j);
    jass_callbyname(s.j, "verify", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, vm_startup_preserves_authored_initmap_error) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native void TestFail(string message); void InitMap(){TestFail(\"startup failure\");} void main(){}\n"));
    galaxy_start(s.j);
    T_ASSERT(jass_rterror_pending(s.j));
    if (jass_rterror_pending(s.j)) T_STREQ(jass_rterror_message(s.j), "startup failure");
    jass_rterror_clear(s.j);
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, vm_story_panel_event_filters_nested_response_and_destroy) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    gal_nested_vm = s.j;
    T_ASSERT(gal_run(&s,
        "native void TestFail(string message); native void TestEmitNested();\n"
        "native trigger TriggerCreate(string name); native void TriggerDestroy(trigger t);\n"
        "native void TriggerAddEventBattleReportPanelPlayMission(trigger t,int player);\n"
        "native void TriggerAddEventBattleReportPanelPlayScene(trigger t,int player);\n"
        "native void TriggerAddEventLoadGameDone(trigger t);\n"
        "native void TriggerAddEventVictoryPanelPlayMissionAgain(trigger t,int player);\n"
        "native void TriggerAddEventPing(trigger t,int player);\n"
        "native void TriggerAddEventMercenaryPanelSelectionChanged(trigger t,int player,int id);\n"
        "native int EventBattleReportPanelMissionSelected(); native int EventBattleReportPanelDifficultySelected();\n"
        "native int EventBattleReportPanelSceneSelected(); native int EventVictoryPanelDifficultySelected();\n"
        "native int EventPingOption(); native string EventPingUnitType(); native point EventPingPoint();\n"
        "native fixed PointGetX(point p); native int EventPlayer();\n"
        "int battleCount=0; int sceneCount=0; int victoryCount=0; int pingCount=0; int pingPlayer=0; int pingOption=0;\n"
        "int nestedCount=0; int mercCount=0; int before=0; int after=0; int difficulty=0; int sceneOnMission=0; int scene=0; int victoryDifficulty=0; fixed pingX=0.0; string pingType=\"\";\n"
        "trigger merc;\n"
        "void battle(){battleCount+=1; before=EventBattleReportPanelMissionSelected(); difficulty=EventBattleReportPanelDifficultySelected(); sceneOnMission=EventBattleReportPanelSceneSelected(); TestEmitNested(); after=EventBattleReportPanelMissionSelected();}\n"
        "void scenePlay(){sceneCount+=1; scene=EventBattleReportPanelSceneSelected();} void victoryAgain(){victoryCount+=1; victoryDifficulty=EventVictoryPanelDifficultySelected();}\n"
        "void ping(){pingCount+=1; pingPlayer=EventPlayer(); pingOption=EventPingOption(); pingType=EventPingUnitType(); pingX=PointGetX(EventPingPoint());}\n"
        "void nested(){nestedCount+=1;} void mercenary(){mercCount+=1;}\n"
        "void setup(){trigger b=TriggerCreate(\"battle\"); trigger n=TriggerCreate(\"nested\"); trigger s=TriggerCreate(\"scenePlay\"); trigger v=TriggerCreate(\"victoryAgain\"); trigger p=TriggerCreate(\"ping\"); merc=TriggerCreate(\"mercenary\"); TriggerAddEventBattleReportPanelPlayMission(b,2); TriggerAddEventLoadGameDone(n); TriggerAddEventBattleReportPanelPlayScene(s,2); TriggerAddEventVictoryPanelPlayMissionAgain(v,2); TriggerAddEventPing(p,2); TriggerAddEventMercenaryPanelSelectionChanged(merc,2,77);}\n"
        "void destroyMerc(){TriggerDestroy(merc);}\n"
        "void verifyMiss(){if(battleCount!=0){TestFail(\"player filter\");}}\n"
        "void verifyBattle(){if(battleCount!=1){TestFail(\"battle filter\");} if(nestedCount!=1){TestFail(\"nested fire\");} if(before!=41||after!=41){TestFail(\"response restore\");} if(difficulty!=5||sceneOnMission!=0){TestFail(\"battle payload isolation\");}}\n"
        "void verifyScene(){if(sceneCount!=1||scene!=84){TestFail(\"scene payload\");}} void verifyVictory(){if(victoryCount!=1||victoryDifficulty!=4){TestFail(\"victory payload\");}}\n"
        "void verifyPing(){if(pingCount!=1||pingPlayer!=2||pingOption!=6||pingType!=\"Marine\"||pingX!=9.5){TestFail(\"ping payload\");}}\n"
        "void verifyMercMiss(){if(mercCount!=0){TestFail(\"mercenary id filter\");}}\n"
        "void verifyMercHit(){if(mercCount!=1){TestFail(\"mercenary selection\");}}\n"
        "void verifyMercDestroyed(){if(mercCount!=1){TestFail(\"destroyed event registration\");}}\n"
        "void main(){}\n"));
    jass_callbyname(s.j, "setup", false);
    sc2GalaxyEvent_t event = { .player = 3 };
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_BATTLE_REPORT_PLAY_MISSION, &event);
    jass_callbyname(s.j, "verifyMiss", false); T_ASSERT(!jass_rterror_pending(s.j));
    event.player = 2; event.data.battle_report.mission = 41; event.data.battle_report.difficulty = 5;
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_BATTLE_REPORT_PLAY_MISSION, &event);
    jass_callbyname(s.j, "verifyBattle", false); T_ASSERT(!jass_rterror_pending(s.j));
    event.data.battle_report.scene = 84;
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_BATTLE_REPORT_PLAY_SCENE, &event);
    jass_callbyname(s.j, "verifyScene", false); T_ASSERT(!jass_rterror_pending(s.j));
    event.data.victory.difficulty = 4;
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_VICTORY_PLAY_MISSION_AGAIN, &event);
    jass_callbyname(s.j, "verifyVictory", false); T_ASSERT(!jass_rterror_pending(s.j));
    event.data.ping.option = 6; event.data.ping.point_x = 9.5f;
    snprintf(event.data.ping.unit_type, sizeof(event.data.ping.unit_type), "%s", "Marine");
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_PING, &event);
    jass_callbyname(s.j, "verifyPing", false); T_ASSERT(!jass_rterror_pending(s.j));
    event.data.mercenary_selection.mercenary_id = 76;
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_MERCENARY_SELECTION_CHANGED, &event);
    jass_callbyname(s.j, "verifyMercMiss", false); T_ASSERT(!jass_rterror_pending(s.j));
    event.data.mercenary_selection.mercenary_id = 77;
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_MERCENARY_SELECTION_CHANGED, &event);
    jass_callbyname(s.j, "verifyMercHit", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "destroyMerc", false);
    galaxy_emit_event(s.j, SC2_GALAXY_EVENT_MERCENARY_SELECTION_CHANGED, &event);
    jass_callbyname(s.j, "verifyMercDestroyed", false); T_ASSERT(!jass_rterror_pending(s.j));
    gal_nested_vm = NULL;
    galaxy_reset(); gal_destroy(&s);
}
