TEST(galaxy, trigger_lifecycle_queries_and_unitref_variable) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TestFail(string msg);\n"
        "native trigger TriggerCreate(string name);\n"
        "native trigger TriggerFind(string name);\n"
        "native string TriggerGetFunction(trigger t);\n"
        "native int TriggerGetEvalCount(trigger t);\n"
        "trigger gv_trig;\n"
        "void target(bool c, bool a) { }\n"
        "void main() { gv_trig = TriggerCreate(\"target\");\n"
        "if (TriggerGetEvalCount(gv_trig) != 0) TestFail(\"trigger eval count\"); }\n");
    if (!ran) fprintf(stderr, "trigger lifecycle: %s\n", s.errmsg);
    T_ASSERT(ran);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, trigger_evaluate_counts_and_finds_by_function) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TestFail(string msg); native trigger TriggerCreate(string name);\n"
        "native trigger TriggerFind(string name); native string TriggerGetFunction(trigger t);\n"
        "native bool TriggerEvaluate(trigger t); native int TriggerGetEvalCount(trigger t);\n"
        "native void TriggerResetCounts(trigger t); trigger gv_trig;\n"
        "bool probe(bool conds,bool actions) { return conds; }\n"
        "void main() { gv_trig=TriggerCreate(\"probe\");\n"
        "if (TriggerGetFunction(gv_trig)!=\"probe\") { TestFail(\"trigger function query\"); }\n"
        "if (TriggerFind(\"probe\")==null) { TestFail(\"trigger find query\"); }\n"
        "if (!TriggerEvaluate(gv_trig)) { TestFail(\"trigger evaluate result\"); }\n"
        "if (TriggerGetEvalCount(gv_trig)!=1) { TestFail(\"trigger eval count\"); }\n"
        "TriggerResetCounts(gv_trig); if (TriggerGetEvalCount(gv_trig)!=0) { TestFail(\"trigger reset count\"); } }\n");
    if (!ran) fprintf(stderr, "trigger evaluate: %s\n", s.errmsg);
    T_ASSERT(ran); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, trigger_wait_for_trigger_can_wait_until_actions_finish) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TestFail(string msg); native void Wait(fixed seconds,int clock);\n"
        "native trigger TriggerCreate(string name); native void TriggerExecute(trigger t,bool conds,bool wait);\n"
        "native void TriggerWaitForTrigger(trigger t,bool waitUntilDone); int gv_waited=0; int gv_target_done=0;\n"
        "trigger gv_waiter; trigger gv_target;\n"
        "bool wait_for_target(bool conds,bool actions) { TriggerWaitForTrigger(gv_target,true); gv_waited+=1; return true; }\n"
        "bool delayed_target(bool conds,bool actions) { Wait(0.0,0); gv_target_done+=1; return true; }\n"
        "void main() { gv_waiter=TriggerCreate(\"wait_for_target\"); gv_target=TriggerCreate(\"delayed_target\"); TriggerExecute(gv_waiter,false,false); }\n"
        "void start_target() { TriggerExecute(gv_target,false,false); }\n"
        "void check_pending() { if (gv_waited!=0) { TestFail(\"wait done resumed early\"); } }\n"
        "void check_done() { if (gv_waited!=1 || gv_target_done!=1) { TestFail(\"wait done values \"+IntToString(gv_waited)+\" \"+IntToString(gv_target_done)); } }\n");
    if (!ran) fprintf(stderr, "trigger wait: %s\n", s.errmsg);
    T_ASSERT(ran); galaxy_tick(s.j);
    jass_callbyname(s.j, "start_target", false); galaxy_tick(s.j);
    jass_callbyname(s.j, "check_pending", false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_tick(s.j); galaxy_tick(s.j); jass_callbyname(s.j, "check_done", false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, trigger_debug_type_file_rejects_unsafe_names) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TriggerDebugSetTypeFile(int type,string file);\n"
        "void main() { TriggerDebugSetTypeFile(1,\"../galaxy-bank-p0-existing\"); }\n");
    T_ASSERT(!ran);
    T_ASSERT(strstr(s.errmsg, "unsafe filename") != NULL);
    galaxy_reset();
    s.errmsg[0] = 0;
    ran = gal_run(&s,
        "native void TriggerDebugSetTypeFile(int type,string file);\n"
        "void main() { TriggerDebugSetTypeFile(1,\"GALAXY-BANK-p0-existing\"); }\n");
    T_ASSERT(!ran);
    T_ASSERT(strstr(s.errmsg, "unsafe filename") != NULL);
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, trigger_debug_output_reaches_game_ui_when_requested) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives(); test_game_msg_count = 0;
    T_ASSERT(gal_run(&s,
        "native void TriggerDebugOutput(int type,text inText,bool includeGameUI);\n"
        "native text StringToText(string text);\n"
        "void main() { TriggerDebugOutput(1,StringToText(\"galaxy-ui-debug\"),true);\n"
        "TriggerDebugOutput(1,StringToText(\"console-only\"),false); }\n"));
    T_EQ(test_game_msg_count, 32);
    T_ASSERT(!strcmp(test_game_msg, "galaxy-ui-debug"));
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, unitref_from_variable_tracks_later_assignment) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_ent_reset(); gal_ent_bind(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "native void TestFail(string msg);\n"
        "native unitgroup UnitCreate(int count, string type, int flags, int player, point where, fixed angle);\n"
        "native unit UnitLastCreated(); native point Point(fixed x, fixed y);\n"
        "native int UnitGetOwner(unit u); native unitref UnitRefFromVariable(string name);\n"
        "native unit UnitRefToUnit(unitref ref);\n"
        "unit gv_unit; unit[4] gv_units; unitref gv_ref; int gv_owner;\n"
        "void main() { gv_ref = UnitRefFromVariable(\"gv_unit\");\n"
        "UnitCreate(1,\"Marine\",0,2,Point(1.0,1.0),0.0); gv_unit = UnitLastCreated();\n"
        "gv_owner = UnitGetOwner(UnitRefToUnit(gv_ref)); if (gv_owner != 2) { TestFail(\"unitref scalar global\"); }\n"
        "gv_ref = UnitRefFromVariable(\"gv_units[2]\"); UnitCreate(1,\"Marine\",0,7,Point(2.0,2.0),0.0); gv_units[2] = UnitLastCreated();\n"
        "if (UnitGetOwner(UnitRefToUnit(gv_ref)) != 7) { TestFail(\"unitref array assignment\"); }\n"
        "UnitCreate(1,\"Marine\",0,8,Point(3.0,3.0),0.0); gv_units[2] = UnitLastCreated();\n"
        "if (UnitGetOwner(UnitRefToUnit(gv_ref)) != 8) { TestFail(\"unitref array reassign\"); } }\n"));
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_ent_reset(); gal_destroy(&s);
}

