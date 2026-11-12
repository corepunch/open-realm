/*
 * menu_main.c — SC2 menu library entry point and lifecycle.
 *
 * Mirrors the WC3 menu_main.c pattern: registers console commands,
 * owns screen transitions, and dispatches input to the active screen.
 */

#include "menu_local.h"
#include "menu_screen.h"

menuImport_t mi;

typedef struct {
    bool initialized;
    bool active;
    uint32_t time;
    vec2_t mouse_fdf;
} sc2MenuState_t;

static sc2MenuState_t state;
static sc2Screen_t *current_screen;
static bool commands_registered;

static sc2BaseFrame_t *pressed_frame;

/* Screen navigation. */
static bool SC2_LoadScreen(sc2Screen_t *screen) {
    if (!screen || screen == current_screen || !screen->load || screen->load()) return true;
    fprintf(stderr, "SC2_Menu: failed to load screen '%s'\n", screen->name);
    return false;
}

static void SC2_InstallScreen(sc2Screen_t *screen) {
    if (current_screen == screen) return;
    fprintf(stderr, "SC2_Menu: %s -> %s\n",
            current_screen ? current_screen->name : "(null)",
            screen ? screen->name : "(null)");
    if (current_screen && current_screen->shutdown) current_screen->shutdown();
    current_screen = screen;
    pressed_frame = NULL;
}

static void SC2_SetScreen(sc2Screen_t *screen) {
    if (!SC2_LoadScreen(screen)) return;
    SC2_InstallScreen(screen);
    if (screen && screen->init) screen->init();
}

static void SC2_ClearScreen(void) {
    SC2_InstallScreen(NULL);
}

sc2Screen_t *SC2_GetCurrentScreen(void) { return current_screen; }
uint32_t SC2_MenuTime(void) { return state.time; }
bool SC2_MenuIsTransitioning(void) { return false; }

void SC2_MenuTransitionToAction(void (*action)(void)) {
    if (action) action();
}

void SC2_QueueCommand(cstring_t command) {
    mi.Cmd_ExecuteText(command);
    mi.Cmd_ExecuteText("\n");
}

/* Console command handlers. */
static void SC2_MenuMain_f(void) { SC2_SetScreen(&sc2MainMenuScreen); }

static void SC2_MenuQuit_f(void) { SC2_QueueCommand("quit"); }

static void SC2_MenuCampaign_f(void) {
    /* TODO: campaign screen */
    mi.Printf("SC2_Menu: campaign not yet implemented\n");
}

static void SC2_MenuCustom_f(void) {
    /* TODO: custom game screen */
    mi.Printf("SC2_Menu: custom game not yet implemented\n");
}

static void SC2_MenuOptions_f(void) {
    /* TODO: options screen */
    mi.Printf("SC2_Menu: options not yet implemented\n");
}

static void SC2_MenuIngame_f(void) { SC2_ClearScreen(); }

typedef struct { cstring_t name; void (*func)(void); } sc2MenuCommand_t;

static const sc2MenuCommand_t menu_commands[] = {
    { "menu_main",     SC2_MenuMain_f },
    { "menu_quit",     SC2_MenuQuit_f },
    { "menu_campaign", SC2_MenuCampaign_f },
    { "menu_custom",   SC2_MenuCustom_f },
    { "menu_options",  SC2_MenuOptions_f },
    { "menu_ingame",   SC2_MenuIngame_f },
};

static void SC2_RegisterCommands(void) {
    if (commands_registered) return;
    FOR_LOOP(i, sizeof(menu_commands) / sizeof(menu_commands[0]))
        mi.Cmd_AddCommand(menu_commands[i].name, menu_commands[i].func);
    commands_registered = true;
}

