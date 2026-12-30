/* Galaxy SoundLink and duration-query natives. */
static int32_t test_sound_length_calls;
static float test_galaxy_sound_length(cstring_t sound_id, int asset) {
    test_sound_length_calls++;
    if (!sound_id || !*sound_id || asset < -1) return 0.0f;
    return (float)(strlen(sound_id) + (asset < 0 ? 1 : asset + 1));
}

TEST(galaxy, vm_sound_links_and_length_queries) {
    gal_state_t s = gal_new();
    galaxy_reset(); gal_use_natives();
    sc2_galaxy_sound_length = test_galaxy_sound_length;
    test_sound_length_calls = 0;
    int ok = gal_run(&s,
        "native void TestFail(string msg);\n"
        "native soundlink SoundLink(string id, int asset);\n"
        "native string SoundLinkId(soundlink link); native int SoundLinkAsset(soundlink link);\n"
        "native void SoundLengthQuery(soundlink link); native void SoundLengthQueryWait();\n"
        "native fixed SoundLengthSync(soundlink link);\n"
        "void main() { soundlink a=SoundLink(\"Probe\",2); soundlink b=SoundLink(\"Other\",-1);\n"
        " if (SoundLinkId(a)!=\"Probe\" || SoundLinkAsset(a)!=2) { TestFail(\"link getters\"); }\n"
        " SoundLengthQuery(a); SoundLengthQuery(b); SoundLengthQueryWait();\n"
        " if (SoundLengthSync(a)!=8.0 || SoundLengthSync(b)!=6.0) { TestFail(\"query wait duration\"); }\n"
        " SoundLengthQuery(a); SoundLengthQueryWait(); if (SoundLengthSync(a)!=8.0) { TestFail(\"repeat query\"); }\n"
        "}");
    T_ASSERT(ok);
    if (ok) {
        T_ASSERT(!jass_rterror_pending(s.j));
        T_EQ(test_sound_length_calls, 3);
    }
    sc2_galaxy_sound_length = NULL;
    gal_destroy(&s); galaxy_reset();
}
