#ifndef game_h
#define game_h

#include "../common/shared.h"
#include "../common/mpq.h"
#include "../common/game_storage.h"
#include "../common/session.h"

#define SVF_NOCLIENT 0x00000001    // don't send entity to clients, even if it has effects
#define SVF_DEADMONSTER 0x00000002    // treat as CONTENTS_DEADMONSTER for collision
#define SVF_MONSTER 0x00000004    // treat as CONTENTS_MONSTER for collision
#define SVF_STATIC_SCENERY 0x00000008 // snapshot visibility; client fog shades map doodads/destructibles independently of unit sight
#define SVF_OWNER_ONLY 0x00000010 // snapshot visibility; send only to the client selected by entityState_t.player

KNOWN_AS(client_s, gameClient_t);
KNOWN_AS(edict_s, edict_t);
KNOWN_AS(link_s, link_t);

typedef struct edict_s edict_t;

struct link_s {
    link_t *prev, *next;
};

typedef enum {
    PF_BYTE,
    PF_SHORT,
    PF_LONG,
    PF_FLOAT,
    PF_STRING,
    PF_POSITION,
    PF_DIRECTION,
    PF_ANGLE,
    PF_ENTITY,
    PF_UIFRAME,
    PF_UIWINDOWFRAME,
    PF_DATA,
} pfWriteType_t;

typedef struct {
    void const *data;
    uint32_t size;
} pfWriteData_t;

typedef enum {
    GAME_MEDIA_MODEL,
    GAME_MEDIA_IMAGE,
    GAME_MEDIA_SOUND,
    GAME_MEDIA_FONT,
} gameMediaKind_t;

typedef struct {
    gameMediaKind_t kind;
    cstring_t name;
    union {
        cstring_t sound_alias;
        uint32_t font_size;
    };
} gameMediaRequest_t;

typedef enum {
    GAME_EXTERNAL_MAP,
    GAME_EXTERNAL_QUIT,
} gameExternalAction_t;

struct game_import {
    handle_t (*MemAlloc)(long size);
    void (*MemFree)(handle_t);
    int (*RegisterMedia)(gameMediaRequest_t const *request);
    void (*EmitSound)(vec3_t const *origin, edict_t *ent, int channel, int sound_index, float volume,
                      float attenuation, float timeofs, soundPolicy_t const *policy);
    void (*MinimapPing)(edict_t *ent, vec2_t const *position, float duration, color32_t color, uint32_t flags);
    void (*LinkEntity)(edict_t *ent);
    void (*UnlinkEntity)(edict_t *ent);
    uint32_t (*BoxEdicts)(box2_t const *area, edict_t * *list, uint32_t maxcount, bool (*pred)(edict_t const *));
    void (*RequestSession)(sessionAction_t action, cstring_t arg);
    /* Resolve the same map identity used by queued map/level actions. The
     * game may use it to bind transient state to one resolved destination. */
    bool (*ResolveMap)(cstring_t arg, string_t out, uint32_t out_size);
    void (*ClearWorld)(void);
    bool (*AccessAsset)(cstring_t path, gameAssetMode_t mode, gameAssetIO_t *io);
    /* Mount/clear the highest-priority FS archive (current map MPQ). NULL clears. */
    void (*SetPriorityArchive)(handle_t archive);
    uint32_t (*GetTime)(void);
    /* Monotonic wall clock for optional subsystem diagnostics; milliseconds. */
    double (*MonotonicMilliseconds)(void);
    /* Rewind/advance the simulation clock only. sv.framenum indexes the snapshot delta
     * ring and is process state, so a loaded game must not move it. */
    void (*SetGameTime)(uint32_t time);
    /* Freeze only authoritative simulation advancement. The server keeps
     * packet processing and client transport alive while paused. */
    void (*SetPaused)(bool paused);
    /* Deferred, acknowledged requests from an external simulation controller. */
    bool (*RequestExternalTransition)(gameExternalAction_t action, cstring_t map);
    void (*multicast)(vec3_t const *origin, multicast_t to);
    void (*unicast)(edict_t *ent);
    void (*Write)(pfWriteType_t type, void const *value);

