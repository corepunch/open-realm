static jass_t *gal_eventcore_vm;
static uint32_t gal_emit_eventcore(jass_t *j) {
    (void)j;
    sc2GalaxyEvent_t e = { .player = 3 };
    e.data.trigger.unit = 17;
    e.data.trigger.value = 2;
    e.data.trigger.value2 = 3;
    galaxy_emit_event(gal_eventcore_vm, SC2_GALAXY_EVENT_TRIGGER_UNIT_CHANGE_OWNER, &e);
    e.data.trigger.value = 5;
    e.data.trigger.amount = 7.5f;
    snprintf(e.data.trigger.text, sizeof(e.data.trigger.text), "HealNova");
    galaxy_emit_event(gal_eventcore_vm, SC2_GALAXY_EVENT_TRIGGER_UNIT_HEALED, &e);
    e.data.trigger.value = 6;
    snprintf(e.data.trigger.text, sizeof(e.data.trigger.text), "IntroReady");
    galaxy_emit_event(gal_eventcore_vm, SC2_GALAXY_EVENT_TRIGGER_CUTSCENE_BOOKMARK, &e);
    return 0;
}
static jassModule_t gal_eventcore_natives[] = {
    { "TestEmitEventCore", gal_emit_eventcore },
    { "TestFail", gal_TestFail },
    { NULL, NULL },
};

TEST(galaxy, typed_core_event_registrations_filter_and_restore_payloads) {
    galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc=gal_alloc, .MemFree=gal_free, .ReadFile=gal_read_file,
        .natives=gal_eventcore_natives, .galaxy_natives=galaxy_get_natives()));
    gal_state_t s = { .j=jass_newstate() };
    gal_eventcore_vm = s.j;
    T_ASSERT(gal_run(&s,
        "native void TestFail(string message); native void TestEmitEventCore();\n"
        "native trigger TriggerCreate(string name); native void TriggerAddEventUnitChangeOwner(trigger t, unitref u);\n"
        "native void TriggerAddEventUnitHealed(trigger t, unitref u, int healType, string effect);\n"
        "native void TriggerAddEventCutsceneBookmarkFired(trigger t, int cutscene, string bookmark);\n"
        "native void TriggerAddEventConversationStateChanged(trigger t, string stateIndex); native void ConversationDataStateSetValue(string stateIndex,int value);\n"
        "native unit EventUnit(); native int EventUnitOwnerOld(); native int EventUnitOwnerNew();\n"
        "native int EventUnitHealVital(); native fixed EventUnitHealAmount(); native string EventUnitHealEffect();\n"
        "native int EventCutsceneId(); native string EventCutsceneBookmark();\n"
        "native string EventConversationState();\n"
        "int owners=0; int heals=0; int bookmarks=0; int states=0; int cutscene=0; int oldOwner=0; int newOwner=0; int vital=0; fixed amount=0.0; string effect=\"\"; string bookmark=\"\"; string stateID=\"\";\n"
        "void owner(){owners+=1; oldOwner=EventUnitOwnerOld(); newOwner=EventUnitOwnerNew();}\n"
        "void heal(){heals+=1; vital=EventUnitHealVital(); amount=EventUnitHealAmount(); effect=EventUnitHealEffect();}\n"
        "void bookmarkFired(){bookmarks+=1; cutscene=EventCutsceneId(); bookmark=EventCutsceneBookmark();}\n"
        "void stateChanged(){states+=1; stateID=EventConversationState();}\n"
        "void main(){TriggerAddEventUnitChangeOwner(TriggerCreate(\"owner\"), null); TriggerAddEventUnitHealed(TriggerCreate(\"heal\"), null, 5, \"HealNova\"); TriggerAddEventCutsceneBookmarkFired(TriggerCreate(\"bookmarkFired\"), 6, \"IntroReady\"); TriggerAddEventConversationStateChanged(TriggerCreate(\"stateChanged\"), \"mission\"); ConversationDataStateSetValue(\"mission\",1);}\n"
        "void verify(){if(owners!=1||oldOwner!=2||newOwner!=3||heals!=1||vital!=5||amount!=7.5||effect!=\"HealNova\"||bookmarks!=1||cutscene!=6||bookmark!=\"IntroReady\"||states!=1||stateID!=\"mission\"){TestFail(\"typed event payload\");}}\n"));
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "TestEmitEventCore", false);
    jass_callbyname(s.j, "verify", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s); gal_eventcore_vm = NULL;
}

TEST(galaxy, trigger_table_handles_more_than_512_live_triggers) {
    galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc=gal_alloc, .MemFree=gal_free, .ReadFile=gal_read_file,
        .natives=gal_eventcore_natives, .galaxy_natives=galaxy_get_natives()));
    gal_state_t s = { .j=jass_newstate() };
    T_ASSERT(gal_run(&s, "native trigger TriggerCreate(string name); void add(){TriggerCreate(\"noop\");} void main(){}\n"));
    for (int i=0; i<700; i++) jass_callbyname(s.j, "add", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, event_registration_rejects_null_trigger) {
    galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc=gal_alloc, .MemFree=gal_free, .ReadFile=gal_read_file,
        .natives=gal_eventcore_natives, .galaxy_natives=galaxy_get_natives()));
    gal_state_t s = { .j=jass_newstate() };
    T_ASSERT(!gal_run(&s,
        "native void TriggerAddEventUnitChangeOwner(trigger t, unitref u); void main(){TriggerAddEventUnitChangeOwner(null,null);}\n"));
    T_STREQ(s.errmsg, "Galaxy event needs a trigger");
    galaxy_reset(); gal_destroy(&s);
}
