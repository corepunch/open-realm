/*
 * ui/screens/game_setup.c - LAN game lobby/player setup screen.
 */

#include <stdlib.h>

#ifndef _WIN32
#include <strings.h>
#endif
#if defined(__has_include)
#if __has_include(<SDL2/SDL_keycode.h>)
#include <SDL2/SDL_keycode.h>
#endif
#endif

#ifndef SDLK_RETURN
#define SDLK_RETURN 13
#define SDLK_KP_ENTER 1073741912
#endif

#include "../menu_local.h"
#include "../menu_screen.h"
#include "../generated/game_chatroom.h"
#include "../generated/map_info_pane.h"
#include "../generated/map_list_box.h"
#include "../generated/player_slot.h"

#define GAME_SETUP_CHAT_LINES 16
#define GAME_SETUP_CHAT_LINE 160

typedef struct {
    PlayerSlot_t frames;
    frameDef_t *name_text;
    frameDef_t *race_text;
} gameSetupSlotRow_t;

typedef enum {
    GAME_SETUP_SLOT_OPEN,
    GAME_SETUP_SLOT_HUMAN,
    GAME_SETUP_SLOT_COMPUTER,
    GAME_SETUP_SLOT_CLOSED,
} gameSetupSlotType_t;

typedef struct {
    bool visible;
    uint32_t map_player;
    gameSetupSlotType_t type;
    playerRace_t race;
    uint32_t team;
    uint32_t color;
    UINAME name;
} gameSetupSlotConfig_t;

typedef struct {
    GameChatroom_t frames;
    PlayerSlot_t slot_template;
    MapInfoPane_t map_info_template;
    MapInfoPane_t map_info_pane;
    MapListBox_t list_template;
    MapListBox_t list_box;
    frameDef_t *settings_label;
    bool skirmish; /* single-player custom game: map list on top, slots below */
    bool ready;
    PATHSTR map_path;
    UINAME map_name;
    mapInfo_t map_info;
    bool have_map_info;
    frameDef_t *root;
    frameDef_t *game_name;
    frameDef_t *start_button;
    frameDef_t *cancel_button;
    frameDef_t *chat_text;
    frameDef_t *team_container;
    char chat_lines[GAME_SETUP_CHAT_LINES][GAME_SETUP_CHAT_LINE];
    bool chat_line_own[GAME_SETUP_CHAT_LINES];
    uint32_t num_chat_lines;
    bool applying_lobby;
    uint32_t local_slot;
    gameSetupSlotRow_t slots[MAX_PLAYERS];
    gameSetupSlotConfig_t configs[MAX_PLAYERS];
} gameSetupState_t;

static cstring_t const setup_lf[] = {
    "TeamSetupContainer",
    "ChatTextArea",
    "ChatEditBox",
    NULL,
};

static gameSetupState_t setup;

extern uiScreen_t gameSetupScreen;
static void GameSetup_ApplyLayout(void);

static uint32_t GameSetup_CountPlayers(mapInfo_t const *info);
static void GameSetup_PublishLobby(void);
static void GameSetup_AppendText(string_t out, size_t out_size, size_t *used, cstring_t text);
static bool GameSetup_FixedPlayerSettings(void);

static bool GameSetup_LoadScreen(void) {
    bool ok = true;

    /* Frame trees survive a reload of the screen, so keep the built rows and bindings: rebuilding them on every
     * visit would exhaust the frame pool. Drop the state only when the trees it points into have been reset. */
    if (setup.chat_text && UI_FindFrame("GameSetupChatText") != setup.chat_text) {
        memset(&setup, 0, sizeof(setup));
    }
    ok = GameChatroom_Load(&setup.frames) && ok;
    ok = PlayerSlot_Load(&setup.slot_template) && ok;
    ok = MapInfoPane_Load(&setup.map_info_template) && ok;
    ok = MapListBox_Load(&setup.list_template) && ok;
    return ok;
}

static void GameSetup_CopyString(string_t out, size_t out_size, cstring_t value) {
    if (!out || out_size == 0) {
        return;
    }
    snprintf(out, out_size, "%s", value ? value : "");
}

static cstring_t GameSetup_BaseName(cstring_t path) {
    cstring_t base = path;

    if (!path) {
        return "";
    }
    for (cstring_t p = path; *p; p++) {
        if (*p == '\\' || *p == '/') {
            base = p + 1;
        }
    }
    return base;
}

static frameDef_t *GameSetup_FindPopupTitleText(frameDef_t *popup) {
    frameDef_t *title;
    frameDef_t *text;

    if (!popup) {
        return NULL;
    }
    title = UI_FindChildFrame(popup, popup->Popup.TitleFrame);
    text = title ? UI_FindChildFrame(title, "StandardPopupMenuTitleTextTemplate") : NULL;
    return text ? text : title;
}

static void GameSetup_PositionPopupMenuParts(frameDef_t *popup) {
    frameDef_t *title;
    frameDef_t *arrow;
    float const inset = popup ? popup->Popup.ButtonInset : 0.0f;
    float arrow_width;
    float title_width;

    if (!popup) {
        return;
    }

    title = UI_FindChildFrame(popup, popup->Popup.TitleFrame);
    arrow = UI_FindChildFrame(popup, popup->Popup.ArrowFrame);
    arrow_width = arrow && arrow->Width > 0.0f ? arrow->Width : 0.011f;
    title_width = popup->Width - arrow_width - inset * 2.0f;

    if (title) {
        UI_SetSize(title, MAX(0.0f, title_width), popup->Height);
        UI_SetPoint(title, FRAMEPOINT_LEFT, popup, FRAMEPOINT_LEFT, inset, 0.0f);
    }
    if (arrow) {
        UI_SetPoint(arrow, FRAMEPOINT_RIGHT, popup, FRAMEPOINT_RIGHT, -inset, 0.0f);
    }
}

static void GameSetup_SetBackdropTexture(frameDef_t *frame, cstring_t name, bool decorate) {
    if (!frame) {
        return;
    }
    frame->Backdrop.Background = UI_LoadTexture(name, decorate);
    frame->Backdrop.BlendAll = true;
    frame->Color = COLOR32_WHITE;
}

static void GameSetup_SetTextIfPresent(frameDef_t *frame, cstring_t format, ...) {
    va_list argptr;
    char text[1024];

    if (!frame || !format) {
        return;
    }
    va_start(argptr, format);
    vsnprintf(text, sizeof(text), format, argptr);
    va_end(argptr);
    UI_SetText(frame, "%s", text);
}

