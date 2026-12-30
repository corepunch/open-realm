TEST(galaxy, retail_int_loop_inclusive_empty_and_max_boundary) {
    gal_foundation_run(
        "int total=0; int seen=0;\n"
        "void main() { IntLoopBegin(2,4); while (!IntLoopDone()) { total += IntLoopCurrent(); seen += 1; IntLoopStep(); } IntLoopEnd();"
        "if (total != 9 || seen != 3) { TestFail(\"inclusive IntLoop bounds\"); }"
        "IntLoopBegin(4,2); if (!IntLoopDone()) { TestFail(\"empty IntLoop\"); } IntLoopEnd();"
        "IntLoopBegin(2147483646,2147483647); if (IntLoopCurrent()!=2147483646) { TestFail(\"IntLoop max start\"); } IntLoopStep();"
        "if (IntLoopDone() || IntLoopCurrent()!=2147483647) { TestFail(\"IntLoop max end\"); } IntLoopStep(); if (!IntLoopDone()) { TestFail(\"IntLoop max completion\"); } IntLoopEnd(); }\n");
}

TEST(galaxy, retail_datetime_epoch_and_calendar_conversions) {
    gal_foundation_run(
        "void main() { datetime epoch=IntToDateTime(0); datetime before=IntToDateTime(-1); datetime next=IntToDateTime(1);"
        "if (DateTimeToInt(epoch)!=0 || DateTimeToInt(before)!=-1 || !DateTimeIsBefore(before,epoch) || !DateTimeIsAfter(next,epoch)) { TestFail(\"datetime epoch order\"); }"
        "if (GetDateTimeYear(epoch)!=1970 || GetDateTimeMonth(epoch)!=1 || GetDateTimeDay(epoch)!=1 || GetDateTimeWeekday(epoch)!=4) { TestFail(\"datetime epoch calendar\"); }"
        "if (GetDateTimeYear(before)!=1969 || GetDateTimeMonth(before)!=12 || GetDateTimeDay(before)!=31 || GetDateTimeHour(before)!=23 || GetDateTimeMinute(before)!=59 || GetDateTimeSecond(before)!=59 || GetDateTimeWeekday(before)!=3) { TestFail(\"datetime negative epoch calendar\"); } }");
}

static int64_t gal_datetime_clock_value;
static int64_t gal_datetime_test_clock(void) { return gal_datetime_clock_value; }
TEST(galaxy, retail_datetime_wall_clock_and_initial_capture) {
    gal_state_t s = gal_new();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc=gal_alloc, .MemFree=gal_free,
        .ReadFile=gal_read_file, .natives=gal_assert_natives, .galaxy_natives=galaxy_get_natives()));
    galaxy_set_datetime_clock_source(gal_datetime_test_clock);
    galaxy_reset(); gal_datetime_clock_value = 1704067200;
    T_ASSERT(gal_parse(&s,
        "native void TestFail(string message); int initialEpoch=0;\n"
        "void InitMap() { datetime initial=InitialDateTimeGet(); initialEpoch=DateTimeToInt(initial); if (initialEpoch!=1704067200 || DateTimeToInt(CurrentDateTimeGet())!=initialEpoch) { TestFail(\"datetime startup capture\"); } }\n"
        "void check() { if (DateTimeToInt(InitialDateTimeGet())!=1704067200 || DateTimeToInt(CurrentDateTimeGet())!=1704067201) { TestFail(\"datetime live wall clock\"); } }\n"
        "void overflow() { datetime value=CurrentDateTimeGet(); }"));
    galaxy_start(s.j); T_ASSERT(!jass_rterror_pending(s.j));
    gal_datetime_clock_value = 1704067201;
    jass_callbyname(s.j, "check", false); T_ASSERT(!jass_rterror_pending(s.j));
    gal_datetime_clock_value = INT32_MAX + INT64_C(1);
    jass_callbyname(s.j, "overflow", false);
    T_ASSERT(jass_rterror_pending(s.j));
    T_STREQ(jass_rterror_message(s.j), "CurrentDateTimeGet epoch is outside the native integer range");
    galaxy_set_datetime_clock_source(NULL); galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, retail_scalar_conversion_math_and_formatting) {
    gal_foundation_run(
        "void main() { if (BoolToInt(false)!=0 || BoolToInt(true)!=1 || AbsI(-9)!=9 || FixedToInt(-1.9)!=-1 || IntToFixed(7)!=7.0) { TestFail(\"scalar conversions\"); }"
        "if (FixedToString(1.5,0)!=\"1\" || FixedToString(1.5,1)!=\"1.5\" || FixedToString(-0.000244140625,-1)!=\"-0.000244140625\") { TestFail(\"fixed precision formatting\"); }"
        "if (FixedToText(1.5,1)!=\"1.5\" || FixedToString(1.5,13)!=\"1.5\" || FormatDuration(150)!=\"2:30\" || FormatDuration(3661)!=\"1:01:01\" || FormatDuration(-90)!=\"-1:30\") { TestFail(\"text conversion formatting\"); }"
        "if (Floor(-1.2)!=-2.0 || Ceiling(-1.2)!=-1.0 || Trunc(-1.2)!=-1.0 || Round(1.5)!=2.0 || RoundI(-1.5)!=-2) { TestFail(\"rounding family\"); }"
        "if (Pow2(3.0)!=8.0 || Log2(8.0)!=3.0 || FloorI(-1.2)!=-2 || CeilingI(-1.2)!=-1 || TruncI(-1.2)!=-1 || SquareRootI(9.0)!=3 || Pow2I(3.0)!=8 || Log2I(8.0)!=3 || PowI(2.0,3.0)!=8) { TestFail(\"power and integer math\"); }"
        "if (AbsF(Sin(90.0)-1.0)>0.001 || AbsF(Cos(180.0)+1.0)>0.001 || AbsF(Tan(45.0)-1.0)>0.001 || AbsF(ASin(1.0)-90.0)>0.001 || AbsF(ACos(0.0)-90.0)>0.001 || AbsF(ATan(1.0)-45.0)>0.001 || AbsF(ATan2(1.0,0.0)-90.0)>0.001) { TestFail(\"degree trigonometry\"); } }");
}

