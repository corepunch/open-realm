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