static bool GameSetup_IsHost(void) {
    cstring_t connect = mi.Cvar_String("connect", "");

    return !connect || !connect[0];
}

/* A LAN guest's lobby exits (Cancel, Escape) must end its session; the host's and the Internet room's do not change. */
static bool GameSetup_IsLanGuest(void) {
    return !setup.skirmish && !GameSetup_IsHost() && strcmp(mi.Cvar_String("online_mode", "0"), "1");
}

static bool GameSetup_CanStart(void) {
    bool const internet = !strcmp(mi.Cvar_String("online_mode", "0"), "1");
    return GameSetup_IsHost() && (!internet || (mi.Online_HostReady && mi.Online_HostReady()));
}

static void GameSetup_UpdateStartButton(void) {
    if (!setup.start_button) {
        return;
    }
    if (GameSetup_CanStart() && (!setup.skirmish || setup.map_path[0])) {
        UI_SetOnClick(setup.start_button, "menu_game_setup_start");
        UI_SetEnabled(setup.start_button, true);
    } else {
        setup.start_button->OnClick[0] = '\0';
        UI_SetEnabled(setup.start_button, false);
    }
}

static void GameSetup_UpdateSlotControlState(gameSetupSlotRow_t *row, uint32_t slot) {
    bool const host = GameSetup_IsHost();
    bool const local_guest = GameSetup_IsLanGuest() && slot == setup.local_slot;
    bool const fixed = GameSetup_FixedPlayerSettings();

    if (!row || !row->frames.PlayerSlot) {
        return;
    }
    UI_SetEnabled(row->frames.NameMenu, host);
    UI_SetEnabled(row->frames.RaceMenu, host || local_guest);
    UI_SetEnabled(row->frames.TeamButton, host && !fixed);
    UI_SetEnabled(row->frames.ColorButton, host && !fixed);
}

static frameDef_t *GameSetup_EnsureChatText(void) {
    frameDef_t const *template;

    if (setup.chat_text) {
        return setup.chat_text;
    }
    if (!setup.frames.ChatTextArea) {
        return NULL;
    }
    setup.chat_text = UI_Spawn(FT_TEXT, setup.frames.ChatTextArea);
    if (!setup.chat_text) {
        return NULL;
    }
    snprintf(setup.chat_text->Name, sizeof(setup.chat_text->Name), "GameSetupChatText");
    template = UI_FindFrame("StandardInfoTextTemplate");
    if (template) {
        setup.chat_text->DecorateFileNames = template->DecorateFileNames;
        setup.chat_text->Width = template->Width;
        setup.chat_text->Height = template->Height;
        setup.chat_text->Font = template->Font;
    }
    if (!setup.chat_text->Font.Name[0]) {
        snprintf(setup.chat_text->Font.Name, sizeof(setup.chat_text->Font.Name), "MasterFont");
    }
    if (setup.chat_text->Font.Size <= 0.0f) {
        setup.chat_text->Font.Size = 0.010f;
    }
    if (!setup.chat_text->Font.Color.a) {
        setup.chat_text->Font.Color = COLOR32_WHITE;
    }
    setup.chat_text->Font.Justification.Horizontal = FONT_JUSTIFYLEFT;
    setup.chat_text->Font.Justification.Vertical = FONT_JUSTIFYTOP;
    UI_SetPoint(setup.chat_text,
                FRAMEPOINT_TOPLEFT,
                setup.frames.ChatTextArea,
                FRAMEPOINT_TOPLEFT,
                0.004f,
                -0.004f);
    UI_SetPoint(setup.chat_text,
                FRAMEPOINT_BOTTOMRIGHT,
                setup.frames.ChatTextArea,
                FRAMEPOINT_BOTTOMRIGHT,
                -0.014f,
                0.004f);
    return setup.chat_text;
}

void GameSetup_AddChatMessage(cstring_t text, bool own) {
    char buffer[GAME_SETUP_CHAT_LINES * GAME_SETUP_CHAT_LINE];
    size_t used = 0;

    if (setup.skirmish || !text || !text[0]) {
        return;
    }
    if (setup.num_chat_lines >= GAME_SETUP_CHAT_LINES) {
        memmove(setup.chat_lines,
                setup.chat_lines + 1,
                sizeof(setup.chat_lines[0]) * (GAME_SETUP_CHAT_LINES - 1));
        memmove(setup.chat_line_own,
                setup.chat_line_own + 1,
                sizeof(setup.chat_line_own[0]) * (GAME_SETUP_CHAT_LINES - 1));
        setup.num_chat_lines = GAME_SETUP_CHAT_LINES - 1;
    }
    GameSetup_CopyString(setup.chat_lines[setup.num_chat_lines],
                         sizeof(setup.chat_lines[setup.num_chat_lines]),
                         text);
    for (char *p = setup.chat_lines[setup.num_chat_lines]; *p; p++) {
        if (*p == '\r' || *p == '\n') {
            *p = ' ';
        }
    }
    setup.chat_line_own[setup.num_chat_lines] = own;
    setup.num_chat_lines++;

    buffer[0] = '\0';
    FOR_LOOP(i, setup.num_chat_lines) {
        if (i > 0) {
            GameSetup_AppendText(buffer, sizeof(buffer), &used, "\n");
        }
        GameSetup_AppendText(buffer,
                             sizeof(buffer),
                             &used,
                             setup.chat_line_own[i] ? "|cffffffff" : "|cffffcc00");
        GameSetup_AppendText(buffer, sizeof(buffer), &used, setup.chat_lines[i]);
        GameSetup_AppendText(buffer, sizeof(buffer), &used, "|r");
    }
    GameSetup_SetTextIfPresent(GameSetup_EnsureChatText(), "%s", buffer);
}

static void GameSetup_FitSlotRow(PlayerSlot_t *row) {
    if (!row || !row->PlayerSlot) {
        return;
    }

    if (row->DownloadValue) {
        UI_SetHidden(row->DownloadValue, true);
    }
    if (row->NameMenu) {
        UI_SetSize(row->NameMenu, 0.168f, row->NameMenu->Height);
        UI_SetPoint(row->NameMenu, FRAMEPOINT_LEFT, row->PlayerSlot, FRAMEPOINT_LEFT, 0.0f, 0.0f);
    }
    if (row->RaceMenu && row->NameMenu) {
        UI_SetSize(row->RaceMenu, 0.085f, row->RaceMenu->Height);
        UI_SetPoint(row->RaceMenu, FRAMEPOINT_LEFT, row->NameMenu, FRAMEPOINT_RIGHT, 0.0f, 0.0f);
    }
    if (row->TeamButton && row->RaceMenu) {
        UI_SetSize(row->TeamButton, 0.085f, row->TeamButton->Height);
        UI_SetPoint(row->TeamButton, FRAMEPOINT_LEFT, row->RaceMenu, FRAMEPOINT_RIGHT, 0.0f, 0.0f);
    }
    if (row->ColorButton && row->TeamButton) {
        UI_SetSize(row->ColorButton, 0.038f, row->ColorButton->Height);
        UI_SetPoint(row->ColorButton, FRAMEPOINT_LEFT, row->TeamButton, FRAMEPOINT_RIGHT, 0.0f, 0.0f);
    }
}

