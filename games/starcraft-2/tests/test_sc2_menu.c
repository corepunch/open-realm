/* Drive the public menu exports and the real command buffer without a window or retail archives. */
#include "common.h"
#include "client/keys.h"
#include "games/starcraft-2/menu/menu_local.h"
#include "test.h"

static menuExport_t menu;
static rect_t scene;
static char labels[16][128], queued[MAX_PATHLEN + 16];
static rect_t bounds[16];
static uint32_t drawn, fills, images, reads, scans, caps;
static bool missing, empty;
static unsigned scenes, models;
static char const files[] = "Maps\\Campaign\\An Opening.SC2Map\0Maps/TerranTest.SC2Components\0"
                            "Maps/Two.SC2Map\0Maps/Three.SC2Map\0Maps/Four.SC2Map\0Maps/Five.SC2Map\0";

static rect_t get_scene(void) { return scene; }
static size2_t get_window(void) { return (size2_t){ 1280, 720 }; }
static void draw_fill(rect_t const *rect, color32_t color) { fills++; }
static size2_t texture_size(texture_t const *texture) { return (size2_t){ 120, 160 }; }
static void draw_image(drawImage_t const *image) { if (image->uv.h == 0.25f) caps++; images++; }
static void menu_print(cstring_t text, ...) {}
static void set_cvar(cstring_t name, cstring_t value) { Cvar_Set(name, value); }

static vec2_t measure(drawText_t const *text) { return (vec2_t){ 16 * strlen(text->text), 42 }; }

static void draw_text(drawText_t const *text) {
    if (drawn >= 16) return;
    bounds[drawn] = text->rect;
    snprintf(labels[drawn++], sizeof(labels[0]), "%s", text->text);
}

static int read_asset(cstring_t path, void **buf) {
    if (!strncmp(path, "Maps/", 5)) {
        if (strstr(path, "An Opening.SC2Map/") && strstr(path, "/LocalizedData/GameStrings.txt")) {
            char const title[] = "DocInfo/Name=The first map\n";
            *buf = MemAlloc(sizeof(title));
            memcpy(*buf, title, sizeof(title));
            return sizeof(title) - 1;
        }
        *buf = NULL;
        return -1;
    }
    reads++;
    return missing ? -1 : FS_ReadFileQ3(path, buf);
}

static int list_maps(cstring_t path, cstring_t ext, char *out, int size) {
    scans++;
    T_STREQ(path, "Maps");
    T_ASSERT(size >= sizeof(files));
    if (empty || size < sizeof(files)) { out[0] = 0; return 0; }
    memcpy(out, files, sizeof(files));
    return 6;
}

static texture_t *load_texture(cstring_t path) {
    T_ASSERT(!strcmp(path, "Assets/Textures/test.dds") || !strcmp(path, "Assets/Textures/ui_bnet_singleplayer_intro_bg.dds"));
    return (texture_t *)&images;
}

static font_t *load_font(cstring_t path, uint32_t size) {
    T_STREQ(path, "UI/Fonts/Fixture.otf");
    T_EQ(size, 19);
    return (font_t *)&drawn;
}

static model_t *load_model(cstring_t path) {
    T_STREQ(path, "Assets/Scenes/Fixture.m3");
    models++;
    return (model_t *)&models;
}

static void render_scene(viewDef_t const *view) {
    T_ASSERT(view->rdflags & RDF_USE_ENTITY_CAMERA);
    T_EQ(view->num_entities, 1);
    T_ASSERT(view->entities[0].model == (model_t *)&models);
    T_FEQ(view->viewport.h, 0.99f, 0.001f);
    scenes++;
}

static refExport_t *get_renderer(void) {
    static refExport_t renderer = {
        .LoadModel = load_model, .RenderFrame = render_scene, .GetWindowSize = get_window, .GetTextureSize = texture_size, .GetUISceneRect = get_scene, .LoadFont = load_font, .LoadTexture = load_texture,
        .DrawFill = draw_fill, .DrawImageEx = draw_image, .DrawText = draw_text, .GetTextSize = measure,
    };
    return &renderer;
}

/* Leave process/session changes at the client boundary. Execute all menu commands normally. */
static void queue_text(cstring_t text) {
    if (!strncmp(text, "map ", 4) || !strcmp(text, "quit"))
        snprintf(queued, sizeof(queued), "%s", text);
    else Cbuf_AddText(text);
}

static void refresh(void) {
    Cbuf_Execute();
    drawn = fills = images = 0;
    menu.Refresh(100);
}

static rect_t label(cstring_t text) {
    FOR_LOOP(i, drawn)
        if (!strcmp(labels[i], text)) return bounds[i];
    return (rect_t){0};
}

static void key(int code) {
    menu.KeyEvent(code, 0, true, 0);
    menu.KeyEvent(code, 0, false, 1);
    refresh();
}

static bool mouse(menuMouseEvent_t ev, rect_t r) {
    int x = (int)((r.x + r.w * 0.5f - scene.x) * 1280 / scene.w);
    int y = (int)((r.y + r.h * 0.5f - scene.y) * 720 / scene.h);
    return menu.MouseEvent(ev, x, y, 1, 0);
}

static void click(cstring_t text) {
    rect_t r = label(text);
    T_ASSERT(r.w > 0);
    T_ASSERT(mouse(MENU_MOUSE_DOWN, r));
    T_ASSERT(mouse(MENU_MOUSE_UP, r));
    refresh();
}

