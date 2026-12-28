#include <ctype.h>
#include <stdarg.h>
#include <string.h>

#include "client.h"

#include <SDL2/SDL.h>

#define CON_INPUT_LEN 256
#define CON_HISTORY 32
#define CON_BASE_WIDTH 640.0f
#define CON_BASE_HEIGHT 480.0f
#define CON_LINE_HEIGHT 8.0f
#define CON_MARGIN 8.0f

typedef struct  {
    char msg[MAX_CONSOLE_MESSAGE_LEN];
} consoleMessage_t;

static consoleMessage_t messages[MAX_CONSOLE_MESSAGES] = { 0 };
static uint32_t current_message = 0;

static char con_input[CON_INPUT_LEN];
static uint32_t con_cursor;
static char con_history[CON_HISTORY][CON_INPUT_LEN];
static uint32_t con_history_count;
static uint32_t con_history_pos;
static uint32_t con_cycle_input_index;
static keydest_t con_prev_key_dest = key_game;

static void CON_PrintCvarResult(cstring_t command);
static void CON_CompleteInput(void);

/* Whole atlas-pixel multiples replace fractional scaling (2x, not 2.25x, at 1080p). */
static float CON_ScaleForWindow(size2_t window) {
    return MAX(1.0f, floorf(MIN(window.width / CON_BASE_WIDTH, window.height / CON_BASE_HEIGHT)));
}

static void CON_DrawChar(float x, float y, int c, float scale) {
    re.DrawCharScaled(x, y, c, scale);
}

static void CON_DrawString(float x, float y, cstring_t string, float scale) {
    if (!string) {
        return;
    }
    for (uint32_t i = 0; string[i]; i++) {
        CON_DrawChar(x + i * CON_LINE_HEIGHT * scale, y, (uint8_t)string[i], scale);
    }
}

static void CON_DrawAltString(float x, float y, cstring_t string, float scale) {
    if (!string) {
        return;
    }
    for (uint32_t i = 0; string[i]; i++) {
        CON_DrawChar(x + i * CON_LINE_HEIGHT * scale, y, ((uint8_t)string[i]) + 128, scale);
    }
}

static void CON_ClearInput(void) {
    con_input[0] = '\0';
    con_cursor = 0;
    con_history_pos = con_history_count;
}

static void CON_AddHistory(cstring_t text) {
    if (!text || !*text) {
        return;
    }
    snprintf(con_history[con_history_count % CON_HISTORY],
             sizeof(con_history[0]),
             "%s",
             text);
    con_history_count++;
    con_history_pos = con_history_count;
}

static void CON_SetInput(cstring_t text) {
    snprintf(con_input, sizeof(con_input), "%s", text ? text : "");
    con_cursor = (uint32_t)strlen(con_input);
}

/* Game configs may provide a semicolon-separated cycle list for Start+A. */
void CON_CycleInput(cstring_t cvar) {
    cstring_t list;
    cstring_t segment;
    uint32_t count = 0, selected, total;
    char command[CON_INPUT_LEN] = "";

    if (cls.key_dest != key_console) return;
    list = cvar ? Cvar_String(cvar, "") : "";
    if (!list || !*list) {
        con_cycle_input_index = 0;
        CON_ClearInput();
        return;
    }
    for (segment = list; ; ) {
        cstring_t end = strchr(segment, ';');
        cstring_t trimmed = segment;
        size_t length = end ? (size_t)(end - segment) : strlen(segment);
        while (length && isspace((unsigned char)*trimmed)) trimmed++, length--;
        while (length && isspace((unsigned char)trimmed[length - 1])) length--;
        if (length) count++;
        if (!end) break;
        segment = end + 1;
    }
    if (!count) {
        con_cycle_input_index = 0;
        CON_ClearInput();
        return;
    }
    total = count;
    selected = con_cycle_input_index % total;
    count = 0;
    for (segment = list; ; ) {
        cstring_t end = strchr(segment, ';');
        cstring_t trimmed = segment;
        size_t length = end ? (size_t)(end - segment) : strlen(segment);
        while (length && isspace((unsigned char)*trimmed)) trimmed++, length--;
        while (length && isspace((unsigned char)trimmed[length - 1])) length--;
        if (length) {
            if (count++ == selected) {
                size_t const copy = MIN(length, sizeof(command) - 1);
                memcpy(command, trimmed, copy);
                command[copy] = '\0';
                break;
            }
        }
        if (!end) break;
        segment = end + 1;
    }
    con_cycle_input_index = (selected + 1) % total;
    CON_SetInput(command);
}