/* Pixel to UI coordinate conversion. */
static vec2_t SC2_PixelToUI(int px, int py) {
    refExport_t *renderer = mi.GetRenderer();
    size2_t window = renderer && renderer->GetWindowSize ? renderer->GetWindowSize() : MAKE(size2_t, 0, 0);
    rect_t scene = SC2_GetSceneRect();
    float nx = window.width > 0 ? (float)px / (float)window.width : 0;
    float ny = window.height > 0 ? (float)py / (float)window.height : 0;
    return MAKE(vec2_t, scene.x + nx * scene.w, scene.y + ny * scene.h);
}

/* Lifecycle. */
static void M_Init(void) {
    memset(&state, 0, sizeof(state));
    SC2_RegisterCommands();
    SC2_InitLayoutHost();

    mi.Printf("SC2_Menu: M_Init\n");

    state.initialized = true;
    state.active = true;

    /* Skip menu when launching directly into a map. */
    cstring_t map = mi.Cvar_String ? mi.Cvar_String("map", "") : "";
    if (map && *map) {
        SC2_ClearScreen();
        return;
    }
}

static void M_Shutdown(void) {
    SC2_ClearScreen();
    SC2_MenuShutdownLayout();
    memset(&state, 0, sizeof(state));
}

static void M_Refresh(uint32_t time) {
    if (!state.active) return;
    state.time = time;

    sc2Screen_t *screen = SC2_GetCurrentScreen();
    if (screen && screen->refresh) screen->refresh((int)time);
    if (screen && screen->draw) screen->draw();
}

static void M_KeyEvent(int key, uint32_t mods, bool down, uint32_t time) {
    (void)mods; (void)time;
    if (!state.active) return;
    sc2Screen_t *screen = SC2_GetCurrentScreen();
    if (screen && screen->key_event) screen->key_event(key, down);
}

static void M_TextInput(cstring_t text) { (void)text; }

static bool M_MouseEvent(menuMouseEvent_t event, int x, int y, int32_t param, uint32_t mods) {
    (void)mods;
    bool const down = event == MENU_MOUSE_DOWN;
    bool const up = event == MENU_MOUSE_UP;
    bool const left = param == 1;
    int const wheel_y = event == MENU_MOUSE_SCROLL ? MENU_MOUSE_PARAM_Y(param) : 0;

    if (!state.active || (state.initialized && !SC2_GetCurrentScreen())) {
        pressed_frame = NULL;
        return false;
    }

    vec2_t fdf = SC2_PixelToUI(x, y);
    state.mouse_fdf = fdf;
    sc2BaseFrame_t *hit = SC2_HitTest(fdf.x, fdf.y);

    /* Clear hover on all frames, set on hit. */
    {
        uint32_t count = 0;
        sc2BaseFrame_t *frames = SC2_LayoutGetFrames(&count);
        FOR_LOOP(i, count) frames[i].ui_flags &= ~(SC2_UIF_HOVERED | SC2_UIF_PRESSED);
        if (hit) hit->ui_flags |= SC2_UIF_HOVERED;
    }

    if (down && left) pressed_frame = hit;
    if (up && left) {
        if (hit && hit == pressed_frame && hit->onclick) {
            SC2_QueueCommand(hit->onclick);
        }
        if (hit && hit == pressed_frame && hit->on_event) {
            hit->on_event(hit, fdf.x, fdf.y, 1, false);
        }
        pressed_frame = NULL;
    }

    if (wheel_y) {
        sc2Screen_t *screen = SC2_GetCurrentScreen();
        if (screen && screen->scroll && screen->scroll(fdf.x, fdf.y, wheel_y)) return true;
    }

    return hit != NULL;
}

static void M_UpdateLobbySetup(lobbyState_t const *lobby) { (void)lobby; }

menuExport_t M_GetAPI(menuImport_t import) {
    mi = import;
    return (menuExport_t){
        .Init             = M_Init,
        .Shutdown         = M_Shutdown,
        .Refresh          = M_Refresh,
        .KeyEvent         = M_KeyEvent,
        .TextInput        = M_TextInput,
        .MouseEvent       = M_MouseEvent,
        .UpdateLobbySetup = M_UpdateLobbySetup,
    };
}