TEST(sc2_menu, navigation_and_session_lifetime) {
    cstring_t argv[] = { "test_sc2", "-config", "" };
    if (!Cmd_Exists("map")) Com_Init(3, argv);
    T_ASSERT(Cvar_LoadConfig("games/starcraft-2/share/config.cfg"));
    Cbuf_Execute();
    T_ASSERT(Cvar_Flags("cl_group_focus") & CVAR_ARCHIVE);
    T_ASSERT(FS_AddArchive(TEST_SC2_MPQ) != NULL);
    T_STREQ(Cvar_String("map", NULL), "");
    menu = M_GetAPI((menuImport_t){
        .Cmd_AddCommand = Cmd_AddCommand, .Cmd_ExecuteText = queue_text, .Cmd_Argv = Cmd_Argv,
        .Cvar_String = Cvar_String, .Cvar_Set = set_cvar, .GetRenderer = get_renderer, .Printf = menu_print,
        .FS_ReadFile = read_asset, .FS_ReadFileAll = FS_ReadFileAll, .FS_FileExists = FS_FileExists, .FS_FreeFile = FS_FreeFile, .FS_GetFileList = list_maps,
        .MemAlloc = MemAlloc, .MemFree = MemFree,
    });
    scene = (rect_t){0, 0, 1600, 1200};
    Cvar_Set("map", "Maps/Direct.SC2Map");
    menu.Init();
    Cmd_ExecuteString("menu_main");
    refresh();
    T_EQ(reads, 0);
    T_EQ(models, 0);
    T_EQ(drawn, 0);
    menu.Shutdown();

    Cvar_Set("map", "");
    menu.Init();
    Cmd_ExecuteString("menu_main");
    refresh();
    T_ASSERT(label("Begin mission").w > 0 && label("Versus").w > 0);
    T_ASSERT(label("Menu").w > 0 && images && caps);
    T_EQ(models, 1); T_EQ(scenes, 1);
    if (!drawn) { menu.Shutdown(); return; }
    rect_t campaign = label("Begin mission");
    T_FEQ(campaign.w, 224, 0.001f);
    scene = (rect_t){0, 0, 2560, 1200};
    refresh();
    T_FEQ(label("Begin mission").x, campaign.x + 480, 0.001f);
    unsigned int loaded = reads;
    T_ASSERT(mouse(MENU_MOUSE_DOWN, label("Menu")));
    T_ASSERT(mouse(MENU_MOUSE_UP, label("Begin mission")));
    refresh();
    T_ASSERT(label("Versus").w > 0 && !queued[0]);
    scene = (rect_t){0, 0, 2133, 1200};
    refresh();
    click("Begin mission");
    T_ASSERT(label("An Opening").w > 0 && !label("Versus").w);
    T_ASSERT(label("The first map").w > 0);
    click("An Opening");
    T_ASSERT(!queued[0]);
    click("Launch");
    T_STREQ(queued, "map \"Maps/Campaign/An Opening.SC2Map\"");
    queued[0] = 0;
    key(K_ESCAPE);
    click("Versus");
    T_ASSERT(label("TerranTest").w > 0 && !label("Five").w);
    T_ASSERT(menu.MouseEvent(MENU_MOUSE_SCROLL, 20, 20, MENU_MOUSE_PARAM(0, -1), 0));
    refresh();
    T_ASSERT(label("Five").w > 0 && !label("TerranTest").w);
    key(K_PAGEUP);
    T_ASSERT(!menu.MouseEvent(MENU_MOUSE_SCROLL, 20, 20, MENU_MOUSE_PARAM(0, 1), 0));
    click("TerranTest");
    key(K_ENTER);
    T_STREQ(queued, "map \"Maps/TerranTest.SC2Components\"");
    T_EQ(scans, 2);
    queued[0] = 0;
    click("Return");
    Cvar_Set("s_sound", "1");
    click("Menu");
    click("Settings");
    key(K_ENTER);
    T_STREQ(Cvar_String("s_sound", ""), "0");
    key(K_ENTER);
    T_STREQ(Cvar_String("s_sound", ""), "1");
    key(K_DOWNARROW);
    Cvar_Set("cl_camera_edge_scroll", "0");
    key(K_SPACE);
    T_STREQ(Cvar_String("cl_camera_edge_scroll", ""), "1");
    key(K_DOWNARROW);
    key(K_ENTER);
    T_STREQ(Cvar_String("cl_group_focus", ""), "0");
    click("Close");
    empty = true;
    Cmd_ExecuteString("menu_campaign");
    refresh();
    T_ASSERT(label("Unavailable").w > 0);
    key(K_ENTER);
    T_ASSERT(label("Begin mission").w > 0 && !queued[0]);
    key(K_ESCAPE);
    T_ASSERT(label("Decline").w > 0 && !queued[0]);
    key(K_ENTER);
    T_ASSERT(label("Begin mission").w > 0 && !queued[0]);
    T_ASSERT(mouse(MENU_MOUSE_DOWN, label("Menu")));
    Cmd_ExecuteString("menu_quit");
    refresh();
    T_ASSERT(!mouse(MENU_MOUSE_UP, (rect_t){0}));
    T_ASSERT(!queued[0]);
    key(K_ESCAPE);
    click("Menu");
    click("Exit");
    key(K_DOWNARROW);
    key(K_ENTER);
    T_STREQ(queued, "quit");
    T_EQ(reads, loaded);
    T_EQ(models, 1);
    menu.Shutdown();
    refresh();
    T_EQ(drawn, 0);
    T_ASSERT(!mouse(MENU_MOUSE_DOWN, (rect_t){0}));
    missing = true;
    menu.Init();
    Cmd_ExecuteString("menu_main");
    refresh();
    T_NULL(SC2_GetCurrentScreen());
    T_EQ(drawn, 0);
    missing = false;
    Cmd_ExecuteString("menu_disconnected");
    refresh();
    T_ASSERT(label("Begin mission").w > 0);
    menu.Shutdown();
}
