/*
 * cl_main.c — Main client loop and initialization.
 *
 * The client is responsible for three things:
 *   1. Capturing user input and forwarding commands to the server.
 *   2. Receiving game state snapshots from the server and applying them.
 *   3. Preparing and rendering the scene each frame.
 *
 * CL_Frame() is the entry point called from the platform event loop.
 * CL_Init() sets up the renderer and input bindings at startup.
 */
#ifdef _WIN32
#include <winsock2.h>
/* These SDK aliases would rename renderer/menu API members in the unity build. */
#undef DrawText
#undef PlaySound
#else
#include <arpa/inet.h>
#endif
#include "client.h"
#include "cl_control_groups.h"
#include "cl_input_local.h"
#include "../common/video_modes.h"
#include "tr_public.h"
#include "ui_layout.h"
#include "sound/s_local.h"
#include "common/server_api.h"
#include "common/online.h"
#ifdef BZ_TESTS
#include "shared/test.h"
#endif

refExport_t re;
menuExport_t menu;

struct client_static cls;
struct client_state cl;

#define CL_TIMEOUT_MSEC 10000
#define CL_LOADING_PUMP_MSEC 16 // milliseconds; one 60 Hz platform pump; bounds checkpoint overhead during loading

typedef struct { cstring_t name; xcommand_t call; } clMenuCommand_t;
static clMenuCommand_t cl_menu_commands[128];
typedef enum { CL_MENU_UNLOADED, CL_MENU_READY, CL_MENU_SUSPENDED } clMenuLife_t;
static clMenuLife_t cl_menu_life;

static uint32_t cl_last_packet_time = 0;
static uint32_t cl_realtime = 0;
static uint32_t cl_connect_started, cl_connect_retry;
static uint32_t cl_connect_attempt;
static uint32_t cl_connect_requests;

uint32_t CL_RealTime(void) { return cl_realtime; }

static sessionRequest_t cl_pending_session;
static sessionRequest_t cl_movie_deferred_action;
/* Queued in authored order: scripts can request a movie followed by a model
 * scene (or vice versa) before the same deferred map transition. */
#define CL_MAX_QUEUED_CINEMATICS 8 // scenes; bounds deferred model and movie presentation until transition completion
static struct {
    bool model;
    PATHSTR path;
} cl_cinematic_queue[CL_MAX_QUEUED_CINEMATICS];
static uint32_t cl_cinematic_queue_count;
static bool cl_cinematic_paused;
static bool cl_cinematic_previous_pause;

void Cmd_ForwardToServer(cstring_t text) {
    if (cls.state <= ca_connected || *text == '-' || *text == '+') {
        fprintf(stderr, "Unknown command \"%s\"\n", text);
        CON_printf("Unknown command \"%s\"", text);
        return;
    }
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "%s", text);
}

cstring_t CL_GetConfigString(uint32_t index) {
    return cl.configstrings[index];
}

void CL_ClientCommand(cstring_t cmd) {
    memset(cls.netchan.message.data, 0, cls.netchan.message.maxsize);
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "%s", cmd);
}

void CL_ClearState(void) {
    S_StopAllSounds();
    S_ClearSoundEvents();
    CL_MusicReset();
    CL_ClearTEnts ();
    CL_WindowClear();
    CL_ClearMinimap();

    SAFE_DELETE(cl.loading.data, MemFree);
    SAFE_DELETE(cl.fow.visible, MemFree);
    SAFE_DELETE(cl.fow.explored, MemFree);
    SAFE_DELETE(cl.fow.texture, MemFree);
    SAFE_DELETE(cl.terrain_mask.cells, MemFree);
    SAFE_DELETE(cl.minimap_model, re.ReleaseModel);
    SAFE_DELETE(cl.moveConfirmation, re.ReleaseModel);
    FOR_LOOP(model, MAX_MODELS) {
        SAFE_DELETE(cl.models[model], re.ReleaseModel);
        SAFE_DELETE(cl.portraits[model], re.ReleaseModel);
    }
    FOR_LOOP(image, MAX_IMAGES) {
        if (cl.pics[image]) {
            re.ReleaseTexture((texture_t *)cl.pics[image]);
            cl.pics[image] = NULL;
        }
    }
    FOR_LOOP(image, MAX_DYNAMIC_IMAGES) {
        SAFE_DELETE(cl.dynamicPics[image], re.ReleaseTexture);
    }
    SCR_ClearLayoutResources();

    FOR_LOOP(layer, MAX_LAYOUT_LAYERS) {
        SCR_ClearLayoutLayer(layer);
    }

    /* Release per-map model ownership before advancing the renderer's
     * registration sequence, and clear any map-archive asset scope so
     * menus cannot inherit the previous level's imported overrides. */
    re.RegisterMap(NULL);

    memset(&cl, 0, sizeof(struct client_state));
    CL_ControlGroupsReset();
    CL_ResetFrameHistory();

    SZ_Clear (&cls.netchan.message);
    /* A cleared session starts a new netchan session too. On client_connect the server has just restarted the slot's
     * netchan (SV_Map rebuilds lobby slots, SV_DirectConnect a same-port reconnect); keeping the old sequence numbers
     * made each side drop the other's packets as stale and deadlocked the UDP lobby-to-game start. */
    Netchan_Reset(&cls.netchan);
}

/* Forward declarations for UI callbacks */
static void CL_UIServerCommand(cstring_t text);
static void CL_LANRefreshServers(void);
static uint32_t CL_LANNumServers(void);
static bool CL_LANServer(uint32_t index, menuLanGame_t *out);
static void CL_LANConnectServer(uint32_t index);
static refExport_t *CL_UIGetRenderer(void);
/* This uses the same deferred, map-aware path as an in-game named load. */
static void CL_UI_LoadSavedGame(cstring_t name) {
    sessionRequest_t pending = { .type = SESSION_LOAD };
    if (name && *name && strlcpy(pending.arg, name, sizeof(pending.arg)) < sizeof(pending.arg))
        cl_pending_session = pending;
}

static void CL_SuspendMenu(void) {
    if (cl_menu_life != CL_MENU_READY) return;
    menu.Shutdown();
    cl_menu_life = CL_MENU_SUSPENDED;
}

static void CL_ResumeMenu(void) {
    if (cl_menu_life != CL_MENU_SUSPENDED) return;
    menu.Init();
    cl_menu_life = CL_MENU_READY;
}

static void CL_RunMenuCommand(void) {
    if (!CL_MenuActive()) {
        fprintf(stderr, "Menu command %s rejected while a world owns presentation\n", Cmd_Argv(0));
        return;
    }
    FOR_LOOP(i, sizeof(cl_menu_commands) / sizeof(cl_menu_commands[0])) {
        if (cl_menu_commands[i].name && !strcmp(cl_menu_commands[i].name, Cmd_Argv(0))) {
            cl_menu_commands[i].call();
            return;
        }
    }
}

static void CL_AddMenuCommand(cstring_t name, xcommand_t call) {
    FOR_LOOP(i, sizeof(cl_menu_commands) / sizeof(cl_menu_commands[0])) {
        clMenuCommand_t *cmd = &cl_menu_commands[i];
        if (cmd->name && strcmp(cmd->name, name)) continue;
        if (!cmd->name) Cmd_AddCommand(name, CL_RunMenuCommand);
        *cmd = (clMenuCommand_t){ .name = name, .call = call };
        return;
    }
    Com_Error(ERR_FATAL, "Too many main-menu commands");
}

static void CL_MenuCommand(cstring_t command) {
    if (!command || !*command) {
        return;
    }
    Cbuf_AddText(command);
    Cbuf_AddText("\n");
}

/* Q2 CL_Disconnect: always tell the server, even a local one about to shut down; the server
 * discards a dead session's loopback datagrams when it next initializes. Over UDP it goes out three times, as in Q2:
 * a single lost datagram left the slot taken until the host's lobby timeout. The server ignores the copies that reach
 * the slot after the first one has freed it. */
#define CL_UDP_DISCONNECT_COPIES 3
static void CL_SendDisconnect(void) {
    if (cls.state < ca_connected) return;
    uint32_t const copies = Netchan_IsSequenced(&cls.netchan) ? CL_UDP_DISCONNECT_COPIES : 1;
    FOR_LOOP(i, copies) {
        SZ_Clear(&cls.netchan.message);
        MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
        MSG_WriteString(&cls.netchan.message, "disconnect");
        Netchan_Transmit(NS_CLIENT, &cls.netchan);
    }
}

static void CL_CancelCinematicSession(void);

static void CL_DisconnectInternal(cstring_t reason, bool notify, bool queue_menu) {
    Sys_UpdateLoadingPresentation(false, 1.0f, true);
    CL_CancelCinematicSession();
    Cbuf_ClearDefer();
    if (cls.state == ca_disconnected) {
        return;
    }

    fprintf(stderr, "CL_Disconnect: %s\n", reason && *reason ? reason : "disconnected");

    CL_SendDisconnect();

    if (cls.netchan.remote_address.type == NA_EOS) Online_Leave();
    CL_ClearState();
    cls.state = ca_disconnected;
    cl_last_packet_time = 0;
    CL_SetMenuBindings();

    if (!queue_menu) {
        return;
    }
    Cvar_Set("map", "");
    CL_ResumeMenu();
    if (notify) {
        CL_MenuCommand("menu_disconnected");
    } else {
        CL_MenuCommand("menu_main");
    }
}

void CL_UseLoopback(void) {
    if (cls.netchan.remote_address.type == NA_LOOPBACK) return;
    CL_DisconnectInternal("Starting a local game.", false, false);
    cls.netchan.remote_address = (netadr_t){ .type = NA_LOOPBACK };
}

void CL_Disconnect(cstring_t reason, bool notify) {
    CL_DisconnectInternal(reason, notify, true);
}

/* UI library FS_ReadFile wrapper — tries engine filesystem first,
 * then falls back to a raw CWD fopen so share/ files written by
 * CL_UI_WriteFile (which writes relative to CWD) are readable. */
static int CL_UI_ReadFile(cstring_t fileName, void **buf) {
    int size = FS_ReadFileQ3(fileName, buf);
    if (size > 0 || !buf) return size;
    FILE *f = fopen(fileName, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0) { fclose(f); return -1; }
    *buf = MemAlloc((size_t)len + 1);
    if (!*buf) { fclose(f); return -1; }
    if (fread(*buf, 1, (size_t)len, f) != (size_t)len) {
        MemFree(*buf);
        *buf = NULL;
        fclose(f);
        return -1;
    }
    ((char *)*buf)[len] = '\0';
    fclose(f);
    return (int)len;
}

/* Write a local file by path (relative to CWD, same as share/ configs). */
static void CL_UI_WriteFile(cstring_t path, void const *data, int size) {
    FILE *f;
    if (!path || !data || size <= 0) return;
    f = fopen(path, "wb");
    if (!f) return;
    fwrite(data, 1, (size_t)size, f);
    fclose(f);
}

static bool CL_UI_HasExtension(cstring_t name, cstring_t extension) {
    cstring_t dot;

    if (!extension || !*extension) {
        return true;
    }
    dot = strrchr(name, '.');
    return dot && !strcasecmp(dot, extension);
}

