TEST(galaxy, vm_generic_event_local_datatable_payload) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native void DataTableSetInt(bool global, string name, int value);\n"
        "native int DataTableGetInt(bool global, string name);\n"
        "native string TriggerEventParamName(string eventName, string paramName);\n"
        "native void TriggerSendEvent(string name);\n"
        "native void TriggerAddEventGeneric(trigger t, string name);\n"
        "native trigger TriggerCreate(string name);\n"
        "native void TriggerDestroy(trigger t);\n"
        "native string EventGenericName();\n"
        "native void TestFail(string message);\n"
        "int seen=0;\n"
        "bool outer(bool testConds,bool runActions) { string k=TriggerEventParamName(\"outer\",\"x\"); if(EventGenericName()!=\"outer\" || DataTableGetInt(false,k)!=41) { TestFail(\"outer payload\"); } DataTableSetInt(false,k,99); DataTableSetInt(false,TriggerEventParamName(\"inner\",\"x\"),7); TriggerSendEvent(\"inner\"); if(DataTableGetInt(false,k)!=99) { TestFail(\"nested restore\"); } seen=seen+1; return true; }\n"
        "bool inner(bool testConds,bool runActions) { if(EventGenericName()!=\"inner\" || DataTableGetInt(false,TriggerEventParamName(\"inner\",\"x\"))!=7) { TestFail(\"inner payload\"); } seen=seen+10; return true; }\n"
        "bool observe(bool testConds,bool runActions) { if(DataTableGetInt(false,TriggerEventParamName(\"outer\",\"x\"))!=41) { TestFail(\"receiver isolation\"); } seen=seen+100; return true; }\n"
        "void main() { TriggerAddEventGeneric(TriggerCreate(\"outer\"),\"outer\"); TriggerAddEventGeneric(TriggerCreate(\"observe\"),\"outer\"); trigger dead=TriggerCreate(\"dead\"); TriggerAddEventGeneric(dead,\"outer\"); TriggerDestroy(dead); TriggerAddEventGeneric(TriggerCreate(\"inner\"),\"inner\"); DataTableSetInt(false,TriggerEventParamName(\"outer\",\"x\"),41); TriggerSendEvent(\"outer\"); if(seen!=111 || DataTableGetInt(false,TriggerEventParamName(\"outer\",\"x\"))!=41) { TestFail(\"sender table isolation\"); } }\n"));
    jass_callbyname(s.j, "main", false);
    T_ASSERT(!jass_rterror_pending(s.j)); gal_destroy(&s);
}

TEST(galaxy, vm_datatable_typed_storage) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native void DataTableSetInt(bool global, string name, int value);\n"
        "native int DataTableGetInt(bool global, string name);\n"
        "native void DataTableSetString(bool global, string name, string value);\n"
        "native string DataTableGetString(bool global, string name);\n"
        "native void DataTableSetPoint(bool global, string name, point value);\n"
        "native point DataTableGetPoint(bool global, string name);\n"
        "native point Point(fixed x, fixed y);\n"
        "native fixed PointGetX(point p);\n"
        "native bool DataTableValueExists(bool global, string name);\n"
        "native int DataTableValueType(bool global, string name);\n"
        "native int DataTableValueCount(bool global);\n"
        "native void DataTableValueRemove(bool global, string name);\n"
        "native void DataTableClear(bool global);\n"
        "void main() { DataTableSetInt(true, \"answer\", 42); DataTableSetString(true, \"text\", \"ok\"); DataTableSetInt(true, \"replace\", 5); DataTableSetString(true, \"replace\", \"new\"); DataTableSetPoint(true, \"point\", Point(3.0, 4.0)); DataTableSetInt(false, \"private\", 7); }\n"
        "void threadcheck() { if (DataTableValueExists(false, \"private\") || !DataTableValueExists(true, \"answer\")) { TestFail(\"datatable thread scope\"); } }\n"
        "void check() { if (DataTableGetInt(true, \"answer\") != 42 || DataTableGetString(true, \"text\") != \"ok\" || !DataTableValueExists(true, \"answer\") || DataTableValueType(true, \"answer\") != 17 || DataTableValueCount(true) != 4 || DataTableGetString(true, \"replace\") != \"new\" || DataTableGetInt(true, \"replace\") != 0 || DataTableValueType(true, \"replace\") != 31 || PointGetX(DataTableGetPoint(true, \"point\")) != 3.0) { TestFail(\"datatable\"); } DataTableValueRemove(true, \"answer\"); if (DataTableValueExists(true, \"answer\")) { TestFail(\"remove\"); } DataTableClear(true); if (DataTableValueCount(true) != 0) { TestFail(\"clear\"); } }\n"
        "void check_reset() { if (DataTableValueCount(true) != 0 || DataTableValueCount(false) != 0) { TestFail(\"reset\"); } }\n"));
    jass_callbyname(s.j, "main", false);
    jasscoroutine_t *co = jass_startcoroutinebyname(s.j, "threadcheck");
    T_ASSERT(co != NULL); jass_resume(s.j, co);
    jass_callbyname(s.j, "check", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); jass_callbyname(s.j, "check_reset", false);
    T_ASSERT(!jass_rterror_pending(s.j)); gal_destroy(&s);
}