TEST(galaxy, unitref_from_variable_resolves_constant_expression_arrays) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_ent_reset(); gal_ent_bind(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "native unitref UnitRefFromVariable(string name); native unitgroup UnitCreate(int count,string type,int flags,int player,point where,fixed angle);\n"
        "native unit UnitLastCreated(); native unit UnitRefToUnit(unitref ref); native point Point(fixed x,fixed y); native int UnitGetOwner(unit u);\n"
        "native void TestFail(string msg); const int gv_count=3; unit[gv_count + 1] gv_units;\n"
        "void main(){ unitref ref=UnitRefFromVariable(\"gv_units[2]\"); UnitCreate(1,\"Marine\",0,6,Point(1.0,1.0),0.0); gv_units[2]=UnitLastCreated(); if(UnitGetOwner(UnitRefToUnit(ref))!=6){TestFail(\"constant expression array unitref\");} }"));
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_ent_reset(); gal_destroy(&s);

    s=gal_new(); galaxy_reset(); gal_use_natives();
    T_ASSERT(!gal_run(&s,"native unitref UnitRefFromVariable(string name); void main(){UnitRefFromVariable(\"gv_missing_unit\");}"));
    T_STREQ(s.errmsg,"UnitRefFromVariable requires an existing unit variable 'gv_missing_unit'");
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, unitref_resolves_live_struct_fields_with_array_indexes) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_ent_reset(); gal_ent_bind(); gal_use_natives();
    bool ran=gal_run(&s,
        "struct UnitHolder { unit lv_unit; unit[4] lv_units; unit[2][3] lv_matrix; int lv_score; }\n"
        "UnitHolder[3] gv_items; UnitHolder gv_holder;\n"
        "native unitref UnitRefFromVariable(string name); native unit UnitCreate(int count,string type,int flags,int player,point where,fixed angle);\n"
        "native unit UnitLastCreated(); native unit UnitRefToUnit(unitref ref); native point Point(fixed x,fixed y);\n"
        "native int UnitGetOwner(unit u); native void TestFail(string msg);\n"
        "void main(){ unitref a=UnitRefFromVariable(\"gv_items[1].lv_unit\"); unitref b=UnitRefFromVariable(\"gv_holder.lv_units[2]\"); unitref c=UnitRefFromVariable(\"gv_holder.lv_matrix[1][2]\");\n"
        "UnitCreate(1,\"Marine\",0,4,Point(1.0,1.0),0.0); gv_items[1].lv_unit=UnitLastCreated();\n"
        "UnitCreate(1,\"Marine\",0,6,Point(2.0,2.0),0.0); gv_holder.lv_units[2]=UnitLastCreated();\n"
        "UnitCreate(1,\"Marine\",0,9,Point(2.5,2.5),0.0); gv_holder.lv_matrix[1][2]=UnitLastCreated();\n"
        "if(UnitGetOwner(UnitRefToUnit(c))!=9){TestFail(\"record multi array unitref\");}\n"
        "if(UnitGetOwner(UnitRefToUnit(a))!=4||UnitGetOwner(UnitRefToUnit(b))!=6){TestFail(\"struct unitref\");}\n"
        "UnitCreate(1,\"Marine\",0,8,Point(.5,.5),0.0); gv_items[1].lv_unit=UnitLastCreated();\n"
        "if(UnitGetOwner(UnitRefToUnit(a))!=8){TestFail(\"struct unitref reassignment\");}}\n"
        "void invalid_field(){UnitRefFromVariable(\"gv_items[1].not_a_field\");}\n"
        "void wrong_type(){UnitRefFromVariable(\"gv_items[1].lv_score\");}\n"
        "void invalid_index(){UnitRefFromVariable(\"gv_items[3].lv_unit\");}\n"
        "void missing_index(){UnitRefFromVariable(\"gv_items.lv_unit\");}\n");
    if(!ran) fprintf(stderr,"struct unitref: %s\n",s.errmsg);
    T_ASSERT(ran); jass_callbyname(s.j,"main",false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j,"invalid_field",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j,"wrong_type",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j,"invalid_index",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j,"missing_index",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    galaxy_reset(); gal_ent_reset(); gal_destroy(&s);
}

