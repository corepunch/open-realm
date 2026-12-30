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

TEST(galaxy, player_group_all_uses_declared_limit_and_event_any_sentinel) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "const int c_maxPlayers=16; const int c_playerAny=16; native playergroup PlayerGroupAll(); native playergroup PlayerGroupSingle(int player);\n"
        "native int PlayerGroupCount(playergroup g); native int PlayerGroupPlayer(playergroup g,int index);\n"
        "native bool PlayerGroupHasPlayer(playergroup g,int player); native void TestFail(string msg); native trigger TriggerCreate(string name);\n"
        "native void TriggerAddEventPlayerAllianceChange(trigger t,int player);\n"
        "void main(){playergroup g=PlayerGroupAll(); if(PlayerGroupCount(g)!=16||PlayerGroupPlayer(g,16)!=15||!PlayerGroupHasPlayer(g,15)){TestFail(\"all concrete players\");}}\n"
        "void wildcard(){TriggerAddEventPlayerAllianceChange(TriggerCreate(\"any\"),16);}\n"
        "void invalid_group(){PlayerGroupSingle(16);}"));
    jass_callbyname(s.j,"main",false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j,"wildcard",false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j,"invalid_group",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, visibility_revealer_is_player_scoped_updated_and_invalidated) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "const int c_maxPlayers=16; const int c_playerAny=16; const int c_visTypeMask=0; const int c_visTypeFog=1;\n"
        "native region RegionRect(fixed x1,fixed y1,fixed x2,fixed y2); native void RegionAddRect(region r,bool add,fixed x1,fixed y1,fixed x2,fixed y2);\n"
        "native point Point(fixed x,fixed y); native revealer VisRevealerCreate(int player,region area); native revealer VisRevealerLastCreated();\n"
        "native void VisRevealerDestroy(revealer r); native void VisRevealerEnable(revealer r,bool enable); native void VisRevealerUpdate(revealer r);\n"
        "native void VisRevealArea(int player,region area,fixed duration,bool checkCliffLevel); native void VisExploreArea(int player,region area,bool explored,bool checkCliffLevel);\n"
        "native bool VisIsVisibleForPlayer(int player,point pos); native void VisEnable(int visType,bool enable); native bool VisIsEnabled(int visType);\n"
        "native void TestFail(string msg); region gv_area; revealer gv_old;\n"
        "void main(){point inside=Point(5.0,5.0); point outside=Point(20.0,20.0); point unexplored=Point(35.0,35.0); gv_area=RegionRect(0.0,0.0,10.0,10.0);\n"
        "gv_old=VisRevealerCreate(1,gv_area); if(VisRevealerLastCreated()!=gv_old||!VisIsVisibleForPlayer(1,inside)||VisIsVisibleForPlayer(2,inside)){TestFail(\"initial revealer\");}\n"
        "VisRevealerEnable(gv_old,false); if(VisIsVisibleForPlayer(1,inside)){TestFail(\"disabled revealer\");}\n"
        "RegionAddRect(gv_area,true,15.0,15.0,25.0,25.0); VisRevealerUpdate(gv_old); VisRevealerEnable(gv_old,true);\n"
        "if(!VisIsVisibleForPlayer(1,outside)){TestFail(\"updated revealer\");} VisRevealerDestroy(gv_old); revealer newer=VisRevealerCreate(1,gv_area);\n"
        "if(newer==gv_old){TestFail(\"revealer generation changed on reuse\");} VisRevealerDestroy(newer);\n"
        "VisRevealArea(c_playerAny,gv_area,0.0,false); if(!VisIsVisibleForPlayer(2,outside)||VisRevealerLastCreated()!=null){TestFail(\"wildcard reveal or stale last created\");}\n"
        "region exploredArea=RegionRect(30.0,30.0,40.0,40.0); VisExploreArea(1,exploredArea,true,false); VisEnable(c_visTypeFog,false); if(!VisIsVisibleForPlayer(1,unexplored)){TestFail(\"explored without fog\");}\n"
        "VisEnable(c_visTypeFog,true); if(VisIsVisibleForPlayer(1,unexplored)||!VisIsEnabled(c_visTypeFog)){TestFail(\"exploration stays distinct\");}}\n"
        "void stale(){VisRevealerEnable(gv_old,true);} void invalidCliff(){VisRevealArea(1,gv_area,1.0,true);} void resetQuery(){if(VisIsVisibleForPlayer(1,Point(5.0,5.0))){TestFail(\"visibility reset\");}} "));
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j,"stale",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j,"invalidCliff",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    galaxy_reset(); jass_callbyname(s.j,"resetQuery",false); T_ASSERT(!jass_rterror_pending(s.j));
    gal_destroy(&s);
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
