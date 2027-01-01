#ifndef server_h
#define server_h

#include "../common/common.h"
#include "game.h"
#include "common/server_api.h"

#include "../common/mpq.h"

#define EDICT_NUM(n) ((edict_t *)((string_t)ge->edicts + ge->edict_size*(n)))
#define NUM_FOR_EDICT(e) (uint32_t)(((string_t)(e)-(string_t)ge->edicts) / ge->edict_size)

#define BZ_SIGNON_SIZE 1400 // bytes; fits a 1500-byte LAN MTU with UDP/IP headers; bounds remote startup batches
#define BZ_CLIENT_ZOMBIE_MSEC 2000 // milliseconds; Quake 2 disconnect grace period before a client slot can be reused
#define BZ_LOBBY_TIMEOUT_MSEC 45000 // milliseconds; retail 1.29 dropped a silent LAN lobby guest after 43-49 s

/* Loopback accepts engine-sized messages; a UDP or EOS datagram must fit BZ_SIGNON_SIZE with its netchan header. */
static inline uint32_t SV_DatagramLimit(struct netchan const *chan) { return chan->remote_address.type == NA_LOOPBACK ? chan->message.maxsize : MIN(chan->message.maxsize, BZ_SIGNON_SIZE - (Netchan_IsSequenced(chan) ? NETCHAN_HEADER_SIZE : 0)); }
/* Room for a startup reply. The next packet also carries the pending reliable message (a new batch, or a resend of the
 * one in flight) in front of it, so that comes off the datagram budget; it used to be added on top. */
static inline uint32_t SV_SignonLimit(struct netchan const *chan) {
    uint32_t const limit = SV_DatagramLimit(chan), pending = chan->inflight_length ? chan->inflight_length : chan->reliable.cursize;
    return chan->remote_address.type == NA_LOOPBACK ? limit : limit - MIN(limit, pending);
}

KNOWN_AS(client_frame, clientFrame_t);
KNOWN_AS(client, client_t);

typedef enum {
    ss_dead, // no map loaded
    ss_lobby, // LAN pregame lobby
    ss_loading, // spawning level edicts
    ss_game, // actively running
    ss_cinematic,
    ss_demo,
    ss_pic
} serverState_t;

typedef enum {
    cs_free,        // can be reused for a new connection
    cs_zombie,      // client has been disconnected, but don't reuse
                    // connection for a couple seconds
    cs_connected,   // has been assigned to a client_t, but not in game yet
    cs_spawned      // client is fully in game
} clientState_t;

struct client_s {
    player_t ps; // communicated by server to clients
    int ping;
    // the game dll can add anything it wants after
    // this point in the structure
};

struct edict_s {
    entityState_t s;
    gameClient_t *client;
    pathTex_t *pathtex;
    float collision;
    box2_t bounds;
    uint32_t svflags;
    uint32_t selected;
    uint32_t areanum;
    link_t area;
    bool inuse;
    box2_t areabounds;
};

struct client_frame {
    player_t ps;
    uint32_t num_entities;
    uint32_t first_entity;        // into the circular sv_packet_entities[]
    uint32_t framenum;            // sv.framenum this snapshot was built for
    bool valid;
};

struct client {
    struct client_frame frames[UPDATE_BACKUP];
    struct netchan netchan;
    clientState_t state;
    edict_t *edict; // EDICT_NUM(clientnum+1)
    uint32_t lastframe;           // frame the client is known to hold: its newest acknowledged frame, or the last one sent on loopback
    uint32_t built_frames;        // snapshots built for this client; (built_frames - 1) & UPDATE_MASK is the newest slot
    struct { uint32_t slot, ordinal; } delta_base; // where the frame named by lastframe lives, and when it was built
    struct { uint32_t sequence, framenum, slot, ordinal; } sent_frames[UPDATE_BACKUP * 4]; // netchan packet -> snapshot it carried
    uint32_t rate_clear_msec;     // svs.realtime when this client's modem link has drained its last snapshot
    uint32_t playernum;
    uint32_t lobby_slot;
    uint32_t drop_time;
    uint32_t lastmessage;         // svs.realtime of the last packet accepted from this client; lobby timeout
    uint32_t connect_attempt;     // UDP connection attempt, unchanged across lobby-to-game signon
    char userinfo[256];
    UINAME name;
};