    void (*configstring)(uint32_t index, cstring_t string);
    cstring_t (*GetConfigstring)(uint32_t index);
    void (*error)(cstring_t fmt, ...);
    void (*ApplyLobbySettings)(mapInfo_t *info);

    /* Cvar access — allows the game library to read command-line/config values
     * without linking directly against common.  Returns fallback if not set. */
    cstring_t (*CvarString)(cstring_t name, cstring_t fallback);

    bool (*StoragePath)(gameStorageKind_t kind, gameStorageAccess_t access,
                        cstring_t name, string_t out, uint32_t out_size);
    bool (*EditStorage)(gameStorageKind_t kind, gameStorageEdit_t edit,
                        cstring_t name, cstring_t destination);
    uint32_t (*VisitCatalog)(gameCatalogKind_t kind, gameCatalogVisit_t visit, void *context);
    cstring_t (*ScriptScopeIdentity)(void);
};

#ifdef BZ_TESTS
/* Test fixtures can replace one registration/emission case without replacing
 * the real imports used by unrelated UI/asset work in the same test. These
 * are not module imports and are never referenced by production builds. */
typedef struct {
    int (*ModelIndex)(cstring_t);
    int (*SoundIndex)(cstring_t);
    int (*SoundIndexAlias)(cstring_t, cstring_t);
    int (*ImageIndex)(cstring_t);
    int (*FontIndex)(cstring_t, uint32_t);
    void (*Sound)(edict_t *, int, int, float, float, float);
    void (*PositionedSound)(vec3_t const *, edict_t *, int, int, float, float, float);
    void (*SoundPolicy)(vec3_t const *, edict_t *, int, int, float, float, float, soundPolicy_t const *);
} gameTestMedia_t;
extern gameTestMedia_t game_test_media;
#endif

static inline int GI_ModelIndex(struct game_import const *gi, cstring_t name) {
#ifdef BZ_TESTS
    if (game_test_media.ModelIndex) return game_test_media.ModelIndex(name);
#endif
    return gi->RegisterMedia ? gi->RegisterMedia(&(gameMediaRequest_t){
        .kind = GAME_MEDIA_MODEL, .name = name
    }) : 0;
}

static inline int GI_SoundIndex(struct game_import const *gi, cstring_t name) {
#ifdef BZ_TESTS
    if (game_test_media.SoundIndex) return game_test_media.SoundIndex(name);
#endif
    return gi->RegisterMedia ? gi->RegisterMedia(&(gameMediaRequest_t){
        .kind = GAME_MEDIA_SOUND, .name = name
    }) : 0;
}

static inline int GI_SoundIndexAlias(struct game_import const *gi, cstring_t name, cstring_t alias) {
#ifdef BZ_TESTS
    if (game_test_media.SoundIndexAlias) return game_test_media.SoundIndexAlias(name, alias);
#endif
    return gi->RegisterMedia ? gi->RegisterMedia(&(gameMediaRequest_t){
        .kind = GAME_MEDIA_SOUND, .name = name, .sound_alias = alias
    }) : 0;
}

static inline int GI_ImageIndex(struct game_import const *gi, cstring_t name) {
#ifdef BZ_TESTS
    if (game_test_media.ImageIndex) return game_test_media.ImageIndex(name);
#endif
    return gi->RegisterMedia ? gi->RegisterMedia(&(gameMediaRequest_t){
        .kind = GAME_MEDIA_IMAGE, .name = name
    }) : 0;
}

static inline int GI_FontIndex(struct game_import const *gi, cstring_t name, uint32_t size) {
#ifdef BZ_TESTS
    if (game_test_media.FontIndex) return game_test_media.FontIndex(name, size);
#endif
    return gi->RegisterMedia ? gi->RegisterMedia(&(gameMediaRequest_t){
        .kind = GAME_MEDIA_FONT, .name = name, .font_size = size
    }) : 0;
}