static void GameSetup_SetupSlotRow(gameSetupSlotRow_t *slot) {
    uint32_t const index = (uint32_t)(slot - setup.slots);

    if (!slot || !slot->frames.PlayerSlot) {
        return;
    }

    GameSetup_FitSlotRow(&slot->frames);
    slot->name_text = GameSetup_FindPopupTitleText(slot->frames.NameMenu);
    slot->race_text = GameSetup_FindPopupTitleText(slot->frames.RaceMenu);

    GameSetup_PositionPopupMenuParts(slot->frames.NameMenu);
    GameSetup_PositionPopupMenuParts(slot->frames.RaceMenu);
    if (slot->frames.NamePopupMenuMenu) {
        UI_MenuClearItems(slot->frames.NamePopupMenuMenu);
        UI_MenuAddItem(slot->frames.NamePopupMenuMenu, "Open", GAME_SETUP_SLOT_OPEN);
        UI_MenuAddItem(slot->frames.NamePopupMenuMenu, "Player", GAME_SETUP_SLOT_HUMAN);
        UI_MenuAddItem(slot->frames.NamePopupMenuMenu, "Computer", GAME_SETUP_SLOT_COMPUTER);
        UI_MenuAddItem(slot->frames.NamePopupMenuMenu, "Closed", GAME_SETUP_SLOT_CLOSED);
        UI_SetOnClick(slot->frames.NamePopupMenuMenu, "menu_game_setup_slot_type %u", (unsigned)index);
        UI_SetHidden(slot->frames.NamePopupMenuMenu, true);
    }
    if (slot->frames.RacePopupMenuMenu) {
        UI_MenuClearItems(slot->frames.RacePopupMenuMenu);
        UI_MenuAddItem(slot->frames.RacePopupMenuMenu, "Random", kPlayerRaceNone);
        UI_MenuAddItem(slot->frames.RacePopupMenuMenu, "Human", kPlayerRaceHuman);
        UI_MenuAddItem(slot->frames.RacePopupMenuMenu, "Orc", kPlayerRaceOrc);
        UI_MenuAddItem(slot->frames.RacePopupMenuMenu, "Undead", kPlayerRaceUndead);
        UI_MenuAddItem(slot->frames.RacePopupMenuMenu, "Night Elf", kPlayerRaceNightElf);
        UI_SetOnClick(slot->frames.RacePopupMenuMenu, "menu_game_setup_slot_race %u", (unsigned)index);
        UI_SetHidden(slot->frames.RacePopupMenuMenu, true);
    }
    UI_SetOnClick(slot->frames.TeamButton, "menu_game_setup_slot_team_next %u", (unsigned)index);
    UI_SetOnClick(slot->frames.ColorButton, "menu_game_setup_slot_color_next %u", (unsigned)index);
}

static void GameSetup_BuildSlotRows(void) {
    frameDef_t *previous = NULL;

    if (!setup.team_container || !setup.slot_template.PlayerSlot || setup.slots[0].frames.PlayerSlot) {
        return;
    }

    FOR_LOOP(i, MAX_PLAYERS) {
        gameSetupSlotRow_t *slot = &setup.slots[i];
        frameDef_t *row;

        row = UI_CloneFrameTree(setup.slot_template.PlayerSlot, setup.team_container);
        if (!row || !PlayerSlot_Bind(&slot->frames, row)) {
            return;
        }
        snprintf(slot->frames.PlayerSlot->Name, sizeof(slot->frames.PlayerSlot->Name), "CreateGamePlayerSlot%u", (unsigned)i);
        UI_SetSize(slot->frames.PlayerSlot, 0.46375f, slot->frames.PlayerSlot->Height > 0.0f ? slot->frames.PlayerSlot->Height : 0.025f);
        if (previous) {
            UI_SetPoint(slot->frames.PlayerSlot, FRAMEPOINT_TOPLEFT, previous, FRAMEPOINT_BOTTOMLEFT, 0.0f, 0.0f);
        } else {
            UI_SetPoint(slot->frames.PlayerSlot,
                        FRAMEPOINT_TOPLEFT,
                        setup.team_container,
                        FRAMEPOINT_TOPLEFT,
                        0.0f,
                        0.0f);
        }
        previous = slot->frames.PlayerSlot;
        GameSetup_SetupSlotRow(slot);
        UI_SetHidden(slot->frames.PlayerSlot, true);
    }
}

static void GameSetup_ClearSlots(void) {
    FOR_LOOP(i, MAX_PLAYERS) {
        if (setup.slots[i].frames.PlayerSlot) {
            UI_SetHidden(setup.slots[i].frames.PlayerSlot, true);
        }
    }
}

static cstring_t GameSetup_RaceName(playerRace_t race) {
    switch (race) {
        case kPlayerRaceHuman: return "Human";
        case kPlayerRaceOrc: return "Orc";
        case kPlayerRaceUndead: return "Undead";
        case kPlayerRaceNightElf: return "Night Elf";
        case kPlayerRaceNone:
        default:
            return "Random";
    }
}

static cstring_t GameSetup_SlotTypeName(gameSetupSlotType_t type, cstring_t human_name) {
    switch (type) {
        case GAME_SETUP_SLOT_HUMAN:
            return human_name && human_name[0] ? human_name : "Player";
        case GAME_SETUP_SLOT_COMPUTER:
            return "Computer";
        case GAME_SETUP_SLOT_CLOSED:
            return "Closed";
        case GAME_SETUP_SLOT_OPEN:
        default:
            return "Open";
    }
}

static void GameSetup_AppendText(string_t out, size_t out_size, size_t *used, cstring_t text) {
    size_t len;

    if (!out || !used || !text || *used >= out_size) {
        return;
    }
    len = strlen(text);
    if (len >= out_size - *used) {
        len = out_size - *used - 1;
    }
    memcpy(out + *used, text, len);
    *used += len;
    out[*used] = '\0';
}