static bool galaxy_test_snapshot_io(void *context, void *data, uint32_t size) {
    (void)data; (void)size; (*(uint32_t *)context)++; return true;
}
TEST(galaxy, galaxy_record_assignment_copies_nested_instances_and_arrays) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_use_natives();
    bool ran=gal_run(&s,
        "struct Leaf { int value; } struct Box { Leaf inner; Leaf[2] items; } Box a; Box b;\n"
        "native void TestFail(string msg);\n"
        "void main(){b.inner.value=11; b.items[1].value=21; a.inner.value=5; a.items[1].value=6; a=b;\n"
        "a.inner.value=12; a.items[1].value=22; if(b.inner.value!=11||b.items[1].value!=21||a.inner.value!=12||a.items[1].value!=22){TestFail(\"nested record copy independence\");}}\n");
    if(!ran) fprintf(stderr,"record copy: %s\n",s.errmsg);
    T_ASSERT(ran); T_ASSERT(!jass_rterror_pending(s.j));
    uint32_t transfers=0; jassSnapshot_t snapshot={.context=&transfers,.transfer=galaxy_test_snapshot_io};
    T_ASSERT(!jass_writesnapshot(s.j,&snapshot)); T_ASSERT(transfers>0);
    galaxy_reset(); gal_destroy(&s);
}