#ifdef BZ_TESTS
#include "shared/test.h"
TEST(client_console, gamepad_cycle_replaces_console_input_and_wraps) {
    keydest_t const saved_dest = cls.key_dest;
    uint32_t const saved_index = con_cycle_input_index;
    uint32_t const saved_cursor = con_cursor;
    char saved_input[CON_INPUT_LEN];
    char saved_cycle[CON_INPUT_LEN];
    cstring_t old_cycle = Cvar_String("cl_gamepad_start_a_cycle", "");

    strlcpy(saved_input, con_input, sizeof(saved_input));
    strlcpy(saved_cycle, old_cycle ? old_cycle : "", sizeof(saved_cycle));
    Cvar_Set("cl_gamepad_start_a_cycle", "first command; second command ;third");
    cls.key_dest = key_console;
    CON_SetInput("typed text to replace");

    CON_CycleInput("cl_gamepad_start_a_cycle");
    T_STREQ(con_input, "first command");
    T_EQ(con_cursor, strlen(con_input));
    CON_CycleInput("cl_gamepad_start_a_cycle");
    T_STREQ(con_input, "second command");
    CON_CycleInput("cl_gamepad_start_a_cycle");
    T_STREQ(con_input, "third");
    CON_CycleInput("cl_gamepad_start_a_cycle");
    T_STREQ(con_input, "first command");

    cls.key_dest = key_game;
    CON_SetInput("leave this untouched");
    CON_CycleInput("cl_gamepad_start_a_cycle");
    T_STREQ(con_input, "leave this untouched");

    Cvar_Set("cl_gamepad_start_a_cycle", saved_cycle);
    cls.key_dest = saved_dest;
    con_cycle_input_index = saved_index;
    CON_SetInput(saved_input);
    con_cursor = MIN(saved_cursor, (uint32_t)strlen(con_input));
}

TEST(client_console, gamepad_submit_input_executes_only_when_console_is_open) {
    keydest_t const saved_dest = cls.key_dest;
    uint32_t const saved_cursor = con_cursor;
    char saved_input[CON_INPUT_LEN];
    cstring_t old_value = Cvar_String("cl_gamepad_console_submit_test", "0");
    char saved_value[16];

    strlcpy(saved_input, con_input, sizeof(saved_input));
    strlcpy(saved_value, old_value ? old_value : "0", sizeof(saved_value));
    Cvar_Set("cl_gamepad_console_submit_test", "0");
    CON_SetInput("set cl_gamepad_console_submit_test 1");
    cls.key_dest = key_game;
    CON_SubmitInput();
    T_STREQ(Cvar_String("cl_gamepad_console_submit_test", ""), "0");
    T_STREQ(con_input, "set cl_gamepad_console_submit_test 1");

    cls.key_dest = key_console;
    CON_SubmitInput();
    T_STREQ(Cvar_String("cl_gamepad_console_submit_test", ""), "1");
    T_STREQ(con_input, "");

    Cvar_Set("cl_gamepad_console_submit_test", saved_value);
    cls.key_dest = saved_dest;
    CON_SetInput(saved_input);
    con_cursor = MIN(saved_cursor, (uint32_t)strlen(con_input));
}
#endif

