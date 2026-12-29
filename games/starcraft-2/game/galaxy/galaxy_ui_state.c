#include "../hud/hud.h"

static uint16_t sc2_ui_commands[32];
static bool sc2_ui_commands_initialized;
static bool sc2_ui_drag_select[32];
static bool sc2_ui_drag_initialized;
static uint32_t sc2_ui_hotkeys[SC2_HUD_HOTKEY_COUNT];

void SC2_HUD_ResetCommandGates(void) {
    memset(sc2_ui_commands, 0, sizeof(sc2_ui_commands));
    sc2_ui_commands_initialized = false;
    memset(sc2_ui_drag_select, 0, sizeof(sc2_ui_drag_select));
    sc2_ui_drag_initialized = false;
    memset(sc2_ui_hotkeys, 0, sizeof(sc2_ui_hotkeys));
}
void SC2_HUD_SetCommandAllowed(uint32_t player, int32_t option, bool allowed) {
    if (player >= 32 || option < 0 || option >= SC2_HUD_COMMAND_OPTION_COUNT) return;
    if (!sc2_ui_commands_initialized) {
        for (uint32_t i = 0; i < 32; i++) sc2_ui_commands[i] = (1u << SC2_HUD_COMMAND_OPTION_COUNT) - 1u;
        sc2_ui_commands_initialized = true;
    }
    if (allowed) sc2_ui_commands[player] |= (uint16_t)(1u << option);
    else sc2_ui_commands[player] &= (uint16_t)~(1u << option);
}
bool SC2_HUD_CommandAllowed(uint32_t player, int32_t option) {
    if (player >= 32 || option < 0 || option >= SC2_HUD_COMMAND_OPTION_COUNT) return false;
    return !sc2_ui_commands_initialized || (sc2_ui_commands[player] & (1u << option)) != 0;
}
void SC2_HUD_SetHotkeyAllowed(uint32_t player, int32_t hotkey, bool allowed) {
    if (player >= 32 || hotkey < 0 || hotkey >= SC2_HUD_HOTKEY_COUNT) return;
    uint32_t bit = 1u << player;
    if (allowed) sc2_ui_hotkeys[hotkey] &= ~bit;
    else sc2_ui_hotkeys[hotkey] |= bit;
}
bool SC2_HUD_HotkeyAllowed(uint32_t player, int32_t hotkey) {
    if (player >= 32 || hotkey < 0 || hotkey >= SC2_HUD_HOTKEY_COUNT) return false;
    return (sc2_ui_hotkeys[hotkey] & (1u << player)) == 0;
}
void SC2_HUD_SetDragSelectEnabled(uint32_t player, bool enabled) {
    if (player >= 32) return;
    if (!sc2_ui_drag_initialized) {
        memset(sc2_ui_drag_select, 1, sizeof(sc2_ui_drag_select));
        sc2_ui_drag_initialized = true;
    }
    sc2_ui_drag_select[player] = enabled;
}
bool SC2_HUD_DragSelectEnabled(uint32_t player) {
    return player < 32 && (!sc2_ui_drag_initialized || sc2_ui_drag_select[player]);
}
