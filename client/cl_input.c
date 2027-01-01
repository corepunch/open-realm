#include "cl_input_local.h"
#include "cl_control_groups.h"
#include "ui_layout.h"

#include <stdlib.h>
#include <strings.h>
#ifdef BZ_TESTS
bool SCR_TestGamepadSelectionCircleVisible(void);
#endif
#ifdef __EMSCRIPTEN__
#include "port/web/src/web_gamepad.h"
#endif

mouseEvent_t mouse;
static keyCode_t mouse_button_keys[8];
static struct {
    bool active, sent;
    vec3_t anchor;
} camera_drag;

static bool smart_click_active;
static bool overlay_a, overlay_b;
static uint32_t overlay_all_keys;
static bool gamepad_unready_reset;
#define BZ_SELECT_DOUBLE_CLICK_MS 500 // milliseconds; shared opt-in same-entity double-click window
#define CL_GAMEPAD_RADIAL_HOLD_MS 250 // milliseconds; Y taps open, holds confirm the focused radial command
#define CL_GAMEPAD_ZOOM_UPDATE_STEPS 0.02f // smaller camera-distance updates keep right-stick zoom smooth
#define CL_GAMEPAD_LB_TAP_MS 250 // short LB presses toggle selected-unit status-panel navigation
static bool cam_west, cam_east, cam_north, cam_south;

static void CL_ScrollFrame(void);
static bool CL_MouseOverGameplayUIAt(int x, int y);
static void CL_UpdateHover(float x, float y);
static void CL_ZoomSteps(float steps, bool block_over_ui);
static void CL_InputKeyEvent(keyCode_t key, uint32_t mods, bool down, uint32_t time);
static void CL_GamepadDispatchPointer(uint32_t type, uint8_t button, int x, int y);
static void CL_GamepadCenterCursor(void);
static bool CL_GamepadStartAttackChord(void);


static struct {
    uint32_t buttons, sent, last_ms;
    bool select, look, focus, touch_pointer, touch_release;
    vec2_t down, travel;
    uint32_t last_select_entity, last_select_ms;
    SDL_Cursor *arrow, *cross, *hand;
} input = { .focus = true };

/* SDL's controller abstraction reports logical Xbox-labelled buttons even on
 * Switch-style hardware. cl_gamepad_nintendo swaps face-button *semantics*,
 * without depending on OS-specific button names or GUID databases. */
typedef struct {
    SDL_GameController *controller;
    SDL_Joystick *joystick; /* raw pad without an SDL mapping */
    uint8_t hat;
    int32_t raw_last[6];       /* relative axes: previous raw value */
    uint8_t rel_age[4];        /* logical axes holding a one-frame relative pulse */
    bool rel_live[4];
#ifdef __EMSCRIPTEN__
    bool web_connected, web_dispatch;
    uint32_t web_buttons, web_generation;
    int16_t web_axes[BZ_WEB_GAMEPAD_AXES];
#endif
    bool a, b, x, x_radial, x_attack_chord, y, y_radial_hold, y_radial_closed, y_repeat_spell,
         y_repeat_build_waiting, y_repeat_build_held,
         radial_target_center_pending,
         rt, rt_used, lt, lt_used, lb, lb_used, rb, rb_used, start, start_used, back,
         start_a_chord, start_a_submitted, start_x_chord, paint, paint_additive, paint_remove,
         status_panel_mode, build_queue_mode, left_stick_camera;
    vec2_t a_origin;
    bool left_stick_neutral_required;
    bool down_dpad[4];
    bool dpad_hero_shortcut[4];
    bool dpad_group_assigned[4];
    uint32_t dpad_pressed[4];
    uint32_t a_pressed, start_a_pressed, y_pressed, last_a_released, last_b_released, last_rb_released;
    uint32_t lb_pressed;
    uint32_t radial_target_center_started;
    uint32_t status_stick_next_ms;
    int status_stick_direction;
    float lx, ly, rx, ry, zoom_accumulator;
    uint32_t painted[CL_SELECTION_CANDIDATE_LIMIT];
    uint32_t painted_count;
} gamepadState_t;
static gamepadState_t gamepad;
static bool gamepad_a_pointer_down, gamepad_a_release_pending, gamepad_a_cancel_release;
/* SDL normalizes pushed mouse events' `which`; reserve an unused click count to tag ours. */
#define CL_GAMEPAD_MOUSE_CLICKS UINT8_C(0xfe)
static void CL_GamepadCancelARelease(void);
static void CL_GamepadHandleARelease(SDL_Event *event);

/* Browser and native controllers share one input state machine. */
static bool CL_GamepadConnected(void) {
#ifdef __EMSCRIPTEN__
    return gamepad.web_connected;
#else
    return gamepad.controller != NULL || gamepad.joystick != NULL;
#endif
}

static bool CL_GamepadModal(void) {
    return (CL_MenuActive() && cls.key_dest == key_menu) ||
           CL_WindowModalActive() || SCR_LayoutModalActive() || CL_WindowPresentationActive() ||
           (cls.key_dest == key_game && SCR_GamepadRadialActive());
}

static bool CL_GamepadPointTargetActive(void) {
    return (cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] & CURSOR_INPUT_LOCATION_POINT) != 0;
}

static void CL_GamepadFinishRadialTargetCenter(uint32_t now) {
    if (!gamepad.radial_target_center_pending) return;
    if (CL_GamepadPointTargetActive()) {
        CL_GamepadCenterCursor();
        gamepad.radial_target_center_pending = false;
    } else if ((uint32_t)(now - gamepad.radial_target_center_started) > 2000) {
        gamepad.radial_target_center_pending = false;
    }
}

static bool CL_GamepadRepeatBuildRadial(bool held) {
    if (!SCR_GamepadRadialHasOrderedItems()) return false;
    if (!SCR_GamepadRadialActive()) SCR_GamepadRadialOpen();
    if (held) {
        SCR_GamepadRadialSetAxis(gamepad.lx, gamepad.ly);
        gamepad.left_stick_neutral_required = gamepad.lx != 0.0f || gamepad.ly != 0.0f;
        SCR_GamepadRadialRelease();
    }
    gamepad.y_radial_hold = false;
    gamepad.y_radial_closed = false;
    gamepad.y_repeat_build_waiting = false;
    return true;
}

/* Controller buttons are ordinary keys (JOYA.., AUX1..), bound in config.cfg
 * with `bind`, e.g. `bind JOYA "+select"` or `bind AUX3 "+attack"`. The controller verbs
 * commands are the pad's gameplay verbs; a "+command" gets "-command" on
 * release, and held ones are released when the pad disconnects. */
#define CL_GAMEPAD_LT SDL_CONTROLLER_BUTTON_MAX
#define CL_GAMEPAD_RT (SDL_CONTROLLER_BUTTON_MAX + 1)
#define CL_GAMEPAD_BIND_LEN 256
static struct { cstring_t name; int button; } const gamepad_button_names[] = { /* order == K_JOY_A.. */
    {"a", SDL_CONTROLLER_BUTTON_A}, {"b", SDL_CONTROLLER_BUTTON_B},
    {"x", SDL_CONTROLLER_BUTTON_X}, {"y", SDL_CONTROLLER_BUTTON_Y},
    {"lb", SDL_CONTROLLER_BUTTON_LEFTSHOULDER}, {"rb", SDL_CONTROLLER_BUTTON_RIGHTSHOULDER},
    {"start", SDL_CONTROLLER_BUTTON_START}, {"back", SDL_CONTROLLER_BUTTON_BACK},
    {"lstick", SDL_CONTROLLER_BUTTON_LEFTSTICK}, {"rstick", SDL_CONTROLLER_BUTTON_RIGHTSTICK},
    {"dpup", SDL_CONTROLLER_BUTTON_DPAD_UP}, {"dpdown", SDL_CONTROLLER_BUTTON_DPAD_DOWN},
    {"dpleft", SDL_CONTROLLER_BUTTON_DPAD_LEFT}, {"dpright", SDL_CONTROLLER_BUTTON_DPAD_RIGHT},
    {"lt", CL_GAMEPAD_LT}, {"rt", CL_GAMEPAD_RT},
};
#define CL_GAMEPAD_ROLE_COUNT (sizeof(gamepad_button_names) / sizeof(*gamepad_button_names))
static char gamepad_bind_held[256][CL_GAMEPAD_BIND_LEN];

static int CL_GamepadKeyForButton(int button) {
    FOR_LOOP(i, CL_GAMEPAD_ROLE_COUNT)
        if (gamepad_button_names[i].button == button) return K_JOY_A + (int)i;
    return -1;
}

static void CL_GamepadRunBound(int key, bool down, uint32_t time) {
    char cmd[CL_GAMEPAD_BIND_LEN + 32];
    cstring_t kb;
    if (down) {
        strlcpy(gamepad_bind_held[key], Key_GetBinding((keyCode_t)key, 0), sizeof(gamepad_bind_held[key]));
        kb = gamepad_bind_held[key];
        if (*kb == '+') snprintf(cmd, sizeof(cmd), "%s %i %u", kb, key, time);
        else strlcpy(cmd, kb, sizeof(cmd));
    } else {
        kb = gamepad_bind_held[key];
        if (*kb != '+') { gamepad_bind_held[key][0] = '\0'; return; }
        snprintf(cmd, sizeof(cmd), "-%s %i %u", kb + 1, key, time);
        gamepad_bind_held[key][0] = '\0';
    }
    Cmd_ExecuteString(cmd);
}

/* Run the bound command for a controller key, pairing each down with one up. */
static void CL_GamepadKey(int key, bool down, uint32_t ts) {
    if (key < 0 || key > 255) return;
    if (down == (gamepad_bind_held[key][0] != '\0')) return;
    if (down && !*Key_GetBinding((keyCode_t)key, 0)) return;
    CL_GamepadRunBound(key, down, ts);
}

static void CL_GamepadPress(int button, bool down, uint32_t ts) {
    CL_GamepadKey(CL_GamepadKeyForButton(button), down, ts);
}

/* Release held +commands when the pad disappears so they cannot stay stuck. */
static void CL_GamepadReleaseBound(void) {
    FOR_LOOP(i, 256)
        if (gamepad_bind_held[i][0]) CL_GamepadRunBound((int)i, false, SDL_GetTicks());
}

/* Match the selected-unit portrait's momentary camera follow behavior. The
 * server resolves the focused unit and remembers it until the matching release. */
static void CL_GamepadLeftStickCamera(bool down) {
    if (down) {
        if (gamepad.left_stick_camera || !CL_GameplayInputReady() || CL_GamepadModal() ||
            !cl.selection.num_selected) return;
        Cmd_ExecuteString("cmd +gamepadportraitcamera");
        gamepad.left_stick_camera = true;
        return;
    }
    if (!gamepad.left_stick_camera) return;
    Cmd_ExecuteString("cmd -gamepadportraitcamera");
    gamepad.left_stick_camera = false;
}

static void CL_GamepadReset(void) {
    CL_GamepadLeftStickCamera(false);
    CL_GamepadReleaseBound();
    CL_GamepadCancelARelease();
    gamepad.a = gamepad.b = gamepad.x = gamepad.y = gamepad.paint = false;
    gamepad.y_repeat_spell = gamepad.lb_used = false;
    gamepad.y_repeat_build_waiting = gamepad.y_repeat_build_held = false;
    gamepad.radial_target_center_pending = false;
    gamepad.radial_target_center_started = 0;
    gamepad.x_radial = false;
    gamepad.x_attack_chord = false;
    gamepad.y_radial_hold = false;
    gamepad.y_radial_closed = false;
    gamepad.painted_count = 0;
    memset(gamepad.down_dpad, 0, sizeof(gamepad.down_dpad));
    memset(gamepad.dpad_hero_shortcut, 0, sizeof(gamepad.dpad_hero_shortcut));
    memset(gamepad.dpad_group_assigned, 0, sizeof(gamepad.dpad_group_assigned));
    gamepad.rt = gamepad.rt_used = gamepad.lt = gamepad.lt_used = gamepad.start = false;
    gamepad.start_used = false;
    gamepad.start_a_chord = gamepad.start_x_chord = false;
    gamepad.start_a_submitted = false;
    gamepad.start_a_pressed = 0;
    gamepad.back = false;
    gamepad.rb = gamepad.rb_used = false;
    gamepad.lb = gamepad.status_panel_mode = gamepad.build_queue_mode = false;
    gamepad.status_stick_direction = -1;
    gamepad.status_stick_next_ms = 0;
    gamepad.last_rb_released = 0;
    gamepad.left_stick_neutral_required = false;
    gamepad.lx = gamepad.ly = gamepad.rx = gamepad.ry = gamepad.zoom_accumulator = 0.0f;
    SCR_GamepadRadialCancel();
    SCR_GamepadSelectionCircle(mouse.origin, 0, false);
}

static void CL_GamepadResetHeld(void) {
    CL_GamepadLeftStickCamera(false);
    CL_GamepadReleaseBound();
    CL_GamepadCancelARelease();
    gamepad.a = gamepad.b = gamepad.x = gamepad.paint = false;
    gamepad.y_repeat_spell = gamepad.lb_used = false;
    gamepad.x_radial = false;
    gamepad.x_attack_chord = false;
    gamepad.y_radial_hold = false;
    gamepad.y_radial_closed = false;
    gamepad.painted_count = 0;
    memset(gamepad.down_dpad, 0, sizeof(gamepad.down_dpad));
    memset(gamepad.dpad_hero_shortcut, 0, sizeof(gamepad.dpad_hero_shortcut));
    memset(gamepad.dpad_group_assigned, 0, sizeof(gamepad.dpad_group_assigned));
    gamepad.rt = gamepad.rt_used = gamepad.lt = gamepad.lt_used = gamepad.start = false;
    gamepad.start_used = false;
    gamepad.start_a_chord = gamepad.start_x_chord = false;
    gamepad.start_a_submitted = false;
    gamepad.start_a_pressed = 0;
    gamepad.back = false;
    gamepad.rb = gamepad.rb_used = false;
    gamepad.lb = gamepad.status_panel_mode = gamepad.build_queue_mode = false;
    gamepad.status_stick_direction = -1;
    gamepad.status_stick_next_ms = 0;
    gamepad.last_rb_released = 0;
    gamepad.left_stick_neutral_required = false;
    gamepad.lx = gamepad.ly = gamepad.rx = gamepad.ry = gamepad.zoom_accumulator = 0.0f;
    SCR_GamepadSelectionCircle(mouse.origin, 0, false);
    SCR_GamepadRadialCancel();
}

#ifndef __EMSCRIPTEN__
/* Quake 2 style joystick axes (joystick.txt): joy_advaxis<n> assigns a control
 * to raw axis n (0 unused, 1 forward, 2 pitch, 3 side, 4 yaw, 5 up; +16 marks a
 * relative axis such as a trackball). joy_advanced 0 uses the simple map and
 * joy_advancedupdate snapshots the cvars. Here forward/side drive the left
 * stick, yaw/pitch the right stick (camera zoom); "up" has no RTS control. */
#define JOY_MAX_AXES 6
static struct {
    int control[JOY_MAX_AXES];
    bool relative[JOY_MAX_AXES];
    float threshold[6], sensitivity[6]; /* indexed by control code 1..5 */
} joy_map;
static cstring_t const joy_control_names[6] = {"", "forward", "pitch", "side", "yaw", "up"};

static void CL_JoyAdvancedUpdate_f(void) {
    memset(&joy_map, 0, sizeof(joy_map));
    if (Cvar_Integer("joy_advanced", 0) == 0) {
        joy_map.control[0] = 3; /* X: side */
        joy_map.control[1] = 1; /* Y: forward */
    } else {
        cstring_t label = Cvar_String("joy_name", "joystick");
        if (strcmp(label, "joystick")) fprintf(stderr, "\n%s configured\n\n", label);
        FOR_LOOP(i, JOY_MAX_AXES) {
            char name[24];
            int value;
            snprintf(name, sizeof(name), "joy_advaxis%d", (int)i);
            value = Cvar_Integer(name, 0);
            joy_map.control[i] = value & 15;
            joy_map.relative[i] = (value & 16) != 0;
        }
    }
    for (int c = 1; c <= 5; c++) {
        char name[40];
        snprintf(name, sizeof(name), "joy_%sthreshold", joy_control_names[c]);
        joy_map.threshold[c] = MIN(1.0f, MAX(0.0f, Cvar_Value(name, 0.15f)));
        snprintf(name, sizeof(name), "joy_%ssensitivity", joy_control_names[c]);
        joy_map.sensitivity[c] = Cvar_Value(name, 1.0f);
    }
}

static void CL_GamepadOpen(int device_index) {
    if (gamepad.controller || gamepad.joystick || !Cvar_Integer("cl_gamepad", 0)) return;
    if (SDL_IsGameController(device_index)) {
        gamepad.controller = SDL_GameControllerOpen(device_index);
        return;
    }
    /* A pad SDL has no mapping for is used raw: buttons arrive as AUX1..AUX32
     * and the pad's own config (pad_<vendor><product>.cfg) binds them, like a
     * Quake 2 joystick config. */
    if (!Cvar_Integer("in_joystick", 1)) return;
    gamepad.joystick = SDL_JoystickOpen(device_index);
    if (gamepad.joystick) {
        char cmd[64];
        cstring_t const sdl_name = SDL_JoystickName(gamepad.joystick);
        fprintf(stderr, "joystick: %s (%d axes, %d buttons, %d hats)\n", sdl_name ? sdl_name : "unknown",
                SDL_JoystickNumAxes(gamepad.joystick), SDL_JoystickNumButtons(gamepad.joystick),
                SDL_JoystickNumHats(gamepad.joystick));
        CL_JoyAdvancedUpdate_f();
        snprintf(cmd, sizeof(cmd), "exec pad_%04x%04x.cfg\n",
                 SDL_JoystickGetVendor(gamepad.joystick), SDL_JoystickGetProduct(gamepad.joystick));
        Cbuf_AddText(cmd);
    }
}

static void CL_GamepadDetach(void) {
    SDL_GameController *controller = gamepad.controller;
    SDL_Joystick *joystick = gamepad.joystick;
    CL_GamepadReset();
    memset(&gamepad, 0, sizeof(gamepad));
    if (controller) SDL_GameControllerClose(controller);
    if (joystick) SDL_JoystickClose(joystick);
}
#endif

static bool gamepad_axis_prethresholded; /* raw pads apply joy_*threshold instead */
static float CL_GamepadAxis(int16_t raw) {
    float const value = raw < 0 ? raw / 32768.0f : raw / 32767.0f;
    float deadzone = gamepad_axis_prethresholded ? 0.0f : Cvar_Value("cl_gamepad_deadzone", 0.2f);
    deadzone = MIN(0.9f, MAX(0.0f, deadzone));
    if (fabsf(value) <= deadzone) return 0.0f;
    return copysignf((fabsf(value) - deadzone) / (1.0f - deadzone), value);
}

static void CL_GamepadCenterCursor(void) {
    if (CL_GamepadModal()) return;
    size2_t const win = re.GetWindowSize();
    if (win.width <= 0 || win.height <= 0) return;
    /* The viewport is bottom-left-origin in normalized render coordinates,
     * whereas SDL cursor positions are top-left-origin window pixels. The WC3
     * command console occupies the bottom of the window, so window centre is
     * not the centre of the playable camera image. */
    rect_t const view = cl.viewDef.viewport;
    if (view.w <= 0.0f || view.h <= 0.0f) return;
    mouse.origin = (vec2_t){
        (view.x + view.w * 0.5f) * win.width,
        (1.0f - view.y - view.h * 0.5f) * win.height,
    };
    CL_UpdateHover(mouse.origin.x, mouse.origin.y);
    CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0,
                              (int)mouse.origin.x, (int)mouse.origin.y);
}

static void CL_GamepadExitStatusPanelMode(void) {
    gamepad.status_panel_mode = false;
    gamepad.status_stick_direction = -1;
    gamepad.status_stick_next_ms = 0;
    CL_GamepadCenterCursor();
}

static void CL_GamepadExitBuildQueueMode(void) {
    gamepad.build_queue_mode = false;
    gamepad.status_stick_direction = -1;
    gamepad.status_stick_next_ms = 0;
    CL_GamepadCenterCursor();
}

/* Use the same SDL mouse-event path as real clicks. The window manager, HUD
 * hit testing, minimap and normal world selection all retain their precedence. */
static void CL_GamepadDispatchPointer(uint32_t type, uint8_t button, int x, int y) {
    SDL_Event event = {0};
    event.type = type;
    if (type == SDL_MOUSEMOTION) {
        event.motion.which = 0;
        event.motion.x = x;
        event.motion.y = y;
    } else {
        event.button.button = button;
        event.button.state = type == SDL_MOUSEBUTTONDOWN ? SDL_PRESSED : SDL_RELEASED;
        event.button.clicks = CL_GAMEPAD_MOUSE_CLICKS;
        event.button.x = x;
        event.button.y = y;
    }
    SDL_PushEvent(&event);
}

/* A controller's final A-up can be queued immediately before its device-removal
 * event. If removal follows before the synthetic mouse-up is consumed, move
 * that release off all controls so it clears the press without activating it. */
static void CL_GamepadCancelARelease(void) {
    if (!gamepad_a_pointer_down) return;
    gamepad_a_cancel_release = true;
    if (!gamepad_a_release_pending) {
        gamepad_a_release_pending = true;
        CL_GamepadDispatchPointer(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT, -1, -1);
    }
}

static void CL_GamepadHandleARelease(SDL_Event *event) {
    if (!event || event->type != SDL_MOUSEBUTTONUP || event->button.button != SDL_BUTTON_LEFT ||
        event->button.clicks != CL_GAMEPAD_MOUSE_CLICKS || !gamepad_a_release_pending) return;
    if (gamepad_a_cancel_release) event->button.x = event->button.y = -1;
    gamepad_a_pointer_down = false;
    gamepad_a_release_pending = false;
    gamepad_a_cancel_release = false;
}

static void CL_GamepadClickAt(uint8_t button, vec2_t origin) {
    int const x = (int)origin.x, y = (int)origin.y;
    CL_GamepadDispatchPointer(SDL_MOUSEBUTTONDOWN, button, x, y);
    CL_GamepadDispatchPointer(SDL_MOUSEBUTTONUP, button, x, y);
}

static void CL_GamepadClick(uint8_t button) {
    CL_GamepadClickAt(button, mouse.origin);
}

static uint32_t CL_GamepadStartAHoldMs(void) {
    return (uint32_t)MAX(0, Cvar_Integer("cl_gamepad_start_a_hold_ms", 550));
}

static void CL_GamepadStartAChord(uint32_t time) {
    if (gamepad.start_a_chord) return;
    gamepad.start_a_chord = gamepad.start_used = true;
    gamepad.start_a_submitted = false;
    gamepad.start_a_pressed = time;
    if (gamepad_a_pointer_down) {
        CL_GamepadDispatchPointer(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT, -1, -1);
        gamepad_a_pointer_down = gamepad_a_release_pending = gamepad_a_cancel_release = false;
    }
}

static void CL_GamepadStartAFinish(uint32_t time) {
    if (!gamepad.start_a_chord || gamepad.start_a_submitted) return;
    gamepad.start_a_submitted = true;
    if ((uint32_t)(time - gamepad.start_a_pressed) >= CL_GamepadStartAHoldMs()) {
        CON_SubmitInput();
    } else if (cls.key_dest == key_console) {
        CON_CycleInput("cl_gamepad_start_a_cycle");
    }
}

static void CL_GamepadStartAFrame(uint32_t time) {
    if (!gamepad.start_a_chord || gamepad.start_a_submitted || !gamepad.start || !gamepad.a) return;
    if ((uint32_t)(time - gamepad.start_a_pressed) < CL_GamepadStartAHoldMs()) return;
    gamepad.start_a_submitted = true;
    CON_SubmitInput();
}

static void CL_GamepadStartXChord(void) {
    if (gamepad.start_x_chord) return;
    gamepad.start_x_chord = gamepad.start_used = true;
    CON_ToggleConsole();
}

static void CL_GamepadFaceX(bool down) {
    if (gamepad.x == down) return;
    gamepad.x = down;
    if (down) {
        if (gamepad.start) {
            CL_GamepadStartXChord();
            return;
        }
        if (gamepad.lb && !gamepad.start) {
            if (CL_GamepadStartAttackChord()) return;
        }
        gamepad.x_radial = SCR_GamepadRadialActive();
        if (gamepad.x_radial) return;
        return;
    }
    if (gamepad.start_x_chord) {
        gamepad.start_x_chord = false;
        gamepad.x_radial = false;
        return;
    }
    if (gamepad.x_attack_chord) {
        gamepad.x_attack_chord = false;
        gamepad.x_radial = false;
        return;
    }
    if (gamepad.x_radial) {
        gamepad.x_radial = false;
        SCR_GamepadRadialSecondaryClick();
        return;
    }
    CL_GamepadClick(SDL_BUTTON_RIGHT);
}

static void CL_GamepadRightStick(bool down) {
    if (down) Cmd_ExecuteString("zoomdefault");
}

/* Game modules provide command bindings in their config. Keep this input path
 * independent of the command vocabulary owned by any one game. */
static void CL_GamepadExecuteAction(cstring_t cvar, bool append_cursor_point) {
    cstring_t action = Cvar_String(cvar, "");
    char command[CMDARG_LEN];
    if (!action || !*action) return;
    if (append_cursor_point) {
        vec3_t point;
        if (!re.TraceLocation(&cl.viewDef, mouse.origin.x, mouse.origin.y, &point)) return;
        snprintf(command, sizeof(command), "%s %d %d", action, (int)point.x, (int)point.y);
    } else {
        strlcpy(command, action, sizeof(command));
    }
    Cmd_ExecuteString(command);
}

static void CL_GamepadAttackPoint(void) {
    uint32_t entity;
    vec3_t point;
    if (re.TraceEntity(&cl.viewDef, mouse.origin.x, mouse.origin.y, &entity)) {
        MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
        SZ_Printf(&cls.netchan.message, "attacktarget %u", entity);
        return;
    }
    if (!re.TraceLocation(&cl.viewDef, mouse.origin.x, mouse.origin.y, &point)) return;
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "attackpoint %d %d", (int)point.x, (int)point.y);
}

static bool CL_GamepadStartAttackChord(void) {
    if (gamepad.x_attack_chord) return true;
    gamepad.x_attack_chord = true;
    gamepad.x_radial = false;
    gamepad.lb_used = true;
    SCR_GamepadRadialCancel();
    CL_GamepadAttackPoint();
    return true;
}

static void CL_GamepadSelectFocusedSubgroup(void) {
    uint32_t entities[CL_SELECTION_CANDIDATE_LIMIT];
    uint32_t count = SCR_GamepadFocusedSubgroup(entities,
                                                sizeof(entities) / sizeof(entities[0]));
    if (count) CL_ApplySelectionCandidates(entities, count);
}

/* The client only sends candidates. The server's existing Select command
 * remains responsible for ownership, visibility and legal membership. */
static void CL_GamepadSelectChange(uint32_t const *ids, uint32_t count, int mode) {
    uint32_t result[CL_SELECTION_CANDIDATE_LIMIT];
    uint32_t n = 0;
    count = MIN(count, CL_SELECTION_CANDIDATE_LIMIT);
    if (mode != 0) FOR_LOOP(i, MIN(cl.selection.num_selected, MAX_SELECTED_ENTITIES)) {
        uint32_t id = cl.selection.entity_nums[i];
        bool remove = false;
        if (mode == -1) FOR_LOOP(j, count) if (ids[j] == id) { remove = true; break; }
        if (!remove && n < sizeof(result) / sizeof(result[0])) result[n++] = id;
    }
    if (mode >= 0) FOR_LOOP(i, count) {
        bool exists = false;
        FOR_LOOP(j, n) if (result[j] == ids[i]) { exists = true; break; }
        if (!exists && n < sizeof(result) / sizeof(result[0])) result[n++] = ids[i];
    }
    CL_ApplySelectionCandidates(result, n);
}

static bool CL_GamepadBulkSelectCandidate(entityState_t const *state, bool include_gatherers) {
    if (!state || !(state->flags & EF_UNIT) || (state->flags & EF_BUILDING)) return false;
    return include_gatherers || !(state->flags & EF_GATHERING);
}

static void CL_GamepadSelectVisible(bool include_gatherers) {
    uint32_t visible[MAX_CLIENT_ENTITIES];
    uint32_t selected[MAX_CLIENT_ENTITIES];
    size2_t const win = re.GetWindowSize();
    rect_t const view = { cl.viewDef.viewport.x * win.width,
        (1.0f - cl.viewDef.viewport.y - cl.viewDef.viewport.h) * win.height,
        cl.viewDef.viewport.w * win.width, cl.viewDef.viewport.h * win.height };
    uint32_t n = re.EntitiesInRect(&cl.viewDef, &view, sizeof(visible) / sizeof(visible[0]), visible);
    uint32_t selected_count = 0;
    FOR_LOOP(i, n) {
        uint32_t const id = visible[i];
        if (!id || id >= MAX_CLIENT_ENTITIES || selected_count >= MAX_CLIENT_ENTITIES) continue;
        entityState_t const *state = &cl.ents[id].current;
        if (!CL_GamepadBulkSelectCandidate(state, include_gatherers)) continue;
        selected[selected_count++] = id;
    }
    CL_ApplySelectionCandidates(selected, selected_count);
}

static void CL_GamepadDpadAction(int direction) {
    static cstring_t const actions[] = {
        "cl_gamepad_dpad_up_action", "cl_gamepad_dpad_right_action",
        "cl_gamepad_dpad_down_action", "cl_gamepad_dpad_left_action",
    };
    static cstring_t const cursor_point[] = {
        "cl_gamepad_dpad_up_cursor_point", "cl_gamepad_dpad_right_cursor_point",
        "cl_gamepad_dpad_down_cursor_point", "cl_gamepad_dpad_left_cursor_point",
    };
    if (direction < 0 || direction >= (int)(sizeof(actions) / sizeof(actions[0]))) return;
    CL_GamepadExecuteAction(actions[direction], Cvar_Integer(cursor_point[direction], 0) != 0);
}

static void CL_GamepadSameType(int mode) {
    uint32_t anchor;
    static uint32_t candidates[MAX_CLIENT_ENTITIES];
    uint32_t result[CL_SELECTION_CANDIDATE_LIMIT];
    uint32_t n, found = 0, target_type;
    size2_t const win = re.GetWindowSize();
    rect_t const view = { cl.viewDef.viewport.x * win.width,
        (1.0f - cl.viewDef.viewport.y - cl.viewDef.viewport.h) * win.height,
        cl.viewDef.viewport.w * win.width, cl.viewDef.viewport.h * win.height };
    if (!re.TraceEntity(&cl.viewDef, mouse.origin.x, mouse.origin.y, &anchor) ||
        !anchor || anchor >= MAX_CLIENT_ENTITIES) return;
    target_type = cl.ents[anchor].current.class_id;
    if (!target_type) return;
    n = MIN(re.EntitiesInRect(&cl.viewDef, &view, sizeof(candidates) / sizeof(candidates[0]), candidates),
            sizeof(candidates) / sizeof(candidates[0]));
    FOR_LOOP(i, n) {
        uint32_t id = candidates[i];
        if (id && id < MAX_CLIENT_ENTITIES && cl.ents[id].current.class_id == target_type &&
            found < sizeof(result) / sizeof(result[0]))
            result[found++] = id;
    }
    CL_GamepadSelectChange(result, found, mode);
}

static bool CL_GamepadProjectedPoint(vec3_t point, vec2_t *out) {
    float const *m = cl.viewDef.viewProjectionMatrix.v;
    size2_t const win = re.GetWindowSize();
    float cx = m[0] * point.x + m[4] * point.y + m[8] * point.z + m[12];
    float cy = m[1] * point.x + m[5] * point.y + m[9] * point.z + m[13];
    float cw = m[3] * point.x + m[7] * point.y + m[11] * point.z + m[15];
    if (cw <= 0.0001f) return false;
    out->x = (cl.viewDef.viewport.x + (cx / cw * 0.5f + 0.5f) * cl.viewDef.viewport.w) * win.width;
    out->y = (1.0f - cl.viewDef.viewport.y - (cy / cw * 0.5f + 0.5f) * cl.viewDef.viewport.h) * win.height;
    return true;
}

/* A held A paints units through a circular *screen-space* brush. Only when
 * held do we scan nearby rendered candidates; idle scanning is event-driven. */
static void CL_GamepadPaintFrame(void) {
    size2_t win;
    rect_t box;
    float radius;
    uint32_t visible[MAX_CLIENT_ENTITIES];
    uint32_t count, previous_painted_count;
    bool const was_painting = gamepad.paint;
    if (!gamepad.a || !CL_GameplayInputReady() || CL_GamepadPointTargetActive() || SCR_GamepadRadialActive() ||
        (uint32_t)(SDL_GetTicks() - gamepad.a_pressed) <
                 (uint32_t)MAX(0, Cvar_Integer("cl_gamepad_hold_ms", 180))) return;
    if (!was_painting) {
        gamepad.paint_remove = gamepad.lt;
        gamepad.paint_additive = gamepad.rt && !gamepad.paint_remove;
    }
    gamepad.paint = true;
    radius = MAX(24.0f, MIN(200.0f, Cvar_Value("cl_gamepad_paint_radius", 72)));
    SCR_GamepadSelectionCircle(mouse.origin, radius, true);
    win = re.GetWindowSize();
    if (win.width <= 0 || win.height <= 0) return;
    box = (rect_t){ mouse.origin.x - radius, mouse.origin.y - radius, radius * 2, radius * 2 };
    count = re.EntitiesInRect(&cl.viewDef, &box, sizeof(visible) / sizeof(visible[0]), visible);
    count = MIN(count, sizeof(visible) / sizeof(visible[0]));
    previous_painted_count = gamepad.painted_count;
    FOR_LOOP(i, count) {
        uint32_t id = visible[i];
        vec2_t screen;
        bool exists = false;
        if (!id || id >= MAX_CLIENT_ENTITIES || !cl.ents[id].current.model ||
            !CL_GamepadProjectedPoint(cl.ents[id].current.origin, &screen)) continue;
        float dx = screen.x - mouse.origin.x, dy = screen.y - mouse.origin.y;
        if (dx * dx + dy * dy > radius * radius) continue;
        FOR_LOOP(j, gamepad.painted_count) if (gamepad.painted[j] == id) { exists = true; break; }
        if (!exists && gamepad.painted_count < sizeof(gamepad.painted) / sizeof(gamepad.painted[0]))
            gamepad.painted[gamepad.painted_count++] = id;
    }
    /* Preserve the current selection until the brush first touches a unit.
     * LT latches remove mode, RT additive mode; otherwise the first hit replaces
     * selection and subsequent newly touched units extend that painted set. */
    if (gamepad.painted_count > 0 &&
        (!was_painting || gamepad.painted_count != previous_painted_count)) {
        if (gamepad.paint_remove)
            CL_GamepadSelectChange(gamepad.painted, gamepad.painted_count, -1);
        else if (gamepad.paint_additive)
            CL_GamepadSelectChange(gamepad.painted, gamepad.painted_count, 1);
        else
            CL_ApplySelectionCandidates(gamepad.painted, gamepad.painted_count);
    }
}

static void CL_GamepadFaceA(bool down, uint32_t time) {
    if (down) {
        if (gamepad.a) return;
        if (gamepad.start) {
            gamepad.a = true;
            gamepad.a_pressed = time;
            CL_GamepadStartAChord(time);
            return;
        }
        if (gamepad.rt) gamepad.rt_used = true;
        gamepad.a = true; gamepad.a_pressed = time;
        gamepad.painted_count = 0;
        gamepad.paint = gamepad.paint_additive = gamepad.paint_remove = false;
        if (gamepad.lt) gamepad.lt_used = true;
        gamepad.a_origin = mouse.origin;
        if (SCR_GamepadRadialActive()) return;
        if (CL_GamepadModal()) {
            gamepad_a_pointer_down = true;
            CL_GamepadDispatchPointer(SDL_MOUSEBUTTONDOWN, SDL_BUTTON_LEFT,
                    (int)gamepad.a_origin.x, (int)gamepad.a_origin.y);
        }
        return;
    }
    if (!gamepad.a) return;
    gamepad.a = false;
    SCR_GamepadSelectionCircle(mouse.origin, 0, false);
    if (gamepad.start_a_chord) {
        CL_GamepadStartAFinish(time);
        gamepad.start_a_chord = false;
        gamepad.start_a_submitted = false;
        gamepad.start_a_pressed = 0;
        return;
    }
    if (gamepad_a_pointer_down && !(gamepad_a_cancel_release && gamepad_a_release_pending &&
                                    CL_GamepadPointTargetActive())) {
        gamepad_a_release_pending = true;
        if (CL_GamepadModal())
            CL_GamepadDispatchPointer(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT,
                                      (int)gamepad.a_origin.x, (int)gamepad.a_origin.y);
        else {
            gamepad_a_cancel_release = true;
            CL_GamepadDispatchPointer(SDL_MOUSEBUTTONUP, SDL_BUTTON_LEFT, -1, -1);
        }
        return;
    }
    if (SCR_GamepadRadialActive()) {
        gamepad.left_stick_neutral_required = gamepad.lx != 0.0f || gamepad.ly != 0.0f;
        SCR_GamepadRadialRelease();
        /* A radial command can enter point-target mode. X is ignored while
         * the radial owns input, so make sure the next A click starts from a
         * valid gameplay cursor position instead of the initial (0, 0). */
        if (CL_GamepadPointTargetActive()) CL_GamepadCenterCursor();
        else {
            /* The server's cursor-target stats arrive after the command
             * response. Recenter once that state reaches the next snapshot. */
            gamepad.radial_target_center_pending = true;
            gamepad.radial_target_center_started = time;
        }
        gamepad.last_a_released = 0;
        return;
    }
    if (CL_GamepadModal()) {
        gamepad.last_a_released = 0;
        return;
    }
    if (CL_GamepadPointTargetActive()) {
        gamepad.last_a_released = 0;
        CL_GamepadClickAt(SDL_BUTTON_LEFT, gamepad.a_origin);
        return;
    }
    if (gamepad.status_panel_mode) {
        gamepad.last_a_released = 0;
        CL_GamepadClickAt(SDL_BUTTON_LEFT, gamepad.a_origin);
        CL_GamepadExitStatusPanelMode();
        return;
    }
    if (gamepad.build_queue_mode) {
        gamepad.last_a_released = 0;
        CL_GamepadClickAt(SDL_BUTTON_LEFT, gamepad.a_origin);
        CL_GamepadExitBuildQueueMode();
        return;
    }
    if (!CL_GameplayInputReady()) { gamepad.last_a_released = 0; return; }
    if (gamepad.paint) {
        /* The paint path already replaced selection continuously while A was held. */
        gamepad.last_a_released = 0;
        return;
    } else if (gamepad.last_a_released && time - gamepad.last_a_released <=
                                     (uint32_t)MAX(0, Cvar_Integer("cl_gamepad_double_ms", 350))) {
        CL_GamepadSameType(gamepad.rt ? 1 : 0);
        gamepad.last_a_released = 0;
    } else if (gamepad.rt) {
        uint32_t ent;
        if (re.TraceEntity(&cl.viewDef, mouse.origin.x, mouse.origin.y, &ent))
            CL_GamepadSelectChange(&ent, 1, 1);
        gamepad.last_a_released = 0;
    } else {
        CL_GamepadClickAt(SDL_BUTTON_LEFT, gamepad.a_origin);
    }
    if (!gamepad.rt) gamepad.last_a_released = time;
}