static void GameSetup_AppendQuotedValue(string_t out, size_t out_size, size_t *used, cstring_t value) {
    GameSetup_AppendText(out, out_size, used, "\"");
    for (cstring_t p = value ? value : ""; *p; p++) {
        char ch[2] = { *p, '\0' };

        if (*p == '\n' || *p == '\r') {
            GameSetup_AppendText(out, out_size, used, " ");
            continue;
        }
        if (*p == '"' || *p == '\\') {
            GameSetup_AppendText(out, out_size, used, "\\");
        }
        GameSetup_AppendText(out, out_size, used, ch);
    }
    GameSetup_AppendText(out, out_size, used, "\"");
}

static void GameSetup_AppendMapCommand(string_t out, size_t out_size, size_t *used, cstring_t map_path) {
    GameSetup_AppendText(out, out_size, used, "map ");
    GameSetup_AppendQuotedValue(out, out_size, used, map_path);
    GameSetup_AppendText(out, out_size, used, "\n");
}

static uint32_t GameSetup_LobbySlotCount(void) {
    uint32_t slot_count = 0;

    FOR_LOOP(i, MAX_PLAYERS) {
        if (setup.configs[i].visible) {
            slot_count++;
        }
    }
    return slot_count;
}

static void GameSetup_AppendLobbyConfig(string_t command, size_t command_size, size_t *used) {
    uint32_t slot_count = GameSetup_LobbySlotCount();
    char text[128];

    snprintf(text, sizeof(text), "lobby_config %u %u ",
             (unsigned)LAN_SelectedGameSpeed(),
             (unsigned)slot_count);
    GameSetup_AppendText(command, command_size, used, text);
    GameSetup_AppendQuotedValue(command, command_size, used,
                                setup.map_name[0] ? setup.map_name : setup.map_path);
    GameSetup_AppendText(command, command_size, used, "\n");
}

static void GameSetup_AppendLobbySlot(string_t command, size_t command_size, size_t *used, uint32_t slot) {
    gameSetupSlotConfig_t const *config;
    char text[256];

    if (slot >= MAX_PLAYERS) {
        return;
    }
    config = &setup.configs[slot];
    snprintf(text, sizeof(text),
             "lobby_slot %u %u %u %u %u %u %u ",
             (unsigned)slot,
             (unsigned)(config->visible ? 1 : 0),
             (unsigned)config->map_player,
             (unsigned)config->type,
             (unsigned)config->race,
             (unsigned)config->team,
             (unsigned)config->color);
    GameSetup_AppendText(command, command_size, used, text);
    GameSetup_AppendQuotedValue(command, command_size, used,
                                config->name[0] ? config->name : GameSetup_SlotTypeName(config->type, NULL));
    GameSetup_AppendText(command, command_size, used, "\n");
}

static void GameSetup_PublishSlot(uint32_t slot) {
    char command[512];
    size_t used = 0;

    if (!GameSetup_IsHost() || setup.skirmish || setup.applying_lobby || !setup.map_path[0]) {
        return;
    }
    command[0] = '\0';
    GameSetup_AppendLobbySlot(command, sizeof(command), &used, slot);
    mi.Cmd_ExecuteText(command);
}

static void GameSetup_PublishLobby(void) {
    char command[2048];
    size_t used = 0;
    uint32_t slot_count;

    /* Single-player browsing stays local; the lobby is created by Start (GameSetup_StartGame). */
    if (!GameSetup_IsHost() || setup.skirmish || setup.applying_lobby || !setup.map_path[0]) {
        return;
    }
    command[0] = '\0';
    GameSetup_AppendText(command, sizeof(command), &used, "lobby_prepare ");
    GameSetup_AppendQuotedValue(command, sizeof(command), &used, setup.map_path);
    GameSetup_AppendText(command, sizeof(command), &used, "\n");
    GameSetup_AppendLobbyConfig(command, sizeof(command), &used);
    slot_count = GameSetup_LobbySlotCount();
    FOR_LOOP(i, slot_count) {
        GameSetup_AppendLobbySlot(command, sizeof(command), &used, i);
    }
    mi.Cmd_ExecuteText(command);
}

static void GameSetup_SubmitChat(void) {
    cstring_t text;
    char command[512];
    size_t used = 0;

    if (setup.skirmish || !UI_EditHasFocus(setup.frames.ChatEditBox)) {
        return; /* the solo screen has no lobby yet to talk to */
    }
    text = UI_EditValue(setup.frames.ChatEditBox);
    if (!text || !text[0]) {
        return;
    }

    command[0] = '\0';
    GameSetup_AppendText(command, sizeof(command), &used, "lobby_say ");
    GameSetup_AppendQuotedValue(command, sizeof(command), &used, text);
    GameSetup_AppendText(command, sizeof(command), &used, "\n");
    if (GameSetup_IsHost()) {
        mi.Cmd_ExecuteText(command);
    } else if (mi.ServerCommand) {
        mi.ServerCommand(command);
    }
    UI_SetEditValue(setup.frames.ChatEditBox, "");
    UI_ClearEditFocus();
}

static void GameSetup_ResolveMapString(cstring_t raw, string_t out, uint32_t out_size) {
    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!raw || !raw[0]) {
        return;
    }
    UI_ResolveMapInfoString(&setup.map_info, raw, out, out_size);
    UI_SanitizeMapInfoText(out);
}

static void GameSetup_UseResolvedMapTitle(void) {
    UINAME title;

    if (!setup.have_map_info || !setup.map_info.mapName) {
        return;
    }
    GameSetup_ResolveMapString(setup.map_info.mapName, title, sizeof(title));
    if (title[0]) {
        snprintf(setup.map_name, sizeof(setup.map_name), "%s", title);
    }
}

static void GameSetup_SlotName(mapPlayer_t const *player, bool first_human, string_t out, uint32_t out_size) {
    cstring_t name;

    if (!player) {
        snprintf(out, out_size, "Open");
        return;
    }
    if (player->playerType == kPlayerTypeComputer) {
        snprintf(out, out_size, "Computer");
        return;
    }
    if (player->playerType == kPlayerTypeHuman && first_human) {
        name = mi.Cvar_String("name", "Player");
        snprintf(out, out_size, "%s", name && name[0] ? name : "Player");
        return;
    }
    GameSetup_ResolveMapString(player->playerName, out, out_size);
    if (!out[0]) {
        snprintf(out, out_size, "Open");
    }
}