extern struct server_static {
    struct client clients[MAX_CLIENTS];
    lobbyState_t lobby;
    entityState_t *client_entities;
    bool initialized;
    uint32_t num_clients;
    uint32_t num_client_entities;
    uint32_t next_client_entities;
    uint32_t realtime;
} svs;

typedef enum {
    SHAPETYPE_BOX,
    SHAPETYPE_PLANE,
    SHAPETYPE_SPHERE,
    SHAPETYPE_CYLINDER,
} MODELCOLLISIONSHAPETYPE;

extern struct server {
    serverState_t state;
    PATHSTR name;
    PATHSTR configstrings[MAX_CONFIGSTRINGS];
    PATHSTR sound_aliases[MAX_SOUNDS];
    bool syncstrings[MAX_CONFIGSTRINGS];
    uint32_t framenum;
    uint32_t time;
    bool paused;
    uint32_t next_frame_msec; /* real-time deadline for the next simulation frame */
    uint32_t pause_msec; /* wall-clock accumulator used only for paused keepalive snapshots */
    uint32_t keepalive; /* real-time deadline for connected clients without gameplay snapshots */
    entityState_t *baselines;
    sizeBuf_t loading; /* retained compressed loading layout for initial and late connections */
    uint16_t loading_end[3]; /* first gameplay index in each loading media pool: models, images, fonts */
    sizeBuf_t multicast;
    uint8_t multicast_buf[MAX_MSGLEN];
} sv;

/* Match Quake II's "never get more than one tic behind" scheduler policy.
 * A long blocking client/map-loading hitch is wall-clock time, not simulation
 * work that should later be replayed at render-loop speed. Preserve normal
 * sub-tick lateness, but rebase a deadline that is more than one fixed step
 * overdue before running the next game frame. */
static inline uint32_t SV_ClampSimulationDeadline(uint32_t realtime, uint32_t deadline) {
    if (realtime >= deadline && realtime - deadline > FRAMETIME) {
        return realtime;
    }
    return deadline;
}

extern struct game_export *ge;