static void CL_GamepadFaceB(bool down, uint32_t time) {
    if (down) { if (gamepad.b) return; gamepad.b = true; if (gamepad.rt) gamepad.rt_used = true; return; }
    if (!gamepad.b) return;
    gamepad.b = false;
    if (SCR_GamepadRadialActive()) {
        gamepad.left_stick_neutral_required = gamepad.lx != 0.0f || gamepad.ly != 0.0f;
        SCR_GamepadRadialCancel();
        return;
    }
    if (gamepad.status_panel_mode) {
        CL_GamepadExitStatusPanelMode();
        return;
    }
    if (gamepad.build_queue_mode) {
        CL_GamepadExitBuildQueueMode();
        return;
    }
    if (gamepad.rt && CL_GameplayInputReady()) {
        if (gamepad.last_b_released && time - gamepad.last_b_released <=
            (uint32_t)MAX(0, Cvar_Integer("cl_gamepad_double_ms", 350))) {
            CL_GamepadSameType(-1);
            gamepad.last_b_released = 0;
        } else {
            uint32_t ent;
            if (re.TraceEntity(&cl.viewDef, mouse.origin.x, mouse.origin.y, &ent))
                CL_GamepadSelectChange(&ent, 1, -1);
        }
        gamepad.last_b_released = time;
    } else {
        /* Escape goes through normal key dispatch, including modal windows. */
        CL_InputKeyEvent(K_ESCAPE, 0, true, time);
        CL_InputKeyEvent(K_ESCAPE, 0, false, time);
    }
}

static void CL_GamepadDpad(int d, bool down, uint32_t time) {
    /* Up=0, right=1, down=2, left=3. Groups occupy 1..4 in this order. */
    if (down) {
        if (gamepad.down_dpad[d]) return;
        gamepad.down_dpad[d] = true; gamepad.dpad_pressed[d] = time;
        gamepad.dpad_group_assigned[d] = false;
        if (gamepad.rt) gamepad.rt_used = true;
        if (gamepad.start) {
            static cstring_t const actions[] = {
                "cl_gamepad_start_dpad_up_action", "cl_gamepad_start_dpad_right_action",
                "cl_gamepad_start_dpad_down_action", "cl_gamepad_start_dpad_left_action",
            };
            CL_GamepadExecuteAction(actions[d], false);
            return;
        }
        if (gamepad.status_panel_mode || gamepad.build_queue_mode) {
            vec2_t destination;
            bool const moved = gamepad.build_queue_mode
                ? SCR_GamepadBuildQueueMove(d, &destination)
                : SCR_GamepadStatusPanelMove(d, &destination);
            if (moved) {
                mouse.origin = destination;
                CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0,
                                          (int)destination.x, (int)destination.y);
            }
            return;
        }
        if (CL_GamepadModal() || SCR_GamepadRadialActive()) {
            if (gamepad.y || SCR_GamepadRadialActive()) return;
            if (CL_MenuActive() && cls.key_dest == key_menu && menu.GamepadNavigate) {
                int x, y;
                if (menu.GamepadNavigate(d, (int)mouse.origin.x, (int)mouse.origin.y, &x, &y)) {
                    mouse.origin = (vec2_t){ (float)x, (float)y };
                    CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0, x, y);
                    return;
                }
            }
            vec2_t dest_ui;
            vec2_t const from_ui = SCR_ScreenToUI((int)mouse.origin.x, (int)mouse.origin.y);
            bool const navigated = CL_WindowModalActive()
                ? CL_WindowGamepadNavigate(d, from_ui, &dest_ui)
                : SCR_GamepadNavigate(d, from_ui, &dest_ui);
            uiCanvas_t const *canvas = CL_Canvas();
            vec2_t const dest_pixels = {
                canvas->scene.w > 0.0f ? dest_ui.x * canvas->window.width / canvas->scene.w : 0.0f,
                canvas->scene.h > 0.0f ? dest_ui.y * canvas->window.height / canvas->scene.h : 0.0f
            };
            if (navigated) {
                mouse.origin = dest_pixels;
                CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0,
                                          (int)dest_pixels.x, (int)dest_pixels.y);
            } else if (CL_MenuActive() && cls.key_dest == key_menu) {
                /* Native menus expose keyboard focus but not server-authored
                 * layout frames; forward their ordinary arrow navigation. */
                keyCode_t key = d == 0 ? K_UPARROW : d == 1 ? K_RIGHTARROW :
                                d == 2 ? K_DOWNARROW : K_LEFTARROW;
                CL_InputKeyEvent(key, 0, true, time);
                CL_InputKeyEvent(key, 0, false, time);
            }
            return;
        }
        if (gamepad.lt) {
            gamepad.dpad_hero_shortcut[d] = true;
            gamepad.lt_used = true;
            if (gamepad.rt) gamepad.rt_used = true;
            if (CL_GameplayInputReady()) {
                keyCode_t const key = (keyCode_t)(K_F1 + d);
                CL_InputKeyEvent(key, 0, true, time);
                CL_InputKeyEvent(key, 0, false, time);
            }
            return;
        }
        if (gamepad.rt) return; /* decide tap vs hold at release */
        if (!CL_GameplayInputReady()) return;
        CL_GamepadDpadAction(d);
        return;
    }
    if (!gamepad.down_dpad[d]) return;
    gamepad.down_dpad[d] = false;
    if (gamepad.dpad_group_assigned[d]) {
        gamepad.dpad_group_assigned[d] = false;
        return;
    }
    if (gamepad.dpad_hero_shortcut[d]) {
        gamepad.dpad_hero_shortcut[d] = false;
        return;
    }
    if (gamepad.start || !gamepad.rt || !CL_GameplayInputReady() || CL_GamepadModal()) return;
    char command[40];
    bool assign = time - gamepad.dpad_pressed[d] >=
        (uint32_t)MAX(0, Cvar_Integer("cl_gamepad_group_hold_ms", 550));
    snprintf(command, sizeof(command), assign ? "group assign %d" : "group %d", d + 1);
    Cmd_ExecuteString(command);
}

static void CL_GamepadStatusPanelMove(int direction) {
    vec2_t destination;
    if (!SCR_GamepadStatusPanelMove(direction, &destination)) return;
    mouse.origin = destination;
    CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0, (int)destination.x, (int)destination.y);
}

static SDL_GameControllerButton CL_GamepadFace(SDL_GameControllerButton button) {
    if (!Cvar_Integer("cl_gamepad_nintendo", 0)) return button;
    if (button == SDL_CONTROLLER_BUTTON_A) return SDL_CONTROLLER_BUTTON_B;
    if (button == SDL_CONTROLLER_BUTTON_B) return SDL_CONTROLLER_BUTTON_A;
    if (button == SDL_CONTROLLER_BUTTON_X) return SDL_CONTROLLER_BUTTON_Y;
    if (button == SDL_CONTROLLER_BUTTON_Y) return SDL_CONTROLLER_BUTTON_X;
    return button;
}

/* Built-in controller roles. Nothing reaches them by button identity: config.cfg
 * binds each physical button to a verb with `bind`. */
static void CL_GamepadRole(int button, bool down, uint32_t ts) {
    /* A Start press is a tap unless another controller button joins it. This
     * keeps the Start action deferred until release, so modifier chords win. */
    if (down && gamepad.start && button != SDL_CONTROLLER_BUTTON_START)
        gamepad.start_used = true;
    if (button == CL_GAMEPAD_LT) {
                if (down && !gamepad.lt) {
                    gamepad.lt_used = gamepad.start || gamepad.rt || gamepad.y || SCR_GamepadRadialActive();
                    if (gamepad.start) CL_GamepadExecuteAction("cl_gamepad_start_left_trigger_action", false);
                    if (gamepad.rt) {
                        gamepad.rt_used = true;
                        if (!gamepad.start && !gamepad.y && !SCR_GamepadRadialActive() &&
                            CL_GameplayInputReady()) CL_GamepadSelectFocusedSubgroup();
                    }
                }
                if (!down && gamepad.lt) {
                    if (!gamepad.lt_used && CL_GameplayInputReady())
                        CL_GamepadExecuteAction("cl_gamepad_left_trigger_tap_action", false);
                    gamepad.lt_used = false;
                }
                gamepad.lt = down;
        return;
    }
    if (button == CL_GAMEPAD_RT) {
                if (down && !gamepad.rt) {
                    gamepad.rt_used = gamepad.start || gamepad.y || SCR_GamepadRadialActive();
                    if (gamepad.start) CL_GamepadExecuteAction("cl_gamepad_start_right_trigger_action", false);
                    else if (SCR_GamepadRadialActive()) SCR_GamepadRadialNextPage();
                    if (gamepad.lt) {
                        gamepad.lt_used = true;
                        gamepad.rt_used = true;
                        if (!gamepad.start && !gamepad.y && !SCR_GamepadRadialActive() &&
                            CL_GameplayInputReady()) CL_GamepadSelectFocusedSubgroup();
                    }
                }
                if (!down && gamepad.rt) {
                    if (!gamepad.rt_used && CL_GameplayInputReady())
                        CL_GamepadExecuteAction("cl_gamepad_right_trigger_tap_action", false);
                    gamepad.rt_used = false;
                }
                gamepad.rt = down;
        return;
    }
    if (down && gamepad.lt) gamepad.lt_used = true;
    if (down && !gamepad.status_panel_mode && !gamepad.build_queue_mode &&
        button != SDL_CONTROLLER_BUTTON_LEFTSHOULDER) CL_GamepadCenterCursor();
    if (button == SDL_CONTROLLER_BUTTON_DPAD_UP || button == SDL_CONTROLLER_BUTTON_DPAD_DOWN ||
        button == SDL_CONTROLLER_BUTTON_DPAD_LEFT || button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
        int const dir = button == SDL_CONTROLLER_BUTTON_DPAD_UP ? 0 :
                        button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT ? 1 :
                        button == SDL_CONTROLLER_BUTTON_DPAD_DOWN ? 2 : 3;
        CL_GamepadDpad(dir, down, ts);
        return;
    }
    switch (button) {
        case SDL_CONTROLLER_BUTTON_BACK:
            if (gamepad.back == down) break;
            gamepad.back = down;
            if (down) {
                if (gamepad.start) {
                    Cmd_ExecuteString("quit");
                } else {
                    CL_InputKeyEvent(K_ESCAPE, 0, true, ts);
                    CL_InputKeyEvent(K_ESCAPE, 0, false, ts);
                }
            }
            break;
        case SDL_CONTROLLER_BUTTON_A: CL_GamepadFaceA(down, ts); break;
        case SDL_CONTROLLER_BUTTON_B: CL_GamepadFaceB(down, ts); break;
        case SDL_CONTROLLER_BUTTON_X: CL_GamepadFaceX(down); break;
        case SDL_CONTROLLER_BUTTON_Y:
            if (gamepad.y == down) break;
            if (down && gamepad.rt) gamepad.rt_used = true;
            gamepad.y = down;
            if (down) {
                gamepad.y_pressed = ts;
                gamepad.y_radial_hold = false;
                gamepad.y_radial_closed = SCR_GamepadRadialActive();
                if (gamepad.lb && !gamepad.start) {
                    gamepad.y_repeat_spell = true;
                    gamepad.y_radial_hold = true;
                    gamepad.y_repeat_build_waiting = true;
                    gamepad.y_repeat_build_held = false;
                    gamepad.lb_used = true;
                    SCR_GamepadRadialCancel();
                    CL_GamepadExecuteAction("cl_gamepad_repeat_cast_action", false);
                    break;
                }
                if (gamepad.y_radial_closed) {
                    gamepad.left_stick_neutral_required = gamepad.lx != 0.0f || gamepad.ly != 0.0f;
                    gamepad.y_radial_hold = true;
                    SCR_GamepadRadialCancel();
                }
            } else {
                if (gamepad.y_repeat_spell) {
                    gamepad.y_repeat_spell = false;
                    bool const held = Cvar_Integer("cl_gamepad_radial_hold_confirm", 1) &&
                        ts - gamepad.y_pressed >= CL_GAMEPAD_RADIAL_HOLD_MS;
                    gamepad.y_repeat_build_held = held;
                    if (!CL_GamepadRepeatBuildRadial(held)) {
                        gamepad.y_repeat_build_waiting = true;
                        gamepad.y_radial_hold = false;
                    }
                    break;
                }
                if (gamepad.y_radial_closed) {
                    gamepad.y_radial_closed = false;
                    gamepad.y_radial_hold = false;
                    break;
                }
                bool const held = Cvar_Integer("cl_gamepad_radial_hold_confirm", 1) &&
                    (gamepad.y_radial_hold ||
                     ts - gamepad.y_pressed >= CL_GAMEPAD_RADIAL_HOLD_MS);
                if (held) {
                    if (!SCR_GamepadRadialActive() && CL_GameplayInputReady() && cl.selection.num_selected)
                        SCR_GamepadRadialOpen();
                    if (SCR_GamepadRadialActive()) {
                        SCR_GamepadRadialSetAxis(gamepad.lx, gamepad.ly);
                        gamepad.left_stick_neutral_required = gamepad.lx != 0.0f || gamepad.ly != 0.0f;
                        SCR_GamepadRadialRelease();
                    }
                } else if (!SCR_GamepadRadialActive() && CL_GameplayInputReady() && cl.selection.num_selected) {
                    SCR_GamepadRadialOpen();
                }
                gamepad.y_radial_hold = false;
                gamepad.y_radial_closed = false;
            }
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
            if (gamepad.rb == down) break;
            gamepad.rb = down;
            if (down) {
                gamepad.rb_used = gamepad.start;
                if (gamepad.start) CL_GamepadExecuteAction("cl_gamepad_start_right_shoulder_action", false);
            } else {
                if (!gamepad.rb_used && !gamepad.start && CL_GameplayInputReady()) {
                    uint32_t const double_ms = (uint32_t)MAX(0, Cvar_Integer("cl_gamepad_double_ms", 350));
                    if (gamepad.last_rb_released &&
                        ts - gamepad.last_rb_released <= double_ms) {
                        CL_GamepadSelectVisible(true);
                        gamepad.last_rb_released = 0;
                    } else {
                        CL_GamepadSelectVisible(false);
                        gamepad.last_rb_released = ts;
                    }
                }
                gamepad.rb_used = false;
            }
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
            if (gamepad.lb == down) break;
            gamepad.lb = down;
            if (down) {
                if (gamepad.build_queue_mode) {
                    CL_GamepadExitBuildQueueMode();
                    gamepad.lb_used = true;
                    break;
                }
                gamepad.lb_used = false;
                gamepad.lb_pressed = ts;
                if (gamepad.start) CL_GamepadExecuteAction("cl_gamepad_start_left_shoulder_action", false);
                else if (gamepad.y) {
                    gamepad.y_repeat_spell = true;
                    gamepad.y_radial_hold = true;
                    gamepad.y_repeat_build_waiting = true;
                    gamepad.y_repeat_build_held = false;
                    gamepad.lb_used = true;
                    SCR_GamepadRadialCancel();
                    CL_GamepadExecuteAction("cl_gamepad_repeat_cast_action", false);
                } else if (gamepad.x) (void)CL_GamepadStartAttackChord();
            } else if (!gamepad.start &&
                       ts - gamepad.lb_pressed <= CL_GAMEPAD_LB_TAP_MS &&
                       !gamepad.lb_used && CL_GameplayInputReady()) {
                gamepad.status_panel_mode = false;
                gamepad.build_queue_mode = false;
                gamepad.status_stick_direction = -1;
                gamepad.status_stick_next_ms = 0;
                if (SCR_GamepadBuildQueueCursor(&mouse.origin)) gamepad.build_queue_mode = true;
                else if (SCR_GamepadStatusPanelCursor(&mouse.origin)) gamepad.status_panel_mode = true;
                if (gamepad.status_panel_mode || gamepad.build_queue_mode)
                    CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0,
                        (int)mouse.origin.x, (int)mouse.origin.y);
                else CL_GamepadCenterCursor();
            }
            gamepad.lb_used = false;
            break;
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK:
            CL_GamepadRightStick(down);
            break;
        case SDL_CONTROLLER_BUTTON_LEFTSTICK:
            CL_GamepadLeftStickCamera(down);
            break;
        case SDL_CONTROLLER_BUTTON_START:
            if (gamepad.start == down) break;
            gamepad.start = down;
            if (down && gamepad.back) {
                gamepad.start_used = true;
                Cmd_ExecuteString("quit");
            }
            if (down && (gamepad.a || gamepad.x)) {
                if (gamepad.a) CL_GamepadStartAChord(ts);
                if (gamepad.x) CL_GamepadStartXChord();
            }
            if (down && (gamepad.a || gamepad.x || gamepad.rb || gamepad.lb || gamepad.lt || gamepad.rt ||
                         gamepad.down_dpad[0] || gamepad.down_dpad[1] ||
                         gamepad.down_dpad[2] || gamepad.down_dpad[3]))
                gamepad.start_used = true;
            if (!down && gamepad.start_a_chord && gamepad.a) {
                CL_GamepadStartAFinish(ts);
                gamepad.start_a_chord = false;
                gamepad.start_a_pressed = 0;
            }
            if (!down && !gamepad.start_used)
                CL_GamepadExecuteAction("cl_gamepad_start_tap_action", false);
            if (!down) gamepad.start_used = false;
            if (down && gamepad.rt) gamepad.rt_used = true;
            if (down && gamepad.lt) gamepad.lt_used = true;
            if (down && gamepad.rb) gamepad.rb_used = true;
            break;
        case SDL_CONTROLLER_BUTTON_GUIDE: break;
        default: break;
    }
}

/* Controller verbs. +select and +smart are the mouse commands themselves: bound
 * to a controller key they take the pad route (virtual cursor, paint, radial). */
static struct { cstring_t name; int role; } const gamepad_commands[] = {
    {"cancel", SDL_CONTROLLER_BUTTON_B}, {"radial", SDL_CONTROLLER_BUTTON_Y},
    {"portraitcamera", SDL_CONTROLLER_BUTTON_LEFTSTICK},
    {"statuspanel", SDL_CONTROLLER_BUTTON_LEFTSHOULDER}, {"selectvisible", SDL_CONTROLLER_BUTTON_RIGHTSHOULDER},
    {"selectremove", CL_GAMEPAD_LT}, {"selectadd", CL_GAMEPAD_RT},
    {"system", SDL_CONTROLLER_BUTTON_START}, {"escape", SDL_CONTROLLER_BUTTON_BACK},
    {"dpadup", SDL_CONTROLLER_BUTTON_DPAD_UP}, {"dpadright", SDL_CONTROLLER_BUTTON_DPAD_RIGHT},
    {"dpaddown", SDL_CONTROLLER_BUTTON_DPAD_DOWN}, {"dpadleft", SDL_CONTROLLER_BUTTON_DPAD_LEFT},
};

static uint32_t CL_GamepadCommandTime(void) {
    return Cmd_Argc() >= 3 ? (uint32_t)strtoul(Cmd_Argv(2), NULL, 10) : SDL_GetTicks();
}

static void CL_GamepadCommand_f(void) {
    cstring_t name = Cmd_Argv(0);
    FOR_LOOP(i, sizeof(gamepad_commands) / sizeof(*gamepad_commands))
        if (!strcasecmp(gamepad_commands[i].name, name + 1)) {
            CL_GamepadRole(gamepad_commands[i].role, name[0] == '+', CL_GamepadCommandTime());
            return;
        }
}

/* True when a mouse command was triggered by a controller key (JOY*, AUX*). */
static bool CL_GamepadKeyCommand(int role, bool down) {
    int const key = Cmd_Argc() >= 2 ? atoi(Cmd_Argv(1)) : 0;
    if (key < K_JOY_A || key > K_AUX32) return false;
    CL_GamepadRole(role, down, CL_GamepadCommandTime());
    return true;
}

#ifndef __EMSCRIPTEN__
static SDL_JoystickID CL_GamepadInstance(void) {
    if (gamepad.controller) return SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gamepad.controller));
    if (gamepad.joystick) return SDL_JoystickInstanceID(gamepad.joystick);
    return -1;
}
#endif

/* Controller events are consumed before the mouse/touch dispatch loop. */
static bool CL_GamepadEvent(SDL_Event const *event) {
    bool down;
    SDL_GameControllerButton button;
    if (event->type == SDL_CONTROLLERDEVICEADDED || event->type == SDL_JOYDEVICEADDED) {
#ifndef __EMSCRIPTEN__
        CL_GamepadOpen(event->cdevice.which);
#endif
        return true;
    }
    if (event->type == SDL_CONTROLLERDEVICEREMOVED || event->type == SDL_JOYDEVICEREMOVED) {
#ifndef __EMSCRIPTEN__
        if (CL_GamepadInstance() == event->cdevice.which) CL_GamepadDetach();
#endif
        return true;
    }
#ifndef __EMSCRIPTEN__
    if (event->type == SDL_JOYBUTTONDOWN || event->type == SDL_JOYBUTTONUP ||
        event->type == SDL_JOYHATMOTION || event->type == SDL_JOYAXISMOTION) {
        /* Raw pads only; mapped controllers report through SDL_CONTROLLER*. */
        if (!gamepad.joystick || !Cvar_Integer("cl_gamepad", 0) ||
            SDL_JoystickInstanceID(gamepad.joystick) != event->jbutton.which) return true;
        if (event->type == SDL_JOYBUTTONDOWN || event->type == SDL_JOYBUTTONUP) {
            if (event->jbutton.button < 32)
                CL_GamepadKey(K_AUX1 + event->jbutton.button, event->type == SDL_JOYBUTTONDOWN, event->jbutton.timestamp);
        } else if (event->type == SDL_JOYHATMOTION) {
            static uint8_t const hat_bits[4] = {SDL_HAT_UP, SDL_HAT_RIGHT, SDL_HAT_DOWN, SDL_HAT_LEFT};
            if (event->jhat.hat != 0) return true;
            FOR_LOOP(i, 4) {
                bool const now = (event->jhat.value & hat_bits[i]) != 0;
                if (now != ((gamepad.hat & hat_bits[i]) != 0))
                    CL_GamepadKey(K_AUX1 + 28 + (int)i, now, event->jhat.timestamp); /* Q2: POV = AUX29..32 */
            }
            gamepad.hat = event->jhat.value;
        } else {
            static int const logical[5] = {-1, SDL_CONTROLLER_AXIS_LEFTY, SDL_CONTROLLER_AXIS_RIGHTY,
                                           SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_RIGHTX};
            int const raw_axis = event->jaxis.axis;
            if (raw_axis >= JOY_MAX_AXES) return true;
            int const code = joy_map.control[raw_axis];
            if (code >= 1 && code <= 4) {
                float n = event->jaxis.value < 0 ? event->jaxis.value / 32768.0f : event->jaxis.value / 32767.0f;
                if (joy_map.relative[raw_axis]) { /* trackball: speed from the change since last event */
                    float const delta = (float)(event->jaxis.value - gamepad.raw_last[raw_axis]);
                    gamepad.raw_last[raw_axis] = event->jaxis.value;
                    n = MAX(-1.0f, MIN(1.0f, delta / 1024.0f));
                }
                n = fabsf(n) < joy_map.threshold[code] ? 0.0f : n * joy_map.sensitivity[code];
                n = MAX(-1.0f, MIN(1.0f, n));
                SDL_Event axis = {0};
                axis.type = SDL_CONTROLLERAXISMOTION;
                axis.caxis.timestamp = event->jaxis.timestamp;
                axis.caxis.which = event->jaxis.which;
                axis.caxis.axis = logical[code];
                axis.caxis.value = (int16_t)(n * 32767.0f);
                gamepad_axis_prethresholded = true;
                CL_GamepadEvent(&axis);
                gamepad_axis_prethresholded = false;
                if (joy_map.relative[raw_axis]) { /* hold one frame, then release */
                    int const l = logical[code] == SDL_CONTROLLER_AXIS_LEFTX ? 0 : logical[code] == SDL_CONTROLLER_AXIS_LEFTY ? 1 :
                                  logical[code] == SDL_CONTROLLER_AXIS_RIGHTX ? 2 : 3;
                    gamepad.rel_live[l] = n != 0.0f;
                    gamepad.rel_age[l] = 0;
                }
            }
        }
        return true;
    }
#endif
    if (event->type != SDL_CONTROLLERBUTTONDOWN && event->type != SDL_CONTROLLERBUTTONUP &&
        event->type != SDL_CONTROLLERAXISMOTION) return false;
#ifdef __EMSCRIPTEN__
    /* The browser JS sampler is the sole source of WC3 controller events.
     * Ignore SDL's own browser joystick events to avoid duplicate actions. */
    if (!gamepad.web_dispatch || !gamepad.web_connected || !Cvar_Integer("cl_gamepad", 0)) return true;
#else
    if (CL_GamepadInstance() < 0 || !Cvar_Integer("cl_gamepad", 0) ||
        CL_GamepadInstance() !=
                (event->type == SDL_CONTROLLERAXISMOTION ? event->caxis.which : event->cbutton.which))
        return true;
#endif
    if (event->type == SDL_CONTROLLERAXISMOTION) {
        float axis = CL_GamepadAxis(event->caxis.value);
        switch (event->caxis.axis) {
            case SDL_CONTROLLER_AXIS_LEFTX: gamepad.lx = axis; break;
            case SDL_CONTROLLER_AXIS_LEFTY: gamepad.ly = axis; break;
            case SDL_CONTROLLER_AXIS_RIGHTX: gamepad.rx = axis; break;
            case SDL_CONTROLLER_AXIS_RIGHTY: gamepad.ry = axis; break;
            case SDL_CONTROLLER_AXIS_TRIGGERLEFT:
                CL_GamepadPress(CL_GAMEPAD_LT, axis > 0.5f, event->caxis.timestamp);
                break;
            case SDL_CONTROLLER_AXIS_TRIGGERRIGHT:
                CL_GamepadPress(CL_GAMEPAD_RT, axis > 0.5f, event->caxis.timestamp);
                break;
            default: break;
        }
        if (gamepad.left_stick_neutral_required && gamepad.lx == 0.0f && gamepad.ly == 0.0f)
            gamepad.left_stick_neutral_required = false;
        if (axis != 0 && !CL_GamepadModal() && !gamepad.status_panel_mode && !gamepad.build_queue_mode)
            CL_GamepadCenterCursor();
        if (SCR_GamepadRadialActive()) SCR_GamepadRadialSetAxis(gamepad.lx, gamepad.ly);
        return true;
    }
    down = event->type == SDL_CONTROLLERBUTTONDOWN;
    button = (SDL_GameControllerButton)event->cbutton.button;
    if (button != SDL_CONTROLLER_BUTTON_DPAD_UP && button != SDL_CONTROLLER_BUTTON_DPAD_DOWN &&
        button != SDL_CONTROLLER_BUTTON_DPAD_LEFT && button != SDL_CONTROLLER_BUTTON_DPAD_RIGHT)
        button = CL_GamepadFace(button);
    CL_GamepadPress(button, down, event->cbutton.timestamp);
    return true;
}

#ifdef __EMSCRIPTEN__
/* Reconstruct SDL2 controller events from the page-owned shared snapshot.
 * A latched press with an already released button becomes a down/up pair.
 * Triggers are axes in SDL2 and receive an equivalent short analogue pulse. */
static void CL_GamepadWebFrame(void) {
    webGamepadSnapshot_t state;
    SDL_Event event = {0};
    uint32_t const now = SDL_GetTicks();
    Web_GamepadRead(&state);
    if (!state.connected) {
        if (gamepad.web_connected) CL_GamepadReset();
        gamepad.web_connected = false;
        gamepad.web_buttons = 0;
        memset(gamepad.web_axes, 0, sizeof(gamepad.web_axes));
        return;
    }
    if (gamepad.web_connected && gamepad.web_generation != state.generation)
        CL_GamepadReset(); /* A replacement pad must not inherit held Y/RT/etc. */
    if (!gamepad.web_connected || gamepad.web_generation != state.generation) {
        gamepad.web_connected = true;
        gamepad.web_generation = state.generation;
        gamepad.web_buttons = 0;
        memset(gamepad.web_axes, 0, sizeof(gamepad.web_axes));
    }
    gamepad.web_dispatch = true;
    FOR_LOOP(button, SDL_CONTROLLER_BUTTON_MAX) {
        uint32_t const bit = 1u << button;
        bool const was = (gamepad.web_buttons & bit) != 0;
        bool const down = (state.buttons & bit) != 0;
        bool const pressed = (state.pressed & bit) != 0;
        event.cbutton.timestamp = now;
        event.cbutton.button = button;
        if ((!was && down) || pressed) {
            event.type = SDL_CONTROLLERBUTTONDOWN;
            CL_GamepadEvent(&event);
        }
        if ((was || pressed) && !down) {
            event.type = SDL_CONTROLLERBUTTONUP;
            CL_GamepadEvent(&event);
        }
    }
    FOR_LOOP(axis, BZ_WEB_GAMEPAD_AXES) {
        int16_t const value = (int16_t)MAX(-32768, MIN(32767, state.axes[axis]));
        uint32_t const latch = axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT ? BZ_WEB_GAMEPAD_TRIG_LEFT :
                               axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT ? BZ_WEB_GAMEPAD_TRIG_RIGHT : 0;
        event.type = SDL_CONTROLLERAXISMOTION;
        event.caxis.timestamp = now;
        event.caxis.axis = axis;
        if (latch && (state.pressed & latch) && value <= 16384) {
            event.caxis.value = 32767;
            CL_GamepadEvent(&event);
        }
        if (value != gamepad.web_axes[axis] || (latch && (state.pressed & latch))) {
            event.caxis.value = value;
            CL_GamepadEvent(&event);
        }
        gamepad.web_axes[axis] = value;
    }
    gamepad.web_buttons = state.buttons;
    gamepad.web_dispatch = false;
}
#endif

static void CL_GamepadFrame(float dt) {
    CL_GamepadStartAFrame(SDL_GetTicks());
#ifdef __EMSCRIPTEN__
    if (!Cvar_Integer("cl_gamepad", 0)) {
        if (gamepad.web_connected) CL_GamepadReset();
        gamepad.web_connected = false;
        return;
    }
    CL_GamepadWebFrame();
#else
    if (!gamepad.controller && !gamepad.joystick && Cvar_Integer("cl_gamepad", 0) &&
        (SDL_WasInit(SDL_INIT_GAMECONTROLLER) & SDL_INIT_GAMECONTROLLER))
        FOR_LOOP(i, SDL_NumJoysticks()) CL_GamepadOpen(i);
    if (!Cvar_Integer("cl_gamepad", 0)) {
        if (gamepad.controller || gamepad.joystick) CL_GamepadDetach();
        return;
    }
#endif
    if (!CL_GamepadConnected()) return;
#ifndef __EMSCRIPTEN__
    FOR_LOOP(l, 4) {
        static int const axes[4] = {SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY,
                                    SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY};
        if (!gamepad.rel_live[l]) continue;
        if (gamepad.rel_age[l]++ < 1) continue;
        gamepad.rel_live[l] = false;
        SDL_Event zero = {0};
        zero.type = SDL_CONTROLLERAXISMOTION;
        zero.caxis.which = CL_GamepadInstance();
        zero.caxis.axis = axes[l];
        CL_GamepadEvent(&zero);
    }
#endif
    if (gamepad.rt && !gamepad.start && CL_GameplayInputReady() && !CL_GamepadModal()) {
        uint32_t const now = SDL_GetTicks();
        uint32_t const hold_ms = (uint32_t)MAX(0, Cvar_Integer("cl_gamepad_group_hold_ms", 550));
        FOR_LOOP(d, 4) {
            if (!gamepad.down_dpad[d] || gamepad.dpad_group_assigned[d] ||
                (uint32_t)(now - gamepad.dpad_pressed[d]) < hold_ms) continue;
            char command[40];
            snprintf(command, sizeof(command), "group assign %d", d + 1);
            Cmd_ExecuteString(command);
            gamepad.dpad_group_assigned[d] = true;
        }
    }
    CL_GamepadFinishRadialTargetCenter(SDL_GetTicks());
    if (gamepad.y_repeat_build_waiting) {
        uint32_t const now = SDL_GetTicks();
        if (CL_GamepadPointTargetActive() ||
            (!gamepad.y && (uint32_t)(now - gamepad.y_pressed) > 2000)) {
            gamepad.y_repeat_build_waiting = false;
        } else if (SCR_GamepadRadialHasOrderedItems()) {
            bool const held = gamepad.y_repeat_build_held ||
                (gamepad.y && Cvar_Integer("cl_gamepad_radial_hold_confirm", 1) &&
                 now - gamepad.y_pressed >= CL_GAMEPAD_RADIAL_HOLD_MS);
            if (!gamepad.y || held) CL_GamepadRepeatBuildRadial(!gamepad.y && held);
        }
    }
    if (Cvar_Integer("cl_gamepad_radial_hold_confirm", 1) && gamepad.y && !gamepad.y_radial_hold &&
        SDL_GetTicks() - gamepad.y_pressed >= CL_GAMEPAD_RADIAL_HOLD_MS) {
        gamepad.y_radial_hold = true;
        if (!SCR_GamepadRadialActive() && CL_GameplayInputReady() && cl.selection.num_selected)
            SCR_GamepadRadialOpen();
    }
    if (SCR_GamepadRadialActive()) SCR_GamepadRadialSetAxis(gamepad.lx, gamepad.ly);
    if (CL_GamepadModal()) {
        float speed = Cvar_Value("cl_gamepad_menu_cursor_speed", 600);
        if (!gamepad.y && !SCR_GamepadRadialActive() && !gamepad.left_stick_neutral_required &&
            (gamepad.lx || gamepad.ly) && dt > 0.0f) {
            size2_t const win = re.GetWindowSize();
            mouse.origin.x = MIN(win.width - 1.0f, MAX(0.0f, mouse.origin.x + gamepad.lx * dt * speed));
            mouse.origin.y = MIN(win.height - 1.0f, MAX(0.0f, mouse.origin.y + gamepad.ly * dt * speed));
            CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0, (int)mouse.origin.x, (int)mouse.origin.y);
        }
        return;
    }
    if (gamepad.status_panel_mode || gamepad.build_queue_mode) {
        float const ax = fabsf(gamepad.lx), ay = fabsf(gamepad.ly);
        int direction = -1;
        uint32_t const now = SDL_GetTicks();
        if (MAX(ax, ay) >= 0.5f)
            direction = ax > ay ? (gamepad.lx > 0.0f ? 1 : 3) :
                                  (gamepad.ly > 0.0f ? 2 : 0);
        if (direction < 0) {
            gamepad.status_stick_direction = -1;
            gamepad.status_stick_next_ms = 0;
        } else if (direction != gamepad.status_stick_direction ||
                   (int32_t)(now - gamepad.status_stick_next_ms) >= 0) {
            if (gamepad.build_queue_mode) {
                vec2_t destination;
                if (SCR_GamepadBuildQueueMove(direction, &destination)) {
                    mouse.origin = destination;
                    CL_GamepadDispatchPointer(SDL_MOUSEMOTION, 0,
                        (int)destination.x, (int)destination.y);
                }
            } else CL_GamepadStatusPanelMove(direction);
            gamepad.status_stick_direction = direction;
            gamepad.status_stick_next_ms = now + 180;
        }
        return;
    }
    if (!CL_GameplayInputReady() && !SCR_GamepadRadialActive()) return;
    CL_GamepadPaintFrame();
    if (dt > 0) {
        /* Coalesce analog zoom changes; avoid sending one tiny camera packet
         * every display frame while the stick is held off centre. */
        if (!SCR_GamepadRadialActive())
            gamepad.zoom_accumulator -= gamepad.ry * Cvar_Value("cl_gamepad_zoom_rate", 3.0f) * dt;
        if (fabsf(gamepad.zoom_accumulator) >= CL_GAMEPAD_ZOOM_UPDATE_STEPS) {
            CL_ZoomSteps(gamepad.zoom_accumulator, false);
            gamepad.zoom_accumulator = 0.0f;
        }
    }
}