static int CL_UI_CompareFileNames(void const *a, void const *b) {
    return strcasecmp((cstring_t)a, (cstring_t)b);
}

static bool CL_UI_ListHasFile(PATHSTR *files, int count, cstring_t name) {
    for (int i = 0; i < count; i++) {
        if (!strcasecmp(files[i], name)) {
            return true;
        }
    }
    return false;
}

typedef struct {
    cstring_t extension;
    char *listbuf;
    int bufsize;
    int used;
    int count;
} clUiFileList_t;

static void CL_UI_AddMapFile(cstring_t path, void *userData) {
    clUiFileList_t *list = userData;
    int len;

    if (!list || !CL_UI_HasExtension(path, list->extension)) {
        return;
    }
    len = (int)strlen(path) + 1;
    if (list->used + len < list->bufsize) {
        memcpy(list->listbuf + list->used, path, len);
        list->used += len;
    }
    list->count++;
}

static int CL_UI_GetFileList(cstring_t path, cstring_t extension, char *listbuf, int bufsize) {
    enum { MAX_UI_FILELIST = 1024 };
    PATHSTR files[MAX_UI_FILELIST];
    char mask[MAX_PATHLEN * 2];
    sfileFindData_t find;
    handle_t handle;
    int count = 0;
    int used = 0;

    if (!path || !*path || !listbuf || bufsize <= 0) {
        return 0;
    }
    listbuf[0] = '\0';
    if (!strcasecmp(path, "Maps")) {
        clUiFileList_t list = { extension, listbuf, bufsize, 0, 0 };

        FS_ListMaps(CL_UI_AddMapFile, &list);
        if (list.used < list.bufsize) {
            list.listbuf[list.used] = '\0';
        }
        return list.count;
    }
    snprintf(mask, sizeof(mask), "%s\\*", path);

    handle = FS_FindFirstFile(mask, &find);
    while (handle && count < MAX_UI_FILELIST) {
        if (CL_UI_HasExtension(find.cFileName, extension) &&
            !CL_UI_ListHasFile(files, count, find.cFileName)) {
            strlcpy(files[count], find.cFileName, sizeof(files[count]));
            for (char *p = files[count]; *p; p++) {
                if (*p == '/') {
                    *p = '\\';
                }
            }
            count++;
        }
        if (!FS_FindNextFile(handle, &find)) {
            break;
        }
    }
    if (handle) {
        FS_FindClose(handle);
    }

    qsort(files, count, sizeof(files[0]), CL_UI_CompareFileNames);
    for (int i = 0; i < count; i++) {
        int len = (int)strlen(files[i]) + 1;
        if (used + len >= bufsize) {
            break;
        }
        memcpy(listbuf + used, files[i], len);
        used += len;
    }
    if (used < bufsize) {
        listbuf[used] = '\0';
    }
    return count;
}

static void CL_UIServerCommand(cstring_t text) {
    if (!text || !*text || *text == '-' || *text == '+') {
        return;
    }
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    SZ_Printf(&cls.netchan.message, "%s", text);
}

/* Renderer access callback for UI rendering */
static refExport_t *CL_UIGetRenderer(void) {
    return &re;
}

#define CL_MAX_LAN_SERVERS 64

static menuLanGame_t cl_lan_servers[CL_MAX_LAN_SERVERS];
static uint32_t cl_num_lan_servers;

static void CL_InfoValue(cstring_t info, cstring_t key, string_t out, uint32_t out_size) {
    char needle[64];
    cstring_t cursor;
    cstring_t value;
    cstring_t end;
    size_t len;

    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!info || !key || !*key) {
        return;
    }

    snprintf(needle, sizeof(needle), "\\%s\\", key);
    cursor = strstr(info, needle);
    if (!cursor) {
        return;
    }
    value = cursor + strlen(needle);
    end = strchr(value, '\\');
    len = end ? (size_t)(end - value) : strlen(value);
    if (len >= out_size) {
        len = out_size - 1;
    }
    memcpy(out, value, len);
    out[len] = '\0';
}

static void CL_LANRefreshServers(void) {
    netadr_t adr;
    unsigned short port = (unsigned short)Cvar_Integer("game_port", PORT_SERVER);
    bool const open_client_socket = !NET_IsConfigured(NS_CLIENT);

    memset(cl_lan_servers, 0, sizeof(cl_lan_servers));
    cl_num_lan_servers = 0;
    if (open_client_socket) {
        fprintf(stderr, "CL_LANRefreshServers: opening client UDP socket for LAN queries\n");
    }
    NET_ConfigSource(NS_CLIENT, true);
    if (!NET_IsConfigured(NS_CLIENT)) {
        fprintf(stderr, "CL_LANRefreshServers: client UDP socket is closed, cannot query LAN servers\n");
        return;
    }

    memset(&adr, 0, sizeof(adr));
    adr.type = NA_BROADCAST;
    adr.port = htons(port);
    fprintf(stderr, "LAN client: sending discovery broadcast port=%u\n", (unsigned)port);
    Netchan_OutOfBandPrint(NS_CLIENT, adr, "info");
}

static uint32_t CL_LANNumServers(void) {
    return cl_num_lan_servers;
}

static bool CL_LANServer(uint32_t index, menuLanGame_t *out) {
    if (!out || index >= cl_num_lan_servers) {
        return false;
    }
    *out = cl_lan_servers[index];
    return true;
}

static void CL_LANConnectServer(uint32_t index) {
    menuLanGame_t *game;
    unsigned short port = (unsigned short)Cvar_Integer("game_port", PORT_SERVER);

    if (index >= cl_num_lan_servers) {
        return;
    }
    game = &cl_lan_servers[index];
    fprintf(stderr, "LAN client: selected host=%s address=%s port=%u\n",
            game->hostname, game->address, (unsigned)port);
    Cvar_Set("connect", game->address);
    CL_Connect(game->address, port);
}

static bool CL_OnlineGame(uint32_t index, menuLanGame_t *out) {
    onlineGame_t game;
    if (!out || !Online_Game(index, &game)) return false;
    /* The menu API owns its public structure; copy fields across that boundary. */
    snprintf(out->address, sizeof(out->address), "%s", game.address);
    snprintf(out->hostname, sizeof(out->hostname), "%s", game.hostname);
    snprintf(out->mapname, sizeof(out->mapname), "%s", game.mapname);
    out->players = game.players; out->maxPlayers = game.maxPlayers;
    out->speed = game.speed; out->slots = game.slots;
    return true;
}

static void CL_OnlineLeave(void) {
    bool const host = Online_IsHost();
    if (host || cls.netchan.remote_address.type == NA_EOS)
        CL_DisconnectInternal("Left Internet room.", false, false);
    if (host) SV_Shutdown();
    Online_Leave();
}

static void CL_AddLANServer(netadr_t const *from, cstring_t info) {
    menuLanGame_t *game;
    char value[128];
    cstring_t address;

    if (!from || !info) {
        return;
    }
    address = NET_AdrToString(from);
    FOR_LOOP(i, cl_num_lan_servers) {
        if (!strcmp(cl_lan_servers[i].address, address)) {
            game = &cl_lan_servers[i];
            goto update;
        }
    }
    if (cl_num_lan_servers >= CL_MAX_LAN_SERVERS) {
        fprintf(stderr, "CL_AddLANServer: ignoring %s, LAN server list is full\n", address);
        return;
    }
    game = &cl_lan_servers[cl_num_lan_servers++];
    memset(game, 0, sizeof(*game));
    snprintf(game->address, sizeof(game->address), "%s", address);

update:
    CL_InfoValue(info, "hostname", game->hostname, sizeof(game->hostname));
    CL_InfoValue(info, "mapname", game->mapname, sizeof(game->mapname));
    CL_InfoValue(info, "players", value, sizeof(value));
    game->players = (uint32_t)atoi(value);
    CL_InfoValue(info, "maxplayers", value, sizeof(value));
    game->maxPlayers = (uint32_t)atoi(value);
    CL_InfoValue(info, "speed", value, sizeof(value));
    game->speed = (uint32_t)atoi(value);
    CL_InfoValue(info, "slots", value, sizeof(value));
    game->slots = (uint32_t)atoi(value);
    if (!game->hostname[0]) {
        snprintf(game->hostname, sizeof(game->hostname), "%s", "OpenWarcraft3");
    }
    fprintf(stderr, "LAN client: discovered host=%s address=%s map=%s players=%u/%u slots=%u speed=%u\n",
            game->hostname, game->address, game->mapname,
            (unsigned)game->players, (unsigned)game->maxPlayers,
            (unsigned)game->slots, (unsigned)game->speed);
}

static void CL_UICvarSet(cstring_t name, cstring_t value) {
    Cvar_Set(name, value);
}

static void CL_UICvarRegister(cstring_t name, cstring_t default_value, uint32_t flags) {
    Cvar_Get(name, default_value, flags);
}

void CL_SetLoadingProgress(float progress) {
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    if (progress <= cl.loading_progress) return;
    cl.loading_progress = progress;
    SCR_UpdateLoadingPlaque();
}

void CL_BeginLoadingMap(cstring_t mapName) {
    /* Release glue-owned caches before the renderer registers a different world. */
    CL_SuspendMenu();
    /* Per-map input conveniences must never retain entity numbers into the
     * next world, where those numbers may refer to unrelated entities. */
    CL_ResetInput();
    CL_ControlGroupsReset();
    /* Publish the resolved map before freezing the plaque; menu launches have no startup map cvar. */
    Cvar_Set("map", mapName);
    /* Same-map load keeps CS_WORLD unchanged; forget the previous world's begin
     * so PrepRefresh sends it again and CL_ParseFrame can end the plaque. */
    CL_RestartRefresh();
    CL_MapLoadDebugBegin();
    cl.loading_progress = 0.0f;
    cl.precache_ready = false;
    cl.playerstate.client_ui_state = CLIENT_UI_LOADING;
    cls.state = ca_connected;
    CL_SetGameplayInput();
    Sys_UpdateLoadingPresentation(true, cl.loading_progress, false);
    SCR_BeginLoadingPlaque();
    /* New map baselines repopulate the compact active-entity list; drop any
     * stale entries from the previous map before they arrive. */
    cl.num_active = cl.num_modelless = 0;
    CL_ResetFrameHistory();
}

int CL_ModelIndex(cstring_t modelName) {
    /* Find or register model */
    for (uint32_t i = 1; i < MAX_MODELS; i++) {
        if (cl.models[i] == NULL) {
            cl.models[i] = re.LoadModel(modelName);
            return (int)i;
        }
        /* Check if already loaded - compare configstring */
        if (*cl.configstrings[CS_MODELS + i] && !strcmp(cl.configstrings[CS_MODELS + i], modelName)) {
            return (int)i;
        }
    }
    return 0;
}

int CL_ImageIndex(cstring_t imageName) {
    /* Find or register image */
    for (uint32_t i = 1; i < MAX_IMAGES; i++) {
        if (cl.pics[i] == NULL) {
            cl.pics[i] = re.LoadTexture(imageName);
            return (int)i;
        }
        /* Check if already loaded */
        if (*cl.configstrings[CS_IMAGES + i] && !strcmp(cl.configstrings[CS_IMAGES + i], imageName)) {
            return (int)i;
        }
    }
    return 0;
}