#define SC2_DT_HANDLE_TEST(Name, Type, Id) \
    "native void DataTableSet" #Name "(bool global, string name, " #Type " value);\n" \
    "native " #Type " DataTableGet" #Name "(bool global, string name);\n" \
    "void set_" #Name "() { DataTableSet" #Name "(true, \"" #Name "\", null); }\n" \
    "void check_" #Name "() { if (DataTableValueType(true, \"" #Name "\") != " #Id " || DataTableGet" #Name "(true, \"" #Name "\") != null) { TestFail(\"" #Name "\"); } }\n"
#define SC2_DT_INT_TEST(Name, Id, Value) \
    "native void DataTableSet" #Name "(bool global, string name, int value);\n" \
    "native int DataTableGet" #Name "(bool global, string name);\n" \
    "void set_" #Name "() { DataTableSet" #Name "(true, \"" #Name "\", " #Value "); }\n" \
    "void check_" #Name "() { if (DataTableValueType(true, \"" #Name "\") != " #Id " || DataTableGet" #Name "(true, \"" #Name "\") != " #Value ") { TestFail(\"" #Name "\"); } }\n"
#define SC2_DT_BOOL_TEST(Name, Id) \
    "native void DataTableSet" #Name "(bool global, string name, bool value);\n" \
    "native bool DataTableGet" #Name "(bool global, string name);\n" \
    "void set_" #Name "() { DataTableSet" #Name "(true, \"" #Name "\", true); }\n" \
    "void check_" #Name "() { if (DataTableValueType(true, \"" #Name "\") != " #Id " || !DataTableGet" #Name "(true, \"" #Name "\")) { TestFail(\"" #Name "\"); } }\n"
#define SC2_DT_BYTE_TEST \
    "native void DataTableSetByte(bool global, string name, byte value);\n" \
    "native byte DataTableGetByte(bool global, string name);\n" \
    "void set_Byte() { DataTableSetByte(true, \"Byte\", 9); }\n" \
    "void check_Byte() { if (DataTableValueType(true, \"Byte\") != 6 || DataTableGetByte(true, \"Byte\") != 9) { TestFail(\"Byte\"); } }\n"
#define SC2_DT_COLOR_TEST \
    "native color Color(fixed red, fixed green, fixed blue);\n" \
    "native void DataTableSetColor(bool global, string name, color value);\n" \
    "native color DataTableGetColor(bool global, string name);\n" \
    "void set_Color() { DataTableSetColor(true, \"Color\", Color(20.0, 40.0, 60.0)); }\n" \
    "void check_Color() { if (DataTableValueType(true, \"Color\") != 9 || DataTableGetColor(true, \"Color\") != Color(20.0, 40.0, 60.0)) { TestFail(\"Color\"); } }\n"
#define SC2_DT_FIXED_TEST \
    "native void DataTableSetFixed(bool global, string name, fixed value);\n" \
    "native fixed DataTableGetFixed(bool global, string name);\n" \
    "void set_Fixed() { DataTableSetFixed(true, \"Fixed\", 12.5); }\n" \
    "void check_Fixed() { if (DataTableValueType(true, \"Fixed\") != 15 || DataTableGetFixed(true, \"Fixed\") != 12.5) { TestFail(\"Fixed\"); } }\n"
#define SC2_DT_STRING_TEST(Name, Id, Value) \
    "native void DataTableSet" #Name "(bool global, string name, " #Value " value);\n" \
    "native " #Value " DataTableGet" #Name "(bool global, string name);\n" \
    "void set_" #Name "() { DataTableSet" #Name "(true, \"" #Name "\", \"roundtrip\"); }\n" \
    "void check_" #Name "() { if (DataTableValueType(true, \"" #Name "\") != " #Id " || DataTableGet" #Name "(true, \"" #Name "\") != \"roundtrip\") { TestFail(\"" #Name "\"); } }\n"
#define SC2_DT_RUN(Name) "set_" #Name "(); check_" #Name "();\n"