/* Commands share a typed controller contract; each game decides how its player can move. */
static void CL_SendInput(inputCmd_t const *cmd) {
    MSG_WriteByte(&cls.netchan.message, clc_input);
    MSG_WriteInput(&cls.netchan.message, cmd);
}

/* A game may publish player-local camera preferences without teaching the
 * universal client its cvar names. Send them before `begin` so the game can
 * apply them to the initial server-authored camera sample. */
void CL_SendCameraPreference(void) {
    float user_default, user_maximum;
    if (!CL_GameCameraPreferences(&user_default, &user_maximum) ||
        !isfinite(user_default) || user_default < 0.0f ||
        !isfinite(user_maximum) || user_maximum < 0.0f) return;
    CL_SendInput(&(inputCmd_t){ .action = BZ_INPUT_CAMERA_PREFERENCE,
        .camera_preference = { user_default, user_maximum } });
}

/* Keep immediate orbit feedback separate from the authoritative delta-compressed player state. */
static void CL_SendView(vec3_t angles, float dist) {
    cl.camera_prediction.view = true;
    cl.camera_prediction.angles = angles;
    cl.camera_prediction.distance = dist;
    cl.camera_prediction.view_ms = cl.time;
    FOR_LOOP(i, 2) {
        cl.viewDef.camerastate[i].viewangles = angles;
        cl.viewDef.camerastate[i].distance = dist;
    }
    CL_SendInput(&(inputCmd_t){ .action = BZ_INPUT_VIEW, .view = { angles, dist } });
}

/* Relative travel distinguishes a context click from a drag even while SDL locks the pointer. */
static void CL_LookMotion(SDL_MouseMotionEvent const *motion) {
    if (!input.look || !CL_GameplayInputReady()) return;
    float speed = Cvar_Value("cl_mouse_speed", 0.18f);
    float lo = Cvar_Value("cl_camera_min_pitch", -85), hi = Cvar_Value("cl_camera_max_pitch", 85);
    vec3_t angles = cl.viewDef.camerastate[0].viewangles;
    input.travel.x += motion->xrel; input.travel.y += motion->yrel;
    angles.x = remainderf(angles.x, 360.0f);
    angles.z = remainderf(angles.z - motion->xrel * speed, 360.0f);
    angles.x = MAX(lo, MIN(hi, angles.x + motion->yrel * speed));
    CL_SendView(angles, cl.viewDef.camerastate[0].distance);
}

/* Native context cursors are an independent presentation option, unrelated to camera or selection. */
static void CL_UpdateCursor(void) {
    if (!Cvar_Integer("cl_context_cursor", 0)) return;
    if (!input.arrow) {
        input.arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
        input.cross = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_CROSSHAIR);
        input.hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
        if (!input.arrow || !input.cross || !input.hand)
            Com_Error(ERR_FATAL, "Input cursor creation failed: %s", SDL_GetError());
    }
    bool hostile = false;
    FOR_LOOP(i, cl.viewDef.num_entities)
        if (cl.viewDef.entities[i].number == cl.hover_entity) hostile = cl.viewDef.entities[i].flags & RF_HOSTILE;
    SDL_SetCursor(!cl.hover_entity ? input.arrow : hostile ? input.cross : input.hand);
}

static bool CL_ClickTravel(vec2_t delta) {
    float limit = Cvar_Value("cl_click_threshold", 10);
    return delta.x * delta.x + delta.y * delta.y <= limit * limit;
}

static void IN_LookDown(void) {
    if (!CL_GameplayInputReady() || CL_MouseOverGameplayUI()) return;
    input.look = true; input.travel = (vec2_t){0};
    SDL_SetRelativeMouseMode(SDL_TRUE);
}

/* Config can attach a game command to a look-button click without coupling the camera to that game. */
static void IN_LookUp(void) {
    bool click = input.look && CL_ClickTravel(input.travel);
    input.look = false;
    SDL_SetRelativeMouseMode(SDL_FALSE);
    cstring_t cmd = Cvar_String("cl_look_command", "");
    if (!click || !*cmd || !CL_GameplayInputReady() || CL_MouseOverGameplayUI()) return;
    uint32_t entnum;
    if (!re.TraceEntity(&cl.viewDef, mouse.origin.x, mouse.origin.y, &entnum)) {
        if (!cl.selection.num_selected) return;
        entnum = cl.selection.entity_nums[0];
    }
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "%s %u", cmd, entnum);
}

/* Optional click-to-attack binding uses the same click threshold as selection and look. */
static void IN_AttackDown(void) {
    input.select = CL_GameplayInputReady() && !CL_MouseOverGameplayUI();
    input.down = mouse.origin;
}

static void IN_AttackUp(void) {
    bool held = input.select;
    input.select = false;
    if (!held || !CL_GameplayInputReady() || CL_MouseOverGameplayUI()) return;
    vec2_t delta = {mouse.origin.x - input.down.x, mouse.origin.y - input.down.y};
    uint32_t entnum;
    if (!CL_ClickTravel(delta) || !re.TraceEntity(&cl.viewDef, mouse.origin.x, mouse.origin.y, &entnum)) return;
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "attack %u", entnum);
}

static void IN_ForwardDown(void) { input.buttons |= BZ_MOVE_FORWARD; }
static void IN_ForwardUp(void) { input.buttons &= ~BZ_MOVE_FORWARD; }
static void IN_BackDown(void) { input.buttons |= BZ_MOVE_BACK; }
static void IN_BackUp(void) { input.buttons &= ~BZ_MOVE_BACK; }
static void IN_MoveLeftDown(void) { input.buttons |= BZ_MOVE_LEFT; }
static void IN_MoveLeftUp(void) { input.buttons &= ~BZ_MOVE_LEFT; }
static void IN_MoveRightDown(void) { input.buttons |= BZ_MOVE_RIGHT; }
static void IN_MoveRightUp(void) { input.buttons &= ~BZ_MOVE_RIGHT; }

/* Cancel held controls at ownership transitions, including a stop for a previously moving actor. */
void CL_ResetInput(void) {
    if (input.sent && cls.state == ca_active)
        CL_SendInput(&(inputCmd_t){ .action = BZ_INPUT_MOVE });
    input.buttons = input.sent = 0;
    overlay_a = overlay_b = false; overlay_all_keys = 0;
    cl.camera_prediction.active = cl.camera_prediction.view = false;
    input.select = input.look = camera_drag.active = smart_click_active = false;
    input.last_select_entity = input.last_select_ms = 0;
    cam_west = cam_east = cam_north = cam_south = false;
    CL_GamepadResetHeld();

    cl.selection.in_progress = false;
    cl.hover_entity = 0;
    CL_EndMinimapDrag();
    if (SDL_GetRelativeMouseMode()) SDL_SetRelativeMouseMode(SDL_FALSE);
}

/* All controls run together. Bindings and individual options determine which controls are active. */
static void CL_InputFrame(void) {
    uint32_t now = SDL_GetTicks(), msec = input.last_ms ? MIN(now - input.last_ms, BZ_INPUT_MAX_MSEC) : 0;
    input.last_ms = now;
    if (!CL_GameplayInputReady()) {
        if (!gamepad_unready_reset) {
            float const lx = gamepad.lx, ly = gamepad.ly;
            bool const keep_cursor_axis = input.focus && CL_GamepadModal();
            CL_ResetInput();
            if (keep_cursor_axis) { gamepad.lx = lx; gamepad.ly = ly; }
            gamepad_unready_reset = true;
        }
        CL_GamepadFrame(msec / 1000.0f);
        return;
    }
    gamepad_unready_reset = false;
    uint32_t bits = input.buttons;
    if (Cvar_Integer("cl_move_mouse", 0) && input.select && input.look) bits |= BZ_MOVE_FORWARD;
    if (bits || input.sent) CL_SendInput(&(inputCmd_t){ .action = BZ_INPUT_MOVE, .move = { bits, msec } });
    input.sent = bits;
    CL_GamepadFrame(msec / 1000.0f);
    CL_ScrollFrame();
}

/* Generic local display categories; each game authors eligible entities and binds controls. */
static void IN_OverlayADown(void) { overlay_a = true; }
static void IN_OverlayAUp(void) { overlay_a = false; }
static void IN_OverlayBDown(void) { overlay_b = true; }
static void IN_OverlayBUp(void) { overlay_b = false; }
static uint32_t CL_OverlayKeyBit(void) {
    int key = atoi(Cmd_Argv(1));
    return key == K_LALT ? 1u : key == K_RALT ? 2u : 4u;
}
static void IN_OverlayAllDown(void) { overlay_all_keys |= CL_OverlayKeyBit(); }
static void IN_OverlayAllUp(void) { overlay_all_keys &= ~CL_OverlayKeyBit(); }
bool CL_EntityOverlayAllHeld(void) { return overlay_all_keys != 0; }
uint32_t CL_EntityOverlayMask(void) {
    uint32_t mask = 0;
    if (overlay_all_keys) return EF_OVERLAY_A | EF_OVERLAY_B | EF_OVERLAY_C;
    if (overlay_a || Cvar_Integer("cl_entity_overlay_default", 0)) mask |= EF_OVERLAY_A;
    if (overlay_b) mask |= EF_OVERLAY_B;
    return mask;
}

static bool CL_OrderQueueModifierDown(void) {
    return (SDL_GetModState() & (KMOD_LSHIFT | KMOD_RSHIFT)) != 0;
}

static bool CL_IsShiftKey(int sym) {
    return sym == SDLK_LSHIFT || sym == SDLK_RSHIFT;
}

static void CL_SendOrderQueueRelease(void) {
    cstring_t command = CL_GameOrderQueueReleaseCommand();
    if (cls.state != ca_active || !command) return;
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "%s", command);
}

static void CL_SendOrderQueueReleaseOnShiftUp(int sym, SDL_Keymod mods) {
    if (!CL_IsShiftKey(sym) || cls.state != ca_active) return;
    /* SDL backends differ on whether KEYUP's modifier snapshot still includes
     * the key being released. Remove that key explicitly and only notify when
     * neither Shift remains held. */
    if (sym == SDLK_LSHIFT) mods &= ~KMOD_LSHIFT;
    if (sym == SDLK_RSHIFT) mods &= ~KMOD_RSHIFT;
    if (mods & (KMOD_LSHIFT | KMOD_RSHIFT)) return;
    CL_SendOrderQueueRelease();
}

static bool CL_TracePan(float x, float y, vec3_t *point) {
    return Cvar_Integer("cl_camera_pan_plane", 0)
        ? re.TraceCameraPlane(&cl.viewDef, x, y, point) : re.TraceLocation(&cl.viewDef, x, y, point);
}


static void CL_BeginPan(float x, float y) {
    if (!CL_GameplayInputReady()) {
        camera_drag.active = false;
        return;
    }
    camera_drag.sent = false;
    camera_drag.active = CL_TracePan(x, y, &camera_drag.anchor);
}

static void CL_UpdatePan(float x, float y) {
    vec3_t point;
    vec2_t position;

    if (!CL_GameplayInputReady()) {
        camera_drag.active = false;
        return;
    }
    if (!camera_drag.active) {
        CL_BeginPan(x, y);
        return;
    }
    if (!CL_TracePan(x, y, &point)) {
        return;
    }

    position.x = cl.viewDef.camerastate[0].origin.x + camera_drag.anchor.x - point.x;
    position.y = cl.viewDef.camerastate[0].origin.y + camera_drag.anchor.y - point.y;
    CL_SetCameraPosition(position);
    camera_drag.sent = true;
}

static void CL_EndPan(void) {
    camera_drag.active = false;
}

/* The pan trace uses the view matrix built at the last render while
 * CL_SetCameraPosition moves the camera origin immediately, so a second pan
 * update in the same input pass would re-apply the whole offset (two fingers
 * send one motion event each per frame: the pan then overshoots, oscillates,
 * and runs off to the map edge). Motion only records the latest pan point;
 * CL_Input applies it once after draining SDL events. */
static struct {
    bool pending;
    vec2_t point;
} pan_motion;

static void CL_QueuePan(float x, float y) {
    pan_motion.pending = true;
    pan_motion.point = (vec2_t){ x, y };
}

static void CL_FlushPan(void) {
    if (!pan_motion.pending) return;
    pan_motion.pending = false;
    if (camera_drag.active) CL_UpdatePan(pan_motion.point.x, pan_motion.point.y);
}

/* SDL may deliver both fingers' motions in a single poll. Multiplying their
 * distance ratios and applying the result once avoids intermediate zoom jumps
 * when both contacts translate together (pan without a net pinch). */
static struct {
    bool pending;
    float ratio;
} pinch_motion;

static void CL_QueuePinch(float ratio) {
    if (!isfinite(ratio) || ratio <= 0.0f) return;
    if (!pinch_motion.pending) {
        pinch_motion.pending = true;
        pinch_motion.ratio = ratio;
    } else {
        pinch_motion.ratio *= ratio;
    }
}

static void CL_ZoomRatio(float ratio);
static void CL_FlushPinch(void) {
    if (!pinch_motion.pending) return;
    float ratio = pinch_motion.ratio;
    pinch_motion.pending = false;
    if (fabsf(ratio - 1.0f) > 0.0001f) CL_ZoomRatio(ratio);
}

/* Direct touch uses the normal mouse/UI pipeline, not SDL-synthesized mouse
 * events. Two contacts cancel the first left press: a stationary, short
 * two-finger tap becomes one right click; travel beyond the tap slop pans.
 * Indirect trackpads keep their ordinary mouse/wheel input. */
#define TOUCH_TWO_FINGER_TAP_MS 350u
#define TOUCH_TWO_FINGER_SLOP 0.02f /* fraction of shorter SDL window axis */
#define TOUCH_PINCH_SLOP 0.04f      /* deliberate separation change to start zoom */
#define TOUCH_PINCH_STEP 0.01f      /* separation change per subsequent zoom */
#define TOUCH_PINCH_FINGER_SLOP 0.012f /* each finger must move against the other */
#define TOUCH_PINCH_MIN_SPAN 0.04f /* ignore near-overlapping contacts */
static struct {
    SDL_TouchID device;
    SDL_FingerID id[2];
    bool pan_blocked;
    vec2_t pos[2], start_pos[2], pinch_reference[2];
    vec2_t pan_origin, tap_midpoint;
    float pinch_start_span, pinch_last_span;
    uint32_t count, first_down_ms;
    uint32_t pressed_unit, pressed_generation, pressed_class;
    uint16_t pressed_model;
    uint8_t pressed_owner;
    bool gesture, panning, pinching, tap_candidate, first_moved, pointer_down, pointer_on_ui;
    bool pan_moved[2], awaiting_partner;
    uint32_t mouse_buttons;
} touch_pan;

static bool CL_TouchIsDirect(SDL_TouchID touch) {
    return SDL_GetTouchDeviceType(touch) == SDL_TOUCH_DEVICE_DIRECT;
}
static bool (*touch_is_direct)(SDL_TouchID) = CL_TouchIsDirect;

/* Discard the entire outstanding XY gesture, including a midpoint already
 * waiting for the second finger. Never replay its old anchor on unlock.
 * Zoom, explicit targeting and stationary taps retain their own policies. */
void CL_YieldManualFocus(void) {
    CL_EndMinimapDrag();
    CL_EndPan();
    pan_motion.pending = touch_pan.panning = false;
    if (touch_pan.gesture) touch_pan.pan_blocked = true;
}

static vec2_t CL_TouchPanCenter(void) {
    return (vec2_t){ (touch_pan.pos[0].x + touch_pan.pos[1].x) * 0.5f,
                     (touch_pan.pos[0].y + touch_pan.pos[1].y) * 0.5f };
}

static float CL_TouchSpan(void) {
    return hypotf(touch_pan.pos[0].x - touch_pan.pos[1].x,
                  touch_pan.pos[0].y - touch_pan.pos[1].y);
}

/* A pan is delivered as two independent SDL motion events, sometimes in
 * different input polls. Temporary separation changes alone must not zoom.
 * Require both fingers to move in opposite directions along their original
 * separation axis. Remove shared translation from the reference positions so
 * a deliberate pinch still works after a camera pan. */
static void CL_TouchUpdatePinch(size2_t win) {
    float span = CL_TouchSpan();
    float short_axis = MIN(win.width, win.height);
    float min_span = short_axis * TOUCH_PINCH_MIN_SPAN;
    float axis_x, axis_y, move0, move1, common;
    float finger_slop = short_axis * (touch_pan.pinching ? 0.004f : TOUCH_PINCH_FINGER_SLOP);

    if (touch_pan.pinch_start_span < min_span) return;
    if (span < min_span) {
        /* Crossing fingers must not create an unbounded zoom ratio. */
        touch_pan.pinch_last_span = 0.0f;
        return;
    }
    if (touch_pan.pinch_last_span < min_span) {
        touch_pan.pinch_last_span = span;
        touch_pan.pinch_reference[0] = touch_pan.pos[0];
        touch_pan.pinch_reference[1] = touch_pan.pos[1];
        return;
    }

    axis_x = (touch_pan.start_pos[1].x - touch_pan.start_pos[0].x) / touch_pan.pinch_start_span;
    axis_y = (touch_pan.start_pos[1].y - touch_pan.start_pos[0].y) / touch_pan.pinch_start_span;
    move0 = (touch_pan.pos[0].x - touch_pan.pinch_reference[0].x) * axis_x +
            (touch_pan.pos[0].y - touch_pan.pinch_reference[0].y) * axis_y;
    move1 = (touch_pan.pos[1].x - touch_pan.pinch_reference[1].x) * axis_x +
            (touch_pan.pos[1].y - touch_pan.pinch_reference[1].y) * axis_y;

    if ((move0 > 0 && move1 > 0) || (move0 < 0 && move1 < 0)) {
        /* Both fingers travel together: rebase their shared pan without
         * treating whichever SDL event arrived first as a zoom gesture. */
        common = move0 > 0 ? MIN(move0, move1) : MAX(move0, move1);
        FOR_LOOP(i, 2) {
            touch_pan.pinch_reference[i].x += common * axis_x;
            touch_pan.pinch_reference[i].y += common * axis_y;
        }
        touch_pan.pinch_last_span = span;
        return;
    }
    if (!((move0 < -finger_slop && move1 > finger_slop) ||
          (move0 > finger_slop && move1 < -finger_slop))) return;
    if (fabsf(span - touch_pan.pinch_last_span) <= short_axis *
            (touch_pan.pinching ? TOUCH_PINCH_STEP : TOUCH_PINCH_SLOP)) return;

    touch_pan.pinching = true;
    touch_pan.tap_candidate = false;
    CL_QueuePinch(touch_pan.pinch_last_span / span);
    touch_pan.pinch_last_span = span;
    touch_pan.pinch_reference[0] = touch_pan.pos[0];
    touch_pan.pinch_reference[1] = touch_pan.pos[1];
}

static bool CL_TouchMovedBeyondSlop(vec2_t start, vec2_t end, size2_t win) {
    float slop = MIN(win.width, win.height) * TOUCH_TWO_FINGER_SLOP;
    float dx = end.x - start.x, dy = end.y - start.y;
    return dx * dx + dy * dy > slop * slop;
}

/* Produce zero, one, or two mouse events. A two-finger right-click must emit
 * both button edges into the normal input pipeline in the same SDL poll pass;
 * queuing a fake SDL mouse-up would risk dropping it on focus changes. */
static uint32_t CL_TouchFingerEvent(SDL_TouchFingerEvent const *finger, SDL_Event pointer[2]) {
    size2_t win = re.GetWindowSize();
    vec2_t pos = { finger->x * win.width, finger->y * win.height };
    int32_t slot = -1;

    if (!touch_is_direct(finger->touchId) || win.width <= 0 || win.height <= 0) return 0;
    if (touch_pan.count && touch_pan.device != finger->touchId) return 0;
    FOR_LOOP(i, touch_pan.count) if (touch_pan.id[i] == finger->fingerId) slot = (int32_t)i;

    switch (finger->type) {
        case SDL_FINGERDOWN:
            if (slot >= 0) return 0;
            if (touch_pan.count >= 2) {
                /* A third contact (even briefly) invalidates a two-finger tap. */
                touch_pan.tap_candidate = false;
                return 0;
            }
            if (!touch_pan.count) {
                touch_pan.device = finger->touchId;
                touch_pan.first_down_ms = finger->timestamp;
                touch_pan.pressed_unit = 0;
                touch_pan.gesture = touch_pan.panning = touch_pan.pinching = touch_pan.tap_candidate = false;
                touch_pan.first_moved = touch_pan.pan_blocked = false;
                touch_pan.pointer_on_ui = CL_MenuActive() ||
                    CL_MouseOverGameplayUIAt((int)pos.x, (int)pos.y);
            }
            touch_pan.id[touch_pan.count] = finger->fingerId;
            touch_pan.pos[touch_pan.count] = pos;
            touch_pan.start_pos[touch_pan.count++] = pos;
            if (touch_pan.count == 1 && !touch_pan.mouse_buttons) {
                touch_pan.pointer_down = true;
                pointer[0] = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN,
                    .timestamp = finger->timestamp, .which = SDL_TOUCH_MOUSEID,
                    .button = SDL_BUTTON_LEFT, .x = (int)pos.x, .y = (int)pos.y } };
                return 1;
            }
            if (touch_pan.count == 2 && CL_GameplayInputReady() &&
                !touch_pan.mouse_buttons && !touch_pan.pointer_on_ui) {
                /* Never turn a prior single-finger drag into a right click. */
                bool first_dragged = CL_TouchMovedBeyondSlop(touch_pan.start_pos[0],
                                                            touch_pan.pos[0], win);
                /* The second contact also owns its HUD hit. Still cancel
                 * the first press and permit a pan, never a midpoint click. */
                touch_pan.tap_candidate = !touch_pan.gesture && !touch_pan.first_moved &&
                                          !first_dragged && !CL_MouseOverGameplayUIAt((int)pos.x, (int)pos.y);
                touch_pan.gesture = true;
                touch_pan.pan_moved[0] = touch_pan.pan_moved[1] = touch_pan.awaiting_partner = false;
                touch_pan.pan_origin = touch_pan.tap_midpoint = CL_TouchPanCenter();
                touch_pan.pinch_start_span = touch_pan.pinch_last_span = CL_TouchSpan();
                touch_pan.pinching = false;
                touch_pan.pinch_reference[0] = touch_pan.pos[0];
                touch_pan.pinch_reference[1] = touch_pan.pos[1];
                touch_pan.start_pos[0] = touch_pan.pos[0];
                touch_pan.start_pos[1] = touch_pan.pos[1];
                if (CL_LocalTouchFocusFixed()) touch_pan.pan_blocked = true;
                input.select = false;
                cl.selection.in_progress = false;
                CL_EndMinimapDrag();
                if (touch_pan.pointer_down) {
                    touch_pan.pointer_down = false;
                    pointer[0] = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONUP,
                        .timestamp = finger->timestamp, .which = SDL_TOUCH_MOUSEID,
                        .button = SDL_BUTTON_LEFT, .x = (int)touch_pan.pos[0].x,
                        .y = (int)touch_pan.pos[0].y } };
                    return 1;
                }
            }
            return 0;
        case SDL_FINGERMOTION: {
            if (slot < 0) return 0;
            vec2_t previous = touch_pan.pos[slot];
            touch_pan.pos[slot] = pos;
            if (touch_pan.gesture && touch_pan.count == 2) {
                touch_pan.pan_moved[slot] = true;
                CL_TouchUpdatePinch(win);
                if (CL_TouchMovedBeyondSlop(touch_pan.start_pos[slot], pos, win)) {
                    touch_pan.tap_candidate = false;
                    if (!touch_pan.panning && !touch_pan.pan_blocked) {
                        /* Anchor to the original midpoint so crossing the tap
                         * threshold does not discard the first part of a drag. */
                        CL_BeginPan(touch_pan.pan_origin.x, touch_pan.pan_origin.y);
                        touch_pan.panning = camera_drag.active;
                    }
                }
                if (touch_pan.panning) {
                    vec2_t center = CL_TouchPanCenter();
                    /* The first motion can queue a tentative pan before
                     * the other finger confirms a centered pinch. Do not
                     * publish a manual focus for zoom alone. An established
                     * pan can still return all the way to its origin. */
                    if (touch_pan.pinching && !camera_drag.sent &&
                        !CL_TouchMovedBeyondSlop(touch_pan.pan_origin, center, win))
                        pan_motion.pending = false;
                    else
                        CL_QueuePan(center.x, center.y);
                }
            } else if (touch_pan.gesture) {
                /* A finger can still travel after its partner has lifted. */
                if (CL_TouchMovedBeyondSlop(touch_pan.start_pos[slot], pos, win))
                    touch_pan.tap_candidate = false;
            } else if (slot == 0 && touch_pan.pointer_down) {
                if (CL_TouchMovedBeyondSlop(touch_pan.start_pos[0], pos, win))
                    touch_pan.first_moved = true;
                pointer[0] = (SDL_Event){ .motion = { .type = SDL_MOUSEMOTION,
                    .timestamp = finger->timestamp, .which = SDL_TOUCH_MOUSEID,
                    .x = (int)pos.x, .y = (int)pos.y,
                    .xrel = (int)(pos.x - previous.x), .yrel = (int)(pos.y - previous.y) } };
                return 1;
            }
            return 0;
        }
        case SDL_FINGERUP: {
            if (slot < 0) return 0;
            if (touch_pan.gesture &&
                CL_TouchMovedBeyondSlop(touch_pan.start_pos[slot], pos, win))
                touch_pan.tap_candidate = false;
            bool release = slot == 0 && touch_pan.pointer_down;
            touch_pan.id[slot] = touch_pan.id[touch_pan.count - 1];
            touch_pan.pos[slot] = touch_pan.pos[touch_pan.count - 1];
            touch_pan.start_pos[slot] = touch_pan.start_pos[touch_pan.count - 1];
            if (--touch_pan.count < 2 && touch_pan.gesture) {
                /* Flush the final pan/zoom when contacts lift in the same
                 * input poll. Never emit a click for an admitted pinch. */
                if (touch_pan.panning) {
                    CL_FlushPan();
                    CL_EndPan();
                    touch_pan.panning = false;
                }
                CL_FlushPinch();
                touch_pan.pinching = false;
            }
            bool right_tap = !touch_pan.count && touch_pan.gesture &&
                touch_pan.tap_candidate && !touch_pan.mouse_buttons &&
                (uint32_t)(finger->timestamp - touch_pan.first_down_ms) <= TOUCH_TWO_FINGER_TAP_MS &&
                CL_GameplayInputReady();
            vec2_t tap = touch_pan.tap_midpoint;
            if (!touch_pan.count) {
                touch_pan.gesture = touch_pan.tap_candidate = false;
                touch_pan.pointer_on_ui = false;
            }
            if (release) {
                /* A long press still resolves entirely at release. */
                if ((uint32_t)(finger->timestamp - touch_pan.first_down_ms) > TOUCH_TWO_FINGER_TAP_MS)
                    touch_pan.pressed_unit = 0;
                touch_pan.pointer_down = false;
                pointer[0] = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONUP,
                    .timestamp = finger->timestamp, .which = SDL_TOUCH_MOUSEID,
                    .button = SDL_BUTTON_LEFT, .x = (int)pos.x, .y = (int)pos.y } };
                return 1;
            }
            if (right_tap) {
                pointer[0] = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN,
                    .timestamp = finger->timestamp, .which = SDL_TOUCH_MOUSEID,
                    .button = SDL_BUTTON_RIGHT, .x = (int)tap.x, .y = (int)tap.y } };
                pointer[1] = pointer[0];
                pointer[1].button.type = SDL_MOUSEBUTTONUP;
                return 2;
            }
            return 0;
        }
    }
    return 0;
}

static void CL_SendSmartPointCommand(float x, float y) {
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, CL_OrderQueueModifierDown()
        ? "smartpoint %d %d queue" : "smartpoint %d %d", (int)x, (int)y);
}

static void CL_SendSmartCommand(float x, float y) {
    uint32_t entnum;
    vec2_t minimap_point;
    vec3_t point;
    bool have_point = false;

    if (!CL_GameplayInputReady()) {
        return;
    }
    /* The minimap is authored HUD, but Smart-bound clicks there are point
     * orders rather than blocked UI clicks. Resolve it before the generic
     * HUD guard and reuse the ordinary Smart point-order command. */
    if (re.TraceMinimap(x, y, &minimap_point)) {
        CL_SendSmartPointCommand(minimap_point.x, minimap_point.y);
        return;
    }
    if (CL_MouseOverGameplayUI()) {
        return;
    }
    if (re.TraceEntity(&cl.viewDef, x, y, &entnum)) {
        /* Preserve the clicked ground point for walkable bridge fallback, but
         * keep entity picking first so repeated model clicks retain the stable
         * pre-bridge input path. */
        have_point = re.TraceLocation(&cl.viewDef, x, y, &point);
        MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
        if (have_point)
            SZ_Printf(&cls.netchan.message, CL_OrderQueueModifierDown()
                ? "smart %d %d %d queue" : "smart %d %d %d", entnum, (int)point.x, (int)point.y);
        else
            SZ_Printf(&cls.netchan.message, CL_OrderQueueModifierDown()
                ? "smart %d queue" : "smart %d", entnum);
    } else if ((have_point = re.TraceLocation(&cl.viewDef, x, y, &point))) {
        CL_SendSmartPointCommand(point.x, point.y);
    }
}

static void IN_PanDown(void) {
    if (camera_drag.active)
        return;
    CL_BeginPan(mouse.origin.x, mouse.origin.y);
}

static void IN_PanUp(void) {
    CL_EndPan();
}

static void IN_SmartDown(void) {
    if (CL_GamepadKeyCommand(SDL_CONTROLLER_BUTTON_X, true)) return;
    if (!CL_GameplayInputReady()) {
        smart_click_active = false;
        return;
    }
    smart_click_active = true;
}

static void IN_SmartUp(void) {
    if (CL_GamepadKeyCommand(SDL_CONTROLLER_BUTTON_X, false)) return;
    if (!CL_GameplayInputReady()) {
        smart_click_active = false;
        return;
    }
    if (!smart_click_active) {
        return;
    }
    smart_click_active = false;
    CL_SendSmartCommand(mouse.origin.x, mouse.origin.y);
}

static void IN_CamWestDown(void) { cam_west = true; }
static void IN_CamWestUp(void) { cam_west = false; }
static void IN_CamEastDown(void) { cam_east = true; }
static void IN_CamEastUp(void) { cam_east = false; }
static void IN_CamNorthDown(void) { cam_north = true; }
static void IN_CamNorthUp(void) { cam_north = false; }
static void IN_CamSouthDown(void) { cam_south = true; }
static void IN_CamSouthUp(void) { cam_south = false; }

/* `camera edge` is client-local input state. Other camera subcommands belong
 * to the game module, so forward them through the normal server command
 * path rather than duplicating camera simulation state in the client. */
static void CL_Camera_f(void) {
    if (Cmd_Argc() >= 2 && !strcasecmp(Cmd_Argv(1), "edge")) {
        if (Cmd_Argc() != 3 || (strcmp(Cmd_Argv(2), "0") && strcmp(Cmd_Argv(2), "1"))) {
            fprintf(stderr, "usage: camera edge <0|1>\n");
            return;
        }
        Cvar_Set("cl_camera_edge_scroll", Cmd_Argv(2));
        return;
    }
    if (Cmd_Argc() >= 2 && (!strcasecmp(Cmd_Argv(1), "move") ||
                            !strcasecmp(Cmd_Argv(1), "selected"))) {
        Cmd_ForwardToServer(Cmd_ArgsFrom(0));
        return;
    }
    fprintf(stderr, "usage: camera <move <x> <y>|edge <0|1>|selected>\n");
}

static void CL_RegisterCameraControls(void) {
    Cmd_AddCommand("+pan", IN_PanDown);
    Cmd_AddCommand("-pan", IN_PanUp);
    Cmd_AddCommand("+smart", IN_SmartDown);
    Cmd_AddCommand("-smart", IN_SmartUp);
    Cmd_AddCommand("+camwest", IN_CamWestDown);
    Cmd_AddCommand("-camwest", IN_CamWestUp);
    Cmd_AddCommand("+cameast", IN_CamEastDown);
    Cmd_AddCommand("-cameast", IN_CamEastUp);
    Cmd_AddCommand("+camnorth", IN_CamNorthDown);
    Cmd_AddCommand("-camnorth", IN_CamNorthUp);
    Cmd_AddCommand("+camsouth", IN_CamSouthDown);
    Cmd_AddCommand("-camsouth", IN_CamSouthUp);
    Cmd_AddCommand("camera", CL_Camera_f);
    Cvar_Get("cl_camera_edge_scroll", "0", CVAR_ARCHIVE);
    Cvar_Get("cl_camera_scroll_speed", "0", CVAR_ARCHIVE);
    Cvar_Get("cl_camera_edge_margin", "6", CVAR_ARCHIVE);
    Cvar_Get("cl_camera_far_edge_margin", "2", CVAR_ARCHIVE);
    Cvar_Get("cl_camera_pan_plane", "0", 0);
}

static bool CL_CanHoverableEntity(uint32_t entnum) {
    if (!entnum || entnum >= MAX_CLIENT_ENTITIES) {
        return false;
    }
    entityState_t const *state = &cl.ents[entnum].current;
    /* Names are an independent hover capability; requiring a bar hid name-only entities. */
    return CL_EntityAllowsWorldHover(state);
}

static void CL_UpdateHover(float x, float y) {
    uint32_t entnum = 0;
    bool trace_hit = false;

    if (!CL_GameplayInputReady()) {
        cl.hover_entity = 0;
        return;
    }
    if (!CL_MouseOverGameplayUIAt((int)x, (int)y))
        trace_hit = re.TraceEntity(&cl.viewDef, x, y, &entnum);
    if (trace_hit && (!Cvar_Integer("cl_hover_health_only", 1) || CL_CanHoverableEntity(entnum)))
        cl.hover_entity = entnum;
    else
        cl.hover_entity = 0;
    CL_UpdateCursor();
}

static void CL_MouseMotion(SDL_MouseMotionEvent const *motion) {
    CL_LookMotion(motion);
    if (!CL_GameplayInputReady()) {
        camera_drag.active = false;
        CL_EndMinimapDrag();
        cl.selection.in_progress = false;
        cl.hover_entity = 0;
        return;
    }
    if (camera_drag.active) {
        CL_QueuePan(motion->x, motion->y);
    }
    CL_UpdateMinimapDrag(motion->x, motion->y);
    if (cl.selection.in_progress && CL_SelectionLimit() > 1) {
        cl.selection.rect.w = motion->x - cl.selection.rect.x;
        cl.selection.rect.h = motion->y - cl.selection.rect.y;
        SCR_LayoutClampSelectionRect(&cl.selection.rect);
    }
}

/* Mouse-edge direction is shared by camera movement and cursor presentation. */
bool CL_MouseCaptured(void) { return camera_drag.active || input.look; }

vec2_t CL_MouseScroll(void) {
    vec2_t dir = {0};
    if (!CL_GameplayInputReady() || input.touch_pointer || input.look || camera_drag.active ||
        Cvar_Value("cl_camera_edge_scroll", 0) == 0)
        return dir;
    size2_t win = re.GetWindowSize();
    float x = mouse.origin.x, y = mouse.origin.y, margin = Cvar_Value("cl_camera_edge_margin", 6);
    /* At fullscreen edges, SDL/Wayland can report the pointer a couple of
     * client pixels inside the right/bottom boundary even when it is at the
     * physical edge. Keep the left/top threshold unchanged and tolerate that
     * gap on the opposite boundaries. */
    float const far_edge_margin = MAX(MAX(0.0f, margin), Cvar_Value("cl_camera_far_edge_margin", 2));
    if (win.width <= 0 || win.height <= 0 || x < 0 || y < 0 || x >= win.width || y >= win.height)
        return dir;
    if (x <= margin) dir.x -= 1;
    if (x >= win.width - 1 - far_edge_margin) dir.x += 1;
    if (y <= margin) dir.y += 1;
    if (y >= win.height - 1 - far_edge_margin) dir.y -= 1;
    return dir;
}

