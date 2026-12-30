/* Galaxy text formatting, externalization, and player message regressions. */
#include "games/starcraft-2/game/hud/text_tag_style.h"

static uint32_t test_text_tag_emit_count;
static int32_t test_text_tag_last_id;
static bool test_text_tag_last_remove;
static uint32_t test_text_tag_last_mask;
static uint32_t test_text_tag_last_generation, test_text_tag_lifetime;
static float test_text_tag_velocity_x, test_text_tag_velocity_y;
static bool test_text_tag_permanent;
static uint32_t test_text_tag_style_count;
static sc2TextTagStyleData_t test_text_tag_style;
bool SC2_HUD_EmitTextTag(int32_t id, uint32_t generation, bool remove, uint32_t visible_clients,
                         vec3_t origin, int32_t attached_entity, float height_offset,
                         cstring_t text, uint32_t rgba, int32_t font_size,
                         uint32_t lifetime_ms, uint32_t fade_start_ms,
                         float velocity_x, float velocity_y, bool permanent) {
    (void)origin; (void)attached_entity; (void)height_offset; (void)text;
    (void)rgba; (void)font_size; (void)fade_start_ms;
    test_text_tag_emit_count++; test_text_tag_last_id = id;
    test_text_tag_last_remove = remove; test_text_tag_last_mask = visible_clients;
    test_text_tag_last_generation = generation; test_text_tag_lifetime = lifetime_ms;
    test_text_tag_velocity_x = velocity_x; test_text_tag_velocity_y = velocity_y;
    test_text_tag_permanent = permanent;
    return id >= 0;
}
bool SC2_HUD_EmitTextTagStyle(int32_t id, uint32_t generation, sc2TextTagStyleData_t const *style) {
    (void)generation;
    if (id < 0 || !style) return false;
    test_text_tag_style = *style; test_text_tag_style_count++;
    return true;
}

TEST(galaxy, vm_text_externalization_formatting_and_replacement) {
    gal_state_t s = gal_new();
    galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native void TestFail(string msg);\n"
        "native text TextReplaceWord(text t, text word, text replace, int maxCount, bool caseSens);\n"
        "const int c_stringReplaceAll = -1; const bool c_stringCase = true;\n"
        "void main() {\n"
        "  if (TextReplaceWord(\"Marine marine\", \"marine\", \"Medic\", c_stringReplaceAll, false) != \"Medic Medic\") TestFail(\"replace word\");\n"
        "}");
    if (!ok) fprintf(stderr, "galaxy text format test: %s\n", s.errmsg);
    T_ASSERT(ok);
    gal_destroy(&s);
    galaxy_reset();
}

TEST(galaxy, vm_external_text_reads_game_strings) {
    gal_state_t s = gal_new(); galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native void TestFail(string msg); native text StringExternal(string key);\n"
        "void main() { if (StringExternal(\"Param/Value/TextTest\") != \"Localized text value\") TestFail(\"externalized text\"); }");
    if (!ok) fprintf(stderr, "galaxy external text test: %s\n", s.errmsg);
    T_ASSERT(ok); gal_destroy(&s); galaxy_reset();
}

TEST(galaxy, vm_time_format_supports_documented_tokens) {
    gal_state_t s = gal_new(); galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native void TestFail(string msg); native text TextTimeFormat(text format, int seconds);\n"
        "void main() { if (TextTimeFormat(\"<hour/>:<min2/>:<sec2/>\", 4138) != \"1:08:58\") TestFail(\"time format\"); }");
    if (!ok) fprintf(stderr, "galaxy time format test: %s\n", s.errmsg);
    T_ASSERT(ok); gal_destroy(&s); galaxy_reset();
}

TEST(galaxy, vm_text_with_color_emits_markup) {
    gal_state_t s = gal_new(); galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native void TestFail(string msg); native text TextWithColor(text value, color colorValue);\n"
        "native color Color(fixed r, fixed g, fixed b);\n"
        "void main() { if (TextWithColor(\"Marine\", Color(100.0, 0.0, 0.0)) == \"Marine\") TestFail(\"color markup\"); }");
    if (!ok) fprintf(stderr, "galaxy color text test: %s\n", s.errmsg);
    T_ASSERT(ok); gal_destroy(&s); galaxy_reset();
}

TEST(galaxy, vm_text_expression_uses_externalized_template_and_map_lifetime) {
    gal_state_t s = gal_new();
    galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    T_ASSERT(gal_run(&s,
        "native void TextExpressionSetToken(string id, string code, text value);\n"
        "native text TextExpressionAssemble(string id); native text StringExternal(string key);\n"
        "void main() {\n"
        " TextExpressionSetToken(\"expr\", \"(main)\", StringExternal(\"Param/Expression/TextTest\"));\n"
        " TextExpressionSetToken(\"expr\", \"Name\", \"Raynor\");\n"
        " if (TextExpressionAssemble(\"expr\") != \"Hello Raynor\") TestFail(\"localized expression template\");\n"
        "}"));
    gal_destroy(&s);
    galaxy_reset();
    s = gal_new();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    T_ASSERT(gal_run(&s,
        "native void TestFail(string msg); native text TextExpressionAssemble(string id);\n"
        "void main() { if (TextExpressionAssemble(\"expr\") != \"expr\") TestFail(\"map reset clears tokens\"); }"));
    gal_destroy(&s);
    galaxy_reset();
}

