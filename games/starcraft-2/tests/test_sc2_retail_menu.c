/* Exercise retail navigation bindings through the exported menu API. */
#include "common.h"
#include "client/keys.h"
#include "client/menu.h"
#include "test.h"

static menuExport_t retail_menu;
static rect_t scene = {0, 0, 1280, 720};
static char labels[64][128], queued[64];
static rect_t label_rects[64];
static color32_t label_glows[64];
static unsigned label_count, image_count, scene_count, font_count;
static unsigned read_count;
static uintptr_t fake_objects[4];

static char const navigation_layout[] =
    "<Desc><Frame type=\"Frame\" name=\"ScreenNavigationSC2\"><Anchor relative=\"$parent\"/><Frame type=\"Frame\" name=\"NavigationContainer\"><Anchor relative=\"$parent\"/>"
    "<Frame type=\"Button\" name=\"HomeButton\"><Width val=\"150\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent\" pos=\"Min\" offset=\"20\"/><Anchor side=\"Left\" relative=\"$parent\" pos=\"Min\" offset=\"20\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/ScreenNavigationSC2/HomeButton\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"CampaignButton\"><Width val=\"150\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/HomeButton\" pos=\"Min\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent/HomeButton\" pos=\"Max\" offset=\"0\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/ScreenNavigationSC2/CampaignButton\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"CooperativeButton\"><Width val=\"150\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/HomeButton\" pos=\"Min\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent/CampaignButton\" pos=\"Max\" offset=\"0\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/ScreenNavigationSC2/CooperativeButton\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"MultiplayerButton\"><Width val=\"150\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/HomeButton\" pos=\"Min\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent/CooperativeButton\" pos=\"Max\" offset=\"0\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/ScreenNavigationSC2/MultiplayerButton\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"CustomButton\"><Width val=\"150\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/HomeButton\" pos=\"Min\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent/MultiplayerButton\" pos=\"Max\" offset=\"0\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/ScreenNavigationSC2/CustomButton\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"CollectionButton\"><Width val=\"150\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/HomeButton\" pos=\"Min\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent/CustomButton\" pos=\"Max\" offset=\"0\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/ScreenNavigationSC2/CollectionButton\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"ReplayButton\"><Width val=\"150\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/HomeButton\" pos=\"Min\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent/CollectionButton\" pos=\"Max\" offset=\"0\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/ScreenNavigationSC2/ReplayButton\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "</Frame></Frame></Desc>";

static char const foreground_layout[] =
    "<Desc><Frame type=\"Frame\" name=\"ScreenForegroundSC2\"><Frame type=\"Frame\" name=\"SocialContainer\"><Anchor relative=\"$parent\"/>"
    "<Frame type=\"Button\" name=\"MenuButton\"><Width val=\"160\"/><Height val=\"40\"/><Anchor side=\"Top\" relative=\"$parent\" pos=\"Min\" offset=\"80\"/><Anchor side=\"Right\" relative=\"$parent\" pos=\"Max\" offset=\"-20\"/><Style val=\"BattlenetTopNav\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"@UI/GameMenu\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Frame\" name=\"MenuPanel\"><Width val=\"220\"/><Height val=\"150\"/><Anchor side=\"Top\" relative=\"$parent/MenuButton\" pos=\"Max\" offset=\"0\"/><Anchor side=\"Right\" relative=\"$parent\" pos=\"Max\" offset=\"-20\"/>"
    "<Frame type=\"Button\" name=\"OptionsButton\"><Width val=\"180\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent\" pos=\"Min\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent\" pos=\"Min\" offset=\"0\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"OPTIONS\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"QuitButton\"><Width val=\"180\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/OptionsButton\" pos=\"Max\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent\" pos=\"Min\" offset=\"0\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"QUIT\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"CloseButton\"><Width val=\"180\"/><Height val=\"36\"/><Anchor side=\"Top\" relative=\"$parent/QuitButton\" pos=\"Max\" offset=\"0\"/><Anchor side=\"Left\" relative=\"$parent\" pos=\"Min\" offset=\"0\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"CLOSE\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "</Frame></Frame></Frame></Desc>";

