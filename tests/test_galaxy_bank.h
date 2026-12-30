static uint32_t test_campaign_bank_count(int32_t player, int32_t campaign_index) {
    return player == 1 && campaign_index == 3 ? 2 : 0;
}
static bool test_campaign_bank_index_valid(int32_t campaign_index) { return campaign_index == 3; }
static cstring_t test_campaign_bank_name(int32_t player, int32_t campaign_index, uint32_t ordinal) {
    static cstring_t const names[] = { "campaign-slot-a", "campaign-slot-b" };
    return player == 1 && campaign_index == 3 && ordinal < 2 ? names[ordinal] : NULL;
}

TEST(galaxy, bank_player_scope_reload_and_malformed_rejection) {
    gal_state_t s = gal_new();
    char previous[1024];
    char const *old_dir = getenv("SC2_BANK_DIR");
    bool had_old_dir = old_dir != NULL;
    if (old_dir) strlcpy(previous, old_dir, sizeof(previous));
    char const *dir = Test_TempPath("");
    T_ASSERT(dir != NULL);
    T_ASSERT(setenv("SC2_BANK_DIR", dir, 1) == 0);
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,
        "native bool BankExists(string n,int p); native bank BankLoad(string n,int p); native void BankReload(bank b); native void BankWait(bank b); native void BankSave(bank b); native void BankRemove(bank b); native string BankName(bank b); native int BankPlayer(bank b);\n"
        "native void BankValueSetFromInt(bank b,string s,string k,int v); native int BankValueGetAsInt(bank b,string s,string k); native bool BankValueIsType(bank b,string s,string k,int t);\n"
        "native void BankValueSetFromFlag(bank b,string s,string k,bool v); native bool BankValueGetAsFlag(bank b,string s,string k);\n"
        "native void BankValueSetFromFixed(bank b,string s,string k,fixed v); native fixed BankValueGetAsFixed(bank b,string s,string k);\n"
        "native void BankValueSetFromString(bank b,string s,string k,string v); native string BankValueGetAsString(bank b,string s,string k);\n"
        "native void BankValueSetFromText(bank b,string s,string k,text v); native text BankValueGetAsText(bank b,string s,string k);\n"
        "native void BankValueSetFromPoint(bank b,string s,string k,point v); native point BankValueGetAsPoint(bank b,string s,string k); native point Point(float x,float y); native float PointGetX(point p); native float PointGetY(point p);\n"
        "native void BankSectionCreate(bank b,string s); native int BankSectionCount(bank b); native string BankSectionName(bank b,int i); native int BankKeyCount(bank b,string s); native string BankKeyName(bank b,string s,int i); native bool BankSectionExists(bank b,string s);\n"
        "bank b; void write_bank() {\n"
        " b=BankLoad(\"valid\",2); BankWait(b);\n"
        " BankValueSetFromInt(b,\"stats\",\"wins\",17); BankValueSetFromFlag(b,\"stats\",\"ranked\",true);\n"
        " BankValueSetFromFixed(b,\"stats\",\"ratio\",1.25); BankValueSetFromString(b,\"stats\",\"label\",\"A|B\");\n"
        " BankValueSetFromText(b,\"stats\",\"note\",\"hello\"); BankValueSetFromPoint(b,\"stats\",\"spawn\",Point(3.5,4.5));\n"
        " BankSectionCreate(b,\"empty\"); BankSave(b); }\n"
        "void read_bank() {\n"
        " if (!BankExists(\"valid\",2) || BankExists(\"valid\",3)) { TestFail(\"player scope\"); }\n"
        " b=BankLoad(\"valid\",2); BankWait(b);\n"
        " if (BankName(b)!=\"valid\" || BankPlayer(b)!=2 || BankValueGetAsInt(b,\"stats\",\"wins\")!=17) { TestFail(\"round trip\"); }\n"
        " if (!BankValueGetAsFlag(b,\"stats\",\"ranked\") || BankValueGetAsFixed(b,\"stats\",\"ratio\")!=1.25) { TestFail(\"fixed and flag values\"); }\n"
        " if (BankValueGetAsString(b,\"stats\",\"label\")!=\"A|B\" || BankValueGetAsText(b,\"stats\",\"note\")!=\"hello\") { TestFail(\"string and text values\"); }\n"
        " point p=BankValueGetAsPoint(b,\"stats\",\"spawn\"); if (PointGetX(p)!=3.5 || PointGetY(p)!=4.5) { TestFail(\"point value\"); }\n"
        " if (!BankValueIsType(b,\"stats\",\"wins\",2) || BankValueIsType(b,\"stats\",\"wins\",3) || BankSectionCount(b)!=2 || BankKeyCount(b,\"stats\")!=6 || BankKeyName(b,\"stats\",0)!=\"wins\" || BankSectionName(b,1)!=\"empty\" || !BankSectionExists(b,\"empty\")) { TestFail(\"typed enumeration\"); }\n"
        "}\n"
        "void bad_name() { BankLoad(\"../escape\",2); }\n"
        "void reload_bad() { BankReload(b); if (BankValueGetAsInt(b,\"stats\",\"wins\")!=17) { TestFail(\"reload preserved old values\"); } }\n"
        "void load_bad() { BankLoad(\"valid\",2); }\n"
        "void remove_and_reuse() { BankRemove(b); bank c=BankLoad(\"valid\",2); BankName(b); }\n"));
    jass_callbyname(s.j, "write_bank", false); T_ASSERT(!jass_rterror_pending(s.j));
    galaxy_reset(); jass_callbyname(s.j, "read_bank", false); T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j, "bad_name", false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    char path[1024]; snprintf(path, sizeof(path), "%s/galaxy-bank-p2-valid.bank", dir);
    FILE *f = fopen(path, "wb"); T_ASSERT(f != NULL);
    uint32_t bad_magic = 0; T_ASSERT(fwrite(&bad_magic, sizeof(bad_magic), 1, f) == 1); T_ASSERT(fclose(f) == 0);
    jass_callbyname(s.j, "load_bad", false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j, "reload_bad", false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    jass_callbyname(s.j, "remove_and_reuse", false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    gal_destroy(&s); galaxy_reset(); remove(path);
    if (had_old_dir) T_ASSERT(setenv("SC2_BANK_DIR", previous, 1) == 0); else unsetenv("SC2_BANK_DIR");
}

TEST(galaxy, bank_signature_option_is_request_state_not_crypto) {
    gal_state_t s=gal_new(); char previous[1024]; char const *old_dir=getenv("SC2_BANK_DIR"); bool had_old=old_dir!=NULL;
    if(old_dir)strlcpy(previous,old_dir,sizeof(previous));
    char const *dir=Test_TempPath(""); T_ASSERT(dir!=NULL); T_ASSERT(setenv("SC2_BANK_DIR",dir,1)==0);
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_run(&s,
        "const int c_bankOptionSignature=0; native bank BankLoad(string name,int player); native bool BankOptionGet(bank b,int option); native void BankOptionSet(bank b,int option,bool enabled); native void BankSave(bank b); native void BankReload(bank b); native void TestFail(string msg);\n"
        "void main(){bank b=BankLoad(\"options\",1); if(BankOptionGet(b,c_bankOptionSignature)){TestFail(\"default bank option\");} BankOptionSet(b,c_bankOptionSignature,true); if(!BankOptionGet(b,c_bankOptionSignature)){TestFail(\"enabled signature request\");} BankSave(b); BankReload(b); if(!BankOptionGet(b,c_bankOptionSignature)){TestFail(\"option request retained by handle\");} BankOptionSet(b,c_bankOptionSignature,false); if(BankOptionGet(b,c_bankOptionSignature)){TestFail(\"disabled signature request\");}} void bad(){BankOptionSet(BankLoad(\"options\",1),1,true);}"));
    T_ASSERT(!jass_rterror_pending(s.j));
    jass_callbyname(s.j,"bad",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    char path[1024]; snprintf(path,sizeof(path),"%s/galaxy-bank-p1-options.bank",dir); galaxy_reset(); gal_destroy(&s); remove(path);
    if(had_old)T_ASSERT(setenv("SC2_BANK_DIR",previous,1)==0);else unsetenv("SC2_BANK_DIR");
}

TEST(galaxy, bank_delete_campaign_uses_only_authored_names) {
    gal_state_t s=gal_new(); char previous[1024]; char const *old_dir=getenv("SC2_BANK_DIR"); bool had_old=old_dir!=NULL;
    if(old_dir)strlcpy(previous,old_dir,sizeof(previous));
    char const *dir=Test_TempPath(""); T_ASSERT(dir!=NULL); T_ASSERT(setenv("SC2_BANK_DIR",dir,1)==0);
    sc2GalaxyCampaignBankApi_t api={test_campaign_bank_index_valid,test_campaign_bank_count,test_campaign_bank_name}; galaxy_set_campaign_bank_api(&api);
    galaxy_reset(); gal_use_natives();
    T_ASSERT(gal_parse(&s,"native void BankDeleteCampaignBanks(int p,int i); native void TestFail(string s); void main(){BankDeleteCampaignBanks(1,3);} void bad(){BankDeleteCampaignBanks(1,99);}"));
    char path[1024];
    cstring_t names[]={"campaign-slot-a","campaign-slot-b","campaign-progress","unrelated"};
    for(size_t i=0;i<4;i++){snprintf(path,sizeof(path),"%s/galaxy-bank-p1-%s.bank",dir,names[i]);FILE *f=fopen(path,"wb");T_ASSERT(f!=NULL);T_ASSERT(fclose(f)==0);}
    jass_callbyname(s.j,"main",false); T_ASSERT(!jass_rterror_pending(s.j));
    for(size_t i=0;i<4;i++){snprintf(path,sizeof(path),"%s/galaxy-bank-p1-%s.bank",dir,names[i]);T_ASSERT((access(path,F_OK)==0)==(i>=2));}
    jass_callbyname(s.j,"bad",false); T_ASSERT(jass_rterror_pending(s.j)); jass_rterror_clear(s.j);
    gal_destroy(&s); galaxy_reset(); galaxy_set_campaign_bank_api(NULL);
    for(size_t i=2;i<4;i++){snprintf(path,sizeof(path),"%s/galaxy-bank-p1-%s.bank",dir,names[i]);remove(path);}
    if(had_old)T_ASSERT(setenv("SC2_BANK_DIR",previous,1)==0);else unsetenv("SC2_BANK_DIR");
}