// sv_init.c
void SV_StartLobby(cstring_t mapFilename);
bool SV_StartLocalLobby(cstring_t mapFilename);
void SV_Map(cstring_t pFilename);
void SV_CreateBaseline(void);
bool SV_LoadGame(cstring_t name, cstring_t map);
bool SV_GetScriptSaveMap(cstring_t name, string_t map, uint32_t map_size);
bool SV_LoadScriptGame(cstring_t name, cstring_t map);
bool SV_GetSaveMap(cstring_t name, string_t map, uint32_t map_size);
#ifdef WOW
uint32_t SV_PlayerCreateMap(void);
#endif
void SV_ClientConnect(void);
void SV_InitGame(void);
void SV_ReapZombieClients(void);
void SV_DropClient(client_t *cl);
bool SV_BuildLoadingScreen(void);
void SV_SendLoadingScreen(client_t *cl);
client_t *SV_FindClientByAddr(netadr_t const *from);
void SV_DirectConnect(netadr_t const *from, cstring_t userinfo, uint32_t attempt);
void SV_ConnectionlessPacket(netadr_t const *from, sizeBuf_t *msg);
void SV_LobbySetConfig(uint32_t speed, uint32_t slots, cstring_t map_name);
void SV_LobbySetSlot(uint32_t slot, lobbySlot_t const *config);
void SV_LobbyInit(cstring_t mapFilename);
void SV_LobbyClientInit(client_t *cl, cstring_t userinfo);
void SV_LobbyRemoveClient(uint32_t clientnum);
bool SV_LobbyAssignClient(uint32_t clientnum, bool host);
bool SV_LobbySetClientRace(client_t *client, playerRace_t race);
void SV_ApplyLobbySettings(mapInfo_t *info);
void SV_LobbyBroadcastSetup(void);
void SV_LobbyWriteSetup(client_t *cl);
void SV_LobbyAddCommands(void);
void SV_BuildClientFrame(client_t *client);
void SV_SendClientDatagram(client_t *client);
void SV_QueueFrameForClient(client_t *client);
uint32_t SV_WriteFrameToClient(client_t *client);
bool SV_ClientLinkBusy(client_t const *client);
void SV_AcknowledgeFrames(client_t *client);
void SV_ResetDeltaBase(client_t *client);
void SV_SetPaused(bool paused);
bool SV_HasExternalControl(void);
bool SV_NeedsFrame(void);
bool SV_RequestMap(cstring_t map);
void SV_RequestQuit(void);
void SV_ClearSessionRequests(void);
void SV_ParseClientMessage(sizeBuf_t *msg, client_t *client);
int SV_ModelIndex(cstring_t name);
int SV_SoundIndex(cstring_t name);
int SV_SoundIndexAlias(cstring_t name, cstring_t alias);
client_t *SV_ClientForEntityRecipient(edict_t *ent);
client_t *SV_ClientForEdictRecipient(edict_t *ent);
void PF_Unicast(edict_t *ent);
void SV_StartSoundPolicy(vec3_t const *origin, edict_t *ent, int channel, int sound_index, float volume,
                         float attenuation, float timeofs, soundPolicy_t const *policy);
void SV_StartSound(vec3_t const *origin, edict_t *ent, int channel, int sound_index, float volume, float attenuation,
                   float timeofs);
void SV_MinimapPing(edict_t *ent, vec2_t const *position, float duration, color32_t color, uint32_t flags);
int SV_ImageIndex(cstring_t name);
int SV_FontIndex(cstring_t name, uint32_t fontSize);
//void SV_LoadModels(void); // model animation data is loaded lazily by game modules now

// sv_game.c
void SV_WritePayload(sizeBuf_t *msg, uint8_t opcode, sizeBuf_t const *payload);
void SV_Multicast(vec3_t const *origin, multicast_t to);
void SV_InitGameProgs(void);

// sv_main.c
uint32_t SV_ConfigStringWireSize(uint32_t index);
void SV_WriteConfigString(sizeBuf_t *msg, uint32_t i);
void SV_QueuePendingConfigStrings(void);
void SV_SetConfigString(uint32_t index, cstring_t value, uint32_t len);

// sv_user.c
void SV_ExecuteUserCommand(sizeBuf_t *msg, client_t *client);
void SV_LobbyBroadcastChat(cstring_t sender, cstring_t text);
void SV_LobbyBroadcastChatFrom(uint32_t sender_client, cstring_t sender, cstring_t text);

/* Unit UI data requests (Phase 8) */
void SV_HandleUnitUIRequest(client_t *client, sizeBuf_t *msg);

// sv_world.c
/* Opt-in BZ_PROFILE_SPATIAL counters for event-driven spatial maintenance.
 * Without the compile flag the returned counters remain zero. */
typedef struct {
    uint64_t link_calls, unchanged_links, rebuilt_links;
    uint64_t area_queries, area_candidates;
} svSpatialProfile_t;
void SV_ResetSpatialProfile(void);
svSpatialProfile_t SV_GetSpatialProfile(void);
void SV_LinkEntity(edict_t *ent);
void SV_UnlinkEntity(edict_t *ent);
uint32_t SV_AreaEdicts(box2_t const *area, edict_t * *list, uint32_t maxcount, bool (*pred)(edict_t const *));
void SV_ClearWorld(void);

void SV_SaveNamed(cstring_t name);
#endif