static uint32_t GameSetup_ForceForPlayer(mapInfo_t const *info, uint32_t player_index) {
    if (!info || !info->teams) {
        return player_index;
    }

    FOR_LOOP(i, info->num_teams) {
        if (info->teams[i].playerMasks & (1u << player_index)) {
            return i;
        }
    }
    return player_index;
}

static bool GameSetup_FixedPlayerSettings(void) {
    return setup.have_map_info &&
           (setup.map_info.flags & fixed_player_setting_for_custom_forces) != 0;
}

static uint32_t GameSetup_VisibleSlotCount(void) {
    uint32_t count = 0;

    FOR_LOOP(i, MAX_PLAYERS) {
        if (setup.configs[i].visible) {
            count++;
        }
    }
    return count;
}

static uint32_t GameSetup_DefaultTeamForSlot(mapInfo_t const *info, uint32_t map_player, uint32_t row_index) {
    if (setup.have_map_info &&
        (setup.map_info.flags & use_custom_forces) != 0 &&
        (setup.map_info.flags & melee_map) == 0) {
        return GameSetup_ForceForPlayer(info, map_player);
    }
    return row_index;
}

static uint32_t GameSetup_SelectableTeamCount(void) {
    uint32_t count = GameSetup_VisibleSlotCount();

    if (count == 0 && setup.have_map_info) {
        count = GameSetup_CountPlayers(&setup.map_info);
    }
    return MAX(1, count);
}

static void GameSetup_DrawSlotConfig(uint32_t row_index) {
    gameSetupSlotRow_t *row;
    gameSetupSlotConfig_t *config;
    char color_path[128];
    char team[32];

    if (row_index >= MAX_PLAYERS) {
        return;
    }
    row = &setup.slots[row_index];
    config = &setup.configs[row_index];
    if (!row->frames.PlayerSlot || !config->visible) {
        if (row->frames.PlayerSlot) {
            UI_SetHidden(row->frames.PlayerSlot, true);
        }
        return;
    }

    snprintf(team, sizeof(team), "Team %u", (unsigned)config->team + 1);
    GameSetup_SetTextIfPresent(row->name_text,
                               "%s",
                               GameSetup_SlotTypeName(config->type, config->name));
    GameSetup_SetTextIfPresent(row->race_text, "%s", GameSetup_RaceName(config->race));
    GameSetup_SetTextIfPresent(row->frames.TeamButtonTitle, "%s", team);
    if (row->frames.ColorButtonValue) {
        snprintf(color_path, sizeof(color_path),
                 "ReplaceableTextures\\TeamColor\\TeamColor%02u.blp",
                 (unsigned)(config->color % 16));
        GameSetup_SetBackdropTexture(row->frames.ColorButtonValue, color_path, false);
    }
    GameSetup_UpdateSlotControlState(row, row_index);
    UI_SetHidden(row->frames.PlayerSlot, false);
}

static void GameSetup_DrawSlotConfigs(void) {
    FOR_LOOP(i, MAX_PLAYERS) {
        GameSetup_DrawSlotConfig(i);
    }
}

static void GameSetup_PopulateSlots(void) {
    uint32_t visible = 0;
    bool first_human = true;

    GameSetup_ClearSlots();
    memset(setup.configs, 0, sizeof(setup.configs));
    if (!setup.have_map_info) {
        return;
    }

    FOR_LOOP(i, MAX_PLAYERS) {
        mapPlayer_t const *player = &setup.map_info.players[i];
        char name[96];
        bool is_first_human;

        if (!player->used ||
            player->playerType == kPlayerTypeNone ||
            player->playerType == kPlayerTypeNeutral) {
            continue;
        }
        if (visible >= MAX_PLAYERS) {
            break;
        }

        is_first_human = player->playerType == kPlayerTypeHuman && first_human;
        if (is_first_human) {
            first_human = false;
        }

        GameSetup_SlotName(player, is_first_human, name, sizeof(name));

        setup.configs[visible].visible = true;
        setup.configs[visible].map_player = i;
        setup.configs[visible].type = player->playerType == kPlayerTypeComputer
            ? GAME_SETUP_SLOT_COMPUTER
            : is_first_human ? GAME_SETUP_SLOT_HUMAN : GAME_SETUP_SLOT_OPEN;
        setup.configs[visible].race = player->playerRace;
        setup.configs[visible].team = GameSetup_DefaultTeamForSlot(&setup.map_info, i, visible);
        setup.configs[visible].color = i;
        GameSetup_CopyString(setup.configs[visible].name, sizeof(setup.configs[visible].name), name);
        visible++;
    }
    GameSetup_DrawSlotConfigs();
}

static void GameSetup_BindMapInfoPane(frameDef_t *container) {
    frameDef_t *root;

    if (setup.map_info_pane.MapInfoPane || !container) {
        return;
    }

    if (!setup.map_info_template.MapInfoPane) {
        mi.Printf("GameSetup_BindMapInfoPane: MapInfoPane missing\n");
        return;
    }

    root = UI_CloneFrameTree(setup.map_info_template.MapInfoPane, container);
    if (!root || !MapInfoPane_Bind(&setup.map_info_pane, root)) {
        return;
    }
    UI_SetPoint(setup.map_info_pane.MapInfoPane, FRAMEPOINT_TOPLEFT, container, FRAMEPOINT_TOPLEFT, 0.0f, 0.0f);
    UI_SetPoint(setup.map_info_pane.MapInfoPane, FRAMEPOINT_BOTTOMRIGHT, container, FRAMEPOINT_BOTTOMRIGHT, 0.0f, 0.0f);
    UI_LayoutMapInfoPane(setup.map_info_pane.MapInfoPane);
}

static uint32_t GameSetup_CountPlayers(mapInfo_t const *info) {
    uint32_t count = 0;

    FOR_LOOP(i, MAX_PLAYERS) {
        if (info && info->players[i].used &&
            info->players[i].playerType != kPlayerTypeNone &&
            info->players[i].playerType != kPlayerTypeNeutral) {
            count++;
        }
    }
    return count;
}