static char const background_layout[] =
    "<Desc><Frame type=\"Frame\" name=\"ScreenBackgroundSC2\"><Anchor relative=\"$parent\"/></Frame>"
    "<Frame type=\"Model\" name=\"BackgroundCutsceneTemplate\"><Anchor relative=\"$parent\"/></Frame>"
    "<State name=\"Planets\"><When ActiveCutscene=\"Cutscenes/MainMenuSpace.SC2Cutscene\"/></State></Desc>";
static char const dialog_layout[] =
    "<Desc><Frame type=\"Frame\" name=\"ConfirmationDialogTemplate\"><Width val=\"400\"/><Height val=\"220\"/><Anchor relative=\"$parent\"/>"
    "<Frame type=\"Label\" name=\"TitleLabel\"><Text val=\"@UI/ExitDialogTitle\"/><Style val=\"BattlenetTopNav\"/></Frame>"
    "<Frame type=\"Label\" name=\"MessageLabel\"><Text val=\"@UI/ExitDialogMessage\"/><Style val=\"BattlenetTopNav\"/></Frame>"
    "<Frame type=\"Button\" name=\"Button\"><Width val=\"150\"/><Height val=\"40\"/><Anchor side=\"Bottom\" relative=\"$parent\" pos=\"Max\" offset=\"-20\"/><Anchor side=\"Left\" relative=\"$parent\" pos=\"Min\" offset=\"20\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"YES\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"SecondButton\"><Width val=\"150\"/><Height val=\"40\"/><Anchor side=\"Bottom\" relative=\"$parent\" pos=\"Max\" offset=\"-20\"/><Anchor side=\"Right\" relative=\"$parent\" pos=\"Max\" offset=\"-20\"/><Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame><Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"NO\"/><Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "</Frame></Desc>";
static char const single_layout[] = "<Desc><Frame type=\"Frame\" name=\"ScreenSingle\"><Anchor relative=\"$parent\"/></Frame></Desc>";
static char const login_unified_layout[] =
    "<Desc><Frame type=\"Frame\" name=\"ScreenLoginUnified\"><Anchor relative=\"$parent\"/></Frame></Desc>";
static char const offline_login_layout[] =
    "<Desc><Frame type=\"Frame\" name=\"OfflineLogin\"><Anchor relative=\"$parent\"/>"
    "<Frame type=\"Frame\" name=\"LoginPanel\"><Width val=\"300\"/><Height val=\"80\"/><Anchor relative=\"$parent\"/>"
    "<Frame type=\"Image\" name=\"BackgroundGlow_Right\"><Anchor side=\"Left\" relative=\"$parent\" pos=\"Max\" offset=\"-10\"/>"
    "<Texture val=\"Assets/Textures/Edge.dds\"/><TextureCoords left=\"1\" right=\"0\"/></Frame>"
    "<Frame type=\"Label\" name=\"AccountLabel\"><Width val=\"300\"/><Height val=\"30\"/><Anchor relative=\"$parent\"/><Text val=\"Battle.net Account\"/><Style val=\"BattlenetLoginLabel\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"GuestButton\"><Width val=\"220\"/><Height val=\"44\"/>"
    "<Anchor side=\"Bottom\" relative=\"$parent\" pos=\"Max\" offset=\"-80\"/>"
    "<Anchor side=\"Left\" relative=\"$parent\" pos=\"Min\" offset=\"80\"/>"
    "<Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame>"
    "<Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"Play as Guest\"/>"
    "<Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"QuitButton\"><Width val=\"180\"/><Height val=\"36\"/>"
    "<Anchor side=\"Bottom\" relative=\"$parent\" pos=\"Max\" offset=\"-30\"/>"
    "<Anchor side=\"Left\" relative=\"$parent\" pos=\"Min\" offset=\"80\"/>"
    "<Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame>"
    "<Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"QUIT\"/>"
    "<Style val=\"BattlenetTopNav\"/></Frame></Frame>"
    "<Frame type=\"Button\" name=\"OptionsButton\"><Width val=\"180\"/><Height val=\"36\"/>"
    "<Anchor side=\"Bottom\" relative=\"$parent/QuitButton\" pos=\"Min\" offset=\"-8\"/>"
    "<Anchor side=\"Left\" relative=\"$parent/QuitButton\" pos=\"Max\" offset=\"20\"/>"
    "<Frame type=\"Frame\" name=\"HitTestFrame\"><Anchor relative=\"$parent\"/></Frame>"
    "<Frame type=\"Label\" name=\"Label\"><Anchor relative=\"$parent\"/><Text val=\"OPTIONS\"/>"
    "<Style val=\"BattlenetTopNav\"/></Frame></Frame></Frame></Desc>";