void CON_printf(cstring_t fmt, ...) {
    consoleMessage_t *msg = &messages[current_message++ % MAX_CONSOLE_MESSAGES];
    va_list argptr;

    va_start(argptr,fmt);
    vsnprintf(msg->msg, sizeof(msg->msg), fmt, argptr);
    va_end(argptr);
}

static void CON_DrawFull(void) {
    size2_t window = re.GetWindowSize();
    rect_t scene = re.GetUISceneRect();
    float scale = CON_ScaleForWindow(window);
    float line_height = CON_LINE_HEIGHT * scale;
    float margin = CON_MARGIN * scale;
    float height = MAX(window.height / 2.0f, 120.0f * scale);
    float scene_height, scene_line;
    uint32_t rows = (uint32_t)(height / line_height);
    uint32_t max_lines = rows > 4 ? rows - 4 : 1;
    uint32_t count = MIN(current_message, MAX_CONSOLE_MESSAGES);
    uint32_t first;
    float y = margin + line_height;
    char prompt[CON_INPUT_LEN + 8];

    if (window.height <= 0.0f || scene.w <= 0.0f || scene.h <= 0.0f) return;
    scene_height = scene.h * (height / window.height);
    scene_line = scene.h * (2.0f * scale / window.height);

    /* DrawCharScaled uses window pixels; DrawFill uses authored UI-scene
     * coordinates. Convert the panel dimensions so tall windows do not pass
     * pixel heights larger than the scene and cover the whole screen. */
    re.DrawFill(&(rect_t){ scene.x, scene.y, scene.w, scene_height }, (color32_t){ 0, 0, 0, 220 });
    re.DrawFill(&(rect_t){ scene.x, scene.y + scene_height - scene_line, scene.w, scene_line },
                (color32_t){ 180, 160, 80, 220 });

    CON_DrawAltString(margin, margin, "OpenWarcraft3 Console", scale);

    first = count > max_lines ? count - max_lines : 0;
    for (uint32_t n = first; n < count; n++) {
        uint32_t i = n % MAX_CONSOLE_MESSAGES;

        if (*messages[i].msg) {
            CON_DrawString(margin, y, messages[i].msg, scale);
        }
        y += line_height;
    }

    snprintf(prompt, sizeof(prompt), "]%s", con_input);
    if ((cl.time / 350) & 1) {
        size_t len = strlen(prompt);
        if (len + 1 < sizeof(prompt)) {
            memmove(prompt + con_cursor + 2,
                    prompt + con_cursor + 1,
                    len - con_cursor);
            prompt[con_cursor + 1] = '_';
        }
    }
    CON_DrawString(margin, height - line_height - margin, prompt, scale);
}

void CON_DrawConsole(void) {
    if (cls.key_dest == key_console) {
        CON_DrawFull();
    }
}

void CON_ToggleConsole(void) {
    if (cls.key_dest == key_console) {
        cls.key_dest = con_prev_key_dest;
        if (cls.key_dest == key_game) {
            /* A transient gameplay edit box can remain focused while the
             * console is temporarily open. Restore its SDL text-input owner
             * instead of unconditionally disabling text delivery. */
            CL_SetTransientTextInput(CL_WindowTextInputActive());
        } else {
            SDL_StartTextInput();
        }
        CON_ClearInput();
        return;
    }

    con_prev_key_dest = cls.key_dest;
    cls.key_dest = key_console;
    SDL_StartTextInput();
    CON_ClearInput();
}

/* While the console is open, a change of input owner (a disconnect run from the console) changes where the console
 * returns to instead of closing it under the user. Returns false when the console is closed. */
bool CON_SetReturnKeyDest(keydest_t dest) {
    if (cls.key_dest != key_console) return false;
    con_prev_key_dest = dest;
    return true;
}

static void CON_ToggleConsole_f(void) {
    CON_ToggleConsole();
}

static void CON_Clear_f(void) {
    memset(messages, 0, sizeof(messages));
    current_message = 0;
}

