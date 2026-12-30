/* Bind the offline ScreenSingle controls by parent. Several panels have their own BackButton. */
#include "../menu_screen.h"
#include "../menu_maps.h"
#include "../menu_map_info.h"
#include "../menu_catalog.h"
#include "client/keys.h"

typedef struct {
    sc2BaseFrame_t *root, *title, *message, *left, *right;
} sc2Dialog_t;

static struct {
    sc2MenuPage_t page;
    sc2BaseFrame_t *single, *campaign, *nav, *skirmish, *start, *custom, *menu, *list, *play, *back;
    sc2BaseFrame_t *tutorial, *info, *actions[4];
    sc2MenuMapInfo_t details;
    char dimensions[32];
    unsigned count, option;
    sc2Dialog_t dialog, exit;
    sc2MenuMaps_t maps;
    uint32_t first, selected;
} main_menu;

static const struct { cstring_t label, cvar; } options[] = {
    { "@UI/EnableSound", "s_sound" },
    { "@UI/MouseScrollEnabled_Colon", "cl_camera_edge_scroll" },
    { "@UI/Hotkey/Name/CameraCenter", "cl_group_focus" },
};

static cstring_t SC2_GameString(cstring_t ref) {
    return SC2_CatalogValue(ref, false);
}

static bool SC2_BindDialog(sc2Dialog_t *d, cstring_t name) {
    d->root = SC2_LayoutFindFrameByName(name);
    d->title = SC2_LayoutFindChildFrame(d->root, "TitleLabel");
    d->message = SC2_LayoutFindChildFrame(d->root, "MessageLabel");
    d->left = SC2_LayoutFindChildFrame(d->root, "LeftButton");
    d->right = SC2_LayoutFindChildFrame(d->root, "RightButton");
    return d->title && d->message && d->left && d->right;
}

static bool SC2_MainMenu_Load(void) {
    static cstring_t const strings[] = {
        "@UI/GameMenu", "@UI/GameMenuOptions_Control", "@UI/GameMenuExitProgram_Control",
        "@UI/ExitDialogTitle", "@UI/ExitDialogMessage", "@UI/ExitDialog_Yes_Control", "@UI/ExitDialog_No_Control",
        "@UI/Options", "@UI/On", "@UI/Off", "@UI/Continue_Control", "@UI/Close", "@UI/FilePanelDateUnavailable",
    };
    FOR_LOOP(i, sizeof(strings) / sizeof(*strings)) SC2_CatalogRequest(strings[i], false);
    FOR_LOOP(i, sizeof(options) / sizeof(*options)) SC2_CatalogRequest(options[i].label, false);
    if (!SC2_MenuBuildLayout()) return false;
    FOR_LOOP(i, sizeof(strings) / sizeof(*strings)) {
        if (!SC2_GameString(strings[i])) {
            fprintf(stderr, "SC2_Menu: missing localized string '%s'\n", strings[i]);
            return false;
        }
    }
    main_menu.single = SC2_LayoutFindFrameByName("ScreenSingle");
    main_menu.campaign = SC2_LayoutFindChildFrame(main_menu.single, "CampaignPanel");
    main_menu.nav = SC2_LayoutFindChildFrame(main_menu.single, "NavigationPanel");
    main_menu.skirmish = SC2_LayoutFindChildFrame(main_menu.single, "SkirmishPanel");
    main_menu.start = SC2_LayoutFindChildFrame(main_menu.campaign, "NewButton");
    main_menu.tutorial = SC2_LayoutFindChildFrame(main_menu.campaign, "TutorialButton");
    main_menu.info = SC2_LayoutFindChildFrame(main_menu.skirmish, "MapInfoPanel");
    main_menu.custom = SC2_LayoutFindChildFrame(main_menu.nav, "CustomGameButton");
    main_menu.menu = SC2_LayoutFindChildFrame(main_menu.single, "BackButton");
    main_menu.list = SC2_LayoutFindChildFrame(main_menu.skirmish, "MapListBox");
    main_menu.play = SC2_LayoutFindChildFrame(main_menu.skirmish, "PlayButton");
    main_menu.back = SC2_LayoutFindChildFrame(main_menu.skirmish, "BackButton");
    if (!main_menu.start || !main_menu.custom || !main_menu.menu || !main_menu.play || !main_menu.back ||
        !main_menu.list || main_menu.list->item_height <= 0 ||
        !SC2_BindDialog(&main_menu.dialog, "StandardDialog") || !SC2_BindDialog(&main_menu.exit, "ExitDialog")) {
        fprintf(stderr, "SC2_Menu: incomplete ScreenSingle or StandardDialog controls\n");
        return false;
    }
    return true;
}

