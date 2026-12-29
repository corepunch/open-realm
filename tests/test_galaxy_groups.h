TEST(galaxy, retail_unit_group_operations) {
    gal_entity_n=gal_changes=gal_foundation_moves=0;
    sc2_galaxy_on_unit_create=gal_foundation_create; sc2_galaxy_unit_state=gal_foundation_state;
    sc2_galaxy_unit_is_alive=gal_foundation_alive; sc2_galaxy_unit_location=gal_foundation_location;
    sc2_galaxy_unit_owner=gal_foundation_owner; sc2_galaxy_unit_changed=gal_foundation_changed;
    sc2_players[7].active=true; sc2_players[7].type=2;
    gal_foundation_run(
        "void main() { unitgroup made=UnitGroupEmpty(); unitgroup first=UnitCreate(1,\"Marine\",0,7,Point(2.0,4.0),0.0); unit a=UnitGroupUnit(first,1); unitgroup second=UnitCreate(1,\"Marine\",0,7,Point(6.0,8.0),0.0); unit b=UnitGroupUnit(second,1); unitgroup extra=UnitGroupEmpty(); unitgroup found; unitfilter f=UnitFilter(0,0,0,0); point center;"
        "UnitGroupAdd(made,a); UnitGroupAdd(made,b); UnitGroupAdd(extra,a); UnitGroupAddUnitGroup(extra,made); if (UnitGroupCount(extra,0)!=2) { TestFail(\"group union deduplicates\"); }"
        "UnitGroupRemoveUnitGroup(extra,made); if (UnitGroupCount(extra,0)!=0) { TestFail(\"group difference\"); } UnitGroupAddUnitGroup(extra,extra); UnitGroupRemoveUnitGroup(extra,extra); if (UnitGroupCount(extra,0)!=0) { TestFail(\"group self alias\"); }"
        "center=UnitGroupCenterOfGroup(made); if (PointGetX(center)!=4.0 || PointGetY(center)!=6.0 || UnitGroupClosestToPoint(made,Point(5.0,7.0))!=b) { TestFail(\"group spatial queries\"); }"
        "found=UnitGroupSearch(\"Marine\",7,Point(2.0,4.0),2.0,f,1); if (UnitGroupCount(found,0)!=1 || UnitCount(\"Marine\",7,null,f,0)!=2 || UnitCountAlliance(7,1,null,f,0)!=2) { TestFail(\"group search and counts\"); }"
        "UnitFilterSetState(f,3,2); if (UnitFilterGetState(f,3)!=2) { TestFail(\"filter state roundtrip\"); } UnitFilterSetState(f,3,0);"
        "UnitGroupPauseAll(made,true); if (!UnitTestState(a,9) || !UnitTestState(b,9)) { TestFail(\"pause group\"); } UnitGroupPauseAll(made,false); if (UnitTestState(a,9)) { TestFail(\"resume group\"); }"
        "if (UnitGetTag(a)<=0 || UnitGetTag(a)!=UnitGetTag(a) || UnitGetTag(a)==UnitGetTag(b) || UnitGroupCount(UnitGroupEmpty(),0)!=0 || UnitGroupCenterOfGroup(UnitGroupEmpty())!=null) { TestFail(\"tag and empty identities\"); } }");
    sc2_galaxy_on_unit_create=NULL; sc2_galaxy_unit_state=NULL; sc2_galaxy_unit_is_alive=NULL;
    sc2_galaxy_unit_location=NULL; sc2_galaxy_unit_owner=NULL; sc2_galaxy_unit_changed=NULL;
}