/* Arrow and edge input follow the orbit yaw, so scrolling stays screen-relative after rotation. */
static void CL_ScrollFrame(void) {
    static uint32_t last_ms = 0;
    uint32_t now = SDL_GetTicks();
    float dt = (last_ms && now > last_ms) ? (now - last_ms) / 1000.0f : 0.0f;
    last_ms = now;
    if (dt > 0.1f) dt = 0.1f; /* clamp after a stall */

    /* A server-authored modal owns input completely; terminate any world drag
     * that began before the modal arrived. */
    if (!CL_GameplayInputReady()) {
        cl.camera_prediction.scrolling = false;
        camera_drag.active = false;
        CL_EndMinimapDrag();
        cl.selection.in_progress = false;
        cl.hover_entity = 0;
        return;
    }
    /* Drag-pan takes over; don't fight it. */
    if (input.look || camera_drag.active || dt <= 0.0f) {
        if (input.look || camera_drag.active) cl.camera_prediction.scrolling = false;
        return;
    }

    float dx = 0.0f, dy = 0.0f;
    if (cam_west) dx -= 1.0f;
    if (cam_east) dx += 1.0f;
    if (cam_north) dy += 1.0f;
    if (cam_south) dy -= 1.0f;
    if (CL_GamepadConnected() && Cvar_Integer("cl_gamepad", 0) && !gamepad.y &&
        !gamepad.status_panel_mode && !gamepad.build_queue_mode &&
        !gamepad.left_stick_camera &&
        !gamepad.left_stick_neutral_required &&
        !SCR_GamepadRadialActive()) {
        float const pan_scale = gamepad.lb && !gamepad.status_panel_mode && !gamepad.build_queue_mode
            ? Cvar_Value("cl_gamepad_fast_pan_multiplier", 5.0f) : 1.0f;
        dx += gamepad.lx * pan_scale;
        dy -= gamepad.ly * pan_scale; /* SDL positive Y is down; game north is positive Y. */
    }


    vec2_t edge = CL_MouseScroll();
    dx += edge.x; dy += edge.y;

    if ((dx == 0.0f && dy == 0.0f) || CL_LocalTouchFocusFixed()) {
        cl.camera_prediction.scrolling = false;
        return;
    }

    vec2_t position;
    float step = Cvar_Value("cl_camera_scroll_speed", 0) * dt;
    vec3_t dir = Vector3_rotateAroundAxis(&(vec3_t){dx, dy, 0}, &(vec3_t){0, 0, 1}, DEG2RAD(cl.viewDef.camerastate[0].viewangles.z));
    position.x = cl.viewDef.camerastate[0].origin.x + dir.x * step;
    position.y = cl.viewDef.camerastate[0].origin.y + dir.y * step;
    CL_SetCameraPosition(position);
    cl.camera_prediction.scrolling = true;
}



/* SDL2 function/arrow keys are 0x40000000+ and don't fit in keyCode_t. */
static keyCode_t CL_SDLKeyToKeyCode(int sym) {
    static struct { int sym; keyCode_t key; } const extra[] = {
        { SDLK_UP, K_UPARROW },
        { SDLK_DOWN, K_DOWNARROW },
        { SDLK_LEFT, K_LEFTARROW },
        { SDLK_RIGHT, K_RIGHTARROW },
        { SDLK_PAGEUP, K_PAGEUP },
        { SDLK_PAGEDOWN, K_PAGEDOWN },
        { SDLK_HOME, K_HOME },
        { SDLK_END, K_END },
        { SDLK_KP_ENTER, K_ENTER },
        { SDLK_LALT, K_LALT }, { SDLK_RALT, K_RALT },
    };
    if (sym >= SDLK_F1 && sym <= SDLK_F12)
        return (keyCode_t)(K_F1 + (sym - SDLK_F1));
    FOR_LOOP(i, sizeof(extra) / sizeof(*extra))
        if (extra[i].sym == sym) return extra[i].key;
    return (keyCode_t)sym;
}

static void CL_InputKeyEvent(keyCode_t key, uint32_t mods, bool down, uint32_t time) {
    if (key == K_LALT || key == K_RALT) mods &= ~KEY_MOD_ALT;
    Key_Event(key, mods, down, time);
    /* SDL may deliver a short press's down and up events in one poll pass;
     * execute each edge before the next event can cancel held camera state. */
    Cbuf_Execute();
}

static uint32_t CL_BindMods(SDL_Keymod m) {
    uint32_t mods = 0;
    if (m & KMOD_CTRL) mods |= KEY_MOD_CTRL;
    if (m & KMOD_ALT) mods |= KEY_MOD_ALT;
    if (m & KMOD_SHIFT) mods |= KEY_MOD_SHIFT;
    return mods;
}

static void CL_ChatOpen(void);
static void CL_ChatClose(bool send);
static void CL_ChatTextInput(cstring_t text);
static void CL_ChatKey(SDL_Keycode sym);

/* SDL owns the authoritative window/display transition state.  Notify the
 * renderer only on events that can change the OpenGL drawable so it can
 * resync physical viewport/scissor dimensions without per-frame polling. */
static bool CL_WindowEvent(SDL_WindowEvent const *event) {
    if (event->event == SDL_WINDOWEVENT_CLOSE) {
        Com_Quit();
        return true;
    }
    switch (event->event) {
        case SDL_WINDOWEVENT_FOCUS_GAINED:
            input.focus = true;
            break;
        case SDL_WINDOWEVENT_FOCUS_LOST:
            /* SDL may not deliver key-up events for held keys after focus is
             * lost. The server ignores this unless a Shift build chain exists. */
            CL_SendOrderQueueRelease();
            input.focus = false;
            CL_ResetInput();
            FOR_LOOP(i, sizeof(mouse_button_keys) / sizeof(*mouse_button_keys)) {
                if (mouse_button_keys[i])
                    CL_InputKeyEvent(mouse_button_keys[i], 0, false, event->timestamp);
            }
            memset(&touch_pan, 0, sizeof(touch_pan));
            pan_motion.pending = false;
            pinch_motion.pending = false;
            memset(mouse_button_keys, 0, sizeof(mouse_button_keys));
            break;
        case SDL_WINDOWEVENT_MOVED:
        case SDL_WINDOWEVENT_RESIZED:
        case SDL_WINDOWEVENT_SIZE_CHANGED:
#if SDL_VERSION_ATLEAST(2, 0, 18)
        case SDL_WINDOWEVENT_DISPLAY_CHANGED:
#endif
            re.WindowChanged();
            /* Mouse events later in this poll pass hit-test against the canvas; resolve it before them. */
            CL_CanvasWindowChanged();
            break;
        default:
            break;
    }
    return false;
}

static keyCode_t CL_MouseButtonKey(SDL_MouseButtonEvent const *button) {
    if (!button) return 0;
    switch (button->button) {
        case SDL_BUTTON_LEFT: return K_MOUSE1;
        case SDL_BUTTON_RIGHT: return K_MOUSE2;
        case SDL_BUTTON_MIDDLE: return K_MOUSE3;
        default: return 0;
    }
}

bool CL_MouseOverGameplayUI(void) {
    return CL_MouseOverGameplayUIAt((int)mouse.origin.x, (int)mouse.origin.y);
}

static bool CL_MouseOverGameplayUIAt(int x, int y) {
    return SCR_LayoutHitTest(x, y) || CL_WindowMouseOver(x, y);
}

bool CL_GameplayInputReady(void) {
    if (!input.focus || cls.key_dest != key_game || cls.state != ca_active ||
        cl.playerstate.client_ui_state != CLIENT_UI_GAME) {
        return false;
    }
    if (SCR_LayoutModalActive() || CL_WindowModalActive()) return false;
    return true;
}

static void CL_InputEvents(int (*poll_event)(SDL_Event *)) {
    SDL_Event event;
    /* Hover is presentation-only; ray-pick the last eligible motion after draining SDL input. */
    SDL_MouseMotionEvent hover_motion = { 0 };
    bool hover_update_pending = false;
    bool movie_input = CL_MovieActive();
    bool loading_input = cl.loading_waiting;

    mouse.event = UI_EVENT_NONE;
    mouse.wheel = 0;
    while(poll_event(&event)) {
        if (CL_GamepadEvent(&event)) continue;
        CL_GamepadHandleARelease(&event);
        /* Y owns the radial-menu interaction. Ignore physical mouse movement
         * until release so it cannot move the cursor beneath the overlay. */
        if ((gamepad.y || SCR_GamepadRadialActive()) && event.type == SDL_MOUSEMOTION) continue;
        if (loading_input) {
            if (event.type == SDL_FINGERDOWN || event.type == SDL_MOUSEBUTTONDOWN ||
                (event.type == SDL_KEYDOWN && !event.key.repeat))
                CL_ContinueLoading(event.common.timestamp);
            /* Consume the acknowledgement and its queued input, never issue a world order. */
            if (event.type != SDL_WINDOWEVENT && event.type != SDL_QUIT) continue;
        }
        if (movie_input) {
            switch (event.type) {
                case SDL_KEYDOWN:
                    CL_InputKeyEvent(CL_SDLKeyToKeyCode(event.key.keysym.sym),
                                     CL_BindMods(event.key.keysym.mod), true, event.key.timestamp);
                    break;
                case SDL_KEYUP:
                    CL_InputKeyEvent(CL_SDLKeyToKeyCode(event.key.keysym.sym),
                                     CL_BindMods(event.key.keysym.mod), false, event.key.timestamp);
                    break;
                case SDL_MOUSEMOTION:
                    mouse.origin.x = event.motion.x;
                    mouse.origin.y = event.motion.y;
                    break;
                case SDL_WINDOWEVENT:
                    if (CL_WindowEvent(&event.window)) return;
                    break;
                default:
                    break;
            }
            continue;
        }
        /* Do not process platform-generated touch mouse events a second time.
         * Only our translated contact events enter the common mouse path. */
        bool translated_touch = event.type == SDL_FINGERDOWN ||
                                event.type == SDL_FINGERMOTION || event.type == SDL_FINGERUP;
        SDL_Event pointer[2];
        uint32_t pointer_count = 1;
        if (translated_touch) {
            pointer_count = CL_TouchFingerEvent(&event.tfinger, pointer);
        } else {
            pointer[0] = event;
        }
        /* Run both edges of a translated right click immediately, even when
         * both fingers rise before the next game frame. */
        FOR_LOOP(pointer_index, pointer_count) {
        SDL_Event event = pointer[pointer_index];
        if (!translated_touch &&
            ((event.type == SDL_MOUSEMOTION && event.motion.which == SDL_TOUCH_MOUSEID) ||
             ((event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) &&
              event.button.which == SDL_TOUCH_MOUSEID))) continue;
        /* A drag can have only one owner in the existing mouse UI contract.
         * Let the current press complete before the other pointer takes over. */
        if (!translated_touch && touch_pan.pointer_down &&
            (event.type == SDL_MOUSEMOTION || event.type == SDL_MOUSEBUTTONDOWN ||
             event.type == SDL_MOUSEBUTTONUP)) continue;
        switch(event.type) {
            case SDL_MOUSEBUTTONDOWN:
                {
                    if (!translated_touch && event.button.button < 32) {
                        touch_pan.mouse_buttons |= 1u << event.button.button;
                        if (touch_pan.gesture) touch_pan.tap_candidate = false;
                    }
                    keyCode_t mousevt = CL_MouseButtonKey(&event.button);
                    input.touch_pointer = translated_touch;
                    mouse.origin.x = event.button.x;
                    mouse.origin.y = event.button.y;
                    if (mousevt && cls.key_dest != key_console) {
                        mouse_button_keys[event.button.button] = mousevt;
                        CL_InputKeyEvent(mousevt, CL_BindMods(SDL_GetModState()), true, event.button.timestamp);
                    }
                }
                break;
            case SDL_MOUSEBUTTONUP:
                {
                    if (!translated_touch && event.button.button < 32)
                        touch_pan.mouse_buttons &= ~(1u << event.button.button);
                    input.touch_pointer = translated_touch;
                    keyCode_t mousevt = event.button.button < sizeof(mouse_button_keys) / sizeof(*mouse_button_keys)
                                      ? mouse_button_keys[event.button.button]
                                      : 0;
                    mouse.origin.x = event.button.x;
                    mouse.origin.y = event.button.y;
                    if (mousevt && cls.key_dest != key_console) {
                        /* Unlike the persistent hover source, this identifies only the
                         * translated left release during its synchronous key binding. */
                        input.touch_release = translated_touch && mousevt == K_MOUSE1 &&
                            !touch_pan.gesture && Cvar_Integer("cl_touch_orders", 0);
                        CL_InputKeyEvent(mousevt, CL_BindMods(SDL_GetModState()), false, event.button.timestamp);
                        input.touch_release = false;
                        mouse_button_keys[event.button.button] = 0;
                    }
                }
                break;
            case SDL_MOUSEMOTION:
                input.touch_pointer = translated_touch;
                mouse.origin.x = event.motion.x;
                mouse.origin.y = event.motion.y;
                break;
            case SDL_MOUSEWHEEL:
                {
                    int x;
                    int y;

                    SDL_GetMouseState(&x, &y);
                    if (!touch_pan.pointer_down) {
                        mouse.origin.x = x;
                        mouse.origin.y = y;
                    }
                    mouse.wheel += event.wheel.y;
                }
                break;
        }
        
        switch(event.type) {
            case SDL_TEXTINPUT:
                if (cls.key_dest == key_message) CL_ChatTextInput(event.text.text);
                else if (cls.key_dest == key_console) CON_TextInput(event.text.text);
                else if (CL_MenuActive() && cls.key_dest == key_menu) menu.TextInput(event.text.text);
                else if (cls.state == ca_active && cls.key_dest == key_game) CL_WindowTextInput(event.text.text);
                break;
            case SDL_KEYDOWN:
                if (cls.key_dest == key_message) {
                    if (cls.state != ca_active) CL_ChatClose(false);
                    else CL_ChatKey(event.key.keysym.sym);
                    break;
                }
                if (event.key.keysym.sym == SDLK_BACKQUOTE) {
                    CON_ToggleConsole();
                    break;
                }
                if (cls.key_dest == key_console) {
                    CON_KeyEvent(event.key.keysym.sym, true);
                    break;
                }
                /* SDL key-repeat is not a deliberate second press; skip it for
                 * gameplay so held number binds cannot double-tap a control group. */
                if (cls.key_dest == key_game && event.key.repeat) {
                    /* Only the focused transient editor receives repeated key-downs.
                     * SDL_TEXTINPUT already repeats printable characters; gameplay
                     * binds and control-group double-taps must not repeat. */
                    if (CL_WindowTextInputActive())
                        CL_WindowEditRepeat(CL_SDLKeyToKeyCode(event.key.keysym.sym),
                                            CL_BindMods(event.key.keysym.mod));
                    break;
                }
                if (cls.key_dest == key_game && CL_MinimapKeyEvent(event.key.keysym.sym, event.key.repeat != 0)) {
                    break;
                }
                CL_InputKeyEvent(CL_SDLKeyToKeyCode(event.key.keysym.sym), CL_BindMods(event.key.keysym.mod), true, event.key.timestamp);
                break;
            case SDL_KEYUP:
                CL_SendOrderQueueReleaseOnShiftUp(event.key.keysym.sym, event.key.keysym.mod);
                if (cls.key_dest == key_console || event.key.keysym.sym == SDLK_BACKQUOTE) {
                    CON_KeyEvent(event.key.keysym.sym, false);
                    break;
                }
                CL_InputKeyEvent(CL_SDLKeyToKeyCode(event.key.keysym.sym), CL_BindMods(event.key.keysym.mod), false, event.key.timestamp);
                break;
            case SDL_MOUSEBUTTONDOWN:
                mouse.origin.x = event.button.x;
                mouse.origin.y = event.button.y;
                mouse.button = event.button.button;
                if (CL_MenuActive() && cls.key_dest == key_menu) {
                    menu.MouseEvent(MENU_MOUSE_DOWN, event.button.x, event.button.y, event.button.button,
                                    CL_BindMods(SDL_GetModState()));
                    break;
                }
                if (cls.state != ca_active) break;
                if (CL_WindowMouseEventWithMods(MENU_MOUSE_DOWN, event.button.x, event.button.y,
                                                event.button.button, CL_BindMods(SDL_GetModState()))) break;
                if (SCR_LayoutMouseEvent(&(layoutMouseEvent_t){ MENU_MOUSE_DOWN, event.button.x, event.button.y, event.button.button, (CL_BindMods(SDL_GetModState()) & KEY_MOD_SHIFT) != 0 })) break;
                if (event.button.button == SDL_BUTTON_LEFT) {
                    mouse.event = UI_LEFT_MOUSE_DOWN;
                } else if (event.button.button == SDL_BUTTON_RIGHT) {
                    mouse.event = UI_RIGHT_MOUSE_DOWN;
                }
                break;
            case SDL_MOUSEBUTTONUP:
                mouse.origin.x = event.button.x;
                mouse.origin.y = event.button.y;
                mouse.button = 0;
                if (CL_MenuActive() && cls.key_dest == key_menu) {
                    menu.MouseEvent(MENU_MOUSE_UP, event.button.x, event.button.y, event.button.button,
                                    CL_BindMods(SDL_GetModState()));
                    break;
                }
                if (cls.state != ca_active) break;
                if (CL_WindowMouseEventWithMods(MENU_MOUSE_UP, event.button.x, event.button.y,
                                                event.button.button, CL_BindMods(SDL_GetModState()))) break;
                if (SCR_LayoutMouseEvent(&(layoutMouseEvent_t){ MENU_MOUSE_UP, event.button.x, event.button.y, event.button.button, (CL_BindMods(SDL_GetModState()) & KEY_MOD_SHIFT) != 0 })) break;
                if (event.button.button == SDL_BUTTON_LEFT) {
                    mouse.event = UI_LEFT_MOUSE_UP;
                } else if (event.button.button == SDL_BUTTON_RIGHT) {
                    mouse.event = UI_RIGHT_MOUSE_UP;
                }
                break;
            case SDL_MOUSEMOTION:
                mouse.origin.x = event.motion.x;
                mouse.origin.y = event.motion.y;
                if (CL_MenuActive() && cls.key_dest == key_menu) {
                    menu.MouseEvent(MENU_MOUSE_MOVE, event.motion.x, event.motion.y, 0,
                                    CL_BindMods(SDL_GetModState()));
                    break;
                }
                if (cls.state != ca_active) break;
                if (CL_WindowMouseEventWithMods(MENU_MOUSE_MOVE, event.motion.x, event.motion.y, 0,
                                                CL_BindMods(SDL_GetModState()))) break;
                SCR_LayoutMouseEvent(&(layoutMouseEvent_t){ MENU_MOUSE_MOVE, event.motion.x, event.motion.y, 0, false });
                /* Only the touch midpoint may drive an active touch pan.
                 * Real mouse hover remains available without moving that camera. */
                if (!touch_pan.gesture) CL_MouseMotion(&event.motion);
                hover_motion = event.motion; hover_update_pending = true;
                break;
            case SDL_MOUSEWHEEL:
                {
                    int x, y, n;
                    keyCode_t wheelkey;
                    SDL_GetMouseState(&x, &y);
                    if (CL_MenuActive() && cls.key_dest == key_menu) {
                        menu.MouseEvent(MENU_MOUSE_SCROLL, x, y, MENU_MOUSE_PARAM(event.wheel.x, event.wheel.y),
                                        CL_BindMods(SDL_GetModState()));
                        break;
                    }
                    if (cls.state != ca_active) break;
                    if (CL_WindowMouseEventWithMods(MENU_MOUSE_SCROLL, x, y,
                            MENU_MOUSE_PARAM(event.wheel.x, event.wheel.y), CL_BindMods(SDL_GetModState()))) break;
                    SCR_LayoutMouseEvent(&(layoutMouseEvent_t){ MENU_MOUSE_SCROLL, x, y, MENU_MOUSE_PARAM(event.wheel.x, event.wheel.y), false });
                    /* Discrete wheel ticks are bindable keys (MWHEELUP / MWHEELDOWN). */
                    if (cls.key_dest == key_console || event.wheel.y == 0)
                        break;
                    wheelkey = event.wheel.y > 0 ? K_MWHEELUP : K_MWHEELDOWN;
                    n = event.wheel.y > 0 ? event.wheel.y : -event.wheel.y;
                    FOR_LOOP(i, n) {
                        CL_InputKeyEvent(wheelkey, CL_BindMods(SDL_GetModState()), true, event.wheel.timestamp);
                        CL_InputKeyEvent(wheelkey, CL_BindMods(SDL_GetModState()), false, event.wheel.timestamp);
                    }
                }
                break;
            case SDL_WINDOWEVENT:
                if (CL_WindowEvent(&event.window)) return;
                break;
        }
        } /* translated pointer edges */
    }
    /* SDL can deliver the two halves of a centered pinch in adjacent
     * polls. FOCUS irreversibly detaches hero tracking, even if the next
     * midpoint returns to the origin. Let the other finger catch up for
     * one poll before the first FOCUS. Same-poll pairs, an established
     * drag and the final lift still flush immediately. */
    touch_pan.awaiting_partner = pan_motion.pending && touch_pan.panning &&
        !camera_drag.sent && !touch_pan.awaiting_partner &&
        touch_pan.pan_moved[0] != touch_pan.pan_moved[1];
    touch_pan.pan_moved[0] = touch_pan.pan_moved[1] = false;
    if (!touch_pan.awaiting_partner) CL_FlushPan();
    CL_FlushPinch();
    if (hover_update_pending) CL_UpdateHover((float)hover_motion.x, (float)hover_motion.y);
    CL_InputFrame();
}

void CL_Input(void) {
    CL_InputEvents(SDL_PollEvent);
}

static char chat_text[200];

bool CL_ChatActive(void) { return cls.key_dest == key_message; }
cstring_t CL_ChatText(void) { return chat_text; }

static void CL_SetSDLTextInput(bool enabled);

static void CL_ChatOpen(void) {
    chat_text[0] = '\0';
    cls.key_dest = key_message;
    CL_SetSDLTextInput(true);
}

/* Games opt into the generic message editor through their own key bindings. */
static void CL_ChatOpen_f(void) {
    if (cls.state != ca_active || cls.key_dest != key_game ||
        CL_WindowTextInputActive() || CL_WindowPresentationActive()) return;
    CL_ChatOpen();
}

static void CL_ChatClose(bool send) {
    if (send && chat_text[0] && cls.state == ca_active) {
        MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
        SZ_Printf(&cls.netchan.message, "say %s", chat_text);
    }
    chat_text[0] = '\0';
    cls.key_dest = key_game;
    CL_SetSDLTextInput(CL_WindowTextInputActive());
}

static void CL_ChatTextInput(cstring_t text) {
    size_t used = strlen(chat_text);
    for (; text && *text && used + 1 < sizeof(chat_text); text++) {
        /* The line travels as one unquoted command string. */
        if (*text == '"' || *text == '\n' || *text == '\r') continue;
        chat_text[used++] = *text;
    }
    chat_text[used] = '\0';
}

static void CL_ChatKey(SDL_Keycode sym) {
    size_t used = strlen(chat_text);
    switch (sym) {
        case SDLK_RETURN: case SDLK_KP_ENTER: CL_ChatClose(true); break;
        case SDLK_ESCAPE: CL_ChatClose(false); break;
        case SDLK_BACKSPACE:
            /* Step over UTF-8 continuation bytes so Polish letters erase whole. */
            while (used && ((unsigned char)chat_text[used - 1] & 0xC0) == 0x80) used--;
            if (used) used--;
            chat_text[used] = '\0';
            break;
        default: break;
    }
}

static void CL_SetSDLTextInput(bool enabled) {
    /* Avoid restarting an active SDL text session on every player snapshot.
     * Apart from needless churn, repeatedly toggling this can disrupt IME
     * composition on platforms that use it. */
    if (enabled) {
        if (!SDL_IsTextInputActive()) SDL_StartTextInput();
    } else if (SDL_IsTextInputActive()) {
        SDL_StopTextInput();
    }
}

void CL_SetTransientTextInput(bool enabled) {
    if (cls.key_dest != key_game) return;
    CL_SetSDLTextInput(enabled);
}

void CL_SetMenuBindings(void) {
    if (CON_SetReturnKeyDest(key_menu)) return; /* the console stays open and closes to the menu */
    cls.key_dest = key_menu;
    CL_SetSDLTextInput(true);
}

void CL_SetGameplayInput(void) {
    if (cls.key_dest != key_game) {
        fprintf(stderr, "CL_SetGameplayInput: switching key_dest %d -> key_game\n", cls.key_dest);
    }
    cls.key_dest = key_game;
    /* CL_ParsePlayerInfo reaffirms gameplay input on ordinary snapshots. Do
     * not let that stop SDL_TEXTINPUT while a transient gameplay edit box
     * still owns text focus. */
    CL_SetSDLTextInput(CL_WindowTextInputActive());
}

void CL_SetGameplayBindings(void) {
    CL_SetGameplayInput();
    cls.netchan.remote_address.type = NA_LOOPBACK;
}

static void CL_ResetSelectClickChain(void) {
    input.last_select_entity = 0;
    input.last_select_ms = 0;
}

static void CL_SendSameTypeSelection(uint32_t anchor) {
    static uint32_t visible[MAX_CLIENT_ENTITIES];
    size2_t const window = re.GetWindowSize();
    rect_t const viewport = {
        .x = cl.viewDef.viewport.x * window.width,
        .y = (1.0f - (cl.viewDef.viewport.y + cl.viewDef.viewport.h)) * window.height,
        .w = cl.viewDef.viewport.w * window.width,
        .h = cl.viewDef.viewport.h * window.height,
    };
    uint32_t const visible_count = re.EntitiesInRect(&cl.viewDef, &viewport, MAX_CLIENT_ENTITIES, visible);
    char command[1024];

    if (!CL_GameBuildSameTypeSelection(&(gameSameTypeSelection_t){
            .anchor = anchor, .visible = visible, .visible_count = visible_count,
            .limit = CL_SelectionLimit(), .command = command, .command_size = sizeof(command) })) return;
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "%s", command);

    /* Keep only the clicked unit as a local hint until svc_set_selection
     * returns the authoritative same-type membership. */
    cl.selection.num_selected = 1;
    cl.selection.entity_nums[0] = anchor;
}

/* A moving hostile can leave the exact pressed pixel between SDL polls.
 * Require both a hoverable snapshot and its still-rendered incarnation.
 * Never widen the ray, search nearby actors, or substitute a class match. */
static renderEntity_t const *CL_TouchUnitModel(uint32_t number, uint32_t required) {
    if (!CL_CanHoverableEntity(number) || !cl.viewDef.entities) return NULL;
    centity_t const *cent = &cl.ents[number];
    entityState_t const *state = &cent->current;
    if (!cent->presentation_generation || state->number != number ||
        (state->flags & (EF_UNIT | required | EF_BUILDING)) != (EF_UNIT | required) ||
        (state->renderfx & RF_HIDDEN)) return NULL;
    FOR_LOOP(i, cl.viewDef.num_entities) {
        renderEntity_t const *e = &cl.viewDef.entities[i];
        if (e->number == number && e->model && e->generation == cent->presentation_generation &&
            e->owner == state->player && !(e->flags & (RF_HIDDEN | RF_NOT_SELECTABLE)))
            return e;
    }
    return NULL;
}

static centity_t const *CL_TouchVisibleHostile(uint32_t number) {
    return CL_TouchUnitModel(number, EF_HOSTILE) ? &cl.ents[number] : NULL;
}

static renderEntity_t const *CL_TouchOverlapModel(uint32_t number, bool self) {
    renderEntity_t const *e = CL_TouchUnitModel(number, self ? 0 : EF_HOSTILE | EF_HOVER_HEALTH);
    if (!e || !e->health || !(e->flags & RF_UNIT) || (e->flags & RF_BUILDING) ||
        (e->tint_valid && !e->tint.a)) return NULL;
    centity_t const *cent = &cl.ents[number];
    if ((cent->tint_valid && !cent->tint.a) || !cent->current.class_id) return NULL;
    if (self)
        return e->owner == cl.playerstate.number && (e->flags & RF_SELECTED) &&
            (cent->current.renderfx & RF_SELECTED) ? e : NULL;
    return e->owner != cl.playerstate.number && (e->flags & RF_HOSTILE) &&
        !(e->flags & (RF_ALLIED | RF_NEUTRAL | RF_SELECTED)) &&
        !(cent->current.flags & (EF_ALLIED | EF_NEUTRAL)) ? e : NULL;
}

/* Query the same pixel once more, omitting only the selected local actor.
 * Test the nearest remaining model AFTER the pick: trees, allies and items
 * must still occlude. Neither the render frame nor the original tap changes. */
static uint32_t CL_TouchOverlap(uint32_t first, float x, float y) {
    viewDef_t view = cl.viewDef;
    if (cls.netchan.remote_address.type != NA_LOOPBACK || view.player != cl.playerstate.number ||
        !view.entities || view.num_entities < 2 || view.num_entities > MAX_CLIENT_ENTITIES) return 0;
    renderEntity_t const *self = CL_TouchOverlapModel(first, true);
    if (!self) return 0;
    /* Scripted selection can precede the local selection cache update. */
    FOR_LOOP(i, view.num_entities) {
        renderEntity_t const *e = &view.entities[i];
        if (e != self && e->number && (e->flags & RF_SELECTED)) return 0;
    }
    size_t const bytes = view.num_entities * sizeof(*view.entities);
    view.entities = malloc(bytes);
    if (!view.entities) return 0;
    memcpy(view.entities, cl.viewDef.entities, bytes);
    view.entities[self - cl.viewDef.entities].flags |= RF_NOT_SELECTABLE;
    uint32_t other = 0;
    bool const hit = re.TraceEntity(&view, x, y, &other);
    free(view.entities);
    return hit && other != first && CL_TouchOverlapModel(other, false) ? other : 0;
}

void IN_SelectDown(void) {
    if (CL_GamepadKeyCommand(SDL_CONTROLLER_BUTTON_A, true)) return;
    input.select = false;
    input.down = mouse.origin;
    if (!CL_GameplayInputReady()) {
        CL_ResetSelectClickChain();
        cl.selection.in_progress = false;
        return;
    }
    /* Minimap focus precedes world selection and its HUD blocker, regardless of selection capacity. */
    if (CL_TryMinimapClick(mouse.origin.x, mouse.origin.y)) {
        CL_ResetSelectClickChain();
        cl.selection.in_progress = false;
        return;
    }
    if (CL_MouseOverGameplayUI()) {
        CL_ResetSelectClickChain();
        return;
    }
    input.select = true;
    if (CL_SelectionLimit() == 1) return;
    cl.selection.in_progress = true;
    cl.selection.rect.x = mouse.origin.x;
    cl.selection.rect.y = mouse.origin.y;
    cl.selection.rect.w = 0;
    cl.selection.rect.h = 0;

    if (input.touch_pointer && touch_pan.pointer_down && Cvar_Integer("cl_touch_orders", 0) &&
        !(SDL_GetModState() & (KMOD_SHIFT | KMOD_CTRL)) && cl.viewDef.num_entities &&
        !cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_INTERACTION] &&
        !(cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] & CURSOR_INPUT_LOCATION_POINT)) {
        uint32_t number;
        if (re.TraceEntity(&cl.viewDef, input.down.x, input.down.y, &number)) {
            centity_t const *cent = CL_TouchVisibleHostile(number);
            if (cent) {
                touch_pan.pressed_unit = number;
                touch_pan.pressed_generation = cent->presentation_generation;
                touch_pan.pressed_owner = cent->current.player;
                touch_pan.pressed_class = cent->current.class_id;
                touch_pan.pressed_model = cent->current.model;
            }
        }
    }
    if (CL_MouseOverGameplayUI()) {
        cl.selection.in_progress = false;
    }
}

void IN_SelectUp(void) {
    if (CL_GamepadKeyCommand(SDL_CONTROLLER_BUTTON_A, false)) return;
    bool held = input.select;
    input.select = false;
    /* Release the shared drag before either selection path can return. */
    CL_EndMinimapDrag();
    if (CL_SelectionLimit() == 1) {
        if (!held || !CL_GameplayInputReady() || CL_MouseOverGameplayUI()) return;
        vec2_t delta = { mouse.origin.x - input.down.x, mouse.origin.y - input.down.y };
        if (!CL_ClickTravel(delta) || (input.look && !CL_ClickTravel(input.travel))) return;
        uint32_t entnum = 0;
        bool hit = re.TraceEntity(&cl.viewDef, mouse.origin.x, mouse.origin.y, &entnum);
        CL_ApplySelection(&entnum, hit ? 1 : 0);
        return;
    }
    if (!CL_GameplayInputReady()) {
        cl.selection.in_progress = false;
        return;
    }
    if (!cl.selection.in_progress)
        return;
    rect_t const r = cl.selection.rect;
    cl.selection.in_progress = false;
    uint32_t entnum;
    vec3_t point;
    SDL_Keymod const mods = SDL_GetModState();
    bool const queue = (mods & (KMOD_LSHIFT | KMOD_RSHIFT)) != 0;
    bool const location_target =
        (cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] & CURSOR_INPUT_LOCATION_POINT) != 0;
    bool const direct = input.touch_release && !queue && !(mods & KMOD_CTRL);
    bool const armed = cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_INTERACTION] || location_target;
    bool click = fabs(r.w) + fabs(r.h) < 10;
    if (direct) {
        /* Use one radial touch tolerance for motion and release. SDL may
         * coalesce the last motion into UP. A drag that returns to its
         * origin, or a box while aiming, must not acquire a world target. */
        bool const far = CL_TouchMovedBeyondSlop(input.down, mouse.origin, re.GetWindowSize());
        if (CL_MouseOverGameplayUI() || far != touch_pan.first_moved || (far && (armed || click))) {
            CL_ResetSelectClickChain();
            return;
        }
        click = !far;
    }
    if (click) {
        bool const touch = direct && !armed;
        if (location_target) {
            if (re.TraceLocation(&cl.viewDef, r.x, r.y, &point)) {
                CL_ResetSelectClickChain();
                MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
                SZ_Printf(&cls.netchan.message, queue ? "point %d %d queue" : "point %d %d",
                          (int)point.x, (int)point.y);
            } else {
                CL_ResetSelectClickChain();
            }
            return;
        }
        bool hit = re.TraceEntity(&cl.viewDef, r.x, r.y, &entnum);
        if (touch && touch_pan.pressed_unit && (!hit || entnum == touch_pan.pressed_unit)) {
            /* A different visible hit keeps ordinary release precedence.
             * A removed/reused press must not turn into a ground order. */
            centity_t const *cent = CL_TouchVisibleHostile(touch_pan.pressed_unit);
            if (!cent || cent->presentation_generation != touch_pan.pressed_generation ||
                cent->current.player != touch_pan.pressed_owner ||
                cent->current.class_id != touch_pan.pressed_class ||
                cent->current.model != touch_pan.pressed_model) {
                CL_ResetSelectClickChain();
                return;
            }
            entnum = touch_pan.pressed_unit;
            hit = true;
        }
        if (hit) {
            if (direct) {
                /* A retry of an armed target is not a desktop double-click
                 * either. Do not replace the caster in the local cache. */
                CL_ResetSelectClickChain();
                MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
                /* A preceding command-card press may still be in flight.
                 * Carry the actual cursor point, not the hit entity's origin. */
                if (touch && re.TraceLocation(&cl.viewDef, r.x, r.y, &point) &&
                    isfinite(point.x) && isfinite(point.y)) {
                    /* The server may already be aiming a command at the first
                     * model. Only append a hint; never retarget that command. */
                    uint32_t const other = CL_TouchOverlap(entnum, r.x, r.y);
                    if (other)
                        SZ_Printf(&cls.netchan.message, "select %u touch %d %d over %u", entnum,
                                  (int)point.x, (int)point.y, other);
                    else
                        SZ_Printf(&cls.netchan.message, "select %d touch %d %d", entnum,
                                  (int)point.x, (int)point.y);
                } else
                    SZ_Printf(&cls.netchan.message, touch ? "select %d touch" : "select %d", entnum);
                return;
            }
            bool const same_type_enabled = Cvar_Integer("cl_same_type_select", 0) != 0;
            bool const ctrl_same_type = same_type_enabled && !queue &&
                (mods & (KMOD_LCTRL | KMOD_RCTRL));
            bool const double_click_same_type = same_type_enabled && !queue &&
                input.last_select_entity == entnum &&
                (uint32_t)(cl.time - input.last_select_ms) < BZ_SELECT_DOUBLE_CLICK_MS;

            if (ctrl_same_type || double_click_same_type) {
                CL_SendSameTypeSelection(entnum);
            } else {
                MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
                SZ_Printf(&cls.netchan.message, queue ? "select %d queue" : "select %d", entnum);

                /* The game resolves whether this click is command targeting or a
                 * selection change. Keep the local cache as a best-effort hint;
                 * authoritative game selection remains server-owned. */
                cl.selection.num_selected = 1;
                cl.selection.entity_nums[0] = entnum;
            }
            if (queue) {
                CL_ResetSelectClickChain();
            } else {
                input.last_select_entity = entnum;
                input.last_select_ms = cl.time;
            }
        } else if (re.TraceLocation(&cl.viewDef, r.x, r.y, &point)){
            CL_ResetSelectClickChain();
            MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
            SZ_Printf(&cls.netchan.message, touch ? "point %d %d touch" :
                      queue ? "point %d %d queue" : "point %d %d", (int)point.x, (int)point.y);
        } else {
            CL_ResetSelectClickChain();
        }
    } else {
        CL_ResetSelectClickChain();
        uint32_t selected[MAX_SELECTED_ENTITIES] = { 0 };
        uint32_t num = re.EntitiesInRect(&cl.viewDef, &cl.selection.rect,
                                         CL_SELECTION_CANDIDATE_LIMIT, selected);
        if (num == 0)
            return;
        num = MIN(num, CL_SELECTION_CANDIDATE_LIMIT);
        /* Shift+drag adds to the existing selection (deduped) instead of
         * replacing it, matching WC3. The merge stops at the same candidate
         * cap the command can carry, so no entry is gathered only to be
         * dropped by CL_ApplySelectionCandidates. */
        if (SDL_GetModState() & (KMOD_LSHIFT | KMOD_RSHIFT)) {
            uint32_t merged[CL_SELECTION_CANDIDATE_LIMIT];
            uint32_t mn = 0;
            FOR_LOOP(i, cl.selection.num_selected) {
                if (mn < CL_SELECTION_CANDIDATE_LIMIT)
                    merged[mn++] = cl.selection.entity_nums[i];
            }
            FOR_LOOP(i, num) {
                bool dup = false;
                FOR_LOOP(j, mn) if (merged[j] == selected[i]) { dup = true; break; }
                if (!dup && mn < CL_SELECTION_CANDIDATE_LIMIT)
                    merged[mn++] = selected[i];
            }
            num = mn;
            memcpy(selected, merged, sizeof(uint32_t) * mn);
        }
        CL_ApplySelectionCandidates(selected, num);
    }
}