int CL_FontIndex(cstring_t fontName, uint32_t fontSize) {
    /* Create font spec string */
    char fontspec[256];
    snprintf(fontspec, sizeof(fontspec), "%s,%u", fontName, fontSize);
    
    /* Find or register font */
    for (uint32_t i = 1; i < MAX_FONTSTYLES; i++) {
        if (cl.fonts[i] == NULL) {
            cl.fonts[i] = re.LoadFont(fontName, fontSize);
            return (int)i;
        }
        /* Check if already loaded */
        if (*cl.configstrings[CS_FONTS + i] && !strcmp(cl.configstrings[CS_FONTS + i], fontspec)) {
            return (int)i;
        }
    }
    return 0;
}

void CL_UIMenuCommand(cstring_t command) {
    CON_printf("CL_UIMenuCommand: %s\\n", command);
    CL_MenuCommand(command);
}

static videoMode_t CL_VideoMode(void) { return *video_mode_get(Cvar_Integer("vid_mode", BZ_VIDEO_MODE_DEFAULT)); }

static void CL_VideoApply_f(void) {
    videoMode_t mode = CL_VideoMode();

    if (re.SetWindowSize) {
        re.SetWindowSize(mode.width, mode.height);
    }
    /* Mode changes resize the window without waiting for the SDL event to be polled. */
    CL_CanvasWindowChanged();
}

static cstring_t CL_RebuildMenuTarget(cstring_t target) {
    return target && *target ? target : "menu_main";
}

static void CL_RebuildMenu(cstring_t target) {
    Cvar_Set("map", "");
    CL_SuspendMenu();
    re.RegisterMap(NULL);
    /* An edition switch changes which archives are visible, and with them the authored widescreen chrome. */
    CL_CanvasResolvePolicy();
    CL_ResumeMenu();

    /* M_Init deliberately installs no disconnected glue screen.  Every
     * rebuild therefore has to select its destination explicitly, including
     * menu_main.  Skipping the main-menu command leaves a valid but empty UI
     * after menu_restart (for example when switching RoC/TFT editions). */
    CL_MenuCommand(CL_RebuildMenuTarget(target));
}

static void CL_MenuRestart_f(void) {
    if (cls.state != ca_disconnected) {
        return;
    }
    CL_RebuildMenu("menu_main");
}

static void CL_Quit_f(void) {
    CL_Shutdown();
    Com_Quit();
}

/* "disconnect": leave the current server and tell it so. A LAN guest leaving a lobby used to only switch screens and
 * stayed connected, so the host kept its slot. From the menu the menu picks the next screen; from a world it returns
 * to the main menu like any other disconnect. A host leaving its own local server ends it, as in Quake 2, and returns
 * to the main menu (from a world through the game's own deferred exit); otherwise the server kept running for the
 * guests with nobody hosting. */
static void CL_Disconnect_f(void) {
    bool const host = cls.netchan.remote_address.type == NA_LOOPBACK && SV_IsActive();

    if (host && !CL_MenuActive()) {
        CL_RequestMenuReturn();
        return;
    }
    CL_DisconnectInternal("Disconnected.", false, host || !CL_MenuActive());
    if (host) SV_Shutdown();
}

/* Input can request a local return, but cannot resolve a map or execute a
 * server transition. The client only consumes typed session requests. */
void CL_RequestMenuReturn(void) {
    cl_pending_session = (sessionRequest_t){ .type = SESSION_MENU, .arg = "menu_main" };
}

static void CL_QueueCinematic(cstring_t path, bool model) {
    if (!path || !*path) return;
    if (cl_cinematic_queue_count >= CL_MAX_QUEUED_CINEMATICS) {
        fprintf(stderr, "CL_QueueCinematic: queue full, rejecting %s\n", path);
        return;
    }
    cl_cinematic_queue[cl_cinematic_queue_count].model = model;
    snprintf(cl_cinematic_queue[cl_cinematic_queue_count].path,
             sizeof(cl_cinematic_queue[cl_cinematic_queue_count].path), "%s", path);
    cl_cinematic_queue_count++;
}

static void CL_QueueMovie(cstring_t path) { CL_QueueCinematic(path, false); }
static void CL_QueueModelCinematic(cstring_t path) { CL_QueueCinematic(path, true); }

/* The client owns the session pause and deferred transition. A presentation
 * renderer may only start/stop its own asset, never change the game session. */
static void CL_CancelCinematicSession(void) {
    CL_MovieCancel();
    cl_cinematic_queue_count = 0;
    memset(&cl_movie_deferred_action, 0, sizeof(cl_movie_deferred_action));
    if (cl_cinematic_paused && SV_IsActive())
        SV_SetPaused(cl_cinematic_previous_pause);
    cl_cinematic_paused = false;
    cl_cinematic_previous_pause = false;
}

static bool CL_HasModelCinematic(void) {
    FOR_LOOP(i, cl_cinematic_queue_count)
        if (cl_cinematic_queue[i].model) return true;
    return false;
}

static bool CL_CanStartCinematic(bool transition_pending) {
    /* Model scenes may run standalone. Movie files are transition interposers
     * and must not interrupt the map's remaining scripted ending. */
    return transition_pending || CL_HasModelCinematic();
}

/* A model ending scene precedes an unlock movie queued earlier by
 * SetCinematicAvailableBJ. Preserve FIFO order within each presentation type. */
static bool CL_PopCinematic(PATHSTR path, bool *model, bool allow_movie) {
    uint32_t index = cl_cinematic_queue_count;
    FOR_LOOP(i, cl_cinematic_queue_count)
        if (cl_cinematic_queue[i].model) { index = i; break; }
    if (index == cl_cinematic_queue_count) {
        if (!allow_movie || !cl_cinematic_queue_count) return false;
        index = 0;
    }
    *model = cl_cinematic_queue[index].model;
    snprintf(path, sizeof(PATHSTR), "%s", cl_cinematic_queue[index].path);
    cl_cinematic_queue_count--;
    memmove(cl_cinematic_queue + index, cl_cinematic_queue + index + 1,
            (cl_cinematic_queue_count - index) * sizeof(cl_cinematic_queue[0]));
    return true;
}

/* Missing files are skipped, not allowed to hold a queued victory indefinitely. */
static bool CL_StartNextCinematic(bool allow_movie) {
    PATHSTR path;
    bool model;
    while (CL_PopCinematic(path, &model, allow_movie)) {
        if (model ? CL_PlayModelCinematic(path) : CL_PlayMovie(path)) return true;
    }
    return false;
}

#ifdef BZ_TESTS
TEST(client_cinematic, ending_model_precedes_unlock_movies_and_movies_wait_for_transition) {
    PATHSTR path;
    bool model;
    cl_cinematic_queue_count = 0;
    CL_QueueMovie("Movies\\OutroX.mpq");
    T_ASSERT(!CL_CanStartCinematic(false));
    CL_QueueModelCinematic("Doodads\\Cinematic\\ArthasIllidanFight\\ArthasIllidanFight.mdl");
    T_ASSERT(CL_CanStartCinematic(false));
    CL_QueueMovie("Movies\\later.mpq");
    T_ASSERT(CL_PopCinematic(path, &model, false));
    T_ASSERT(model);
    T_STREQ(path, "Doodads\\Cinematic\\ArthasIllidanFight\\ArthasIllidanFight.mdl");
    T_ASSERT(!CL_PopCinematic(path, &model, false));
    T_EQ(cl_cinematic_queue_count, 2u);
    T_ASSERT(CL_CanStartCinematic(true));
    T_ASSERT(CL_PopCinematic(path, &model, true));
    T_ASSERT(!model);
    T_STREQ(path, "Movies\\OutroX.mpq");
    T_ASSERT(CL_PopCinematic(path, &model, true));
    T_STREQ(path, "Movies\\later.mpq");
    T_ASSERT(!CL_PopCinematic(path, &model, true));
}

TEST(client_cinematic, queue_capacity_never_discards_existing_scenes) {
    PATHSTR path;
    bool model;
    cl_cinematic_queue_count = 0;
    FOR_LOOP(i, CL_MAX_QUEUED_CINEMATICS) CL_QueueMovie("movie.mpq");
    CL_QueueModelCinematic("overflow.mdl");
    T_EQ(cl_cinematic_queue_count, (uint32_t)CL_MAX_QUEUED_CINEMATICS);
    FOR_LOOP(i, CL_MAX_QUEUED_CINEMATICS) {
        T_ASSERT(CL_PopCinematic(path, &model, true));
        T_STREQ(path, "movie.mpq");
        T_ASSERT(!model);
    }
    T_ASSERT(!CL_PopCinematic(path, &model, true));
}
#endif

/* Serial prepare runs after the previous server tick has finished. Rendering
 * may overlap the server worker, so it must never consume this mailbox. */
static void CL_TakeServerSessionRequests(void) {
    sessionRequest_t request;
    while (SV_TakeSessionPresentation(&request)) {
        switch (request.type) {
        case SESSION_MOVIE:
            CL_QueueMovie(request.arg);
            break;
        case SESSION_MODEL_CINEMATIC:
            CL_QueueModelCinematic(request.arg);
            break;
        default:
            break;
        }
    }
    if (SV_TakeSessionTransition(&request)) cl_pending_session = request;
}

static void CL_PrepareSessionMap(cstring_t map) {
    CL_SetGameplayBindings();
    CL_BeginLoadingMap(map);
}

static void CL_ProcessSessionRequest(void) {
    sessionRequest_t pending;

    if (CL_MovieActive()) return;
    if (cl_cinematic_paused) {
        /* The previous scene completed/skipped. Keep the simulation frozen
         * while the next queued scene starts; execute transition only at EOF. */
        bool transition_pending = cl_movie_deferred_action.type != SESSION_NONE;
        if (CL_CanStartCinematic(transition_pending) &&
            CL_StartNextCinematic(transition_pending)) return;
        pending = cl_movie_deferred_action;
        memset(&cl_movie_deferred_action, 0, sizeof(cl_movie_deferred_action));
        cl_cinematic_paused = false;
        if (SV_IsActive()) SV_SetPaused(cl_cinematic_previous_pause);
        cl_cinematic_previous_pause = false;
        if (pending.type != SESSION_NONE) goto execute;
    }
    if (!CL_CanStartCinematic(cl_pending_session.type != SESSION_NONE)) return;

    pending = cl_pending_session;
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
    if (cl_cinematic_queue_count) {
        cl_movie_deferred_action = pending;
        cl_cinematic_paused = true;
        cl_cinematic_previous_pause = SV_IsActive() && Cvar_Integer("paused", 0) != 0;
        if (SV_IsActive()) SV_SetPaused(true);
        if (CL_StartNextCinematic(pending.type != SESSION_NONE)) return;
        /* Every queued asset failed. Restore the original scheduler state and
         * perform the authored transition rather than freezing the campaign. */
        if (SV_IsActive()) SV_SetPaused(cl_cinematic_previous_pause);
        cl_cinematic_previous_pause = false;
        cl_cinematic_paused = false;
        pending = cl_movie_deferred_action;
        memset(&cl_movie_deferred_action, 0, sizeof(cl_movie_deferred_action));
    }
execute:
    switch (pending.type) {
    case SESSION_MAP:
    case SESSION_LEVEL:
        if (SV_ExecuteSessionTransition(&pending, CL_PrepareSessionMap))
            CL_SetLoadingProgress(0.05f);
        break;
    case SESSION_MENU:
        CL_DisconnectInternal("Game ended.", false, false);
        SV_ExecuteSessionTransition(&pending, NULL);
        CL_RebuildMenu(pending.arg[0] ? pending.arg : "menu_main");
        break;
    case SESSION_LOAD:
        if (SV_ExecuteSessionTransition(&pending, CL_PrepareSessionMap))
            CL_ControlGroupsLoad(pending.arg);
        break;
    case SESSION_SCRIPT_LOAD:
        if (!SV_ExecuteSessionTransition(&pending, CL_PrepareSessionMap))
            fprintf(stderr, "script load: failed to restore zone %s\n", pending.arg);
        break;
    default:
        break;
    }
}

