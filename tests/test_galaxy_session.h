static int32_t sc2_test_session_unit_color[3];
static int sc2_test_session_owner(void *unit) { return (int)(uintptr_t)unit; }
static void sc2_test_session_set_unit_color(void *unit, int index) {
    uintptr_t n=(uintptr_t)unit;
    if(n<3) sc2_test_session_unit_color[n]=index;
}

TEST(galaxy, player_session_color_and_status_follow_runtime_state) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_use_natives();
    sc2_players[1].active=true;
    sc2_gunits[0]=(void *)(uintptr_t)1; sc2_gunits[1]=(void *)(uintptr_t)2; sc2_gunit_n=2;
    sc2_galaxy_unit_owner=sc2_test_session_owner; sc2_galaxy_unit_team_color=sc2_test_session_set_unit_color;
    memset(sc2_test_session_unit_color,0,sizeof(sc2_test_session_unit_color));
    T_ASSERT(gal_run(&s,
        "native int PlayerStatus(int player); native void PlayerSetColorIndex(int player,int index,bool changeUnits); native int PlayerGetColorIndex(int player,bool inDefault);\n"
        "native void TestFail(string message); void bad(){PlayerSetColorIndex(1,31,false);}\n"
        "void bad_default(){PlayerGetColorIndex(1,true);}\n"
        "void main(){\n"
        " if(PlayerStatus(1)!=1 || PlayerStatus(2)!=0) { TestFail(\"status\"); }\n"
        " PlayerSetColorIndex(1,7,true); if(PlayerGetColorIndex(1,false)!=7) { TestFail(\"color\"); } }"));
    T_EQ(sc2_test_session_unit_color[1],7);
    T_EQ(sc2_test_session_unit_color[2],0);
    jass_callbyname(s.j,"main",false);
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j,"bad",false);
    T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j,"bad_default",false);
    T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    int32_t color=-1; T_ASSERT(jass_globalinteger(s.j,"missing",&color)==false);
    gal_destroy(&s); galaxy_reset(); sc2_galaxy_unit_owner=NULL; sc2_galaxy_unit_team_color=NULL;
}

TEST(galaxy, session_context_exposes_configured_facts_and_resets_to_offline_defaults) {
    gal_state_t s=gal_new(); galaxy_reset(); gal_use_natives();
    sc2GalaxySessionContext_t context={.test_config_type=3,.test_map=true,.test_map_auto=false,
        .examinable=true,.online=true,.transition_map=true,.blizzard_map=true,.data_fully_downloaded_players=1u<<1};
    galaxy_set_session_context(&context);
    T_ASSERT(gal_run(&s,
        "native int GameTestConfigType(); native bool GameIsTestMap(bool auto); native bool GameIsExaminable(); native bool GameIsOnline();\n"
        "native bool GameIsTransitionMap(); native bool GameMapIsBlizzard(); native bool GameDataIsFullyDownloaded(int player);\n"
        "native void TestFail(string msg);\n"
        "void main(){if(GameTestConfigType()!=3||!GameIsTestMap(false)||GameIsTestMap(true)||!GameIsExaminable()||!GameIsOnline()||!GameIsTransitionMap()||!GameMapIsBlizzard()||!GameDataIsFullyDownloaded(1)||GameDataIsFullyDownloaded(2)){TestFail(\"session context\");}}"));
    galaxy_reset();
    T_ASSERT(gal_run(&s,
        "native int GameTestConfigType(); native bool GameIsOnline(); native bool GameIsTestMap(bool auto); native void TestFail(string msg); void main(){if(GameTestConfigType()!=0||GameIsOnline()||GameIsTestMap(false)){TestFail(\"session reset\");}}"));
    galaxy_reset(); gal_destroy(&s);
}