static char const custom_layout[] = "<Desc><Frame type=\"Frame\" name=\"ScreenCustom\"><Anchor relative=\"$parent\"/></Frame></Desc>";
static char const replay_layout[] = "<Desc><Frame type=\"Frame\" name=\"ScreenReplay\"><Anchor relative=\"$parent\"/></Frame></Desc>";
static char const glue_layout[] = "<Desc><Frame type=\"Frame\" name=\"GlueUI\"><Anchor relative=\"$parent\"/></Frame></Desc>";

static char const style_xml[] =
    "<StyleFile><Constant name=\"BlizzardGlobal\" val=\"UI\\Fonts\\bl.ttf\"/>"
    "<FontGroup name=\"ExtHeaderFontGroup\"><CodepointRange font=\"#BlizzardGlobal\"/><CodepointRange font=\"UI\\Fonts\\EurostileExt-Med.otf\"/></FontGroup>"
    "<Constant name=\"FontHeaderExtended\" val=\"ExtHeaderFontGroup\"/>"
    "<Style name=\"HeaderExtendedTemplate\" font=\"#FontHeaderExtended\"/>"
    "<Style name=\"BattlenetTopNav\" template=\"HeaderExtendedTemplate\" height=\"21\" textcolor=\"9aebff\" highlightcolor=\"ffffff\" disabledcolor=\"39506d\" hjustify=\"Center\" vjustify=\"Middle\"/>"
    "<Style name=\"BattlenetLoginLabel\" template=\"HeaderExtendedTemplate\" height=\"17\" textcolor=\"ffffff\" styleflags=\"Glow\" glowcolor=\"008AFF\"/>"
    "</StyleFile>";

static rect_t get_scene(void) { return scene; }
static size2_t get_window(void) { return (size2_t){1280, 720}; }
static void draw_fill(rect_t const *rect, color32_t color) {}
static size2_t texture_size(texture_t const *texture) { return (size2_t){256, 64}; }
static float mirrored_width;
static void draw_image(drawImage_t const *image) {
    image_count++;
    if (image->uv.x == 1 && image->uv.w == -1) mirrored_width = image->screen.w;
}
static vec2_t measure(drawText_t const *text) { return (vec2_t){(float)strlen(text->text) * 9, 21}; }
static void draw_text(drawText_t const *text) {
    if (label_count >= sizeof(labels) / sizeof(labels[0])) return;
    if (!strcmp(text->text, "Battle.net Account")) T_ASSERT(text->font == (font_t *)&fake_objects[3]);
    if (!strcmp(text->text, "HOME")) T_ASSERT(text->font == (font_t *)&fake_objects[0]);
    label_rects[label_count] = text->rect;
    label_glows[label_count] = text->glow_color;
    snprintf(labels[label_count++], sizeof(labels[0]), "%s", text->text);
}
static font_t *load_font(cstring_t path, uint32_t size) {
    T_STREQ(path, "UI/Fonts/EurostileExt-Med.otf");
    T_ASSERT(size == 17 || size == 21);
    font_count++;
    return (font_t *)&fake_objects[size == 17 ? 3 : 0];
}
static texture_t *load_texture(cstring_t path) { return (texture_t *)&fake_objects[1]; }
static model_t *load_model(cstring_t path) {
    T_STREQ(path, "Assets/UI/Glues/MainMenuSpace/MainMenuSpace.m3");
    return (model_t *)&fake_objects[2];
}
static unsigned scene_frame;
static unsigned scene_delta;
static bool scene_lit, scene_particles;
static bool scene_duration(model_t const *model, cstring_t anim, uint32_t *duration) {
    if (strcmp(anim, "Stand")) return false;
    *duration = 1000;
    return true;
}
static bool scene_pose(model_t const *model, cstring_t anim, renderEntity_t *entity) {
    if (strcmp(anim, "Stand")) return false;
    entity->frame = 1499;
    return true;
}
static void render_scene(viewDef_t const *view) {
    scene_count++;
    scene_delta = view->deltaTime;
    scene_particles = (view->rdflags & RDF_ISOLATED_PARTICLES) && !(view->rdflags & RDF_NOPARTICLES) &&
        view->num_entities == 1 && view->entities[0].instance_id != 0;
    scene_lit = view->entityLight.valid && view->entityLight.dir.z == 1;
    scene_frame = view->num_entities == 1 ? view->entities[0].frame : 0;
}
static refExport_t *renderer(void) {
    static refExport_t out = {
        .LoadModel = load_model, .RenderFrame = render_scene, .GetWindowSize = get_window,
        .GetModelAnimationDuration = scene_duration, .SetEntityAnimFrame = scene_pose,
        .GetTextureSize = texture_size, .GetUISceneRect = get_scene, .LoadFont = load_font,
        .LoadTexture = load_texture, .DrawFill = draw_fill, .DrawImageEx = draw_image,
        .DrawText = draw_text, .GetTextSize = measure,
    };
    return &out;
}