#ifdef BZ_TESTS
TEST(client_cinematic, listen_handoff_preserves_model_before_movie_and_level) {
    PATHSTR path;
    bool model;
    int const dedicated = Cvar_Integer("dedicated", 0);
    /* The in-engine test host sets dedicated when running headlessly. This
     * fixture drives its listen inbox, not the renderer or decoder. */
    Cvar_Set("dedicated", "0");
    cl_cinematic_queue_count = 0;
    cl_pending_session.type = SESSION_NONE;
    SV_RequestSession(SESSION_MOVIE, "Movies/Ending.mpq");
    SV_RequestSession(SESSION_MODEL_CINEMATIC, "Ending.mdl");
    SV_RequestSession(SESSION_LEVEL, "Maps\\Campaign\\Human02.w3m");
    T_EQ(cl_cinematic_queue_count, 0);
    T_EQ(cl_pending_session.type, SESSION_NONE);

    CL_TakeServerSessionRequests();
    T_EQ(cl_pending_session.type, SESSION_LEVEL);
    T_STREQ(cl_pending_session.arg, "Maps\\Campaign\\Human02.w3m");
    T_ASSERT(CL_PopCinematic(path, &model, false));
    T_ASSERT(model); T_STREQ(path, "Ending.mdl");
    T_ASSERT(!CL_PopCinematic(path, &model, false));
    T_ASSERT(CL_PopCinematic(path, &model, true));
    T_ASSERT(!model); T_STREQ(path, "Movies/Ending.mpq");
    T_ASSERT(!CL_PopCinematic(path, &model, true));
    cl_pending_session.type = SESSION_NONE;
    Cvar_Set("dedicated", dedicated ? "1" : "0");
}

TEST(client_loading, server_worker_requires_completed_client_activation) {
    connstate_t const saved_state = cls.state;
    bool const saved_prepped = cl.refresh_prepped, saved_precache = cl.precache_ready;
    bool const saved_waiting = cl.loading_waiting, saved_frame = cl.frame.valid;
    uint32_t const saved_ui = cl.playerstate.client_ui_state;

    cls.state = ca_connected;
    cl.refresh_prepped = cl.precache_ready = cl.frame.valid = false;
    cl.loading_waiting = false;
    cl.playerstate.client_ui_state = CLIENT_UI_LOADING;
    T_ASSERT(!CL_LocalServerWorkerReady());
    cl.precache_ready = true; T_ASSERT(!CL_LocalServerWorkerReady());
    cl.refresh_prepped = true; T_ASSERT(!CL_LocalServerWorkerReady());
    cl.frame.valid = true; T_ASSERT(!CL_LocalServerWorkerReady());
    cls.state = ca_active; T_ASSERT(!CL_LocalServerWorkerReady());
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    T_ASSERT(CL_LocalServerWorkerReady());
    cl.playerstate.client_ui_state = CLIENT_UI_CINEMATIC;
    T_ASSERT(!CL_LocalServerWorkerReady());
    cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    cl.loading_waiting = true; T_ASSERT(!CL_LocalServerWorkerReady());
    cl.loading_waiting = false; T_ASSERT(CL_LocalServerWorkerReady());
    cl.precache_ready = false; T_ASSERT(!CL_LocalServerWorkerReady());
    cl.precache_ready = true; T_ASSERT(CL_LocalServerWorkerReady());
    cl.refresh_prepped = false; T_ASSERT(!CL_LocalServerWorkerReady());
    cl.refresh_prepped = true; T_ASSERT(CL_LocalServerWorkerReady());
    cl.frame.valid = false; T_ASSERT(!CL_LocalServerWorkerReady());

    cls.state = saved_state;
    cl.refresh_prepped = saved_prepped; cl.precache_ready = saved_precache;
    cl.loading_waiting = saved_waiting; cl.frame.valid = saved_frame;
    cl.playerstate.client_ui_state = saved_ui;
}

TEST(client_loading, progress_is_clamped_and_monotonic) {
    float saved = cl.loading_progress;
    uint32_t saved_disable_screen = cls.disable_screen;

    cls.disable_screen = 0;
    cl.loading_progress = 0.0f;
    CL_SetLoadingProgress(0.25f);
    T_FEQ(cl.loading_progress, 0.25f, 0.0001f);
    CL_SetLoadingProgress(0.10f);
    T_FEQ(cl.loading_progress, 0.25f, 0.0001f);
    CL_SetLoadingProgress(2.0f);
    T_FEQ(cl.loading_progress, 1.0f, 0.0001f);

    cl.loading_progress = saved;
    cls.disable_screen = saved_disable_screen;
}

static uint32_t cl_test_menu_calls;
static void CL_TestMenuCommand(void) { cl_test_menu_calls++; }
TEST(client_session, menu_commands_cannot_enter_loading_or_active_world) {
    connstate_t state = cls.state;
    uint32_t ui = cl.playerstate.client_ui_state;
    CL_AddMenuCommand("test_menu_boundary", CL_TestMenuCommand); cl_test_menu_calls = 0;
    cls.state = ca_active; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    Cmd_ExecuteString("test_menu_boundary"); T_EQ(cl_test_menu_calls, 0);
    cls.state = ca_connected; cl.playerstate.client_ui_state = CLIENT_UI_LOADING;
    Cmd_ExecuteString("test_menu_boundary"); T_EQ(cl_test_menu_calls, 0);
    cls.state = ca_disconnected; cl.playerstate.client_ui_state = CLIENT_UI_GAME;
    Cmd_ExecuteString("test_menu_boundary"); T_EQ(cl_test_menu_calls, 1);
    Cmd_RemoveCommand("test_menu_boundary");
    FOR_LOOP(i, sizeof(cl_menu_commands) / sizeof(cl_menu_commands[0]))
        if (cl_menu_commands[i].name && !strcmp(cl_menu_commands[i].name, "test_menu_boundary"))
            cl_menu_commands[i] = (clMenuCommand_t){0};
    cls.state = state; cl.playerstate.client_ui_state = ui;
}

TEST(client_session, server_map_request_is_deferred_until_host_prepare) {
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));

    SV_RequestSession(SESSION_MAP, "Maps\\Campaign\\Human02.w3m");
    T_EQ(cl_pending_session.type, SESSION_NONE);
    CL_TakeServerSessionRequests();

    T_EQ(cl_pending_session.type, SESSION_MAP);
    T_STREQ(cl_pending_session.arg, "Maps\\Campaign\\Human02.w3m");

    /* Do not call CL_ProcessSessionRequest here: the regression contract is
     * specifically that requesting a session cannot enter SV_Map re-entrantly. */
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
}

TEST(client_session, script_level_change_preserves_session_action_type) {
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
    SV_RequestSession(SESSION_LEVEL, "Maps\\Campaign\\Human02.w3m");
    CL_TakeServerSessionRequests();
    T_EQ(cl_pending_session.type, SESSION_LEVEL);
    T_STREQ(cl_pending_session.arg, "Maps\\Campaign\\Human02.w3m");
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
}

TEST(client_session, script_load_uses_distinct_deferred_action) {
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
    SV_RequestSession(SESSION_SCRIPT_LOAD, "Blizzard/Zones/OrcX01_02.w3z");
    CL_TakeServerSessionRequests();
    T_EQ(cl_pending_session.type, SESSION_SCRIPT_LOAD);
    T_STREQ(cl_pending_session.arg, "Blizzard/Zones/OrcX01_02.w3z");
    /* The scriptload execution path must not call FS_ResetScriptSaveScope.
     * Do not invoke a real map load from the unit test. */
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
}

TEST(client_session, menu_action_named_load_is_deferred_until_client_frame) {
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));

    CL_UI_LoadSavedGame("chapter-01");

    T_EQ(cl_pending_session.type, SESSION_LOAD);
    T_STREQ(cl_pending_session.arg, "chapter-01");

    /* Loading rebuilds the server/map, so the local load adapter must only capture the
     * selected save while the gameplay-window callback is still active. */
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
}

TEST(client_session, menu_action_menu_is_deferred_until_client_frame) {
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));

    CL_RequestMenuReturn();

    T_EQ(cl_pending_session.type, SESSION_MENU);
    T_STREQ(cl_pending_session.arg, "menu_main");

    /* Client-owned leave buttons use this path so they cannot rebuild FDF/menu
     * state while the gameplay window input callback is still on the stack. */
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
}

TEST(client_session, disconnect_always_tells_the_local_server_it_left) {
    struct client_static old_cls = cls;
    uint8_t packet_data[MAX_MSGLEN];
    sizeBuf_t packet = { .data = packet_data, .maxsize = sizeof(packet_data) };
    netadr_t from;

    memset(&cls, 0, sizeof(cls));
    while (NET_GetLoopPacket(NS_SERVER, &from, &packet)) {}
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    cls.netchan.remote_address.type = NA_LOOPBACK;
    cls.state = ca_connected;

    /* Even when SV_Shutdown follows (mission exit), the stale packet is the server's to discard
     * (server_net.stale_loopback_disconnect_does_not_drop_next_local_session). */
    CL_SendDisconnect();
    T_ASSERT(NET_GetLoopPacket(NS_SERVER, &from, &packet) > 0);
    T_EQ(MSG_ReadByte(&packet), clc_stringcmd);
    T_STREQ(MSG_ReadString2(&packet), "disconnect");
    T_EQ(NET_GetLoopPacket(NS_SERVER, &from, &packet), 0); /* loopback does not lose packets: one copy */

    cls = old_cls;
}

static uint32_t cl_test_udp_disconnects, cl_test_udp_packets;

static void CL_TestCaptureUdpDisconnect(NETSOURCE netsrc, int length, void const *data, netadr_t to) {
    uint8_t copy[MAX_MSGLEN];
    sizeBuf_t msg = { .data = copy, .maxsize = sizeof(copy) };
    cl_test_udp_packets++;
    if (netsrc != NS_CLIENT || to.type != NA_IP || length <= 8 || length > (int)sizeof(copy)) return;
    memcpy(copy, data, (size_t)length);
    msg.cursize = (uint32_t)length;
    msg.readcount = 8; /* sequence and acknowledge */
    if (MSG_ReadByte(&msg) == clc_stringcmd && !strcmp(MSG_ReadString2(&msg), "disconnect")) cl_test_udp_disconnects++;
}