TEST(galaxy, runtime_unit_group_handle_is_not_map_group_id) {
    gal_state_t s=gal_new(); uint32_t decl_size=0;
    char *decl=gal_read_file("games/starcraft-2/tests/resources-src/TriggerLibs/natives.galaxy",&decl_size);
    size_t size=strlen(decl)+256; char *source=malloc(size);
    snprintf(source,size,"%s\nnative unitgroup UnitGroupFromId(int id); void invalid() { unitgroup runtime=UnitGroupEmpty(); UnitGroupFromId(1); }",decl);
    jass_sethost(&MAKE(jassHost_t,.MemAlloc=gal_alloc,.MemFree=gal_free,.ReadFile=gal_read_file,.natives=gal_assert_natives,.galaxy_natives=galaxy_get_natives()));
    galaxy_reset(); T_ASSERT(gal_parse(&s,source));
    jass_callbyname(s.j,"invalid",false);
    T_ASSERT(jass_rterror_pending(s.j));
    T_ASSERT(!strcmp(jass_rterror_message(s.j),"unimplemented native: UnitGroupFromId"));
    jass_rterror_clear(s.j);
    galaxy_reset(); gal_destroy(&s); free(source); free(decl);
}

static bool gal_foundation_moving;
static bool gal_foundation_is_moving(void *e) { (void)e; return gal_foundation_moving; }
TEST(galaxy, retail_unit_idle_wait_resumes_on_state_change) {
    gal_state_t s=gal_new(); uint32_t decl_size=0; char *decl=gal_read_file("games/starcraft-2/tests/resources-src/TriggerLibs/natives.galaxy",&decl_size);
    size_t size=strlen(decl)+3072; char *source=malloc(size);
    snprintf(source,size,"%s\n"
        "native void TestFail(string message); int done=0; int groupDone=0; unit a; unitgroup g; trigger t;\n"
        "bool wait_idle(bool testConds,bool runActions) { UnitWaitUntilIdle(a,true); done=done+1; return true; }\n"
        "bool wait_group(bool testConds,bool runActions) { UnitGroupWaitUntilIdle(g,2,true); groupDone=groupDone+1; return true; }\n"
        "void check_pending() { if (done!=0 || groupDone!=0) { TestFail(\"idle wait resumed early\"); } }\n"
        "void check_done() { if (done!=1 || groupDone!=1) { TestFail(\"idle wait did not resume once\"); } }\n"
        "void remove_first() { UnitGroupRemove(g,a); } void start_again() { TriggerExecute(t,false,false); }\n"
        "void main() { unitgroup made=UnitCreate(1,\"Marine\",0,7,Point(2.0,4.0),0.0);\n"
        "unitgroup more=UnitCreate(1,\"Marine\",0,7,Point(6.0,8.0),0.0); a=UnitGroupUnit(made,1);\n"
        "g=UnitGroupEmpty(); UnitGroupAdd(g,a); UnitGroupAddUnitGroup(g,more);\n"
        "t=TriggerCreate(\"wait_idle\"); trigger u=TriggerCreate(\"wait_group\");\n"
        "TriggerExecute(t,false,false); TriggerExecute(u,false,false); }",decl);
    jass_sethost(&MAKE(jassHost_t,.MemAlloc=gal_alloc,.MemFree=gal_free,.ReadFile=gal_read_file,.natives=gal_assert_natives,.galaxy_natives=galaxy_get_natives()));
    galaxy_reset(); gal_foundation_moving=true;
    sc2_galaxy_on_unit_create=gal_foundation_create; sc2_galaxy_unit_state=gal_foundation_state; sc2_galaxy_unit_is_alive=gal_foundation_alive; sc2_galaxy_unit_is_moving=gal_foundation_is_moving;
    T_ASSERT(gal_parse(&s,source)); T_ASSERT(jass_startcoroutinebyname(s.j,"main")!=NULL); jass_runevents(s.j);
    T_ASSERT(!jass_rterror_pending(s.j)); jass_callbyname(s.j,"check_pending",false);
    galaxy_tick(s.j); jass_callbyname(s.j,"check_pending",false);
    jass_callbyname(s.j,"remove_first",false);
    gal_foundation_moving=false; galaxy_tick(s.j); jass_callbyname(s.j,"check_done",false);
    T_ASSERT(!jass_rterror_pending(s.j));
    gal_foundation_moving=true; jass_callbyname(s.j,"start_again",false); galaxy_tick(s.j);
    galaxy_reset(); gal_destroy(&s); free(source); free(decl);
    sc2_galaxy_on_unit_create=NULL; sc2_galaxy_unit_state=NULL; sc2_galaxy_unit_is_alive=NULL; sc2_galaxy_unit_is_moving=NULL;
}
