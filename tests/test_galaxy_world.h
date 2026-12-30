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
static cstring_t galaxy_test_map_name(void) { return "Authored Test Map"; }

TEST(galaxy, vm_map_name_and_path_use_loaded_map_sources) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    sc2_galaxy_map_name = galaxy_test_map_name;
    galaxy_set_script_dir("Campaign/Test/Maps/TestMap.SC2Map");
    T_ASSERT(gal_parse(&s,
        "native text GameMapName();\n"
        "native string GameMapPath();\n"
        "native void TestFail(string message);\n"
        "void check_map() { if (GameMapName()!=\"Authored Test Map\") { TestFail(\"authored map name\"); } if (GameMapPath()!=\"Campaign/Test/Maps/TestMap.SC2Map\") { TestFail(\"loaded map path\"); } }\n"));
    jass_callbyname(s.j, "check_map", false); T_ASSERT(!jass_rterror_pending(s.j));
    sc2_galaxy_map_name = NULL; galaxy_set_script_dir("data/TRaynor01-galaxy");
    galaxy_reset(); gal_destroy(&s);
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

TEST(galaxy, vm_game_speed_and_global_time_scale_drive_game_clocks) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native int GameGetSpeedValue();\n"
        "native fixed GameGetSpeed();\n"
        "native void GameSetSpeedValue(int speed);\n"
        "native int GameGetSpeedValueMinimum();\n"
        "native void GameSetSpeedValueMinimum(int speed);\n"
        "native void GameSetSpeedLocked(bool locked);\n"
        "native bool GameIsSpeedLocked();\n"
        "native void GameSetGlobalTimeScale(fixed scale);\n"
        "native fixed GameGetGlobalTimeScale();\n"
        "native fixed GameGetMissionTime();\n"
        "native timer TimerCreate();\n"
        "native void TimerStart(timer which, fixed duration, bool periodic, int timeType);\n"
        "native fixed TimerGetElapsed(timer which);\n"
        "native int RandomInt(int low, int high);\n"
        "const int c_gameSpeedSlower=0; const int c_gameSpeedSlow=1; const int c_gameSpeedNormal=2; const int c_gameSpeedFast=3; const int c_gameSpeedFaster=4;\n"
        "native void TestFail(string message);\n"
        "timer gv_game_timer; timer gv_real_timer; int gv_seed_a; int gv_seed_b; int gv_seed_x; int gv_seed_y;\n"
        "void configure() { if (c_gameSpeedSlower!=0 || c_gameSpeedSlow!=1 || c_gameSpeedNormal!=2 || c_gameSpeedFast!=3 || c_gameSpeedFaster!=4) { TestFail(\"retail speed enum\"); } GameSetSpeedValue(c_gameSpeedSlower); if (GameGetSpeedValue()!=c_gameSpeedSlower || GameGetSpeed()!=0.6) { TestFail(\"slower speed\"); } GameSetSpeedValue(c_gameSpeedSlow); if (GameGetSpeedValue()!=c_gameSpeedSlow || GameGetSpeed()!=0.8) { TestFail(\"slow speed\"); } GameSetSpeedValue(c_gameSpeedNormal); if (GameGetSpeedValue()!=c_gameSpeedNormal || GameGetSpeed()!=1.0) { TestFail(\"normal speed\"); } GameSetSpeedValue(c_gameSpeedFast); if (GameGetSpeedValue()!=c_gameSpeedFast || GameGetSpeed()!=1.2) { TestFail(\"fast speed\"); } GameSetSpeedValue(c_gameSpeedFaster); if (GameGetSpeedValue()!=c_gameSpeedFaster || GameGetSpeed()!=1.4) { TestFail(\"faster speed\"); } GameSetSpeedValueMinimum(c_gameSpeedFast); GameSetSpeedValue(c_gameSpeedSlower); if (GameGetSpeedValue()!=c_gameSpeedFast || GameGetSpeedValueMinimum()!=c_gameSpeedFast) { TestFail(\"speed minimum\"); } GameSetSpeedValueMinimum(c_gameSpeedSlower); GameSetSpeedValue(c_gameSpeedSlower); GameSetGlobalTimeScale(0.333); if (GameGetGlobalTimeScale()!=0.333) { TestFail(\"global scale get\"); } gv_game_timer=TimerCreate(); TimerStart(gv_game_timer, 10.0, true, 0); gv_real_timer=TimerCreate(); TimerStart(gv_real_timer, 10.0, true, 1); }\n"
        "void lock_speed() { GameSetSpeedValue(c_gameSpeedFast); GameSetSpeedLocked(true); GameSetSpeedValue(c_gameSpeedFaster); if (!GameIsSpeedLocked() || GameGetSpeedValue()!=c_gameSpeedFast) { TestFail(\"speed lock\"); } }\n"
        "void check_clock() { if (GameGetMissionTime()<0.198 || GameGetMissionTime()>0.200 || TimerGetElapsed(gv_game_timer)<0.198 || TimerGetElapsed(gv_game_timer)>0.200 || TimerGetElapsed(gv_real_timer)!=1.0) { TestFail(\"scaled game clock and unscaled real timer\"); } }\n"
        "void seed_first() { GameSetSeed(1234); gv_seed_a=RandomInt(-2147483647-1,2147483647); GameSetSeedLocked(true); GameSetSeed(5678); gv_seed_b=RandomInt(0,1000000); }\n"
        "void seed_second() { GameSetSeedLocked(false); GameSetSeed(1234); gv_seed_x=RandomInt(-2147483647-1,2147483647); GameSetSeedLocked(true); GameSetSeed(5678); gv_seed_y=RandomInt(0,1000000); if (gv_seed_a!=gv_seed_x || gv_seed_b!=gv_seed_y) { TestFail(\"seed repeat and lock\"); } }\n"
        "void bad_scale() { GameSetGlobalTimeScale(-1.0); }\n"));
    jass_callbyname(s.j, "configure", false); T_ASSERT(!jass_rterror_pending(s.j));
    for (int i = 0; i < 10; i++) galaxy_tick(s.j);
    jass_callbyname(s.j, "check_clock", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "lock_speed", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "seed_first", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "seed_second", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "bad_scale", false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    galaxy_reset(); gal_destroy(&s);
}