static void GameSetup_UpdateMapInfo(void) {
    char value[512];
    cstring_t tileset;

    if (!setup.have_map_info) {
        if (setup.map_info_pane.MinimapImage) {
            UI_SetHidden(setup.map_info_pane.MinimapImage, true);
        }
        GameSetup_SetTextIfPresent(setup.map_info_pane.MaxPlayersValue, " ");
        GameSetup_SetTextIfPresent(setup.map_info_pane.MapNameValue, "%s", setup.map_name[0] ? setup.map_name : " ");
        if (setup.skirmish) {
            /* A folder row in the map list: the original leaves the values empty. */
            GameSetup_SetTextIfPresent(setup.map_info_pane.SuggestedPlayersValue, " ");
            GameSetup_SetTextIfPresent(setup.map_info_pane.MapSizeValue, " ");
            GameSetup_SetTextIfPresent(setup.map_info_pane.MapTilesetValue, " ");
            GameSetup_SetTextIfPresent(setup.map_info_pane.MapDescValue, " ");
            return;
        }
        GameSetup_SetTextIfPresent(setup.map_info_pane.SuggestedPlayersValue, "%s", UI_GetString("UNKNOWNMAP_SUGGESTEDPLAYERS"));
        GameSetup_SetTextIfPresent(setup.map_info_pane.MapSizeValue, "%s", UI_GetString("UNKNOWNMAP_MAPSIZE"));
        GameSetup_SetTextIfPresent(setup.map_info_pane.MapTilesetValue, "%s", UI_GetString("UNKNOWNMAP_TILESET"));
        GameSetup_SetTextIfPresent(setup.map_info_pane.MapDescValue, "%s", UI_GetString("UNKNOWNMAP_DESCRIPTION"));
        return;
    }

    GameSetup_SetTextIfPresent(setup.map_info_pane.MaxPlayersValue, "%u", (unsigned)GameSetup_CountPlayers(&setup.map_info));
    GameSetup_SetTextIfPresent(setup.map_info_pane.MapNameValue, "%s", setup.map_name[0] ? setup.map_name : setup.map_path);

    UI_ResolveMapInfoString(&setup.map_info,
                                  setup.map_info.playersRecommended,
                                  value,
                                  sizeof(value));
    UI_SanitizeMapInfoText(value);
    GameSetup_SetTextIfPresent(setup.map_info_pane.SuggestedPlayersValue, "%s", value);

    GameSetup_SetTextIfPresent(setup.map_info_pane.MapSizeValue,
                               "%s",
                               UI_MapSizeName(setup.map_info.playableArea.width,
                                                    setup.map_info.playableArea.height));

    tileset = UI_MapTilesetName((uint8_t)setup.map_info.mainGroundType);
    GameSetup_SetTextIfPresent(setup.map_info_pane.MapTilesetValue, "%s", tileset ? tileset : UI_GetString("UNKNOWNMAP_TILESET"));

    UI_ResolveMapInfoString(&setup.map_info,
                                  setup.map_info.mapDescription,
                                  value,
                                  sizeof(value));
    UI_SanitizeMapInfoText(value);
    GameSetup_SetTextIfPresent(setup.map_info_pane.MapDescValue, "%s", value[0] ? value : UI_GetString("UNKNOWNMAP_DESCRIPTION"));

    if (setup.map_info_pane.MinimapImage) {
        PATHSTR preview;

        if (UI_FindMapPreviewTexture(setup.map_path, preview, sizeof(preview))) {
            UI_SetTexture(setup.map_info_pane.MinimapImage, preview, false);
            UI_SetHidden(setup.map_info_pane.MinimapImage, false);
        } else {
            UI_SetHidden(setup.map_info_pane.MinimapImage, true);
        }
    }
}

static void GameSetup_LoadSelectedMap(void) {
    cstring_t selected_path = LAN_SelectedMapPath();
    cstring_t selected_name = LAN_SelectedMapName();
    cstring_t debug_path = NULL;

    if (setup.have_map_info) {
        UI_FreeMapInfo(&setup.map_info);
        setup.have_map_info = false;
    }
    setup.map_path[0] = '\0';
    setup.map_name[0] = '\0';

    if (selected_path) {
        snprintf(setup.map_path, sizeof(setup.map_path), "%s", selected_path);
    }
    if (selected_name) {
        snprintf(setup.map_name, sizeof(setup.map_name), "%s", selected_name);
    }

    if (!setup.map_path[0] && mi.Cvar_String) {
        debug_path = mi.Cvar_String("ui_game_setup_map", "");
        if (debug_path && debug_path[0]) {
            snprintf(setup.map_path, sizeof(setup.map_path), "%s", debug_path);
            snprintf(setup.map_name, sizeof(setup.map_name), "%s", GameSetup_BaseName(debug_path));
        }
    }

    if (setup.map_path[0]) {
        setup.have_map_info = UI_ReadMapInfo(setup.map_path, &setup.map_info);
        GameSetup_UseResolvedMapTitle();
    }
}

void GameSetup_LoadMap(cstring_t map_path) {
    if (!map_path || !map_path[0]) {
        return;
    }

    if (setup.have_map_info) {
        UI_FreeMapInfo(&setup.map_info);
        setup.have_map_info = false;
    }
    snprintf(setup.map_path, sizeof(setup.map_path), "%s", map_path);
    snprintf(setup.map_name, sizeof(setup.map_name), "%s", GameSetup_BaseName(map_path));
    setup.have_map_info = UI_ReadMapInfo(setup.map_path, &setup.map_info);
    GameSetup_UseResolvedMapTitle();
    GameSetup_SetTextIfPresent(setup.game_name, "%s", setup.map_name[0] ? setup.map_name : "Local Game");
    GameSetup_UpdateMapInfo();
    GameSetup_PopulateSlots();
    GameSetup_PublishLobby();
}