/* Mouse wheel, keys, and pinch all obey the same game-selected player zoom
 * limits. Scripted/JASS camera fields deliberately use a separate path. */
static void CL_ApplyPlayerZoom(float dist, bool block_over_ui) {
    float min_dist = Cvar_Value("camera_min_distance", 0.0f);
    float max_dist = Cvar_Value("camera_max_distance", 0.0f);
    float user_default, user_maximum;
    gameCameraZoomPolicy_t policy;

    if (!CL_GameplayInputReady() || (block_over_ui && CL_MouseOverGameplayUI()) ||
        !isfinite(dist)) return;
    if (CL_GameCameraPreferences(&user_default, &user_maximum) &&
        CL_GameCameraZoomPolicy(&policy, user_default, user_maximum)) {
        min_dist = policy.minimum;
        max_dist = policy.maximum;
    }
    if (max_dist > min_dist)
        dist = MAX(min_dist, MIN(max_dist, dist));
    CL_SendView(cl.viewDef.camerastate[0].viewangles, MAX(0, dist));
}

/* Negative wheel/keyboard steps zoom out. */
static void CL_ZoomSteps(float steps, bool block_over_ui) {
    CL_ApplyPlayerZoom(cl.viewDef.camerastate[0].distance -
                       steps * Cvar_Value("zoom_speed", 1.0f), block_over_ui);
}

/* Increasing finger separation zooms in; decreasing separation zooms out.
 * Scale relative to current camera distance so this works with both WC3 and
 * games with different camera-distance units. */
static void CL_ZoomRatio(float ratio) {
    float sensitivity = Cvar_Value("cl_touch_pinch_sensitivity", 1.0f);
    if (!isfinite(sensitivity) || !isfinite(ratio) || ratio <= 0.0f) return;
    sensitivity = MAX(0.0f, MIN(4.0f, sensitivity));
    if (sensitivity == 0.0f) return;
    CL_ApplyPlayerZoom(cl.viewDef.camerastate[0].distance * powf(ratio, sensitivity), false);
}

static void CL_Zoom_f(void) {
    float steps = Cmd_Argc() > 1 ? (float)atof(Cmd_Argv(1)) : 1.0f;
    CL_ZoomSteps(steps, true);
}

static void CL_ZoomKey_f(void) {
    float steps = Cmd_Argc() > 1 ? (float)atof(Cmd_Argv(1)) : 1.0f;
    CL_ZoomSteps(steps, false);
}

/* Player-facing reset (WC3 F5) uses the same effective default policy as
 * interactive zoom.  It deliberately does not call a JASS camera native. */
static void CL_ZoomDefault_f(void) {
    gameCameraZoomPolicy_t policy;
    gameCamera_t camera;
    float user_default, user_maximum;
    float dist;

    if (!CL_GameplayInputReady()) { gamepad.last_a_released = 0; return; }
    if (CL_GameCameraPreferences(&user_default, &user_maximum) &&
        CL_GameCameraZoomPolicy(&policy, user_default, user_maximum)) dist = policy.default_distance;
    else if (CL_GameDefaultCamera(&camera)) dist = camera.distance;
    else return;
    CL_SendView(cl.viewDef.camerastate[0].viewangles, MAX(0, dist));
}

void CL_ForwardToServer_f(void) {
    extern cstring_t current_command;
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "%s", current_command+4);
}

void CL_InitInput(void) {
    static cstring_t const gamepad_action_cvars[] = {
        "cl_gamepad_dpad_up_action", "cl_gamepad_dpad_right_action",
        "cl_gamepad_dpad_down_action", "cl_gamepad_dpad_left_action",
        "cl_gamepad_start_dpad_up_action", "cl_gamepad_start_dpad_right_action",
        "cl_gamepad_start_dpad_down_action", "cl_gamepad_start_dpad_left_action",
        "cl_gamepad_start_left_shoulder_action", "cl_gamepad_start_right_shoulder_action",
        "cl_gamepad_start_left_trigger_action", "cl_gamepad_start_right_trigger_action",
        "cl_gamepad_start_tap_action",
        "cl_gamepad_left_trigger_tap_action", "cl_gamepad_right_trigger_tap_action",
        "cl_gamepad_repeat_cast_action",
    };
    static cstring_t const gamepad_point_cvars[] = {
        "cl_gamepad_dpad_up_cursor_point", "cl_gamepad_dpad_right_cursor_point",
        "cl_gamepad_dpad_down_cursor_point", "cl_gamepad_dpad_left_cursor_point",
    };
    /* Route direct SDL fingers ourselves; SDL's synthetic mouse/touch stream
     * otherwise races real pointer input on hybrid laptops and browsers. */
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    fprintf(stderr, "Input initialization.\n");
    Cvar_Get("cl_gamepad", "0", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_nintendo", "0", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_radial_hold_confirm", "1", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_deadzone", "0.2", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_hold_ms", "180", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_double_ms", "350", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_group_hold_ms", "550", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_paint_radius", "72", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_zoom_rate", "3.0", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_menu_cursor_speed", "600", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_fast_pan_multiplier", "5.0", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_start_a_cycle", "", CVAR_ARCHIVE);
    Cvar_Get("cl_gamepad_start_a_hold_ms", "550", CVAR_ARCHIVE);
    FOR_LOOP(i, sizeof(gamepad_action_cvars) / sizeof(gamepad_action_cvars[0]))
        Cvar_Get(gamepad_action_cvars[i], "", CVAR_ARCHIVE);
    FOR_LOOP(i, sizeof(gamepad_point_cvars) / sizeof(gamepad_point_cvars[0]))
        Cvar_Get(gamepad_point_cvars[i], "0", CVAR_ARCHIVE);
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
#ifndef __EMSCRIPTEN__
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0) {
        SDL_GameControllerEventState(SDL_ENABLE);
        SDL_JoystickEventState(SDL_ENABLE);
        FOR_LOOP(i, SDL_NumJoysticks()) CL_GamepadOpen(i);
    }
#endif
    fprintf(stderr, "%d joysticks were found.\n", SDL_NumJoysticks());
    fprintf(stderr, "Input initialized.\n\n");

    Cmd_AddCommand("+select", IN_SelectDown);
    Cmd_AddCommand("-select", IN_SelectUp);
    Cmd_AddCommand("cmd", CL_ForwardToServer_f);
    Cmd_AddCommand("zoom", CL_Zoom_f);
    Cmd_AddCommand("zoomkey", CL_ZoomKey_f);
    Cmd_AddCommand("zoomdefault", CL_ZoomDefault_f);
    Cmd_AddCommand("messagemode", CL_ChatOpen_f);
#ifndef __EMSCRIPTEN__
    /* Raw SDL joystick mappings are native-only; browsers use Web_Gamepad. */
    Cvar_Get("in_joystick", "1", CVAR_ARCHIVE);
    Cvar_Get("joy_name", "joystick", 0);
    Cvar_Get("joy_advanced", "0", 0);
    FOR_LOOP(i, JOY_MAX_AXES) {
        char name[24];
        snprintf(name, sizeof(name), "joy_advaxis%d", (int)i);
        Cvar_Get(name, "0", 0);
    }
    for (int c = 1; c <= 5; c++) {
        char name[40];
        snprintf(name, sizeof(name), "joy_%sthreshold", joy_control_names[c]);
        Cvar_Get(name, "0.15", 0);
        snprintf(name, sizeof(name), "joy_%ssensitivity", joy_control_names[c]);
        Cvar_Get(name, "1", 0);
    }
    Cmd_AddCommand("joy_advancedupdate", CL_JoyAdvancedUpdate_f);
    CL_JoyAdvancedUpdate_f();
#endif
    Cvar_Get("zoom_speed", "1.0", CVAR_ARCHIVE);
    Cvar_Get("cl_touch_pinch_sensitivity", "0.3", CVAR_ARCHIVE);
    Cvar_Get("cl_touch_orders", "0", 0);
    CL_ControlGroupsInit();
    CL_RegisterCameraControls();
    {
        static char gamepad_cmd_names[2][sizeof(gamepad_commands) / sizeof(*gamepad_commands)][20];
        FOR_LOOP(i, sizeof(gamepad_commands) / sizeof(*gamepad_commands)) {
            snprintf(gamepad_cmd_names[0][i], 20, "+%s", gamepad_commands[i].name);
            snprintf(gamepad_cmd_names[1][i], 20, "-%s", gamepad_commands[i].name);
            Cmd_AddCommand(gamepad_cmd_names[0][i], CL_GamepadCommand_f);
            Cmd_AddCommand(gamepad_cmd_names[1][i], CL_GamepadCommand_f);
        }
    }
    Cmd_AddCommand("+attack", IN_AttackDown); Cmd_AddCommand("-attack", IN_AttackUp);
    Cmd_AddCommand("+look", IN_LookDown); Cmd_AddCommand("-look", IN_LookUp);
    Cmd_AddCommand("+forward", IN_ForwardDown); Cmd_AddCommand("-forward", IN_ForwardUp);
    Cmd_AddCommand("+back", IN_BackDown); Cmd_AddCommand("-back", IN_BackUp);
    Cmd_AddCommand("+moveleft", IN_MoveLeftDown); Cmd_AddCommand("-moveleft", IN_MoveLeftUp);
    Cmd_AddCommand("+moveright", IN_MoveRightDown); Cmd_AddCommand("-moveright", IN_MoveRightUp);
    Cvar_Get("cl_selection_limit", "64", 0);
    Cvar_Get("cl_same_type_select", "0", 0);
    Cvar_Get("cl_group_focus", "1", 0);
    Cvar_Get("cl_hover_health_only", "1", 0);
    Cvar_Get("cl_entity_overlay_default", "0", CVAR_ARCHIVE);
    Cmd_AddCommand("+entityoverlaya", IN_OverlayADown); Cmd_AddCommand("-entityoverlaya", IN_OverlayAUp);
    Cmd_AddCommand("+entityoverlayb", IN_OverlayBDown); Cmd_AddCommand("-entityoverlayb", IN_OverlayBUp);
    Cmd_AddCommand("+entityoverlayall", IN_OverlayAllDown); Cmd_AddCommand("-entityoverlayall", IN_OverlayAllUp);
    Cvar_Get("cl_context_cursor", "0", 0);
    Cvar_Get("cl_look_command", "", 0);
    Cvar_Get("cl_move_mouse", "0", 0);
    Cvar_Get("cl_mouse_speed", "0.18", CVAR_ARCHIVE);
    Cvar_Get("cl_camera_min_pitch", "-85", 0);
    Cvar_Get("cl_camera_max_pitch", "85", 0);
    Cvar_Get("cl_click_threshold", "10", 0);
    /* Old configs store pitch as wrapped negative degrees; convert the interval once at startup. */
    float lo = Cvar_Value("cl_camera_min_pitch", -85), hi = Cvar_Value("cl_camera_max_pitch", 85);
    if (lo > 180 || hi > 180) {
        if (lo > 180) lo = 360 - lo;
        if (hi > 180) hi = 360 - hi;
        Cvar_SetValue("cl_camera_min_pitch", MIN(lo, hi));
        Cvar_SetValue("cl_camera_max_pitch", MAX(lo, hi));
        fprintf(stderr, "Input: converted legacy wrapped camera pitch limits to Euler degrees\n");
    }
}

#ifdef BZ_TESTS
#include "shared/test.h"
#include "common/ui_canvas.h"
void CL_ParseLayout(sizeBuf_t *msg);
TEST(client_input, gamepad_bulk_selection_contains_only_nonbuilding_units) {
    entityState_t unit = { .flags = EF_UNIT };
    entityState_t gatherer = { .flags = EF_UNIT | EF_GATHERING };
    entityState_t building = { .flags = EF_UNIT | EF_BUILDING };
    entityState_t prop = { .flags = 0 };

    T_ASSERT(CL_GamepadBulkSelectCandidate(&unit, false));
    T_ASSERT(!CL_GamepadBulkSelectCandidate(&gatherer, false));
    T_ASSERT(CL_GamepadBulkSelectCandidate(&gatherer, true));
    T_ASSERT(!CL_GamepadBulkSelectCandidate(&building, true));
    T_ASSERT(!CL_GamepadBulkSelectCandidate(&prop, true));
    T_ASSERT(!CL_GamepadBulkSelectCandidate(NULL, true));
}

static uint32_t pan_terrain, pan_plane;
static bool CL_TestTerrain(viewDef_t const *view, float x, float y, vec3_t *point) {
    (void)view; (void)x; (void)y;
    pan_terrain++; *point = (vec3_t){ 1, 2, 3 }; return true;
}
static bool CL_TestPlane(viewDef_t const *view, float x, float y, vec3_t *point) {
    (void)view; (void)x; (void)y;
    pan_plane++; *point = (vec3_t){ 4, 5, 6 }; return true;
}
static bool CL_TestSmartEntity(viewDef_t const *view, float x, float y, uint32_t *number) {
    (void)view; (void)x; (void)y; *number = 42; return true;
}
static bool CL_TestSelectEntity(viewDef_t const *view, float x, float y, uint32_t *number) {
    (void)view; (void)x; (void)y; *number = 7; return true;
}
static bool CL_TestNoEntityAtCursor(viewDef_t const *view, float x, float y, uint32_t *number) {
    (void)view; (void)x; (void)y; (void)number; return false;
}
static bool CL_TestSmartLocation(viewDef_t const *view, float x, float y, vec3_t *point) {
    (void)view; (void)x; (void)y; *point = (vec3_t){ 123, 456, 0 }; return true;
}
static bool CL_TestNoLocation(viewDef_t const *view, float x, float y, vec3_t *point) {
    (void)view; (void)x; (void)y; (void)point; return false;
}
static bool CL_TestMinimap(float x, float y, vec2_t *point) {
    (void)y; *point = (vec2_t){ 300, 400 }; return x >= 0 && x <= 100 && y >= 0 && y <= 100;
}
static bool CL_TestNoMinimap(float x, float y, vec2_t *point) {
    (void)x; (void)y; (void)point; return false;
}
static rect_t same_type_rect;
static uint32_t CL_TestEntitiesInRect(viewDef_t const *view, rect_t const *rect, uint32_t max, uint32_t *array) {
    (void)view;
    same_type_rect = *rect;
    T_ASSERT(max >= 3);
    array[0] = 7; array[1] = 8; array[2] = 9;
    return 3;
}
static uint32_t CL_TestNoEntitiesInRect(viewDef_t const *view, rect_t const *rect, uint32_t max, uint32_t *array) {
    (void)view; (void)rect; (void)max; (void)array;
    return 0;
}
static uint32_t marquee_test_capacity, marquee_test_hits;
static uint32_t CL_TestManyEntitiesInRect(viewDef_t const *view, rect_t const *rect, uint32_t max, uint32_t *array) {
    (void)view;
    (void)rect;
    marquee_test_capacity = max;
    uint32_t const count = MIN(max, marquee_test_hits);
    FOR_LOOP(i, count) array[i] = i + 1;
    return count;
}
/* Parse "select N N N..." into its candidate numbers and return how many were sent. */
static uint32_t CL_TestSelectCandidates(cstring_t command, uint32_t *out, uint32_t max_out) {
    uint32_t count = 0;
    cstring_t cursor = command + 6;
    T_ASSERT(!strncmp(command, "select", 6));
    while (*cursor == ' ') {
        char *end;
        uint32_t const value = (uint32_t)strtoul(cursor + 1, &end, 10);
        T_ASSERT(end > cursor + 1);
        if (count < max_out) out[count] = value;
        count++;
        cursor = end;
    }
    T_EQ(*cursor, '\0');
    return count;
}
static void CL_TestMarqueeRelease(uint32_t hits, uint32_t num_selected, uint32_t const *selected, SDL_Keymod mods,
                                  char *command) {
    static uint8_t data[1024];
    re.EntitiesInRect = CL_TestManyEntitiesInRect;
    cls.state = ca_active;
    cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input = (__typeof__(input)){ .focus = true };
    cl.selection.in_progress = true;
    cl.selection.rect = (rect_t){ .x = 100, .y = 100, .w = 200, .h = 200 };
    cl.selection.num_selected = num_selected;
    FOR_LOOP(i, num_selected) cl.selection.entity_nums[i] = selected[i];
    SDL_SetModState(mods);
    marquee_test_capacity = 0;
    marquee_test_hits = hits;
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    IN_SelectUp();

    T_EQ(marquee_test_capacity, CL_SELECTION_CANDIDATE_LIMIT);
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
}
static bool CL_TestCameraUsesTerrainHeight(void) { return false; }
static size2_t CL_TestWindowSize(void) { return (size2_t){ 1024, 768 }; }

static int smart_trace_order;
static bool CL_TestSmartEntityOrder(viewDef_t const *view, float x, float y, uint32_t *number) {
    (void)view; (void)x; (void)y; smart_trace_order = 1; *number = 42; return true;
}
static bool CL_TestSmartLocationOrder(viewDef_t const *view, float x, float y, vec3_t *point) {
    (void)view; (void)x; (void)y; T_ASSERT(smart_trace_order == 1); *point = (vec3_t){ 123, 456, 0 }; return true;
}

TEST(client_input, marquee_submits_candidates_beyond_local_selection_limit) {
    __typeof__(input) old_input = input;
    __typeof__(cl.selection) old_sel = cl.selection;
    sizeBuf_t old_msg = cls.netchan.message;
    refExport_t saved = re;
    viewDef_t old_view = cl.viewDef;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    int old_limit = Cvar_Integer("cl_selection_limit", 64);
    SDL_Keymod old_mod = SDL_GetModState();
    char command[512];
    uint32_t candidates[MAX_SELECTED_ENTITIES];

    Cvar_Set("cl_selection_limit", "24");

    /* 30 eligible hits: the local cache keeps 24, the server receives all 30. */
    CL_TestMarqueeRelease(30, 0, NULL, KMOD_NONE, command);
    T_EQ(cl.selection.num_selected, 24);
    T_EQ(CL_TestSelectCandidates(command, candidates, MAX_SELECTED_ENTITIES), 30);
    T_EQ(candidates[0], 1);
    T_EQ(candidates[29], 30);

    /* 70 hits: the command parser has 64 tokens, so the marquee asks the
     * renderer for 63 and never emits a 64th candidate. */
    CL_TestMarqueeRelease(70, 0, NULL, KMOD_NONE, command);
    T_EQ(cl.selection.num_selected, 24);
    T_EQ(CL_TestSelectCandidates(command, candidates, MAX_SELECTED_ENTITIES), CL_SELECTION_CANDIDATE_LIMIT);
    T_EQ(candidates[CL_SELECTION_CANDIDATE_LIMIT - 1], CL_SELECTION_CANDIDATE_LIMIT);

    input = old_input;
    cl.selection = old_sel;
    cl.viewDef = old_view;
    re = saved;
    cls.netchan.message = old_msg;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
    Cvar_SetValue("cl_selection_limit", old_limit);
    SDL_SetModState(old_mod);
}

TEST(client_input, shift_marquee_merges_existing_selection_within_candidate_cap) {
    __typeof__(input) old_input = input;
    __typeof__(cl.selection) old_sel = cl.selection;
    sizeBuf_t old_msg = cls.netchan.message;
    refExport_t saved = re;
    viewDef_t old_view = cl.viewDef;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    int old_limit = Cvar_Integer("cl_selection_limit", 64);
    SDL_Keymod old_mod = SDL_GetModState();
    char command[512];
    uint32_t candidates[MAX_SELECTED_ENTITIES];
    uint32_t existing[10] = { 1000, 1001, 1002, 1003, 1004, 1005, 1006, 1007, 1008, 3 };

    Cvar_Set("cl_selection_limit", "24");

    /* Shift+drag keeps the current selection first, appends the new hits
     * without duplicates (3 is already selected), and stops at the same 63
     * candidate cap as a plain marquee rather than merging a 64th entry. */
    CL_TestMarqueeRelease(60, 10, existing, KMOD_LSHIFT, command);
    T_EQ(cl.selection.num_selected, 24);
    T_EQ(CL_TestSelectCandidates(command, candidates, MAX_SELECTED_ENTITIES), CL_SELECTION_CANDIDATE_LIMIT);
    FOR_LOOP(i, 10) T_EQ(candidates[i], existing[i]);
    T_EQ(candidates[10], 1);
    T_EQ(candidates[11], 2);
    T_EQ(candidates[12], 4);
    T_EQ(candidates[CL_SELECTION_CANDIDATE_LIMIT - 1], 54);
    FOR_LOOP(i, 24) T_EQ(cl.selection.entity_nums[i], candidates[i]);

    /* A small merge below the cap sends every unique member. */
    CL_TestMarqueeRelease(5, 10, existing, KMOD_LSHIFT, command);
    T_EQ(cl.selection.num_selected, 14);
    T_EQ(CL_TestSelectCandidates(command, candidates, MAX_SELECTED_ENTITIES), 14);
    T_EQ(candidates[13], 5);

    input = old_input;
    cl.selection = old_sel;
    cl.viewDef = old_view;
    re = saved;
    cls.netchan.message = old_msg;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
    Cvar_SetValue("cl_selection_limit", old_limit);
    SDL_SetModState(old_mod);
}

/* Exercise the wire command without letting transient input state leak into later suites. */

TEST(client_input, same_type_selection_click_paths_use_visible_matching_candidates) {
    uint8_t data[256];
    __typeof__(input) old_input = input;
    __typeof__(cl.selection) old_sel = cl.selection;
    sizeBuf_t old_msg = cls.netchan.message;
    refExport_t saved = re;
    viewDef_t old_view = cl.viewDef;
    uint32_t old_time = cl.time;
    uint32_t old_class[3] = { cl.ents[7].current.class_id, cl.ents[8].current.class_id,
                           cl.ents[9].current.class_id };
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    int old_limit = Cvar_Integer("cl_selection_limit", 64);
    int old_same_type = Cvar_Integer("cl_same_type_select", 0);
    SDL_Keymod old_mod = SDL_GetModState();
    char command[128];

    re.TraceEntity = CL_TestSelectEntity; re.EntitiesInRect = CL_TestEntitiesInRect;
    re.GetWindowSize = CL_TestWindowSize;
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input = (__typeof__(input)){ .focus = true };
    Cvar_Set("cl_selection_limit", "64"); Cvar_Set("cl_same_type_select", "1");
    cl.viewDef.viewport = (rect_t){ .x = 0.1f, .y = 0.2f, .w = 0.5f, .h = 0.6f };
    cl.ents[7].current.class_id = 0x11111111u;
    cl.ents[8].current.class_id = 0x11111111u;
    cl.ents[9].current.class_id = 0x22222222u;

    /* First ordinary click establishes the double-click anchor. */
    SDL_SetModState(KMOD_NONE); cl.time = 1000;
    input.select = true; cl.selection.in_progress = true;
    cl.selection.rect = (rect_t){ .x = 200, .y = 200, .w = 0, .h = 0 };
    SZ_Init(&cls.netchan.message, data, sizeof(data)); IN_SelectUp();
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command); T_STREQ(command, "select 7");

    /* A second click inside the 500 ms window expands to same-type units. */
    cl.time = 1200; input.select = true; cl.selection.in_progress = true;
    cl.selection.rect = (rect_t){ .x = 200, .y = 200, .w = 0, .h = 0 };
    SZ_Init(&cls.netchan.message, data, sizeof(data)); IN_SelectUp();
    T_FEQ(same_type_rect.x, 102.4f, 0.01f); T_FEQ(same_type_rect.y, 153.6f, 0.01f);
    T_FEQ(same_type_rect.w, 512.0f, 0.01f); T_FEQ(same_type_rect.h, 460.8f, 0.01f);
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command); T_STREQ(command, "select 7 sametype 8");

    /* Ctrl+click takes the same path without needing a previous click. */
    CL_ResetSelectClickChain(); SDL_SetModState(KMOD_LCTRL); cl.time = 2000;
    input.select = true; cl.selection.in_progress = true;
    cl.selection.rect = (rect_t){ .x = 200, .y = 200, .w = 0, .h = 0 };
    SZ_Init(&cls.netchan.message, data, sizeof(data)); IN_SelectUp();
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command); T_STREQ(command, "select 7 sametype 8");
    T_EQ(cl.selection.num_selected, 1); T_EQ(cl.selection.entity_nums[0], 7);

    /* Shift keeps its existing queue/toggle path instead of inventing partial
     * same-type Shift semantics in the shared client. */
    CL_ResetSelectClickChain(); SDL_SetModState(KMOD_LCTRL | KMOD_LSHIFT); cl.time = 2200;
    input.select = true; cl.selection.in_progress = true;
    cl.selection.rect = (rect_t){ .x = 200, .y = 200, .w = 0, .h = 0 };
    SZ_Init(&cls.netchan.message, data, sizeof(data)); IN_SelectUp();
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command); T_STREQ(command, "select 7 queue");
    T_EQ(input.last_select_entity, 0);

    input = old_input; cl.selection = old_sel; cl.viewDef = old_view; cl.time = old_time; re = saved;
    cl.ents[7].current.class_id = old_class[0]; cl.ents[8].current.class_id = old_class[1];
    cl.ents[9].current.class_id = old_class[2]; cls.netchan.message = old_msg;
    cls.state = old_state; cls.key_dest = old_dest; cl.playerstate.client_ui_state = old_ui;
    Cvar_SetValue("cl_selection_limit", old_limit); Cvar_SetValue("cl_same_type_select", old_same_type);
    SDL_SetModState(old_mod);
}

TEST(client_input, point_only_target_click_over_entity_sends_ground_point) {
    uint8_t data[128];
    sizeBuf_t old_msg = cls.netchan.message;
    refExport_t saved = re;
    __typeof__(cl.selection) old_selection = cl.selection;
    __typeof__(input) old_input = input;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    uint32_t old_cursor_flags = cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS];
    SDL_Keymod old_mod = SDL_GetModState();
    char command[64];

    re.TraceEntity = CL_TestSelectEntity;
    re.TraceLocation = CL_TestSmartLocation;
    cls.state = ca_active; cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT;
    input = (__typeof__(input)){ .focus = true, .select = true };
    cl.selection.in_progress = true;
    cl.selection.rect = (rect_t){ .x = 200, .y = 200, .w = 0, .h = 0 };
    SDL_SetModState(KMOD_NONE);
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    IN_SelectUp();

    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "point 123 456");
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);

    re = saved; cls.netchan.message = old_msg; cl.selection = old_selection; input = old_input;
    cls.state = old_state; cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = old_cursor_flags;
    SDL_SetModState(old_mod);
}

TEST(client_input, final_shift_release_notifies_game_order_queue) {
    uint8_t data[128];
    sizeBuf_t old_msg = cls.netchan.message;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_focus = input.focus;
    SDL_Keymod old_mod = SDL_GetModState();
    cstring_t release_command = CL_GameOrderQueueReleaseCommand();
    char command[64];

    cls.state = ca_active;
    cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input.focus = true;

    SDL_SetModState(KMOD_NONE);
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_SendOrderQueueReleaseOnShiftUp(SDLK_LSHIFT, KMOD_LSHIFT);
    if (release_command) {
        T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
        MSG_ReadString(&cls.netchan.message, command);
        T_STREQ(command, release_command);
    } else T_EQ(cls.netchan.message.cursize, 0);

    SDL_SetModState(KMOD_RSHIFT);
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_SendOrderQueueReleaseOnShiftUp(SDLK_LSHIFT, KMOD_LSHIFT | KMOD_RSHIFT);
    T_EQ(cls.netchan.message.cursize, 0);

    SDL_SetModState(KMOD_NONE);
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_SendOrderQueueReleaseOnShiftUp(SDLK_a, KMOD_NONE);
    T_EQ(cls.netchan.message.cursize, 0);

    cls.netchan.message = old_msg;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
    input.focus = old_focus;
    SDL_SetModState(old_mod);
}

TEST(client_input, entity_overlay_bindings_hold_categories_and_both_alt_keys) {
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_focus = input.focus, add = !Cmd_Exists("+entityoverlayall");
    float old_default = Cvar_Value("cl_entity_overlay_default", 0);
    char left[80], right[80], bracket[80], bracket_right[80];
    strlcpy(left, Key_GetBinding(K_LALT, 0), sizeof(left));
    strlcpy(right, Key_GetBinding(K_RALT, 0), sizeof(right));
    strlcpy(bracket, Key_GetBinding('[', 0), sizeof(bracket));
    strlcpy(bracket_right, Key_GetBinding(']', 0), sizeof(bracket_right));
    if (add) {
        Cmd_AddCommand("+entityoverlayall", IN_OverlayAllDown); Cmd_AddCommand("-entityoverlayall", IN_OverlayAllUp);
        Cmd_AddCommand("+entityoverlaya", IN_OverlayADown); Cmd_AddCommand("-entityoverlaya", IN_OverlayAUp);
        Cmd_AddCommand("+entityoverlayb", IN_OverlayBDown); Cmd_AddCommand("-entityoverlayb", IN_OverlayBUp);
    }
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input.focus = true; overlay_a = overlay_b = false; overlay_all_keys = 0;
    Cvar_SetValue("cl_entity_overlay_default", 0);
    Key_SetBinding(K_LALT, 0, "+entityoverlayall");
    Key_SetBinding(K_RALT, 0, "+entityoverlayall");
    Key_SetBinding('[', 0, "+entityoverlaya");
    Key_SetBinding(']', 0, "+entityoverlayb");
    CL_InputKeyEvent('[', 0, true, 10); T_EQ(CL_EntityOverlayMask(), EF_OVERLAY_A);
    CL_InputKeyEvent(']', 0, true, 10); T_EQ(CL_EntityOverlayMask(), EF_OVERLAY_A | EF_OVERLAY_B);
    CL_InputKeyEvent(']', 0, false, 10); T_EQ(CL_EntityOverlayMask(), EF_OVERLAY_A);
    CL_InputKeyEvent(K_LALT, KEY_MOD_ALT, true, 11);
    CL_InputKeyEvent(K_RALT, KEY_MOD_ALT, true, 12);
    T_EQ(CL_EntityOverlayMask(), EF_OVERLAY_A | EF_OVERLAY_B | EF_OVERLAY_C);
    CL_InputKeyEvent(K_LALT, KEY_MOD_ALT, false, 13); T_ASSERT(CL_EntityOverlayAllHeld());
    CL_InputKeyEvent(K_RALT, 0, false, 14); T_ASSERT(!CL_EntityOverlayAllHeld());
    T_EQ(CL_EntityOverlayMask(), EF_OVERLAY_A);
    CL_InputKeyEvent('[', 0, false, 15); T_EQ(CL_EntityOverlayMask(), 0);
    T_EQ(CL_SDLKeyToKeyCode(SDLK_LALT), K_LALT);
    T_EQ(CL_SDLKeyToKeyCode(SDLK_RALT), K_RALT);
    Key_SetBinding(K_LALT, 0, left); Key_SetBinding(K_RALT, 0, right); Key_SetBinding('[', 0, bracket);
    Key_SetBinding(']', 0, bracket_right);
    if (add) {
        Cmd_RemoveCommand("+entityoverlayall"); Cmd_RemoveCommand("-entityoverlayall");
        Cmd_RemoveCommand("+entityoverlaya"); Cmd_RemoveCommand("-entityoverlaya");
        Cmd_RemoveCommand("+entityoverlayb"); Cmd_RemoveCommand("-entityoverlayb");
    }
    overlay_a = overlay_b = false; overlay_all_keys = 0;
    Cvar_SetValue("cl_entity_overlay_default", old_default);
    cls.state = old_state; cls.key_dest = old_dest; cl.playerstate.client_ui_state = old_ui; input.focus = old_focus;
}

TEST(client_input, message_mode_is_opened_by_game_binding) {
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_focus = input.focus;
    bool add_command = !Cmd_Exists("messagemode");
    char old_binding[80];

    strlcpy(old_binding, Key_GetBinding(K_ENTER, 0), sizeof(old_binding));
    if (add_command) Cmd_AddCommand("messagemode", CL_ChatOpen_f);
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input.focus = true;
    Key_SetBinding(K_ENTER, 0, "");
    CL_InputKeyEvent(K_ENTER, 0, true, 10);
    T_ASSERT(!CL_ChatActive());
    CL_InputKeyEvent(K_ENTER, 0, false, 11);
    Key_SetBinding(K_ENTER, 0, "messagemode");
    CL_InputKeyEvent(K_ENTER, 0, true, 12);
    T_ASSERT(CL_ChatActive());
    CL_ChatTextInput("hello");
    T_STREQ(SCR_GetStringValue(&MAKE(uiFrame_t, .stat = UI_STAT_CLIENT_MESSAGE_TEXT, .text = "Message: ")),
            "Message: hello_");
    CL_ChatKey(SDLK_ESCAPE);
    T_ASSERT(!CL_ChatActive());
    CL_InputKeyEvent(K_ENTER, 0, false, 13);
    T_EQ(CL_SDLKeyToKeyCode(SDLK_KP_ENTER), K_ENTER);
    Key_SetBinding(K_ENTER, 0, old_binding);
    if (add_command) Cmd_RemoveCommand("messagemode");
    cls.state = old_state; cls.key_dest = old_dest; cl.playerstate.client_ui_state = old_ui;
    input.focus = old_focus;
}

TEST(client_input, zoom_reset_returns_to_default_after_zooming_in) {
    uint8_t data[128];
    sizeBuf_t old_msg = cls.netchan.message;
    viewDef_t old_view = cl.viewDef;
    __typeof__(cl.camera_prediction) old_prediction = cl.camera_prediction;
    __typeof__(gamepad) old_gamepad = gamepad;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_focus = input.focus;
    bool add_command = !Cmd_Exists("zoomdefault");

    if (add_command) Cmd_AddCommand("zoomdefault", CL_ZoomDefault_f);
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input.focus = true;
    gamepad.down_dpad[0] = true;
    cl.viewDef.camerastate[0].distance = cl.viewDef.camerastate[1].distance = 1200.0f;
    cl.viewDef.camerastate[0].viewangles = (vec3_t){ 10, 0, 20 };
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_GamepadRightStick(true); Cbuf_Execute();

    T_FEQ(cl.viewDef.camerastate[0].distance, 1650.0f, 0.001f);
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_input);
    inputCmd_t cmd;
    T_ASSERT(MSG_ReadInput(&cls.netchan.message, &cmd));
    T_EQ(cmd.action, BZ_INPUT_VIEW);
    T_FEQ(cmd.view.distance, 1650.0f, 0.001f);

    cls.netchan.message = old_msg; cl.viewDef = old_view; cl.camera_prediction = old_prediction;
    gamepad = old_gamepad;
    cls.state = old_state; cls.key_dest = old_dest; cl.playerstate.client_ui_state = old_ui;
    input.focus = old_focus;
    if (add_command) Cmd_RemoveCommand("zoomdefault");
}

static void CL_TestOrderQueueReleaseMessage(void) {
    cstring_t command = CL_GameOrderQueueReleaseCommand();
    char text[64];
    if (!command) { T_EQ(cls.netchan.message.cursize, 0); return; }
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, text);
    T_STREQ(text, command);
}

TEST(client_input, shift_release_reaches_game_when_console_owns_keyup) {
    uint8_t data[128];
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    SDL_Event event = { .key = { .type = SDL_KEYUP, .keysym.sym = SDLK_LSHIFT, .keysym.mod = KMOD_LSHIFT } };
    SDL_Keymod old_mod = SDL_GetModState();

    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0); SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    input = (__typeof__(input)){ .focus = true };
    cls.state = ca_active; cls.key_dest = key_console; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    T_EQ(SDL_PushEvent(&event), 1); CL_Input();
    CL_TestOrderQueueReleaseMessage();

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT); SDL_QuitSubSystem(SDL_INIT_EVENTS);
    cl = *old_cl; MemFree(old_cl); cls = old_cls; input = old_input; mouse = old_mouse;
    SDL_SetModState(old_mod);
}

TEST(client_input, focus_loss_releases_game_order_queue) {
    uint8_t data[128];
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    SDL_Event event = { .window = { .type = SDL_WINDOWEVENT, .event = SDL_WINDOWEVENT_FOCUS_LOST } };
    SDL_Keymod old_mod = SDL_GetModState();

    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0); SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    input = (__typeof__(input)){ .focus = true };
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    T_EQ(SDL_PushEvent(&event), 1); CL_Input();
    CL_TestOrderQueueReleaseMessage();
    T_ASSERT(!input.focus);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT); SDL_QuitSubSystem(SDL_INIT_EVENTS);
    cl = *old_cl; MemFree(old_cl); cls = old_cls; input = old_input; mouse = old_mouse;
    SDL_SetModState(old_mod);
}