static void SC2_MainMenu_Init(void) {
    /* Keep native unavailable actions visible without dispatching unimplemented services. */
    static cstring_t const unavailable[] = { "ContinueButton", "LoadButton", "ChallengeButton" };
    static cstring_t const unused[] = { "GameSpeedLabel", "GameSpeedSlider", "GameSpeedValue" };
    FOR_LOOP(i, sizeof(unavailable) / sizeof(*unavailable)) {
        sc2BaseFrame_t *button = SC2_LayoutFindFrameByName(unavailable[i]);
        if (button) button->ui_flags |= SC2_UIFLAG_DISABLED;
    }
    FOR_LOOP(i, sizeof(unused) / sizeof(*unused))
        SC2_SetFrameHidden(SC2_LayoutFindChildFrame(main_menu.skirmish, unused[i]), true);
    SC2_SetFrameHidden(SC2_LayoutFindChildFrame(main_menu.campaign, "ProgressButton"), true);
    SC2_SetFrameHidden(SC2_LayoutFindChildFrame(main_menu.single, "ChallengePanel"), true);
    SC2_SetFrameText(main_menu.menu, SC2_GameString("@UI/GameMenu"));
    if (main_menu.tutorial) {
        if (mi.FS_FileExists("Maps/Campaign/TTutorial01.SC2Map/MapInfo"))
            main_menu.tutorial->onclick = "map \"Maps/Campaign/TTutorial01.SC2Map\"";
        else main_menu.tutorial->ui_flags |= SC2_UIFLAG_DISABLED;
    }
    main_menu.start->onclick = "menu_campaign";
    main_menu.custom->onclick = "menu_custom";
    main_menu.back->onclick = "menu_main";
    main_menu.exit.left->onclick = "quit";
    main_menu.exit.right->onclick = "menu_main";
}

static void SC2_MainMenu_Shutdown(void) {
    SC2_MenuFreeMaps(&main_menu.maps, &mi);
    memset(&main_menu, 0, sizeof(main_menu));
}

static bool SC2_IsMapPage(void) {
    return main_menu.page == SC2_MENU_CUSTOM || main_menu.page == SC2_MENU_CAMPAIGN;
}

static rect_t SC2_ListArea(void) {
    sc2BaseFrame_t *list = main_menu.list;
    float const *inset = list->backdrop.insets;
    rect_t r = list->screen_rect;
    return (rect_t){ r.x + inset[1], r.y + inset[0], r.w - inset[1] - inset[3], r.h - inset[0] - inset[2] };
}

static unsigned SC2_ListCapacity(void) {
    return MAX(1, (int)(SC2_ListArea().h / main_menu.list->item_height));
}

static void SC2_MapDetail(cstring_t label, cstring_t value, cstring_t text) {
    sc2BaseFrame_t *title = SC2_LayoutFindChildFrame(main_menu.info, label);
    sc2BaseFrame_t *field = SC2_LayoutFindChildFrame(main_menu.info, value);
    SC2_SetFrameHidden(title, !*text);
    if (field) SC2_SetFrameText(field, text);
}

/* Read map documents only when the selection changes. Missing metadata stays hidden. */
static void SC2_SelectMap(unsigned index) {
    main_menu.selected = index;
    cstring_t path = SC2_MenuMapPath(&main_menu.maps, index);
    if (!main_menu.info) return;
    SC2_SetMapPreview(path);
    SC2_SetFrameHidden(main_menu.info, !path);
    if (!path) return;
    sc2MenuMapInfo_t *info = &main_menu.details;
    SC2_MenuReadMapInfo(info, &mi, path);
    main_menu.dimensions[0] = 0;
    if (info->width > 0 && info->height > 0)
        snprintf(main_menu.dimensions, sizeof(main_menu.dimensions), "%d × %d", info->width, info->height);
    SC2_MapDetail("NameLabel", "NameValue", *info->title ? info->title : strrchr(path, '/') + 1);
    SC2_MapDetail("SizeLabel", "SizeValue", main_menu.dimensions);
    SC2_MapDetail("TileLabel", "TileValue", info->tileset);
    SC2_MapDetail("DescriptionLabel", "DescriptionValue", info->description);
}

static void SC2_DrawMainMenu(void) {
    SC2_DrawFrames();
    if (!SC2_IsMapPage()) return;
    rect_t row = SC2_ListArea();
    row.h = main_menu.list->item_height;
    if (IS_ARRAY_EMPTY(main_menu.maps.paths)) {
        SC2_DrawListRow(main_menu.list, SC2_GameString("@UI/FilePanelDateUnavailable"), row, false);
        return;
    }
    unsigned end = MIN(ARRAY_COUNT(main_menu.maps.paths), main_menu.first + SC2_ListCapacity());
    for (unsigned i = main_menu.first; i < end; i++, row.y += row.h) {
        cstring_t path = SC2_MenuMapPath(&main_menu.maps, i);
        cstring_t file = strrchr(path, '/') + 1;
        char name[MAX_PATHLEN];
        snprintf(name, sizeof(name), "%.*s", (int)(strrchr(file, '.') - file), file);
        SC2_DrawListRow(main_menu.list, name, row, i == main_menu.selected);
    }
}

