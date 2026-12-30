/* SC2 menu entry point. The client owns the menu/loading/world presentation boundary. */
#include "menu_screen.h"

menuImport_t mi;

/* Command registrations survive suspension. Frame pointers live for one installed screen only. */
static sc2Screen_t *current_screen;
static sc2BaseFrame_t *focus, *pressed;
static bool commands_registered;
static vec2_t pointer;

sc2Screen_t *SC2_GetCurrentScreen(void) { return current_screen; }
sc2BaseFrame_t *SC2_MenuFocused(void) { return focus; }

void SC2_QueueCommand(cstring_t command) {
    mi.Cmd_ExecuteText(command);
    mi.Cmd_ExecuteText("\n");
}

/* Page changes cancel a pending click even when the new page reuses the same physical buttons. */
void SC2_MenuFocus(sc2BaseFrame_t *frame) {
    if (focus) focus->ui_flags &= ~(SC2_UIFLAG_HOVERED | SC2_UIFLAG_PRESSED);
    focus = frame;
    if (focus) focus->ui_flags |= SC2_UIFLAG_HOVERED;
    if (!frame) pressed = NULL;
}

void SC2_MenuActivate(sc2BaseFrame_t *frame) {
    if (!frame || (frame->ui_flags & (SC2_UIFLAG_DISABLED | SC2_UIFLAG_HIDDEN))) return;
    if (frame->onclick) SC2_QueueCommand(frame->onclick);
    else if (frame->on_event) frame->on_event(frame, pointer.x, pointer.y, 1, false);
}

static void SC2_ClearScreen(void) {
    if (!current_screen) return;
    SC2_MenuFocus(NULL);
    current_screen->shutdown();
    current_screen = NULL;
    SC2_MenuShutdownLayout();
}

/* Load on the first glue command only. A direct map launch must never allocate glue resources. */
static void SC2_OpenPage(sc2MenuPage_t page) {
    if (*mi.Cvar_String("map", "")) return;
    if (!SC2_GetCurrentScreen()) {
        sc2Screen_t *screen = mi.FS_FileExists("UI/Layout/Glue/ScreenNavigationSC2.SC2Layout")
            ? &sc2RetailScreen : &sc2MainMenuScreen;
        if (!screen->load()) {
            fprintf(stderr, "SC2_Menu: failed to load screen '%s'\n", screen->name);
            SC2_MenuShutdownLayout();
            return;
        }
        current_screen = screen;
        current_screen->init();
    }
    if (current_screen == &sc2RetailScreen) SC2_RetailShow(page);
    else SC2_MainMenuShow(page);
}

static void SC2_MenuMain_f(void) { SC2_OpenPage(SC2_MENU_MAIN); }
static void SC2_MenuCampaign_f(void) { SC2_OpenPage(SC2_MENU_CAMPAIGN); }
static void SC2_MenuCustom_f(void) { SC2_OpenPage(SC2_MENU_CUSTOM); }
static void SC2_MenuOptions_f(void) { SC2_OpenPage(SC2_MENU_OPTIONS); }
static void SC2_MenuSystem_f(void) { SC2_OpenPage(SC2_MENU_SYSTEM); }
static void SC2_MenuReplays_f(void) {
    SC2_OpenPage(SC2_MENU_MAIN);
    if (current_screen == &sc2RetailScreen) SC2_RetailShowReplays();
}
static void SC2_MenuQuit_f(void) { SC2_OpenPage(SC2_MENU_QUIT); }

/* Reinitializing the library after disconnect restores resources, not duplicate commands. */
static void M_Init(void) {
    static const struct { cstring_t name; void (*func)(void); } commands[] = {
        { "menu_main", SC2_MenuMain_f },
        { "menu_disconnected", SC2_MenuMain_f },
        { "menu_campaign", SC2_MenuCampaign_f },
        { "menu_custom", SC2_MenuCustom_f },
        { "menu_options", SC2_MenuOptions_f },
        { "menu_quit", SC2_MenuQuit_f },
        { "menu_system", SC2_MenuSystem_f },
        { "menu_replays", SC2_MenuReplays_f },
        { "menu_ingame", SC2_ClearScreen },
    };
    if (!commands_registered) {
        FOR_LOOP(i, sizeof(commands) / sizeof(*commands)) mi.Cmd_AddCommand(commands[i].name, commands[i].func);
        commands_registered = true;
    }
    SC2_InitLayoutHost();
}

static void M_Refresh(uint32_t time) {
    if (!current_screen) return;
    SC2_MenuTime(time);
    current_screen->draw();
}

static void M_KeyEvent(int key, uint32_t mods, bool down, uint32_t time) {
    if (current_screen) current_screen->key_event(key, down);
}

static void M_TextInput(cstring_t text) {}
static void M_UpdateLobbySetup(lobbyState_t const *lobby) {}

/* Use the current canvas for both picking and drawing, including the first event after a resize. */
static bool M_MouseEvent(menuMouseEvent_t event, int x, int y, int32_t param, uint32_t mods) {
    if (!current_screen) return false;
    size2_t window = mi.GetRenderer()->GetWindowSize();
    if (!window.width || !window.height) return false;
    rect_t scene = SC2_GetSceneRect();
    pointer = (vec2_t){ scene.x + x * scene.w / window.width, scene.y + y * scene.h / window.height };
    if (event == MENU_MOUSE_SCROLL) return current_screen->scroll(pointer.x, pointer.y, MENU_MOUSE_PARAM_Y(param));

    sc2BaseFrame_t *hit = SC2_HitTest(pointer.x, pointer.y);
    if (hit && hit != focus) SC2_MenuFocus(hit);
    if (event == MENU_MOUSE_DOWN && param == 1) pressed = hit;
    if (focus) {
        focus->ui_flags &= ~SC2_UIFLAG_PRESSED;
        if (pressed && hit == pressed) pressed->ui_flags |= SC2_UIFLAG_PRESSED;
    }
    if (event == MENU_MOUSE_UP && param == 1) {
        bool activate = hit && hit == pressed;
        if (pressed) pressed->ui_flags &= ~SC2_UIFLAG_PRESSED;
        pressed = NULL;
        if (activate) SC2_MenuActivate(hit);
    }
    return hit != NULL;
}

menuExport_t M_GetAPI(menuImport_t import) {
    mi = import;
    return (menuExport_t){
        .Init = M_Init, .Shutdown = SC2_ClearScreen, .Refresh = M_Refresh, .KeyEvent = M_KeyEvent,
        .TextInput = M_TextInput, .MouseEvent = M_MouseEvent, .UpdateLobbySetup = M_UpdateLobbySetup,
    };
}