TEST(client_input, smart_entity_click_preserves_ground_point) {
    uint8_t data[256];
    __typeof__(cl.selection) old_sel = cl.selection;
    sizeBuf_t old_msg = cls.netchan.message;
    refExport_t saved = re;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_focus = input.focus;
    SDL_Keymod old_mod = SDL_GetModState();
    char command[128];

    re.TraceMinimap = CL_TestNoMinimap; re.TraceEntity = CL_TestSmartEntity; re.TraceLocation = CL_TestSmartLocation;
    re.GetWindowSize = CL_TestWindowSize;
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input.focus = true; cl.selection.num_selected = 0;
    FOR_LOOP(i, 2) {
        SDL_SetModState(i ? KMOD_LSHIFT : KMOD_NONE);
        SZ_Init(&cls.netchan.message, data, sizeof(data));
        CL_SendSmartCommand(10, 20);
        T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
        MSG_ReadString(&cls.netchan.message, command);
        T_STREQ(command, i ? "smart 42 123 456 queue" : "smart 42 123 456");
        T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
    }
    SDL_SetModState(KMOD_NONE);
    SZ_Init(&cls.netchan.message, data, sizeof(data)); re.TraceLocation = CL_TestNoLocation;
    CL_SendSmartCommand(10, 20);
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "smart 42");
    cl.selection = old_sel; re = saved; cls.netchan.message = old_msg;
    cls.state = old_state; cls.key_dest = old_dest; input.focus = old_focus;
    cl.playerstate.client_ui_state = old_ui; SDL_SetModState(old_mod);
}

TEST(client_input, smart_entity_trace_precedes_ground_trace) {
    uint8_t data[256];
    refExport_t saved = re;
    sizeBuf_t old_msg = cls.netchan.message;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_focus = input.focus;

    re.TraceMinimap = CL_TestNoMinimap; re.TraceEntity = CL_TestSmartEntityOrder; re.TraceLocation = CL_TestSmartLocationOrder;
    re.GetWindowSize = CL_TestWindowSize;
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input.focus = true; smart_trace_order = 0;
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_SendSmartCommand(10, 20);
    T_EQ(smart_trace_order, 1);
    re = saved; cls.netchan.message = old_msg; cls.state = old_state; cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui; input.focus = old_focus;
}

/* A remote client owns its collision world; input tests cannot borrow a previous game-module fixture. */
static void CL_TestWorldBounds(bool set) {
#ifdef BZ_CLIENT_WORLD
    extern void CM_SetupTestWorldBounds(box2_t const *bounds);
    box2_t bounds = { .min = { 0, 0 }, .max = { 1024, 768 } };
    CM_SetupTestWorldBounds(set ? &bounds : NULL);
#else
    (void)set;
#endif
}

TEST(client_input, quick_arrow_press_is_sampled_before_release) {
    uint8_t data[256];
    struct client_state old_cl = cl;
    struct client_static old_cls = cls;
    refExport_t saved = re;
    __typeof__(input) old_input = input;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    float old_speed = Cvar_Value("cl_camera_scroll_speed", 0);
    bool add_down = !Cmd_Exists("+camwest"), add_up = !Cmd_Exists("-camwest");
    UINAME old_bind;

    CL_TestWorldBounds(true);
    if (add_down) Cmd_AddCommand("+camwest", IN_CamWestDown);
    if (add_up) Cmd_AddCommand("-camwest", IN_CamWestUp);
    strlcpy(old_bind, Key_GetBinding(K_LEFTARROW, 0), sizeof(old_bind));
    Key_SetBinding(K_LEFTARROW, 0, "+camwest");
    re.GetWindowSize = CL_TestWindowSize; re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    cl.viewDef.camerastate[0].origin = (vec3_t){0}; cl.viewDef.camerastate[0].viewangles = (vec3_t){0};
    input = (__typeof__(input)){ .focus = true, .last_ms = SDL_GetTicks() - 16 };
    Cvar_SetValue("cl_camera_scroll_speed", 1400);
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_InputKeyEvent(K_LEFTARROW, 0, true, 0); CL_Input();
    T_ASSERT(cam_west);
    T_STREQ(Key_GetBinding(K_LEFTARROW, 0), "+camwest");
    Cbuf_AddText("-camwest\n"); Cbuf_Execute();
    T_ASSERT(!cam_west);

    cl = old_cl; cls = old_cls; re = saved; input = old_input;
    cls.state = old_state; cls.key_dest = old_dest; cl.playerstate.client_ui_state = old_ui;
    Cvar_SetValue("cl_camera_scroll_speed", old_speed);
    if (add_down) Cmd_RemoveCommand("+camwest");
    if (add_up) Cmd_RemoveCommand("-camwest");
    Key_SetBinding(K_LEFTARROW, 0, old_bind);
    CL_TestWorldBounds(false);
}

/* Minimap focus is shared input: selection capacity cannot change its packet or drag lifecycle. */
TEST(client_input, minimap_focus_and_release_are_selection_independent) {
    CL_TestWorldBounds(true);
    uint8_t data[256];
    __typeof__(cl.selection) old_sel = cl.selection;
    __typeof__(cl.camera_prediction) old_pred = cl.camera_prediction;
    __typeof__(input) old_input = input;
    viewDef_t old_view = cl.viewDef;
    mouseEvent_t old_mouse = mouse;
    sizeBuf_t old_msg = cls.netchan.message;
    refExport_t saved = re;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    int old_limit = Cvar_Integer("cl_selection_limit", 64);
    vec2_t expected = CL_ClampCameraPosition((vec2_t){ 300, 400 });
    inputCmd_t cmd;

    re.TraceMinimap = CL_TestMinimap; re.GetWindowSize = CL_TestWindowSize;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    input.focus = true; input.select = false; cl.selection.in_progress = false;
    mouse.origin = (vec2_t){ 10, 20 };
    FOR_LOOP(i, 2) {
        Cvar_SetValue("cl_selection_limit", i ? 64 : 1);
        SZ_Init(&cls.netchan.message, data, sizeof(data));
        IN_SelectDown();
        T_ASSERT(!input.select && !cl.selection.in_progress);
        T_EQ(MSG_ReadByte(&cls.netchan.message), clc_input);
        T_ASSERT(MSG_ReadInput(&cls.netchan.message, &cmd));
        T_EQ(cmd.action, BZ_INPUT_FOCUS);
        T_FEQ(cmd.focus.x, expected.x, 0.001f); T_FEQ(cmd.focus.y, expected.y, 0.001f);
        T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
        FOR_LOOP(j, 2) {
            T_FEQ(cl.viewDef.camerastate[j].origin.x, expected.x, 0.001f);
            T_FEQ(cl.viewDef.camerastate[j].origin.y, expected.y, 0.001f);
        }
        SZ_Init(&cls.netchan.message, data, sizeof(data));
        CL_UpdateMinimapDrag(30, 40);
        T_EQ(MSG_ReadByte(&cls.netchan.message), clc_input);
        T_ASSERT(MSG_ReadInput(&cls.netchan.message, &cmd));
        T_EQ(cmd.action, BZ_INPUT_FOCUS);
        IN_SelectUp();
        SZ_Init(&cls.netchan.message, data, sizeof(data));
        CL_UpdateMinimapDrag(50, 60);
        T_EQ(cls.netchan.message.cursize, 0);
        T_ASSERT(!CL_TryMinimapClick(-1, 20));
        CL_UpdateMinimapDrag(50, 60);
        T_EQ(cls.netchan.message.cursize, 0);
        cls.key_dest = key_menu;
        IN_SelectDown(); IN_SelectUp();
        T_EQ(cls.netchan.message.cursize, 0);
        cls.key_dest = key_game;
    }
    cl.selection = old_sel; cl.camera_prediction = old_pred; cl.viewDef = old_view;
    input = old_input; mouse = old_mouse;
    Cvar_SetValue("cl_selection_limit", old_limit);
    re = saved; cls.netchan.message = old_msg; cls.state = old_state; cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
    CL_TestWorldBounds(false);
}

static uint32_t hover_trace_calls;
static vec2_t hover_trace_point;
static bool CL_TestHoverEntity(viewDef_t const *view, float x, float y, uint32_t *number) {
    (void)view; hover_trace_calls++; hover_trace_point = (vec2_t){ x, y }; *number = 7; return true;
}

TEST(client_input, name_only_entity_survives_default_hover_filter) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t saved = re;
    float old_hover_only = Cvar_Value("cl_hover_health_only", 1);
    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.TraceEntity = CL_TestHoverEntity; re.GetWindowSize = CL_TestWindowSize;
    Cvar_SetValue("cl_hover_health_only", 1);
    cl.ents[7].current = (entityState_t){ .number = 7, .model = 1, .name = 1 };
    cl.ents[7].current.stats[ENT_HEALTH] = 1;
    T_ASSERT(CL_EntityAllowsWorldHover(&cl.ents[7].current));
    CL_UpdateHover(101, 202);
    T_EQ(cl.hover_entity, 7);
    cl.ents[7].current.name = 0;
    CL_UpdateHover(101, 202);
    T_EQ(cl.hover_entity, 0);
    cl.ents[7].current.flags = EF_HOVER_HEALTH;
    CL_UpdateHover(101, 202);
    T_EQ(cl.hover_entity, 7);
    cl.ents[7].current.flags |= EF_NOT_SELECTABLE;
    CL_UpdateHover(101, 202);
    T_EQ(cl.hover_entity, 0);
    cl = *old_cl; MemFree(old_cl); cls = old_cls; re = saved;
    Cvar_SetValue("cl_hover_health_only", old_hover_only);
}

TEST(client_input, hover_trace_coalesces_mouse_motion_in_input_pump) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t saved = re;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    float old_hover_only = Cvar_Value("cl_hover_health_only", 1);
    float old_context_cursor = Cvar_Value("cl_context_cursor", 0);
    SDL_Event events[] = {
        { .motion = { .type = SDL_MOUSEMOTION, .x = 101, .y = 202 } },
        { .motion = { .type = SDL_MOUSEMOTION, .x = 303, .y = 404 } },
        { .motion = { .type = SDL_MOUSEMOTION, .x = 505, .y = 606 } },
    };

    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0); SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    input = (__typeof__(input)){ .focus = true };
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.TraceEntity = CL_TestHoverEntity; re.GetWindowSize = CL_TestWindowSize;
    Cvar_SetValue("cl_hover_health_only", 0); Cvar_SetValue("cl_context_cursor", 0);
    hover_trace_calls = 0; hover_trace_point = (vec2_t){ 0 };
    FOR_LOOP(i, sizeof(events) / sizeof(events[0])) T_EQ(SDL_PushEvent(&events[i]), 1);
    CL_Input();
    T_EQ(hover_trace_calls, 1); T_FEQ(hover_trace_point.x, 505, 0.001f);
    T_FEQ(hover_trace_point.y, 606, 0.001f); T_EQ(cl.hover_entity, 7);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT); SDL_QuitSubSystem(SDL_INIT_EVENTS);
    cl = *old_cl; MemFree(old_cl); cls = old_cls; re = saved; input = old_input; mouse = old_mouse;
    Cvar_SetValue("cl_hover_health_only", old_hover_only); Cvar_SetValue("cl_context_cursor", old_context_cursor);
}

/* Keep the SDL queue, key binding, layout hit test and command buffer in the regression path. */
static uint32_t test_menu_mouse, test_menu_text, test_menu_keys;
static uint32_t test_gamepad_menu_navigations;
static bool CL_TestMenuGamepadNavigate(int direction, int x, int y, int *out_x, int *out_y) {
    test_gamepad_menu_navigations++;
    *out_x = x + (direction + 1) * 10;
    *out_y = y + (direction + 1) * 20;
    return true;
}
static bool CL_TestMenuMouse(menuMouseEvent_t event, int x, int y, int32_t param, uint32_t mods) {
    (void)event; (void)x; (void)y; (void)param; (void)mods; test_menu_mouse++; return false;
}
static void CL_TestMenuText(cstring_t text) { T_STREQ(text, "test"); test_menu_text++; }
static void CL_TestMenuKey(int key, uint32_t mods, bool down, uint32_t time) { (void)key; (void)mods; (void)down; (void)time; test_menu_keys++; }
static int CL_TestPollMenuEvent(SDL_Event *event) {
    int result = SDL_PollEvent(event);
    /* SDL2-compat cannot convert pushed SDL_TEXTINPUT to SDL3 and can crash.
     * Queue a marker instead, then supply the text at the polling boundary so
     * the real input pump still checks its ordering and menu/world routing. */
    if (result && event->type == SDL_USEREVENT && event->user.data1 == &test_menu_text)
        *event = (SDL_Event){ .text = { .type = SDL_TEXTINPUT, .text = "test" } };
    return result;
}
TEST(client_input, menu_sdl_input_is_exclusive_with_world_presentation) {
    struct client_state *old = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    menuExport_t old_menu = menu;
    UINAME click_bind, key_bind;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    SDL_Event events[] = {
        { .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .x = 10, .y = 20 } },
        { .button = { .type = SDL_MOUSEBUTTONUP, .button = SDL_BUTTON_LEFT, .x = 10, .y = 20 } },
        { .motion = { .type = SDL_MOUSEMOTION, .x = 10, .y = 20 } },
        { .wheel = { .type = SDL_MOUSEWHEEL, .y = 1 } },
        { .user = { .type = SDL_USEREVENT, .data1 = &test_menu_text } },
        { .key = { .type = SDL_KEYDOWN, .keysym.sym = SDLK_F12 } },
    };
    memcpy(old, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){0}; cls.key_dest = key_menu;
    menu.MouseEvent = CL_TestMenuMouse; menu.TextInput = CL_TestMenuText; menu.KeyEvent = CL_TestMenuKey;
    re.GetWindowSize = CL_TestWindowSize;
    strlcpy(click_bind, Key_GetBinding(K_MOUSE1, 0), sizeof(click_bind));
    strlcpy(key_bind, Key_GetBinding(K_F12, 0), sizeof(key_bind));
    Key_SetBinding(K_MOUSE1, 0, ""); Key_SetBinding(K_F12, 0, "");
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    test_menu_mouse = test_menu_text = test_menu_keys = 0;
    FOR_LOOP(mode, 3) {
        cls.state = mode == 0 ? ca_active : mode == 1 ? ca_connected : ca_disconnected;
        cl.playerstate.client_ui_state = mode == 1 ? CLIENT_UI_LOADING : CLIENT_UI_GAME;
        FOR_LOOP(i, sizeof(events) / sizeof(events[0])) T_EQ(SDL_PushEvent(&events[i]), 1);
        CL_InputEvents(CL_TestPollMenuEvent);
        if (mode < 2) {
            T_EQ(test_menu_mouse, 0); T_EQ(test_menu_text, 0); T_EQ(test_menu_keys, 0);
        } else {
            T_EQ(test_menu_mouse, 4); T_EQ(test_menu_text, 1); T_ASSERT(test_menu_keys > 0);
        }
    }
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    Key_SetBinding(K_MOUSE1, 0, click_bind); Key_SetBinding(K_F12, 0, key_bind); mouse = old_mouse;
    memcpy(&cl, old, sizeof(cl)); MemFree(old); cls = old_cls; menu = old_menu; re = old_re; input = old_input;
}

TEST(client_input, gamepad_dpad_moves_pointer_through_start_menu_controls) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    menuExport_t old_menu = menu;
    __typeof__(gamepad) old_gamepad = gamepad;
    mouseEvent_t old_mouse = mouse;
    SDL_Event event;

    gamepad = (__typeof__(gamepad)){0};
    cls.state = ca_disconnected;
    cls.key_dest = key_menu;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    menu.GamepadNavigate = CL_TestMenuGamepadNavigate;
    test_gamepad_menu_navigations = 0;
    mouse.origin = (vec2_t){ 100, 200 };
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);

    CL_GamepadDpad(0, true, 100);
    T_EQ(test_gamepad_menu_navigations, 1);
    T_FEQ(mouse.origin.x, 110, 0.001f);
    T_FEQ(mouse.origin.y, 220, 0.001f);
    T_EQ(SDL_PollEvent(&event), 1);
    T_EQ(event.type, SDL_MOUSEMOTION);
    T_EQ(event.motion.x, 110);
    T_EQ(event.motion.y, 220);
    CL_GamepadDpad(0, false, 101);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    cls = old_cls;
    memcpy(&cl, old_cl, sizeof(cl));
    MemFree(old_cl);
    menu = old_menu;
    gamepad = old_gamepad;
    mouse = old_mouse;
}

TEST(client_input, gamepad_a_point_target_bypasses_same_type_double_tap) {
    __typeof__(gamepad) old_gamepad = gamepad;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    viewDef_t old_view = cl.viewDef;
    uint32_t old_cursor_flags = cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS];
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_pointer_down = gamepad_a_pointer_down;
    bool old_release_pending = gamepad_a_release_pending;
    bool old_cancel_release = gamepad_a_cancel_release;
    bool old_radial_active = SCR_GamepadRadialActive();
    SDL_Event event;
    bool down_seen = false, up_seen = false;

    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SCR_GamepadRadialCancel();
    gamepad = (__typeof__(gamepad)){ .a = true, .last_a_released = 100 };
    gamepad_a_pointer_down = false;
    gamepad_a_release_pending = false;
    gamepad_a_cancel_release = false;
    cls.state = ca_active;
    cls.key_dest = key_game;
    input.focus = true;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.GetWindowSize = CL_TestWindowSize;
    cl.viewDef.viewport = (rect_t){ .w = 1.0f, .h = 1.0f };
    re.TraceLocation = CL_TestSmartLocation;
    re.TraceEntity = CL_TestNoEntityAtCursor;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT;
    mouse.origin = (vec2_t){ 0, 0 };
    T_ASSERT(CL_GameplayInputReady());
    T_ASSERT(!CL_GamepadModal());
    T_ASSERT(!SCR_GamepadRadialActive());
    T_ASSERT(CL_GamepadPointTargetActive());

    SCR_GamepadRadialOpen();
    CL_GamepadFaceA(false, 120);
    T_EQ(gamepad.last_a_released, 0);
    T_FEQ(mouse.origin.x, 512, 0.001f);
    T_FEQ(mouse.origin.y, 384, 0.001f);
    CL_GamepadFaceA(true, 130);
    /* The shared pointer can change while controller input and UI cursor
     * events are processed. The click must stay at the aimed position. */
    mouse.origin = (vec2_t){ 0, 0 };
    CL_GamepadFaceA(false, 140);

    while (SDL_PollEvent(&event)) {
        if (event.type != SDL_MOUSEBUTTONDOWN && event.type != SDL_MOUSEBUTTONUP) continue;
        if (event.button.button != SDL_BUTTON_LEFT || event.button.x != 512 || event.button.y != 384) continue;
        if (event.type == SDL_MOUSEBUTTONDOWN) down_seen = true;
        else up_seen = true;
    }
    T_ASSERT(down_seen);
    T_ASSERT(up_seen);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    gamepad = old_gamepad;
    gamepad_a_pointer_down = old_pointer_down;
    gamepad_a_release_pending = old_release_pending;
    gamepad_a_cancel_release = old_cancel_release;
    if (old_radial_active) SCR_GamepadRadialOpen();
    input = old_input;
    mouse = old_mouse;
    re = old_re;
    cl.viewDef = old_view;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = old_cursor_flags;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
}

TEST(client_input, gamepad_radial_target_recenters_after_server_cursor_update) {
    __typeof__(gamepad) old_gamepad = gamepad;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    viewDef_t old_view = cl.viewDef;
    uint32_t old_cursor_flags = cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS];
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;

    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    cls.state = ca_active;
    cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = 0;
    cl.viewDef.viewport = (rect_t){ .w = 1.0f, .h = 1.0f };
    re.GetWindowSize = CL_TestWindowSize;
    re.TraceEntity = CL_TestNoEntityAtCursor;
    mouse.origin = (vec2_t){ 10, 20 };
    gamepad = (__typeof__(gamepad)){
        .radial_target_center_pending = true,
        .radial_target_center_started = 100,
    };

    CL_GamepadFinishRadialTargetCenter(150);
    T_ASSERT(gamepad.radial_target_center_pending);
    T_FEQ(mouse.origin.x, 10, 0.001f);
    T_FEQ(mouse.origin.y, 20, 0.001f);

    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT;
    CL_GamepadFinishRadialTargetCenter(160);
    T_ASSERT(!gamepad.radial_target_center_pending);
    T_FEQ(mouse.origin.x, 512, 0.001f);
    T_FEQ(mouse.origin.y, 384, 0.001f);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    gamepad = old_gamepad;
    input = old_input;
    mouse = old_mouse;
    re = old_re;
    cl.viewDef = old_view;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = old_cursor_flags;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
}

TEST(client_input, gamepad_paint_circle_hides_when_start_a_releases) {
    __typeof__(gamepad) old_gamepad = gamepad;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    viewDef_t old_view = cl.viewDef;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_pointer_down = gamepad_a_pointer_down;
    bool old_release_pending = gamepad_a_release_pending;
    bool old_cancel_release = gamepad_a_cancel_release;
    bool old_radial_active = SCR_GamepadRadialActive();
    uint32_t const now = SDL_GetTicks();

    SCR_GamepadRadialCancel();
    gamepad = (__typeof__(gamepad)){ .a = true, .a_pressed = now - 250 };
    gamepad_a_pointer_down = gamepad_a_release_pending = gamepad_a_cancel_release = false;
    cls.state = ca_active; cls.key_dest = key_game;
    input.focus = true;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.GetWindowSize = CL_TestWindowSize;
    re.EntitiesInRect = CL_TestNoEntitiesInRect;
    mouse.origin = (vec2_t){ 300, 200 };

    CL_GamepadPaintFrame();
    T_ASSERT(gamepad.paint);
    T_ASSERT(SCR_TestGamepadSelectionCircleVisible());
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, now);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_A, false, now + 10);
    T_ASSERT(!SCR_TestGamepadSelectionCircleVisible());

    gamepad = old_gamepad;
    input = old_input;
    mouse = old_mouse;
    re = old_re;
    cl.viewDef = old_view;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
    gamepad_a_pointer_down = old_pointer_down;
    gamepad_a_release_pending = old_release_pending;
    gamepad_a_cancel_release = old_cancel_release;
    if (old_radial_active) SCR_GamepadRadialOpen();
}

TEST(client_input, gamepad_lb_x_runs_attack_without_right_click_in_either_press_order) {
    uint8_t message_data[128];
    sizeBuf_t old_message = cls.netchan.message;
    __typeof__(gamepad) old_gamepad = gamepad;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    viewDef_t old_view = cl.viewDef;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_pointer_down = gamepad_a_pointer_down;
    bool old_release_pending = gamepad_a_release_pending;
    bool old_cancel_release = gamepad_a_cancel_release;
    bool old_radial_active = SCR_GamepadRadialActive();
    char command[64];
    SDL_Event event;
    bool right_click = false;

    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SCR_GamepadRadialCancel();
    gamepad = (__typeof__(gamepad)){0};
    gamepad_a_pointer_down = gamepad_a_release_pending = gamepad_a_cancel_release = false;
    cls.state = ca_active; cls.key_dest = key_game;
    input.focus = true;
    re.GetWindowSize = CL_TestWindowSize;
    re.TraceEntity = CL_TestNoEntityAtCursor;
    re.TraceLocation = CL_TestSmartLocation;
    cl.viewDef.viewport = (rect_t){0};
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    SZ_Init(&cls.netchan.message, message_data, sizeof(message_data));

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, true, 100);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, true, 110);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, false, 120);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, false, 130);
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "attackpoint 123 456");
    while (SDL_PollEvent(&event))
        if ((event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) &&
            event.button.button == SDL_BUTTON_RIGHT) right_click = true;
    T_ASSERT(!right_click);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SZ_Init(&cls.netchan.message, message_data, sizeof(message_data));
    gamepad = (__typeof__(gamepad)){0};
    right_click = false;
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, true, 200);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, true, 210);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, false, 220);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, false, 230);
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "attackpoint 123 456");
    while (SDL_PollEvent(&event))
        if ((event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) &&
            event.button.button == SDL_BUTTON_RIGHT) right_click = true;
    T_ASSERT(!right_click);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SZ_Init(&cls.netchan.message, message_data, sizeof(message_data));
    gamepad = (__typeof__(gamepad)){0};
    right_click = false;
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, true, 300);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, false, 310);
    while (SDL_PollEvent(&event))
        if ((event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) &&
            event.button.button == SDL_BUTTON_RIGHT) right_click = true;
    T_ASSERT(right_click);
    T_EQ(cls.netchan.message.cursize, 0);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    gamepad = old_gamepad;
    input = old_input;
    mouse = old_mouse;
    re = old_re;
    cl.viewDef = old_view;
    cls.netchan.message = old_message;
    gamepad_a_pointer_down = old_pointer_down;
    gamepad_a_release_pending = old_release_pending;
    gamepad_a_cancel_release = old_cancel_release;
    if (old_radial_active) SCR_GamepadRadialOpen();
    cls.state = old_state; cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
}

TEST(client_input, gamepad_lb_x_targets_entity_under_cursor) {
    uint8_t message_data[128];
    sizeBuf_t old_message = cls.netchan.message;
    __typeof__(gamepad) old_gamepad = gamepad;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    viewDef_t old_view = cl.viewDef;
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    char command[64];

    gamepad = (__typeof__(gamepad)){0};
    cls.state = ca_active; cls.key_dest = key_game;
    input.focus = true;
    re.GetWindowSize = CL_TestWindowSize;
    re.TraceEntity = CL_TestSelectEntity;
    re.TraceLocation = CL_TestSmartLocation;
    cl.viewDef.viewport = (rect_t){0};
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    SZ_Init(&cls.netchan.message, message_data, sizeof(message_data));

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_LEFTSHOULDER, true, 100);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, true, 110);
    MSG_ReadByte(&cls.netchan.message);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "attacktarget 7");

    gamepad = old_gamepad;
    input = old_input;
    mouse = old_mouse;
    re = old_re;
    cl.viewDef = old_view;
    cls.netchan.message = old_message;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
}

TEST(client_input, gamepad_start_tap_opens_menu_and_start_rb_uses_chord) {
    __typeof__(gamepad) old_gamepad = gamepad;
    char old_tap_action[CMDARG_LEN], old_rb_action[CMDARG_LEN];
    cstring_t tap_action = Cvar_String("cl_gamepad_start_tap_action", "");
    cstring_t rb_action = Cvar_String("cl_gamepad_start_right_shoulder_action", "");

    strlcpy(old_tap_action, tap_action ? tap_action : "", sizeof(old_tap_action));
    strlcpy(old_rb_action, rb_action ? rb_action : "", sizeof(old_rb_action));
    Cvar_Set("cl_gamepad_start_tap_action", "set cl_gamepad_start_test 1");
    Cvar_Set("cl_gamepad_start_right_shoulder_action", "set cl_gamepad_start_test 2");
    Cvar_Set("cl_gamepad_start_test", "0");
    gamepad = (__typeof__(gamepad)){ .status_panel_mode = true };

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 100);
    T_STREQ(Cvar_String("cl_gamepad_start_test", NULL), "0");
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 110);
    T_STREQ(Cvar_String("cl_gamepad_start_test", NULL), "1");

    Cvar_Set("cl_gamepad_start_test", "0");
    gamepad = (__typeof__(gamepad)){ .status_panel_mode = true };
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 200);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true, 210);
    T_STREQ(Cvar_String("cl_gamepad_start_test", NULL), "2");
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, false, 220);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 230);
    T_STREQ(Cvar_String("cl_gamepad_start_test", NULL), "2");

    Cvar_Set("cl_gamepad_start_tap_action", old_tap_action);
    Cvar_Set("cl_gamepad_start_right_shoulder_action", old_rb_action);
    Cvar_Set("cl_gamepad_start_test", "0");
    gamepad = old_gamepad;
}

TEST(client_input, gamepad_start_x_toggles_console_and_start_a_is_consumed) {
    __typeof__(gamepad) old_gamepad = gamepad;
    refExport_t old_re = re;
    rect_t old_viewport = cl.viewDef.viewport;
    keydest_t const old_dest = cls.key_dest;
    bool const old_pointer_down = gamepad_a_pointer_down;
    bool const old_release_pending = gamepad_a_release_pending;
    bool const old_cancel_release = gamepad_a_cancel_release;
    cstring_t old_hold = Cvar_String("cl_gamepad_start_a_hold_ms", "550");
    char saved_hold[16];
    strlcpy(saved_hold, old_hold ? old_hold : "550", sizeof(saved_hold));

    re.GetWindowSize = CL_TestWindowSize;
    cl.viewDef.viewport = (rect_t){0};
    gamepad = (__typeof__(gamepad)){ .status_panel_mode = true };
    gamepad_a_pointer_down = gamepad_a_release_pending = gamepad_a_cancel_release = false;
    Cvar_Set("cl_gamepad_start_a_hold_ms", "550");
    cls.key_dest = key_game;
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 100);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, true, 110);
    T_EQ(cls.key_dest, key_console);
    T_ASSERT(gamepad.start_x_chord && gamepad.start_used);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, false, 120);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 130);
    T_EQ(cls.key_dest, key_console);

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 200);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_A, true, 210);
    T_ASSERT(gamepad.start_a_chord && !gamepad_a_pointer_down);
    T_ASSERT(!gamepad.start_a_submitted);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_A, false, 220);
    T_ASSERT(!gamepad.start_a_chord && !gamepad_a_pointer_down);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 230);

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_A, true, 250);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 260);
    T_ASSERT(gamepad.start_a_chord && !gamepad_a_pointer_down);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 280);
    T_ASSERT(!gamepad.start_a_chord && gamepad.start_a_submitted);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_A, false, 290);

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 300);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_A, true, 310);
    CL_GamepadStartAFrame(860);
    T_ASSERT(gamepad.start_a_submitted);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_A, false, 870);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 880);

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 900);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, true, 910);
    T_EQ(cls.key_dest, key_game);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, false, 920);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 930);

    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, true, 1000);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, true, 1010);
    T_EQ(cls.key_dest, key_console);
    T_ASSERT(gamepad.start_x_chord && gamepad.start_used);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_X, false, 1020);
    CL_GamepadRole(SDL_CONTROLLER_BUTTON_START, false, 1030);

    re = old_re;
    cl.viewDef.viewport = old_viewport;
    gamepad = old_gamepad;
    gamepad_a_pointer_down = old_pointer_down;
    gamepad_a_release_pending = old_release_pending;
    gamepad_a_cancel_release = old_cancel_release;
    Cvar_Set("cl_gamepad_start_a_hold_ms", saved_hold);
    cls.key_dest = old_dest;
}

TEST(client_input, gamepad_reset_cancels_pending_modal_a_release) {
    __typeof__(gamepad) old_gamepad = gamepad;
    bool old_pointer_down = gamepad_a_pointer_down;
    bool old_release_pending = gamepad_a_release_pending;
    bool old_cancel_release = gamepad_a_cancel_release;
    mouseEvent_t old_mouse = mouse;
    SDL_Event event;

    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    gamepad = (__typeof__(gamepad)){0};

    /* The A-up can already be queued when device removal is handled. */
    gamepad_a_pointer_down = true;
    gamepad_a_release_pending = true;
    gamepad_a_cancel_release = false;
    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONUP, .button = SDL_BUTTON_LEFT,
        .clicks = CL_GAMEPAD_MOUSE_CLICKS, .x = 400, .y = 300 } };
    T_EQ(SDL_PushEvent(&event), 1);
    CL_GamepadReset();
    T_ASSERT(gamepad_a_cancel_release);
    T_EQ(SDL_PollEvent(&event), 1);
    CL_GamepadHandleARelease(&event);
    T_EQ(event.type, SDL_MOUSEBUTTONUP);
    T_EQ(event.button.x, -1);
    T_EQ(event.button.y, -1);
    T_ASSERT(!gamepad_a_pointer_down);
    T_ASSERT(!gamepad_a_release_pending);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    gamepad = old_gamepad;
    gamepad_a_pointer_down = old_pointer_down;
    gamepad_a_release_pending = old_release_pending;
    gamepad_a_cancel_release = old_cancel_release;
    mouse = old_mouse;
}

TEST(client_input, gamepad_cancelled_modal_release_does_not_block_point_target_a) {
    __typeof__(gamepad) old_gamepad = gamepad;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    uint32_t old_cursor_flags = cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS];
    int old_state = cls.state, old_dest = cls.key_dest, old_ui = cl.playerstate.client_ui_state;
    bool old_pointer_down = gamepad_a_pointer_down;
    bool old_release_pending = gamepad_a_release_pending;
    bool old_cancel_release = gamepad_a_cancel_release;
    SDL_Event event;
    bool down_seen = false, up_seen = false;

    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SCR_GamepadRadialCancel();
    gamepad = (__typeof__(gamepad)){0};
    gamepad_a_pointer_down = true;
    gamepad_a_release_pending = true;
    gamepad_a_cancel_release = true;
    cls.state = ca_active;
    cls.key_dest = key_game;
    input.focus = true;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT;
    re.GetWindowSize = CL_TestWindowSize;
    mouse.origin = (vec2_t){ 320, 240 };
    T_ASSERT(!CL_GamepadModal());
    T_ASSERT(CL_GamepadPointTargetActive());

    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONUP, .button = SDL_BUTTON_LEFT,
        .clicks = CL_GAMEPAD_MOUSE_CLICKS, .x = 400, .y = 300 } };
    T_EQ(SDL_PushEvent(&event), 1);

    CL_GamepadFaceA(true, 100);
    CL_GamepadFaceA(false, 110);
    while (SDL_PollEvent(&event)) {
        CL_GamepadHandleARelease(&event);
        if (event.type != SDL_MOUSEBUTTONDOWN && event.type != SDL_MOUSEBUTTONUP) continue;
        if (event.button.clicks != CL_GAMEPAD_MOUSE_CLICKS || event.button.button != SDL_BUTTON_LEFT) continue;
        if (event.type == SDL_MOUSEBUTTONDOWN && event.button.x == 320 && event.button.y == 240) down_seen = true;
        if (event.type == SDL_MOUSEBUTTONUP && event.button.x == 320 && event.button.y == 240) up_seen = true;
    }
    T_ASSERT(down_seen);
    T_ASSERT(up_seen);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    gamepad = old_gamepad;
    input = old_input;
    mouse = old_mouse;
    re = old_re;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = old_cursor_flags;
    cls.state = old_state;
    cls.key_dest = old_dest;
    cl.playerstate.client_ui_state = old_ui;
    gamepad_a_pointer_down = old_pointer_down;
    gamepad_a_release_pending = old_release_pending;
    gamepad_a_cancel_release = old_cancel_release;
}

TEST(client_input, minimap_sdl_click_drag_release_over_hud) {
    CL_TestWorldBounds(true);
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    SDL_Keymod old_mod = SDL_GetModState();
    UINAME select_binding, smart_binding;
    uint8_t data[512], packet[512];
    sizeBuf_t msg;
    uiFrame_t empty = { 0 }, frame = { .number = 1, .flags.type = FT_TEXTURE,
        .size = { UI_BASE_WIDTH, UI_BASE_HEIGHT }, .tooltip = "Minimap" };
    SDL_Event event = { .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .x = 10, .y = 20 } };
    float old_edge = Cvar_Value("cl_camera_edge_scroll", 0), old_cursor = Cvar_Value("cl_context_cursor", 0);
    bool add_select_down = !Cmd_Exists("+select"), add_select_up = !Cmd_Exists("-select");
    bool add_smart_down = !Cmd_Exists("+smart"), add_smart_up = !Cmd_Exists("-smart");
    inputCmd_t cmd = { 0 };
    char command[128];

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(select_binding, Key_GetBinding(K_MOUSE1, 0), sizeof(select_binding));
    strlcpy(smart_binding, Key_GetBinding(K_MOUSE2, 0), sizeof(smart_binding));
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    if (add_select_down) Cmd_AddCommand("+select", IN_SelectDown);
    if (add_select_up) Cmd_AddCommand("-select", IN_SelectUp);
    if (add_smart_down) Cmd_AddCommand("+smart", IN_SmartDown);
    if (add_smart_up) Cmd_AddCommand("-smart", IN_SmartUp);
    Key_SetBinding(K_MOUSE1, 0, "+select"); Key_SetBinding(K_MOUSE2, 0, "+smart");
    SDL_SetModState(KMOD_NONE);
    Cvar_Set("cl_camera_edge_scroll", "0"); Cvar_Set("cl_context_cursor", "0");
    memset(&cl, 0, sizeof(cl)); input = (__typeof__(input)){ .focus = true };
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.TraceMinimap = CL_TestMinimap; re.GetWindowSize = CL_TestWindowSize;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    SZ_Init(&msg, packet, sizeof(packet));
    MSG_WriteByte(&msg, LAYER_CONSOLE);
    MSG_WriteDeltaUIFrame(&msg, &empty, &frame, true); MSG_WriteByte(&msg, 0);
    MSG_WriteLong(&msg, 0); MSG_WriteShort(&msg, 0);
    CL_ParseLayout(&msg);
    T_ASSERT(SCR_LayoutHitTest(10, 20));
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_input);
    T_ASSERT(MSG_ReadInput(&cls.netchan.message, &cmd)); T_EQ(cmd.action, BZ_INPUT_FOCUS);
    vec2_t expected = CL_ClampCameraPosition((vec2_t){ 300, 400 });
    T_FEQ(cmd.focus.x, expected.x, 0.001f); T_FEQ(cmd.focus.y, expected.y, 0.001f);
    T_ASSERT(!input.select && !cl.selection.in_progress);
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);

    event = (SDL_Event){ .motion = { .type = SDL_MOUSEMOTION, .x = 30, .y = 40 } };
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_input);
    T_ASSERT(MSG_ReadInput(&cls.netchan.message, &cmd)); T_EQ(cmd.action, BZ_INPUT_FOCUS);
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONUP, .button = SDL_BUTTON_LEFT, .x = 30, .y = 40 } };
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    event = (SDL_Event){ .motion = { .type = SDL_MOUSEMOTION, .x = 50, .y = 60 } };
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_EQ(cls.netchan.message.cursize, 0);

    /* Minimap right-click bypasses the HUD blocker and uses the normal Smart
     * point-order path. Shift preserves the existing queued-order suffix. */
    FOR_LOOP(j, 2) { cl.viewDef.camerastate[j].origin.x = 111; cl.viewDef.camerastate[j].origin.y = 222; }
    FOR_LOOP(i, 2) {
        SDL_SetModState(i ? KMOD_LSHIFT : KMOD_NONE);
        SZ_Init(&cls.netchan.message, data, sizeof(data));
        event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_RIGHT, .x = 10, .y = 20 } };
        T_EQ(SDL_PushEvent(&event), 1);
        event.type = SDL_MOUSEBUTTONUP;
        T_EQ(SDL_PushEvent(&event), 1);
        CL_Input(); Cbuf_Execute();
        T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
        MSG_ReadString(&cls.netchan.message, command);
        T_STREQ(command, i ? "smartpoint 300 400 queue" : "smartpoint 300 400");
        T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
        FOR_LOOP(j, 2) {
            T_FEQ(cl.viewDef.camerastate[j].origin.x, 111, 0.001f);
            T_FEQ(cl.viewDef.camerastate[j].origin.y, 222, 0.001f);
        }
    }
    SDL_SetModState(KMOD_NONE);
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    /* Other HUD pixels must not become world selection, camera focus, or Smart orders. */
    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .x = 500, .y = 100 } };
    T_ASSERT(SCR_LayoutHitTest(500, 100));
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    event.type = SDL_MOUSEBUTTONUP;
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_EQ(cls.netchan.message.cursize, 0); T_ASSERT(!cl.selection.in_progress);
    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_RIGHT, .x = 500, .y = 100 } };
    T_EQ(SDL_PushEvent(&event), 1);
    event.type = SDL_MOUSEBUTTONUP;
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_EQ(cls.netchan.message.cursize, 0);

    /* A real modal layout must still prevent the same bound click from moving the camera or issuing an order. */
    SCR_SetLayoutLayer(LAYER_GAME_RESULT, cl.layout[LAYER_CONSOLE]);
    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .x = 10, .y = 20 } };
    T_ASSERT(SCR_LayoutModalActive());
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    event.type = SDL_MOUSEBUTTONUP;
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_EQ(cls.netchan.message.cursize, 0);
    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_RIGHT, .x = 10, .y = 20 } };
    T_EQ(SDL_PushEvent(&event), 1);
    event.type = SDL_MOUSEBUTTONUP;
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_EQ(cls.netchan.message.cursize, 0);
    MemFree(cl.layout[LAYER_CONSOLE]);
    cl = *old_cl; MemFree(old_cl); cls = old_cls; re = old_re; input = old_input; mouse = old_mouse;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    Key_SetBinding(K_MOUSE1, 0, select_binding); Key_SetBinding(K_MOUSE2, 0, smart_binding);
    SDL_SetModState(old_mod);
    if (add_select_down) Cmd_RemoveCommand("+select");
    if (add_select_up) Cmd_RemoveCommand("-select");
    if (add_smart_down) Cmd_RemoveCommand("+smart");
    if (add_smart_up) Cmd_RemoveCommand("-smart");
    Cvar_SetValue("cl_camera_edge_scroll", old_edge); Cvar_SetValue("cl_context_cursor", old_cursor);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    CL_TestWorldBounds(false);
}