TEST(galaxy, unitref_variable_event_filter_tracks_later_assignment) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_ent_reset(); gal_ent_bind(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TestFail(string msg); native trigger TriggerCreate(string name);\n"
        "native unitref UnitRefFromVariable(string name); native void TriggerAddEventUnitDied(trigger t, unitref u);\n"
        "native unitgroup UnitCreate(int count,string type,int flags,int player,point where,fixed angle);\n"
        "native unit UnitLastCreated(); native point Point(fixed x,fixed y); native void UnitKill(unit u);\n"
        "unit gv_watch; int gv_deaths=0;\n"
        "bool watch_died(bool conds,bool actions) { gv_deaths+=1; return true; }\n"
        "void main() { unitref watch=UnitRefFromVariable(\"gv_watch\");\n"
        "TriggerAddEventUnitDied(TriggerCreate(\"watch_died\"),watch);\n"
        "UnitCreate(1,\"Marine\",0,2,Point(1.0,1.0),0.0); gv_watch=UnitLastCreated(); UnitKill(gv_watch);\n"
        "if (gv_deaths!=1) { TestFail(\"dynamic unitref event filter\"); } }\n");
    if (!ran) fprintf(stderr, "unitref event filter: %s\n", s.errmsg);
    T_ASSERT(ran); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_ent_reset(); gal_destroy(&s);
}

TEST(galaxy, null_unit_variable_event_filter_can_be_invalid_without_changing_null_wildcards) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_ent_reset(); gal_ent_bind(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "native void TestFail(string msg); native trigger TriggerCreate(string name);\n"
        "native unitref UnitRefFromVariable(string name); native unitref UnitRefFromUnit(unit u); native void UnitEventSetNullVariableInvalid(bool value);\n"
        "native void TriggerAddEventUnitDied(trigger t,unitref u); native unitgroup UnitCreate(int count,string type,int flags,int player,point where,fixed angle);\n"
        "native unit UnitLastCreated(); native point Point(fixed x,fixed y); native void UnitKill(unit u);\n"
        "unit gv_watch; int gv_varDeaths=0; int gv_anyDeaths=0;\n"
        "bool watch_var(bool conds,bool actions){gv_varDeaths+=1;return true;} bool watch_any(bool conds,bool actions){gv_anyDeaths+=1;return true;}\n"
        "void main(){UnitEventSetNullVariableInvalid(true); TriggerAddEventUnitDied(TriggerCreate(\"watch_var\"),UnitRefFromVariable(\"gv_watch\")); TriggerAddEventUnitDied(TriggerCreate(\"watch_any\"),UnitRefFromUnit(null));\n"
        "UnitCreate(1,\"Marine\",0,2,Point(1.0,1.0),0.0); UnitKill(UnitLastCreated()); if(gv_varDeaths!=0||gv_anyDeaths!=1){TestFail(\"null variable vs explicit null wildcard\");}\n"
        "UnitEventSetNullVariableInvalid(false); UnitCreate(1,\"Marine\",0,2,Point(2.0,2.0),0.0); UnitKill(UnitLastCreated()); if(gv_varDeaths!=1){TestFail(\"default null variable wildcard\");}}"));
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_ent_reset(); gal_destroy(&s);
}