/* A LAN guest's leave crosses a real network: one lost datagram used to leave its slot taken until the host's lobby
 * timeout, so it goes out three times, each in its own sequenced packet the host accepts. */
TEST(client_session, udp_disconnect_is_sent_three_times) {
    struct client_static old_cls = cls;

    memset(&cls, 0, sizeof(cls));
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    cls.netchan.remote_address.type = NA_IP;
    cls.state = ca_connected;
    cl_test_udp_disconnects = cl_test_udp_packets = 0;
    NET_SetPacketHook(CL_TestCaptureUdpDisconnect);

    CL_SendDisconnect();
    NET_SetPacketHook(NULL);
    T_EQ(cl_test_udp_disconnects, 3);
    T_EQ(cl_test_udp_packets, 3);
    T_EQ(cls.netchan.outgoing_sequence, 3); /* distinct sequence numbers: none is dropped as a duplicate */

    cls = old_cls;
}

/* A LAN guest that quits (closes the window, Alt+F4, "quit") from the host's lobby tells the host, so its slot frees
 * at once instead of at the host's lobby timeout. CL_Shutdown releases client subsystems for good, so the test runs in
 * its own process (`make test-wc3-map-launch`). */
static void CL_TestNoShutdown(void) {}

TEST(process_client_session, quit_tells_the_server_it_left) {
    struct client_static old_cls = cls;
    refExport_t old_re = re;
    menuExport_t old_menu = menu;
    uint8_t packet_data[MAX_MSGLEN];
    sizeBuf_t packet = { .data = packet_data, .maxsize = sizeof(packet_data) };
    netadr_t from;

    memset(&cls, 0, sizeof(cls));
    while (NET_GetLoopPacket(NS_SERVER, &from, &packet)) {}
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    cls.netchan.remote_address.type = NA_LOOPBACK;
    cls.state = ca_connected;
    memset(&cl, 0, sizeof(cl)); /* no models or images to release */
    re.Shutdown = CL_TestNoShutdown; /* the headless test binary has no renderer */
    menu.Shutdown = CL_TestNoShutdown;

    CL_Shutdown();
    T_ASSERT(NET_GetLoopPacket(NS_SERVER, &from, &packet) > 0);
    T_EQ(MSG_ReadByte(&packet), clc_stringcmd);
    T_STREQ(MSG_ReadString2(&packet), "disconnect");
    T_EQ(cls.state, ca_disconnected);
    CL_Shutdown(); /* "quit" runs CL_Shutdown and then Com_Quit runs it again: nothing more is sent */
    T_EQ(NET_GetLoopPacket(NS_SERVER, &from, &packet), 0);

    menu = old_menu; re = old_re; cls = old_cls;
}

/* A LAN guest leaving its lobby from the menu runs "disconnect": the host hears it, the session ends, and the menu,
 * not the disconnect, chooses the next screen (the main-menu reset in CL_DisconnectInternal does not run). */
static void CL_TestNoRegisterMap(cstring_t map) { (void)map; }

TEST(client_session, disconnect_command_from_menu_tells_server_and_keeps_screen) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    void (*old_register_map)(cstring_t) = re.RegisterMap;
    uint8_t packet_data[MAX_MSGLEN];
    sizeBuf_t packet = { .data = packet_data, .maxsize = sizeof(packet_data) };
    netadr_t from;

    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    re.RegisterMap = CL_TestNoRegisterMap; /* the headless test binary has no renderer */
    memset(&cls, 0, sizeof(cls));
    while (NET_GetLoopPacket(NS_SERVER, &from, &packet)) {}
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    cls.netchan.remote_address.type = NA_LOOPBACK;
    cls.state = ca_connected;
    Cvar_Set("map", "Maps\\Lobby.w3m");
    T_ASSERT(CL_MenuActive());

    CL_Disconnect_f();
    T_ASSERT(NET_GetLoopPacket(NS_SERVER, &from, &packet) > 0);
    T_EQ(MSG_ReadByte(&packet), clc_stringcmd);
    T_STREQ(MSG_ReadString2(&packet), "disconnect");
    T_EQ(cls.state, ca_disconnected);
    T_STREQ(Cvar_String("map", ""), "Maps\\Lobby.w3m"); /* the menu-reset branch was not taken */
    CL_Disconnect_f(); /* already disconnected: nothing is sent */
    T_EQ(NET_GetLoopPacket(NS_SERVER, &from, &packet), 0);

    Cvar_Set("map", "");
    re.RegisterMap = old_register_map;
    memcpy(&cl, old_cl, sizeof(cl)); MemFree(old_cl); cls = old_cls;
}

/* "disconnect" typed into the console (or a menu click run from it) leaves the console open; closing it then lands
 * on the menu, not on the gameplay input the console was opened from. It used to close the console under the user. */
TEST(client_session, disconnect_from_open_console_keeps_it_open_and_returns_to_menu) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    void (*old_register_map)(cstring_t) = re.RegisterMap;
    uint8_t packet_data[MAX_MSGLEN];
    sizeBuf_t packet = { .data = packet_data, .maxsize = sizeof(packet_data) };
    netadr_t from;

    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    re.RegisterMap = CL_TestNoRegisterMap;
    memset(&cls, 0, sizeof(cls));
    while (NET_GetLoopPacket(NS_SERVER, &from, &packet)) {}
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    cls.netchan.remote_address.type = NA_LOOPBACK;
    cls.state = ca_connected;
    cls.key_dest = key_game;
    Cvar_Set("map", "Maps\\Lobby.w3m");
    CON_ToggleConsole();
    T_EQ(cls.key_dest, key_console);

    CL_Disconnect_f();
    T_EQ(cls.state, ca_disconnected);
    T_EQ(cls.key_dest, key_console);
    CON_ToggleConsole();
    T_EQ(cls.key_dest, key_menu);

    while (NET_GetLoopPacket(NS_SERVER, &from, &packet)) {}
    Cvar_Set("map", "");
    re.RegisterMap = old_register_map;
    memcpy(&cl, old_cl, sizeof(cl)); MemFree(old_cl); cls = old_cls;
}

/* A host that runs "disconnect" ends its own local server instead of leaving it to the guests with nobody hosting:
 * from a world through the deferred exit to the menu, from the lobby at once. It starts a real server, so it runs in
 * its own process (process_ prefix, `make test-wc3-map-launch`). */
TEST(process_client_session, host_disconnect_command_ends_its_local_server) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    void (*old_register_map)(cstring_t) = re.RegisterMap;
    uint8_t packet_data[MAX_MSGLEN];
    sizeBuf_t packet = { .data = packet_data, .maxsize = sizeof(packet_data) };
    netadr_t from;

    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    re.RegisterMap = CL_TestNoRegisterMap;
    memset(&cls, 0, sizeof(cls));
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    cls.netchan.remote_address.type = NA_LOOPBACK;
    Cmd_ExecuteString("lobby_start_local Maps/Transport.w3m"); /* the single-player lobby: no UDP port */
    T_ASSERT(SV_IsActive());

    cls.state = ca_active; /* in a world: the exit is deferred to the next client frame */
    T_ASSERT(!CL_MenuActive());
    CL_Disconnect_f();
    T_EQ(cl_pending_session.type, SESSION_MENU);
    T_STREQ(cl_pending_session.arg, "menu_main");
    T_EQ(cls.state, ca_active);
    T_ASSERT(SV_IsActive());
    memset(&cl_pending_session, 0, sizeof(cl_pending_session));

    cls.state = ca_connected; /* in the lobby: the server ends now and the client leaves */
    Cvar_Set("map", "Maps\\Transport.w3m");
    CL_Disconnect_f();
    T_EQ(cls.state, ca_disconnected);
    T_ASSERT(!SV_IsActive());
    T_STREQ(Cvar_String("map", "x"), ""); /* back to the main menu */
    T_EQ(cl_pending_session.type, SESSION_NONE);

    while (NET_GetLoopPacket(NS_SERVER, &from, &packet)) {}
    while (NET_GetLoopPacket(NS_CLIENT, &from, &packet)) {}
    re.RegisterMap = old_register_map;
    memcpy(&cl, old_cl, sizeof(cl)); MemFree(old_cl); cls = old_cls;
}

static uint32_t cl_test_menu_shutdown_count;
static uint32_t cl_test_menu_init_count;
static uint32_t cl_test_register_map_count;
static bool cl_test_register_map_was_null;

static void CL_TestMenuShutdown(void) {
    cl_test_menu_shutdown_count++;
}

static void CL_TestMenuInit(void) {
    cl_test_menu_init_count++;
}

static void CL_TestRegisterMap(cstring_t map) {
    cl_test_register_map_count++;
    cl_test_register_map_was_null = map == NULL;
}

/* Dedicated test runs have no renderer; the menu rebuild re-resolves the canvas, which pushes its scene. */
static void CL_TestSetUIScene(rect_t const *scene) { (void)scene; }

TEST(client_session, menu_resources_suspend_once_and_resume_once) {
    clMenuLife_t old_life = cl_menu_life;
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    PATHSTR old_map;
    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    snprintf(old_map, sizeof(old_map), "%s", Cvar_String("map", ""));
    cls.state = ca_disconnected; cls.disable_screen = 1;
    menuExport_t old_menu = menu;
    menu.Shutdown = CL_TestMenuShutdown; menu.Init = CL_TestMenuInit;
    cl_test_menu_shutdown_count = cl_test_menu_init_count = 0;
    cl_menu_life = CL_MENU_UNLOADED;
    CL_SuspendMenu(); CL_ResumeMenu();
    T_EQ(cl_test_menu_shutdown_count, 0); T_EQ(cl_test_menu_init_count, 0);
    cl_menu_life = CL_MENU_READY;
    CL_BeginLoadingMap("test.map"); CL_BeginLoadingMap("test.map");
    T_EQ(cl_test_menu_shutdown_count, 1); T_EQ(cl_menu_life, CL_MENU_SUSPENDED);
    CL_ResumeMenu(); CL_ResumeMenu();
    T_EQ(cl_test_menu_init_count, 1); T_EQ(cl_menu_life, CL_MENU_READY);
    menu = old_menu; cl_menu_life = old_life;
    memcpy(&cl, old_cl, sizeof(cl)); MemFree(old_cl); cls = old_cls; Cvar_Set("map", old_map);
}

TEST(client_session, menu_rebuild_defaults_to_main_menu_target) {
    T_STREQ(CL_RebuildMenuTarget(NULL), "menu_main");
    T_STREQ(CL_RebuildMenuTarget(""), "menu_main");
    T_STREQ(CL_RebuildMenuTarget("menu_main"), "menu_main");
    T_STREQ(CL_RebuildMenuTarget("menu_single_player_campaign"),
            "menu_single_player_campaign");
}