static inline void GI_EmitSound(struct game_import const *gi, vec3_t const *origin, edict_t *ent,
                                int channel, int index, float volume, float attenuation, float offset,
                                soundPolicy_t const *policy) {
#ifdef BZ_TESTS
    if (policy && game_test_media.SoundPolicy) {
        game_test_media.SoundPolicy(origin, ent, channel, index, volume, attenuation, offset, policy);
        return;
    }
    if (!policy && origin && game_test_media.PositionedSound) {
        game_test_media.PositionedSound(origin, ent, channel, index, volume, attenuation, offset);
        return;
    }
    if (!policy && !origin && game_test_media.Sound) {
        game_test_media.Sound(ent, channel, index, volume, attenuation, offset);
        return;
    }
#endif
    if (gi->EmitSound) gi->EmitSound(origin, ent, channel, index, volume, attenuation, offset, policy);
}

static inline handle_t Game_ReadAsset(struct game_import const *api, cstring_t path,
                                     gameAssetMode_t mode, uint32_t *size) {
    gameAssetIO_t io = { 0 };
    bool const found = api->AccessAsset && api->AccessAsset(path, mode, &io);
    if (size) *size = io.size;
    return found ? io.bytes : NULL;
}

static inline bool Game_HasAsset(struct game_import const *api, cstring_t path) {
    return api->AccessAsset && api->AccessAsset(path, GAME_ASSET_PROBE, NULL);
}

static inline bool Game_StoragePath(struct game_import const *api, gameStorageKind_t kind,
                                    gameStorageAccess_t access, cstring_t name,
                                    string_t out, uint32_t out_size) {
    if (out && out_size) out[0] = '\0';
    return api->StoragePath && api->StoragePath(kind, access, name, out, out_size);
}

/* Each linked game owns its import table. These inline call adapters do
 * not add capabilities or share engine globals with the game. */
extern struct game_import gi;

static inline handle_t Game_ReadFile(cstring_t path, uint32_t *size) {
    return Game_ReadAsset(&gi, path, GAME_ASSET_READ, size);
}
static inline handle_t Game_ReadMapFile(cstring_t path, uint32_t *size) {
    return Game_ReadAsset(&gi, path, GAME_ASSET_READ_MAP, size);
}
static inline bool Game_FileExists(cstring_t path) { return Game_HasAsset(&gi, path); }
static inline void Game_ReadLayers(cstring_t path, gameAssetLayer_t visit, void *context) {
    gameAssetIO_t io = { .visit = visit, .context = context };
    if (gi.AccessAsset) gi.AccessAsset(path, GAME_ASSET_LAYERS, &io);
}

struct client;

/* Unit UI query result (Phase 8) */
typedef struct {
    char art[256];
    char tooltip[256];
    char ubertip[512];
    char command[256];
    char hotkey;
    uint8_t x;
    uint8_t y;
    uint8_t research;
    uint8_t building_upgrade; /* unit-type morph command; uses target unit data/costs */
    uint32_t level; /* authored research level used for owner-specific tooltip costs */
    uint8_t active;
    uint8_t engaged; /* ability is active; drives the command button's edge glow */
    uint8_t disabled;
    uint8_t indicator; /* passive ability art; render as a plain texture, never a disabled button */
    uint8_t indicator_dimmed; /* indicator is unavailable until its research is completed */
    uint32_t number; /* optional command-button numeric overlay; 0 hides it */
    float cooldown; /* fraction of the ability's cooldown still remaining (0=ready, 1=just used) */
    float manacost; /* mana cost to cast this ability at its current level (0 if not a spell) */
    char alternate[256]; /* optional secondary command, normally activated by right click */
    uint8_t alternate_active; /* presentation state for the secondary command */
    uint8_t queueable; /* Shift queues this command when the game supports it */
    uint32_t cooldown_start_time; /* authoritative server milliseconds; zero when ready */
    uint32_t cooldown_end_time;   /* authoritative server milliseconds; zero when ready */
} gameCommandButton_t;

typedef struct {
    char art[256];
    char tooltip[256];
    char ubertip[512];
    uint8_t slot;
    uint32_t charges;
    float cooldown; /* remaining fraction, matching gameCommandButton_t */
    uint32_t cooldown_start_time; /* authoritative server milliseconds; zero when ready */
    uint32_t cooldown_end_time;
} gameInventoryItem_t;

