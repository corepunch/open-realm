static bool galaxy_test_world_height(int32_t type, float x, float y, float *height) {
    if (type == 1 || !height) return false;
    *height = (type == 0 ? 100.0f : type == 2 ? 10.0f : -1.0f) + x + y;
    return type == 0 || type == 2;
}
static bool galaxy_test_cliff_level(float x, float y, int32_t *level) {
    if (!level || x < 0.0f || y < 0.0f) return false;
    *level = (int32_t)(x + y);
    return true;
}

TEST(galaxy, vm_world_height_and_cliff_level_use_map_callbacks) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    sc2_galaxy_world_height = galaxy_test_world_height;
    sc2_galaxy_cliff_level = galaxy_test_cliff_level;
    T_ASSERT(gal_parse(&s,
        "native fixed WorldHeight(int mapType, point p);\n"
        "native fixed PointPathingCliffLevel(point p);\n"
        "native int CliffLevel(point p);\n"
        "native void TestFail(string message);\n"
        "void check_air(){ point p=Point(2.0,3.0); if(WorldHeight(0,p)!=105.0){TestFail(\"air height\");} }\n"
        "void check_ground(){ point p=Point(2.0,3.0); if(WorldHeight(2,p)!=15.0){TestFail(\"ground height\");} }\n"
        "void check_cliff(){ point p=Point(2.0,3.0); if(PointPathingCliffLevel(p)!=5.0){TestFail(\"pathing cliff\");} if(CliffLevel(p)!=5){TestFail(\"cliff\");} }\n"
        "void glide(){ point p=Point(2.0,3.0); WorldHeight(1,p); }\n"));
    T_ASSERT(!jass_rterror_pending(s.j));
    if (jass_rterror_pending(s.j)) jass_rterror_clear(s.j);
    T_ASSERT(jass_hasfunction(s.j, "check_air"));
    T_ASSERT(jass_hasfunction(s.j, "check_ground"));
    T_ASSERT(jass_hasfunction(s.j, "check_cliff"));
    T_ASSERT(jass_hasfunction(s.j, "glide"));
    jass_callbyname(s.j, "check_air", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "check_ground", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "check_cliff", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "glide", false);
    T_ASSERT(jass_rterror_pending(s.j));
    jass_rterror_clear(s.j);
    sc2_galaxy_world_height = NULL; sc2_galaxy_cliff_level = NULL;
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, vm_world_clock_contracts) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native string GameTimeOfDayGet();\n"
        "native void GameTimeOfDaySet(string value);\n"
        "native fixed GameTimeOfDayGetLength();\n"
        "native void GameTimeOfDaySetLength(fixed seconds);\n"
        "native void GameTimeOfDayPause(bool pause);\n"
        "native bool GameTimeOfDayIsPaused();\n"
        "native void GameSetMissionTimePaused(bool pause);\n"
        "native bool GameIsMissionTimePaused();\n"
        "native fixed GameGetMissionTime();\n"
        "native void GameSetAbsoluteTimeRemaining(fixed seconds);\n"
        "native fixed GameGetAbsoluteTimeRemaining();\n"
        "native void GameSetAbsoluteTimeRemainingPaused(bool pause);\n"
        "native bool GameGetAbsoluteTimeRemainingPaused();\n"
        "native void TestFail(string message);\n"
        "fixed gv_mission_before = 0.0;\n"
        "void main() { GameTimeOfDaySet(\"00\"); if (GameTimeOfDayGet() != \"00:00:00\") { TestFail(\"midnight format\"); } GameTimeOfDaySet(\"08:00:00\"); GameTimeOfDaySetLength(480.0); }\n"
        "void check_140() { if (GameTimeOfDayGet() != \"15:00:00\") { TestFail(\"140 second phase\"); } GameTimeOfDaySetLength(420.0); if (GameTimeOfDayGet() != \"15:00:00\" || GameTimeOfDayGetLength() != 420.0) { TestFail(\"length preserves wall time\"); } }\n"
        "void check_cycle() { if (GameTimeOfDayGet() != \"08:00:00\") { TestFail(\"full day cycle\"); } GameTimeOfDaySetLength(140.0); }\n"
        "void check_140_cycle() { if (GameTimeOfDayGet() != \"08:00:00\") { TestFail(\"140 second cycle\"); } }\n"
        "void pause_day() { GameTimeOfDayPause(true); GameSetMissionTimePaused(true); gv_mission_before = GameGetMissionTime(); GameSetAbsoluteTimeRemaining(1.0); GameSetAbsoluteTimeRemainingPaused(true); }\n"
        "void check_pause() { if (!GameTimeOfDayIsPaused() || !GameIsMissionTimePaused() || !GameGetAbsoluteTimeRemainingPaused() || GameGetAbsoluteTimeRemaining() != 1.0 || GameGetMissionTime() != gv_mission_before) { TestFail(\"independent pauses\"); } }\n"
        "void resume_remaining() { GameSetAbsoluteTimeRemainingPaused(false); GameSetMissionTimePaused(false); }\n"
        "void check_expired() { if (GameGetAbsoluteTimeRemaining() != 0.0 || GameIsMissionTimePaused() || GameGetMissionTime() <= gv_mission_before) { TestFail(\"mission and remaining clocks\"); } }\n"
        "void zero_day() { GameTimeOfDayPause(false); GameTimeOfDaySetLength(0.0); }\n"
        "void check_zero() { if (GameTimeOfDayGet() != \"08:00:00\") { TestFail(\"zero length freezes\"); } }\n"
        "void check_reset() { if (GameTimeOfDayGet() != \"00:00:00\" || GameTimeOfDayGetLength() != 86400.0 || GameGetMissionTime() != 0.0 || GameGetAbsoluteTimeRemaining() != 0.0) { TestFail(\"clock reset\"); } }\n"
        "void bad_time() { GameTimeOfDaySet(\"08:0x:00\"); }\n"
        "void bad_day_length() { GameTimeOfDaySetLength(-1.0); }\n"
        "void bad_remaining() { GameSetAbsoluteTimeRemaining(-1.0); if (GameGetAbsoluteTimeRemaining() != 0.0) { TestFail(\"negative remaining clamp\"); } }\n"));
    jass_callbyname(s.j, "main", false); T_ASSERT(!jass_rterror_pending(s.j));
    for (int i = 0; i < 1400; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_140", false); T_ASSERT(!jass_rterror_pending(s.j));
    for (int i = 0; i < 2975; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_cycle", false); T_ASSERT(!jass_rterror_pending(s.j));
    for (int i = 0; i < 1400; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_140_cycle", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "pause_day", false);
    jass_callbyname(s.j, "check_pause", false); T_ASSERT(!jass_rterror_pending(s.j));
    for (int i = 0; i < 100; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_pause", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "resume_remaining", false);
    for (int i = 0; i < 20; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_expired", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "zero_day", false);
    for (int i = 0; i < 100; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_zero", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "bad_time", false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j, "bad_day_length", false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j, "bad_remaining", false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset();
    jass_callbyname(s.j, "check_reset", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, vm_ai_clock_pause_and_time) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native void AITimePause(bool pause);\n"
        "native bool AITimeIsPaused();\n"
        "native fixed AIGetTime();\n"
        "native void TestFail(string message);\n"
        "fixed gv_ai_before = 0.0;\n"
        "void check_running() { if (AITimeIsPaused() || AIGetTime() != 0.0) { TestFail(\"AI clock initial state\"); } }\n"
        "void pause_ai() { AITimePause(true); gv_ai_before = AIGetTime(); }\n"
        "void check_paused() { if (!AITimeIsPaused() || AIGetTime() != gv_ai_before) { TestFail(\"AI clock pause\"); } }\n"
        "void resume_ai() { AITimePause(false); }\n"
        "void check_resumed() { if (AITimeIsPaused() || AIGetTime() <= gv_ai_before) { TestFail(\"AI clock resume\"); } }\n"));
    jass_callbyname(s.j, "check_running", false); T_ASSERT(!jass_rterror_pending(s.j));
    for (int i = 0; i < 10; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "pause_ai", false);
    for (int i = 0; i < 100; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_paused", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "resume_ai", false);
    for (int i = 0; i < 10; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_resumed", false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset();
    jass_callbyname(s.j, "check_running", false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}