void CON_TextInput(cstring_t text) {
    size_t input_len;
    size_t text_len;

    if (cls.key_dest != key_console || !text || !*text) {
        return;
    }
    if ((!strcmp(text, "`") || !strcmp(text, "~"))) {
        return;
    }

    input_len = strlen(con_input);
    text_len = strlen(text);
    if (input_len + text_len >= sizeof(con_input)) {
        text_len = sizeof(con_input) - input_len - 1;
    }
    if (!text_len) {
        return;
    }

    memmove(con_input + con_cursor + text_len,
            con_input + con_cursor,
            input_len - con_cursor + 1);
    memcpy(con_input + con_cursor, text, text_len);
    con_cursor += (uint32_t)text_len;
}

static void CON_Submit(void) {
    char command[CON_INPUT_LEN];

    if (!con_input[0]) {
        return;
    }
    snprintf(command, sizeof(command), "%s", con_input);
    CON_printf("]%s", con_input);
    CON_AddHistory(con_input);
    Cbuf_AddText(con_input);
    Cbuf_AddText("\n");
    CON_ClearInput();
    Cbuf_Execute();
    CON_PrintCvarResult(command);
}

void CON_SubmitInput(void) {
    if (cls.key_dest == key_console) CON_Submit();
}

static void CON_History(int dir) {
    uint32_t count = MIN(con_history_count, CON_HISTORY);
    uint32_t first = con_history_count - count;

    if (!count) {
        return;
    }

    if (dir < 0) {
        if (con_history_pos > first) {
            con_history_pos--;
        }
    } else if (con_history_pos < con_history_count) {
        con_history_pos++;
    }

    if (con_history_pos >= con_history_count) {
        CON_ClearInput();
    } else {
        CON_SetInput(con_history[con_history_pos % CON_HISTORY]);
    }
}

static void CON_FirstToken(cstring_t text, string_t token, size_t token_size, cstring_t *rest) {
    size_t len = 0;

    if (token_size > 0) {
        token[0] = '\0';
    }
    while (text && *text && isspace((unsigned char)*text)) {
        text++;
    }
    while (text && *text && !isspace((unsigned char)*text) && len + 1 < token_size) {
        token[len++] = *text++;
    }
    if (token_size > 0) {
        token[len] = '\0';
    }
    while (text && *text && isspace((unsigned char)*text)) {
        text++;
    }
    if (rest) {
        *rest = text;
    }
}

static void CON_PrintCvarResult(cstring_t command) {
    char token[64];
    char name[64];
    cstring_t rest;
    cstring_t value;

    CON_FirstToken(command, token, sizeof(token), &rest);
    if (!token[0]) {
        return;
    }

    if (!strcmp(token, "set") || !strcmp(token, "seta")) {
        CON_FirstToken(rest, name, sizeof(name), NULL);
        if (!name[0]) {
            return;
        }
        value = Cvar_String(name, NULL);
        if (value) {
            CON_printf("\"%s\" is \"%s\"", name, value);
        }
        return;
    }

    value = Cvar_String(token, NULL);
    if (value) {
        CON_printf("\"%s\" is \"%s\"", token, value);
    }
}

typedef struct {
    cstring_t partial;
} conCompletePrint_t;

static bool CON_CompleteNameMatches(cstring_t name, cstring_t partial) {
    size_t len;

    if (!name || !partial) {
        return false;
    }
    len = strlen(partial);
    return !strncasecmp(name, partial, len);
}

static void CON_PrintCompleteMatch(cstring_t name, void *userData) {
    conCompletePrint_t *print = userData;

    if (print && CON_CompleteNameMatches(name, print->partial)) {
        CON_printf("%s", name);
    }
}