static void SC2_SelectRow(sc2BaseFrame_t *frame, float x, float y, int button, bool down) {
    rect_t area = SC2_ListArea();
    if (y < area.y || x < area.x || x >= area.x + area.w) return;
    unsigned row = (unsigned)((y - area.y) / frame->item_height);
    if (row >= SC2_ListCapacity() || !SC2_MenuMapPath(&main_menu.maps, main_menu.first + row)) return;
    if (main_menu.selected != main_menu.first + row) SC2_SelectMap(main_menu.first + row);
    SC2_MenuFocus(main_menu.play);
}

static void SC2_Play(sc2BaseFrame_t *frame, float x, float y, int button, bool down) {
    cstring_t path = SC2_MenuMapPath(&main_menu.maps, main_menu.selected);
    if (!path) return;
    char command[MAX_PATHLEN + 8];
    snprintf(command, sizeof(command), "map \"%s\"", path);
    SC2_QueueCommand(command);
}

static void SC2_ShowDialog(sc2Dialog_t *d, cstring_t title, cstring_t message, cstring_t left, cstring_t right) {
    SC2_SetFrameText(d->title, SC2_GameString(title));
    SC2_SetFrameText(d->message, SC2_GameString(message));
    SC2_SetFrameText(d->left, SC2_GameString(left));
    SC2_SetFrameText(d->right, SC2_GameString(right));
}

static void SC2_ShowOption(void) {
    unsigned i = main_menu.option;
    bool enabled = atoi(mi.Cvar_String(options[i].cvar, "0"));
    SC2_ShowDialog(&main_menu.dialog, "@UI/Options", options[i].label, enabled ? "@UI/On" : "@UI/Off",
                   i + 1 == sizeof(options) / sizeof(*options) ? "@UI/Close" : "@UI/Continue_Control");
}

static void SC2_DialogEvent(sc2BaseFrame_t *button, float x, float y, int key, bool down) {
    if (button == main_menu.menu) {
        SC2_MainMenuShow(SC2_MENU_SYSTEM);
    } else if (main_menu.page == SC2_MENU_SYSTEM) {
        SC2_QueueCommand(button == main_menu.dialog.left ? "menu_options" : "menu_quit");
    } else if (button == main_menu.dialog.left) {
        cstring_t name = options[main_menu.option].cvar;
        mi.Cvar_Set(name, atoi(mi.Cvar_String(name, "0")) ? "0" : "1");
        SC2_ShowOption();
    } else if (++main_menu.option == sizeof(options) / sizeof(*options)) {
        SC2_QueueCommand("menu_main");
    } else SC2_ShowOption();
}

/* Register only this page's keyboard targets. The map list keeps a separate selected row. */
static void SC2_AddAction(sc2BaseFrame_t *button) {
    main_menu.actions[main_menu.count++] = button;
}