TEST(galaxy, retail_same_family_loop_nesting_is_rejected) {
    gal_state_t s = gal_new(); uint32_t size = 0;
    char *decl = gal_read_file("games/starcraft-2/tests/resources-src/TriggerLibs/natives.galaxy", &size);
    size_t length = strlen(decl) + 768;
    char *source = malloc(length);
    snprintf(source, length, "%s\nnative void TestFail(string message); void bad() { IntLoopBegin(1,2); IntLoopBegin(3,4); }", decl);
    jass_sethost(&MAKE(jassHost_t, .MemAlloc=gal_alloc, .MemFree=gal_free,
        .ReadFile=gal_read_file, .natives=gal_assert_natives, .galaxy_natives=galaxy_get_natives()));
    galaxy_reset(); T_ASSERT(gal_parse(&s, source));
    jass_callbyname(s.j, "bad", false);
    T_ASSERT(jass_rterror_pending(s.j));
    T_STREQ(jass_rterror_message(s.j), "Nested IntLoop is not supported");
    galaxy_reset(); gal_destroy(&s); free(source); free(decl);
}

TEST(galaxy, retail_group_loop_same_family_nesting_is_rejected) {
    static cstring_t const nested[] = {
        "void bad() { playergroup p=PlayerGroupSingle(7); PlayerGroupLoopBegin(p); PlayerGroupLoopBegin(p); }",
        "void bad() { unitgroup g=UnitGroupEmpty(); UnitGroupLoopBegin(g); UnitGroupLoopBegin(g); }"
    };
    static cstring_t const expected[] = {
        "Nested PlayerGroupLoop is not supported", "Nested UnitGroupLoop is not supported"
    };
    for (int i = 0; i < 2; i++) {
        gal_state_t s = gal_new(); uint32_t size = 0;
        char *decl = gal_read_file("games/starcraft-2/tests/resources-src/TriggerLibs/natives.galaxy", &size);
        size_t length = strlen(decl) + strlen(nested[i]) + 128;
        char *source = malloc(length);
        snprintf(source, length, "%s\nnative void TestFail(string message); %s", decl, nested[i]);
        jass_sethost(&MAKE(jassHost_t, .MemAlloc=gal_alloc, .MemFree=gal_free,
            .ReadFile=gal_read_file, .natives=gal_assert_natives, .galaxy_natives=galaxy_get_natives()));
        galaxy_reset(); T_ASSERT(gal_parse(&s, source));
        jass_callbyname(s.j, "bad", false);
        T_ASSERT(jass_rterror_pending(s.j));
        T_STREQ(jass_rterror_message(s.j), expected[i]);
        galaxy_reset(); gal_destroy(&s); free(source); free(decl);
    }
}