TEST(galaxy, vm_player_scoped_message_display_and_clear) {
    gal_state_t s = gal_new();
    test_game_msg_count = 0;
    galaxy_reset();
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native playergroup PlayerGroupSingle(int player); native text StringToText(string s);\n"
        "native void UIDisplayMessage(playergroup players, int area, text message);\n"
        "native void UIClearMessages(playergroup players, int area);\n"
        "native void GameUserDisplayMessage(int gameUser, int area, text message);\n"
        "native void GameUserClearMessages(int gameUser, int area);\n"
        "const int c_messageAreaSubtitle = 5;\n"
        "void main() {\n"
        " UIDisplayMessage(PlayerGroupSingle(2), c_messageAreaSubtitle, StringToText(\"First\"));\n"
        " UIDisplayMessage(PlayerGroupSingle(3), c_messageAreaSubtitle, StringToText(\"Second\"));\n"
        " UIClearMessages(PlayerGroupSingle(2), c_messageAreaSubtitle);\n"
        " GameUserDisplayMessage(3, c_messageAreaSubtitle, StringToText(\"Game user\"));\n"
        " GameUserClearMessages(3, c_messageAreaSubtitle);\n"
        "}");
    if (!ok) fprintf(stderr, "galaxy message test: %s\n", s.errmsg);
    T_ASSERT(ok);
    if (test_game_msg_count != 3) fprintf(stderr, "galaxy message test: emitted %u messages\n", test_game_msg_count);
    T_EQ(test_game_msg_count, 3u);
    T_STREQ(test_game_msg, "Game user");
    gal_destroy(&s);
    galaxy_reset();
}

TEST(galaxy, vm_text_tags_retain_lifecycle_and_render_state) {
    gal_state_t s = gal_new();
    galaxy_reset(); test_text_tag_emit_count = 0; test_text_tag_style_count = 0;
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native int TextTagCreate(text value, int font, point pos, fixed height, bool show, bool fog, playergroup players);\n"
        "native int TextTagLastCreated(); native void TextTagSetText(int tag, text value);\n"
        "native void TextTagDestroy(int tag); native void TextTagSetTextShadow(int tag, bool show);\n"
        "native void TextTagSetBackgroundImage(int tag, string path, bool tiled); native string StringCase(string value, bool upper);\n"
        "native void TextTagSetAlignment(int tag, int h, int v); native void TextTagSetMaxSize(int tag, fixed w, fixed h);\n"
        "native point Point(fixed x, fixed y); native playergroup PlayerGroupSingle(int player); native color Color(fixed r, fixed g, fixed b);\n"
        "native void TestFail(string msg); const int c_textTagColorText = -1; const int c_textTagTimeDuration = 0;\n"
        "void main() {\n"
        " point p = Point(12.0, 34.0); int tag = TextTagCreate(\"hello\", 18, p, 1.0, true, false, PlayerGroupSingle(2));\n"
        " if (tag <= 0) { TestFail(\"create tag\"); }\n"
        " TextTagSetBackgroundImage(1, StringCase(\"Assets/Textures/test.dds\", false), true);\n"
        " TextTagSetTextShadow(1, false); TextTagSetAlignment(1, 1, 2); TextTagSetMaxSize(1, 300.0, 90.0);\n"
        " TextTagSetText(1, \"\"); TextTagDestroy(1);\n"
        "}");
    if (!ok) fprintf(stderr, "galaxy text tag test: %s\n", s.errmsg);
    T_ASSERT(ok);
    T_ASSERT(test_text_tag_emit_count > 0);
    T_ASSERT(test_text_tag_style_count >= 3);
    T_ASSERT(!(test_text_tag_style.flags & TE_TEXT_TAG_STYLE_SHADOW));
    T_EQ(test_text_tag_style.align_h, 1u); T_EQ(test_text_tag_style.align_v, 2u);
    T_FEQ(test_text_tag_style.max_width, 300.0f, 0.001f);
    T_STREQ(test_text_tag_style.background_image, "assets/textures/test.dds");
    if (!test_text_tag_last_remove || test_text_tag_last_mask) fprintf(stderr, "tag capture: count=%u id=%d remove=%d mask=%u\n",
        test_text_tag_emit_count, test_text_tag_last_id, test_text_tag_last_remove, test_text_tag_last_mask);
    T_ASSERT(test_text_tag_last_remove);
    T_EQ(test_text_tag_last_id, 0);
    T_EQ(test_text_tag_last_mask, 0u);
    gal_destroy(&s);
    galaxy_reset();
}