/* Skirmish.fdf geometry of the original single-player custom-game screen. */
static void GameSetup_EnsureSkirmishFrames(void) {
    frameDef_t const *text_template;

    if (!setup.list_box.MapListBox && setup.list_template.MapListBox) {
        frameDef_t *root = UI_CloneFrameTree(setup.list_template.MapListBox, setup.root);

        if (root && MapListBox_Bind(&setup.list_box, root)) {
            UI_SetPoint(setup.list_box.MapListBox, FRAMEPOINT_TOPLEFT, setup.root, FRAMEPOINT_TOPLEFT,
                        0.163125f, -0.019375f);
            UI_SetSize(setup.list_box.MapListBox, 0.31675f, 0.13375f);
            UI_BindMapList(setup.list_box.MapListBox, LAN_MapListState(), NULL, 5, "menu_lan_select %u");
        }
    }
    if (!setup.settings_label) {
        setup.settings_label = UI_Spawn(FT_TEXT, setup.root);
        if (setup.settings_label) {
            snprintf(setup.settings_label->Name, sizeof(setup.settings_label->Name), "GameSetupSettingsLabel");
            text_template = UI_FindFrame("StandardInfoTextTemplate");
            if (text_template) {
                setup.settings_label->DecorateFileNames = text_template->DecorateFileNames;
                setup.settings_label->Font = text_template->Font;
            }
            if (!setup.settings_label->Font.Name[0]) {
                snprintf(setup.settings_label->Font.Name, sizeof(setup.settings_label->Font.Name), "MasterFont");
            }
            if (setup.settings_label->Font.Size <= 0.0f) {
                setup.settings_label->Font.Size = 0.011f;
            }
            setup.settings_label->Font.Color = COLOR32_WHITE;
            setup.settings_label->Font.Justification.Horizontal = FONT_JUSTIFYLEFT;
            setup.settings_label->Font.Justification.Vertical = FONT_JUSTIFYTOP;
            UI_SetSize(setup.settings_label, 0.14f, 0.02f);
            UI_SetPoint(setup.settings_label, FRAMEPOINT_TOPLEFT, setup.root, FRAMEPOINT_TOPLEFT,
                        0.020625f, -0.03125f);
            UI_SetText(setup.settings_label, "%s", UI_GetString("GAME_SETTINGS"));
        }
    }
}

/* The same screen serves the LAN lobby (slots and chat) and the single-player custom game (map list and slots). */
static void GameSetup_ApplyLayout(void) {
    bool const skirmish = setup.skirmish;
    frameDef_t *team = setup.frames.TeamSetupContainer;

    if (skirmish) {
        GameSetup_EnsureSkirmishFrames();
    }
    if (team) {
        if (skirmish) {
            team->Points.y[FPP_MIN].used = false;
            UI_SetPoint(team, FRAMEPOINT_BOTTOMLEFT, setup.root, FRAMEPOINT_BOTTOMLEFT, 0.015f, 0.0225f);
        } else {
            team->Points.y[FPP_MAX].used = false;
            UI_SetPoint(team, FRAMEPOINT_TOPLEFT, setup.root, FRAMEPOINT_TOPLEFT, 0.015f, -0.031875f);
        }
        UI_SetSize(team, 0.46375f, 0.39f);
    }
    /* Skirmish.fdf gives the info pane 0.2875 of height (with the description); the lobby keeps it compact. */
    if (setup.frames.MapInfoPaneContainer) {
        UI_SetSize(setup.frames.MapInfoPaneContainer, 0.234375f, skirmish ? 0.2875f : 0.225f);
        if (setup.map_info_pane.MapInfoPane) {
            UI_LayoutMapInfoPane(setup.map_info_pane.MapInfoPane);
        }
    }
    UI_SetHidden(setup.list_box.MapListBox, !skirmish);
    UI_SetHidden(setup.settings_label, !skirmish);
    UI_SetHidden(setup.frames.ChatTextArea, skirmish);
    UI_SetHidden(setup.frames.ChatEditBox, skirmish);
    UI_SetHidden(setup.frames.ChatScrollBar, skirmish);
    UI_SetHidden(setup.frames.GameNameLabel, skirmish);
    UI_SetHidden(setup.frames.GameNameValue, skirmish);
}

/* The map list selection moved: reload the map, its slots and its info. */
void GameSetup_MapSelectionChanged(void) {
    cstring_t selected;

    if (!setup.ready || !setup.skirmish || UI_GetCurrentScreen() != &gameSetupScreen) {
        return;
    }
    selected = LAN_SelectedMapPath();
    if (!strcmp(selected ? selected : "", setup.map_path)) {
        return; /* same map (or still no map): keep the edited slots */
    }
    GameSetup_LoadSelectedMap();
    GameSetup_SetTextIfPresent(setup.game_name, "%s", setup.map_name[0] ? setup.map_name : "Local Game");
    GameSetup_UpdateMapInfo();
    GameSetup_PopulateSlots();
    GameSetup_UpdateStartButton();
    GameSetup_PublishLobby();
}

static void GameSetup_BuildFrames(void) {
    setup.ready = false;
    setup.root = setup.frames.GameChatroom;
    if (!setup.root) {
        mi.Printf("GameSetup_BuildFrames: GameChatroom missing\n");
        return;
    }
    UI_SetAllPoints(setup.root);

    setup.game_name = setup.frames.GameNameValue;
    setup.start_button = setup.frames.StartGameButton;
    setup.cancel_button = setup.frames.CancelButton;
    setup.team_container = setup.frames.TeamSetupContainer;

    GameSetup_BuildSlotRows();
    GameSetup_BindMapInfoPane(setup.frames.MapInfoPaneContainer);

    GameSetup_EnsureChatText();
    GameSetup_UpdateStartButton();
    UI_SetOnClick(setup.cancel_button, "menu_startserver");
    setup.ready = true;
}

static void GameSetup_Init(void) {
    mi.Printf("GameSetup_Init\n");
    if (!setup.root) {
        GameSetup_BuildFrames();
    }
    if (!setup.ready) {
        return;
    }
    setup.skirmish = LAN_IsSinglePlayerCreate();
    GameSetup_ApplyLayout();
    UI_SetOnClick(setup.cancel_button, GameSetup_IsLanGuest() ? "menu_lobby_leave" : setup.skirmish ? "menu_game" : "menu_startserver");
    GameSetup_LoadSelectedMap();
    GameSetup_SetTextIfPresent(setup.game_name, "%s", setup.map_name[0] ? setup.map_name : "Local Game");
    GameSetup_UpdateMapInfo();
    GameSetup_PopulateSlots();
    GameSetup_UpdateStartButton();
    GameSetup_PublishLobby();
}

static void GameSetup_Shutdown(void) {
    /* A guest leaving the lobby must not stay a guest for late lobby packets. */
    if (setup.ready && !setup.skirmish && !GameSetup_IsHost() && mi.Cvar_Set) {
        mi.Cvar_Set("connect", "");
    }
}

static void GameSetup_Refresh(int msec) {
    if (setup.skirmish) LAN_AnimateMapList(msec);
    GameSetup_UpdateStartButton();
    if (!strcmp(mi.Cvar_String("online_mode", "0"), "1") && mi.Online_Status)
        GameSetup_SetTextIfPresent(setup.game_name, "%s", mi.Online_Status());
}

static void GameSetup_Draw(void) {
    if (!setup.ready) {
        return;
    }

    UI_DrawFrame(setup.root);
}