typedef struct {
    char art[256];
    uint32_t starttime;
    uint32_t endtime;
    uint16_t flags;
    float progress;
} gameQueueItem_t;

typedef enum {
    GAME_CHECKPOINT_BEFORE_SAVE,
    GAME_CHECKPOINT_SAVE_COMMITTED,
    GAME_CHECKPOINT_USER_RESTORED,
    GAME_CHECKPOINT_SCRIPT_RESTORED,
} gameCheckpointPhase_t;

struct game_export {
    void (*Init)(void);
    void (*Shutdown)(void);
    void (*RunFrame)(void);
    /*Optional external-controller hooks. The server polls ExternalFrame even
     *while the simulation clock is externally owned; returned steps are
     *advanced by the server through the normal RunFrame boundary. */
    bool (*ExternalActive)(void);
    bool (*ExternalOwnsClock)(void);
    uint32_t (*ExternalFrame)(void);
    bool (*ExternalCanAdvance)(void);
    void (*ExternalStepComplete)(uint32_t steps);
    void (*ExternalMapComplete)(cstring_t map, bool success);
    cstring_t (*GetThemeValue)(cstring_t filename);
    /* Resolve a lobby map-player number to the game-owned client entity. */
    edict_t *(*ClientEntity)(uint32_t playernum);
    void (*ClientCommand)(edict_t *ent, uint32_t argc, cstring_t argv[]);
    void (*ClientInput)(edict_t *ent, inputCmd_t const *cmd);
    /* Read destination metadata and write the loading layout into the multicast buffer, before LoadMap. */
    bool (*PrepareMap)(cstring_t mapFilename);
    void (*ClientBegin)(edict_t *ent);
    /* Quake 2 ClientDisconnect: a client that completed ClientBegin has left; release what it owned. */
    void (*ClientDisconnect)(edict_t *ent);
    bool (*CanSeeEntity)(uint32_t player, edict_t const *ent);
    /* Cheap predicate, called for each visible candidate to preserve it under saturation. */
    bool (*IsSnapshotPriorityEntity)(uint32_t player, edict_t const *ent);
    void (*CustomizeEntity)(uint32_t player, edict_t const *ent, entityState_t *state);
    uint32_t (*WriteClientDatagram)(edict_t *ent, uint8_t *data, uint32_t size);
    uint32_t (*PlayerCreateMap)(void);
    bool (*LoadMap)(cstring_t mapFilename, mapLoadYield_t yield);
    bool (*SaveGame)(cstring_t filename);
    bool (*LoadGame)(cstring_t filename);
    bool (*GetSaveMap)(cstring_t filename, string_t map, uint32_t map_size);
    /* Optional checkpoint notification. Only BEFORE_SAVE can veto I/O.
     * name is the virtual filename, borrowed for the duration of the call.
     * A scripted restore is not a user restore: it uses live zone storage. */
    bool (*Checkpoint)(gameCheckpointPhase_t phase, cstring_t name);
    box2_t (*GetWorldBounds)(void);
    bool (*PathingEntityIsIgnored)(edict_t const *ent);
    
    edict_t *edicts;
    int num_edicts;
    int max_edicts;
    int max_clients;
    int edict_size;
};

struct game_export *GetGameAPI(struct game_import *game_import);

/* Invisible controllers use the same movement axes as actors, with a game-owned focus speed. */
static inline vec2_t input_move_focus(inputCmd_t const *cmd, player_t const *ps, float speed) {
    uint32_t bits = cmd->move.buttons;
    vec3_t dir = { !!(bits & BZ_MOVE_FORWARD) - !!(bits & BZ_MOVE_BACK),
        !!(bits & BZ_MOVE_LEFT) - !!(bits & BZ_MOVE_RIGHT), 0 };
    dir = Vector3_rotateAroundAxis(&dir, &(vec3_t){0, 0, 1}, DEG2RAD(ps->viewangles.z));
    vec3_t pos = Vector3_mad(&ps->vieworigin, speed * cmd->move.msec / 1000.0f, &dir);
    return (vec2_t){ pos.x, pos.y };
}

#endif