TEST(galaxy, vm_text_tag_group_visibility_updates_only_selected_players) {
    gal_state_t s = gal_new(); galaxy_reset(); test_text_tag_emit_count = test_text_tag_style_count = 0;
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native int TextTagCreate(text value, int font, point pos, fixed height, bool show, bool fog, playergroup players);\n"
        "native void TextTagShow(int tag, playergroup players, bool show); native bool TextTagVisible(int tag, int player);\n"
        "native point Point(fixed x, fixed y); native playergroup PlayerGroupSingle(int player); native void TestFail(string msg);\n"
        "void main() { int tag = TextTagCreate(\"hello\", 18, Point(0.0, 0.0), 0.0, true, false, PlayerGroupSingle(2));\n"
        " TextTagShow(tag, PlayerGroupSingle(3), true);\n"
        " if (!TextTagVisible(tag, 2) || !TextTagVisible(tag, 3)) { TestFail(\"show must preserve other players\"); }\n"
        " TextTagShow(tag, PlayerGroupSingle(2), false);\n"
        " if (TextTagVisible(tag, 2) || !TextTagVisible(tag, 3)) { TestFail(\"hide must preserve other players\"); } }\n");
    if (!ok) fprintf(stderr, "galaxy text tag visibility test: %s\n", s.errmsg);
    T_ASSERT(ok);
    gal_destroy(&s); galaxy_reset();
}

TEST(galaxy, vm_text_tag_style_is_resent_after_empty_text_removal) {
    gal_state_t s = gal_new(); galaxy_reset(); test_text_tag_emit_count = test_text_tag_style_count = 0;
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native int TextTagCreate(text value, int font, point pos, fixed height, bool show, bool fog, playergroup players);\n"
        "native void TextTagSetText(int tag, text value); native void TextTagSetAlignment(int tag, int h, int v);\n"
        "native point Point(fixed x, fixed y); native playergroup PlayerGroupSingle(int player);\n"
        "void main() { int tag = TextTagCreate(\"hello\", 18, Point(0.0, 0.0), 0.0, true, false, PlayerGroupSingle(2));\n"
        " TextTagSetAlignment(tag, 1, 1);\n"
        " TextTagSetText(tag, \"\"); TextTagSetAlignment(tag, 2, 2);\n"
        " TextTagSetText(tag, \"again\"); TextTagSetText(tag, \"\"); TextTagSetText(tag, \"restored\"); }\n");
    if (!ok) fprintf(stderr, "galaxy text tag style lifetime test: %s\n", s.errmsg);
    T_ASSERT(ok); T_EQ(test_text_tag_style_count, 3u);
    T_EQ(test_text_tag_style.align_h, 2u); T_EQ(test_text_tag_style.align_v, 2u);
    gal_destroy(&s); galaxy_reset();
}

TEST(galaxy, vm_text_tag_pause_holds_motion_expiry_and_reuses_generation) {
    gal_state_t s = gal_new(); galaxy_reset();
    test_text_tag_emit_count = test_text_tag_style_count = 0;
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .ReadFile = gal_read_file, .natives = gal_assert_natives,
        .galaxy_natives = galaxy_get_natives()));
    int ok = gal_run(&s,
        "native int TextTagCreate(text value, int font, point pos, fixed height, bool show, bool fog, playergroup players);\n"
        "native void TextTagSetTime(int tag, int type, fixed value); native void TextTagSetVelocity(int tag, fixed speed, fixed angle);\n"
        "native void TextTagPause(int tag, bool pause); native point Point(fixed x, fixed y); native playergroup PlayerGroupSingle(int player);\n"
        "native void TestFail(string msg); const int c_textTagTimeDuration = 0;\n"
        "void main() { point p=Point(1.0,2.0); int tag=TextTagCreate(\"rise\", 18, p, 0.0, true, false, PlayerGroupSingle(2)); TextTagSetTime(tag,c_textTagTimeDuration,0.15); TextTagSetVelocity(tag,100.0,0.0); TextTagPause(tag,true); }\n"
        "void resume_tag() { TextTagPause(1,false); }\n"
        "void recreate_tag() { TextTagCreate(\"again\",18,Point(1.0,2.0),0.0,true,false,PlayerGroupSingle(2)); }\n");
    T_ASSERT(ok);
    T_ASSERT(!test_text_tag_last_remove);
    T_ASSERT(test_text_tag_permanent);
    T_FEQ(test_text_tag_velocity_x, 0.0f, 0.001f);
    T_EQ(test_text_tag_lifetime, 0u);
    for (int i = 0; i < 5; i++) galaxy_tick(s.j);
    T_ASSERT(!test_text_tag_last_remove); /* Pause prevents duration expiry. */
    jass_callbyname(s.j, "resume_tag", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    T_ASSERT(!test_text_tag_permanent);
    T_FEQ(test_text_tag_velocity_x, 100.0f, 0.01f);
    T_EQ(test_text_tag_lifetime, 150u);
    galaxy_tick(s.j); galaxy_tick(s.j);
    T_ASSERT(!test_text_tag_last_remove);
    galaxy_tick(s.j);
    T_ASSERT(test_text_tag_last_remove);
    jass_callbyname(s.j, "recreate_tag", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    T_EQ(test_text_tag_last_id, 0);
    T_EQ(test_text_tag_last_generation, 2u);
    galaxy_reset(); gal_destroy(&s);
}