TEST(galaxy, spatial_unitref_filter_tracks_reassigned_global) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_ent_reset(); gal_ent_bind(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "native void TestFail(string msg); native trigger TriggerCreate(string name); native unitref UnitRefFromVariable(string name);\n"
        "native void TriggerAddEventUnitRangePoint(trigger t,unitref u,point p,fixed distance,bool state); native unitgroup UnitCreate(int count,string type,int flags,int player,point where,fixed angle);\n"
        "native unit UnitLastCreated(); native point Point(fixed x,fixed y); native void UnitSetPosition(unit u,point p,bool blend);\n"
        "unit gv_filter; int gv_hits=0; bool watch(bool conds,bool actions){gv_hits+=1;return true;}\n"
        "void main(){unit a; unit b; trigger t=TriggerCreate(\"watch\"); UnitCreate(1,\"Marine\",0,2,Point(5.0,0.0),0.0); a=UnitLastCreated(); UnitCreate(1,\"Marine\",0,2,Point(5.0,0.0),0.0); b=UnitLastCreated();\n"
        "gv_filter=a; TriggerAddEventUnitRangePoint(t,UnitRefFromVariable(\"gv_filter\"),Point(0.0,0.0),1.0,true); gv_filter=b;\n"
        "UnitSetPosition(a,Point(0.0,0.0),false); if(gv_hits!=0){TestFail(\"spatial filter retained stale unit\");}\n"
        "UnitSetPosition(b,Point(0.0,0.0),false); if(gv_hits!=1){TestFail(\"spatial filter did not resolve reassigned unit\");}}"));
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_ent_reset(); gal_destroy(&s);
}

