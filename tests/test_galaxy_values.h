TEST(galaxy, vm_scalar_string_and_timer_values) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native int MinI(int x1, int x2);\n"
        "native int MaxI(int x1, int x2);\n"
        "native int ModI(int x, int m);\n"
        "native int StringLength(string s);\n"
        "native fixed StringToFixed(string x);\n"
        "native timer TimerCreate();\n"
        "native void TimerStart(timer t, fixed duration, bool periodic, int timeType);\n"
        "native void TimerPause(timer t, bool pause);\n"
        "native void TimerRestart(timer t);\n"
        "native fixed TimerGetElapsed(timer t);\n"
        "native fixed TimerGetRemaining(timer t);\n"
        "native fixed TimerGetDuration(timer t);\n"
        "native bool TimerIsPaused(timer t);\n"
        "int gv_bad = 0; timer gv_once; timer gv_repeat; timer gv_infinite; int gv_fires = 0;\n"
        "bool on_repeat(bool testConds, bool runActions) { gv_fires += 1; return true; }\n"
        "native trigger TriggerCreate(string name);\n"
        "native void TriggerAddEventTimer(trigger t, timer which);\n"
        "void bad_mod() { ModI(1, 0); }\n"
        "void bad_fixed() { StringToFixed(\"not a fixed\"); }\n"
        "void main() {\n"
        "    if (MinI(9, -3) != -3 || MaxI(9, -3) != 9 || ModI(-7, 3) != -1) { gv_bad = 1; }\n"
        "    if (StringLength(\"galaxy\") != 6 || StringLength(\"\") != 0) { gv_bad = 2; }\n"
        "    if (StringToFixed(\"-12.375\") != -12.375) { gv_bad = 3; }\n"
        "    gv_fires = 0;\n"
        "    gv_once = TimerCreate(); TimerStart(gv_once, 0.3, false, 0);\n"
        "    gv_repeat = TimerCreate(); TimerStart(gv_repeat, 0.02, true, 0);\n"
        "    gv_infinite = TimerCreate(); TimerStart(gv_infinite, -1.0, false, 0);\n"
        "    TriggerAddEventTimer(TriggerCreate(\"on_repeat\"), gv_repeat);\n"
        "}\n"
        "void check() { if (gv_bad != 0 || gv_fires != 30) { TestFail(\"values\"); } }\n"
        "void check_reset() { if (gv_fires != 10 || TimerGetElapsed(gv_once) < 0.199 || TimerGetElapsed(gv_once) > 0.201) { TestFail(\"timer reset\"); } }\n"
        "void check_infinite() { if (TimerGetElapsed(gv_infinite) < 0.099 || TimerGetElapsed(gv_infinite) > 0.101 || TimerGetDuration(gv_infinite) != -1.0) { TestFail(\"infinite timer\"); } }\n"
        "void check_elapsed_01() { if (TimerGetElapsed(gv_once) < 0.099 || TimerGetElapsed(gv_once) > 0.101) { TestFail(\"timer elapsed ms=\" + IntToString(FixedToInt(TimerGetElapsed(gv_once) * 1000.0))); } if (TimerGetRemaining(gv_once) < 0.199 || TimerGetRemaining(gv_once) > 0.201) { TestFail(\"timer remaining\"); } if (TimerGetDuration(gv_once) < 0.299 || TimerGetDuration(gv_once) > 0.301) { TestFail(\"timer duration\"); } }\n"
        "void check_elapsed_03() { if (TimerGetElapsed(gv_once) < 0.299 || TimerGetElapsed(gv_once) > 0.301 || TimerGetRemaining(gv_once) != 0.0) { TestFail(\"timer elapsed 0.3\"); } }\n"
        "void pause_once() { TimerPause(gv_once, true); if (!TimerIsPaused(gv_once)) { TestFail(\"timer pause\"); } }\n"
        "void resume_once() { TimerPause(gv_once, false); }\n"
        "void restart_once() { TimerRestart(gv_once); }\n"));
    jass_callbyname(s.j, "main", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "bad_mod", false);
    T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j, "bad_fixed", false);
    T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    galaxy_tick(s.j); jass_callbyname(s.j, "check_elapsed_01", false); jass_callbyname(s.j, "check_infinite", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "pause_once", false);
    galaxy_tick(s.j); galaxy_tick(s.j);
    jass_callbyname(s.j, "check_elapsed_01", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    /* A paused timer keeps its elapsed value while the periodic timer continues. */
    jass_callbyname(s.j, "resume_once", false); galaxy_tick(s.j); galaxy_tick(s.j);
    jass_callbyname(s.j, "check_elapsed_03", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "restart_once", false);
    galaxy_tick(s.j); jass_callbyname(s.j, "check_elapsed_01", false); jass_callbyname(s.j, "check", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset();
    jass_callbyname(s.j, "main", false);
    galaxy_tick(s.j); galaxy_tick(s.j);
    jass_callbyname(s.j, "check_reset", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}