static bool CL_TestTouchDirect(SDL_TouchID touch) { (void)touch; return true; }
static bool CL_TestScreenGround(viewDef_t const *view, float x, float y, vec3_t *point) {
    (void)view; *point = (vec3_t){ x, 768 - y, 0 }; return true;
}
static uint32_t CL_TestCountFocus(sizeBuf_t *msg, inputCmd_t *last) {
    uint32_t n = 0;
    inputCmd_t cmd;
    while (msg->readcount < msg->cursize) {
        int type = MSG_ReadByte(msg);
        if (type != clc_input) return UINT32_MAX;
        T_ASSERT(MSG_ReadInput(msg, &cmd));
        if (cmd.action == BZ_INPUT_FOCUS) { n++; *last = cmd; }
    }
    return n;
}

/* Cursor feedback follows mouse intent even when keyboard/drag/modal input changes. */
TEST(client_input, edge_scroll_cursor_lifecycle) {
    struct client_state *saved = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    float old_edge = Cvar_Value("cl_camera_edge_scroll", 0), old_margin = Cvar_Value("cl_camera_edge_margin", 6);
    float old_far_margin = Cvar_Value("cl_camera_far_edge_margin", 2);
    __typeof__(camera_drag) old_drag = camera_drag;
    bool old_west = cam_west;
    memcpy(saved, &cl, sizeof(cl));
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    cls.state = ca_active; cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.GetWindowSize = CL_TestWindowSize;
    Cvar_Set("cl_camera_edge_scroll", "1"); Cvar_Set("cl_camera_edge_margin", "0");
    camera_drag.active = false;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    /* Corners select one diagonal; keys do not affect cursor direction. */
    FOR_LOOP(y, 3) FOR_LOOP(x, 3) {
        mouse.origin = (vec2_t){x * 511.5f, y * 383.5f};
        vec2_t dir = CL_MouseScroll();
        T_FEQ(dir.x, (int)x - 1, 0.001f);
        T_FEQ(dir.y, 1 - (int)y, 0.001f);
    }
    mouse.origin = (vec2_t){1020, 384};
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    mouse.origin.x = 1021;
    T_FEQ(CL_MouseScroll().x, 1, 0.001f);
    T_ASSERT(!CL_MouseCaptured());
    camera_drag.active = true;
    T_ASSERT(CL_MouseCaptured());
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    camera_drag.active = false; input.look = true;
    T_ASSERT(CL_MouseCaptured());
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    input.look = false;
    cam_west = true; mouse.origin = (vec2_t){512, 384};
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    mouse.origin = (vec2_t){0, 384};
    input.touch_pointer = true;
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    input.touch_pointer = false; input.focus = false;
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    input.focus = true; cls.key_dest = key_console;
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_CINEMATIC;
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    Cvar_Set("cl_camera_edge_scroll", "0");
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    Cvar_Set("cl_camera_edge_scroll", "1");
    mouse.origin.x = -1;
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    mouse.origin.x = 1024;
    T_FEQ(CL_MouseScroll().x, 0, 0.001f);
    cl = *saved; MemFree(saved); cls = old_cls; re = old_re; input = old_input; mouse = old_mouse;
    cam_west = old_west; camera_drag = old_drag;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    Cvar_SetValue("cl_camera_edge_scroll", old_edge); Cvar_SetValue("cl_camera_edge_margin", old_margin);
    Cvar_SetValue("cl_camera_far_edge_margin", old_far_margin);
}

/* Direct touches own their single-finger click without SDL's mouse synthesis.
 * Two fingers cancel that selection and pan, while real mouse motion works again
 * immediately after release. */
TEST(client_input, two_finger_touch_pans_camera) {
    CL_TestWorldBounds(true);
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    mouseEvent_t old_mouse = mouse;
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    UINAME select_binding;
    float old_edge = Cvar_Value("cl_camera_edge_scroll", 0), old_speed = Cvar_Value("cl_camera_scroll_speed", 0);
    bool add_select_down = !Cmd_Exists("+select"), add_select_up = !Cmd_Exists("-select");
    uint8_t data[512];
    inputCmd_t focus = { 0 };
    SDL_Event event;

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(select_binding, Key_GetBinding(K_MOUSE1, 0), sizeof(select_binding));
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    if (add_select_down) Cmd_AddCommand("+select", IN_SelectDown);
    if (add_select_up) Cmd_AddCommand("-select", IN_SelectUp);
    Key_SetBinding(K_MOUSE1, 0, "+select");
    Cvar_Set("cl_camera_edge_scroll", "0");
    memset(&cl, 0, sizeof(cl)); input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan)); touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.TraceMinimap = CL_TestNoMinimap; re.GetWindowSize = CL_TestWindowSize;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    re.TraceLocation = CL_TestScreenGround; re.TraceEntity = CL_TestSelectEntity;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    FOR_LOOP(j, 2) { cl.viewDef.camerastate[j].origin.x = 500; cl.viewDef.camerastate[j].origin.y = 400; }
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    /* First finger is routed into the normal UI/binding path even when SDL
     * produces no synthetic mouse events. */
    event = (SDL_Event){ .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 1, .x = 0.4f, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&event), 1);
    CL_Input(); Cbuf_Execute();
    T_ASSERT(input.select && !camera_drag.active && touch_pan.pointer_down);
    T_FEQ(mouse.origin.x, 409, 1.0f); T_FEQ(mouse.origin.y, 384, 1.0f);
    /* A backend-emitted touch mouse event must not double-press. */
    event = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN, .which = SDL_TOUCH_MOUSEID,
        .button = SDL_BUTTON_LEFT, .x = 900, .y = 700 } };
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_ASSERT(input.select && touch_pan.pointer_down);
    T_FEQ(mouse.origin.x, 409, 1.0f);

    /* Second finger cancels selection; a short stationary gesture is still a tap. */
    event = (SDL_Event){ .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 2, .x = 0.6f, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    T_ASSERT(!input.select && !cl.selection.in_progress && touch_pan.gesture &&
             !camera_drag.active && !touch_pan.pointer_down);

    /* Both fingers report motion in one input pass (one event each per frame)
     * and drag the midpoint 102.4px right: the pan must apply once, since the
     * trace still uses the last rendered view matrix. The first finger's
     * synthetic motion must not pan on its own. */
    event = (SDL_Event){ .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 1, .x = 0.5f, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&event), 1);
    event = (SDL_Event){ .motion = { .type = SDL_MOUSEMOTION, .which = SDL_TOUCH_MOUSEID, .x = 900, .y = 700 } };
    T_EQ(SDL_PushEvent(&event), 1);
    event = (SDL_Event){ .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 2, .x = 0.7f, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&event), 1);
    CL_Input(); Cbuf_Execute();
    T_ASSERT(camera_drag.active && !touch_pan.tap_candidate);
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), 1);
    vec2_t expected = CL_ClampCameraPosition((vec2_t){ 500 + 512 - 614.4f, 400 });
    T_FEQ(focus.focus.x, expected.x, 0.01f); T_FEQ(focus.focus.y, expected.y, 0.01f);

    /* Lifting ends the pan without turning the first touch into a click. */
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    event = (SDL_Event){ .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 1, .x = 0.5f, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&event), 1);
    event = (SDL_Event){ .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 2, .x = 0.6f, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&event), 1);
    CL_Input(); Cbuf_Execute();
    T_EQ(cls.netchan.message.cursize, 0);
    T_ASSERT(!camera_drag.active && !touch_pan.count && !touch_pan.gesture);

    /* Edge scroll: a touch cursor at the edge stays put, a real mouse scrolls. */
    Cvar_Set("cl_camera_edge_scroll", "1"); Cvar_Set("cl_camera_scroll_speed", "1000");
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    event = (SDL_Event){ .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 3, .x = 0, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&event), 1);
    CL_Input(); SDL_Delay(5); CL_Input(); Cbuf_Execute();
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), 0);
    event.type = SDL_FINGERUP;
    T_EQ(SDL_PushEvent(&event), 1); CL_Input(); Cbuf_Execute();
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    event = (SDL_Event){ .motion = { .type = SDL_MOUSEMOTION, .x = 0, .y = 384 } };
    T_EQ(SDL_PushEvent(&event), 1);
    CL_Input(); SDL_Delay(5); CL_Input(); Cbuf_Execute();
    T_ASSERT(CL_TestCountFocus(&cls.netchan.message, &focus) > 0);

    cl = *old_cl; MemFree(old_cl); cls = old_cls; re = old_re; input = old_input; mouse = old_mouse;
    touch_is_direct = old_direct; memset(&touch_pan, 0, sizeof(touch_pan)); pan_motion.pending = false;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    Key_SetBinding(K_MOUSE1, 0, select_binding);
    if (add_select_down) Cmd_RemoveCommand("+select");
    if (add_select_up) Cmd_RemoveCommand("-select");
    Cvar_SetValue("cl_camera_edge_scroll", old_edge); Cvar_SetValue("cl_camera_scroll_speed", old_speed);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    CL_TestWorldBounds(false);
}

/* These tests inject only SDL_FINGER* events. The game must not depend on
 * SDL creating synthetic mouse clicks on any native or browser backend. */
static uint32_t cl_test_finger_timestamp;
static int SDLCALL CL_TestFingerTimestampFilter(void *userdata, SDL_Event *event) {
    (void)userdata;
    if (event->type == SDL_FINGERDOWN || event->type == SDL_FINGERMOTION ||
        event->type == SDL_FINGERUP)
        event->tfinger.timestamp = cl_test_finger_timestamp;
    return 1;
}

static void CL_TestPushFinger(uint32_t type, SDL_FingerID id, float x, float y, uint32_t ms) {
    SDL_Event event = { .tfinger = { .type = type, .timestamp = ms,
                                    .touchId = 1, .fingerId = id, .x = x, .y = y } };
    cl_test_finger_timestamp = ms;
    T_EQ(SDL_PushEvent(&event), 1);
}

static SDL_Event const *touch_order_events;
static int CL_TestTouchOrderPoll(SDL_Event *event) {
    if (!touch_order_events->type) return 0;
    *event = *touch_order_events++;
    return 1;
}

static bool CL_TestTouchOrderPick(viewDef_t const *view, float x, float y, uint32_t *number) {
    (void)view; (void)y;
    *number = 7;
    return x > 500;
}

static void CL_TestTouchOrderRead(SDL_Event const *events, char *command) {
    touch_order_events = events;
    CL_InputEvents(CL_TestTouchOrderPoll);
    touch_order_events = NULL;
    command[0] = 0;
    if (cls.netchan.message.cursize) {
        T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
        MSG_ReadString(&cls.netchan.message, command);
        T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
    }
    cls.netchan.message.cursize = cls.netchan.message.readcount = 0;
}

/* Feed the regular SDL polling boundary. The synthetic mouse pair is a backend
 * duplicate, not a second input. Each completed tap must emit at most one command. */
static void CL_TestTouchOrderTap(float x, bool physical, char *command) {
    SDL_Event events[] = {
        { .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 1, .x = x, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 1, .x = x, .y = .5f } },
        { .button = { .type = SDL_MOUSEBUTTONDOWN, .which = SDL_TOUCH_MOUSEID,
                      .button = SDL_BUTTON_LEFT, .x = 256, .y = 384 } },
        { .button = { .type = SDL_MOUSEBUTTONUP, .which = SDL_TOUCH_MOUSEID,
                      .button = SDL_BUTTON_LEFT, .x = 256, .y = 384 } },
        { 0 }
    };
    if (physical) events[2].button.which = events[3].button.which = 0;
    CL_TestTouchOrderRead(events + (physical ? 2 : 0), command);
}

/* Exercise the direct SDL path at the same 1024x768 size as the tap fixture.
 * A six-by-five drift remains inside both the touch and click radii. */
static void CL_TestTouchOrderMotion(int start, int dx, int dy, bool detour, bool motion,
                                    char *command) {
    SDL_Event events[5] = { 0 };
    uint32_t n = 0;
    SDL_TouchFingerEvent finger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 1,
        .x = start / 1024.0f, .y = .5f };
    events[n++].tfinger = finger;
    finger.type = SDL_FINGERMOTION;
    if (detour) {
        finger.x += .125f;
        events[n++].tfinger = finger;
    }
    finger.x = (start + dx) / 1024.0f;
    finger.y = (384 + dy) / 768.0f;
    if (motion) events[n++].tfinger = finger;
    finger.type = SDL_FINGERUP;
    events[n++].tfinger = finger;
    CL_TestTouchOrderRead(events, command);
}

static void CL_TestTouchOrderTravelAndRetarget(void) {
    int const old_same = Cvar_Integer("cl_same_type_select", 0);
    int const old_cursor = Cvar_Integer("cl_context_cursor", 0);
    rect_t const old_rect = same_type_rect;
    char cmd[128];
    Cvar_Set("cl_same_type_select", "1");
    Cvar_Set("cl_context_cursor", "0");
    re.EntitiesInRect = CL_TestEntitiesInRect;
    cl.selection.entity_nums[0] = 42;
    cl.selection.num_selected = 1;

    CL_TestTouchOrderMotion(256, 6, 5, false, true, cmd);
    T_STREQ(cmd, "point 256 384 touch");
    CL_TestTouchOrderMotion(768, 6, 5, false, true, cmd);
    T_STREQ(cmd, "select 7 touch 768 384");
    re.TraceLocation = CL_TestNoLocation;
    CL_TestTouchOrderTap(.75f, false, cmd);
    T_STREQ(cmd, "select 7 touch"); /* no fabricated ground */
    re.TraceLocation = CL_TestScreenGround;
    CL_TestTouchOrderMotion(256, 0, 0, true, true, cmd);
    T_STREQ(cmd, ""); /* out and back is not a tap */

    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_INTERACTION] = 1;
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT;
    CL_TestTouchOrderMotion(768, 6, 5, false, true, cmd);
    T_STREQ(cmd, "point 768 384"); /* explicit point still wins over a hit */
    CL_TestTouchOrderMotion(768, 0, 0, true, true, cmd);
    T_STREQ(cmd, "");
    CL_TestTouchOrderMotion(768, 64, 0, false, false, cmd);
    T_STREQ(cmd, ""); /* release may be the only motion sample */
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = 0;
    CL_TestTouchOrderMotion(768, 84, 48, false, true, cmd);
    T_STREQ(cmd, ""); /* the first rectangle member is not a spell target */
    CL_TestTouchOrderTap(.75f, false, cmd);
    T_STREQ(cmd, "select 7");
    CL_TestTouchOrderTap(.75f, false, cmd);
    T_STREQ(cmd, "select 7"); /* rapid retry is not desktop same-type select */
    T_EQ(cl.selection.entity_nums[0], 42);
    T_EQ(cl.selection.num_selected, 1);
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_INTERACTION] = 0;
    CL_TestTouchOrderMotion(256, 84, 48, false, true, cmd);
    T_STREQ(cmd, "select 7 8 9"); /* preserve a deliberate ordinary marquee */

    re.EntitiesInRect = CL_TestNoEntitiesInRect;
    same_type_rect = old_rect;
    Cvar_SetValue("cl_same_type_select", old_same);
    Cvar_SetValue("cl_context_cursor", old_cursor);
}

/* Drive real DOWN / UP on separate input polls. The renderer fixture has a
 * narrow screen-space hit, so leaving the original pixel exposes only ground. */
static bool CL_TestTouchMovingTrace(viewDef_t const *view, float x, float y, uint32_t *number) {
    FOR_LOOP(i, view->num_entities) {
        renderEntity_t const *e = &view->entities[i];
        if (e->model && !(e->flags & (RF_HIDDEN | RF_NOT_SELECTABLE)) &&
            e->origin.x == x && e->origin.y == y) {
            *number = e->number;
            return true;
        }
    }
    return false;
}

static void CL_TestTouchMovingTarget(void) {
    enum { MOVE, COVER, GONE, REUSED, HIDDEN, DEAD, OWNER, ALLY, POINT, SPELL, HOLD, CASES };
    cstring_t const expected[CASES] = {
        "select 7 touch 768 384", "select 8 touch 768 384", "", "", "", "", "", "",
        "point 768 384", "point 768 384", "point 768 384 touch"
    };
    SDL_Event events[2] = { 0 };
    char command[128];
    centity_t const old_unit = cl.ents[7];
    re.TraceEntity = CL_TestTouchMovingTrace;
    FOR_LOOP(i, CASES) {
        renderEntity_t actors[2] = {
            { .number = 7, .model = (model_t const *)&cl, .generation = 12, .owner = 3,
              .flags = RF_HOSTILE | RF_UNIT, .origin = { 768, 384, 0 } },
            { .number = 8, .model = (model_t const *)&cl, .generation = 1, .owner = 2,
              .flags = RF_UNIT, .origin = { 768, 384, 0 } }
        };
        cl.viewDef.entities = actors;
        cl.viewDef.num_entities = 1;
        cl.ents[7] = (centity_t){ .presentation_generation = 12, .current = {
            .number = 7, .model = 1, .class_id = 11, .player = 3,
            .flags = EF_UNIT | EF_HOSTILE | EF_HOVER_HEALTH, .stats[ENT_HEALTH] = 128 } };
        cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = 0;
        cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_INTERACTION] = i == SPELL;
        events[0].tfinger = (SDL_TouchFingerEvent){ .touchId = 1, .fingerId = 1, .type = SDL_FINGERDOWN,
            .x = .75f, .y = .5f, .timestamp = 1000 };
        CL_TestTouchOrderRead(events, command);
        T_STREQ(command, "");
        actors[0].origin.x += 24;
        switch (i) {
        case COVER: cl.viewDef.num_entities = 2; break;
        case GONE: cl.viewDef.num_entities = 0; break;
        case REUSED: actors[0].generation = ++cl.ents[7].presentation_generation; break;
        case HIDDEN: actors[0].flags |= RF_HIDDEN; break;
        case DEAD: cl.ents[7].current.stats[ENT_HEALTH] = 0; break;
        case OWNER: actors[0].owner = ++cl.ents[7].current.player; break;
        case ALLY: cl.ents[7].current.flags &= ~EF_HOSTILE; break;
        case POINT: cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT; break;
        }
        events[0].tfinger.type = SDL_FINGERUP;
        events[0].tfinger.timestamp = i == HOLD ? 1600 : 1080;
        CL_TestTouchOrderRead(events, command);
        if (strcmp(command, expected[i])) fprintf(stderr, "moving touch case %u got '%s'\n", (unsigned)i, command);
        T_STREQ(command, expected[i]);
    }
    cl.viewDef.entities = NULL;
    cl.viewDef.num_entities = 0;
    cl.ents[7] = old_unit;
    re.TraceEntity = CL_TestTouchOrderPick;
}

/* Ordered, pixel-sized model hits. Only the selected actor may be omitted
 * from a second trace: a closer tree, ally or other prop must still win. */
TEST(client_input, touch_overlap_only_behind_local_selection) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    __typeof__(touch_pan) old_touch = touch_pan;
    mouseEvent_t old_mouse = mouse;
    SDL_Keymod old_mod = SDL_GetModState();
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    int const old_orders = Cvar_Integer("cl_touch_orders", 0);
    int const old_limit = Cvar_Integer("cl_selection_limit", 64);
    bool const add_down = !Cmd_Exists("+select"), add_up = !Cmd_Exists("-select");
    uint8_t data[512];
    UINAME binding;
    enum { HIT, TREE, FRIEND, BUILDING, INVULNERABLE, DEAD, HIDDEN, TRANSPARENT, REUSED,
           OFF_RAY, OTHER_OWNER, UNSELECTED, NO_RING, MULTIPLE, STALE_CACHE, REMOTE, NO_XY, SPELL, POINT, CASES };

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(binding, Key_GetBinding(K_MOUSE1, 0), sizeof(binding));
    if (add_down) Cmd_AddCommand("+select", IN_SelectDown);
    if (add_up) Cmd_AddCommand("-select", IN_SelectUp);
    Key_SetBinding(K_MOUSE1, 0, "+select");
    SDL_SetModState(KMOD_NONE);
    Cvar_Set("cl_selection_limit", "24");
    Cvar_Set("cl_touch_orders", "1");
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan)); touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    cl.viewDef.player = cl.playerstate.number = 1;
    cl.viewDef.viewport = (rect_t){ .w = 1, .h = 1 };
    re.GetWindowSize = CL_TestWindowSize;
    re.TraceMinimap = CL_TestNoMinimap;
    re.TraceEntity = CL_TestTouchMovingTrace;
    re.EntitiesInRect = CL_TestNoEntitiesInRect;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    FOR_LOOP(i, CASES) {
        char cmd[128];
        cstring_t expected = "select 7 touch 768 384";
        renderEntity_t actors[3];
        FOR_LOOP(k, 3) {
            actors[k] = (renderEntity_t){ .number = 7 + k, .model = (model_t const *)&cl,
                .origin = { 768, 384, 0 }, .generation = 12, .owner = k ? 3 : 1, .health = 128,
                .flags = RF_UNIT | (k ? RF_HOSTILE : RF_SELECTED) };
            cl.ents[7+k] = (centity_t){ .presentation_generation = 12, .current = {
                .number = 7 + k, .model = 1, .class_id = 31 + k, .player = k ? 3 : 1,
                .renderfx = k ? 0 : RF_SELECTED, .stats[ENT_HEALTH] = 128,
                .flags = EF_UNIT | EF_HOVER_HEALTH | (k ? EF_HOSTILE : 0) } };
        }
        cl.viewDef.entities = actors;
        cl.viewDef.num_entities = i == HIDDEN || i == OFF_RAY ? 2 : 3;
        cl.selection.num_selected = i == STALE_CACHE ? 0 : 1;
        cl.selection.entity_nums[0] = 7;
        cl.selection.entity_nums[1] = 42;
        cls.netchan.remote_address.type = i == REMOTE ? NA_IP : NA_LOOPBACK;
        cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_INTERACTION] = i == SPELL;
        cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = i == POINT ? CURSOR_INPUT_LOCATION_POINT : 0;
        re.TraceLocation = i == NO_XY ? CL_TestNoLocation : CL_TestScreenGround;
        switch (i) {
        case STALE_CACHE: cl.selection.entity_nums[0] = 42; /* fall through */
        case HIT: expected = "select 7 touch 768 384 over 8"; break;
        case TREE: actors[1].flags = RF_FOW_BLOCKER; cl.ents[8].current.flags = EF_FOW_BLOCKER; break;
        case FRIEND: actors[1].flags = RF_UNIT; cl.ents[8].current.flags &= ~EF_HOSTILE; break;
        case BUILDING: cl.ents[8].current.flags |= EF_BUILDING; break;
        case INVULNERABLE: cl.ents[8].current.flags &= ~EF_HOVER_HEALTH; cl.ents[8].current.name = 1; break;
        case DEAD: cl.ents[8].current.stats[ENT_HEALTH] = 0; break;
        case HIDDEN: actors[1].flags |= RF_HIDDEN; break;
        case TRANSPARENT: actors[1].tint_valid = true; break; /* zero alpha */
        case REUSED: cl.ents[8].presentation_generation++; break;
        case OFF_RAY: actors[1].origin.x++; break;
        case OTHER_OWNER: actors[0].owner = cl.ents[7].current.player = 2; break;
        case UNSELECTED: cl.ents[7].current.renderfx &= ~RF_SELECTED; break;
        case NO_RING: actors[0].flags &= ~RF_SELECTED; break;
        case MULTIPLE:
            actors[2].owner = cl.ents[9].current.player = 1;
            actors[2].flags = RF_UNIT | RF_SELECTED;
            cl.ents[9].current.renderfx = RF_SELECTED;
            cl.ents[9].current.flags = EF_UNIT | EF_HOVER_HEALTH;
            break;
        case NO_XY: expected = "select 7 touch"; break;
        case SPELL: expected = "select 7"; break;
        case POINT: expected = "point 768 384"; break;
        }
        renderEntity_t before[3];
        memcpy(before, actors, sizeof(before));
        CL_TestTouchOrderTap(.75f, false, cmd);
        if (strcmp(cmd, expected)) fprintf(stderr, "overlap case %u got '%s'\n", (unsigned)i, cmd);
        T_STREQ(cmd, expected);
        T_ASSERT(cl.viewDef.entities == actors && !memcmp(actors, before, sizeof(before)));
        T_EQ(cl.selection.entity_nums[0], i == STALE_CACHE ? 42 : 7);
    }

    cl = *old_cl; MemFree(old_cl); cls = old_cls; re = old_re; input = old_input; mouse = old_mouse;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    touch_is_direct = old_direct; touch_pan = old_touch;
    Key_SetBinding(K_MOUSE1, 0, binding);
    if (add_down) Cmd_RemoveCommand("+select");
    if (add_up) Cmd_RemoveCommand("-select");
    SDL_SetModState(old_mod);
    Cvar_SetValue("cl_touch_orders", old_orders);
    Cvar_SetValue("cl_selection_limit", old_limit);
}

TEST(client_input, touch_order_routes_only_direct_world_taps_not_hud_or_mouse) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    __typeof__(touch_pan) old_touch = touch_pan;
    mouseEvent_t old_mouse = mouse;
    SDL_Keymod old_mod = SDL_GetModState();
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    int old_orders = Cvar_Integer("cl_touch_orders", 0);
    int old_limit = Cvar_Integer("cl_selection_limit", 64);
    bool add_down = !Cmd_Exists("+select"), add_up = !Cmd_Exists("-select");
    UINAME binding;
    char ground[128], entity[128], repeat[128], mouse_click[128], disabled[128], skill[128], hud[128];
    uint8_t data[512], packet[512];
    sizeBuf_t msg;
    uiFrame_t empty = { 0 }, frame = { .number = 1, .flags.type = FT_TEXTURE,
        .size = { UI_BASE_WIDTH, UI_BASE_HEIGHT }, .tooltip = "HUD" };

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(binding, Key_GetBinding(K_MOUSE1, 0), sizeof(binding));
    if (add_down) Cmd_AddCommand("+select", IN_SelectDown);
    if (add_up) Cmd_AddCommand("-select", IN_SelectUp);
    Key_SetBinding(K_MOUSE1, 0, "+select");
    SDL_SetModState(KMOD_NONE);
    Cvar_Set("cl_selection_limit", "24");
    Cvar_Set("cl_touch_orders", "1");
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan)); touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    cl.selection.num_selected = 1;
    cl.selection.entity_nums[0] = 42;
    re.GetWindowSize = CL_TestWindowSize;
    re.TraceMinimap = CL_TestNoMinimap;
    re.TraceEntity = CL_TestTouchOrderPick;
    re.TraceLocation = CL_TestScreenGround;
    /* Before touch ordering, a repeated entity tap enters the ordinary
     * double-click selection path. Supply its complete renderer contract. */
    re.EntitiesInRect = CL_TestNoEntitiesInRect;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    cl.viewDef.viewport = (rect_t){ .w = 1, .h = 1 };
    cl.ents[7].current.class_id = 0x11111111u;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestTouchOrderTap(.25f, false, ground);
    CL_TestTouchOrderTap(.75f, false, entity);
    CL_TestTouchOrderTap(.75f, false, repeat);
    uint32_t const selected = cl.selection.entity_nums[0];
    CL_TestTouchOrderTap(.25f, true, mouse_click);
    Cvar_Set("cl_touch_orders", "0");
    CL_TestTouchOrderTap(.25f, false, disabled);
    Cvar_Set("cl_touch_orders", "1");
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT;
    CL_TestTouchOrderTap(.75f, false, skill);
    cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = 0;
    CL_TestTouchOrderTravelAndRetarget();
    CL_TestTouchMovingTarget();
    SZ_Init(&msg, packet, sizeof(packet));
    MSG_WriteByte(&msg, LAYER_CONSOLE);
    MSG_WriteDeltaUIFrame(&msg, &empty, &frame, true); MSG_WriteByte(&msg, 0);
    MSG_WriteLong(&msg, 0); MSG_WriteShort(&msg, 0);
    CL_ParseLayout(&msg);
    CL_TestTouchOrderTap(.25f, false, hud);

    MemFree(cl.layout[LAYER_CONSOLE]);
    cl = *old_cl; MemFree(old_cl); cls = old_cls; re = old_re; input = old_input; mouse = old_mouse;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    touch_is_direct = old_direct; touch_pan = old_touch;
    Key_SetBinding(K_MOUSE1, 0, binding);
    if (add_down) Cmd_RemoveCommand("+select");
    if (add_up) Cmd_RemoveCommand("-select");
    SDL_SetModState(old_mod);
    Cvar_SetValue("cl_touch_orders", old_orders);
    Cvar_SetValue("cl_selection_limit", old_limit);

    T_STREQ(ground, "point 256 384 touch");
    T_STREQ(entity, "select 7 touch 768 384");
    T_STREQ(repeat, "select 7 touch 768 384");
    T_EQ(selected, 42); /* only the server knows when a tap changes selection */
    T_STREQ(mouse_click, "point 256 384");
    T_STREQ(disabled, "point 256 384");
    T_STREQ(skill, "point 768 384");
    T_STREQ(hud, "");
}

TEST(client_input, two_finger_tap_sends_right_click) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    __typeof__(touch_pan) old_touch = touch_pan;
    mouseEvent_t old_mouse = mouse;
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    UINAME select_binding, smart_binding;
    bool add_select_down = !Cmd_Exists("+select"), add_select_up = !Cmd_Exists("-select");
    bool add_smart_down = !Cmd_Exists("+smart"), add_smart_up = !Cmd_Exists("-smart");
    SDL_EventFilter old_event_filter = NULL;
    void *old_event_filter_data = NULL;
    bool had_event_filter;
    uint8_t data[512];
    char command[128];

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(select_binding, Key_GetBinding(K_MOUSE1, 0), sizeof(select_binding));
    strlcpy(smart_binding, Key_GetBinding(K_MOUSE2, 0), sizeof(smart_binding));
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    had_event_filter = SDL_GetEventFilter(&old_event_filter, &old_event_filter_data);
    SDL_SetEventFilter(CL_TestFingerTimestampFilter, NULL);
    if (add_select_down) Cmd_AddCommand("+select", IN_SelectDown);
    if (add_select_up) Cmd_AddCommand("-select", IN_SelectUp);
    if (add_smart_down) Cmd_AddCommand("+smart", IN_SmartDown);
    if (add_smart_up) Cmd_AddCommand("-smart", IN_SmartUp);
    Key_SetBinding(K_MOUSE1, 0, "+select"); Key_SetBinding(K_MOUSE2, 0, "+smart");
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan)); touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.GetWindowSize = CL_TestWindowSize;
    re.TraceMinimap = CL_TestNoMinimap;
    re.TraceEntity = CL_TestSelectEntity;
    re.TraceLocation = CL_TestScreenGround;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    /* Minor finger jitter must not pan, and the normal Smart binding must
     * receive one right click at the contact midpoint after both lift. */
    CL_TestPushFinger(SDL_FINGERDOWN, 1, .4f, .5f, 1000);
    CL_TestPushFinger(SDL_FINGERDOWN, 2, .6f, .5f, 1030);
    CL_TestPushFinger(SDL_FINGERMOTION, 1, .405f, .5f, 1050);
    CL_TestPushFinger(SDL_FINGERUP, 1, .405f, .5f, 1090);
    CL_Input();
    T_ASSERT(touch_pan.gesture && touch_pan.count == 1 && !camera_drag.active);
    T_EQ(cls.netchan.message.cursize, 0);
    CL_TestPushFinger(SDL_FINGERUP, 2, .6f, .5f, 1130);
    CL_Input();
    T_ASSERT(!touch_pan.gesture && !touch_pan.count && !input.select && !smart_click_active);
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "smart 7 512 384");
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
    T_FEQ(mouse.origin.x, 512, 0.1f);
    T_FEQ(mouse.origin.y, 384, 0.1f);

    /* The other finger-up order produces exactly the same single click. */
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestPushFinger(SDL_FINGERDOWN, 3, .4f, .5f, 2000);
    CL_TestPushFinger(SDL_FINGERDOWN, 4, .6f, .5f, 2020);
    CL_TestPushFinger(SDL_FINGERUP, 4, .6f, .5f, 2070);
    CL_TestPushFinger(SDL_FINGERUP, 3, .4f, .5f, 2100);
    CL_Input();
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "smart 7 512 384");
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);

    /* A long stationary two-finger hold cannot accidentally right-click. */
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestPushFinger(SDL_FINGERDOWN, 5, .4f, .5f, 3000);
    CL_TestPushFinger(SDL_FINGERDOWN, 6, .6f, .5f, 3050);
    CL_TestPushFinger(SDL_FINGERUP, 5, .4f, .5f, 3420);
    CL_TestPushFinger(SDL_FINGERUP, 6, .6f, .5f, 3480);
    CL_Input();
    T_EQ(cls.netchan.message.cursize, 0);
    T_ASSERT(!camera_drag.active && !touch_pan.count);

    /* Even a momentary third contact disqualifies the gesture. */
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestPushFinger(SDL_FINGERDOWN, 7, .4f, .5f, 4000);
    CL_TestPushFinger(SDL_FINGERDOWN, 8, .6f, .5f, 4010);
    CL_TestPushFinger(SDL_FINGERDOWN, 9, .5f, .4f, 4020);
    CL_TestPushFinger(SDL_FINGERUP, 9, .5f, .4f, 4030);
    CL_TestPushFinger(SDL_FINGERUP, 7, .4f, .5f, 4040);
    CL_TestPushFinger(SDL_FINGERUP, 8, .6f, .5f, 4050);
    CL_Input();
    T_EQ(cls.netchan.message.cursize, 0);
    T_ASSERT(!touch_pan.count);

    /* Returning to the initial position after a single-finger drag must not
     * turn the subsequent second contact into a right click. */
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestPushFinger(SDL_FINGERDOWN, 10, .4f, .5f, 5000);
    CL_TestPushFinger(SDL_FINGERMOTION, 10, .5f, .5f, 5010);
    CL_TestPushFinger(SDL_FINGERMOTION, 10, .4f, .5f, 5020);
    CL_TestPushFinger(SDL_FINGERDOWN, 11, .6f, .5f, 5030);
    CL_TestPushFinger(SDL_FINGERUP, 10, .4f, .5f, 5040);
    CL_TestPushFinger(SDL_FINGERUP, 11, .6f, .5f, 5050);
    CL_Input();
    T_EQ(cls.netchan.message.cursize, 0);

    /* A remaining contact's travel after the other finger lifts also
     * invalidates the right click, even if no motion was sent beforehand. */
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestPushFinger(SDL_FINGERDOWN, 12, .4f, .5f, 6000);
    CL_TestPushFinger(SDL_FINGERDOWN, 13, .6f, .5f, 6020);
    CL_TestPushFinger(SDL_FINGERUP, 13, .6f, .5f, 6040);
    CL_TestPushFinger(SDL_FINGERUP, 12, .5f, .5f, 6050);
    CL_Input();
    T_EQ(cls.netchan.message.cursize, 0);
    T_ASSERT(!touch_pan.count);

    uiCanvas_t const previous_canvas = CL_TestSwapCanvas(UI_ResolveCanvas(CL_TestWindowSize(), UI_CANVAS_STRETCH));
    /* A world contact plus a second contact starting on the HUD must
     * neither complete a left selection nor send Smart at the world midpoint. */
    uint8_t packet[512];
    sizeBuf_t msg;
    uiFrame_t empty = { 0 }, frame = { .number = 1, .flags.type = FT_TEXTURE,
        .size = { UI_BASE_WIDTH * .25f, UI_BASE_HEIGHT }, .tooltip = "HUD" };
    SZ_Init(&msg, packet, sizeof(packet));
    MSG_WriteByte(&msg, LAYER_CONSOLE);
    MSG_WriteDeltaUIFrame(&msg, &empty, &frame, true); MSG_WriteByte(&msg, 0);
    MSG_WriteLong(&msg, 0); MSG_WriteShort(&msg, 0);
    CL_ParseLayout(&msg);
    T_FEQ(SCR_ScreenToUI(512, 384).x, UI_BASE_WIDTH * .5f, .00001f);
    T_FEQ(SCR_ScreenToUI(512, 384).y, UI_BASE_HEIGHT * .5f, .00001f);
    T_ASSERT(SCR_LayoutHitTest(128, 384));
    T_ASSERT(!SCR_LayoutHitTest(512, 384) && !SCR_LayoutHitTest(896, 384));
    for (int reverse = 0; reverse <= 1; reverse++) {
        SZ_Init(&cls.netchan.message, data, sizeof(data));
        CL_TestPushFinger(SDL_FINGERDOWN, 14, .875f, .5f, 7000);
        CL_TestPushFinger(SDL_FINGERDOWN, 15, .125f, .5f, 7010);
        CL_TestPushFinger(SDL_FINGERUP, reverse ? 15 : 14, reverse ? .125f : .875f, .5f, 7020);
        CL_TestPushFinger(SDL_FINGERUP, reverse ? 14 : 15, reverse ? .875f : .125f, .5f, 7030);
        CL_Input();
        fprintf(stderr, "HUDTOUCH reverse=%d at128=%d at512=%d at896=%d output=%u\n",
                reverse, SCR_LayoutHitTest(128, 384), SCR_LayoutHitTest(512, 384),
                SCR_LayoutHitTest(896, 384), (unsigned)cls.netchan.message.cursize);
        T_EQ(cls.netchan.message.cursize, 0);
        T_ASSERT(!touch_pan.count && !input.select && !smart_click_active);
    }
    MemFree(cl.layout[LAYER_CONSOLE]);
    SCR_ClearLayoutLayer(LAYER_CONSOLE);
    CL_TestSwapCanvas(previous_canvas);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_SetEventFilter(had_event_filter ? old_event_filter : NULL,
                       had_event_filter ? old_event_filter_data : NULL);
    Key_SetBinding(K_MOUSE1, 0, select_binding);
    Key_SetBinding(K_MOUSE2, 0, smart_binding);
    if (add_select_down) Cmd_RemoveCommand("+select");
    if (add_select_up) Cmd_RemoveCommand("-select");
    if (add_smart_down) Cmd_RemoveCommand("+smart");
    if (add_smart_up) Cmd_RemoveCommand("-smart");
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    input = old_input; touch_pan = old_touch; touch_is_direct = old_direct;
    mouse = old_mouse; re = old_re; cls = old_cls;
    cl = *old_cl; MemFree(old_cl);
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
}