TEST(client_session, menu_rebuild_clears_world_scope_before_returning_to_menu) {
    clMenuLife_t old_life = cl_menu_life;
    cl_menu_life = CL_MENU_READY;
    void (*old_shutdown)(void) = menu.Shutdown;
    void (*old_init)(void) = menu.Init;
    void (*old_register_map)(cstring_t) = re.RegisterMap;
    void (*old_set_scene)(rect_t const *) = re.SetUIScene;

    cl_test_menu_shutdown_count = 0;
    cl_test_menu_init_count = 0;
    cl_test_register_map_count = 0;
    cl_test_register_map_was_null = false;
    menu.Shutdown = CL_TestMenuShutdown;
    menu.Init = CL_TestMenuInit;
    re.RegisterMap = CL_TestRegisterMap;
    re.SetUIScene = CL_TestSetUIScene;
    Cvar_Set("map", "maps/test.map");

    CL_RebuildMenu("menu_main");

    T_STREQ(Cvar_String("map", NULL), "");
    T_EQ(cl_test_menu_shutdown_count, 1);
    T_EQ(cl_test_register_map_count, 1);
    T_ASSERT(cl_test_register_map_was_null);
    T_EQ(cl_test_menu_init_count, 1);

    cl_menu_life = old_life;
    menu.Shutdown = old_shutdown;
    menu.Init = old_init;
    re.RegisterMap = old_register_map;
    re.SetUIScene = old_set_scene;
}

#endif


/* A NULL origin is a screen-space (UI) presentation sound and plays without distance attenuation. */
static void CL_RendererPlaySoundAt(cstring_t path, vec3_t const *origin, float volume) {
    S_PlaySoundPacket(path, origin, origin != NULL, CHAN_AUTO, volume, 1.0f, 0.0f);
}

void CL_Init(void) {
    videoMode_t mode;

    CON_printf("OpenWarcraft3 v0.1");
    fprintf(stderr, "Console initialized.\n");

    re = R_GetAPI((refImport_t) {
        .MemAlloc = MemAlloc,
        .MemFree = MemFree,
        .FS_ReadFile = FS_ReadFileQ3,
        .FS_FreeFile = FS_FreeFile,
        .FS_MmapFile = FS_MmapFile,
        .FS_MunmapFile = FS_MunmapFile,
        .FileExtract = FS_ExtractFile,
        .LoadSlk = Stb_SlkLoad,
        .CvarString = Cvar_String,
        .PlaySoundAt = CL_RendererPlaySoundAt,
        .error = CON_printf,
    });

    Cmd_AddCommand("vid_apply", CL_VideoApply_f);
    
    mode = CL_VideoMode();
    re.Init(mode.width, mode.height);
    CL_CanvasInit();
    
    S_Init();
    CL_MusicInit();
    CL_MovieInit();

    /* Initialize UI library */
    menu = M_GetAPI((menuImport_t) {
        .FS_ReadFile = CL_UI_ReadFile,
        .FS_ReadFileAll = FS_ReadFileAll,
        .FS_FileExists = FS_FileExists,
        .FS_FreeFile = FS_FreeFile,
        .FS_IsArchiveMounted = FS_IsArchiveMounted,
        .FS_GetFileList = CL_UI_GetFileList,
        .FS_RegisterArchiveMapSource = FS_RegisterArchiveMapSource,
        .FS_WriteFile = CL_UI_WriteFile,
        .SavePath = FS_SavePath,
        .UserPath = FS_UserPath,
        .ListSaves = FS_ListSaves,
        .GetSaveMap = SV_GetSaveMap,
        .DeleteSave = FS_DeleteSave,
        .LoadSavedGame = CL_UI_LoadSavedGame,
        .MemAlloc = MemAlloc,
        .MemFree = MemFree,
        .ImageIndex = CL_ImageIndex,
        .ModelIndex = CL_ModelIndex,
        .FontIndex = CL_FontIndex,
        .Cmd_AddCommand = CL_AddMenuCommand,
        .Cmd_Argc = Cmd_Argc,
        .Cmd_Argv = Cmd_Argv,
        .Cmd_ArgsFrom = Cmd_ArgsFrom,
        .Cmd_ExecuteText = Cbuf_AddText,
        .ServerCommand = CL_UIServerCommand,
        .Cvar_String = Cvar_String,
        .Cvar_Set = CL_UICvarSet,
        .Cvar_Register = CL_UICvarRegister,
        .GetConfigString = CL_GetConfigString,
        .LAN_RefreshServers = CL_LANRefreshServers,
        .LAN_NumServers = CL_LANNumServers,
        .LAN_Server = CL_LANServer,
        .LAN_ConnectServer = CL_LANConnectServer,
        .Online_Begin = Online_Begin,
        .Online_Status = Online_Status,
        .Online_Ready = Online_Ready,
        .Online_HostReady = Online_HostReady,
        .Online_Refresh = Online_Refresh,
        .Online_NumGames = Online_NumGames,
        .Online_Game = CL_OnlineGame,
        .Online_Join = Online_Join,
        .Online_Leave = CL_OnlineLeave,
        .GetRenderer = CL_UIGetRenderer,
        .Printf = CON_printf,
        .PlaySound = S_PlaySound,
        .PlaySoundByName = S_PlaySoundByName,
        .PlayMusic = CL_MusicPlayMenu,
        .StopMusic = CL_MusicStopMenu,
        .PlayMovie = CL_PlayMovie,
    });
    
    cl_menu_life = CL_MENU_SUSPENDED;
    CL_ResumeMenu();

    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    
    CL_ClearState();

    Cmd_AddCommand("quit", CL_Quit_f);
    Cmd_AddCommand("disconnect", CL_Disconnect_f);
    Cmd_AddCommand("screenshot", CL_Screenshot_f);
    Cmd_AddCommand("menu_restart", CL_MenuRestart_f);

    CON_Init();
    Cvar_Get("ui_skip_transitions", "0", CVAR_ARCHIVE);
    Cvar_Get("r_font_scale", "1.0", CVAR_ARCHIVE | CVAR_UI);
    CL_InitInput();

    CL_SetMenuBindings();
    cls.state = ca_disconnected;
    scr_initialized = true;
    CL_MenuCommand(Cvar_String("cl_start_menu", "menu_main"));
}

void CL_ConnectionlessPacket(netadr_t const *from, sizeBuf_t *msg) {
    char payload[1024] = { 0 };
    char command[256] = { 0 };
    char *info;
    uint32_t length;
    int protocol = 0;
    unsigned attempt = 0;

    if (msg->cursize <= 4) {
        return;
    }
    length = msg->cursize - 4;
    if (length >= sizeof(payload)) {
        length = sizeof(payload) - 1;
    }
    memcpy(payload, msg->data + 4, length);
    sscanf(payload, "%255s %d %u", command, &protocol, &attempt);
    if (!strcmp(command, "info")) {
        info = strchr(payload, '\n');
        if (from->type == NA_IP) CL_AddLANServer(from, info ? info + 1 : "");
        return;
    }
    if (strcmp(command, "client_connect")) {
        return;
    }
    if (from->type == NA_IP) {
        fprintf(stderr,
                "LAN client: received client_connect from=%s protocol=%d attempt=%u state=%d expected_attempt=%u elapsed_ms=%u\n",
                NET_AdrToString(from), protocol, attempt, (int)cls.state,
                cl_connect_attempt, cl_realtime - cl_connect_started);
    }
    if (protocol != BZ_PROTOCOL_VERSION) {
        fprintf(stderr, "CL_ConnectionlessPacket: server protocol %d does not match %d (from %s)\n",
                protocol, BZ_PROTOCOL_VERSION, NET_AdrToString(from));
        return;
    }
    if (attempt && cls.state != ca_connecting) {
        fprintf(stderr, "LAN client: ignoring connect reply because state=%d, expected connecting\n", (int)cls.state);
        return;
    }
    if (attempt && attempt != cl_connect_attempt) {
        fprintf(stderr, "LAN client: ignoring connect reply with stale attempt=%u expected=%u\n",
                attempt, cl_connect_attempt);
        return;
    }
    if (attempt && !NET_CompareAdr(from, &cls.netchan.remote_address)) {
        fprintf(stderr, "LAN client: ignoring connect reply from unexpected peer=%s expected=%s\n",
                NET_AdrToString(from), NET_AdrToString(&cls.netchan.remote_address));
        return;
    }

    /* Q2 resets the client at the new connection boundary. The server sends
     * the complete configstring/baseline stream again, so old media indices
     * must not be retained or rebound after a same-map save/load. */
    CL_ClearState();
    CL_RestartRefresh();
    MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
    MSG_WriteString(&cls.netchan.message, "new");
    if (cls.state < ca_connected) {
        cls.state = ca_connected;
    }
    if (from->type == NA_IP) {
        fprintf(stderr,
                "LAN client: accepted host reply peer=%s; queued new; waiting for signon packets requests=%u elapsed_ms=%u\n",
                NET_AdrToString(from), cl_connect_requests, cl_realtime - cl_connect_started);
    }
}

#ifdef BZ_TESTS
TEST(client_session, connection_reply_requires_matching_protocol) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    void (*old_register_map)(cstring_t) = re.RegisterMap;
    netadr_t loopback = { .type = NA_LOOPBACK };
    cstring_t replies[] = { "client_connect", "client_connect 14", "client_connect 25",
        "client_connect " BZ_XSTR(BZ_PROTOCOL_VERSION) };
    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    re.RegisterMap = CL_TestRegisterMap;
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    FOR_LOOP(i, 4) {
        uint8_t bytes[128]; sizeBuf_t msg = { .data = bytes, .maxsize = sizeof(bytes) };
        cls.state = ca_connecting; SZ_Clear(&cls.netchan.message);
        MSG_WriteLong(&msg, -1); MSG_WriteString(&msg, replies[i]);
        CL_ConnectionlessPacket(&loopback, &msg);
        T_EQ(cls.state, i == 3 ? ca_connected : ca_connecting);
        if (i < 3) T_EQ(cls.netchan.message.cursize, 0);
        else {
            cls.netchan.message.readcount = 0;
            T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
            T_STREQ(MSG_ReadString2(&cls.netchan.message), "new");
        }
    }
    re.RegisterMap = old_register_map;
    memcpy(&cl, old_cl, sizeof(cl)); MemFree(old_cl); cls = old_cls;
}

/* A UDP lobby that starts its game, or a same-port reconnect, rebuilds the server's slot and netchan at sequence 0 and
 * announces it with client_connect. The client must restart its own netchan there too: otherwise it drops every server
 * packet as stale and the server drops its "new" as acknowledging packets never sent. */