static char const *layout_for(cstring_t path) {
    if (!strcasecmp(path, "UI/Layout/Glue/ScreenNavigationSC2.SC2Layout")) return navigation_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/ScreenForegroundSC2.SC2Layout")) return foreground_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/ScreenBackgroundSC2.SC2Layout")) return background_layout;
    if (!strcasecmp(path, "UI/Layout/Common/StandardDialog.SC2Layout")) return dialog_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/ScreenLoginUnified.SC2Layout")) return login_unified_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/OfflineLogin.SC2Layout")) return offline_login_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/ScreenSingle.SC2Layout")) return single_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/ScreenCustom.SC2Layout")) return custom_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/ScreenReplay.SC2Layout")) return replay_layout;
    if (!strcasecmp(path, "UI/Layout/Glue/GlueUI.SC2Layout")) return glue_layout;
    return "<Desc/>";
}
static int read_file(cstring_t path, void **buf) {
    read_count++;
    cstring_t content = !strcasecmp(path, "UI/FontStyles.SC2Style") ? style_xml : layout_for(path);
    size_t size = strlen(content);
    *buf = malloc(size + 1);
    if (!*buf) return -1;
    memcpy(*buf, content, size + 1);
    return (int)size;
}
static void free_file(void *buf) { free(buf); }
static bool file_exists(cstring_t path) {
    return !strcasecmp(path, "UI/Layout/Glue/ScreenNavigationSC2.SC2Layout");
}
static void read_all(cstring_t path, menuReadFileLayerFn callback, void *userdata) {
    static char const product[] = "UI/Glues_Battlenet_TopNav_Bg=Assets\\Textures\\nav.dds\n";
    static char const strings[] =
        "UI/ScreenNavigationSC2/HomeButton=HOME\nUI/ScreenNavigationSC2/CampaignButton=CAMPAIGN\n"
        "UI/ScreenNavigationSC2/CooperativeButton=CO-OP\nUI/ScreenNavigationSC2/MultiplayerButton=VERSUS\n"
        "UI/ScreenNavigationSC2/CustomButton=CUSTOM\nUI/ScreenNavigationSC2/CollectionButton=COLLECTION\n"
        "UI/ScreenNavigationSC2/ReplayButton=REPLAYS\nUI/GameMenu=MENU\nUI/ExitDialogTitle=QUIT GAME?\n"
        "UI/GameMenuOptions_Control=OPTIONS\nUI/GameMenuExitProgram_Control=QUIT\nUI/Close=CLOSE\n"
        "UI/ExitDialogMessage=Are you sure?\nUI/ExitDialog_Yes_Control=YES\nUI/ExitDialog_No_Control=NO\n";
    static char const layout[] = "<Root><State name=\"Planets\"><When ActiveCutscene=\"Cutscenes/MainMenuSpace.SC2Cutscene\"/></State></Root>";
    static char const cutscene[] = "<Root><CCutsceneElementActiveCamera objectGuid=\"camera\"/><CCutsceneElementActiveLight lightID=\"MenuLight\"/><CCutsceneNodeActor guid=\"camera\" modelLink=\"MainMenuSpace\"/></Root>";
    static char const lights[] = "<Catalog><CLight id=\"MenuLight\"><ToDInfoArray index=\"0\" AmbientColor=\"0.1,0.2,0.3\"><DirectionalLight index=\"Key\"><Color value=\"1,1,1\"/><ColorMultiplier value=\"1\"/><Direction value=\"0,0,-1\"/></DirectionalLight></ToDInfoArray></CLight></Catalog>";
    static char const models[] = "<Catalog><CModel id=\"MainMenuSpace\"><Model value=\"Assets/UI/Glues/MainMenuSpace/MainMenuSpace.m3\"/></CModel></Catalog>";
    if (!strcasecmp(path, "GameData/AssetsProduct.txt")) callback((handle_t)product, sizeof(product) - 1, userdata);
    else if (!strcasecmp(path, "LocalizedData/GameStrings.txt") ||
             !strcasecmp(path, "LocalizedData/GameStringsProduct.txt"))
        callback((handle_t)strings, sizeof(strings) - 1, userdata);
    else if (!strcasecmp(path, "UI/Layout/Glue/ScreenBackgroundSC2.SC2Layout")) callback((handle_t)layout, sizeof(layout) - 1, userdata);
    else if (!strcasecmp(path, "Cutscenes/MainMenuSpace.SC2Cutscene")) callback((handle_t)cutscene, sizeof(cutscene) - 1, userdata);
    else if (!strcasecmp(path, "GameData/ModelData.xml")) callback((handle_t)models, sizeof(models) - 1, userdata);
    else if (!strcasecmp(path, "GameData/LightData.xml")) callback((handle_t)lights, sizeof(lights) - 1, userdata);
}
static cstring_t cvar_string(cstring_t name, cstring_t fallback) { return Cvar_String(name, fallback); }
static void set_cvar(cstring_t name, cstring_t value) { Cvar_Set(name, value); }
static void queue_text(cstring_t text) {
    if (!strcmp(text, "quit")) snprintf(queued, sizeof(queued), "%s", text);
    else Cbuf_AddText(text);
}
static void menu_print(cstring_t text, ...) {}
static int list_maps(cstring_t path, cstring_t ext, char *out, int size) { out[0] = 0; return 0; }