TEST(galaxy, campaign_progress_is_player_scoped_persistent_and_mode_gated) {
    gal_state_t s=gal_new(); char const *previous=getenv("SC2_BANK_DIR"); char saved[1024]; bool had_previous=previous!=NULL;
    if(previous) strlcpy(saved,previous,sizeof(saved));
    char const *dir=Test_TempPath(""); T_ASSERT(dir!=NULL); T_ASSERT(setenv("SC2_BANK_DIR",dir,1)==0);
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "const int c_maxPlayers=2; native playergroup PlayerGroupAll(); native playergroup PlayerGroupSingle(int p);\n"
        "native void CampaignMode(playergroup p,bool enabled); native void StoryMode(playergroup p,bool enabled);\n"
        "native void CampaignProgressEnableCampaignSaves(playergroup p,bool enabled); native void CampaignProgressEnableCampaignCompletedSaves(playergroup p,bool enabled);\n"
        "native void CampaignProgressSetCampaignFinished(playergroup p,string c,bool finished); native void CampaignProgressSetTutorialFinished(playergroup p,string c,bool finished);\n"
        "native void CampaignProgressSetText(playergroup p,string c,text value); native void CampaignProgressSetImageFilePath(playergroup p,string c,string value); native void CampaignProgressDeleteCampaignSave(playergroup p);\n"
        "native bank BankLoad(string name,int player); native bool BankValueGetAsFlag(bank b,string section,string key); native text BankValueGetAsText(bank b,string section,string key); native string BankValueGetAsString(bank b,string section,string key); native bool BankExists(string name,int player);\n"
        "void main(){playergroup zero=PlayerGroupSingle(0); playergroup one=PlayerGroupSingle(1); CampaignProgressEnableCampaignSaves(zero,false); CampaignProgressEnableCampaignCompletedSaves(zero,false); CampaignProgressSetCampaignFinished(zero,\"NoMode\",true);\n"
        "bank before=BankLoad(\"campaign-progress\",0); if(!BankValueGetAsFlag(before,\"NoMode\",\"campaignFinished\")||BankValueGetAsFlag(before,\"_session\",\"campaignSavesEnabled\")||BankValueGetAsFlag(before,\"_session\",\"completedSavesEnabled\")){TestFail(\"completion flag ignores save controls\");} CampaignMode(zero,true); StoryMode(one,true);\n"
        "CampaignProgressEnableCampaignSaves(PlayerGroupAll(),true); CampaignProgressEnableCampaignCompletedSaves(PlayerGroupAll(),true);\n"
        "CampaignProgressSetCampaignFinished(zero,\"LotV\",true); CampaignProgressSetTutorialFinished(zero,\"WingsOfLiberty\",true); CampaignProgressSetText(zero,\"LotV\",\"summary\"); CampaignProgressSetImageFilePath(one,\"LotV\",\"campaign.dds\");\n"
        "bank a=BankLoad(\"campaign-progress\",0); bank b=BankLoad(\"campaign-progress\",1); if(!BankValueGetAsFlag(a,\"LotV\",\"campaignFinished\")||!BankValueGetAsFlag(a,\"WingsOfLiberty\",\"tutorialFinished\")||BankValueGetAsText(a,\"LotV\",\"text\")!=\"summary\"||!BankValueGetAsFlag(a,\"NoMode\",\"campaignFinished\")||!BankValueGetAsFlag(a,\"_session\",\"campaignMode\")||!BankValueGetAsFlag(a,\"_session\",\"campaignSavesEnabled\")||!BankValueGetAsFlag(a,\"_session\",\"completedSavesEnabled\")||!BankValueGetAsFlag(b,\"_session\",\"storyMode\")||BankValueGetAsString(b,\"LotV\",\"image\")!=\"campaign.dds\"){TestFail(\"campaign bank values\");}}\n"
        "native void TestFail(string message); void invalid_player(){CampaignMode(PlayerGroupSingle(2),true);}"));
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j,"invalid_player",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    galaxy_reset();
    T_ASSERT(gal_run(&s,"native void CampaignMode(playergroup p,bool enabled); native void CampaignProgressEnableCampaignSaves(playergroup p,bool enabled); native void CampaignProgressSetText(playergroup p,string c,text value); native void CampaignProgressDeleteCampaignSave(playergroup p); native playergroup PlayerGroupAll(); native playergroup PlayerGroupSingle(int p); native bank BankLoad(string name,int player); native text BankValueGetAsText(bank b,string section,string key); native string BankValueGetAsString(bank b,string section,string key); native bool BankValueGetAsFlag(bank b,string section,string key); native bool BankExists(string name,int player); native void TestFail(string msg); void main(){bank old=BankLoad(\"campaign-progress\",0); bank other=BankLoad(\"campaign-progress\",1); if(!BankValueGetAsFlag(old,\"LotV\",\"campaignFinished\")||BankValueGetAsText(old,\"LotV\",\"text\")!=\"summary\"||BankValueGetAsString(other,\"LotV\",\"image\")!=\"campaign.dds\"){TestFail(\"campaign progress reload\");} playergroup zero=PlayerGroupSingle(0); playergroup one=PlayerGroupSingle(1); CampaignMode(zero,true); CampaignProgressEnableCampaignSaves(zero,true); CampaignProgressDeleteCampaignSave(zero); CampaignProgressSetText(zero,\"AfterDelete\",\"ok\"); bank b=BankLoad(\"campaign-progress\",0); if(!BankExists(\"campaign-progress\",0)||!BankValueGetAsFlag(b,\"_session\",\"campaignMode\")||BankValueGetAsText(b,\"AfterDelete\",\"text\")!=\"ok\"||!BankExists(\"campaign-progress\",1)){TestFail(\"delete keeps mode and future saves\");} CampaignProgressDeleteCampaignSave(one); if(BankExists(\"campaign-progress\",1)){TestFail(\"campaign progress deletion\");}}"));
    T_ASSERT(!jass_rterror_pending(s.j));
    gal_destroy(&s); galaxy_reset();
    if(had_previous) T_ASSERT(setenv("SC2_BANK_DIR",saved,1)==0); else unsetenv("SC2_BANK_DIR");
}