static void CON_CompleteReplace(uint32_t start, uint32_t end, cstring_t text, bool add_space) {
    char completed[CON_INPUT_LEN];
    size_t position, inserted, inserted_space = 0, available, suffix;

    if (!text || !*text || start > end || end > strlen(con_input)) {
        return;
    }
    position = MIN((size_t)start, sizeof(completed) - 1);
    memcpy(completed, con_input, position);
    available = sizeof(completed) - 1 - position;
    inserted = MIN(strlen(text), available);
    memcpy(completed + position, text, inserted);
    position += inserted;
    if (add_space && position < sizeof(completed) - 1) {
        completed[position++] = ' ';
        inserted_space = 1;
    }
    suffix = MIN(strlen(con_input + end), sizeof(completed) - 1 - position);
    memcpy(completed + position, con_input + end, suffix);
    position += suffix;
    completed[position] = '\0';
    CON_SetInput(completed);
    con_cursor = start + (uint32_t)inserted + (uint32_t)inserted_space;
}

static void CON_CompleteInput(void) {
    char partial[CON_INPUT_LEN];
    char completed[CON_INPUT_LEN];
    uint32_t start = 0;
    uint32_t end = con_cursor;
    int matches;
    bool cvar = false;

    while (con_input[start] && isspace((unsigned char)con_input[start]) && start < end) {
        start++;
    }
    for (uint32_t i = start; i < end; i++) {
        if (isspace((unsigned char)con_input[i])) {
            return;
        }
    }
    if (end < start || end - start >= sizeof(partial)) {
        return;
    }
    memcpy(partial, con_input + start, end - start);
    partial[end - start] = '\0';

    matches = Cmd_CompleteCommand(partial, completed, sizeof(completed), false);
    if (!matches) {
        matches = Cvar_CompleteVariable(partial, completed, sizeof(completed), false);
        cvar = true;
    }
    if (!matches) {
        return;
    }
    if (matches > 1) {
        conCompletePrint_t print = { partial };

        if (cvar) {
            Cvar_ForEachVariable(CON_PrintCompleteMatch, &print);
        } else {
            Cmd_ForEachCommand(CON_PrintCompleteMatch, &print);
        }
    }
    CON_CompleteReplace(start, end, completed, matches == 1);
}

void CON_KeyEvent(int key, bool down) {
    SDL_Keymod mod;

    if (cls.key_dest != key_console || !down) {
        return;
    }

    mod = SDL_GetModState();
    if ((mod & (KMOD_LCTRL | KMOD_RCTRL)) && key == SDLK_v && SDL_HasClipboardText()) {
        char *clip = SDL_GetClipboardText();
        if (clip) {
            CON_TextInput(clip);
            SDL_free(clip);
        }
        return;
    }

    switch (key) {
        case SDLK_ESCAPE:
        case SDLK_BACKQUOTE:
            CON_ToggleConsole();
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            CON_Submit();
            break;
        case SDLK_TAB:
            CON_CompleteInput();
            break;
        case SDLK_BACKSPACE:
            if (con_cursor > 0) {
                size_t len = strlen(con_input);
                memmove(con_input + con_cursor - 1,
                        con_input + con_cursor,
                        len - con_cursor + 1);
                con_cursor--;
            }
            break;
        case SDLK_DELETE:
            if (con_input[con_cursor]) {
                size_t len = strlen(con_input);
                memmove(con_input + con_cursor,
                        con_input + con_cursor + 1,
                        len - con_cursor);
            }
            break;
        case SDLK_LEFT:
            if (con_cursor > 0) {
                con_cursor--;
            }
            break;
        case SDLK_RIGHT:
            if (con_input[con_cursor]) {
                con_cursor++;
            }
            break;
        case SDLK_HOME:
            con_cursor = 0;
            break;
        case SDLK_END:
            con_cursor = (uint32_t)strlen(con_input);
            break;
        case SDLK_UP:
            CON_History(-1);
            break;
        case SDLK_DOWN:
            CON_History(1);
            break;
        case SDLK_u:
            if (mod & (KMOD_LCTRL | KMOD_RCTRL)) {
                CON_ClearInput();
            }
            break;
        default:
            break;
    }
}

void CON_Init(void) {
    Cmd_AddCommand("toggleconsole", CON_ToggleConsole_f);
    Cmd_AddCommand("clear", CON_Clear_f);
}