static void refresh(void) {
    Cbuf_Execute();
    label_count = image_count = 0;
    retail_menu.Refresh(100);
}
static void key(int code) {
    retail_menu.KeyEvent(code, 0, true, 0);
    retail_menu.KeyEvent(code, 0, false, 1);
    refresh();
}
static rect_t find_label(cstring_t value) {
    for (unsigned i = 0; i < label_count; i++) if (!strcmp(labels[i], value)) return label_rects[i];
    return (rect_t){0};
}
static color32_t find_label_glow(cstring_t value) {
    for (unsigned i = 0; i < label_count; i++) if (!strcmp(labels[i], value)) return label_glows[i];
    return (color32_t){0};
}
static bool mouse(menuMouseEvent_t event, rect_t rect) {
    int x = (int)(rect.x + rect.w * 0.5f);
    int y = (int)(rect.y + rect.h * 0.5f);
    return retail_menu.MouseEvent(event, x, y, 1, 0);
}
static void click(cstring_t value) {
    rect_t rect = find_label(value);
    T_ASSERT(rect.w > 0);
    T_ASSERT(mouse(MENU_MOUSE_DOWN, rect));
    T_ASSERT(mouse(MENU_MOUSE_UP, rect));
    refresh();
}

TEST(sc2_menu, retail_navigation_bindings) {
    cstring_t argv[] = { "test_sc2", "-config", "" };
    if (!Cmd_Exists("map")) Com_Init(3, argv);
    Cvar_Set("map", "");
    queued[0] = 0;
    label_count = image_count = scene_count = font_count = 0;
    read_count = 0;
    retail_menu = M_GetAPI((menuImport_t){
        .Cmd_AddCommand = Cmd_AddCommand, .Cmd_ExecuteText = queue_text, .Cmd_Argv = Cmd_Argv,
        .Cvar_String = cvar_string, .Cvar_Set = set_cvar, .GetRenderer = renderer, .Printf = menu_print,
        .FS_ReadFile = read_file, .FS_ReadFileAll = read_all, .FS_FileExists = file_exists,
        .FS_FreeFile = free_file, .FS_GetFileList = list_maps,
        .MemAlloc = MemAlloc, .MemFree = MemFree,
    });
    retail_menu.Init();
    Cmd_ExecuteString("menu_main");
    refresh();
    T_ASSERT(scene_lit);
    T_FEQ(mirrored_width, 256, 0.001f);
    T_ASSERT(scene_particles);
    T_EQ(scene_delta, 0);
    T_EQ(scene_frame, 500);
    retail_menu.Refresh(130);
    T_EQ(scene_delta, 30);
    retail_menu.Refresh(1350);
    T_EQ(scene_frame, 750);
    refresh();
    T_ASSERT(read_count > 0);
    T_ASSERT(find_label("Play as Guest").w > 0);
    color32_t account_glow = find_label_glow("Battle.net Account");
    T_EQ(account_glow.r, 0); T_EQ(account_glow.g, 138); T_EQ(account_glow.b, 255); T_EQ(account_glow.a, 255);
    T_ASSERT(find_label("OPTIONS").w > 0);
    T_ASSERT(find_label("QUIT").w > 0);
    T_ASSERT(find_label("HOME").w == 0);
    key('1'); key('2'); key('5'); key('7');
    T_ASSERT(find_label("Play as Guest").w > 0);
    T_ASSERT(find_label("HOME").w == 0);
    T_ASSERT(!queued[0]);
    click("Play as Guest");
    T_ASSERT(find_label("HOME").w > 0);
    T_ASSERT(find_label("CAMPAIGN").w > 0);
    T_ASSERT(find_label("CO-OP").w > 0);
    T_ASSERT(find_label("VERSUS").w > 0);
    T_ASSERT(find_label("CUSTOM").w > 0);
    T_ASSERT(find_label("COLLECTION").w > 0);
    T_ASSERT(find_label("REPLAYS").w > 0);
    T_ASSERT(font_count > 0 && scene_count > 0);
    rect_t disabled = find_label("CO-OP");
    T_ASSERT(disabled.w > 0);
    T_ASSERT(!mouse(MENU_MOUSE_DOWN, disabled));
    T_ASSERT(!mouse(MENU_MOUSE_UP, disabled));
    T_ASSERT(!queued[0]);

    key('1'); key(K_ENTER); key('2'); key('5'); key('7');
    T_ASSERT(find_label("HOME").w > 0);
    key(K_ESCAPE);
    T_ASSERT(find_label("OPTIONS").w > 0 && find_label("QUIT").w > 0);
    click("CLOSE");
    T_ASSERT(find_label("OPTIONS").w == 0);
    key(K_ESCAPE);
    click("QUIT");
    T_ASSERT(find_label("QUIT GAME?").w > 0 && find_label("YES").w > 0 && find_label("NO").w > 0);
    click("NO");
    T_ASSERT(!queued[0]);
    T_ASSERT(find_label("HOME").w > 0);
    T_ASSERT(find_label("CAMPAIGN").w > 0);
    T_ASSERT(find_label("QUIT GAME?").w == 0);
    key(K_ESCAPE);
    click("QUIT");
    click("YES");
    T_STREQ(queued, "quit");
    retail_menu.Shutdown();
}