TEST(client_session, connection_reply_restarts_sequenced_netchan) {
    static struct netchan server;
    static uint8_t packet[MAX_MSGLEN];
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    void (*old_register_map)(cstring_t) = re.RegisterMap;
    netadr_t const host = { .type = NA_IP, .ip = { 127, 0, 0, 1 }, .port = 0x1234 };
    uint8_t bytes[128];
    sizeBuf_t oob = { .data = bytes, .maxsize = sizeof(bytes) }, msg = { .data = packet, .maxsize = sizeof(packet) };
    uint32_t const old_attempt = cl_connect_attempt;
    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    re.RegisterMap = CL_TestRegisterMap;
    cls.netchan.remote_address = host;
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    Netchan_Reset(&cls.netchan);
    memset(&server, 0, sizeof(server));
    server.remote_address = host;
    SZ_Init(&server.message, server.message_buf, MAX_MSGLEN);
    cls.state = ca_connected;
    FOR_LOOP(i, 4) { /* the lobby: both ends advance their sequences */
        MSG_WriteByte(&server.message, svc_nop);
        msg.cursize = Netchan_BuildPacket(&server, packet, sizeof(packet));
        T_ASSERT(Netchan_Process(&cls.netchan, &msg));
        CL_ClientCommand("lobby_say hi");
        msg.cursize = Netchan_BuildPacket(&cls.netchan, packet, sizeof(packet));
        T_ASSERT(Netchan_Process(&server, &msg));
    }
    /* A delayed reply to the current connection attempt must not reset either sequence. */
    cl_connect_attempt = 42;
    MSG_WriteLong(&oob, -1); MSG_WriteString(&oob, "client_connect " BZ_XSTR(BZ_PROTOCOL_VERSION) " 42");
    CL_ConnectionlessPacket(&host, &oob);
    T_EQ(cls.netchan.incoming_sequence, 4);
    T_EQ(cls.netchan.outgoing_sequence, 4);
    SZ_Clear(&oob);
    Netchan_Reset(&server); /* SV_Map announces the new world without an attempt ID. */
    MSG_WriteLong(&oob, -1); MSG_WriteString(&oob, "client_connect " BZ_XSTR(BZ_PROTOCOL_VERSION));
    CL_ConnectionlessPacket(&host, &oob);
    msg.cursize = Netchan_BuildPacket(&cls.netchan, packet, sizeof(packet));
    T_ASSERT(Netchan_Process(&server, &msg));
    T_EQ(MSG_ReadByte(&msg), clc_stringcmd);
    T_STREQ(MSG_ReadString2(&msg), "new");
    MSG_WriteByte(&server.message, svc_nop);
    msg.cursize = Netchan_BuildPacket(&server, packet, sizeof(packet));
    T_ASSERT(Netchan_Process(&cls.netchan, &msg));
    cl_connect_attempt = old_attempt;
    re.RegisterMap = old_register_map;
    memcpy(&cl, old_cl, sizeof(cl)); MemFree(old_cl); cls = old_cls;
}
#endif

static void CL_ReadPacketMessage(netadr_t const *from, sizeBuf_t *msg, int length) {
    if ((from->type == NA_EOS || (cls.state != ca_disconnected && cls.netchan.remote_address.type == NA_EOS)) &&
        !NET_CompareAdr(from, &cls.netchan.remote_address)) {
        fprintf(stderr, "CL_ReadPackets: rejected packet outside the connected Internet host\n");
        return;
    }
    cl_last_packet_time = cl_realtime;
    if (length >= 4) {
        int hdr;

        memcpy(&hdr, msg->data, sizeof(hdr));
        if (hdr == -1) {
            CL_ConnectionlessPacket(from, msg);
            return;
        }
    }
    if (Netchan_IsSequenced(&cls.netchan)) {
        /* Q2 netchan: only the connected server's sequenced packets count, and stale or duplicated ones are dropped. */
        if (!NET_CompareAdr(from, &cls.netchan.remote_address)) {
            if (from->type == NA_IP && (cls.state == ca_connecting || cls.state == ca_connected))
                fprintf(stderr, "LAN client: dropping signon packet from unexpected peer=%s expected=%s\n",
                        NET_AdrToString(from), NET_AdrToString(&cls.netchan.remote_address));
            return;
        }
        if (!Netchan_Process(&cls.netchan, msg)) {
            if (from->type == NA_IP && (cls.state == ca_connecting || cls.state == ca_connected))
                fprintf(stderr, "LAN client: dropping stale/invalid signon packet peer=%s length=%d\n",
                        NET_AdrToString(from), length);
            return;
        }
        if (from->type == NA_IP && cls.state == ca_connected)
            fprintf(stderr, "LAN client: received signon packet peer=%s length=%d sequence=%u\n",
                    NET_AdrToString(from), length, cls.netchan.incoming_sequence);
    }
    CL_ParseServerMessage(msg);
}

#ifdef BZ_TESTS
TEST(client_session, lan_discovery_survives_leaving_online_but_foreign_host_packets_are_rejected) {
    struct client_static old_cls = cls;
    uint32_t old_count = cl_num_lan_servers, old_time = cl_last_packet_time;
    menuLanGame_t *saved = malloc(sizeof(cl_lan_servers));
    T_NOT_NULL(saved); if (!saved) return;
    memcpy(saved, cl_lan_servers, sizeof(cl_lan_servers));
    cl_num_lan_servers = 0;
    netadr_t udp = { .type = NA_IP, .ip = {127, 0, 0, 1}, .port = htons(28000) };
    uint8_t bytes[128]; sizeBuf_t message;
    SZ_Init(&message, bytes, sizeof(bytes));
    MSG_WriteLong(&message, -1);
    MSG_WriteString(&message, "info\n\\hostname\\LAN Test\\mapname\\Test.w3m");
    cls.state = ca_disconnected;
    T_ASSERT(NET_StringToAdr("eos:0123456789abcdef0123456789abcdef", 0, &cls.netchan.remote_address));
    CL_ReadPacketMessage(&udp, &message, message.cursize);
    T_EQ(cl_num_lan_servers, 1); T_STREQ(cl_lan_servers[0].hostname, "LAN Test");
    cls.state = ca_connecting; udp.port = htons(28001); cl_last_packet_time = 37;
    CL_ReadPacketMessage(&udp, &message, message.cursize);
    T_EQ(cl_num_lan_servers, 1); T_EQ(cl_last_packet_time, 37);
    CL_ReadPacketMessage(&cls.netchan.remote_address, &message, message.cursize);
    T_EQ(cl_num_lan_servers, 1); /* EOS info cannot enter LAN discovery. */
    cls = old_cls; cl_last_packet_time = old_time; cl_num_lan_servers = old_count;
    memcpy(cl_lan_servers, saved, sizeof(cl_lan_servers)); free(saved);
}
#endif

/* Read all available server packets from the network buffer and dispatch each
 * message type to the appropriate CL_Parse* handler in cl_parse.c. */
void CL_ReadPackets(void) {
    static uint8_t net_message_buffer[MAX_MSGLEN];
    static sizeBuf_t net_message = {
        .data = net_message_buffer,
        .maxsize = MAX_MSGLEN,
        .cursize = 0,
        .readcount = 0,
    };
    netadr_t from;
    int r;

    while ((r = NET_GetLoopPacket(NS_CLIENT, &from, &net_message)) != 0) {
        CL_ReadPacketMessage(&from, &net_message, r);
    }
    while ((r = NET_GetPacket(NS_CLIENT, &from, &net_message)) != 0) {
        CL_ReadPacketMessage(&from, &net_message, r);
    }
}

/* A synchronous listen-server load may pump presentation packets and native
 * window events, but never commands or game frames.  SDL_PumpEvents services
 * the platform window manager without consuming queued gameplay input. */
void CL_LoadingFrame(void) {
    static uint32_t last_pump;
    uint32_t now;

    if (!scr_initialized || Cvar_Integer("dedicated", 0)) return;
    now = SDL_GetTicks();
    if (!last_pump || now - last_pump >= CL_LOADING_PUMP_MSEC) {
        SDL_PumpEvents();
        last_pump = now;
    }
    CL_ReadPackets();
}

void CL_SendCmd(void) {
    if (cls.state == ca_disconnected || cls.state == ca_connecting) {
        return;
    }
    Netchan_Transmit(NS_CLIENT, &cls.netchan);
}

static void CL_CheckTimeout(void) {
    if (cls.state < ca_connected || cl_last_packet_time == 0) {
        return;
    }
    if (cl_realtime - cl_last_packet_time <= CL_TIMEOUT_MSEC) {
        return;
    }
    if (cls.netchan.remote_address.type == NA_IP) {
        fprintf(stderr,
                "LAN client: established connection stalled peer=%s state=%d silent_ms=%u connect_elapsed_ms=%u requests=%u\n",
                NET_AdrToString(&cls.netchan.remote_address), (int)cls.state,
                cl_realtime - cl_last_packet_time, cl_realtime - cl_connect_started,
                cl_connect_requests);
    }
    CL_Disconnect("Connection to host timed out.", true);
}

/* Set up the netchan to point at a remote server and send an initial
 * connection request.  The server will respond with an out-of-band
 * "client_connect" packet which triggers CL_ConnectionlessPacket(). */
static void CL_SanitizeUserinfoValue(cstring_t in, string_t out, uint32_t out_size) {
    uint32_t write = 0;

    if (!out || out_size == 0) {
        return;
    }
    out[0] = '\0';
    if (!in) {
        return;
    }
    for (; *in && write + 1 < out_size; in++) {
        unsigned char c = (unsigned char)*in;

        if (c == '\\' || c == '\n' || c == '\r') {
            c = ' ';
        }
        if (c < 32) {
            continue;
        }
        out[write++] = (char)c;
    }
    out[write] = '\0';
}

static void CL_SendConnectRequest(netadr_t address) {
    UINAME name;
    CL_SanitizeUserinfoValue(Cvar_String("name", "Player"), name, sizeof(name));
    if (address.type == NA_IP) {
        cl_connect_requests++;
        fprintf(stderr,
                "LAN client: sending connect request number=%u peer=%s protocol=%u attempt=%u elapsed_ms=%u\n",
                cl_connect_requests, NET_AdrToString(&address), BZ_PROTOCOL_VERSION,
                cl_connect_attempt, cl_realtime - cl_connect_started);
        Netchan_OutOfBandPrint(NS_CLIENT, address, "connect %d %u\n\\name\\%s", BZ_PROTOCOL_VERSION,
                              cl_connect_attempt, name[0] ? name : "Player");
    } else
        Netchan_OutOfBandPrint(NS_CLIENT, address, "connect %d\n\\name\\%s", BZ_PROTOCOL_VERSION, name[0] ? name : "Player");
}

/* A connect request is one datagram. Over UDP and EOS it is sent again every second until the host answers: a lost
 * request used to leave a LAN guest connecting for good, and a host ignores a request from an address it dropped less
 * than BZ_CLIENT_ZOMBIE_MSEC ago (a guest rejoining right after leaving). Loopback cannot lose it. */
static void CL_ResendConnect(void) {
    if (cls.state != ca_connecting || cls.netchan.remote_address.type == NA_LOOPBACK) return;
    if (cl_realtime - cl_connect_started > CL_TIMEOUT_MSEC) {
        if (cls.netchan.remote_address.type == NA_IP) {
            fprintf(stderr,
                    "LAN client: connect timed out peer=%s elapsed_ms=%u requests=%u; no accepted client_connect reply\n",
                    NET_AdrToString(&cls.netchan.remote_address),
                    cl_realtime - cl_connect_started, cl_connect_requests);
        }
        CL_Disconnect(cls.netchan.remote_address.type == NA_EOS ? "Internet host connection timed out." : "Connection to host timed out.", true);
    } else if (cl_realtime - cl_connect_retry >= 1000) {
        cl_connect_retry = cl_realtime;
        CL_SendConnectRequest(cls.netchan.remote_address);
    }
}

