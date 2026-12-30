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

TEST(galaxy, timer_storage_grows_and_survives_callback_allocation) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "const int c_timeReal=1; native timer TimerCreate(); native void TimerStart(timer t,fixed d,bool repeat,int timeType); native fixed TimerGetRemaining(timer t); native fixed TimerGetDuration(timer t);\n"
        "native trigger TriggerCreate(string name); native void TriggerAddEventTimer(trigger t,timer which); native void TestFail(string msg); timer gv_timer; int gv_fired=0;\n"
        "bool on_expire(bool conditions,bool actions){int i=0; gv_fired=gv_fired+1; while(i<300){TimerCreate(); i=i+1;} TimerStart(gv_timer,1.0,false,c_timeReal); return true;}\n"
        "void main(){gv_timer=TimerCreate(); TriggerAddEventTimer(TriggerCreate(\"on_expire\"),gv_timer); TimerStart(gv_timer,0.01,false,c_timeReal);}\n"
        "void verify(){if(gv_fired!=1||TimerGetRemaining(gv_timer)<=0.9||TimerGetDuration(gv_timer)!=1.0){TestFail(\"timer callback allocation stability\");}}"));
    jass_callbyname(s.j,"main",false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_tick(s.j); jass_callbyname(s.j,"verify",false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, vm_pure_string_color_point_and_bitmask_values) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native string StringCase(string value, bool upper);\n"
        "native bool StringEqual(string left, string right, bool caseSensitive);\n"
        "native int StringCompare(string left, string right, bool caseSensitive);\n"
        "native int StringFind(string text, string find, bool caseSensitive);\n"
        "native bool StringContains(string text, string find, int location, bool caseSensitive);\n"
        "native string StringReplace(string text, string replace, int start, int end);\n"
        "native int StringToInt(string value);\n"
        "native int Color255FromFixed(fixed component);\n"
        "native color Color(fixed red, fixed green, fixed blue);\n"
        "native fixed ColorGetComponent(color value, int component);\n"
        "native point Point(fixed x, fixed y);\n"
        "native point PointInterpolate(point source, point dest, fixed fraction);\n"
        "native fixed PointGetX(point value);\n"
        "native fixed PointGetY(point value);\n"
        "native bitmask BitMaskMakeDefaultMask();\n"
        "native void BitMaskSetIndex(bitmask mask, int index, bool on);\n"
        "native bool BitMaskTrueIndex(bitmask mask, int index);\n"
        "native bool BitMaskFalseIndex(bitmask mask, int index);\n"
        "native bool BitMaskIsEqual(bitmask left, bitmask right);\n"
        "native void BitMaskReset(bitmask mask);\n"
        "native int BitMaskCountOnBits(bitmask mask);\n"
        "native void BitMaskAddBitMask(bitmask left, bitmask right);\n"
        "native void BitMaskAndBitMask(bitmask left, bitmask right);\n"
        "native void BitMaskOrBitMask(bitmask left, bitmask right);\n"
        "native void BitMaskXorBitMask(bitmask left, bitmask right);\n"
        "native void BitMaskInvert(bitmask mask);\n"
        "native void BitMaskLeftShift(bitmask mask, int count);\n"
        "native void BitMaskRightShift(bitmask mask, int count);\n"
        "native void TestFail(string message);\n"
        "void main() {\n"
        " if (StringCase(\"aBc\", true) != \"ABC\" || StringCase(\"aBc\", false) != \"abc\") { TestFail(\"case\"); }\n"
        " if (!StringEqual(\"A\", \"a\", false) || StringEqual(\"A\", \"a\", true) || StringCompare(\"abc\", \"abd\", true) != -1) { TestFail(\"compare\"); }\n"
        " if (StringFind(\"abcABC\", \"BC\", true) != 5 || StringFind(\"abcABC\", \"BC\", false) != 2 || StringFind(\"abc\", \"z\", true) != -1) { TestFail(\"find\"); }\n"
        " if (!StringContains(\"AlphaBeta\", \"alpha\", 0, false) || !StringContains(\"AlphaBeta\", \"BETA\", 1, false) || !StringContains(\"AlphaBeta\", \"haBe\", 2, true) || StringContains(\"AlphaBeta\", \"z\", 2, false)) { TestFail(\"contains\"); }\n"
        " if (StringReplace(\"abcdef\", \"X\", 2, 4) != \"aXef\" || StringToInt(\" -42 \") != -42 || Color255FromFixed(50.0) != 128) { TestFail(\"replace convert\"); }\n"
        "color c = Color(100.0, 50.0, 0.0); if (ColorGetComponent(c, 0) != 100.0 || ColorGetComponent(c, 1) < 50.0 || ColorGetComponent(c, 1) > 50.2) { TestFail(\"color component\"); }\n"
        "point p = PointInterpolate(Point(0.0, 10.0), Point(10.0, 30.0), 0.25); if (PointGetX(p) != 2.5 || PointGetY(p) != 15.0) { TestFail(\"point interpolation\"); }\n"
        "bitmask a = BitMaskMakeDefaultMask(); bitmask b = BitMaskMakeDefaultMask(); if (BitMaskCountOnBits(a) != 0 || !BitMaskFalseIndex(a, 127)) { TestFail(\"empty mask\"); }\n"
        "BitMaskSetIndex(a, 0, true); BitMaskSetIndex(a, 31, true); BitMaskSetIndex(a, 32, true); BitMaskSetIndex(a, 127, true); BitMaskSetIndex(b, 1, true); BitMaskSetIndex(b, 32, true);\n"
        "if (BitMaskCountOnBits(a) != 4 || !BitMaskTrueIndex(a, 32) || !BitMaskIsEqual(a, a)) { TestFail(\"mask set\"); }\n"
        "BitMaskAddBitMask(a, b); if (BitMaskCountOnBits(a) != 5) { TestFail(\"mask add\"); } BitMaskAndBitMask(a, b); if (BitMaskCountOnBits(a) != 2) { TestFail(\"mask and\"); }\n"
        "BitMaskXorBitMask(a, b); if (BitMaskCountOnBits(a) != 0) { TestFail(\"mask xor\"); } BitMaskSetIndex(a, 1, true); BitMaskOrBitMask(a, b); if (BitMaskCountOnBits(a) != 2) { TestFail(\"mask or\"); }\n"
        "BitMaskLeftShift(a, 126); if (!BitMaskTrueIndex(a, 127) || BitMaskCountOnBits(a) != 1) { TestFail(\"mask left shift\"); } BitMaskRightShift(a, 127); if (!BitMaskTrueIndex(a, 0)) { TestFail(\"mask right shift\"); }\n"
        "BitMaskInvert(b); if (BitMaskCountOnBits(b) != 126) { TestFail(\"mask invert\"); } BitMaskReset(b); if (BitMaskCountOnBits(b) != 0) { TestFail(\"mask reset\"); }\n"
        "}\n"));
    jass_callbyname(s.j, "main", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}