/* Pinch operates through the same camera constraints as wheel/keyboard.
 * Feed actual SDL finger events, not a copy of the zoom calculation. */
TEST(client_input, two_finger_pinch_zoom_respects_camera_policy) {
    CL_TestWorldBounds(true);
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    __typeof__(touch_pan) old_touch = touch_pan;
    __typeof__(pinch_motion) old_pinch = pinch_motion;
    __typeof__(pan_motion) old_pan = pan_motion;
    __typeof__(camera_drag) old_drag = camera_drag;
    bool const old_unready_reset = gamepad_unready_reset;
    mouseEvent_t old_mouse = mouse;
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    SDL_EventFilter old_event_filter = NULL;
    void *old_event_filter_data = NULL;
    bool had_event_filter;
    float old_sensitivity = Cvar_Value("cl_touch_pinch_sensitivity", 1.0f);
    float old_min = Cvar_Value("camera_min_distance", 0);
    float old_limit = Cvar_Value("camera_max_distance", 0);
    float old_max = Cvar_Value("wc3_camera_max_distance", 3000);
    float old_default = Cvar_Value("wc3_camera_default_distance", 1650);
    UINAME old_mouse1_binding, old_mouse2_binding;
    uint8_t data[4096];

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(old_mouse1_binding, Key_GetBinding(K_MOUSE1, 0), sizeof(old_mouse1_binding));
    strlcpy(old_mouse2_binding, Key_GetBinding(K_MOUSE2, 0), sizeof(old_mouse2_binding));
    Key_SetBinding(K_MOUSE1, 0, ""); Key_SetBinding(K_MOUSE2, 0, "");
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    had_event_filter = SDL_GetEventFilter(&old_event_filter, &old_event_filter_data);
    SDL_SetEventFilter(CL_TestFingerTimestampFilter, NULL);
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan));
    pinch_motion.pending = pan_motion.pending = false;
    camera_drag.active = false;
    touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.GetWindowSize = CL_TestWindowSize;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    re.TraceLocation = CL_TestScreenGround;
    re.TraceMinimap = CL_TestNoMinimap;
    re.TraceEntity = CL_TestSelectEntity;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    Cvar_Set("cl_touch_pinch_sensitivity", "1");
    Cvar_Set("camera_min_distance", "1250");
    Cvar_Set("camera_max_distance", "3000");
    Cvar_Set("wc3_camera_default_distance", "1650");
    Cvar_Set("wc3_camera_max_distance", "3000");
    FOR_LOOP(j, 2) {
        cl.viewDef.camerastate[j].distance = 2000;
        cl.viewDef.camerastate[j].origin = (vec3_t){ 500, 400, 0 };
    }
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    CL_TestPushFinger(SDL_FINGERDOWN, 1, .35f, .5f, 1000);
    CL_TestPushFinger(SDL_FINGERDOWN, 2, .65f, .5f, 1010);
    CL_Input();
    T_ASSERT(touch_pan.gesture && !touch_pan.pinching && touch_pan.tap_candidate);
    T_FEQ(cl.viewDef.camerastate[0].distance, 2000, 0.01f);
    /* Both contacts spread symmetrically: 0.30 -> 0.40 window widths.
     * Both motion edges arrive before one CL_Input flush. */
    CL_TestPushFinger(SDL_FINGERMOTION, 1, .30f, .5f, 1020);
    CL_TestPushFinger(SDL_FINGERMOTION, 2, .70f, .5f, 1021);
    CL_Input();
    T_ASSERT(touch_pan.pinching && !touch_pan.tap_candidate);
    T_FEQ(cl.viewDef.camerastate[0].distance, 1500, 0.1f);
    T_FEQ(cl.viewDef.camerastate[1].distance, 1500, 0.1f);
    T_ASSERT(cl.camera_prediction.view);
    T_ASSERT(!pinch_motion.pending);

    /* Spreading farther stops at the game's minimum camera distance. */
    CL_TestPushFinger(SDL_FINGERMOTION, 1, .25f, .5f, 1030);
    CL_TestPushFinger(SDL_FINGERMOTION, 2, .75f, .5f, 1031);
    CL_Input();
    T_FEQ(cl.viewDef.camerastate[0].distance, 1250, 0.1f);

    /* Closing past the camera maximum clamps through WC3 zoom policy. */
    CL_TestPushFinger(SDL_FINGERMOTION, 1, .45f, .5f, 1040);
    CL_TestPushFinger(SDL_FINGERMOTION, 2, .55f, .5f, 1041);
    CL_Input();
    T_FEQ(cl.viewDef.camerastate[0].distance, 3000, 0.1f);
    T_FEQ(cl.viewDef.camerastate[1].distance, 3000, 0.1f);

    /* Ending a pinch does not emit a right-click or restart one-finger input. */
    CL_TestPushFinger(SDL_FINGERUP, 2, .55f, .5f, 1060);
    CL_TestPushFinger(SDL_FINGERUP, 1, .45f, .5f, 1070);
    CL_Input();
    T_ASSERT(!touch_pan.count && !touch_pan.pointer_down && !touch_pan.gesture);
    T_ASSERT(!pinch_motion.pending && !camera_drag.active);
    /* Three centered zooms must send only VIEW. Even a zero-distance
     * FOCUS is a manual camera override to a following server. */
    inputCmd_t cmd = { 0 };
    sizeBuf_t *out = &cls.netchan.message;
    T_ASSERT(!cl.camera_prediction.active);
    FOR_LOOP(i, 3) {
        T_EQ(MSG_ReadByte(out), clc_input);
        T_ASSERT(MSG_ReadInput(out, &cmd));
        T_EQ(cmd.action, BZ_INPUT_VIEW);
    }
    T_EQ(out->readcount, out->cursize);

    /* Pinch with a genuine +64 px midpoint drag, both lifts coalesced in
     * the same poll: do not suppress the pan, duplicate it or emit Smart. */
    SZ_Init(out, data, sizeof(data));
    CL_TestPushFinger(SDL_FINGERDOWN, 3, .375f, .5f, 2000);
    CL_TestPushFinger(SDL_FINGERDOWN, 4, .625f, .5f, 2010);
    CL_TestPushFinger(SDL_FINGERMOTION, 3, .3125f, .5f, 2020);
    CL_TestPushFinger(SDL_FINGERMOTION, 4, .8125f, .5f, 2021);
    CL_TestPushFinger(SDL_FINGERUP, 3, .3125f, .5f, 2030);
    CL_TestPushFinger(SDL_FINGERUP, 4, .8125f, .5f, 2031);
    CL_Input();
    T_EQ(MSG_ReadByte(out), clc_input);
    T_ASSERT(MSG_ReadInput(out, &cmd));
    T_EQ(cmd.action, BZ_INPUT_FOCUS);
    vec2_t const expected = CL_ClampCameraPosition((vec2_t){ 436, 400 });
    T_FEQ(cmd.focus.x, expected.x, .01f);
    T_FEQ(cmd.focus.y, expected.y, .01f);
    T_EQ(MSG_ReadByte(out), clc_input);
    T_ASSERT(MSG_ReadInput(out, &cmd));
    T_EQ(cmd.action, BZ_INPUT_VIEW);
    T_FEQ(cl.viewDef.camerastate[0].distance, 1500, .1f);
    T_EQ(out->readcount, out->cursize);
    T_ASSERT(!touch_pan.count && !touch_pan.gesture && !camera_drag.active);

    /* The same centered pinch may straddle two event polls, in either
     * finger order. An early FOCUS cannot be undone by a later VIEW: it
     * would detach the following camera even if XY ended up unchanged.
     * Exercise the next pair as well, after pinching is already true. */
    FOR_LOOP(reverse, 2) {
        SZ_Init(out, data, sizeof(data));
        FOR_LOOP(j, 2) {
            cl.viewDef.camerastate[j].distance = 2000;
            cl.viewDef.camerastate[j].origin = (vec3_t){ 500, 400, 0 };
        }
        cl.camera_prediction.active = false;
        uint32_t const t = 3000 + reverse * 100;
        CL_TestPushFinger(SDL_FINGERDOWN, 5, .375f, .5f, t);
        CL_TestPushFinger(SDL_FINGERDOWN, 6, .625f, .5f, t + 1);
        CL_Input();
        FOR_LOOP(step, 2) {
            float const x = step ? .25f : .3125f;
            CL_TestPushFinger(SDL_FINGERMOTION, reverse ? 6 : 5,
                              reverse ? 1.0f - x : x, .5f, t + 10 + step * 20);
            CL_Input();
            T_EQ(out->readcount, out->cursize);
            T_ASSERT(!cl.camera_prediction.active);
            CL_TestPushFinger(SDL_FINGERMOTION, reverse ? 5 : 6,
                              reverse ? x : 1.0f - x, .5f, t + 11 + step * 20);
            CL_Input();
            T_ASSERT(touch_pan.pinching && !touch_pan.tap_candidate);
            T_EQ(MSG_ReadByte(out), clc_input);
            T_ASSERT(MSG_ReadInput(out, &cmd));
            T_EQ(cmd.action, BZ_INPUT_VIEW);
            T_EQ(out->readcount, out->cursize);
            T_ASSERT(!cl.camera_prediction.active);
            T_FEQ(cl.viewDef.camerastate[0].distance, step ? 1250.0f : 2000.0f * 2 / 3, .1f);
        }
        CL_TestPushFinger(SDL_FINGERUP, reverse ? 5 : 6, reverse ? .25f : .75f, .5f, t + 60);
        CL_TestPushFinger(SDL_FINGERUP, reverse ? 6 : 5, reverse ? .75f : .25f, .5f, t + 61);
        CL_Input();
        T_EQ(out->readcount, out->cursize);
        T_ASSERT(!touch_pan.count && !camera_drag.active && !pan_motion.pending);
    }

    /* One stationary contact must not suppress a real pan. With no partner
     * motion, publish it by the following poll or at the first lift. Once
     * panning, further movement must not be throttled by the pinch check. */
    FOR_LOOP(lift, 2) {
        SZ_Init(out, data, sizeof(data));
        FOR_LOOP(j, 2) cl.viewDef.camerastate[j].origin = (vec3_t){ 500, 400, 0 };
        cl.camera_prediction.active = false;
        uint32_t const t = 4000 + lift * 100;
        CL_TestPushFinger(SDL_FINGERDOWN, 7, .375f, .5f, t);
        CL_TestPushFinger(SDL_FINGERDOWN, 8, .625f, .5f, t + 1);
        CL_TestPushFinger(SDL_FINGERMOTION, 8, .75f, .5f, t + 10);
        CL_Input();
        if (lift) CL_TestPushFinger(SDL_FINGERUP, 7, .375f, .5f, t + 11);
        CL_Input();
        T_EQ(MSG_ReadByte(out), clc_input);
        T_ASSERT(MSG_ReadInput(out, &cmd));
        T_EQ(cmd.action, BZ_INPUT_FOCUS);
        T_FEQ(cmd.focus.x, expected.x, .01f);
        T_EQ(out->readcount, out->cursize);
        if (!lift) {
            CL_TestPushFinger(SDL_FINGERMOTION, 8, .8125f, .5f, t + 20);
            CL_Input();
            T_EQ(MSG_ReadByte(out), clc_input);
            T_ASSERT(MSG_ReadInput(out, &cmd));
            T_EQ(cmd.action, BZ_INPUT_FOCUS);
            T_EQ(out->readcount, out->cursize);
            CL_TestPushFinger(SDL_FINGERUP, 7, .375f, .5f, t + 21);
        }
        CL_TestPushFinger(SDL_FINGERUP, 8, lift ? .75f : .8125f, .5f, t + 30);
        CL_Input();
        T_EQ(out->readcount, out->cursize);
        T_ASSERT(!touch_pan.count && !camera_drag.active && !pan_motion.pending);
    }

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_SetEventFilter(had_event_filter ? old_event_filter : NULL,
                       had_event_filter ? old_event_filter_data : NULL);
    Cvar_SetValue("cl_touch_pinch_sensitivity", old_sensitivity);
    Cvar_SetValue("camera_min_distance", old_min);
    Cvar_SetValue("camera_max_distance", old_limit);
    Cvar_SetValue("wc3_camera_default_distance", old_default);
    Cvar_SetValue("wc3_camera_max_distance", old_max);
    input = old_input; touch_pan = old_touch; pinch_motion = old_pinch;
    pan_motion = old_pan; camera_drag = old_drag; touch_is_direct = old_direct;
    gamepad_unready_reset = old_unready_reset;
    Key_SetBinding(K_MOUSE1, 0, old_mouse1_binding);
    Key_SetBinding(K_MOUSE2, 0, old_mouse2_binding);
    mouse = old_mouse; re = old_re; cls = old_cls;
    cl = *old_cl; MemFree(old_cl);
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    CL_TestWorldBounds(false);
}

TEST(client_input, two_finger_translation_does_not_zoom_and_focus_cancels_pinch) {
    CL_TestWorldBounds(true);
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    __typeof__(touch_pan) old_touch = touch_pan;
    __typeof__(pinch_motion) old_pinch = pinch_motion;
    __typeof__(pan_motion) old_pan = pan_motion;
    __typeof__(camera_drag) old_drag = camera_drag;
    bool const old_unready_reset = gamepad_unready_reset;
    mouseEvent_t old_mouse = mouse;
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    SDL_EventFilter old_event_filter = NULL;
    void *old_event_filter_data = NULL;
    bool had_event_filter;
    UINAME old_mouse1_binding, old_mouse2_binding;
    uint8_t data[4096];
    SDL_Event focus_lost = { .window = { .type = SDL_WINDOWEVENT,
        .event = SDL_WINDOWEVENT_FOCUS_LOST, .timestamp = 1100 } };

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(old_mouse1_binding, Key_GetBinding(K_MOUSE1, 0), sizeof(old_mouse1_binding));
    strlcpy(old_mouse2_binding, Key_GetBinding(K_MOUSE2, 0), sizeof(old_mouse2_binding));
    Key_SetBinding(K_MOUSE1, 0, ""); Key_SetBinding(K_MOUSE2, 0, "");
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0);
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    had_event_filter = SDL_GetEventFilter(&old_event_filter, &old_event_filter_data);
    SDL_SetEventFilter(CL_TestFingerTimestampFilter, NULL);
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan));
    pinch_motion.pending = pan_motion.pending = false;
    camera_drag.active = false;
    touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game;
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.GetWindowSize = CL_TestWindowSize;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    re.TraceLocation = CL_TestScreenGround;
    re.TraceMinimap = CL_TestNoMinimap;
    re.TraceEntity = CL_TestSelectEntity;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    FOR_LOOP(j, 2) cl.viewDef.camerastate[j].distance = 2000;
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    /* Midpoint moves right, but net finger separation stays 0.2. Each
     * intermediate SDL motion changes it, so zoom must be coalesced. */
    CL_TestPushFinger(SDL_FINGERDOWN, 1, .4f, .5f, 1000);
    CL_TestPushFinger(SDL_FINGERDOWN, 2, .6f, .5f, 1010);
    CL_TestPushFinger(SDL_FINGERMOTION, 1, .5f, .5f, 1020);
    CL_TestPushFinger(SDL_FINGERMOTION, 2, .7f, .5f, 1021);
    CL_Input();
    T_ASSERT(touch_pan.panning);
    T_FEQ(cl.viewDef.camerastate[0].distance, 2000, 0.1f);
    T_ASSERT(!pinch_motion.pending);

    /* SDL need not put both finger motions in the same poll: a pan with one
     * finger briefly ahead must never zoom, even after panning has started. */
    CL_TestPushFinger(SDL_FINGERMOTION, 1, .58f, .5f, 1022);
    CL_Input();
    T_FEQ(cl.viewDef.camerastate[0].distance, 2000, 0.1f);
    T_ASSERT(!touch_pan.pinching);
    CL_TestPushFinger(SDL_FINGERMOTION, 2, .78f, .5f, 1023);
    CL_Input();
    T_FEQ(cl.viewDef.camerastate[0].distance, 2000, 0.1f);
    T_ASSERT(!touch_pan.pinching);

    /* A genuine opposing pinch after the pan must still zoom. */
    CL_TestPushFinger(SDL_FINGERMOTION, 1, .53f, .5f, 1024);
    CL_TestPushFinger(SDL_FINGERMOTION, 2, .83f, .5f, 1025);
    CL_Input();
    T_ASSERT(touch_pan.pinching);
    T_ASSERT(cl.viewDef.camerastate[0].distance < 2000);
    CL_TestPushFinger(SDL_FINGERUP, 1, .53f, .5f, 1030);
    CL_TestPushFinger(SDL_FINGERUP, 2, .83f, .5f, 1040);
    CL_Input();
    /* Reset the camera before the separate focus-loss scenario. */
    FOR_LOOP(j, 2) cl.viewDef.camerastate[j].distance = 2000;

    /* Focus loss drops a queued pinch even when both fingers are still down. */
    CL_TestPushFinger(SDL_FINGERDOWN, 3, .35f, .5f, 1050);
    CL_TestPushFinger(SDL_FINGERDOWN, 4, .65f, .5f, 1060);
    CL_TestPushFinger(SDL_FINGERMOTION, 3, .25f, .5f, 1070);
    T_EQ(SDL_PushEvent(&focus_lost), 1);
    CL_Input();
    T_FEQ(cl.viewDef.camerastate[0].distance, 2000, 0.1f);
    T_ASSERT(!pinch_motion.pending && !touch_pan.count && !camera_drag.active);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    SDL_SetEventFilter(had_event_filter ? old_event_filter : NULL,
                       had_event_filter ? old_event_filter_data : NULL);
    input = old_input; touch_pan = old_touch; pinch_motion = old_pinch;
    pan_motion = old_pan; camera_drag = old_drag; touch_is_direct = old_direct;
    gamepad_unready_reset = old_unready_reset;
    Key_SetBinding(K_MOUSE1, 0, old_mouse1_binding);
    Key_SetBinding(K_MOUSE2, 0, old_mouse2_binding);
    mouse = old_mouse; re = old_re; cls = old_cls;
    cl = *old_cl; MemFree(old_cl);
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    CL_TestWorldBounds(false);
}

/* Alternate mouse and direct touch without switching modes, and never let a
 * finger overwrite the coordinates of an active mouse drag. */
TEST(client_input, hybrid_mouse_and_touch_preserve_press_owner) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    uint8_t data[512];
    __typeof__(input) old_input = input;
    __typeof__(touch_pan) old_touch = touch_pan;
    mouseEvent_t old_mouse = mouse;
    refExport_t old_re = re;
    struct client_static old_cls = cls;
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    UINAME select_binding;
    bool add_down = !Cmd_Exists("+select"), add_up = !Cmd_Exists("-select");
    SDL_Event e;

    memcpy(old_cl, &cl, sizeof(cl));
    strlcpy(select_binding, Key_GetBinding(K_MOUSE1, 0), sizeof(select_binding));
    T_EQ(SDL_InitSubSystem(SDL_INIT_EVENTS), 0); SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    if (add_down) Cmd_AddCommand("+select", IN_SelectDown);
    if (add_up) Cmd_AddCommand("-select", IN_SelectUp);
    Key_SetBinding(K_MOUSE1, 0, "+select");
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan)); touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    re.GetWindowSize = CL_TestWindowSize; re.TraceMinimap = CL_TestNoMinimap;
    re.TraceEntity = CL_TestSelectEntity; re.EntitiesInRect = CL_TestNoEntitiesInRect;
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    e = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .x = 200, .y = 210 } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_ASSERT(touch_pan.mouse_buttons && input.select);
    e = (SDL_Event){ .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 1,
                                 .x = 0.8f, .y = 0.7f } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_ASSERT(!touch_pan.pointer_down && input.select);
    T_FEQ(mouse.origin.x, 200, 0.001f);
    e.type = SDL_FINGERUP;
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    e = (SDL_Event){ .button = { .type = SDL_MOUSEBUTTONUP, .button = SDL_BUTTON_LEFT,
                                .x = 200, .y = 210 } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_ASSERT(!input.select && !touch_pan.mouse_buttons);

    /* After mouse release, touch works without any input-mode transition. */
    e = (SDL_Event){ .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 2,
                                 .x = 0.25f, .y = 0.5f } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_ASSERT(touch_pan.pointer_down && input.select);
    T_FEQ(mouse.origin.x, 256, 0.001f);
    /* Finger motion uses SDL window coordinates and the usual drag path. */
    e = (SDL_Event){ .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1,
                                 .fingerId = 2, .x = 0.35f, .y = 0.55f } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_FEQ(mouse.origin.x, 358, 1.0f);
    /* Real mouse movement cannot steal an active touch selection. */
    e = (SDL_Event){ .motion = { .type = SDL_MOUSEMOTION, .x = 900, .y = 700 } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_FEQ(mouse.origin.x, 358, 1.0f);
    e = (SDL_Event){ .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 2,
                                 .x = 0.35f, .y = 0.55f } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_ASSERT(!input.select && !touch_pan.pointer_down);
    e = (SDL_Event){ .motion = { .type = SDL_MOUSEMOTION, .x = 300, .y = 400 } };
    T_EQ(SDL_PushEvent(&e), 1); CL_Input();
    T_FEQ(mouse.origin.x, 300, 0.001f);

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    Key_SetBinding(K_MOUSE1, 0, select_binding);
    if (add_down) Cmd_RemoveCommand("+select");
    if (add_up) Cmd_RemoveCommand("-select");
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
    input = old_input; touch_pan = old_touch; touch_is_direct = old_direct;
    mouse = old_mouse; re = old_re; cls = old_cls;
    cl = *old_cl; MemFree(old_cl);
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
}

TEST(client_input, pan_uses_configured_surface) {
    refExport_t saved = re;
    float old = Cvar_Value("cl_camera_pan_plane", 0);
    vec3_t point;
    re.TraceLocation = CL_TestTerrain;
    re.TraceCameraPlane = CL_TestPlane;
    pan_terrain = pan_plane = 0;
    Cvar_Set("cl_camera_pan_plane", "0");
    T_ASSERT(CL_TracePan(0, 0, &point));
    T_EQ(pan_terrain, 1); T_EQ(pan_plane, 0); T_FEQ(point.z, 3, 0.001f);
    Cvar_Set("cl_camera_pan_plane", "1");
    T_ASSERT(CL_TracePan(0, 0, &point));
    T_EQ(pan_terrain, 1); T_EQ(pan_plane, 1); T_FEQ(point.z, 6, 0.001f);
    Cvar_SetValue("cl_camera_pan_plane", old);
    re = saved;
}
#endif

#ifdef BZ_TESTS
/* Exercise the actual player delta and a full touch poll, including a drag
 * that ends before the next render. An origin of (0,0) alone is not a lock. */
static void CL_TestFocusSample(float x, float y, uint16_t flags) {
    uint8_t data[1024];
    sizeBuf_t msg;
    player_t next = cl.playerstate;
    next.client_ui_state = CLIENT_UI_GAME;
    next.number = 1;
    next.vieworigin = (vec3_t){ x, y, 0 };
    next.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = flags;
    next.distance = 1650;
    SZ_Init(&msg, data, sizeof(data));
    MSG_WriteByte(&msg, svc_playerinfo);
    MSG_WriteDeltaPlayerState(&msg, &cl.playerstate, &next);
    CL_ParseServerMessage(&msg);
    T_EQ(msg.readcount, msg.cursize);
    T_EQ(cl.playerstate.stats[UI_PLAYERSTAT_CURSOR_FLAGS], flags);
}

static void CL_TestFocusDrag(void) {
    SDL_Event const events[] = {
        { .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 1, .x = .5f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 2, .x = .75f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 1, .x = .375f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 2, .x = .625f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 1, .x = .375f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 2, .x = .625f, .y = .5f } },
        { 0 }
    };
    touch_order_events = events;
    CL_InputEvents(CL_TestTouchOrderPoll);
    touch_order_events = NULL;
    T_ASSERT(!touch_pan.count && !camera_drag.active);
}

static void CL_TestFocusXY(float x, float y) {
    FOR_LOOP(i, 2) {
        T_FEQ(cl.viewDef.camerastate[i].origin.x, x, 0.001f);
        T_FEQ(cl.viewDef.camerastate[i].origin.y, y, 0.001f);
    }
}

/* A drag can outlive a script lock. Motion from its old anchor must
 * not become the first manual pan after the camera returns to a Hero. */
static void CL_TestFocusHeldThroughUnlock(uint16_t fixed, bool began_free) {
    SDL_Event const down[] = {
        { .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 1, .x = .5f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERDOWN, .touchId = 1, .fingerId = 2, .x = .75f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 1, .x = .375f, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 2, .x = .625f, .y = .5f } },
        { 0 }
    };
    /* One pixel of jitter immediately after unlock, then lift. */
    SDL_Event const release[] = {
        { .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 1, .x = 383.f/1024, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERMOTION, .touchId = 1, .fingerId = 2, .x = 639.f/1024, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 1, .x = 383.f/1024, .y = .5f } },
        { .tfinger = { .type = SDL_FINGERUP, .touchId = 1, .fingerId = 2, .x = 639.f/1024, .y = .5f } },
        { 0 }
    };
    inputCmd_t focus = { 0 };
    cl.time += BZ_INPUT_MAX_MSEC + 1; /* separate the two independent gestures */
    CL_TestFocusSample(0, 0, began_free ? 0 : fixed);
    touch_order_events = down;
    CL_InputEvents(CL_TestTouchOrderPoll);
    touch_order_events = NULL;
    T_EQ(touch_pan.count, 2);
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), began_free ? 1 : 0);
    if (began_free) {
        T_FEQ(focus.focus.x, 128, 0.001f);
        CL_TestFocusSample(0, 0, fixed);
    }
    CL_TestFocusXY(0, 0);
    CL_TestFocusSample(228, 75, 0);
    uint32_t const before = cls.netchan.message.cursize;
    touch_order_events = release;
    CL_InputEvents(CL_TestTouchOrderPoll);
    touch_order_events = NULL;
    T_EQ(cls.netchan.message.cursize, before);
    T_ASSERT(!touch_pan.count && !camera_drag.active && !cl.camera_prediction.active);
    T_FEQ(cl.viewDef.camerastate[0].origin.x, 228, 0.001f);
    T_FEQ(cl.viewDef.camerastate[0].origin.y, 75, 0.001f);
    cls.netchan.message.readcount = cls.netchan.message.cursize;
}

TEST(client_input, touch_fixed_focus_delta_and_manual_pan) {
    uint16_t const fixed = 1u << 2;
    uint8_t data[512];
    inputCmd_t focus = { 0 };
    struct client_state *saved = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    __typeof__(input) old_input = input;
    __typeof__(touch_pan) old_touch = touch_pan;
    __typeof__(camera_drag) old_drag = camera_drag;
    __typeof__(pinch_motion) old_pinch = pinch_motion;
    __typeof__(pan_motion) old_pan = pan_motion;
    mouseEvent_t old_mouse = mouse;
    bool (*old_direct)(SDL_TouchID) = touch_is_direct;
    int const old_orders = Cvar_Integer("cl_touch_orders", 0);
    UINAME old_left, old_right;
    memcpy(saved, &cl, sizeof(cl));
    strlcpy(old_left, Key_GetBinding(K_MOUSE1, 0), sizeof(old_left));
    strlcpy(old_right, Key_GetBinding(K_MOUSE2, 0), sizeof(old_right));
    Key_SetBinding(K_MOUSE1, 0, ""); Key_SetBinding(K_MOUSE2, 0, "");
    CL_TestWorldBounds(true);
    memset(&cl, 0, sizeof(cl));
    input = (__typeof__(input)){ .focus = true };
    memset(&touch_pan, 0, sizeof(touch_pan));
    camera_drag.active = pinch_motion.pending = pan_motion.pending = false;
    touch_is_direct = CL_TestTouchDirect;
    cls.state = ca_active; cls.key_dest = key_game;
    cls.netchan.remote_address.type = NA_LOOPBACK;
    re.GetWindowSize = CL_TestWindowSize;
    re.CameraUsesTerrainHeight = CL_TestCameraUsesTerrainHeight;
    re.TraceLocation = re.TraceCameraPlane = CL_TestScreenGround;
    re.TraceMinimap = CL_TestNoMinimap;
    re.TraceEntity = CL_TestSelectEntity;
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_ClearLayoutLayer(i);
    Cvar_Set("cl_touch_orders", "1");
    SZ_Init(&cls.netchan.message, data, sizeof(data));

    CL_TestFocusSample(0, 0, 0);
    CL_TestFocusDrag();
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), 1);
    T_FEQ(focus.focus.x, 128, 0.001f);
    T_FEQ(focus.focus.y, 0, 0.001f);
    CL_TestFocusXY(128, 0);
    cl.time += 50;
    CL_TestFocusSample(0, 0, 0); /* ordinary in-flight focus: do not pull back */
    T_ASSERT(cl.camera_prediction.active);
    CL_TestFocusXY(128, 0);

    cl.time += 50;
    CL_TestFocusSample(0, 0, fixed); /* same XY, changed policy only */
    T_ASSERT(!cl.camera_prediction.active && !cl.camera_prediction.scrolling);
    CL_TestFocusXY(0, 0);
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestFocusDrag();
    T_EQ(cls.netchan.message.cursize, 0);
    CL_TestFocusXY(0, 0);
    CL_TestFocusSample(100, 75, fixed | CURSOR_INPUT_LOCATION_POINT);
    CL_TestFocusXY(100, 75);
    re.TraceMinimap = CL_TestMinimap;
    T_ASSERT(CL_TryMinimapClick(10, 20));
    CL_EndMinimapDrag();
    T_EQ(cls.netchan.message.cursize, 0);
    CL_TestFocusXY(100, 75);
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestFocusSample(100, 75, fixed | CURSOR_INPUT_MINIMAP_POINT);
    T_ASSERT(CL_TryMinimapClick(10, 20));
    char command[128] = { 0 };
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
    MSG_ReadString(&cls.netchan.message, command);
    T_STREQ(command, "point 300 400");
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);

    SZ_Init(&cls.netchan.message, data, sizeof(data));
    CL_TestFocusSample(100, 75, 0);
    CL_TestFocusDrag();
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), 1);
    T_FEQ(focus.focus.x, 228, 0.001f);
    T_FEQ(focus.focus.y, 75, 0.001f);
    CL_TestFocusXY(228, 75);
    CL_TestFocusSample(100, 75, 0);
    CL_TestFocusXY(228, 75);
    CL_TestFocusSample(228, 75, 0);
    T_ASSERT(!cl.camera_prediction.active);
    CL_TestFocusXY(228, 75);

    CL_TestFocusHeldThroughUnlock(fixed, false);
    CL_TestFocusHeldThroughUnlock(fixed, true);
    CL_TestFocusDrag(); /* a new gesture is admitted immediately */
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), 1);
    T_FEQ(focus.focus.x, 356, 0.001f);
    CL_TestFocusSample(356, 75, 0);
    T_ASSERT(!cl.camera_prediction.active);
    CL_TestFocusXY(356, 75);

    /* Neither a remote snapshot nor a disabled local mode owns the camera. */
    cls.netchan.remote_address.type = NA_IP;
    CL_TestFocusSample(228, 75, fixed);
    CL_SetCameraPosition((vec2_t){ 183, 41 });
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), 1);
    CL_TestFocusXY(183, 41);
    cls.netchan.remote_address.type = NA_LOOPBACK;
    Cvar_Set("cl_touch_orders", "0");
    CL_SetCameraPosition((vec2_t){ 180, 42 });
    T_EQ(CL_TestCountFocus(&cls.netchan.message, &focus), 1);
    CL_TestFocusXY(180, 42);

    Cvar_SetValue("cl_touch_orders", old_orders);
    Key_SetBinding(K_MOUSE1, 0, old_left);
    Key_SetBinding(K_MOUSE2, 0, old_right);
    input = old_input; touch_pan = old_touch; camera_drag = old_drag;
    pan_motion = old_pan; pinch_motion = old_pinch; touch_is_direct = old_direct;
    mouse = old_mouse; re = old_re; cls = old_cls;
    cl = *saved; MemFree(saved);
    FOR_LOOP(i, MAX_LAYOUT_LAYERS) SCR_SetLayoutLayer(i, cl.layout[i]);
    CL_TestWorldBounds(false);
}

/* Losing gameplay ownership sends a release once and terminates every held control. */
TEST(client_input, modal_releases_movement_and_drags) {
    uint8_t data[64];
    sizeBuf_t old_msg = cls.netchan.message;
    int old_state = cls.state, old_dest = cls.key_dest;
    bool const old_unready_reset = gamepad_unready_reset;
    inputCmd_t cmd;
    SZ_Init(&cls.netchan.message, data, sizeof(data));
    cls.state = ca_active; cls.key_dest = key_menu;
    gamepad_unready_reset = false;
    input.buttons = input.sent = BZ_MOVE_FORWARD;
    input.select = input.look = camera_drag.active = smart_click_active = true;
    cl.selection.in_progress = true; cam_west = true;
    CL_InputFrame();
    T_EQ(MSG_ReadByte(&cls.netchan.message), clc_input);
    T_ASSERT(MSG_ReadInput(&cls.netchan.message, &cmd));
    T_EQ(cmd.action, BZ_INPUT_MOVE); T_EQ(cmd.move.buttons, 0);
    T_ASSERT(!input.look && !input.select && !camera_drag.active && !smart_click_active && !cam_west);
    T_ASSERT(!cl.selection.in_progress);
    uint32_t size = cls.netchan.message.cursize;
    CL_InputFrame(); T_EQ(cls.netchan.message.cursize, size);
    gamepad_unready_reset = old_unready_reset;
    cls.netchan.message = old_msg; cls.state = old_state; cls.key_dest = old_dest;
}
#endif