void CL_Connect(cstring_t host, unsigned short port) {
    netadr_t adr;

    if (!NET_StringToAdr(host, port, &adr)) {
        fprintf(stderr, "CL_Connect: bad server address \"%s\"\n", host);
        return;
    }
    // Loopback (localhost) needs no UDP socket — packets go through the
    // in-memory ring buffer.  Only open the socket for remote addresses.
    if (adr.type == NA_EOS && (!Online_Ready() || !Online_InLobby())) {
        fprintf(stderr, "CL_Connect: join an Internet room before connecting to its host\n");
        return;
    }
    if (adr.type == NA_IP || adr.type == NA_BROADCAST) {
        NET_ConfigSource(NS_CLIENT, true);
        if (!NET_IsConfigured(NS_CLIENT)) {
            fprintf(stderr, "CL_Connect: client UDP socket is closed, cannot connect\n");
            return;
        }
    }
    cls.netchan.remote_address = adr;
    SZ_Init(&cls.netchan.message, cls.netchan.message_buf, MAX_MSGLEN);
    Netchan_Reset(&cls.netchan);
    CL_ResetFrameHistory();
    Cbuf_CopyToDefer();
    cls.state = ca_connecting;
    // Send an out-of-band "connect" request; the server will register this
    // client slot and reply with "client_connect".
    cl_connect_started = cl_connect_retry = cl_realtime;
    uint32_t const attempt = (uint32_t)SDL_GetPerformanceCounter();
    cl_connect_attempt = attempt ? attempt : 1;
    cl_connect_requests = 0;
    CL_SendConnectRequest(adr);
    if (adr.type == NA_LOOPBACK)
        fprintf(stderr, "CL_Connect: connecting to local server via loopback\n");
    else
        fprintf(stderr, "CL_Connect: connecting to %s\n", NET_AdrToString(&adr));
}

#ifdef BZ_TESTS
/* Wait briefly for one datagram on the test host socket; returns its length or 0. */
static int CL_TestHostReceive(sizeBuf_t *packet, netadr_t *from) {
    FOR_LOOP(i, 200) {
        int r = NET_GetPacket(NS_SERVER, from, packet);
        if (r) return r;
        SDL_Delay(1);
    }
    return 0;
}

static bool CL_TestHostConnectRequest(sizeBuf_t *packet, netadr_t *from) {
    packet->cursize = packet->readcount = 0;
    if (CL_TestHostReceive(packet, from) <= 4 || MSG_ReadLong(packet) != -1) return false;
    return !strncmp(MSG_ReadString2(packet), "connect ", 8);
}

/* A LAN guest that rejoins right after leaving reaches a host that still ignores its address, and a request can be
 * lost: the connect request goes out again every second, and the guest gives up after CL_TIMEOUT_MSEC. */
TEST(client_session, udp_connect_request_is_resent_until_answered) {
    struct client_state *old_cl = MemAlloc(sizeof(cl));
    struct client_static old_cls = cls;
    void (*old_register_map)(cstring_t) = re.RegisterMap;
    uint32_t const old_realtime = cl_realtime;
    uint8_t packet_data[MAX_MSGLEN];
    sizeBuf_t packet = { .data = packet_data, .maxsize = sizeof(packet_data) };
    netadr_t from;
    char port_text[16];
    unsigned short port = 0;

    memcpy(old_cl, &cl, sizeof(cl)); memset(&cl, 0, sizeof(cl));
    re.RegisterMap = CL_TestNoRegisterMap; /* the headless test binary has no renderer */
    memset(&cls, 0, sizeof(cls));
    NET_Config(false);
    for (unsigned short p = 28190; p < 28210 && !port; p++) { /* classic and TFT shards run side by side */
        snprintf(port_text, sizeof(port_text), "%u", (unsigned)p);
        Cvar_Set("game_port", port_text);
        NET_ConfigSource(NS_SERVER, true);
        if (NET_IsConfigured(NS_SERVER)) port = p;
    }
    T_ASSERT(port);
    Cvar_Set("map", "Maps\\Lobby.w3m");

    CL_Connect("127.0.0.1", port);
    T_EQ(cls.state, ca_connecting);
    T_ASSERT(CL_TestHostConnectRequest(&packet, &from));
    cl_realtime += 999; CL_ResendConnect();
    T_EQ(CL_TestHostReceive(&packet, &from), 0); /* not before a second has passed */
    cl_realtime += 1; CL_ResendConnect();
    T_ASSERT(CL_TestHostConnectRequest(&packet, &from));
    cl_realtime += 1000; CL_ResendConnect();
    T_ASSERT(CL_TestHostConnectRequest(&packet, &from)); /* every second */

    cls.state = ca_connected; /* the host answered */
    cl_realtime += 1000; CL_ResendConnect();
    T_EQ(CL_TestHostReceive(&packet, &from), 0);

    cls.state = ca_connecting; /* never answered: give up */
    cl_realtime += CL_TIMEOUT_MSEC; CL_ResendConnect();
    T_EQ(cls.state, ca_disconnected);

    NET_Config(false);
    Cvar_Set("game_port", ""); Cvar_Set("map", "");
    re.RegisterMap = old_register_map;
    cl_realtime = old_realtime;
    memcpy(&cl, old_cl, sizeof(cl)); MemFree(old_cl); cls = old_cls;
}
#endif

/* Quitting (the window closed, Alt+F4, "quit") tells the server too, as Q2's CL_Quit_f does: a LAN guest that quit
 * from the host's lobby used to keep its slot until the host's lobby timeout. */
void CL_Shutdown(void) {
    CL_SendDisconnect();
    cls.state = ca_disconnected;
    Sys_UpdateLoadingPresentation(false, 1.0f, true);
    CL_CancelCinematicSession();
    CL_SuspendMenu();
    cl_menu_life = CL_MENU_UNLOADED;
    FOR_LOOP(modelIndex, MAX_MODELS) {
        SAFE_DELETE(cl.models[modelIndex], re.ReleaseModel);
        SAFE_DELETE(cl.portraits[modelIndex], re.ReleaseModel);
    }
    SAFE_DELETE(cl.minimap_model, re.ReleaseModel);
    FOR_LOOP(imageIndex, MAX_DYNAMIC_IMAGES) {
        SAFE_DELETE(cl.dynamicPics[imageIndex], re.ReleaseTexture);
    }
    CL_MovieShutdown();
    CL_MusicShutdown();
    V_Shutdown();
    re.Shutdown();
    S_Shutdown();
}

void CL_SendCommand(void) {
    CL_SendCmd();

    Cbuf_Execute();
}

/* Main client tick called from the platform event loop.
 * Advances the client clock, applies incoming server state, samples input,
 * sends commands, and renders the current frame. */
static void CL_SendSoundEvents(void) {
    soundEvent_t event;
    if (cls.state == ca_connected) return; /* retain loading-time events until active */
    while (cls.state != ca_active || cls.netchan.message.cursize + 64 < cls.netchan.message.maxsize) {
        if (!S_PollSoundEvent(&event)) break;
        if (cls.state != ca_active) continue;
        MSG_WriteByte(&cls.netchan.message, clc_stringcmd);
        SZ_Printf(&cls.netchan.message, "sound_event %u %u %u", event.user, event.request, event.event);
    }
}

/* Only overlap a local server tick after the client has completed asset
 * registration, the begin handshake, and its first playable snapshot. */
bool CL_LocalServerWorkerReady(void) {
    return cls.state == ca_active && cl.precache_ready && cl.refresh_prepped &&
        cl.frame.valid && !cl.loading_waiting &&
        cl.playerstate.client_ui_state == CLIENT_UI_GAME;
}

void CL_FramePrepare(uint32_t msec) {
    cl_realtime += msec;
    cl.time += msec;

    netadr_t online_host;
    if (Online_TakeConnection(&online_host)) {
        cstring_t address = NET_AdrToString(&online_host);
        Cvar_Set("connect", address);
        CL_Connect(address, 0);
    }
    if (cls.netchan.remote_address.type == NA_EOS && cls.state != ca_disconnected && !Online_InLobby())
        CL_Disconnect("The Internet room has closed.", true);
    CL_TakeServerSessionRequests();
    CL_ProcessSessionRequest();
    CL_Input();
    CL_CanvasFrame(cl_realtime);
    CL_MovieUpdate();
    CL_ReadPackets();
    CL_ResendConnect();
    CL_MusicUpdate();
    S_SetUserVolume(Cvar_Integer("s_sound", 1)
        ? Cvar_Value("s_volume", 1.0f) : 0.0f);
    CL_SendSoundEvents();
    CL_CheckTimeout();
    CL_SendCommand();
    if (cls.state == ca_connected && !cl.refresh_prepped) {
        CL_PrepRefresh();
    } else if (cls.state == ca_active) {
        CL_PrepRefresh();
    }
}

void CL_FrameRender(uint32_t msec) {
    SCR_UpdateScreen(msec);
}

void CL_Frame(uint32_t msec) {
    CL_FramePrepare(msec);
    CL_FrameRender(msec);
}

#if defined(BZ_TESTS) && defined(BZ_CLIENT_WORLD)
#include "shared/test.h"
TEST(client_sound, playback_receipts_are_reliable_ordered_and_wait_for_buffer_space) {
    sState_t *saved = malloc(sizeof(s));
    sizeBuf_t old_message = cls.netchan.message;
    int old_state = cls.state;
    uint8_t bytes[256]; int16_t out[2];
    sfxcache_t sample = { .length = 1, .loopstart = -1, .data = {1000} };
    soundPolicy_t policy = { .user = 24, .request = 731, .max_channel = 3, .max_total = 24, .max_duplicates = 4 };
    T_NOT_NULL(saved); if (!saved) return;
    *saved = s; memset(&s, 0, sizeof(s)); S_ClearSoundEvents();
    s.initialized = true; s.num_sfx = 1;
    strcpy(s.known_sfx[0].path, "receipt-test.wav"); s.known_sfx[0].cache = &sample;
    SZ_Init(&cls.netchan.message, bytes, 1); cls.state = ca_active;
    T_ASSERT(S_PlaySoundPolicy("receipt-test.wav", NULL, false, 0, 1, 0, 0, &policy));
    S_TestMix(out, 1);
    CL_SendSoundEvents(); T_EQ(cls.netchan.message.cursize, 0); /* full buffer retains events */
    SZ_Init(&cls.netchan.message, bytes, sizeof(bytes));
    cls.state = ca_connected; CL_SendSoundEvents(); T_EQ(cls.netchan.message.cursize, 0);
    cls.state = ca_active; CL_SendSoundEvents();
    FOR_LOOP(i, 3) {
        char expected[64]; snprintf(expected, sizeof(expected), "sound_event 24 731 %u", i + 1);
        T_EQ(MSG_ReadByte(&cls.netchan.message), clc_stringcmd);
        char actual[64]; MSG_ReadString(&cls.netchan.message, actual);
        T_STREQ(actual, expected);
    }
    T_EQ(cls.netchan.message.readcount, cls.netchan.message.cursize);
    S_ClearSoundEvents(); s = *saved; free(saved); cls.netchan.message = old_message; cls.state = old_state;
}
#endif