static void GameSetup_KeyEvent(int key, bool down) {
    if (!down) {
        return;
    }
    if (setup.skirmish && LAN_MapListKeyEvent(key)) {
        return;
    }
    if (key == 27) { /* Escape leaves the screen, like the Cancel button (the LAN lobby returns to the LAN menu) */
        bool const internet = !strcmp(mi.Cvar_String("online_mode", "0"), "1");

        mi.Cmd_ExecuteText(GameSetup_IsLanGuest() ? "menu_lobby_leave\n" : setup.skirmish ? "menu_game\n" : internet ? "menu_online\n" : "menu_multiplayer\n");
        return;
    }
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
        GameSetup_SubmitChat();
    }
}

bool GameSetup_StartGame(void) {
    char command[8192];
    uint32_t slot_count;
    size_t used = 0;

    if (!GameSetup_CanStart() || !setup.map_path[0]) {
        return false;
    }
    if (setup.skirmish && !setup.have_map_info) {
        /* Nothing can undo a lobby once `map` fails, so do not create one for a map that cannot be read. */
        mi.Printf("GameSetup_StartGame: cannot read %s\n", setup.map_path);
        return false;
    }
    command[0] = '\0';
    if (setup.skirmish) {
        /* The lobby does not exist yet: create it first, then configure it, then start the map. */
        GameSetup_AppendText(command, sizeof(command), &used, "lobby_start_local ");
        GameSetup_AppendQuotedValue(command, sizeof(command), &used, setup.map_path);
        GameSetup_AppendText(command, sizeof(command), &used, "\n");
    }
    slot_count = GameSetup_LobbySlotCount();
    GameSetup_AppendLobbyConfig(command, sizeof(command), &used);
    FOR_LOOP(i, slot_count) {
        GameSetup_AppendLobbySlot(command, sizeof(command), &used, i);
    }
    GameSetup_AppendMapCommand(command, sizeof(command), &used, setup.map_path);
    mi.Cmd_ExecuteText(command);
    return true;
}

void GameSetup_SetSlotType(uint32_t slot, uint32_t value) {
    if (!GameSetup_IsHost()) {
        return;
    }
    if (slot >= MAX_PLAYERS || !setup.configs[slot].visible) {
        return;
    }
    if (value > GAME_SETUP_SLOT_CLOSED) {
        return;
    }
    setup.configs[slot].type = (gameSetupSlotType_t)value;
    if (setup.configs[slot].type == GAME_SETUP_SLOT_HUMAN && !setup.configs[slot].name[0]) {
        snprintf(setup.configs[slot].name, sizeof(setup.configs[slot].name), "Player");
    }
    GameSetup_DrawSlotConfig(slot);
    GameSetup_PublishSlot(slot);
}

void GameSetup_SetSlotRace(uint32_t slot, uint32_t value) {
    bool const host = GameSetup_IsHost();
    bool const local_guest = GameSetup_IsLanGuest() && slot == setup.local_slot;

    if (!host && !local_guest) {
        return;
    }
    if (slot >= MAX_PLAYERS || !setup.configs[slot].visible || value > kPlayerRaceNightElf) {
        return;
    }
    setup.configs[slot].race = (playerRace_t)value;
    GameSetup_DrawSlotConfig(slot);
    if (host) {
        GameSetup_PublishSlot(slot);
    } else if (mi.ServerCommand) {
        char command[32];
        snprintf(command, sizeof(command), "lobby_race %u\n", value);
        mi.ServerCommand(command);
    }
}

void GameSetup_CycleSlotTeam(uint32_t slot) {
    uint32_t max_teams;

    if (!GameSetup_IsHost() ||
        slot >= MAX_PLAYERS ||
        !setup.configs[slot].visible ||
        GameSetup_FixedPlayerSettings()) {
        return;
    }
    max_teams = GameSetup_SelectableTeamCount();
    setup.configs[slot].team = (setup.configs[slot].team + 1) % max_teams;
    GameSetup_DrawSlotConfig(slot);
    GameSetup_PublishSlot(slot);
}

void GameSetup_CycleSlotColor(uint32_t slot) {
    if (!GameSetup_IsHost() ||
        slot >= MAX_PLAYERS ||
        !setup.configs[slot].visible ||
        GameSetup_FixedPlayerSettings()) {
        return;
    }
    setup.configs[slot].color = (setup.configs[slot].color + 1) % 16;
    GameSetup_DrawSlotConfig(slot);
    GameSetup_PublishSlot(slot);
}

void GameSetup_UpdateLobbySetup(lobbyState_t const *state) {
    bool changed_map;

    if (!state || !state->active || !state->map_path[0]) {
        return;
    }
    if (setup.skirmish) {
        return; /* the solo screen owns its choices; Start publishes them, so no echo can apply */
    }
    setup.local_slot = state->local_slot;
    changed_map = strcmp(setup.map_path, state->map_path) != 0;
    setup.applying_lobby = true;
    if (changed_map || !setup.ready) {
        GameSetup_LoadMap(state->map_path);
    }
    snprintf(setup.map_path, sizeof(setup.map_path), "%s", state->map_path);
    strlcpy(setup.map_name,
            state->map_name[0] ? state->map_name : GameSetup_BaseName(state->map_path),
            sizeof(setup.map_name));
    GameSetup_SetTextIfPresent(setup.game_name, "%s", setup.map_name[0] ? setup.map_name : "Local Game");
    memset(setup.configs, 0, sizeof(setup.configs));
    FOR_LOOP(i, state->slot_count) {
        lobbySlot_t const *slot = &state->slots[i];

        setup.configs[i].visible = slot->visible;
        setup.configs[i].map_player = slot->map_player;
        setup.configs[i].type = (gameSetupSlotType_t)slot->type;
        setup.configs[i].race = slot->race;
        setup.configs[i].team = slot->team;
        setup.configs[i].color = slot->color;
        GameSetup_CopyString(setup.configs[i].name, sizeof(setup.configs[i].name), slot->name);
    }
    GameSetup_UpdateMapInfo();
    GameSetup_DrawSlotConfigs();
    GameSetup_UpdateStartButton();
    setup.applying_lobby = false;
}

uiScreen_t gameSetupScreen = {
    .name = "game-setup",
    .left = setup_lf,
    .glue = { .panel = UI_GLUE_MULTIPLAYER_PRE_GAME_CHAT },
    .load = GameSetup_LoadScreen,
    .init = GameSetup_Init,
    .shutdown = GameSetup_Shutdown,
    .refresh = GameSetup_Refresh,
    .draw = GameSetup_Draw,
    .key_event = GameSetup_KeyEvent,
};