TEST(galaxy, vm_datatable_all_retail_types) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native int DataTableValueType(bool global, string name);\n"
        "native void TestFail(string message);\n"
        SC2_DT_HANDLE_TEST(AbilCmd, abilcmd, 0)
        SC2_DT_HANDLE_TEST(Actor, actor, 1)
        SC2_DT_HANDLE_TEST(ActorScope, actorscope, 2)
        SC2_DT_HANDLE_TEST(AIFilter, aifilter, 3)
        SC2_DT_HANDLE_TEST(Bank, bank, 4)
        SC2_DT_BOOL_TEST(Bool, 5)
        SC2_DT_BYTE_TEST
        SC2_DT_HANDLE_TEST(CameraInfo, camerainfo, 7)
        SC2_DT_INT_TEST(Cinematic, 8, 8)
        SC2_DT_COLOR_TEST
        SC2_DT_INT_TEST(Control, 10, 10)
        SC2_DT_INT_TEST(Conversation, 11, 11)
        SC2_DT_INT_TEST(Dialog, 13, 13)
        SC2_DT_HANDLE_TEST(Doodad, doodad, 14)
        SC2_DT_FIXED_TEST
        SC2_DT_HANDLE_TEST(GenericHandle, generichandle, 16)
        SC2_DT_INT_TEST(Int, 17, 17)
        SC2_DT_HANDLE_TEST(Marker, marker, 18)
        SC2_DT_INT_TEST(Objective, 19, 19)
        SC2_DT_HANDLE_TEST(Order, order, 20)
        SC2_DT_INT_TEST(Ping, 21, 21)
        SC2_DT_INT_TEST(Planet, 22, 22)
        SC2_DT_HANDLE_TEST(PlayerGroup, playergroup, 23)
        SC2_DT_HANDLE_TEST(Point, point, 24)
        SC2_DT_INT_TEST(Portrait, 25, 25)
        SC2_DT_HANDLE_TEST(Region, region, 26)
        SC2_DT_INT_TEST(Reply, 27, 27)
        SC2_DT_HANDLE_TEST(Revealer, revealer, 28)
        SC2_DT_HANDLE_TEST(Sound, sound, 29)
        SC2_DT_HANDLE_TEST(SoundLink, soundlink, 30)
        SC2_DT_STRING_TEST(String, 31, string)
        SC2_DT_STRING_TEST(Text, 32, text)
        SC2_DT_HANDLE_TEST(Timer, timer, 33)
        SC2_DT_INT_TEST(Transmission, 34, 34)
        SC2_DT_HANDLE_TEST(TransmissionSource, transmissionsource, 35)
        SC2_DT_HANDLE_TEST(Trigger, trigger, 36)
        SC2_DT_HANDLE_TEST(Unit, unit, 37)
        SC2_DT_HANDLE_TEST(UnitFilter, unitfilter, 38)
        SC2_DT_HANDLE_TEST(UnitGroup, unitgroup, 39)
        SC2_DT_HANDLE_TEST(UnitRef, unitref, 40)
        SC2_DT_HANDLE_TEST(Wave, wave, 41)
        SC2_DT_HANDLE_TEST(WaveInfo, waveinfo, 42)
        SC2_DT_HANDLE_TEST(WaveTarget, wavetarget, 43)
        "void main() { "
        SC2_DT_RUN(AbilCmd) SC2_DT_RUN(Actor) SC2_DT_RUN(ActorScope) SC2_DT_RUN(AIFilter) SC2_DT_RUN(Bank)
        SC2_DT_RUN(Bool) SC2_DT_RUN(Byte) SC2_DT_RUN(CameraInfo) SC2_DT_RUN(Cinematic) SC2_DT_RUN(Color)
        SC2_DT_RUN(Control) SC2_DT_RUN(Conversation) SC2_DT_RUN(Dialog) SC2_DT_RUN(Doodad) SC2_DT_RUN(Fixed)
        SC2_DT_RUN(GenericHandle) SC2_DT_RUN(Int) SC2_DT_RUN(Marker) SC2_DT_RUN(Objective) SC2_DT_RUN(Order)
        SC2_DT_RUN(Ping) SC2_DT_RUN(Planet) SC2_DT_RUN(PlayerGroup) SC2_DT_RUN(Point) SC2_DT_RUN(Portrait)
        SC2_DT_RUN(Region) SC2_DT_RUN(Reply) SC2_DT_RUN(Revealer) SC2_DT_RUN(Sound) SC2_DT_RUN(SoundLink)
        SC2_DT_RUN(String) SC2_DT_RUN(Text) SC2_DT_RUN(Timer) SC2_DT_RUN(Transmission) SC2_DT_RUN(TransmissionSource)
        SC2_DT_RUN(Trigger) SC2_DT_RUN(Unit) SC2_DT_RUN(UnitFilter) SC2_DT_RUN(UnitGroup) SC2_DT_RUN(UnitRef)
        SC2_DT_RUN(Wave) SC2_DT_RUN(WaveInfo) SC2_DT_RUN(WaveTarget) "}\n"));
    jass_callbyname(s.j, "main", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

#undef SC2_DT_HANDLE_TEST
#undef SC2_DT_INT_TEST
#undef SC2_DT_BOOL_TEST
#undef SC2_DT_BYTE_TEST
#undef SC2_DT_COLOR_TEST
#undef SC2_DT_FIXED_TEST
#undef SC2_DT_STRING_TEST
#undef SC2_DT_RUN