void SC2_MainMenuShow(sc2MenuPage_t page) {
    SC2_MenuFocus(NULL);
    SC2_MenuFreeMaps(&main_menu.maps, &mi);
    main_menu.page = page;
    main_menu.first = main_menu.selected = main_menu.count = 0;
    bool maps = SC2_IsMapPage();
    SC2_SetFrameHidden(main_menu.single, !maps && page != SC2_MENU_MAIN);
    SC2_SetFrameHidden(main_menu.campaign, maps);
    SC2_SetFrameHidden(main_menu.nav, maps);
    SC2_SetFrameHidden(main_menu.menu, maps);
    SC2_SetFrameHidden(main_menu.skirmish, !maps);
    SC2_SetFrameHidden(main_menu.dialog.root, page != SC2_MENU_SYSTEM && page != SC2_MENU_OPTIONS);
    SC2_SetFrameHidden(main_menu.exit.root, page != SC2_MENU_QUIT);
    switch (page) {
    case SC2_MENU_MAIN:
        main_menu.menu->on_event = SC2_DialogEvent;
        SC2_AddAction(main_menu.start);
        if (main_menu.tutorial && main_menu.tutorial->onclick) SC2_AddAction(main_menu.tutorial);
        SC2_AddAction(main_menu.custom);
        SC2_AddAction(main_menu.menu);
        break;
    case SC2_MENU_CAMPAIGN:
    case SC2_MENU_CUSTOM:
        if (!SC2_MenuListMaps(&main_menu.maps, &mi, page == SC2_MENU_CAMPAIGN))
            fprintf(stderr, "SC2_Menu: could not read map catalog\n");
        SC2_SelectMap(0);
        main_menu.list->on_event = SC2_SelectRow;
        main_menu.play->on_event = SC2_Play;
        if (IS_ARRAY_EMPTY(main_menu.maps.paths)) main_menu.play->ui_flags |= SC2_UIFLAG_DISABLED;
        else {
            main_menu.play->ui_flags &= ~SC2_UIFLAG_DISABLED;
            SC2_AddAction(main_menu.play);
        }
        SC2_AddAction(main_menu.back);
        break;
    case SC2_MENU_OPTIONS:
    case SC2_MENU_SYSTEM:
        main_menu.dialog.left->on_event = main_menu.dialog.right->on_event = SC2_DialogEvent;
        main_menu.option = 0;
        if (page == SC2_MENU_OPTIONS) SC2_ShowOption();
        else SC2_ShowDialog(&main_menu.dialog, "@UI/GameMenu", NULL, "@UI/GameMenuOptions_Control", "@UI/GameMenuExitProgram_Control");
        SC2_AddAction(main_menu.dialog.left);
        SC2_AddAction(main_menu.dialog.right);
        break;
    case SC2_MENU_QUIT:
        SC2_ShowDialog(&main_menu.exit, "@UI/ExitDialogTitle", "@UI/ExitDialogMessage", "@UI/ExitDialog_Yes_Control", "@UI/ExitDialog_No_Control");
        SC2_AddAction(main_menu.exit.right);
        SC2_AddAction(main_menu.exit.left);
        break;
    }
    SC2_MenuFocus(main_menu.actions[0]);
}

static bool SC2_MainMenu_Scroll(float x, float y, int delta) {
    if (!delta || !SC2_IsMapPage()) return false;
    unsigned rows = SC2_ListCapacity();
    if (delta > 0 && main_menu.first) main_menu.first -= MIN(main_menu.first, rows);
    else if (delta < 0 && main_menu.first + rows < ARRAY_COUNT(main_menu.maps.paths)) main_menu.first += rows;
    else return false;
    SC2_SelectMap(main_menu.first);
    SC2_MenuFocus(main_menu.play);
    return true;
}

static void SC2_MainMenu_KeyEvent(int key, bool down) {
    if (!down) return;
    int step = key == K_UPARROW ? -1 : 1;
    switch (key) {
    case K_ESCAPE: SC2_QueueCommand(main_menu.page == SC2_MENU_MAIN ? "menu_quit" : "menu_main"); break;
    case K_ENTER: case K_SPACE:
        SC2_MenuActivate(SC2_MenuFocused() == main_menu.list ? main_menu.play : SC2_MenuFocused());
        break;
    case K_UPARROW: case K_DOWNARROW:
        if (SC2_IsMapPage() && !IS_ARRAY_EMPTY(main_menu.maps.paths)) {
            SC2_GetSceneRect();
            unsigned next = main_menu.selected + step;
            if (next >= ARRAY_COUNT(main_menu.maps.paths)) return;
            SC2_SelectMap(next);
            main_menu.first = next / SC2_ListCapacity() * SC2_ListCapacity();
            SC2_MenuFocus(main_menu.play);
            return;
        }
        if (main_menu.page == SC2_MENU_OPTIONS) {
            unsigned count = sizeof(options) / sizeof(*options);
            main_menu.option = (main_menu.option + count + step) % count;
            SC2_ShowOption();
            SC2_MenuFocus(main_menu.dialog.left);
            return;
        }
        /* fall through */
    case K_TAB:
        FOR_LOOP(i, main_menu.count) {
            if (main_menu.actions[i] != SC2_MenuFocused()) continue;
            SC2_MenuFocus(main_menu.actions[(i + main_menu.count + step) % main_menu.count]);
            break;
        }
        break;
    case K_LEFTARROW: case K_PAGEUP: case K_RIGHTARROW: case K_PAGEDOWN:
        SC2_GetSceneRect();
        SC2_MainMenu_Scroll(0, 0, key == K_LEFTARROW || key == K_PAGEUP ? 1 : -1);
        break;
    }
}

sc2Screen_t sc2MainMenuScreen = {
    .name = "ScreenSingle", .load = SC2_MainMenu_Load, .init = SC2_MainMenu_Init, .shutdown = SC2_MainMenu_Shutdown,
    .draw = SC2_DrawMainMenu, .key_event = SC2_MainMenu_KeyEvent, .scroll = SC2_MainMenu_Scroll,
};