TEST(galaxy, trigger_queue_and_stop_manage_coroutines) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TestFail(string msg); native void Wait(fixed seconds, int clock);\n"
        "native trigger TriggerCreate(string name); native void TriggerExecute(trigger t, bool conds, bool wait);\n"
        "native int TriggerActiveCount(trigger t); native void TriggerStop(trigger t);\n"
        "native void TriggerQueuePause(bool pause); native bool TriggerQueueIsEmpty();\n"
        "native void TriggerQueueClear(int activeOption);\n"
        "int gv_done = 0; trigger gv_trig;\n"
        "native void TriggerQueueEnter(); native void TriggerQueueExit();\n"
        "bool sleepy(bool conds, bool actions) { TriggerQueueEnter(); Wait(10.0,0); TriggerQueueExit(); gv_done += 1; return true; }\n"
        "void main() { gv_trig=TriggerCreate(\"sleepy\"); TriggerQueuePause(true); TriggerExecute(gv_trig,false,false); }\n"
        "void check_pending() { if (TriggerQueueIsEmpty() || TriggerActiveCount(gv_trig)!=1) { TestFail(\"paused enter pending\"); } }\n"
        "void clear() { TriggerQueueClear(1); }\n"
        "void check() { if (TriggerActiveCount(gv_trig)!=0 || gv_done!=0) { TestFail(\"stop coroutine\"); } }\n");
    if (!ran) fprintf(stderr, "trigger queue: %s\n", s.errmsg);
    T_ASSERT(ran);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "check_pending", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "clear", false); galaxy_tick(s.j); jass_callbyname(s.j, "check", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, trigger_queue_waiters_transfer_and_clear_is_scoped) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TestFail(string msg); native void Wait(fixed seconds, int clock);\n"
        "native trigger TriggerCreate(string name); native void TriggerExecute(trigger t, bool conds, bool wait);\n"
        "native int TriggerActiveCount(trigger t); native void TriggerStop(trigger t);\n"
        "native void TriggerQueueEnter(); native void TriggerQueueExit(); native void TriggerQueueClear(int option);\n"
        "int gv_a=0; int gv_b=0; trigger gv_a_trig; trigger gv_b_trig;\n"
        "bool hold_queue(bool conds,bool actions) { TriggerQueueEnter(); Wait(0.0,0); TriggerQueueExit(); gv_a+=1; return true; }\n"
        "bool wait_queue(bool conds,bool actions) { Wait(0.0,0); TriggerQueueEnter(); Wait(10.0,0); TriggerQueueExit(); gv_b+=1; return true; }\n"
        "void main() { gv_a_trig=TriggerCreate(\"hold_queue\"); gv_b_trig=TriggerCreate(\"wait_queue\");\n"
        "TriggerExecute(gv_a_trig,false,false); }\n"
        "void start_waiter() { TriggerExecute(gv_b_trig,false,false); }\n"
        "void detach_waiter() { TriggerQueueClear(1); }\n"
        "void stop_waiter() { TriggerStop(gv_b_trig); }\n"
        "void check_transfer() { if (TriggerActiveCount(gv_a_trig)!=0 || TriggerActiveCount(gv_b_trig)!=1 || gv_a!=1 || gv_b!=0) { TestFail(\"queue transfer \"+IntToString(TriggerActiveCount(gv_a_trig))+\" \"+IntToString(TriggerActiveCount(gv_b_trig))+\" \"+IntToString(gv_a)+\" \"+IntToString(gv_b)); } }\n"
        "void check_detach() { if (TriggerActiveCount(gv_b_trig)!=1 || gv_b!=0) { TestFail(\"clear remove \"+IntToString(TriggerActiveCount(gv_b_trig))+\" \"+IntToString(gv_b)); } }\n");
    if (!ran) fprintf(stderr, "trigger queue transfer: %s\n", s.errmsg);
    T_ASSERT(ran);
    jass_callbyname(s.j, "start_waiter", false); galaxy_tick(s.j); galaxy_tick(s.j);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "check_transfer", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "detach_waiter", false); jass_callbyname(s.j, "check_detach", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "stop_waiter", false); galaxy_tick(s.j);
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, trigger_queue_kill_preserves_unrelated_active_thread) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    bool ran = gal_run(&s,
        "native void TestFail(string msg); native void Wait(fixed seconds,int clock);\n"
        "native trigger TriggerCreate(string name); native void TriggerExecute(trigger t,bool conds,bool wait);\n"
        "native int TriggerActiveCount(trigger t); native void TriggerQueueEnter(); native void TriggerQueueExit();\n"
        "native void TriggerQueueClear(int option); native void TriggerStop(trigger t);\n"
        "trigger gv_owner; trigger gv_other; int gv_other_done=0;\n"
        "bool owner_thread(bool conds,bool actions) { TriggerQueueEnter(); Wait(10.0,0); TriggerQueueExit(); return true; }\n"
        "bool unrelated_thread(bool conds,bool actions) { Wait(10.0,0); gv_other_done+=1; return true; }\n"
        "void main() { gv_owner=TriggerCreate(\"owner_thread\"); gv_other=TriggerCreate(\"unrelated_thread\");\n"
        "TriggerExecute(gv_owner,false,false); TriggerExecute(gv_other,false,false); }\n"
        "void retain() { TriggerQueueClear(0); }\n"
        "void kill_queue() { TriggerQueueClear(2); }\n"
        "void check_owner() { if (TriggerActiveCount(gv_owner)!=1 || TriggerActiveCount(gv_other)!=1) { TestFail(\"retain active queue\"); } }\n"
        "void check_killed() { if (TriggerActiveCount(gv_owner)!=0 || TriggerActiveCount(gv_other)!=1 || gv_other_done!=0) { TestFail(\"kill only queue owner\"); } }\n"
        "void stop_other() { TriggerStop(gv_other); }\n");
    if (!ran) fprintf(stderr, "trigger queue scoped kill: %s\n", s.errmsg);
    T_ASSERT(ran); jass_callbyname(s.j, "retain", false); jass_callbyname(s.j, "check_owner", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "kill_queue", false); galaxy_tick(s.j); jass_callbyname(s.j, "check_killed", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "stop_other", false); galaxy_tick(s.j);
    galaxy_reset(); gal_destroy(&s);
}
