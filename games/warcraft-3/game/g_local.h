#ifndef g_local_h
#define g_local_h

#include <assert.h>
#include <stdlib.h>
#include <ctype.h>
#include <limits.h>
#include <float.h>

#include "common/common.h"
#include "common/weather.h"
#include "games/warcraft-3/common/terrain.h"
#include "games/warcraft-3/common/minimap.h"
#include "common/stb_fdf.h"
#include "common/stb_slk.h"
#include "server/game.h"
#include "server/routing.h"
#include "g_shared.h"
#include "g_unitrow.h"
#include "jass/jlex.h"

/* Investigative score/result traces only. Arguments are not evaluated unless
 * WC3_DEBUG_SCORE=1 enables this instrumentation for the game module. */
#ifdef BZ_WC3_DEBUG_SCORE
#define BZ_WC3_SCORE_LOG(...) G_GameResultDebug(__VA_ARGS__)
#else
#define BZ_WC3_SCORE_LOG(...) ((void)0)
#endif

#define SAFE_CALL(FUNC, ...) if (FUNC) FUNC(__VA_ARGS__)
#define ABILITY(NAME) void M_##NAME(edict_t *ent, edict_t *target)
#define SEL_SCALE 72
#define MAX_BUILD_QUEUE 7
#define MAX_EVENT_QUEUE 4096 // pending events; a map's init script can publish thousands before the first drain (power of two)
#define MAX_JASS_DIALOGS 64 // dialogs; bounds live handles, freed slots are reused; used by the JASS registry
#define MAX_JASS_DIALOG_BUTTONS 256 // buttons; bounds live handles, freed slots are reused; used by the JASS registry
#define JASS_DIALOG_SLOT_BITS 16 // bits; low id bits hold slot+1 (fits 256 buttons), high bits the reuse generation
#define MAX_JASS_DIALOG_TEXT 512 // bytes; bounds retained dialog messages; used by save and UI serialization
#define MAX_JASS_DIALOG_BUTTON_TEXT 192 // bytes; bounds retained choice labels; used by save and UI serialization
#define MAX_JASS_DIALOG_UI_BUTTONS 12 // buttons; stock template has no scrolling container; excess choices are logged
#define WC3_JASS_DIALOG_WINDOW 0x4A444C47u // window ID; JDLG tag identifies the modal JASS choice window
#define MAX_MESSAGE_SUBSCRIBERS 8 // callbacks; bounded because messages are synchronous and game-local
#define MAX_UNIT_SELECT_SOUNDS 6 // sounds; largest UnitAckSounds *What variant list in ROC/TFT data
#define WC3_SELECTION_MAX 24 // units; Reforged selection capacity, also bounds WC3 stack arrays
#define BZ_STRINGIFY_INNER(value) #value
#define BZ_STRINGIFY(value) BZ_STRINGIFY_INNER(value)
#define MAX_ENTITIES MAX_GAME_ENTITIES
#define MAX_REGION_SIZE 16
#define MAX_REGIONS 2048 // fixed region data slots; generation tokens let retired slots be reused safely
#define REGION_TOKEN_SLOT_BITS 13 // 2048 slots plus a two-bit tag; upper uintptr_t bits carry a generation
#define EVENT_TOKEN_SLOT_BITS 16 // 16384 slots plus a two-bit tag; upper bits carry a generation
#define REGION_HANDLE_ID_GENERATION_BITS 17 // keeps region GetHandleId values unique in a positive 28-bit range
#define EVENT_HANDLE_ID_GENERATION_BITS 14 // 14 slot + 14 generation bits keep region-event GetHandleId values in a positive 28-bit range
#define REGION_HANDLE_GENERATION_MAX ((1u << REGION_HANDLE_ID_GENERATION_BITS) - 1)
#define EVENT_HANDLE_GENERATION_MAX ((1u << EVENT_HANDLE_ID_GENERATION_BITS) - 1)
#define REGION_HANDLE_ID_BASE 0x10000000u
#define REGION_EVENT_HANDLE_ID_BASE 0x20000000u
#define MAX_INVENTORY 6
#define ITEM_PICKUP_RANGE 150.0f /* world units; classic contextual-pickup reach */
#ifdef WC3_DEBUG_TIMERDIALOG
#define WC3_TIMERDIALOG_LOG(...) fprintf(stderr, "WC3_TIMERDIALOG " __VA_ARGS__)
#else
#define WC3_TIMERDIALOG_LOG(...) ((void)0)
#endif

/* W3I data-set selection used by map parsing to choose authored balance overrides. */
typedef enum {
    WC3_MAP_GAME_DATA_SET_DEFAULT = 0,
    WC3_MAP_GAME_DATA_SET_CUSTOM = 1,
    WC3_MAP_GAME_DATA_SET_MELEE = 2,
} wc3MapGameDataSet_t;

/* Map data-prefix parser output; keeps version and selected table prefix together. */
typedef struct {
    mapInfo_t const *info;
    uint32_t version;
    string_t out;
    uint32_t size;
} wc3MapGameDataPrefixParams_t;

#define ITEM_DROP_RANGE 150.0f   /* world units; point-drop reach before the carrier must move */
#define MAX_SHOP_STOCK 24 // entries; exceeds Blizzard.j's default 11 item slots; bounds persisted shop merchandise
#define MAX_CARGO 8
#define MAX_HERO_ABILITIES 5 // Three standard skills, ultimate, and the Hero Attribute Bonus ability.
#define MAX_ABILITIES 48 // runtime skills including grants from object-data spell books
#define MAX_UNIT_COOLDOWNS 16 // independent per-unit ability cooldown records; does not consume buff/status capacity
#define MAX_UNIT_STATUSES 16
#define WC3_MANA_OVERCHARGE_LIMIT 2.0f // multiplier; Siphon Mana may reach twice normal max (patch 1.17)
#define PLAYER_TEXT_BACKUP 16
#define PLAYER_TEXT_MASK (PLAYER_TEXT_BACKUP - 1)
#define MAX_START_PRIO 16 // slots; one possible priority entry per WC3 player start location
#define MAX_PLAYER_TECH_STATE 256 // slots; NightElfX02 scripts 137 distinct techs for one player, exceeding the former 128; game-local only, not a network contract

#define FILTER_EDICTS(ENT, CONDITION) \
for (edict_t *ENT = globals.edicts; \
ENT - globals.edicts < globals.num_edicts; \
ENT++) if (CONDITION)

#define PLAYER_NUM(player_t) (player_t->number)
#define PLAYER_ENT(player_t) G_GetPlayerEntityByNumber(PLAYER_NUM(player_t))
#define PLAYER_CLIENT(player_t) G_GetPlayerClientByNumber(PLAYER_NUM(player_t))

#define UI_CHILD_VALUE(NAME, PARENT, VALUE, ...) \
frameDef_t *NAME = UI_FindChildFrame(PARENT, #NAME); \
if (NAME) { \
    UI_Set##VALUE(NAME, __VA_ARGS__); \
} else { \
    fprintf(stderr, #NAME " not found");\
}

#define UI_WRITE_LAYER(ent, BuildUI, layer, ...) do { \
    UI_SetCurrentClient((ent)->client); \
    UI_WriteStart(layer); \
    BuildUI((ent)->client, ##__VA_ARGS__); \
    gi.Write(PF_LONG, &(int32_t){0}); \
    gi.Write(PF_SHORT, &(int32_t){0}); \
    gi.unicast(ent); \
    UI_SetCurrentClient(NULL); \
} while (0)


#define FOR_SELECTED_UNITS(client_t, ENT) \
FILTER_EDICTS(ENT, G_IsEntitySelected(client_t, ENT))

#define FOR_CONTROLLABLE_SELECTED_UNITS(client_t, ENT) \
FILTER_EDICTS(ENT, G_IsEntitySelected(client_t, ENT) && G_UnitCanControl(client_t, ENT))

struct jass_function;
KNOWN_AS(jass_s, jass_t);
KNOWN_AS(gcamerasetup_s, camerasetup_t);
KNOWN_AS(gregion_s, region_t);
KNOWN_AS(gevent_s, event_t);
KNOWN_AS(gtrigger_s, trigger_t);
KNOWN_AS(gtimer_s, gtimer_t);
KNOWN_AS(gtimerdialog_s, timerdialog_t);
KNOWN_AS(gleaderboard_s, leaderboard_t);
KNOWN_AS(gmultiboard_s, multiboard_t);
KNOWN_AS(gmultiboarditem_s, multiboardItem_t);
KNOWN_AS(gtexttag_s, texttag_t);
KNOWN_AS(ghashtable_s, hashtable_t);
KNOWN_AS(gquest_s, quest_t);
KNOWN_AS(gquestitem_s, questItem_t);

/* Shared build/research availability result used by command validation and HUD buttons. */
typedef enum {
    BUILD_COMMAND_ABSENT,
    BUILD_COMMAND_HIDDEN,
    BUILD_COMMAND_DISABLED,      /* visible but inert: unmet prerequisite */
    BUILD_COMMAND_UNAFFORDABLE,  /* visible/clickable: report resource shortage */
    BUILD_COMMAND_AVAILABLE,
} buildCommandState_t;

/* Cost-query inputs/outputs passed through the building upgrade ability dispatch. */
typedef struct {
    edict_t const *building;
    uint32_t unit_id;
    int32_t *gold, *lumber, *food;
} buildingUpgradeCostParams_t;

/* Upgrade command validation context, including the player-facing rejection buffer. */
typedef struct {
    gameClient_t *client;
    edict_t *producer;
    uint32_t unit_id;
    string_t reason;
    uint32_t reason_size;
} buildingUpgradeCommandParams_t;

/* Placement rejection categories shared by construction validation and cursor feedback. */
typedef enum {
    PLACE_OK,
    PLACE_INVALID_BUILDING,
    PLACE_TERRAIN_BLOCKED,
    PLACE_UNIT_BLOCKED,
    PLACE_REQUIRED_PATHING_MISSING,
    PLACE_REQUIRES_BLIGHT,
    PLACE_TOO_CLOSE_TO_GOLD_MINE,
    PLACE_OUT_OF_BOUNDS,
    PLACE_REQUIRED_PARENT_MISSING,
} buildPlacementResult_t;

/* Construction ownership strategy chosen from the builder/race or Tiny item ability. */
typedef enum {
    CONSTRUCTION_NONE,
    CONSTRUCTION_HUMAN,
    CONSTRUCTION_ORC,
    CONSTRUCTION_UNDEAD,
    CONSTRUCTION_NIGHTELF,
    CONSTRUCTION_NAGA,
    CONSTRUCTION_TINY, /* item-owned autonomous construction */
} constructionType_t;

/* Player-owned researched, queued and allowed tech counts used by production and requirements. */
typedef struct {
    uint32_t id;
    int32_t researched;
    int32_t in_progress;
    int32_t max_allowed; /* -1 = unlimited/default */
} playerTechState_t;

/* Game-authored targeting callbacks and item identity retained while the command cursor is armed. */
typedef struct {
    uint32_t build_project; /* transient player cursor rawcode; worker intent belongs to orders */
    bool (*on_entity_selected)(edict_t *, edict_t *);
    bool (*on_location_selected)(edict_t *, vec2_t const *);
    void (*cmdbutton)(edict_t *, uint32_t);
    void (*refresh)(edict_t *);
    uint32_t ability_code;
    edict_t *ability_item;      /* originating carried item for an asynchronous item command */
    uint32_t ability_item_spawn_time;
    bool supports_order_queue; /* active target mode accepts Shift chaining */
    bool order_queued;         /* transient modifier for the current target callback */
    bool order_queue_chained;  /* successful Shift target keeps this mode armed until Shift release */
    bool ability_off;          /* command-card separate-off variant selected for this dispatch */
    edict_t *dragged_item;      /* transient inventory item carried by the cursor for a drop order */
    uint32_t dragged_item_spawn_time;
} menu_t;
typedef menu_t clientMenu_s;

/* Shared per-unit ability/AI lifecycle bits; consumed by simulation and order eligibility. */
enum {
    AI_HOLD_FRAME = 1 << 0,
    AI_FLYING     = 1 << 1,  /* air-layer unit (movetp "fly"): ignores ground collision */
    AI_IMMOBILE   = 1 << 2,  /* fixed unit: may act, but never translates or changes facing */
    AI_AUTOCAST_REPAIR = 1 << 3, /* persisted Repair-family autocast toggle */
    AI_AUTOCAST_ACTIVE = 1 << 4, /* fast unit-wide marker: some autocast ability is enabled */
    AI_ILLUSION    = 1 << 5,  /* summoned copy created by illusion abilities */
    AI_SLEEPING    = 1 << 6,  /* neutral creep is dormant; wakes on enemy proximity */
    AI_CORPSE_UNRAISABLE = 1 << 7, /* corpse lifecycle; sacrifice or temporary summon cannot be raised */
    AI_CORPSE_NO_DECAY = 1 << 8, /* corpse lifecycle; remove after death animation instead of corpse window */
    AI_CORPSE_RESERVED = 1 << 9, /* corpse lifecycle; an active consuming ability owns this corpse */
    AI_CORPSE_IN_CARGO = 1 << 10, /* corpse lifecycle; stored in a Meat Wagon cargo slot */
    AI_PROJECTILE_FIXED_TARGET = 1 << 11, /* projectile flies to channel.origin snapshot rather than homing */
    AI_SOUL_TRAPPED = 1 << 12, /* entity remains alive but leaves world interaction until Soul Trap release */
    AI_SUMMON_EXPLODES_ON_DEATH = 1 << 13, /* spirit/beast summon magical death effect, no corpse */
    AI_SCRIPT_EXPLODED = 1 << 14, /* SetUnitExploded: SpecialArt death effect instead of corpse */
    AI_PROJECTILE_DEATH_PRESENTATION = 1 << 15, /* projectile is playing its authored impact/death sequence */
    AI_DEVOURING = 1 << 16, /* owns an active Devour digestion thinker */
    AI_DEVOURED = 1 << 17, /* swallowed living unit: off-world until release or digestion */
    AI_TRANSMUTE_NO_BOUNTY = 1 << 18, /* transient death-policy bit set only during Transmute conversion */
};

/* Authored damage category indexing combat armor multipliers; values match WC3 table order. */
typedef enum {
    ATK_NONE,
    ATK_NORMAL,
    ATK_PIERCE,
    ATK_SIEGE,
    ATK_SPELLS,
    ATK_CHAOS,
    ATK_MAGIC,
    ATK_HERO,
} attackType_t;

/* Authored weapon delivery mode selecting melee, missile, bounce or artillery attack behavior. */
typedef enum {
    WPN_NONE,
    WPN_NORMAL,
    WPN_INSTANT,
    WPN_ARTILLERY,
    WPN_ALINE,
    WPN_MISSILE,
    WPN_MSPLASH,
    WPN_MBOUNCE,
    WPN_MLINE,
} weaponType_t;


/* Directional JASS alliance slots consumed by control, vision, targeting and resource policies. */
typedef enum {
    ALLIANCE_PASSIVE = 0,
    ALLIANCE_HELP_REQUEST = 1,
    ALLIANCE_HELP_RESPONSE = 2,
    ALLIANCE_SHARED_XP = 3,
    ALLIANCE_SHARED_SPELLS = 4,
    ALLIANCE_SHARED_VISION = 5,
    ALLIANCE_SHARED_CONTROL = 6,
    ALLIANCE_SHARED_ADVANCED_CONTROL = 7,
    ALLIANCE_RESCUABLE = 8,
    ALLIANCE_SHARED_VISION_FORCED = 9,
} PLAYERALLIANCE;

/* Recipient-relative relationship used by target masks and presentation. */
typedef enum {
    SELECT_RELATION_FRIEND,
    SELECT_RELATION_NEUTRAL,
    SELECT_RELATION_ENEMY,
} selectionRelation_t;

/* Runtime entity target category used by ability masks, collision and interaction dispatch. */
typedef enum {
    TARG_NONE,
    TARG_AIR,
    TARG_ALIVE,
    TARG_ALLIES,
    TARG_DEAD,
    TARG_DEBRIS,
    TARG_ENEMIES,
    TARG_GROUND,
    TARG_HERO,
    TARG_INVULNERABLE,
    TARG_ITEM,
    TARG_MECHANICAL,
    TARG_NEUTRAL,
    TARG_NONHERO,
    TARG_NONSAPPER,
    TARG_NOTSELF,
    TARG_ORGANIC,
    TARG_PLAYERUNITS,
    TARG_SAPPER,
    TARG_SELF,
    TARG_STRUCTURE,
    TARG_TERRAIN,
    TARG_TREE,
    TARG_VULNERABLE,
    TARG_WALL,
    TARG_WARD,
    TARG_ANCIENT,
    TARG_NONANCIENT,
    TARG_FRIEND,
    TARG_BRIDGE,
    TARG_DECORATION,
} TARGTYPE;

/* Warcraft common.j targetflag bits used by UnitWeapons ua1g/ua2g. */
enum {
    WC3_TARGET_FLAG_NONE       = 1u,
    WC3_TARGET_FLAG_GROUND     = 2u,
    WC3_TARGET_FLAG_AIR        = 4u,
    WC3_TARGET_FLAG_STRUCTURE  = 8u,
    WC3_TARGET_FLAG_WARD       = 16u,
    WC3_TARGET_FLAG_ITEM       = 32u,
    WC3_TARGET_FLAG_TREE       = 64u,
    WC3_TARGET_FLAG_WALL       = 128u,
    WC3_TARGET_FLAG_DEBRIS     = 256u,
    WC3_TARGET_FLAG_DECORATION = 512u,
    WC3_TARGET_FLAG_BRIDGE     = 1024u,
};

/* Physics movement mode selecting missile, ground or other simulation integration. */
typedef enum {
    MOVETYPE_NONE,            // never moves
    MOVETYPE_NOCLIP,          // origin and angles change with no interaction
    MOVETYPE_PUSH,            // no clip to world, push on box contact
    MOVETYPE_STOP,            // no clip to world, stops on box contact
    MOVETYPE_WALK,            // gravity
    MOVETYPE_STEP,            // gravity, special edge handling
    MOVETYPE_FLY,
    MOVETYPE_TOSS,            // gravity
    MOVETYPE_FLYMISSILE,      // extra size to monsters
    MOVETYPE_LINK,
    MOVETYPE_BOUNCE
} MOVETYPE;

enum {
    WC3_GAME_STATE_TIME_OF_DAY = 2,
};

/* JASS numeric comparison ABI used by variable/state limit event evaluation. */
typedef enum {
    WC3_LIMITOP_LESS_THAN = 0,
    WC3_LIMITOP_LESS_THAN_OR_EQUAL = 1,
    WC3_LIMITOP_EQUAL = 2,
    WC3_LIMITOP_GREATER_THAN_OR_EQUAL = 3,
    WC3_LIMITOP_GREATER_THAN = 4,
    WC3_LIMITOP_NOT_EQUAL = 5,
} WC3LIMITOP;

/* common.j playerscore ids.  Keep the numeric order stable: JASS passes these
 * handles back to GetPlayerScore and the score screen consumes the same state. */
typedef enum {
    WC3_PLAYER_SCORE_UNITS_TRAINED = 0,
    WC3_PLAYER_SCORE_UNITS_KILLED,
    WC3_PLAYER_SCORE_STRUCT_BUILT,
    WC3_PLAYER_SCORE_STRUCT_RAZED,
    WC3_PLAYER_SCORE_TECH_PERCENT,
    WC3_PLAYER_SCORE_FOOD_MAXPROD,
    WC3_PLAYER_SCORE_FOOD_MAXUSED,
    WC3_PLAYER_SCORE_HEROES_KILLED,
    WC3_PLAYER_SCORE_ITEMS_GAINED,
    WC3_PLAYER_SCORE_MERCS_HIRED,
    WC3_PLAYER_SCORE_GOLD_MINED_TOTAL,
    WC3_PLAYER_SCORE_GOLD_MINED_UPKEEP,
    WC3_PLAYER_SCORE_GOLD_LOST_UPKEEP,
    WC3_PLAYER_SCORE_GOLD_LOST_TAX,
    WC3_PLAYER_SCORE_GOLD_GIVEN,
    WC3_PLAYER_SCORE_GOLD_RECEIVED,
    WC3_PLAYER_SCORE_LUMBER_TOTAL,
    WC3_PLAYER_SCORE_LUMBER_LOST_UPKEEP,
    WC3_PLAYER_SCORE_LUMBER_LOST_TAX,
    WC3_PLAYER_SCORE_LUMBER_GIVEN,
    WC3_PLAYER_SCORE_LUMBER_RECEIVED,
    WC3_PLAYER_SCORE_UNIT_TOTAL,
    WC3_PLAYER_SCORE_HERO_TOTAL,
    WC3_PLAYER_SCORE_RESOURCE_TOTAL,
    WC3_PLAYER_SCORE_TOTAL,
    WC3_PLAYER_SCORE_COUNT
} WC3PLAYERSCORE;

/* JASS event ABI numbers: reserved/unsupported events must retain their numeric slots. */
typedef enum {
    EVENT_GAME_VICTORY = 0,
    EVENT_GAME_END_LEVEL = 1,
    EVENT_GAME_VARIABLE_LIMIT = 2,
    EVENT_GAME_STATE_LIMIT = 3,
    EVENT_GAME_TIMER_EXPIRED = 4,
    EVENT_GAME_ENTER_REGION = 5,
    EVENT_GAME_LEAVE_REGION = 6,
    EVENT_GAME_TRACKABLE_HIT = 7,
    EVENT_GAME_TRACKABLE_TRACK = 8,
    EVENT_GAME_SHOW_SKILL = 9,
    EVENT_GAME_BUILD_SUBMENU = 10,
    EVENT_GAME_LOADED = 256,
    EVENT_GAME_SAVE = 259,
    EVENT_PLAYER_STATE_LIMIT = 11,
    EVENT_PLAYER_ALLIANCE_CHANGED = 12,
    EVENT_PLAYER_DEFEAT = 13,
    EVENT_PLAYER_VICTORY = 14,
    EVENT_PLAYER_LEAVE = 15,
    EVENT_PLAYER_CHAT = 16,
    EVENT_PLAYER_END_CINEMATIC = 17,
    EVENT_PLAYER_UNIT_ATTACKED = 18,
    EVENT_PLAYER_UNIT_RESCUED = 19,
    EVENT_PLAYER_UNIT_DEATH = 20,
    EVENT_PLAYER_UNIT_DECAY = 21,
    EVENT_PLAYER_UNIT_DETECTED = 22,
    EVENT_PLAYER_UNIT_HIDDEN = 23,
    EVENT_PLAYER_UNIT_SELECTED = 24,
    EVENT_PLAYER_UNIT_DESELECTED = 25,
    EVENT_PLAYER_UNIT_CONSTRUCT_START = 26,
    EVENT_PLAYER_UNIT_CONSTRUCT_CANCEL = 27,
    EVENT_PLAYER_UNIT_CONSTRUCT_FINISH = 28,
    EVENT_PLAYER_UNIT_UPGRADE_START = 29,
    EVENT_PLAYER_UNIT_UPGRADE_CANCEL = 30,
    EVENT_PLAYER_UNIT_UPGRADE_FINISH = 31,
    EVENT_PLAYER_UNIT_TRAIN_START = 32,
    EVENT_PLAYER_UNIT_TRAIN_CANCEL = 33,
    EVENT_PLAYER_UNIT_TRAIN_FINISH = 34,
    EVENT_PLAYER_UNIT_RESEARCH_START = 35,
    EVENT_PLAYER_UNIT_RESEARCH_CANCEL = 36,
    EVENT_PLAYER_UNIT_RESEARCH_FINISH = 37,
    EVENT_PLAYER_UNIT_ISSUED_ORDER = 38,
    EVENT_PLAYER_UNIT_ISSUED_POINT_ORDER = 39,
    EVENT_PLAYER_UNIT_ISSUED_TARGET_ORDER = 40,
    EVENT_PLAYER_UNIT_ISSUED_UNIT_ORDER = 40,    // for compat
    EVENT_PLAYER_HERO_LEVEL = 41,
    EVENT_PLAYER_HERO_SKILL = 42,
    EVENT_PLAYER_HERO_REVIVABLE = 43,
    EVENT_PLAYER_HERO_REVIVE_START = 44,
    EVENT_PLAYER_HERO_REVIVE_CANCEL = 45,
    EVENT_PLAYER_HERO_REVIVE_FINISH = 46,
    EVENT_PLAYER_UNIT_SUMMON = 47,
    EVENT_PLAYER_UNIT_DROP_ITEM = 48,
    EVENT_PLAYER_UNIT_PICKUP_ITEM = 49,
    EVENT_PLAYER_UNIT_USE_ITEM = 50,
    EVENT_PLAYER_UNIT_LOADED = 51,
    EVENT_UNIT_DAMAGED = 52,
    EVENT_UNIT_DEATH = 53,
    EVENT_UNIT_DECAY = 54,
    EVENT_UNIT_DETECTED = 55,
    EVENT_UNIT_HIDDEN = 56,
    EVENT_UNIT_SELECTED = 57,
    EVENT_UNIT_DESELECTED = 58,
    EVENT_UNIT_STATE_LIMIT = 59,
    EVENT_UNIT_ACQUIRED_TARGET = 60,
    EVENT_UNIT_TARGET_IN_RANGE = 61,
    EVENT_UNIT_ATTACKED = 62,
    EVENT_UNIT_RESCUED = 63,
    EVENT_UNIT_CONSTRUCT_CANCEL = 64,
    EVENT_UNIT_CONSTRUCT_FINISH = 65,
    EVENT_UNIT_UPGRADE_START = 66,
    EVENT_UNIT_UPGRADE_CANCEL = 67,
    EVENT_UNIT_UPGRADE_FINISH = 68,
    EVENT_UNIT_TRAIN_START = 69,
    EVENT_UNIT_TRAIN_CANCEL = 70,
    EVENT_UNIT_TRAIN_FINISH = 71,
    EVENT_UNIT_RESEARCH_START = 72,
    EVENT_UNIT_RESEARCH_CANCEL = 73,
    EVENT_UNIT_RESEARCH_FINISH = 74,
    EVENT_UNIT_ISSUED_ORDER = 75,
    EVENT_UNIT_ISSUED_POINT_ORDER = 76,
    EVENT_UNIT_ISSUED_TARGET_ORDER = 77,
    EVENT_UNIT_HERO_LEVEL = 78,
    EVENT_UNIT_HERO_SKILL = 79,
    EVENT_UNIT_HERO_REVIVABLE = 80,
    EVENT_UNIT_HERO_REVIVE_START = 81,
    EVENT_UNIT_HERO_REVIVE_CANCEL = 82,
    EVENT_UNIT_HERO_REVIVE_FINISH = 83,
    EVENT_UNIT_SUMMON = 84,
    EVENT_UNIT_DROP_ITEM = 85,
    EVENT_UNIT_PICKUP_ITEM = 86,
    EVENT_UNIT_USE_ITEM = 87,
    EVENT_UNIT_LOADED = 88,
    EVENT_WIDGET_DEATH = 89,
    EVENT_DIALOG_BUTTON_CLICK = 90,
    EVENT_DIALOG_CLICK = 91,

    /* Retail common.j event values after the player mouse events were added. */
    EVENT_PLAYER_UNIT_SELL = 272,
    EVENT_PLAYER_UNIT_CHANGE_OWNER = 273,
    EVENT_PLAYER_UNIT_SELL_ITEM = 274,
    EVENT_PLAYER_UNIT_SPELL_CHANNEL = 275,
    EVENT_PLAYER_UNIT_SPELL_CAST = 276,
    EVENT_PLAYER_UNIT_SPELL_EFFECT = 277,
    EVENT_PLAYER_UNIT_SPELL_FINISH = 278,
    EVENT_PLAYER_UNIT_SPELL_ENDCAST = 279,
    EVENT_PLAYER_UNIT_PAWN_ITEM = 280,
    EVENT_UNIT_SELL = 289,
    EVENT_UNIT_CHANGE_OWNER = 290,
    EVENT_UNIT_SELL_ITEM = 291,
    EVENT_UNIT_SPELL_CHANNEL = 292,
    EVENT_UNIT_SPELL_CAST = 293,
    EVENT_UNIT_SPELL_EFFECT = 294,
    EVENT_UNIT_SPELL_FINISH = 295,
    EVENT_UNIT_SPELL_ENDCAST = 296,
    EVENT_UNIT_PAWN_ITEM = 297,

    /* The ownership-change payload carries previous owner + 1 (zero stays
     * reserved), while the event type matches the retail common.j value above. */

    /* Player-unit damaged mirrors EVENT_UNIT_DAMAGED (52) at retail id 308. */
    EVENT_PLAYER_UNIT_DAMAGED = 308,

    EVENT_UNIT_IN_RANGE = 92,
} EVENTTYPE;

/* struct uiFrameDef_s is defined in common/stb_fdf.h (shared with UI module) */

struct gregion_s {
    box2_t rects[MAX_REGION_SIZE];
    uint32_t num_rects;
    uint8_t inuse;
    uint32_t generation;
    uint8_t exhausted;
};

/* Raven morph altitude phase, independent of the unit's currently executing order. */
typedef enum {
    RAVEN_RISE_NONE,
    RAVEN_RISE_AFTER_MORPH,
    RAVEN_RISE_ACTIVE,
} ravenRiseState_t;

/* Ensnare landing/restoration phase; retains the original flyer altitude across immobilization. */
typedef enum {
    ENSNARE_HEIGHT_NONE,
    ENSNARE_HEIGHT_LAND,
    ENSNARE_HEIGHT_RISE,
} ensnareHeightState_t;

/* JASS camera setup handle; authored scalar fields can be applied or interpolated onto a player. */
struct gcamerasetup_s {
    float target_distance;
    float far_z;
    float near_z;
//    float angle_of_attack;
    float fov;      /* vertical field of view in degrees */
//    float roll;
//    float rotations;
    float z_offset;
    vec3_t viewangles;
    vec2_t position;
};

#define WC3_MESSAGE_LOG_MAX_ENTRIES 128 // entries; bounded per-client message history for the Message Log dialog
#define WC3_MESSAGE_LOG_ENTRY_SIZE 1024 // bytes; maximum stored Message Log entry length
#define WC3_MUSIC_NAME_MAX 2048 // bytes; resolved later per recipient through war3skins/Music.SLK

/* Game music request origin controlling playlist resolution and restoration priority. */
typedef enum {
    WC3_MUSIC_SOURCE_NONE = 0,
    WC3_MUSIC_SOURCE_MAP,
    WC3_MUSIC_SOURCE_EXPLICIT,
    WC3_MUSIC_SOURCE_THEMATIC,
} wc3MusicSource_t;

/* Saved ordinary-playlist state restored after a temporary cinematic/music override. */
typedef struct {
    char name[WC3_MUSIC_NAME_MAX];
    wc3MusicSource_t source;
    bool random;
    int32_t index;
    int32_t position_ms;
    int32_t fade_ms;
    uint32_t played_mask;
    bool paused;
    uint32_t session_id;
    bool valid;
} wc3MusicRestore_t;

/* Per-player music selection and synchronization state authored by the game for svc_music. */
typedef struct {
    char map_name[WC3_MUSIC_NAME_MAX];
    bool map_random;
    int32_t map_index;
    uint32_t map_session_id;

    char current_name[WC3_MUSIC_NAME_MAX];
    wc3MusicSource_t current_source;
    bool current_random;
    int32_t current_index;
    int32_t current_position_ms;
    int32_t current_fade_ms;
    uint32_t current_played_mask;
    bool paused;
    uint32_t current_session_id;
    uint32_t session_serial;

    wc3MusicRestore_t thematic_restore;

    int32_t volume;
    int32_t thematic_volume;
} wc3MusicState_t;

/* Independent target/eye noise channels evaluated by the game camera sampler. */
typedef enum { CAMERA_NOISE_TARGET, CAMERA_NOISE_SOURCE, CAMERA_NOISE_COUNT } cameraNoiseSlot_t;
/* What camera.target_controller drives; meaningless while that pointer is NULL. */
typedef enum {
    CAMERA_TARGET_FOLLOW,        // SetCameraTargetController: the look-at target tracks the unit
    CAMERA_TARGET_FOLLOW_FACING, // same, and the camera rotation inherits the unit's facing
    CAMERA_TARGET_ORIENT,        // SetCameraOrientController: the source stays at orient_eye and turns toward the unit
} cameraTargetMode_t;

/* Conservative viewport size until runtime row metrics can be verified against retail.
 * FDF only authors the fixed header and scrollbar, not dynamic row geometry. */
#define WC3_SCORE_VISIBLE_ROWS 10u
/* Native Heroes-page column fits four individual portrait/level pairs.
 * Hero count still tracks all currently owned instances if a map exceeds this. */
#define WC3_SCORE_HERO_PORTRAITS 4u

/* Authoritative per-player score ledger updated by economy, combat and mission result events. */
typedef struct {
    /* Raw engine-owned score counters.  Aggregate score formulas stay separate
     * until their retail weighting is established. */
    uint32_t values[WC3_PLAYER_SCORE_COUNT];
    /* Earned XP has no common.j PLAYER_SCORE_* id; persist independently.
     * Heroes Used is a current-entity presentation, not a persisted counter. */
    uint32_t experience_gained;
    /* Cost-weighted event totals; counts above remain separate for retail tabs. */
    uint32_t unit_value_produced, unit_value_killed, structure_value_built, structure_value_razed;
} wc3PlayerScoreState_t;

/* Transient, immutable outgoing-match presentation. Never serialized in
 * gameClient_t or level: a zone save must not resurrect an old score modal. */
typedef struct {
    uint32_t entity, rawcode, level;
    char art[MAX_PATHLEN]; /* copy authored portrait art before unloading the map */
} wc3ScoreHeroSnapshot_t;

/* Player score-screen row combining ledger values with frozen Hero summaries. */
typedef struct {
    uint32_t number, race, team, color;
    char name[64];
    int32_t values[WC3_PLAYER_SCORE_COUNT];
    uint32_t hero_count, experience_gained;
    wc3ScoreHeroSnapshot_t heroes[WC3_SCORE_HERO_PORTRAITS];
} wc3ScorePlayerSnapshot_t;

/* Mission-end score snapshot consumed by the game-authored score UI after teardown. */
typedef struct {
    uint32_t count;
    uint32_t elapsed_ms; /* frozen gameplay time; never use wall clock after modal pause */
    wc3ScorePlayerSnapshot_t players[MAX_PLAYERS];
} wc3ScoreSnapshot_t;

/* Persistent player-native state, initialized by spawn and consumed by JASS, score, economy and HUD. */
typedef struct {
    uint32_t race_pref, controller;
    uint8_t tax[MAX_PLAYERS][PLAYERSTATE_LUMBER_GATHERED + 1];
    float handicap, handicap_xp;
    bool race_selectable, on_score_screen;
    /* An explicit false differs from the default (unspecified) setting. */
    bool on_score_screen_set;
    bool removed;
    uint8_t pending_game_result; /* 0 = none, PLAYER_GAME_RESULT_* + 1 while fallback UI is deferred */
    uint32_t pending_game_result_event; /* level.events.read must reach this write ordinal before fallback UI */
    char name[MAX_PATHLEN];
    uint32_t *disabled_abilities; /* SetPlayerAbilityAvailable(false) rawcodes */
    uint32_t disabled_ability_count;
    size_t disabled_ability_capacity;
} playerScript_t;

/* Server camera samples and independent controllers; g_main/JASS evaluate them into player-state results. */
typedef struct clientCamera_s {
    camerasetup_t state;
    camerasetup_t old_state;
    float target_height;
    uint32_t start_time;
    uint32_t end_time;
    vec2_t quick_position; /* SetCameraQuickPosition spacebar target; does not move the camera */
    bool quick_position_set;
    edict_t *target_controller;
    vec2_t target_offset;
    cameraTargetMode_t target_mode;
    vec3_t orient_eye;       /* fixed camera source captured by SetCameraOrientController */
    /* Timed endpoint pan and continuous velocity have independent clocks/semantics. */
    struct {
        bool active;
        uint32_t time; /* simulation ms at capture of start */
        vec2_t start, destination; /* world coordinates */
        vec2_t rate; /* world units per second: strafe/forward */
    } pan;
    /* CameraSet*Noise[Ex] parameters. The game evaluates them every server frame into
     * ps.viewoffset/ps.eyeoffset; the client never sees magnitude, velocity or vertOnly. */
    struct { float magnitude, velocity; bool vert_only; } noise[CAMERA_NOISE_COUNT];
} clientCamera_t;

/* HUD selection identity/count/XP cache; live health and mana are player-state bindings. */
typedef struct {
    uint32_t entity;
    int32_t count; /* zero for a single portrait; -1 for a building queue */
    int32_t xp;     /* hero experience, so the XP/attribute display updates live */
} infoPanelCache_t;

/* Last authored resource values; changed values invalidate the resource-bar layout. */
typedef struct {
    int32_t gold;
    int32_t lumber;
    int32_t food_used;
    int32_t food_cap;
    int32_t gold_rate;
    int32_t lumber_rate;
    uint32_t quest_until;
    UICANVASCLASS canvas; /* class the console chrome was last authored for */
} resourceBarCache_t;

/* Game-authored HUD vitals: no world position or fog state crosses this channel.
 * A roster entry is retained only until its owner's next dirty HUD rebuild. */
typedef struct {
    uint32_t entity, spawn_time;
    uint8_t hp, mana, has_mana;
} unitShortcutVital_t;

/* Client-specific visible shortcut roster, cached between event-driven rebuilds.
 * The pointer/count are runtime-only and must not be saved. */
typedef struct {
    bool dirty;
    uint32_t last_idle_worker;
    unitShortcutVital_t *vitals;
    uint32_t vital_count;
    uint32_t vital_sweep_cursor;
    uint32_t vital_sweep_frame;
} unitShortcutState_t;

/* Timed per-player dialogue text retained until its simulation deadline. */
typedef struct {
    vec2_t position;
    uint32_t end_time;        /* game time (ms), 0 = inactive */
    char text[1024];
} playerMessage_t;

/* Eligibility to append within a native's simulation tick. The visible
 * composite is saved as ordinary playerMessage_t; this cursor is not. */
typedef struct {
    uint32_t frame, start_time;
    float duration;
} timedTextBatch_t;

/* Bounded per-player message history retained independently of on-screen dialogue expiry. */
typedef struct {
    char entries[WC3_MESSAGE_LOG_MAX_ENTRIES][WC3_MESSAGE_LOG_ENTRY_SIZE];
    uint32_t first;
    uint32_t count;
} messageLog_t;

typedef enum {
    CLIENT_REPEAT_ACTION_NONE,
    CLIENT_REPEAT_ACTION_SPELL,
    CLIENT_REPEAT_ACTION_BUILDING,
} clientRepeatAction_t;

/* Game-owned player state and HUD authoring caches; the universal client receives only authored results. */
struct client_s {
    player_t ps;
    bool connected; /* ClientBegin completed for this reserved player edict. */
    bool commands_dirty; /* authoritative command availability changed; rebuild after simulation */
    uint32_t shop_patron_refresh_ms; /* runtime-only bounded refresh while a shop is selected */
    bool selection_dirty; /* JASS selection changed; synchronize once after simulation */
    bool presentation_dirty; /* dialogue/interface/selected-portrait state changed; flush svc_layout after simulation */
    playerScript_t jass;
    playerTechState_t tech[MAX_PLAYER_TECH_STATE];
    wc3PlayerScoreState_t score;
    char playerTextStorage[PLAYERTEXT_COUNT][PLAYER_TEXT_BACKUP][512];
    uint32_t playerTextCursor[PLAYERTEXT_COUNT];
    char alt_minimap_icon[MAX_PATHLEN]; /* save the map asset name, never its transient media slot */
    mapPlayer_t const *mapplayer;
    uint32_t ping;
    bool no_control, no_ui;
    /* Presentation class the client's window settled on (ui_canvas command); gates widescreen console
     * chrome. Runtime state: the client reports it again before begin. */
    UICANVASCLASS canvas;
    bool cheat_instant_build; /* developer cheat: owner construction/training/research completes on next work tick */
    bool cheat_instant_kill; /* developer cheat: owner damage lethally hits units/buildings/destructables */
    uint32_t modal_flags;
    bool quest_dialog_open;
    uint32_t quest_until; /* FlashQuestDialogButton deadline in simulation milliseconds. */
    menu_t menu;
    bool cursor_signal; /* transient locked overlay; preserves the underlying command menu */
    bool cursor_missing_reported; /* bounded missing-skin diagnostic; derived presentation state */
    clientCamera_t camera;
    /* HUD identity/selection cache; live HP/mana are player-state bindings, not cached layout state. */
    infoPanelCache_t infopanel;
    /* Last resource values reflected in the resource bar, so the server only
     * re-sends LAYER_CONSOLE when a displayed value or tooltip income rate changes. */
    resourceBarCache_t resourcebar;
    /* Persistent Hero/idle-worker HUD is rebuilt only after gameplay marks it
     * dirty. last_idle_worker is the cycling cursor, not a per-frame cache. */
    unitShortcutState_t shortcuts;
    /* Most recent spell cast or building chosen for the gamepad repeat shortcut. */
    clientRepeatAction_t repeat_action;
    uint32_t last_spell_caster, last_spell_caster_spawn_time, last_spell_code;
    uint32_t last_building_code;
    uint32_t last_build_builder, last_build_builder_spawn_time;
    uint32_t last_build_selection_count, last_build_selection[WC3_SELECTION_MAX];
    bool repeat_build_order_queued;
    edict_t *rally_indicator;
    playerMessage_t message;
    messageLog_t message_log;
    wc3MusicState_t music; /* client-local Warcraft music semantics; synced on ClientBegin */
    uint32_t cinematic_end_time;       /* game time (ms) when current SetCinematicScene expires, 0 = none */
    uint32_t cinematic_voice_end_time; /* game time (ms) when Portrait Talk becomes Portrait, 0 = not talking */
};

/* Player-issued WC3 Shift orders are simulation state, separate from the
 * training/research queue. Targets are retained by edict number + spawn_time
 * so a recycled slot cannot silently retarget an old queued command. */
#define MAX_UNIT_ORDER_QUEUE 16
#define UNIT_ORDER_NAME_SIZE 20 // bytes; fits the 17-byte longest stock order name plus NUL; bounds queued order strings

/* Queued-order target discriminant selecting no target, a point, or an entity incarnation. */
typedef enum {
    UNIT_ORDER_TARGET_NONE,
    UNIT_ORDER_TARGET_POINT,
    UNIT_ORDER_TARGET_ENTITY,
    UNIT_ORDER_TARGET_BUILD,
} unitOrderTargetType_t;

/* One player FIFO order with target identity; activation revalidates entity slot reuse. */
typedef struct {
    char order[UNIT_ORDER_NAME_SIZE];
    unitOrderTargetType_t target_type;
    vec2_t point;
    /* Entity-target orders identify their gameplay target here. Queued Build
     * orders instead identify their owner-only Construction Site Indicator so
     * queue teardown can remove presentation without storing process pointers. */
    uint32_t target_number;
    uint32_t target_spawn_time;
    uint32_t issuer_player;
    uint32_t order_id; /* rawcode payload for delayed orders such as construction */
    float group_speed;
    /* A selected Move leg has one identity, even when members activate a
     * Shift-queued leg on different ticks. Zero denotes an individual order. */
    uint32_t group_move_id;
    vec2_t group_goal; /* original group click; point is this member's reserved slot */
} unitOrder_t;

/* Per-unit Shift-order FIFO retained until completion, replacement, Stop or death. */
typedef struct {
    unitOrder_t entries[MAX_UNIT_ORDER_QUEUE];
    uint32_t head;
    uint32_t count;
} unitOrderQueue_t;

/* Stop guard-point lifecycle distinguishing idle, automatic combat detour and return travel. */
typedef enum {
    GUARD_NONE,
    GUARD_IDLE,
    GUARD_COMBAT,
    GUARD_RETURNING,
} unitGuardState_t;

/* Neutral-creep guard lifecycle for camp engagement, leash return and retry scheduling. */
typedef enum {
    CREEP_GUARD_IDLE,
    CREEP_GUARD_COMBAT,
    CREEP_GUARD_RETURNING
} creepGuardPhase_t;

/* Independent policies consumed by ability command and cast dispatch. */
#define AB_PASSIVE      (1u << 0)  // bit 0; passive command policy; used in ability flags
#define AB_TOGGLE       (1u << 1)  // bit 1; reversible on/off action; used in ability flags
#define AB_CHANNEL      (1u << 2)  // bit 2; channel lifecycle policy; used in ability flags
#define AB_AUTOCAST     (1u << 3)  // bit 3; independent automatic activation policy; used in ability flags
#define AB_SPELL        (1u << 4)  // bit 4; shared casting path; selects generic command and effect dispatch
#define AB_NO_SMART     (1u << 5)  // bit 5; excludes Smart target acquisition; used in ability flags
#define AB_COMMAND      (1u << 6)  // bit 6; bespoke command procedure; exposes a command-card action
#define AB_UPDATE       (1u << 7)  // bit 7; persistent behavior procedure; receives per-unit update messages
#define AB_ITEM         (1u << 8)  // bit 8; inventory behavior procedure; receives item-use messages
#define AB_INNATE       (1u << 9)  // bit 9; unit-data behavior; receives lifecycle messages without a command-card slot
#define AB_COOLDOWN_ON_STATUS_REMOVE (1u << 10) // bit 10; defer spell cooldown until its owned status ends
#define AB_STATUS_EVENTS (1u << 11) // bit 11; active statuses from this ability accept generic status policy events
#define AB_ENGINE_EVENTS (1u << 12) // bit 12; engine-wide lifecycle/order notifications reach this ability
#define AB_QUEUEABLE    (1u << 13) // bit 13; the command button accepts the generic Shift queue modifier
#define AB_POWERUP      (1u << 14) // bit 14; item ability consumed on pickup without an inventory slot
#define AB_SEPARATE_OFF (1u << 16) // bit 16; preserves the existing explicit off-button policy; used in ability flags

/* Spell target types: maps to WarSmash's unit-target / point-target / no-target
 * base classes.  SPELL_TARGET_UNIT_OR_POINT allows either (e.g. Carrion Swarm). */
typedef enum {
    SPELL_TARGET_NONE,
    SPELL_TARGET_UNIT,
    SPELL_TARGET_POINT,
    SPELL_TARGET_UNIT_OR_POINT,
} spellTargetType_t;

/* Rally state is producer-owned and intentionally separate from the training
 * queue. Zero-initialized RALLY_TARGET_SELF is the Warcraft default: the
 * producer itself is the rally widget until the player chooses another target. */
typedef enum {
    RALLY_TARGET_NONE = -1,
    RALLY_TARGET_SELF = 0,
    RALLY_TARGET_POINT,
    RALLY_TARGET_ENTITY,
} rallyTargetType_t;

/* Resolved spell target snapshot passed synchronously through validation and execution. */
typedef struct spell_target_s {
    spellTargetType_t type;
    union {
        edict_t *entity;
        vec2_t point;
    };
} spellTarget_t;

/* Game presentation effect category used to resolve authored attachment/art fields. */
typedef enum {
    WC3_EFFECT_EFFECT = 0,
    WC3_EFFECT_TARGET = 1,
    WC3_EFFECT_CASTER = 2,
    WC3_EFFECT_SPECIAL = 3,
    WC3_EFFECT_AREA_EFFECT = 4,
    WC3_EFFECT_MISSILE = 5,
    WC3_EFFECT_LIGHTNING = 6,
} wc3EffectType_t;

#define WC3_EFFECT_SHOP_PATRON_ARROW MAKEFOURCC('S','h','o','p') // presentation tag; linked yaw stays at the authored southeast-facing orientation

typedef struct ability_s ability_t;
typedef struct ability_call_s abilityCall_t;
typedef struct heroabilitystatus_s heroabilitystatus_t;

/* A resolved use of a shared procedure. Rawcode belongs to the authored ability, not its behavior. */
typedef struct {
    uint32_t code;
    ability_t const *ability;
} abilityitem_t;

/* Why a Warcraft timed status is ending; exposed to A_STATUS_REMOVE owners. */
typedef enum {
    STATUS_REMOVE_EXPIRE,
    STATUS_REMOVE_DISPEL,
    STATUS_REMOVE_STEAL,
    STATUS_REMOVE_REPLACED,
    STATUS_REMOVE_DEATH,
    STATUS_REMOVE_SOURCE_LOST,
    STATUS_REMOVE_TRANSFORM,
    STATUS_REMOVE_SCRIPT
} status_remove_reason_t;

/* Distinct ability lifecycle phases and queries; each case below states its dispatch contract. */
typedef enum {
    A_INIT,             /* InitAbilities: initialize shared data from S_AbilityClass(call). */
    A_COMMAND,          /* Command card: begin the ability through call->entity; return handled. */
    A_TOGGLE_ON,        /* Command card: return whether ent currently uses its alternate/off button. */
    A_VALIDATE,         /* Spell pipeline: validate call->target before spending resources; return allowed. */
    A_EXECUTE,          /* Spell pipeline: apply the effect to call->target; return whether it executed. */
    A_ITEM_USE,         /* Inventory click: apply an immediate item effect; return success for charge use. */
    A_ITEM_ADD,         /* Inventory pickup: apply this item's authored passive modifier. */
    A_ITEM_REMOVE,      /* Inventory removal: undo this item's authored passive modifier. */
    A_ITEM_PREVENT_DROP, /* Item ability: return true to prevent dropping call->source_item. */
    A_ITEM_SCRIPT_REMOVE, /* Scripted inventory removal: return true when the ability handled it. */
    A_ITEM_SCRIPT_REATTACH, /* Scripted inventory add: return true when the ability handled it. */
    A_ITEM_FINALIZE,    /* Consumed item use event is finished; owning ability may finalize state. */
    A_AUTOCAST_ON,      /* Autocast/UI query: return whether autocast is enabled on ent. */
    A_AUTOCAST_SET,     /* Autocast command: set ent's state from call->enabled. */
    A_AUTOCAST_ACQUIRE, /* Unit scheduler: acquire a target and issue an autocast; return whether issued. */
    A_ENABLE,           /* UnitAddAbility: notify the procedure that this ability was added to ent. */
    A_DISABLE,          /* UnitRemoveAbility: notify the procedure that this ability was removed from ent. */
    A_LEVEL,            /* Level refresh: return ent's current behavior-specific ability level. */
    A_LEVEL_CHANGED,    /* Level refresh: apply the new call->level to behavior-owned state. */
    A_ORDER,            /* Immediate-order dispatch: handle call->order; return whether it was accepted. */
    A_TARGET_ORDER,     /* Target-owned interaction: entity is the issuer; order names the requested interaction. */
    A_ORDER_ACCEPTED,   /* Accepted non-queued order that may not install a new move; call->order identifies it. */
    A_UPDATE,           /* Unit frame: update persistent behavior owned by this procedure. */
    A_UNIT_INIT,        /* Spawn/type rebind: initialize behavior from the unit's authored data. */
    A_IDLE,             /* Stand AI: return true after starting an innate idle behavior. */
    A_AUTO_COMBAT_START, /* Generic AI acquired/retaliated against a target; persistent behaviors may mark a detour. */
    A_AUTO_COMBAT_END,   /* Generic combat ended; persistent behaviors may resume or restore their order. */
    A_UNIT_STAND,       /* Common stand installation; an owning ability may install its persistent stand behavior. */
    A_MOVE_LEAVE,       /* Before replacing a distinct move: release the old behavior's state. */
    A_MOVE_START,       /* Move accepted a new target; call->entity identifies it. */
    A_MOVE_ARRIVE,      /* Move reached its point; true consumes arrival before queued-order polling. */
    A_MOVE_BLOCKED,     /* Move reached terminal Hold after a blocked route; true consumes the transition. */
    A_DAMAGED,          /* Positive post-mitigation damage applied to a surviving unit, before combat response. */
    A_PROJECTILE_HIT,   /* Projectile impact: let owned abilities react before damage. */
    A_UNIT_REMOVE,      /* Before freeing the edict: release behavior-owned resources. */
    A_NO_ACQUIRE,       /* Target query: return true to suppress automatic enemy acquisition. */
    A_NO_RETALIATE,     /* Damage query: return true to suppress automatic counter-attacks. */
    A_CANCEL,           /* Explicit cancellation: return to the unit's ordinary idle behavior. */
    A_TARGET_MODE_EXIT, /* Target-selection UI is being cleared; owning ability releases its cursor presentation. */
    A_DEATH,            /* unit_die: ability-owned death behavior on the dying unit. */
    A_QUEUE_VALIDATE,   /* Train scheduler: queued item may progress this tick; return validity. Payload: call->entity producer and call->queue_item. */
    A_QUEUE_COMPLETE,   /* Train completion after placement: owner consumes inputs and activates the result. Payload: call->entity and call->queue_item. */
    A_QUEUE_CANCEL,     /* Queue cancellation: owner runs its inverse path before the item is freed. Payload: call->entity and call->queue_item. */
    A_QUEUE_ORDER_START,  /* Player FIFO: owning order ability starts call->queued_order when it reaches the head. */
    A_QUEUE_ORDER_CANCEL, /* Player FIFO: owning order ability releases queued presentation/state from call->queued_order. */
    A_STATUS_REFRESH,   /* Status set changed: owner reconciles derived state with remaining statuses. Payload: call->status of one remaining status. */
    A_STATUS_REMOVE,    /* Status expiring/dispelled: owner runs its inverse while the slot is still valid. Sent before the slot is wiped. Payload: call->status of the expiring slot. */
    A_STATUS_TICK,      /* Active status scheduler; owner advances its saved next_tick before applying damage. */
    A_STATUS_DEATH,     /* Victim died with this status active; independent of the victim's learned abilities. */
    A_ISSUED_TARGET_ORDER, /* Issuer ability sees entity as target and order as name before generic Smart fallback. */
    A_NATURAL_MANA_REGEN_BLOCKED, /* Ability query: return true to suppress UnitBalance.manaRegen. */
    A_MOVE_COLLISION_QUERY, /* Active status ability query: true ignores dynamic unit collision for Move. */
    A_SPELL_COMMIT,      /* Accepted spell commit notification; call->item is the spell being committed. */
    A_ATTACK_DAMAGE_BONUS, /* Active status ability query: return additive attack damage. */
    A_ATTACK_LANDED,     /* Non-missed attack hit; active status abilities may end on hit. */
    A_MELEE_ATTACKED,    /* Defender status event after a melee hit; entity is the attacker. */
    A_SPELL_APPROACH_RANGE, /* Spell query: ability-specific distance for the shared approach behavior. */
    A_SPELL_TARGET_MODE, /* Spell query: choose generic point or entity target selection. */
} abilityMsg_t;

#define BZ_ABILITY_PROC(NAME) intptr_t NAME(edict_t *ent, abilityMsg_t msg, abilityCall_t const *call)

typedef intptr_t (*abilityProc_t)(edict_t *ent, abilityMsg_t msg, abilityCall_t const *call);

/* Three-way order dispatch result preserves rejection separately from unhandled fallback. */
typedef enum {
    ABILITY_ORDER_UNHANDLED,
    ABILITY_ORDER_REJECTED,
    ABILITY_ORDER_ACCEPTED,
} abilityOrderResult_t;

/* One procedure receiver plus one related entity for every message. The tag selects the typed payload;
 * source_item separately retains an asynchronous inventory origin and its incarnation. */
struct ability_call_s {
    abilityitem_t const *item;
    edict_t *source_item; /* inventory item that initiated an asynchronous item spell, if any */
    uint32_t source_item_spawn_time;
    edict_t *entity; /* related actor for the tagged message; ent is always the receiver */
    union {
        spellTarget_t const *target;
        float spell_approach_range;
        bool spell_entity_target_mode;
        cstring_t order;
        abilityProc_t next_move_proc; /* A_MOVE_LEAVE: move procedure replacing the current move. */
        uint32_t level;
        bool enabled;
        edict_t *queue_item; /* A_QUEUE_*: entity is the producer, queue_item is its queued result */
        unitOrder_t const *queued_order; /* A_QUEUE_ORDER_*: entry being started or discarded from the player FIFO. */
        struct { heroabilitystatus_t *slot; uint32_t ability; status_remove_reason_t reason; } status; /* A_STATUS_*: status slot (valid during REMOVE) and origin ability rawcode. */
    };
};

/* Flat behavior registry row resolving authored class/code to its procedure and command policies. */
struct ability_s {
    cstring_t classname;
    abilityProc_t proc;
    uint32_t flags;
    spellTargetType_t target_type;
    cstring_t const *orders;
};

/* A_INIT uses the registry key; internal command names need not be four-byte object IDs. */
static inline cstring_t S_AbilityClass(abilityCall_t const *call) {
    return call && call->item && call->item->ability ? call->item->ability->classname : NULL;
}

/* Simulation behavior/animation callbacks; travel explicitly declares optional movement ownership. */
typedef struct {
    cstring_t animation;
    void (*think)(edict_t *);
    void (*endfunc)(edict_t *);
    abilityProc_t proc;
    /* Optional authoritative duration for presentation-only moves such as
     * Warcraft corpse decay. M_MoveFrame maps the selected model sequence
     * across this duration instead of assuming one model frame per ms tick. */
    float (*animation_duration)(edict_t const *);
    bool travel; /* owns optional routing scratch while this operation can translate */
} umove_t;

/* Resolved authored weapon profile used by range checks, swing timing and damage delivery. */
typedef struct {
    attackType_t type;
    weaponType_t weapon;
    vec3_t origin;
    uint32_t damageBase;
    uint32_t numberOfDice;
    uint32_t sidesPerDie;
    /* Warsmash keeps permanent range changes separate from temporary green/red
     * attack bonuses. damageBase includes permanentDamageBonus; rolls add
     * temporaryDamageBonus after the dice. */
    float permanentDamageBonus;
    float temporaryDamageBonus;
    float damagePoint;
    float backswingPoint;
    float cooldown;
    float range;
    float rangeBuffer;
    uint32_t targetsAllowed; /* WC3 targetflag bitmask (ua1g/ua2g) */
    /* Splash (area-of-effect) attack: full/medium/small radii and the damage
     * factors applied in the medium and small rings. */
    float areaFull;
    float areaMedium;
    float areaSmall;
    float factorMedium;
    float factorSmall;
    uint32_t maxTargets;   /* bounce: max chained targets (utc1) */
    float damageLoss;   /* bounce: fractional damage lost per bounce (udl1) */
    /* Launch art and trajectory parameters captured by attack projectile creation. */
    struct {
        uint32_t model;
        float arc;
        float speed;
    } projectile;
} unitAttack_t;

/* Current/max resource pair used by health and mana simulation and presentation. */
typedef struct {
    float value;
    float max_value;
} edictStat_t;
typedef edictStat_t edictStat_s;

/* Per-unit authored/runtime ability additions and removals consumed by ability dispatch. */
typedef struct edictAbilities_s {
    uint32_t added[MAX_ABILITIES];
    uint32_t added_count;
    /* Each concrete grant has a rank, independent of hero talent slots.
     * Track provenance separately so a rank does not hide a direct command. */
    uint32_t added_level[MAX_ABILITIES];
    uint32_t from_book[MAX_ABILITIES];
    uint32_t removed[MAX_ABILITIES];
    uint32_t removed_count;
    uint32_t permanent[MAX_ABILITIES];
    uint32_t permanent_count;
} edictAbilities_s;

/* Resolved mutable unit movement/turning and presentation inputs initialized from authored tables. */
typedef struct {
    float MoveSpeed;
    float FlyHeight;
//    float FlyRate;
    float TurnSpeed;
    float PropWindow;
    float AcquireRange;
} unitInfo_t;

/* Generation-checked script dialog button with retained text, hotkey and parent identity. */
typedef struct {
    bool inuse;
    uint32_t id; /* (generation << JASS_DIALOG_SLOT_BITS) | (slot + 1); kept after release to advance on reuse */
    uint32_t dialog_id;
    int32_t hotkey;
    bool quit;
    bool score_screen;
    char text[MAX_JASS_DIALOG_BUTTON_TEXT];
} jassDialogButton_t;

/* Script choice-dialog ownership and per-player visibility used by modal UI serialization. */
typedef struct {
    bool inuse;
    uint32_t id; /* (generation << JASS_DIALOG_SLOT_BITS) | (slot + 1); kept after release to advance on reuse */
    uint32_t visible_players; /* client player numbers */
    char message[MAX_JASS_DIALOG_TEXT];
} jassDialog_t;

/* Button construction inputs shared by ordinary and quit-button native implementations. */
typedef struct {
    int32_t hotkey;
    bool quit;
    bool score_screen;
} jassDialogButtonOptions_t;

/* Published gameplay event payload carrying the subject and callback-specific context. */
typedef struct gameevent_s {
    EVENTTYPE type;
    edict_t *edict;
    uint32_t edict_spawn_time;
    bool edict_spawn_tracked;
    edict_t *source;
    uint32_t source_spawn_time;
    bool source_spawn_tracked;
    edict_t *sold_unit; /* sale-specific GetSoldUnit; never a mutable last-sale global */
    uint32_t sold_unit_spawn_time;
    int32_t value; /* integer JASS callback payload, e.g. spell/research rawcode */
    float damage; /* independent real payload: do not round or reinterpret rawcodes */
    vec2_t point;
    bool has_point;
    event_t *responseTo;
    uint32_t dialog_id, button_id;
    uint32_t dialog_player; /* one-based player index; zero means no override */
} gameEvent_t;

/* Point-order event input retaining coordinates independently of temporary waypoint storage. */
typedef struct {
    edict_t *edict;
    EVENTTYPE type;
    edict_t *source;
    int32_t value;
    vec2_t const *point;
} gameEventPointParams_t;

/* Game-local message category used by synchronous subsystem subscribers. */
typedef enum {
    GAME_MSG_HARVEST_MOVE_GOLD,
    GAME_MSG_HARVEST_ENTER_MINE,
    GAME_MSG_HARVEST_RETURN_GOLD,
    GAME_MSG_HARVEST_DEPOSIT_GOLD,
    GAME_MSG_HARVEST_RESUME_GOLD,
    GAME_MSG_HARVEST_MOVE_LUMBER,
    GAME_MSG_HARVEST_START_CHOP,
    GAME_MSG_HARVEST_CHOP,
    GAME_MSG_HARVEST_TREE_FELLED,
    GAME_MSG_HARVEST_RETURN_LUMBER,
    GAME_MSG_HARVEST_DEPOSIT_LUMBER,
    GAME_MSG_HARVEST_RESUME_LUMBER,
} GAMEMSGTYPE;

/* Tagged game-local notification payload passed synchronously to subscribed consumers. */
typedef struct {
    GAMEMSGTYPE type;
    uint32_t actor;
    uint32_t target;
} gameMsg_t;

typedef void (*gameMsgFn)(gameMsg_t const *, void *);

/* Subscriber callback record retained by the game message bus. */
typedef struct {
    gameMsgFn fn;
    void *ctx;
} gameMsgSub_t;

/* Bounded message subscriber registry; subsystem startup installs its callbacks here. */
typedef struct {
    gameMsgSub_t subs[MAX_MESSAGE_SUBSCRIBERS];
} gameMessages_t;

/* JASS item-handle registry data retaining scripted metadata independently of a world/inventory edict. */
typedef struct {
    uint32_t class_id;
    vec2_t origin;
} gitem_t;

#define JASS_GROUP_INITIAL_CAPACITY 64 // handle pointer slots; grows dynamically while group objects stay at stable addresses
#define MAX_TRIGGERS 4096 // handles; bounds deterministic per-map trigger registry slots
#define MAX_TIMERS 4096 // concurrent slots; destroyed handles stay pinned while reachable
#define TIMER_HANDLE_ID_BASE 0x30000000u // disjoint from region and region-event handles
#define TIMER_MAX_LIFETIME (0x0fffffffu / MAX_TIMERS)
#define MAX_TIMERDIALOGS 64 // handles; bounds map-lifetime timer-dialog registry slots
#define MAX_LEADERBOARDS 32 // handles; fixed save-stable leaderboard registry
#define MAX_LEADERBOARD_ITEMS 24 // rows; covers classic player/campaign boards
#define MAX_MULTIBOARDS 16 // handles; DotA/scoreboard boards stay well under this
#define MAX_MULTIBOARD_ROWS 24 // rows; covers DotA player list plus header rows
#define MAX_MULTIBOARD_COLS 16 // columns; custom scoreboards use 14 columns and grow to 15
#define MAX_MULTIBOARD_CELLS (MAX_MULTIBOARD_ROWS * MAX_MULTIBOARD_COLS) // cells; flat row-major storage
#define MAX_MULTIBOARD_VALUE 96 // chars; scoreboard cell text, not TRIGSTR blobs
#define MAX_MULTIBOARD_ITEMS 256 // views; MultiboardGetItem refcounted cell handles
#define MAX_TEXTTAGS 100 // handles; retail-ish floating-text pool
#define MAX_TEXTTAG_TEXT 128 // bytes including NUL; matches the client's TE_TEXT_TAG buffer
#define MAX_HASHTABLES 256 // handles; DotA uses many tables but not thousands; overflow logs to stderr
#define MAX_HASHTABLE_ENTRIES 65536 // hard cap per table; grow from a small capacity
#define MAX_HASHTABLE_TYPE 24 // chars; longest JASS handle type name + NUL for nested HT_HANDLE slots
#define HASHTABLE_HANDLE_ID_BASE 0x100000u // keep allocated GetHandleId values out of low edict range
#define MAX_GAMECACHE_ENTRIES 256 // mission/key slots per campaign cache blob
#define MAX_GAMECACHE_STRING 256 // chars; shared string cap for gamecache and hashtable string slots
#define WC3_LAYER_TIMERDIALOG LAYER_GAME_0
#define WC3_LAYER_LEADERBOARD LAYER_GAME_1
#define WC3_LAYER_MULTIBOARD LAYER_GAME_3 // custom multiboard / Team Resources; LAYER_GAME_2 belongs to WC3_LAYER_COMMAND_ERROR
#define MAX_EVENTS 16384 // handlers (large custom maps register ~6000: AnyUnitEventBJ = 16 per call); region-event tokens allow safe reuse of retired handler slots
_Static_assert(MAX_EVENTS <= 1u << (EVENT_TOKEN_SLOT_BITS - 2), "event slot must fit the token");
_Static_assert(EVENT_TOKEN_SLOT_BITS - 2 + EVENT_HANDLE_ID_GENERATION_BITS <= 28, "region-event handle ids must stay below 0x10000000 offset");
#define MAX_QUESTS 256 // quests; fixed quest slots preserve stable pointers across removal
#define MAX_QUESTITEMS 16 // items per quest; matches the practical quest objective display capacity
#define MAX_WAYPOINTS 256 // entities; fixed g_edicts ring used by point-target movement
#define WC3_PLAYERSTATE_NO_CREEP_SLEEP 25 // common.j playerstate; prevents Neutral Hostile from entering natural night sleep

#ifdef WC3_DEBUG_TUTORIAL_FLOW
#define WC3_TUTORIAL_DEBUG_ENABLED() (gi.CvarString && atoi(gi.CvarString("wc3_quest_debug", "0")) != 0)
#else
#define WC3_TUTORIAL_DEBUG_ENABLED() false
#endif

/* Focused diagnostics for the Orc campaign's Rexxar/Misha summon path. */
#define WC3_MISHA_DEBUG_ENABLED() (gi.CvarString && atoi(gi.CvarString("wc3_misha_debug", "0")) != 0)
/* Runtime-gated spawn tracing keeps candidate and nearby-footprint logs opt-in. */
#define WC3_UNIT_SPAWN_DEBUG_ENABLED() (gi.CvarString && atoi(gi.CvarString("wc3_unit_spawn_debug", "0")) != 0)
#define WC3_UNIT_SPAWN_LOG(...) do { \
    if (WC3_UNIT_SPAWN_DEBUG_ENABLED()) fprintf(stderr, "WC3_UNIT_SPAWN " __VA_ARGS__); \
} while (0)

/* Focused diagnostics for UndeadX07c's periodic flame damage and texttags. */

typedef struct {
    uint32_t handle_id; // runtime ordinal in level.groups; rebuilt from slot position on load
    bool inuse;
    edict_t **units; // dynamically sized member array; retained group handles may contain every map unit
    uint32_t num_units;
    uint32_t unit_capacity;
} ggroup_t;

/* Script/map weather emitter state driving game-authored particle presentation. */
typedef struct {
    bool inuse;
    bool enabled;
    uint32_t handle_id;
    uint32_t effect_id;
    box2_t bounds;
} gweather_t;




/* Script lightning handle and endpoint/color state used by presentation serialization. */
typedef struct glightning_s {
    bool inuse;
    lightningEffect_t state;
    edict_t *source_entity;
    uint32_t source_spawn_time;
    edict_t *target_entity;
    uint32_t target_spawn_time;
    float script_color[4];
} gLightning_t;



/* Generic game lightning creation inputs passed by JASS and ability helpers. */
typedef struct lightningaddparams_s {
    uint32_t effect_id;
    vec3_t const *source, *target;
    color32_t color;
    uint32_t duration_ms;
} lightningAddParams_t;



/* Ability-specific lightning art/attachment request resolved through authored data. */
typedef struct abilityLightningParams_s {
    uint32_t ability_id, index;
    edict_t const *source, *target;
    uint32_t duration_ms;
} abilityLightningParams_t;



/* Linked script action callback owned by a trigger and serialized by function identity. */
typedef struct gtriggeraction_s {
    struct jass_function const *func;
    struct gtriggeraction_s *next;
} gTriggerAction_t;

/* Linked boolean condition callback owned by a trigger. */
typedef struct gtriggercondition_s {
    struct jass_function const *expr;
    struct gtriggercondition_s *next;
} gTriggerCondition_t;

/* JASS trigger handle retaining action/condition chains and evaluation/execution counters. */
struct gtrigger_s {
    gTriggerAction_t *actions;
    gTriggerCondition_t *conditions;
    uint32_t eval_count, exec_count;
    bool disabled;
};

/* JASS timer identity, callback and simulation countdown owned by the timer registry. */
struct gtimer_s {
    struct jass_function const *handler;
    uint32_t duration, remaining;
    uint32_t generation;
    uint32_t lifetime; /* handle identity, distinct from callback generation */
    bool periodic, paused, running, destroyed;
};

/* Script timer HUD record referencing its timer and per-player visibility/title. */
struct gtimerdialog_s {
    gtimer_t *timer;
    bool inuse;
    bool title_set;
    bool title_color_set;
    bool time_color_set;
    uint32_t visible_clients;
    color32_t title_color;
    color32_t time_color;
    char title[MAX_TRIGSTR_LENGTH];
};

/* One counted-objective row with player identity and display style. */
struct gleaderboarditem_s {
    char label[MAX_TRIGSTR_LENGTH];
    int32_t value;
    int32_t player; /* player number, -1 = no player */
    bool show_label, show_value, show_icon;
    bool label_color_set, value_color_set;
    color32_t label_color, value_color;
};

/* Script leaderboard handle, item ownership and player assignment used by HUD authoring. */
struct gleaderboard_s {
    bool inuse;
    uint32_t displayed_clients;
    bool show_label, show_names, show_values, show_icons;
    bool label_color_set, value_color_set;
    color32_t label_color, value_color;
    int32_t size_by_item_count;
    uint32_t item_count;
    char label[MAX_TRIGSTR_LENGTH];
    struct gleaderboarditem_s items[MAX_LEADERBOARD_ITEMS];
};

/* Retained text/icon/style for one script multiboard cell. */
struct gmultiboardcell_s {
    char value[MAX_MULTIBOARD_VALUE];
    char icon[MAX_PATHLEN];
    float width;
    bool show_value, show_icon;
    bool value_color_set;
    color32_t value_color;
};

/* Script multiboard dimensions and cell ownership used by the active-board HUD serializer. */
struct gmultiboard_s {
    bool inuse;
    uint32_t displayed_clients;
    uint32_t minimized_clients;
    uint32_t rows, cols;
    char title[MAX_TRIGSTR_LENGTH];
    struct gmultiboardcell_s cells[MAX_MULTIBOARD_CELLS];
};

/* Refcounted view into one multiboard cell; ReleaseItem frees the view, not the cell. */
struct gmultiboarditem_s {
    bool inuse;
    uint32_t refs;
    int32_t board; /* registry index; -1 when the board was destroyed */
    int32_t row, col;
};

/* Script world-text handle retaining content, motion, visibility and lifetime for snapshots. */
struct gtexttag_s {
    bool inuse;
    bool has_text, has_position;
    uint32_t visible_clients;
    uint32_t generation;
    bool permanent;
    float height, height_offset;
    float x, y;
    float xvel, yvel;
    float age, lifespan, fadepoint;
    color32_t color;
    edict_t *unit; /* SetTextTagPosUnit anchor; NULL when unset */
    char text[MAX_TEXTTAG_TEXT];
};

/* JASS hashtable value discriminator preserving typed handle/scalar semantics. */
typedef enum {
    HT_INTEGER = 1,
    HT_REAL,
    HT_BOOLEAN,
    HT_STRING,
    HT_HANDLE,
} hashtableSlotType_t;

/* One parent/child-key hashtable value with typed payload and linked storage. */
typedef struct {
    int32_t parent, child;
    hashtableSlotType_t type;
    uint64_t edict_lifetime; /* Runtime identity, rebound to the restored entity, never written as save data. */
    handle_t owned_ref; /* VM reference for owned handles only, never a serialized pointer. */
    char handle_type[MAX_HASHTABLE_TYPE]; /* HT_HANDLE only; SaveUnitHandle vs SaveItemHandle */
    union {
        int32_t integer;
        float real;
        bool boolean;
        handle_t handle;
        char string[MAX_GAMECACHE_STRING];
    } value;
} hashtableEntry_t;

/* JASS hashtable handle owning script key/value entries across trigger calls. */
struct ghashtable_s {
    bool inuse;
    uint32_t num_entries, capacity; /* capacity is runtime only; entries pointer is not in the level schema */
    hashtableEntry_t *entries;
};

/* Script quest requirement text/completion state retained by its owning quest. */
struct gquestitem_s {
    string_t description;
    bool completed;
    bool inuse;
};

/* Script quest journal record with requirements, status and icon data. */
struct gquest_s {
    string_t title;
    string_t description;
    string_t iconPath;
    questItem_t items[MAX_QUESTITEMS];
    uint32_t num_items;
    bool discovered;
    bool required;
    bool completed;
    bool failed;
    bool enabled;
    bool inuse;
};

/* Quest rows are present in the journal only while both server visibility gates are enabled. */
static inline bool QuestIsVisible(quest_t const *quest) { return quest && quest->enabled && quest->discovered; }

/* Mutable per-unit balance overrides used when abilities/JASS diverge from authored tables. */
typedef struct {
    /* Authored sight endpoints consumed by the simulation day/night sampler. */
    struct { float day, night; } sight_radius;
    float acquisition_range;
    uint32_t flags;
} unitbalance_t;

#define UNIT_BALANCE_BUILDING 0x1 // bit; current rooted/building mode; immutable unit-type metadata remains separate
#define UNIT_BALANCE_PERMANENT_INVISIBLE 0x2 // bit; cached Apiv classification for hot per-viewer FOW checks
#define UNIT_BALANCE_GHOST_INVISIBLE 0x4 // bit; Agho persistent invisibility; detection reveals without breaking it
#define WC3_UNIT_TYPE_STRUCTURE 2 // handle value; Warcraft structure type; used by IsUnitType
#define WC3_UNIT_TYPE_GROUND 4 // handle value; authored ground movement class; used by IsUnitType
#define WC3_UNIT_TYPE_MELEE_ATTACKER 7 // unittype handle; common.j
#define WC3_UNIT_TYPE_RANGED_ATTACKER 8 // unittype handle; common.j
#define WC3_UNIT_TYPE_POLYMORPHED 22 // handle value; Warcraft Polymorphed type; used by IsUnitType
#define WC3_UNIT_STATE_LIFE 0 // handle value; UNIT_STATE_LIFE
#define WC3_UNIT_STATE_MAX_LIFE 1 // handle value; UNIT_STATE_MAX_LIFE
#define WC3_UNIT_STATE_MANA 2 // handle value; UNIT_STATE_MANA
#define WC3_UNIT_STATE_MAX_MANA 3 // handle value; UNIT_STATE_MAX_MANA
#define WC3_ORDER_ID_POLYMORPH 852074 // order ID; Warcraft Polymorph command; used by order dispatch

/* One learned Hero skill slot with authored ability identity and current rank. */
typedef struct {
    uint32_t code;
    uint32_t level;
} heroability_t;

/* Campaign game-cache value tag distinguishing scalars, strings and stored unit snapshots. */
typedef enum {
    GAMECACHE_INTEGER = 1,
    GAMECACHE_REAL,
    GAMECACHE_BOOLEAN,
    GAMECACHE_UNIT,
    GAMECACHE_STRING,
} gameCacheValueType_t;

/* Inventory entry captured with a campaign-persistent Hero/unit snapshot. */
typedef struct {
    uint32_t item_id;
    uint32_t charges;
} gameCacheItem_t;

#define WC3_UNIT_COLOR_OVERRIDE_FLAG 0x80000000u // bit; distinguishes explicit PLAYER_COLOR_RED from the zero/default owner-color state
#define WC3_UNIT_COLOR_VALUE_MASK 0x0000001fu // five-bit playercolor payload; effect_flags reserves zero for "no published override"
#define WC3_PLAYER_COLOR_LIGHT_GRAY 8 // playercolor index; canonical Neutral Passive presentation color

/* Serializable unit progression snapshot used by campaign StoreUnit/RestoreUnit. */
typedef struct {
    uint32_t class_id;
    doodadHero_t hero;
    heroability_t abilities[MAX_HERO_ABILITIES];
    edictStat_t health;
    edictStat_t mana;
    uint32_t unit_color;
    gameCacheItem_t inventory[MAX_INVENTORY];
} gameCacheUnit_t;

/* Mission/key/value entry retained in the campaign game-cache registry. */
typedef struct {
    UINAME mission;
    UINAME key;
    gameCacheValueType_t type;
    union {
        int32_t integer;
        float real;
        bool boolean;
        char string[MAX_GAMECACHE_STRING];
        gameCacheUnit_t unit;
    } value;
} gameCacheEntry_t;

/* Named campaign cache owning entries and disk persistence identity. */
typedef struct {
    PATHSTR campaign;
    uint32_t num_entries;
    bool dirty;
    gameCacheEntry_t entries[MAX_GAMECACHE_ENTRIES];
} gameCache_t;

/* Hero learning-button result distinguishing available ranks from level/requirement locks. */
typedef enum {
    HERO_SKILL_ABSENT,
    HERO_SKILL_DISABLED,
    HERO_SKILL_NO_POINTS,
    HERO_SKILL_LEVEL_LOCKED,
    HERO_SKILL_AVAILABLE,
    HERO_SKILL_MAXED
} heroSkillState_t;

/* Categorical state contributions owned by a live status slot. These are
 * independent of ability rawcodes; callers may combine several sources. */
typedef enum {
    WC3_STATUS_STATE_STUNNED       = 1u << 0,
    WC3_STATUS_STATE_ROOTED        = 1u << 1,
    WC3_STATUS_STATE_SILENCED      = 1u << 2,
    WC3_STATUS_STATE_SLEEPING      = 1u << 3,
    WC3_STATUS_STATE_MAGIC_IMMUNE  = 1u << 4,
    WC3_STATUS_STATE_INVULNERABLE  = 1u << 5,
    WC3_STATUS_STATE_ETHEREAL      = 1u << 6
} wc3_status_state_t;

/* Status-owned numeric contributions.  The shared resolver performs only
 * arithmetic; each ability remains responsible for interpreting its data.
 * Family zero is reserved for independent/additive contributions. */
#define WC3_STATUS_MAX_MODIFIERS 4

/* Status modifier channel selecting the unit statistic affected by a buff/debuff. */
typedef enum {
    WC3_STATUS_MOD_MOVE_SPEED_PERCENT,
    WC3_STATUS_MOD_MOVE_SPEED_FLAT,
    WC3_STATUS_MOD_ATTACK_SPEED_PERCENT,
    WC3_STATUS_MOD_ATTACK_DAMAGE_PERCENT,
    WC3_STATUS_MOD_ATTACK_DAMAGE_FLAT,
    WC3_STATUS_MOD_ARMOR_FLAT,
    WC3_STATUS_MOD_HP_REGEN_FLAT,
    WC3_STATUS_MOD_MANA_REGEN_FLAT,
    WC3_STATUS_MOD_DAMAGE_TAKEN_PERCENT
} wc3_status_modifier_type_t;

/* Combination policy for modifiers sharing a stat channel. */
typedef enum {
    WC3_STATUS_MOD_ADD,
    WC3_STATUS_MOD_STRONGEST_POSITIVE,
    WC3_STATUS_MOD_STRONGEST_NEGATIVE
} wc3_status_modifier_policy_t;

/* Typed authored modifier value aggregated by the common status/stat consumers. */
typedef struct {
    uint32_t type;    /* wc3_status_modifier_type_t */
    uint32_t family;  /* nonzero identifier for strongest-wins resolution */
    uint32_t policy;  /* wc3_status_modifier_policy_t */
    float value;
    /* 0: external/custom provider; 1: stock AbilityData authored contributor. */
    uint32_t owner;
} wc3_status_modifier_t;

#define WC3_STATUS_MOD_OWNER_AUTHORED 1u

/* Classification is deliberately explicit; zero means unclassified legacy status. */
typedef enum {
    WC3_STATUS_BUFF_POSITIVE = 1u << 0,
    WC3_STATUS_BUFF_NEGATIVE = 1u << 1,
    WC3_STATUS_BUFF_MAGICAL = 1u << 2,
    WC3_STATUS_BUFF_PHYSICAL = 1u << 3,
    WC3_STATUS_BUFF_UNDISPELLABLE = 1u << 4,
    WC3_STATUS_BUFF_TRANSFERABLE = 1u << 5,
    /* Opt-in persistent TargetArt owned by the status lifecycle, not the caster. */
    WC3_STATUS_BUFF_TARGET_ART = 1u << 6,
    /* Runtime-only armed manual attack modifier; consumed by the next ranged shot. */
    WC3_STATUS_BUFF_ONE_SHOT_ATTACK = 1u << 7
} wc3_status_buff_flag_t;

/* Active buff/debuff instance retaining source identity, timing, modifiers and owning procedure. */
typedef struct heroabilitystatus_s {
    uint32_t code;
    uint32_t instance_id; /* generation-safe within the owning edict */
    uint32_t stack_policy;
    uint32_t level;
    uint32_t timestamp;
    uint32_t duration_ms; /* milliseconds; original timed-status duration, 0 for persistent state */
    float absorb_remainder; /* fractional portion of a shield capacity */
    uint32_t data; /* legacy ability rawcode or ability-specific numeric payload; retain unchanged */
    uint32_t source_ability; /* explicit applying ability rawcode; zero means legacy/unattributed */
    uint32_t state_mask; /* composable categorical contributors owned by this slot */
    uint32_t buff_flags; /* explicit dispel/transfer semantics; zero preserves legacy policy */
    uint32_t modifier_count;
    wc3_status_modifier_t modifiers[WC3_STATUS_MAX_MODIFIERS];
    edict_t *source; /* applying entity; F_EDICT fixup, checked against source_spawn_time before use */
    uint32_t source_spawn_time, rank, next_tick; /* source incarnation, applying ability rank, next pulse in milliseconds */
} heroabilitystatus_t;

/* Status application is authoritative for identity and source metadata.  The
 * legacy data payload is intentionally independent of source_ability. */
typedef struct {
    cstring_t buff;
    uint32_t level;
    float duration;
    uint32_t source_ability;
    uint32_t state_mask;
    uint32_t buff_flags;
    uint32_t data;
    edict_t *source;
    uint32_t rank;
    uint32_t stack_policy;
} status_application_t;

/* Status replacement/stacking policy chosen by the owning ability. */
typedef enum {
    WC3_STATUS_STACK_DEFAULT,
    WC3_STATUS_STACK_INDEPENDENT
} wc3_status_stack_policy_t;

/* Bounded status storage: capacity is checked before any gameplay side effects.
 * The existing rawcode-keyed representation does not yet support multiple
 * independent instances of the same buff from distinct sources. */
typedef enum {
    WC3_STATUS_APPLY_INVALID,
    WC3_STATUS_APPLY_REUSE,
    WC3_STATUS_APPLY_FREE_SLOT,
    WC3_STATUS_APPLY_FULL
} wc3_status_apply_check_t;

/* Per-unit concrete ability cooldown deadline retained independently of active statuses. */
typedef struct {
    uint32_t code;       /* normalized AbilityData.code rawcode; zero means unused slot */
    uint32_t start_time; /* authoritative game time in milliseconds */
    uint32_t end_time;   /* authoritative game time in milliseconds */
} abilityCooldown_t;

/* Resolved ability cooldown window used by command validation and HUD cooldown presentation. */
typedef struct {
    uint32_t start_time;
    uint32_t end_time;
} abilityCooldownWindow_t;

/* One shop merchandise row with current/max stock and replenishment deadline. */
typedef struct shopStockItem_s {
    uint32_t id;
    int32_t current;
    int32_t maximum;
    uint32_t delay_start;
    uint32_t delay_end;
} shopStockItem_t;

/* Game-owned optional state. One row per exact record layout; every component
 * table, typed accessor and save section is generated from these rows:
 *   id       stable nonzero ID persisted in saves; never renumber a row
 *   ID       COMPONENT_<ID> enumerator
 *   member   pool and save-section name
 *   Name     typed accessor stem: G_Get<Name>, G_Add<Name>, G_Free<Name>
 *   type     record type; it must start with its component_t header
 *   cap      pool capacity, including the reserved slot zero
 *   fields   save schema with the record's pointer fixups
 * IDs identify layouts, independently of ability rawcodes and unit families. */
#define G_COMPONENTS(X) \
    X(1, WAYGATE, waygate, Waygate, waygate_t, LIFECYCLE_POOL_CAP, scalar_pool_fields) \
    X(2, AVATAR, avatar, Avatar, avatar_t, LIFECYCLE_POOL_CAP, avatar_fields) \
    X(3, POLYMORPH, polymorph, Polymorph, polymorph_t, LIFECYCLE_POOL_CAP, polymorph_fields) \
    X(4, RAVEN, raven, Raven, raven_t, LIFECYCLE_POOL_CAP, raven_fields) \
    X(5, ENSNARE, ensnare, Ensnare, ensnare_t, LIFECYCLE_POOL_CAP, ensnare_fields) \
    X(6, ARTILLERY, artillery, Artillery, artillery_t, LIFECYCLE_POOL_CAP, artillery_fields) \
    X(7, SLEEP, sleep, Sleep, sleep_t, LIFECYCLE_POOL_CAP, sleep_fields) \
    X(8, RALLY, rally, Rally, rally_t, LIFECYCLE_POOL_CAP, rally_fields) \
    X(9, SACRIFICE, sacrifice, Sacrifice, sacrifice_t, LIFECYCLE_POOL_CAP, sacrifice_fields) \
    X(10, UNSUMMON, unsummon, Unsummon, unsummon_t, LIFECYCLE_POOL_CAP, unsummon_fields) \
    X(11, BLIGHT_GROWTH, blight_growth, BlightGrowth, blightGrowth_t, LIFECYCLE_POOL_CAP, scalar_pool_fields) \
    X(12, SHADOWMELD, shadowmeld, ShadowMeld, shadowMeld_t, LIFECYCLE_POOL_CAP, scalar_pool_fields) \
    X(13, MILITIA, militia, Militia, militia_t, LIFECYCLE_POOL_CAP, militia_fields) \
    X(14, REVIVAL, revival, Revival, revival_t, LIFECYCLE_POOL_CAP, revival_fields) \
    X(15, BUILDWORK, buildwork, Buildwork, buildwork_t, LIFECYCLE_POOL_CAP, scalar_pool_fields) \
    X(16, ANCIENT_ROOT, ancient_root, AncientRoot, ancientRoot_t, LIFECYCLE_POOL_CAP, ancient_root_fields) \
    X(17, GOLDMINE, goldmine, GoldMine, goldMine_t, LIFECYCLE_POOL_CAP, goldmine_fields) \
    X(18, MINE_OVERLAY, mineoverlay, MineOverlay, mineOverlay_t, LIFECYCLE_POOL_CAP, mineoverlay_fields) \
    X(19, ACOLYTE_MINE, acolyte_mine, AcolyteMine, acolyteMine_t, LIFECYCLE_POOL_CAP, acolyte_mine_fields) \
    X(20, CARGO, cargo, Cargo, cargo_t, LIFECYCLE_POOL_CAP, cargo_fields) \
    X(21, SOULTRAP, soultrap, SoulTrap, soulTrap_t, LIFECYCLE_POOL_CAP, soultrap_fields) \
    X(22, RESEARCH, research, Research, research_t, LIFECYCLE_POOL_CAP, scalar_pool_fields) \
    X(23, FOOD, food, Food, food_t, LIFECYCLE_POOL_CAP, scalar_pool_fields) \
    X(24, STOCK, stock, Stock, stock_t, LIFECYCLE_POOL_CAP, stock_fields) \
    X(25, CHANNEL, channel, Channel, channel_t, LIFECYCLE_POOL_CAP, channel_fields) \
    X(26, DESTRUCTABLE, destructable, Destructable, destructable_t, DESTRUCTABLE_POOL_CAP, destructable_fields) \
    X(27, CONSTRUCTION, construction, Construction, construction_t, LIFECYCLE_POOL_CAP, construction_fields) \
    X(28, ITEM, item, Item, item_t, LIFECYCLE_POOL_CAP, item_fields) \
    X(29, PILLAGE, pillage, Pillage, pillage_t, LIFECYCLE_POOL_CAP, scalar_pool_fields) \
    X(30, CARRION_WAVE, carrion_wave, CarrionWave, carrionWave_t, LIFECYCLE_POOL_CAP, carrion_wave_fields) \
    X(31, IMPALE_WAVE, impale_wave, ImpaleWave, impaleWave_t, LIFECYCLE_POOL_CAP, impale_wave_fields) \
    X(32, LOCUST_SWARM, locust_swarm, LocustSwarm, locustSwarm_t, LIFECYCLE_POOL_CAP, locust_swarm_fields) \
    X(33, LOCUST_MEMBER, locust_member, LocustMember, locustMember_t, LIFECYCLE_POOL_CAP, locust_member_fields) \
    X(34, IMPALE_LIFT, impale_lift, ImpaleLift, impaleLift_t, LIFECYCLE_POOL_CAP, impale_lift_fields)

typedef enum {
#define G_COMPONENT_ID(id, ID, member, Name, type, cap, fields) COMPONENT_##ID = id,
    G_COMPONENTS(G_COMPONENT_ID)
#undef G_COMPONENT_ID
} componentId_t;

/* Intrusive owner list; links are process-owned and rebuilt after loading. */
typedef struct component_s {
    uint32_t id;
    struct component_s *next;
} component_t;

/* Target-owned Pillage ledger. Only buildings that suffer qualifying hits allocate
 * one. Damage/remainder belong to the receiving building AND attacking player:
 * another player's attacks must not consume fractional rewards. No entity refs. */
typedef struct {
    component_t component;
    double damage_remainder[MAX_PLAYERS]; /* uncompleted DataB damage steps */
    double gold_remainder[MAX_PLAYERS];   /* fractional pre-upkeep currency */
    double lumber_remainder[MAX_PLAYERS];
} pillage_t;

typedef struct {
    component_t component;
    uint32_t caster_spawn_time, identity, ability, level;
    vec2_t direction, previous_position;
    float travel_distance, travelled, speed, initial_width, final_width;
    float damage_per_target, remaining_damage;
    bool capped;
} carrionWave_t;

/* One point-cast Impale wave. Damage and the advancing sweep are simulation
 * owned; visual spikes, stun and lift have separate lifecycles. */
typedef struct {
    component_t component;
    vec2_t origin, direction;
    float distance, duration, half_width, damage, previous_distance;
    uint32_t start_ms, caster_spawn_time, ability, level;
    bool uninterruptible;
} impaleWave_t;

/* Temporary vertical arc for an Impale victim; does not replace authored
 * FlyHeight, so flight and other height owners remain independent. */
typedef struct {
    component_t component;
    uint32_t start_ms, end_ms;
    float start_offset, peak_height;
    bool vulnerable;
} impaleLift_t;

typedef struct {
    component_t component;
    uint32_t caster_spawn_time, ability, level;
    uint32_t start_ms, end_ms, next_release_ms, release_interval_ms;
    uint32_t recall_deadline_ms;
    uint32_t total, released, unit_id;
    float area, target_cap, heal_factor, return_threshold;
    bool active, recalling;
} locustSwarm_t;

typedef struct {
    component_t component;
    edict_t *controller; /* F_EDICT; generation checked by controller_spawn_time */
    uint32_t controller_spawn_time;
    edict_t *target; /* F_EDICT; generation checked by target_spawn_time */
    uint32_t target_spawn_time;
    uint32_t state, next_acquire_ms, next_attack_ms, release_index;
    float damage_credit;
} locustMember_t;

/* Shop-owned stock list retained across patron selection and purchases. */
typedef struct stock_s {
    component_t component;
    uint32_t item_slots, unit_slots;
    bool items_initialized;
    uint32_t item_count;
    shopStockItem_t items[MAX_SHOP_STOCK];
    bool units_initialized;
    uint32_t unit_count;
    shopStockItem_t units[MAX_SHOP_STOCK];
} stock_t;

/* Shop command-card authoring context for patron and merchandise slots. */
typedef struct {
    gameClient_t *client;
    edict_t *shop;
    gameCommandButton_t *buttons;
    uint8_t max_buttons;
} shopItemButtonsParams_t;

/* Pawn transaction context preserving buyer/item identity and refund output. */
typedef struct {
    edict_t *clent;
    edict_t *shop;
    edict_t *carrier;
    edict_t *item;
} shopPawnItemParams_t;

#define WC3_ANIMATION_PROPERTIES_SIZE 128

/* Unreachable-route fallback phase preventing repeated retries against the same goal. */
typedef enum {
    MOVE_FALLBACK_NONE,
    MOVE_FALLBACK_RETRY,
    MOVE_FALLBACK_APPLIED,
} moveFallbackState_t;

/* Movement diagnostic classification; describes route wait versus actual blocked travel. */
typedef enum {
    MOVE_DIAG_NONE,
    MOVE_DIAG_ROUTE_WAIT,
} moveDiagState_t;

/* Projectile-owned fixed-point splash/impact profile captured when artillery launches. */
typedef struct artillery_s {
    component_t component;
    uint32_t attack_type, area_targets, targets_allowed;
    float area_full, area_medium, area_small, factor_medium, factor_small;
    /* Snapshotted Aline follow-through (not Attack Ground). A zero distance
     * disables piercing even if player technology later changes in flight. */
    float spill_distance, spill_radius;
    vec2_t line_origin;
    bool tree_attack_allowed;
} artillery_t;

/* Ancient root/unroot lifecycle including reversible transition phases. */
typedef enum {
    ANCIENT_ROOT_UNINITIALIZED,
    ANCIENT_ROOTED,
    ANCIENT_ROOTING,
    ANCIENT_UPROOTED,
    ANCIENT_UPROOTING,
} ancientRootMode_t;

/* Optional active building-construction record; completion/cancellation releases its ownership. */
typedef struct {
    component_t component;
    bool paused;
    constructionType_t type;
    edict_t *primary_builder; /* Human Repair owner; only meaningful for Human construction */
    edict_t *worker;          /* Orc/Night Elf internal worker; Undead summoner while casting */
    uint32_t worker_spawn_time; /* validates worker pointer across remove/reuse */
    bool worker_inside;
    bool consumes_worker;
    bool restore_invulnerable;
    bool restore_paused;
    bool restore_hidden;
    uint32_t worker_release_time; /* Undead summon animation release time; 0 for other strategies */
    float progress;
    float duration_ms; /* override of UnitBalance buildTime for Tiny Structures; 0 uses normal duration */
    bool paid;
    uint32_t payer;
    int32_t gold, lumber;
} construction_t;

/* Producer-owned queued research progress and authored upgrade identity. */
typedef struct {
    component_t component;
    uint32_t upgrade;     /* research rawcode on queue edicts; target unit type on in-place upgrades */
    int32_t level;        /* 1-based level being researched */
    int32_t gold, lumber; /* exact charged cost, retained for cancellation */
    float duration;    /* seconds */
    float progress;    /* seconds elapsed for the active queue head */
} research_t;

/* Producer-owned rally point/entity identity retained for newly completed units. */
typedef struct {
    component_t component;
    rallyTargetType_t type;
    vec2_t point;
    edict_t *entity;
    uint32_t entity_spawn_time;
} rally_t;

/* Unit-owned food contribution/reservation ledger applied once across production/death transitions. */
typedef struct {
    component_t component;
    int32_t used; /* food currently accounted to s.player; queue-head reservations live here */
    int32_t made; /* food capacity currently accounted to s.player */
} food_t;

/* Worker-owned construction/repair relationship and concrete initiating ability. */
typedef struct {
    component_t component;
    uint32_t ability;
    bool primary;
    float gold_accum;
    float lumber_accum;
} buildwork_t;

/* Persistent Hero death/revival queue state; awaiting revival differs from queued revival.
 * It lives on the Hero edict; queue_next links the Hero into a producer's production chain
 * without borrowing hero->build, which may have independent gameplay use. */
typedef struct {
    component_t component;
    bool awaiting;
    bool reviving;
    edict_t *producer;
    edict_t *queue_next;
    uint32_t player;
    int32_t gold, lumber;
    float progress;
} revival_t;

/* Hidden sacrifice-result queue record retaining the consumed worker for cancellation.
 * The queue item is the hidden result unit, so generic unit AI stays Pit-free. */
typedef struct {
    component_t component;
    edict_t *worker;
    uint32_t worker_spawn_time;
    bool restore_paused;
    bool restore_hidden;
} sacrifice_t;

/* Timed demolition/refund state owned by the active Unsummon ability. */
typedef struct {
    component_t component;
    edict_t *target;
    uint32_t target_spawn_time;
    uint32_t ability, level;
    bool approaching, starting;
    float removed_health;
    int32_t gold_paid, lumber_paid;
} unsummon_t;

/* Hide/fade/reveal state owned by Shadow Meld; record presence alone is not invisibility. */
typedef struct {
    component_t component;
    uint32_t fade_start; /* server time when the current uninterrupted stationary fade began */
    bool fading;
    bool active;
    bool hide_order_active; /* Ahid/ambush: suppress voluntary acquisition until replaced */
} shadowMeld_t;

/* Call-to-Arms pairing, transformation and return state retained by the owning worker. */
typedef struct {
    component_t component;
    uint32_t ability;          /* Amil alias that supplied Data A/B and duration */
    uint32_t normal_type;      /* Data A: worker form retained across the timed morph */
    uint32_t militia_type;     /* Data B: alternate combat form */
    edict_t *partner;        /* Hall being approached for militia/militiaoff */
    uint32_t partner_spawn_time;
    uint8_t previous_resource; /* returnResource_t remembered for explicit Back to Work */
    bool active;            /* unit has completed the Peasant -> Militia morph */
    bool returning;         /* current pairing order is militiaoff */
} militia_t;

/* Reversible Polymorph snapshot preserving the first pre-morph unit appearance/stats. */
typedef struct {
    component_t component;
    uint32_t ability;          /* Aply-derived ability that owns the active morph */
    uint32_t buff;             /* configured timed buff; stock Sorceress uses Bply */
    uint32_t form_type;        /* first authored Ply2/Ply3/Ply4/Ply5 unit rawcode */
    uint32_t original_model;   /* presentation state restored when the buff ends */
    float original_scale;
    float original_move_speed;
} polymorph_t;

/* Raven-form type/altitude transition ownership independent of replacement orders. */
typedef struct {
    component_t component;
    float fly_height; /* authored Raven Form height applied after the forward morph clip */
    float rise_start;
    float rise_duration;
    ravenRiseState_t rise_state;
} raven_t;

/* Ability-owned blight expansion schedule and source footprint state. */
typedef struct {
    component_t component;
    uint32_t ability;      /* concrete Abli-derived alias owning this state */
    float radius;       /* current expanded radius */
    uint32_t next_update;  /* next authored expansion deadline */
} blightGrowth_t;

/* Ensnare-owned flyer landing/restoration snapshot and bound-status identity. */
typedef struct {
    component_t component;
    float adjust; /* DataA Air Unit Lower Duration (seconds); 0 snaps */
    float height; /* DataB land start, or authored moveHeight while rising */
    uint32_t start;  /* G_Time() when current land/rise phase began */
    ensnareHeightState_t phase;
} ensnare_t;

/* Ancient root/unroot collision, placement and transition state retained by its ability. */
typedef struct {
    component_t component;
    ancientRootMode_t mode;
    uint32_t ability;
    uint32_t unit_type;
    uint32_t rooted_defense_type;
    uint32_t transition_end_time;
    vec2_t destination;
    edict_t *approach_goal;
    uint32_t approach_goal_spawn_time;
    float mobile_collision;
    float rooted_collision;
    bool has_mobile_collision;
    bool has_rooted_collision;
    bool rooted_turning;
    bool approaching;
} ancientRoot_t;

/* Finite gold reservoir and worker admission ownership for a mine entity. */
typedef struct {
    component_t component;
    edict_t *mine;
    uint32_t mine_spawn_time;
    uint32_t occupants; /* mine-owned admission count; worker-owned records use mine instead */
    bool restore_invulnerable;
} goldMine_t;

/* Haunted/Entangled mine overlay state; the original mine remains the gold reservoir. */
typedef struct {
    component_t component;
    edict_t *parent;
    uint32_t parent_spawn_time;
    uint32_t income_time;
    uint32_t active_interval_index;
    /* Entangle Gold Mine owns caster-local ability presentation for exactly
     * the overlay lifetime. Generation guards keep a recycled edict slot
     * from inheriting the hidden/permanent Aent state after load/teardown. */
    edict_t *caster;
    uint32_t caster_spawn_time;
    edict_t *entangle_tree;
    uint32_t entangle_tree_spawn_time;
    uint32_t entangle_ability;
    bool entangle_permanent_before;
} mineOverlay_t;

/* Acolyte visible-slot harvesting relationship separate from hidden mine cargo. */
typedef struct {
    component_t component;
    edict_t *mine;
    uint32_t mine_spawn_time;
    int32_t slot;
} acolyteMine_t;

/* Item-edict ownership, charges and inventory/world lifecycle state. */
typedef struct {
    component_t component;
    edict_t *carrier;
    int32_t inventory_slot;
    bool in_world;
    uint32_t charges;
    uint32_t drop_id;        /* SetItemDropID unit rawcode metadata */
    int32_t user_data;       /* SetItemUserData script scratch */
    bool pawnable_set;    /* SetItemPawnable overrode ItemData.pawnable */
    bool pawnable;        /* effective pawnable when pawnable_set */
    bool droppable_set;   /* SetItemDroppable overrode ItemData.droppable */
    bool droppable;       /* effective droppable when droppable_set */
    bool drop_on_death_set; /* per-item death-drop override */
    bool drop_on_death;     /* effective death-drop flag when overridden */
    bool pending_use_removal; /* final perishable charge retained for use-event context */
    edict_t *pending_use_carrier;
    uint32_t pending_use_carrier_spawn_time;
    int32_t pending_use_slot;
    edict_t *soul_target; /* pending AIso target or target bound to filled Asou item */
    uint32_t soul_target_spawn_time;
} item_t;

/* Destructable-owned pathing, health, animation and authored object metadata. */
typedef struct {
    component_t component;
    /* Set only for destructables originating from war3map.doo. */
    bool map_placed;

    /*
     * During generated map initialization, CreateDestructable() binds named
     * gg_dest_* handles back to these already-created map instances.
     * One preplaced instance may be claimed only once.
     */
    bool script_bound;

    bool dead;
    bool blighted; /* one-way destructable presentation state */
    bool pathing_active;
    bool placement_solid;
    bool loot_processed;
    float occluder_height; /* mutable elevator level, measured above the destructable origin */

    uint32_t editor_id;
    uint32_t item_table;

    pathTex_t *alive_pathtex;
    pathTex_t *death_pathtex;
    float alive_collision;

    ARRAY(droppableItemSet_t const, drop_sets);
} destructable_t;

/* Transport-owned occupant identity and capacity bookkeeping. */
typedef struct {
    component_t component;
    edict_t *units[MAX_CARGO];
    uint32_t count;
} cargo_t;

/* Way Gate-owned destination and activation state retained independently of traveler routes. */
typedef struct {
    component_t component;
    vec2_t destination;
    bool destination_set;
    bool active;
} waygate_t;

/* Avatar-owned reversible unit-stat and presentation snapshot. */
typedef struct {
    component_t component;
    uint32_t level;
    float armor, health;
    float original_scale;
    int32_t damage;
} avatar_t;

/* Sleep eligibility, wake timing and status ownership retained by the unit. */
typedef struct {
    component_t component;
    bool can_sleep; /* mutable natural/night sleep eligibility; seeded from UnitData.canSleep */
    bool sleeping;  /* natural creep sleep only; intentionally excludes spell-induced BUsL */
} sleep_t;

/* Soul Trap-owned carrier list and trapped-target identity; absent outside active captures. */
typedef struct {
    component_t component;
    edict_t *head; /* carrier-owned list of trapped unit edicts */
    uint32_t head_spawn_time;
    edict_t *carrier; /* target-side back reference */
    uint32_t carrier_spawn_time;
    edict_t *next; /* target-side next link for the carrier list */
    uint32_t next_spawn_time;
    edict_t *item; /* filled item bound to this trapped unit */
    uint32_t item_spawn_time;
    uint32_t viewer; /* owner whose forced-visibility reference was installed */
    bool trapped_ability_added; /* Asou was added by the trap to this target */
    bool possession_added; /* Asou was added by the trap to this carrier */
} soulTrap_t;

/* Spell channel identity and cast serial; stale callbacks cannot match a replacement cast. */
typedef struct {
    component_t component;
    uint32_t code;     // ability code being channeled (0 = none)
    uint32_t serial;   // cast identity; old thinkers cannot continue or cancel a replacement cast
    uint32_t owner_spawn_time; // thinker copy of caster identity; rejects reused owner slots
    uint32_t target_spawn_time; // thinker copy of target identity; rejects reused target slots
    vec2_t origin; // position when channel started (movement cancels channel)
    edict_t *source_item; /* pending spell-approach thinker owns this inventory origin */
    uint32_t source_item_spawn_time;
} channel_t;

/* Source/recipient presentation identity used to replace aura overlays without confusing ownership. */
typedef enum {
    AURA_EFFECT_NONE,
    AURA_EFFECT_RECIPIENT,
    AURA_EFFECT_SOURCE
} auraEffectRole_t;

/* WC3-owned multi-turn path. Generic search storage is caller-provided; no
 * shared flow field or search-node pointers survive in this travel scratch.
 * The legacy routePath_t below mirrors only the current turn for consumers
 * that still inspect path.valid/path.waypoint. */
#define WC3_LOCAL_ROUTE_CAPACITY 16
typedef struct {
    vec2_t points[WC3_LOCAL_ROUTE_CAPACITY];
    vec2_t requested_goal;
    vec2_t navigation_goal;
    edict_t *goal;
    uint32_t goal_spawn_time;
    uint32_t map_revision;
    float radius;
    uint8_t blocked_flags;
    uint8_t count, cursor;
    cmRouteStatus_t status;
    bool valid;
    bool dynamic_detour; /* local idle-body snapshot only; never a shared flow */
} wc3LocalRoute_t;

/* Active travel scratch owned by Move steering; absent after arrival, Stop, death or a stationary move. */
typedef enum {
    MOVE_NAV_NONE, MOVE_NAV_MOVING, MOVE_NAV_WAITING, MOVE_NAV_PARTIAL,
    MOVE_NAV_BLOCKED_RETRY, MOVE_NAV_APPROACH_REACHED
} moveNavState_t;

typedef struct {
    vec2_t last_origin;
    float last_distance;
    uint32_t blocked_frames;
    uint32_t dynamic_retry_time; /* rate-limit local idle-body A* attempts */
    bool dynamic_retry_valid;
    uint32_t flow_generation; /* active static-route field selected this tick */
    bool flow_goal_reached; /* mover occupies the route's adjusted goal cell */
    bool flow_unreachable;  /* field exists but current cell has no route */
    bool flow_direct;       /* static path from mover to requested goal is clear */
    /* Navigation progress, not an ability/order completion signal. */
    moveNavState_t nav_state;
    uint32_t active_move_goal_generation; /* protects point/transport Move target incarnation */
    bool displacement_active; /* temporary construction exit is being walked */
    vec2_t displacement_target;
    vec2_t flow_fallback_target; /* last unreachable fallback request */
    vec2_t flow_fallback_approach; /* temporary reachable waypoint; target remains authoritative */
    float flow_fallback_radius;
    uint32_t flow_fallback_time;
    edict_t *flow_fallback_goal;
    uint32_t flow_fallback_goal_spawn;
    uint32_t flow_fallback_revision;
    moveFallbackState_t flow_fallback_state;
    routePath_t path; /* compatibility view of WC3's current local waypoint */
    wc3LocalRoute_t local_route; /* retained multi-turn sequence, runtime only */
    float group_speed;  // dynamic slowest-active-member cap (0 = no cap)
    uint32_t group_move_id; /* zero for non-formation orders; persists across save */
    vec2_t group_goal; /* source click, distinct from this member's waypoint */
    float group_last_effective_speed; /* transient speed-change detector */
    uint32_t group_speed_checked_at; /* transient refresh throttle */
    bool group_speed_checked; /* transient refresh throttle validity */
    float heading;      // avoidance-resolved heading chosen this tick by unit_changeangle; movement follows it
    vec2_t route_resume_direction;
    vec2_t route_resume_goal_origin;
    edict_t *route_resume_goal;
    uint32_t route_resume_goal_spawn, route_resume_time;
    uint32_t route_resume_revision; /* prevent stale heading reuse after path-map rebuild */
    float route_resume_radius;
    uint8_t route_resume_flags;
    bool route_resume_valid, route_resume_active;
    bool path_wait_active;
    uint32_t path_wait_start, path_wait_goal_number, path_wait_goal_spawn;
    vec2_t path_wait_origin;
    vec2_t worker_avoid_origin; /* start of the active resource-worker avoidance corridor */
    float worker_avoid_heading;  /* direct corridor heading captured when local blocking begins */
    uint32_t worker_avoid_blocked_frames; /* consecutive blocked decisions before queue escape */
    bool worker_avoid_active;    /* resource-worker corridor is constraining lateral sidesteps */
    vec2_t egress_target;        /* nearest static-pathable point while leaving a blocked footprint */
    bool egress_valid;           /* mover stands inside blocked static pathing and must step out first */
} movement_t;

/* Orders survive stationary pauses and combat detours; consumed by Move, Patrol, guard and interaction abilities. */
typedef struct {
    uint32_t build_project; /* accepted worker construction rawcode, independent of player cursor */
    edict_t *build_preview; /* accepted order's translucent Construction Site Indicator */
    uint32_t waygate_target_spawn_time; /* guards the target edict while explicitly approaching a Way Gate */
    edict_t *waygate_target; /* authoritative gate target owned by CAbilityWarp */
    edict_t *waygate_goal; /* CAbilityWarp-owned approach waypoint/entity */
    edict_t *wisp_egress_tree;   /* harvested tree whose footprint a Wisp is currently leaving */
    uint32_t wisp_egress_tree_spawn_time;
    vec2_t wisp_egress_target;   /* nearest local point clear of the harvested tree footprint */
    bool wisp_egress_active, wisp_egress_target_valid;
    edict_t *attackmove_waypoint;  // resume attack-move after a combat detour
    vec2_t patrol_a, patrol_b; /* stable endpoints; waypoint-ring edicts are transient */
    bool patrol_active, patrol_to_b;
    edict_t *patrol_goal; /* transient steering waypoint for the active endpoint */
    uint32_t patrol_goal_serial; /* detect recycling of patrol_goal in the waypoint ring */
    /* One deferred Patrol owner after its leg hands off to user Shift orders.
     * World points survive queued Move/Attack resetting ordinary patrol fields.
     * Never insert hidden continuation commands into the limited user FIFO. */
    vec2_t patrol_resume_a, patrol_resume_b;
    bool patrol_resume_to_b, patrol_resume_pending;
    uint32_t patrol_resume_owner_spawn;
    unitOrder_t patrol_resume_order; /* original executing command, not the queued successor */
    edict_t *follow_target;        // persistent unit-target Move/Smart goal; resumed after combat
    uint32_t follow_target_spawn_time; /* reject reused slots during follow/return */
    /* Suppress a failed automatic chase temporarily; explicit Attack bypasses it. */
    edict_t *failed_chase_target;
    uint32_t failed_chase_target_spawn, failed_chase_retry_at;
    uint32_t chase_unreachable_since; /* temporary unreachable child, not parent completion */

    bool holding_position;
    /* Stop establishes a WC3 guard point. Automatic idle combat may leave
     * that point temporarily, then returns once the combat detour ends. */
    vec2_t guard_position;
    unitGuardState_t guard_state;
    /* Neutral Hostile's spawn anchor is independent of player Stop. */
    vec2_t creep_guard_origin;
    uint32_t creep_guard_last_hit_ms;
    uint32_t creep_guard_outside_ms;
    uint32_t creep_guard_return_retries;
    uint32_t creep_guard_retry_at_ms;
    bool creep_guard_enabled;
    creepGuardPhase_t creep_guard_phase;
    bool explicit_allied_attack;
    bool cargo_unload_pending; /* Drop ability: unload after point-move arrival */
    uint32_t cargo_unload_ability; /* initiating concrete AbilityData rawcode */
    edict_t *cargo_unload_goal; /* prevents a replacement point order from inheriting unload */
    uint32_t cargo_unload_goal_spawn_time;
    edict_t *resource_goal; /* original mine/tree while returning carried resources */
    uint32_t resource_goal_spawn_time; /* reject recycled mine/tree edict */
    bool resource_return_explicit; /* one-shot player Return, not automatic Resume */
    unitOrder_t active; /* accepted command being executed; empty order name when none */
    unitOrderQueue_t queue; /* Shift orders retained across travel/attack/work transitions */
    edict_t *item_drop; /* carried item owned by a pending point-drop/give approach */
} unitOrders_t;

/* Destination-owned flow cache and waypoint incarnation; allocated only for routing targets. */
typedef struct {
    uint32_t serial;
    edict_t *shared_goal; /* group waypoint routes share one destination field */
    uint32_t field, time;
    vec2_t origin;
    float radius;
} routeCache_t;

/* Awan scheduling and private waypoint ownership; persists between autonomous trips, released on disable/death. */
typedef struct {
    uint32_t next_time, random_state, goal_generation;
    uint32_t waypoint_spawn_time; /* private destination incarnation; slot/route serial alone can repeat */
    edict_t *goal, *waypoint;
} wander_t;

/* Sound variants/pending channels; registration or queueing attaches, entity teardown releases. */
typedef struct {
    uint16_t select[MAX_UNIT_SELECT_SOUNDS];
    uint8_t num_select;
    uint16_t yes[MAX_UNIT_SELECT_SOUNDS];   /* order confirmation ("Yes" sounds) */
    uint8_t num_yes;
    uint16_t ready[MAX_UNIT_SELECT_SOUNDS]; /* training completion ("Ready" sounds) */
    uint8_t num_ready;
    uint16_t chop[3]; uint8_t num_chop;        /* weapon-vs-wood impact variants */
    int pending;
    int owner_pending;                  /* owner-only one-shot queued for next snapshot */
    int world_pending;                  /* unfiltered world one-shot queued for next snapshot */
    uint8_t world_pending_event;
    int death;
} unitSounds_t;

/* Process-owned table row views; spawn binds them and save/load reconstructs them by class identity. */
typedef struct edictData_s {
    UnitProfile_t const *UnitProfile;
    UnitBalance_t const *UnitBalance;
    UnitData_t const *UnitData;
    UnitUI_t const *UnitUI;
    UnitWeapons_t const *UnitWeapons;
    UnitAbilities_t const *UnitAbilities;
    Doodads_t const *Doodads;
    ItemData_t const *ItemData;
    DestructableData_t const *DestructableData;
} entityData_t;

/* Unit combat, progression and ability state; effects and waypoints do not reserve these fixed buffers.
 * Retained after first use so status incarnation IDs and callback slot addresses remain stable. */
typedef struct {
    uint32_t attack_cooldown_end_time, attack_backswing_end_time; /* independent weapon/hit gates, simulation ms */
    uint32_t attack_target_spawn_time; /* active Attack target incarnation */
    uint32_t war_club_ability; /* equipped War Club ability alias, zero when unequipped */
    uint32_t war_club_attacks_remaining; /* committed Attack 2 swings left */
    uint16_t war_club_previous_image; /* entity texture override to restore on unequip */
    unitAttack_t attack1;
    unitAttack_t attack2;
    uint32_t defense_type;   /* WC3 defType index: small/medium/large/fort/normal/hero/divine/none */
    float armor_value;    /* computed armor ('realdef', incl. hero AGI/modifiers) */
    float permanent_armor_bonus; /* research/permanent modifiers preserved across hero recompute */
    float temporary_armor_bonus; /* item/temporary modifiers preserved across hero recompute */
    float permanent_health_bonus; /* research/permanent maximum-health modifiers preserved across hero recompute */
    /* Portion of the aggregate Hero bonus owned by passive skill ranks.
     * Items and tomes have independent lifetimes. */
    int32_t skill_bonus_agi, skill_bonus_intel, skill_bonus_str;
    float temporary_health_bonus; /* temporary maximum-health modifiers restored on expiration */
    float temporary_mana_bonus; /* item/temporary maximum-mana modifiers preserved across hero recompute */
    float health_regen_bonus; /* researched/permanent HP regeneration modifiers */
    float mana_regen_bonus; /* research/permanent mana regeneration modifiers */
    doodadHero_t hero; /* authored/native Hero progression; zero for ordinary units */
    cstring_t proper_name; /* selected runtime Hero name; persists independently of the unit type's name list */
    uint32_t score_level_xp; /* scripted XP retained across ownership changes */
    uint32_t shortcut_alert_until; /* transient Hero-button damage pulse */
    heroability_t ranks[MAX_HERO_ABILITIES];
    heroabilitystatus_t statuses[MAX_UNIT_STATUSES];
    /* Derived index of occupied timed statuses; rebuilt after spawn/load. */
    uint32_t timed_status_update_mask;
    uint32_t status_occupied_mask;
    uint32_t next_status_id;
    abilityCooldown_t cooldowns[MAX_UNIT_COOLDOWNS];
    edictAbilities_s overrides;
    uint32_t autocast;
} unitState_t;

/* Unit-specific sight overrides and Apiv reveal state; attached on mutation, retained until teardown. */
typedef struct {
    uint16_t forced[MAX_PLAYERS]; /* forced references by capture/reveal owner */
    uint32_t shared; /* explicit recipients of this unit's ordinary sight */
    uint32_t reveal_until; /* Apiv server-time deadline after spawn/attack/cast */
} visibility_t;
/* Carried-resource transaction state; an empty worker needs no record. */
typedef struct {
    uint32_t gold, lumber;
} harvest_t;
/* Physical item slots; attach on first ownership, retain until teardown independently of ability capacity. */
typedef struct {
    edict_t *slots[MAX_INVENTORY];
} inventory_t;
/* Basic-attack launch snapshot and one-time Defend reflection state; launch to projectile teardown. */
typedef struct {
    uint32_t attack_type;
    uint32_t owner_spawn_time;
    uint32_t arrow_ability; /* empowered shot's concrete alias; 0 for ordinary attacks */
    uint32_t arrow_level; /* launch-time rank, unaffected by later learning/toggles */
    bool reflected;
} attackMissile_t;

/* Independent game-owned switches, also used by items/destructables; stun is derived from statuses. */
typedef enum {
    UNIT_FLAG_IGNORE_ALARM = 1u << 0, /* UnitIgnoreAlarm: suppress automatic attacked notifications */
    UNIT_FLAG_INVULNERABLE = 1u << 1, /* explicit damage immunity, independent of timed statuses */
    UNIT_FLAG_PAUSED = 1u << 2, /* suspend AI/travel; independent of stun and timed life */
    UNIT_FLAG_NO_PATHING = 1u << 3, /* bypass pathfinding for scripted movement */
    UNIT_FLAG_TIMED_LIFE_PAUSED = 1u << 4, /* UnitPauseTimedLife: freeze BTLF expiry */
    UNIT_FLAG_TRAINING = 1u << 5, /* hidden unfinished production result */
    UNIT_FLAG_TRAINING_FOOD_WAIT_NOTIFIED = 1u << 6, /* one-shot queue-head Nofood notification */
    UNIT_FLAG_RALLY_INDICATOR = 1u << 7, /* presentation-only Rally marker entity */
    UNIT_FLAG_USES_ALT_ICON = 1u << 8, /* scripted alternate command icon */
    UNIT_FLAG_ANIMATION_OVERRIDE = 1u << 9, /* advance authored animation while paused */
    UNIT_FLAG_VERTEX_COLOR_SET = 1u << 10, /* runtime vertex tint has a value */
    UNIT_FLAG_VERTEX_COLOR_OVERRIDE_SET = 1u << 11, /* vertex tint was explicitly overridden */
    UNIT_FLAG_SCRIPT_PAUSED = 1u << 12, /* PauseUnit ownership, separate from transform/cargo pauses */
} unitFlags_t;

/* Authoritative game entity; server-shared prefix stays fixed and optional roles own their lifecycle state. */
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

    // keep above in sync with server.h
    uint32_t class_id;
    uint32_t variation;
    uint32_t summon_ability; /* creating ability identity for summoned units and owned visual effects */
    uint32_t phoenix_fire_next_ms; /* Apxf next automatic attack; save-safe game clock */
    uint32_t phoenix_hatch_ms; /* Aphx egg rebirth deadline; zero if not a rebirth egg */
    uint32_t phoenix_owner_spawn_time; /* AHpx caster incarnation for recast; survives egg rebirth */
    uint32_t status_effect_code; /* presentation-only ownership identity; saved so removal can find effects after load */
    auraEffectRole_t aura_effect_role; /* stable source/recipient identity; independent of alias and current art */
    uint32_t spawn_time;
    wander_t *wander;
    routeCache_t *route;
    visibility_t *vision; /* optional forced/shared sight and invisibility reveal deadline */
    harvest_t *harvest; /* carried resources; absent while empty */
    uint32_t aiflags;
    uint32_t damage;
    attackMissile_t *missile; /* basic-attack launch profile; absent on spell missiles */
    uint32_t resources;
    uint32_t freetime;
    inventory_t *inventory; /* physical slots attach on first item ownership */
    edict_t *ground_next;
    float velocity;
    unitState_t *unit_state; /* unit-owned combat, progression, skills, statuses and cooldowns */
    uint32_t unit_flags; /* independent entity gameplay switches; unitFlags_t */
    uint32_t script_unit_types; /* UnitAddType/UnitRemoveType bitmask; bit N = UNIT_TYPE N */
    uint32_t unit_color;   // WC3_UNIT_COLOR_OVERRIDE_FLAG | playercolor; zero uses owner color
    int32_t user_data;     /* SetUnitUserData script scratch; no gameplay consumer reads it yet */
    bool reposition_pending; /* a script moved it; re-check pathing after the script ends */
    bool enter_world_pending; /* just created: the next step reports it as entering its regions */
    vec2_t old_origin; /* prior event sample: region/proximity events also track teleports, independent of travel */
    component_t *components; /* optional records owned by this edict */
    movement_t *movement; /* non-null while a travel operation owns routing scratch */
    unitOrders_t *orders; /* retained command intent, independent of active travel */
    edictStat_t health;
    edictStat_t mana;
    MOVETYPE movetype;
    TARGTYPE targtype;
    edict_t *goalentity; /* current behavior target: attacks, spells, missiles and travel share this lifecycle slot */
    edict_t *combatentity;
    edict_t *owner;
    edict_t *build;
    animation_t const *animation;
    float animation_speed; /* JASS SetUnitTimeScale multiplier for the simulation animation clock */
    /* Warcraft Required Animation Names (UnitProfile.animProps/uani) plus
     * AddUnitAnimationProperties mutations. The request is retained separately
     * so a property change can reselect the same logical animation family.
     * Owned names survive JASS caller strings and deferred model/animation resolution. */
    cstring_t animation_request; /* interned logical request; model resolution may be deferred */
    cstring_t queued_animation; /* JASS follow-up to an authored destructable clip */
    cstring_t animation_props; /* interned normalized tag set */
    unitbalance_t runtime;
    color32_t vertex_color;
    umove_t *currentmove;
    unitRace_t race;
    float wait;
    unitInfo_t unitinfo;
    unitSounds_t *sound; /* optional resolved responses and pending sound channels */

    void (*stand)(edict_t *);
    void (*birth)(edict_t *);
    void (*prethink)(edict_t *);
    void (*think)(edict_t *);
    void (*die)(edict_t *, edict_t *);
    void (*pain)(edict_t *);

    entityData_t data;
};

typedef struct edictData_s edictData_s;
typedef struct clientCamera_s clientCamera_s;

/* Borrow a physical inventory slot without synthesizing storage or changing ability capacity. */
static inline edict_t *G_InventoryItem(edict_t const *unit, uint32_t slot) {
    return unit && unit->inventory && slot < MAX_INVENTORY ? unit->inventory->slots[slot] : NULL;
}

/* Normalize flag reads for script booleans and saved temporary-state snapshots. */
static inline bool G_UnitHasFlag(edict_t const *ent, unitFlags_t flag) {
    return ent && (ent->unit_flags & flag) != 0;
}

/* Change one explicit switch without disturbing unrelated state or derived status contributions. */
static inline void G_SetUnitFlag(edict_t *ent, unitFlags_t flag, bool enabled) {
    assert(ent);
    if (enabled) ent->unit_flags |= flag;
    else ent->unit_flags &= ~flag;
}

/* An active travel operation may be paused/turning/waiting; absence means no routing owner. */
static inline bool G_UnitIsMoving(edict_t const *ent) { return ent && ent->movement != NULL; }

/* An entity that should be ignored by collision and physics: dead, hidden, or
 * not a live model.  Shared by g_phys.c (M_CheckCollision) and g_ai.c
 * (collision-aware movement). */
#define IS_HOLLOW(ent) ((ent->svflags & SVF_DEADMONSTER) || (ent->s.renderfx & RF_HIDDEN) || !ent->s.model || !ent->inuse)
#define MAX_UPKEEP_TIERS 10

/* Game-module lifetime registries, clients and constants retained across level-local operations. */
struct game_locals {
    uint32_t max_clients;
    uint32_t num_abilities;
    gameClient_t *clients;
    /* Parsed configuration caches shared by gameplay and HUD skin resolution. */
    struct {
        stbIniCache_t theme;
        stbIniCache_t map_skin;
        stbIniCache_t misc;
    } config;
    /* W3I gameDataSet selects a Warsmash-style Custom_V0/V1 or
     * Melee_V0/V1 sheet-data overlay for the active map. */
    char data_prefix[32];
    /* Resolved MiscData gameplay constants; table defaults are applied once during initialization. */
    struct {
        float attackHalfAngle;
        float maxCollisionRadius;
        float maxUnitSpeed;
        float decayTime;
        float boneDecayTime;
        float dissipateTime;
        float structureDecayTime;
        float bulletDeathTime;
        float closeEnoughRange;
        float dawnTimeGameHours;
        float duskTimeGameHours;
        float gameDayHours;
        float gameDayLength;
        float buildingAngle;
        float rootAngle;
        /* Unit-target Move/Smart follows use WC3 Misc distances, not attack
         * acquisition range. war3mapMisc.txt may override either value. */
        float followRange;
        float structureFollowRange;
        /* Automatic attack alarms use stock MiscGame tuning; map Misc overrides win. */
        float attackNotifyDelay;
        float attackNotifyRange;
        /* Neutral Hostile leash, read once per map instead of per creep tick. */
        float guardDistance;
        float maxGuardDistance;
        uint32_t guardReturnMs;
        /* Combat constants are sourced from Units\MiscGame.txt (and
         * war3mapMisc.txt overrides) rather than baked into attack code. */
        float defenseArmor;
        float strAttackBonus;
        float agiDefenseBonus;
        float agiDefenseBase;
        float strHitPointBonus;
        float intManaBonus;
        float intRegenBonus, strRegenBonus;
        float agiAttackSpeedBonus;
        float damageBonus[8][8];
        bool defendDeflection; /* Misc.DefendDeflection: permits Defend/Elune projectile returns */
        bool combatConstantsLoaded;
        int32_t foodCeiling;
        uint32_t upkeepUsageCount;
        uint32_t upkeepGoldTaxCount;
        uint32_t upkeepLumberTaxCount;
        float upkeepUsage[MAX_UPKEEP_TIERS];
        float upkeepGoldTax[MAX_UPKEEP_TIERS];
        float upkeepLumberTax[MAX_UPKEEP_TIERS];
    } constants;
};

/* Registered JASS event subscription with subject, limit/filter and callback context. */
struct gevent_s {
    edict_t *subject;
    uint32_t subject_spawn_time;
    bool subject_spawn_tracked;
    EVENTTYPE type;
    trigger_t *trigger;
    gtimer_t *timer;
    struct jass_function const *filter;
    handle_t region;
    uint32_t dialog_id, button_id; /* registration target, one-based */
    float range;
    uint32_t state;
    uint32_t limitop;
    float limitval;
    cstring_t variable;
    bool inuse;
    uint32_t handle_generation;
    uint8_t generation_exhausted;
};

/* Game-owned cinematic screen filter interpolation sampled into UI presentation results. */
typedef struct {
    uint32_t texture;
    BLEND_MODE blendmode;
    TEXMAP_FLAGS texmapflags;
    bool masked; /* texture has its own alpha channel (vignettes), not a plain fade mask */
    /* Independently authored filter endpoints for server-time interpolation. */
    struct {
        box2_t uv;
        color32_t color;
        uint32_t time;
    } start, end;
    bool displayed;
} cineFilter_t;

/* Level event queue and read/write ordinals preserving trigger delivery order. */
typedef struct {
    event_t handlers[MAX_EVENTS];
    gameEvent_t queue[MAX_EVENT_QUEUE];
    uint32_t write, read;
    uint32_t registry_high_water; /* derived: highest occupied handler slot plus one */
    uint64_t touch_trigger_mask[MAX_EVENTS / 64]; /* derived slots for region and unit-range subscriptions */
    uint64_t game_state_event_mask[MAX_EVENTS / 64]; /* derived slots for game-state-limit subscriptions */
} levelEvents_t;
enum {
    WC3_FOG_STATE_MASKED = 1,  /* JASS FOG_OF_WAR_MASKED: unexplored */
    WC3_FOG_STATE_FOGGED = 2,  /* JASS FOG_OF_WAR_FOGGED: explored without current sight */
    WC3_FOG_STATE_VISIBLE = 4, /* JASS FOG_OF_WAR_VISIBLE: explored with current sight */
};
/* One visibility mutation request passed to the game-owned fog grid updater. */
typedef struct {
    uint32_t player;
    uint32_t state;
    bool shared;
} fogWrite_t;


/* One player's current/explored visibility cells and dirty delivery state. */
typedef struct {
    uint8_t *visible;
    uint8_t *explored;
    uint8_t *visible_rows;
    uint8_t *dirty_visible_rows;
    uint8_t *dirty_explored_rows;
#ifdef WC3_FOW_PACKED_MASK
    uint16_t *packed_visible;
    uint16_t *packed_explored;
    uint32_t packed_stride;
#endif
    bool client_connected;
} fowPlayerGrid_t;

/* Map visibility grid dimensions, sharing and player-owned visibility storage. */
typedef struct {
    uint32_t width;
    uint32_t height;
    box2_t bounds;
    uint32_t omniscience_until[MAX_PLAYERS];
    uint8_t *blocked;
    uint32_t num_blocked;
    ARRAY(uint32_t, rim_cells);
    fowPlayerGrid_t players[MAX_PLAYERS];
} fowGrid_t;

#define BLIGHT_SWEEP_INTERVAL 100 // frames; resync cadence for undelivered rows; used by background sweep
#define BLIGHT_SWEEP_BYTES 512 // bytes; caps one sweep band payload; used by background resync

/* Mutable map blight cells and generation used by build validation, regeneration and presentation. */
typedef struct {
    uint32_t width, height;
    box2_t bounds;
    uint8_t *cells; /* mutable current Blight, one byte per 32-unit pathing cell */
    uint32_t *dirty_rows; /* one client bit per row; changed rows are sent once per client */
    uint32_t sweep_row[MAX_PLAYERS]; /* per-client background resync cursor; next row to sweep */
} blightGrid_t;

/* A fog modifier continuously applies one of the three JASS fog states while started. */
typedef struct fogmodifier_s {
    uint32_t player;
    uint32_t state;             /* WC3_FOG_STATE_* */
    bool is_rect;
    box2_t rect;               /* used when is_rect */
    vec2_t center;          /* used when !is_rect */
    float radius;            /* used when !is_rect */
    bool use_shared_vision;
    bool started;
} fogModifier_t;


/* Player AI command policy distinguishing script-directed and autonomous operation. */
typedef enum {
    BOT_NONE,
    BOT_CAMPAIGN,
    BOT_MELEE,
} botMode_t;

/* AI captain role selecting attack versus defense force ownership. */
typedef enum {
    BOT_CAPTAIN_ATTACK,
    BOT_CAPTAIN_DEFENSE,
    BOT_CAPTAIN_COUNT,
} botCaptainType_t;

/* Captain execution phase used by group assembly, travel and combat decisions. */
typedef enum {
    BOT_CAPTAIN_IDLE,
    BOT_CAPTAIN_FORMING,
    BOT_CAPTAIN_ACTIVE,
    BOT_CAPTAIN_RETREATING,
} botCaptainState_t;

/* Transient captain orders: record the destination actually issued to each
 * member, so amphibious planning cannot strand CaptainAtGoal at an
 * unreachable original coordinate. Bot/AI VMs are not saved. */
typedef struct {
    edict_t *unit;
    vec2_t destination;
    bool partial;
} botCaptainRoute_t;

/* Player AI force membership, target and route ownership for one captain. */
typedef struct {
    ARRAY(edict_t *, units);
    ARRAY(botCaptainRoute_t, routes);
    vec2_t home, goal;
    vec2_t position; /* TeleportCaptain logical control position, not world unit coordinates */
    bool position_valid;
    uint32_t desired;
    uint32_t disadvantage_since; /* group-flee persistence timer; valid while disadvantage_active */
    bool disadvantage_active;
    botCaptainState_t state;
} botCaptain_t;

/* Queued AI command payload consumed by the bot execution scheduler. */
typedef struct {
    int32_t command, data;
} botCommand_t;

/* Script guard assignment retaining a unit and its requested defense anchor. */
typedef struct {
    uint32_t class_id;
    vec2_t origin;
    edict_t *unit;
    int32_t replacements_used;
    bool replacement_pending;
} botGuardPost_t;

/* AI expansion/town location and construction ownership metadata. */
typedef struct {
    uint32_t entity_number;
    uint32_t spawn_time;
    uint32_t hall_id;
    vec2_t position;
    bool valid;
    bool build_accepted;
} botExpansion_t;

/* AI policy switches queried by acquisition, economy and captain decisions. */
typedef enum {
    BOT_TARGET_HEROES    = 1 << 0,
    BOT_PEONS_REPAIR     = 1 << 1,
    BOT_HEROES_FLEE      = 1 << 2,
    BOT_WATCH_MEGA       = 1 << 3,
    BOT_IGNORE_INJURED   = 1 << 4,
    BOT_HEROES_TAKE_ITEM = 1 << 5,
    BOT_UNITS_FLEE       = 1 << 6,
    BOT_GROUPS_FLEE      = 1 << 7,
    BOT_SLOW_CHOPPING    = 1 << 8,
    BOT_CAPTAIN_CHANGES  = 1 << 9,
    BOT_SMART_ARTILLERY  = 1 << 10,
    BOT_GROUP_TIMED_LIFE = 1 << 11,
    BOT_NEW_HEROES       = 1 << 12,
    BOT_RANDOM_PATHS     = 1 << 13,
    BOT_DEFEND_PLAYER    = 1 << 14,
    BOT_HEROES_BUY_ITEMS = 1 << 15,
    BOT_AMPHIBIOUS = 1 << 16, /* AI routing policy; never modifies unit movement domains */
    BOT_DISABLE_PATHING = 1 << 17, /* AI policy only; never ignore collision in orders */
} botFlag_t;

/* Per-player AI script/runtime ownership with captains, towns, production and queued commands. */
typedef struct {
    jass_t *vm;
    player_t *player;
    struct jass_function const *hero_levels;
    botCaptain_t captains[BOT_CAPTAIN_COUNT];
    vec2_t stage; /* SetStagePoint staging area; assault fallback when no enemy target is visible */
    bool stage_valid;
    vec2_t town_spot; /* ShiftTownSpot override for AI construction search; no world entity is moved */
    bool town_spot_valid;
    botExpansion_t expansion;
    edict_t *alliance_target; /* common.ai shared assault target; publication never issues orders */
    edict_t *enemy_base_target; /* completed StartGetEnemyBase result; NULL until discovery finishes */
    uint32_t enemy_base_ready_time;
    bool enemy_base_search_active;
    ARRAY(botCommand_t, commands);
    ARRAY(edict_t *, harvesters);
    ARRAY(botGuardPost_t, guards);
    botMode_t mode, pending_mode;
    uint32_t flags;
    int32_t replacement_count;
    uint32_t hero_id;
    uint32_t hero_level;
    bool repair_policy_dirty;
    uint32_t item_policy_last_scan; /* BZ_COMPAT_GUESS cadence for autonomous Hero item policy */
    uint32_t hero_buy_last_scan; /* BZ_COMPAT_GUESS cadence for autonomous Hero shop purchases */
    uint32_t flee_policy_last_scan; /* BZ_COMPAT_GUESS cadence for individual flee evaluation */
    uint32_t defend_policy_last_scan; /* BZ_COMPAT_GUESS cadence for allied-defense response */
    bool defend_player_active; /* engine-owned defense-captain diversion created by SetDefendPlayer */
    bool paused, stop_requested, restart_requested;
    char script[MAX_PATHLEN], pending_script[MAX_PATHLEN];
} bot_t;

/* Script-facing time-of-day suspension/override state distinct from the advancing world clock. */
typedef struct {
    int32_t hour;
    int32_t minute;
    int32_t ticks_remaining;
    bool active;
    bool initialized;
} falseTimeofday_t;

/* Authoritative day clock and interpolation state consumed by sight, regeneration and lighting. */
typedef struct {
    float elapsed;
    float pending;
    float scale;
    bool scale_set; /* An explicit zero freezes the day; the default rate is one. */
    bool pending_valid;
    bool suspended;
    falseTimeofday_t false_time;
} timeOfDay_t;

/* Authored terrain-fog equation selector passed to generic renderer fog presentation. */
typedef enum {
    WC3_ENV_FOG_NONE = 0,
    WC3_ENV_FOG_LINEAR,
    WC3_ENV_FOG_EXPONENTIAL_1,
    WC3_ENV_FOG_EXPONENTIAL_2,
} wc3EnvironmentFogStyle_t;

/* One authored terrain-fog endpoint including density, distance and color. */
typedef struct {
    int32_t style;
    float start;
    float end;
    float density;
    vec3_t color;
} wc3EnvironmentFogState_t;

/* Game-owned fog interpolation between authored endpoints. */
typedef struct {
    wc3EnvironmentFogState_t active;
    wc3EnvironmentFogState_t defaults;
    bool defaults_valid;
} wc3EnvironmentFog_t;

/* JASS/environment fog mutation request used to update the game's fog sampler. */
typedef struct {
    int32_t style;
    float start, end, density;
    vec3_t color;
} wc3EnvironmentFogParams_t;

/* Current-map registries, script VM and simulation clocks reset at map replacement. */
typedef struct {
    int32_t location;
    uint32_t priority;
} startLocationSlot_t;

typedef struct startLocationPriorities_s {
    uint32_t count;
    startLocationSlot_t slots[MAX_START_PRIO];
} startLocationPriorities_t;

/* Per-map presentation input, never serialized as a unit/controller or sent on the wire. */
typedef struct {
    uint32_t entity, spawn_time;
    vec2_t focus, alert_focus;
    bool detached;
} touchCamera_t;

typedef struct {
    float default_distance, maximum_distance;
    bool valid, initialized;
    touchCamera_t touch;
} clientCameraPreference_t;

struct level_locals {
    jass_t *vm;
    ggroup_t **groups;
    uint32_t num_groups;
    uint32_t group_capacity;
    uint32_t first_free_group;
    trigger_t triggers[MAX_TRIGGERS];
    uint32_t num_triggers;
    gtimer_t timers[MAX_TIMERS];
    uint32_t num_timers;
    /* Scratch list: derived from the live roots, never serialized. */
    uint32_t free_timer_slots[MAX_TIMERS], free_timer_count;
    timerdialog_t timer_dialogs[MAX_TIMERDIALOGS];
    leaderboard_t leaderboards[MAX_LEADERBOARDS];
    int32_t player_leaderboards[MAX_PLAYERS]; /* registry index, -1 = none */
    uint32_t leaderboard_dirty_clients;
    multiboard_t multiboards[MAX_MULTIBOARDS];
    multiboardItem_t multiboard_items[MAX_MULTIBOARD_ITEMS];
    texttag_t texttags[MAX_TEXTTAGS];
    hashtable_t hashtables[MAX_HASHTABLES];
    region_t regions[MAX_REGIONS];
    uint32_t num_regions;
    /* Transient: client slots whose WC3_LAYER_MULTIBOARD layout (custom board or
     * Team Resources) G_UpdateMultiboards rewrites this frame. */
    uint32_t multiboard_dirty_clients;
    uint32_t multiboard_suppressed_clients; /* serialized local display suppression */
    uint32_t team_resources_collapsed_clients; /* serialized local Team Resources panel state */
    uint32_t timer_dialog_dirty_clients; /* transient: clients whose timer layer must be resent */
    int32_t timer_dialog_last_index[MAX_CLIENTS]; /* transient player-number cache */
    int32_t timer_dialog_last_seconds[MAX_CLIENTS]; /* transient formatted-value cache */
    gweather_t weather_effects[MAX_WEATHER_EFFECTS];
    uint32_t next_weather_id;
    gLightning_t lightning_effects[MAX_LIGHTNING_EFFECTS];
    uint32_t next_lightning_id;
    uint32_t next_group_move_id; /* deterministic per-map identity for group Move legs */
    bot_t bots[MAX_PLAYERS];
    mapInfo_t const *mapinfo;
    PATHSTR map_path;
    /* Mutable map/lobby setup exposed by configuration natives before gameplay starts. */
    struct {
        char name[MAX_PATHLEN], description[MAX_TRIGSTR_LENGTH];
        uint32_t teams, players, game_types, game_type, map_flags;
        uint32_t placement, speed, difficulty, default_difficulty, resource_density, creature_density;
        uint32_t forced_start_locations;
        startLocationPriorities_t start_prio[MAX_PLAYERS], enemy_start_prio[MAX_PLAYERS];
    } setup;
    levelEvents_t events;
    bool pending_consumed_item_cleanup;
    gameMessages_t messages;
    edict_t *ground_surfaces;
    /* Shared shop slot bounds resolved during map stock initialization. */
    struct {
        uint32_t item_slots, unit_slots;
    } stock;
    /* Fixed shared waypoint edict ring; destination state attaches to routeCache_t records. */
    struct {
        uint32_t base, cursor, count;
    } waypoints;
    quest_t quests[MAX_QUESTS];
    uint16_t alliances[MAX_PLAYERS][MAX_PLAYERS];
    fowGrid_t fow;
    blightGrid_t blight;
    cineFilter_t cinefilter;
    uint32_t framenum;
    uint32_t time;
    bool script_paused;
    bool quest_paused;
    bool modal_paused;
    jassDialog_t dialogs[MAX_JASS_DIALOGS];
    jassDialogButton_t dialog_buttons[MAX_JASS_DIALOG_BUTTONS];
    uint32_t dialog_count, dialog_button_count; /* high-water slot counts; free slots below are reused */
    timeOfDay_t timeofday;
    wc3EnvironmentFog_t environment_fog;
    color32_t water_base_color;
    box2_t camera_bounds; /* map-global camera target rectangle; W3I default, SetCameraBounds may replace it */
    bool started;
    bool scriptsConfigured;
    bool scriptsStarted;
    bool cinematic_debug_result_window; /* per-map debug latch for result-window tracing */
    bool campaign_select_on_end; /* ForceCampaignSelectScreen defers campaign selection until EndGame */
    int32_t campaign_menu_race; /* legacy SetCampaignMenuRace, 1..4; 0 is campaign selector */
    clientCameraPreference_t camera_preferences[MAX_PLAYERS]; /* runtime signon state, outside serialized clients */
    timedTextBatch_t timed_text_batches[MAX_PLAYERS];
};

#define FOR_EACH_EVENT(property) \
for (uint32_t event_index = 0; event_index < MAX_EVENTS; ++event_index) \
    for (event_t *property = &level.events.handlers[event_index]; property; property = NULL) \
        if (property->inuse)

#define FOR_EACH_QUEST(property) \
for (uint32_t quest_index = 0; quest_index < MAX_QUESTS; ++quest_index) \
    for (quest_t *property = &level.quests[quest_index]; property; property = NULL) \
        if (property->inuse)

#define FOR_EACH_QUESTITEM(quest, property) \
for (uint32_t questitem_index = 0; questitem_index < MAX_QUESTITEMS; ++questitem_index) \
    for (__typeof__((quest)->items[0]) *property = &(quest)->items[questitem_index]; property; property = NULL) \
        if (property->inuse)

/* Object-data metadata binding table row fields to runtime unit properties. */
typedef struct {
    cstring_t id;
    size_t row_offset;
    size_t field_offset;
    bzFieldType_t type;
} unitMeta_t;

#define UITRIGGER_T_DEFINED
/* Game UI trigger binding connecting authored controls to their script callbacks. */
typedef struct {
    cstring_t name;
    void (*callback)(edict_t *, frameDef_t const *);
} uiTrigger_t;

// g_main.c
player_t *G_SingleViewer(void);
player_t *G_GetPlayerByNumber(uint32_t);
void G_InitJassHost(void);
edict_t *G_GetPlayerEntityByNumber(uint32_t);
gameClient_t *G_GetPlayerClientByNumber(uint32_t);
void G_SetClientConnected(edict_t *player, bool connected);
void G_ResetStartingResourceCheat(void);
void G_DisableStartingResourceCheatForLoadedGame(void);
void G_ApplyStartingResourceCheat(void);
bool G_PlayerInstantBuild(uint32_t player);
bool G_PlayerInstantKill(uint32_t player);
bool G_RemovePlayerWithResult(uint32_t player_num, uint32_t game_result);
bool G_GameResultDebugEnabled(void);
void G_GameResultDebug(cstring_t format, ...);
bool G_IsSinglePlayer(void);
void G_RequestEndGame(bool do_score_screen);
void G_FlushScoreTransition(void);
void G_FlushPausedScoreTransition(void);
bool G_ScoreTransitionTerminal(void);
void G_ScoreTransitionContinue(edict_t *player);
void G_ScoreTransitionSelectTab(edict_t *player, uint32_t tab);
void G_ScoreTransitionScroll(edict_t *player, float position);
void G_ScoreTransitionSort(edict_t *player, uint32_t column);
void G_ScoreTransitionToggleTeams(edict_t *player);
void G_ScoreTransitionToggleAllyColors(edict_t *player);
#ifdef BZ_TESTS
bool G_ScoreTransitionPending(void);
void G_TestResetScoreTransition(void);
#endif
void G_RequestQuitGame(void);
void G_RequestChangeLevel(cstring_t map, bool do_score_screen);
/* JASS saves are captured after the active VM callback returns, never inline
 * from SaveGame(). A following ChangeLevel is conditional on save success. */
bool G_RequestScriptSaveGame(cstring_t name);
bool G_RequestScriptLoadGame(cstring_t name);
bool G_ScriptSavePending(void);
void G_FlushScriptSave(void);
void G_ResetScriptSave(void);
void G_RequestRestartGame(bool do_score_screen);
/* A one-shot map replacement carries difficulty only for a scripted level
 * transition or restart. Fresh menu launches use their profile preference. */
bool G_HasPendingDifficultyTransition(void);
bool G_TakeDifficultyTransition(cstring_t map, uint32_t *current, uint32_t *original_default);
void G_RequestLoadGameMenu(void);
void G_RequestLoadGameNamed(cstring_t name);
void G_RequestCampaignSelect(void);
void G_CampaignProgressResetRuntime(void);
bool G_CampaignProgressRecordVictory(uint32_t player_num);
bool G_CampaignProgressSetTutorialCleared(bool cleared);
bool G_CampaignProgressSetCampaignAvailable(int32_t campaign, bool available);
bool G_CampaignProgressSetMissionAvailable(int32_t campaign, int32_t mission, bool available);
void G_SetScriptPaused(bool paused);
void G_SetClientModal(edict_t *player, uint32_t modal, bool open);
void G_SetQuestDialogOpen(edict_t *player, bool open);
TARGTYPE G_GetTargetType(cstring_t);
uint32_t G_TargetFlagForType(TARGTYPE);
cstring_t G_LevelString(cstring_t);
cstring_t G_MapString(mapInfo_t const *info, cstring_t name);
cstring_t G_UnitName(uint32_t);
bool G_SkipCutscene(void);
BLEND_MODE G_BlendModeFromJass(uint32_t mode);
bool G_ImageHeaderHasAlpha(uint8_t const *data, uint32_t size);
vec2_t G_ClampCameraPosition(gameClient_t *client, vec2_t const *position);
vec3_t G_MakeServerOrigin(float x, float y, float z_offset);
void G_SetCameraBounds(float const bounds[8]);
float G_ClientCameraDefaultDistance(gameClient_t const *client);
void G_ClearCameraTarget(gameClient_t *client, cstring_t func);
void G_ClearCameraPan(gameClient_t *client);
vec2_t G_AttackAlertFocus(gameClient_t const *client);
void G_UpdateTouchCamera(gameClient_t *client, edict_t *hero);
bool G_ResumeTouchCamera(gameClient_t *client, edict_t *target);
bool G_TouchFocusFixed(gameClient_t const *client);
bool G_HasTouchCameraHero(gameClient_t *client, edict_t const *hero);
void G_BindTouchCameraFocus(gameClient_t *client, edict_t const *hero);
vec2_t G_CameraPanPositionAtTime(gameClient_t *client, uint32_t now, bool *complete);
void G_SetPlayerText(gameClient_t *, PLAYERTEXT, cstring_t);
void G_SetAllStockSlots(bool, int32_t);
void G_SetStockSlots(edict_t *, bool, int32_t);
void G_InitStockSlots(edict_t *);
bool G_AddItemStock(edict_t *, uint32_t, int32_t, int32_t);
void G_RemoveItemStock(edict_t *, uint32_t);
void G_AddItemStockAll(uint32_t, int32_t, int32_t);
void G_RemoveItemStockAll(uint32_t);
bool G_AddUnitStock(edict_t *, uint32_t, int32_t, int32_t);
void G_RemoveUnitStock(edict_t *, uint32_t);
void G_AddUnitStockAll(uint32_t, int32_t, int32_t);
void G_RemoveUnitStockAll(uint32_t);
gameEvent_t *G_PublishEvent(edict_t *, EVENTTYPE);
static inline bool G_IsDeathEvent(EVENTTYPE type) { return type == EVENT_UNIT_DEATH || type == EVENT_PLAYER_UNIT_DEATH; }
bool G_HasPendingDeathEvent(edict_t const *);
void G_PublishEventResponse(edict_t *, EVENTTYPE, event_t *);
gameEvent_t *G_PublishEventWithSource(edict_t *, EVENTTYPE, edict_t *);
gameEvent_t *G_PublishEventWithValue(edict_t *, EVENTTYPE, edict_t *, int32_t);
gameEvent_t *G_PublishEventWithPoint(gameEventPointParams_t const *params);
void G_PublishSummonEvents(edict_t *summoner, edict_t *summoned);
void G_PublishChangeOwnerEvents(edict_t *unit, uint32_t old_player);
bool G_SubscribeMessage(gameMsgFn, void *);
void G_UnsubscribeMessage(gameMsgFn, void *);
void G_PublishMessage(edict_t *, GAMEMSGTYPE, edict_t *);

// g_bot.c
bool G_BotStart(player_t *, cstring_t, botMode_t);
void G_BotStop(uint32_t);
void G_BotRequestStop(uint32_t);
void G_BotShutdown(void);
void G_BotPause(uint32_t, bool);
void G_BotRunFrame(void);
void G_BotTrace(uint32_t player, jass_t *vm, cstring_t event, cstring_t format, ...);
void G_BotTraceAssaultUnit(edict_t *, cstring_t event, cstring_t format, ...);
void G_BotTraceCoroutine(jass_t *vm, handle_t coroutine, cstring_t function,
                         cstring_t phase, uint32_t now, uint32_t wake_time,
                         bool yielded, bool done);
void G_BotTraceWaits(uint32_t player);
#ifdef WC3_TRACE_AI
#define G_BOT_TRACE(...) G_BotTrace(__VA_ARGS__)
#define G_BOT_TRACE_COROUTINE(...) G_BotTraceCoroutine(__VA_ARGS__)
#define G_BOT_TRACE_WAITS(...) G_BotTraceWaits(__VA_ARGS__)
#else
#define G_BOT_TRACE(...) ((void)0)
#define G_BOT_TRACE_COROUTINE(...) ((void)0)
#define G_BOT_TRACE_WAITS(...) ((void)0)
#endif
bool G_BotUnitAlive(edict_t *);
bool G_BotTownThreatened(player_t *);
bool G_BotIsTowered(player_t *, edict_t *);
edict_t *G_BotGetMegaTarget(player_t *);
edict_t *G_BotGetEnemyExpansion(player_t *);
void G_BotStartGetEnemyBase(player_t *);
bool G_BotWaitGetEnemyBase(player_t *);
edict_t *G_BotGetEnemyBase(player_t *);
edict_t *G_BotGetCreepCamp(player_t *, int32_t, int32_t, bool);
void G_BotPurchaseZeppelin(player_t *);
void G_BotSetAllianceTarget(player_t *, edict_t *);
edict_t *G_BotGetAllianceTarget(player_t *);
edict_t *G_BotTown(player_t *, int32_t);
int32_t G_BotTownUnitCount(player_t *, uint32_t, int32_t, bool);
edict_t *G_BotTownMine(player_t *, int32_t);
int32_t G_BotTownWithMine(player_t *);
int32_t G_BotNextExpansion(player_t *);
edict_t *G_BotExpansionMine(player_t *);
edict_t *G_BotExpansionFoe(player_t *);
edict_t *G_BotExpansionPeon(player_t *);
bool G_BotSetExpansion(player_t *, edict_t *, uint32_t);
vec2_t G_BotExpansionPosition(player_t *);
uint32_t G_BotMinesOwned(player_t *);
uint32_t G_BotGoldOwned(player_t *);
bool G_BotProduce(player_t *, int32_t, uint32_t, int32_t);
bool G_BotUpgrade(player_t *, uint32_t);
void G_BotStopGathering(player_t *);
void G_BotClearHarvest(player_t *);
void G_BotHarvest(player_t *, int32_t, int32_t, bool);
void G_BotCreateCaptains(player_t *);
void G_BotInitAssault(player_t *);
uint32_t G_BotIgnoredUnits(player_t *, uint32_t);
bool G_BotCaptainInCombat(player_t *, bool);
void G_BotAttackMoveKill(player_t *, edict_t *);
bool G_BotAddAssault(player_t *, int32_t, uint32_t);
uint32_t G_BotCaptainGroupSize(player_t *);
bool G_BotCaptainIsFull(player_t *);
bool G_BotCaptainRetreating(player_t *);
void G_BotUpdateGroupFlee(player_t *);
void G_BotRefreshPeonsRepair(player_t *);
void G_BotUpdateIndividualFlee(player_t *);
void G_BotUpdateHeroItems(player_t *);
void G_BotUpdateDefendPlayer(player_t *);
void G_BotRemoveInjuries(player_t *);
void G_BotRemoveSiege(player_t *);
int32_t G_BotCaptainReadiness(player_t *, bool);
bool G_BotAddDefenders(player_t *, int32_t, uint32_t);
void G_BotAddGuardPost(player_t *, uint32_t, float, float);
void G_BotRemoveGuardPosition(edict_t *);
void G_BotRecycleGuardPosition(edict_t *);
void G_BotRemoveAllGuardPositions(player_t *);
void G_BotFillGuardPosts(player_t *);
void G_BotReturnGuardPosts(player_t *);
void G_BotHeroLevelUp(edict_t *);
void G_BotUnitReady(edict_t *);
bool G_BotPushCommand(player_t *, int32_t, int32_t);
uint32_t G_BotCommandsWaiting(player_t *);
int32_t G_BotLastCommand(player_t *);
int32_t G_BotLastData(player_t *);
void G_BotPopCommand(player_t *);
void G_BotSetCaptainHome(player_t *, int32_t, float, float);
void G_BotTeleportCaptain(player_t *, float, float);
void G_BotCaptainAttack(player_t *, float, float);
void G_BotCaptainGoHome(player_t *);
void G_BotCaptainVsPlayer(player_t *, player_t *);
void G_BotCaptainVsUnits(player_t *, player_t *);
void G_BotClearCaptainTargets(player_t *);
void G_BotResetCaptainLocs(player_t *);
bool G_BotCaptainAtGoal(player_t *);
bool G_BotCaptainIsHome(player_t *);
void G_BotSetStagePoint(player_t *, float, float);
void G_BotShiftTownSpot(player_t *, float, float);
bool G_BotSuicideUnits(player_t *, int32_t, uint32_t, int32_t);
bool G_BotSuicidePlayer(player_t *, uint32_t, bool);
bool G_BotMergeUnits(player_t *, int32_t, uint32_t, uint32_t, uint32_t);
bool G_BotConvertUnits(player_t *, int32_t, uint32_t);

// g_blight.c
void G_BlightInit(void);
void G_BlightShutdown(void);
bool G_IsPointBlighted(vec2_t const *point);
void G_SetBlightPoint(vec2_t const *point, bool add);
void G_SetBlightRadius(vec2_t const *point, float radius, bool add);
void G_DispelBlightRadius(vec2_t const *point, float radius);
void G_SetBlightRect(box2_t const *rect, bool add);
void G_BlightInitializeDestructable(edict_t *ent);
void G_BlightUpdateDestructables(box2_t const *region);
void G_BlightMarkDestructable(edict_t *ent);
uint32_t G_GetBlightStateSize(void);
bool G_GetBlightState(uint8_t *out, uint32_t size);
bool G_SetBlightState(uint8_t const *data, uint32_t size);

// g_fow.c
void G_FowInit(void);
void G_FowShutdown(void);
void G_FowConnectPlayer(uint32_t player);
bool G_FowPointIsVisible(uint32_t player, vec2_t const *point);
void G_FowUpdate(void);
void G_FowMarkBlockersDirty(void);
void G_FowSendDeltas(void);
void G_FowSendFull(edict_t *ent);
bool G_FowPlayerCanSeeEntity(uint32_t player, edict_t const *ent);
bool G_FowFaerieFireRevealsUnit(uint32_t player, edict_t const *ent);
bool G_FowPlayerCanHoverEntity(uint32_t player, edict_t const *ent);
bool G_FowPlayersShareVision(uint32_t viewer, uint32_t owner);
bool G_UnitSharesVisionWith(edict_t const *unit, uint32_t viewer);
void G_SetUnitSharedVision(edict_t *unit, uint32_t viewer, bool share);
void G_AddUnitForcedVisibility(edict_t *unit, uint32_t viewer);
void G_RemoveUnitForcedVisibility(edict_t *unit, uint32_t viewer);
bool G_UnitIsForcedVisibleToPlayer(edict_t const *unit, uint32_t viewer);
bool S_UnitIsDetectedByPlayer(edict_t const *unit, uint32_t player);
bool S_UnitIsInvisibleToPlayer(edict_t const *unit, uint32_t player);
bool S_UnitIsHiddenFromPlayer(edict_t const *unit, uint32_t player);
bool S_ShadowMeldActive(edict_t const *unit);
float S_ShadowMeldPresentationAlpha(edict_t const *unit);
void S_ShadowMeldBreak(edict_t *unit);
bool S_UnitUsesInvisibilityRenderFlag(edict_t const *unit);
bool S_PermanentInvisibilityActive(edict_t const *unit);
void S_PermanentInvisibilityInitialize(edict_t *unit);
void S_PermanentInvisibilityReveal(edict_t *unit);
void G_FowSetStateRect(fogWrite_t const *fog, box2_t const *box);
void G_FowSetStateRadius(fogWrite_t const *fog, vec2_t const *center, float radius);
void G_FowRevealEntireMapTimed(uint32_t player, float duration);
void G_FogModifierStart(fogModifier_t *mod);
void G_FogModifierStop(fogModifier_t *mod);
uint32_t G_FowWorldToCellX(float x);
uint32_t G_FowWorldToCellY(float y);
float G_GetTimeOfDayScale(void);
void G_SetTimeOfDayScale(float scale);
float G_GetTimeOfDay(void);
void G_SetTimeOfDay(float value);
void G_SuspendTimeOfDay(bool suspended);
void G_SetFalseTimeOfDay(int32_t hour, int32_t minute, float duration);
bool G_IsFalseTimeOfDay(void);
void G_UpdateTimeOfDay(void);
bool G_IsNight(void);
#ifdef WC3_DEBUG_CAMERA_TRACE
void G_CameraTraceSnapshotForClient(gameClient_t *, cstring_t);
void G_CameraTraceSnapshot(cstring_t);
#endif

// g_environment_fog.c
bool G_EnvironmentFogDefault(wc3EnvironmentFogState_t *fog); /* exposed: tests parse singleton DefaultZFog under both editions */
void G_EnvironmentFogInitMap(void);
void G_EnvironmentFogSet(wc3EnvironmentFogParams_t const *params);
void G_EnvironmentFogReset(void);
void G_EnvironmentFogPublish(void);

// g_water_color.c
void G_WaterBaseColorInitMap(void);
void G_WaterBaseColorSet(int32_t red, int32_t green, int32_t blue, int32_t alpha);
void G_WaterBaseColorPublish(void);

// skills/s_creep_sleep.c — JASS natural-sleep interface
bool G_UnitCanSleep(edict_t const *);
bool G_UnitIsSleeping(edict_t const *);
void G_UnitSetCanSleep(edict_t *, bool);
void G_UnitWakeUp(edict_t *);

// g_spawn.c
bool WriteGame(cstring_t filename);
bool ReadGame(cstring_t filename);
edict_t *G_Spawn(void);
uint64_t G_EdictLifetime(uint32_t slot);
void SP_CallSpawn(edict_t *);
void G_BindEntityData(edict_t *);
void G_BindEntityRuntime(edict_t *);
void G_FillMapPlacedUnitMana(edict_t *);
void G_SpawnEntities(cstring_t map_path, mapLoadYield_t yield);
void G_RunMapConfig(void);
#ifdef BZ_TESTS
bool G_TestMapObjectCreatedByMapScript(uint32_t id);
#endif
bool SP_FindEmptySpaceAround(edict_t *, uint32_t, vec2_t *, float *);
bool G_FindUnitUnstuckPosition(edict_t *unit, vec2_t const *requested, vec2_t *out);
bool SP_FindUnitExitPosition(edict_t *producer, edict_t *unit, vec2_t *out, float *angle);
edict_t *SP_SpawnAtLocation(uint32_t, uint32_t, vec2_t const *);
edict_t *SP_SpawnAtLocationNoBirth(uint32_t, uint32_t, vec2_t const *);
edict_t *G_CreateBuildPreview(edict_t *builder, uint32_t building_id, vec2_t const *location);
void G_ClearBuildPreview(edict_t *builder);
edict_t *G_CreateDestructable(uint32_t class_id, float x, float y, float z, float facing, float scale, uint32_t variation);
edict_t *G_CreateDeadDestructable(uint32_t class_id, float x, float y, float z, float facing, float scale, uint32_t variation);
bool G_IsDestructable(edict_t const *ent);
void G_RestoreDestructableData(edict_t *ent);
void SP_monster_tree(edict_t *);
void tree_stand(edict_t *);
void tree_birth(edict_t *);
void tree_pain(edict_t *);

// g_save.c
bool WriteGame(cstring_t filename);
bool ReadGame(cstring_t filename);
bool G_SaveJassHandle(cstring_t type, handle_t value, uint32_t *id);
handle_t G_LoadJassHandle(cstring_t type, uint32_t id);
ggroup_t *G_AllocJassGroup(void);
bool G_EnsureJassGroupSlots(uint32_t count);
bool G_EnsureJassGroupMembers(ggroup_t *group, uint32_t count);
bool G_JassGroupValid(ggroup_t const *group);
bool G_JassGroupIndex(ggroup_t const *group, uint32_t *index);
ggroup_t *G_JassGroupByIndex(uint32_t index);
bool G_QuestValid(quest_t const *quest);
bool G_QuestItemValid(questItem_t const *item);
void G_FreeJassGroup(ggroup_t *group);
void G_ClearJassGroupRegistry(void);
void G_ClearRegionRegistry(void);
region_t *G_RegionFromHandle(handle_t);
handle_t G_RegionHandle(uint32_t);
bool G_RegionHandleParts(handle_t, uint32_t *, uint32_t *);
event_t *G_EventFromHandle(handle_t);
handle_t G_EventHandle(event_t *);
bool G_EventHandleParts(handle_t, uint32_t *, uint32_t *);
bool G_JassGroupDebugEnabled(void);
void G_ResetJassGroupDebug(void);
void G_SetJassGroupDebugCreator(ggroup_t *group, cstring_t creator);
void G_SetJassGroupDebugContext(ggroup_t *group, cstring_t creator, cstring_t chain, int32_t trigger_ordinal);
cstring_t G_GetJassGroupDebugCreator(ggroup_t const *group);
cstring_t G_GetJassGroupDebugChain(ggroup_t const *group);
int32_t G_GetJassGroupDebugTrigger(ggroup_t const *group);
void G_DumpJassGroupDebug(cstring_t failing_creator, cstring_t failing_chain, int32_t failing_trigger);
gweather_t *G_WeatherAdd(box2_t const *bounds, uint32_t effect_id, bool enabled);
void G_WeatherEnable(gweather_t *effect, bool enabled);
void G_WeatherRemove(gweather_t *effect);
void G_WeatherInitMap(void);
uint32_t G_WriteClientDatagram(edict_t *ent, uint8_t *data, uint32_t size);
void G_BlightMarkClientFull(edict_t *ent);
bool G_BlightDatagramPending(edict_t *ent);
uint32_t G_BlightWriteDatagram(edict_t *ent, uint8_t *data, uint32_t size);
trigger_t *G_AllocJassTrigger(void);
bool G_JassTimerId(handle_t handle, uint32_t *id);
gtimer_t *G_AllocJassTimer(void);
timerdialog_t *G_AllocTimerDialog(gtimer_t *timer);
void G_FreeTimerDialog(timerdialog_t *dialog);
void G_SetTimerDialogVisible(timerdialog_t *dialog, player_t *player, bool visible);
bool G_IsTimerDialogVisible(timerdialog_t const *dialog, player_t const *player);
void G_MarkTimerDialogDirty(timerdialog_t const *dialog);
void G_UpdateTimerDialogs(void);
void G_FormatTimerDialogValue(gtimer_t const *timer, string_t out, size_t out_size);
leaderboard_t *G_AllocLeaderboard(void);
void G_FreeLeaderboard(leaderboard_t *board);
void G_MarkLeaderboardDirty(leaderboard_t const *board);
void G_SetLeaderboardDisplayed(leaderboard_t *board, player_t *player, bool displayed);
bool G_IsLeaderboardDisplayed(leaderboard_t const *board, player_t const *player);
void G_UpdateLeaderboards(void);
leaderboard_t *G_PlayerLeaderboard(uint32_t player);
void G_SetPlayerLeaderboard(uint32_t player, leaderboard_t *board);
multiboard_t *G_AllocMultiboard(void);
void G_FreeMultiboard(multiboard_t *board);
void G_SetMultiboardDisplayed(multiboard_t *board, player_t *player, bool displayed);
bool G_IsMultiboardDisplayed(multiboard_t const *board, player_t const *player);
void G_SuppressMultiboardDisplay(player_t *player, bool suppress);
bool G_IsMultiboardSuppressed(player_t const *player);
multiboard_t *G_VisibleMultiboard(uint32_t client_index);
void G_MarkMultiboardPlayerDirty(uint32_t owner);
void G_UpdateMultiboards(void);
void UI_WriteMultiboard(edict_t *ent);
void UI_WriteMessageInputLayout(edict_t *ent);
void G_SetMultiboardMinimized(multiboard_t *board, player_t *player, bool minimized);
bool G_IsMultiboardMinimized(multiboard_t const *board, player_t const *player);
void G_MarkMultiboardDirty(multiboard_t const *board);
void G_MultiboardSetRowCount(multiboard_t *board, int32_t count);
void G_MultiboardSetColumnCount(multiboard_t *board, int32_t count);
struct gmultiboardcell_s *G_MultiboardCell(multiboard_t *board, int32_t row, int32_t col);
multiboardItem_t *G_MultiboardGetItem(multiboard_t *board, int32_t row, int32_t col);
void G_MultiboardReleaseItem(multiboardItem_t *item);
multiboard_t *G_MultiboardItemBoard(multiboardItem_t const *item);
texttag_t *G_AllocTextTag(void);
void G_FreeTextTag(texttag_t *tag);
void G_AgeTextTags(void);
void G_TextTagPresentation(texttag_t *tag, bool remove);
void G_SetTextTagVisible(texttag_t *tag, player_t *player, bool visible);
bool G_IsTextTagVisible(texttag_t const *tag, player_t const *player);
hashtable_t *G_AllocHashtable(void);
void G_ClearHashtableEntries(hashtable_t *table);
void G_FreeHashtable(hashtable_t *table);
void G_ClearHashtableRegistry(void);
bool G_HashtableIndex(hashtable_t const *table, uint32_t *index);
bool G_HashtableReserve(hashtable_t *table, uint32_t need);
void G_ClearSaveRegistries(void);
bool G_GetSaveMap(cstring_t filename, string_t map, uint32_t map_size);
void G_HeroSaveLoadAuditFrame(void);
void G_FormatHeroSaveSnap(edict_t const *hero, string_t out, uint32_t out_size);
void G_RunTimers(void);
void G_StartProjectilePresentation(edict_t *ent);
void G_AdvanceProjectilePresentation(edict_t *ent);
void carrion_wave_think(edict_t *wave);
void impale_wave_think(edict_t *wave);
void locust_swarm_think(edict_t *controller);
void locust_member_think(edict_t *member);
void S_LocustSwarmAttackLanded(edict_t *attacker, edict_t *target, float actual_damage);
void S_LocustSwarmCancelForCaster(edict_t *caster);
float S_ImpaleLiftOffset(edict_t const *unit);
void S_ImpaleLiftUpdate(edict_t *unit);
bool S_ImpaleIsAirborne(edict_t const *unit);
bool S_ImpaleAirborneVulnerable(edict_t const *unit);
bool G_StartProjectileDeathPresentation(edict_t *ent);
void G_TimerStart(gtimer_t *timer, uint32_t timeout, bool periodic, struct jass_function const *handler);
void G_TimerPause(gtimer_t *timer);
void G_TimerResume(gtimer_t *timer);
void G_TimerDestroy(gtimer_t *timer);
bool G_TimerCoroutineValid(handle_t timer, uint32_t generation);
uint32_t G_TimerRemaining(gtimer_t const *timer);

edict_t *Waypoint_add(vec2_t const *);
void G_InitWaypoints(void);
void M_CheckGround (edict_t *);
void G_RegisterGroundSurface(edict_t *);
void G_UnregisterGroundSurface(edict_t *);
void G_ClearGroundSurfaces(void);
void monster_start(edict_t *);
void monster_think(edict_t *);

// g_model.c
void         G_NormalizeModelFilename(cstring_t authored, string_t out, size_t out_size);
int          G_RegisterModel(cstring_t filename);
uint16_t     G_NameConfigstring(cstring_t name);
animation_t const *G_GetAnimation(uint32_t modelindex, cstring_t animname);
animation_t const *G_SelectAnimationForProperties(animation_t const *animations, uint32_t count, cstring_t animname, cstring_t properties);
animation_t const *G_SelectAnimationVariantForProperties(animation_t const *animations, uint32_t count, cstring_t animname, cstring_t properties, bool randomize);
animation_t const *G_GetAnimationForProperties(uint32_t modelindex, cstring_t animname, cstring_t properties);
animation_t const *G_GetAnimationVariant(uint32_t modelindex, cstring_t animname, bool randomize);
bool         G_AnimationHasPrimary(animation_t const *animation, cstring_t primary);
animation_t const *G_GetUnitAnimation(edict_t *unit, cstring_t animname);
cstring_t G_InternAnimationName(cstring_t text);
void G_FreeAnimationNames(void);
void         G_SetUnitAnimation(edict_t *unit, cstring_t animname);
void         G_RunDestructableAnimation(edict_t *ent);
void         G_ResetUnitAnimationProperties(edict_t *unit);
void         G_AddUnitAnimationProperties(edict_t *unit, cstring_t properties, bool add);
void         G_FreeModels(void);

// g_ai.c
void ai_birth(edict_t *);
void ai_stand(edict_t *);
void ai_pain(edict_t *);
void ai_idle(edict_t *);
void unit_runwait(edict_t *, void (*callback)(edict_t * ));
void unit_stand(edict_t *);
void unit_stand_no_queue(edict_t *);
void unit_entercombat(edict_t *, edict_t *);
void unit_leavecombat(edict_t *);
bool unit_affectingcombat(edict_t *);
/* Consume one due pulse. Advances its deadline before the caller applies damage,
 * avoiding a duplicate pulse when damage recursively updates statuses.
 * A zero deadline is unscheduled; expiry is exclusive. */
bool unit_status_take_due_tick(heroabilitystatus_t *, uint32_t interval_ms, uint32_t now_ms);
void unit_updatestatuses(edict_t *);
void unit_status_invalidate_update_mask(edict_t *);
uint32_t unit_status_occupied_mask(unitState_t const *);
void unit_expirestatus(edict_t *, heroabilitystatus_t *);
void unit_removestatus(edict_t *, heroabilitystatus_t *, status_remove_reason_t);
/* For grouped removal/replacement; caller must reconcile flags once afterward. */
void unit_removestatus_deferred(edict_t *, heroabilitystatus_t *, status_remove_reason_t);
void unit_status_enabletargetart(edict_t *, heroabilitystatus_t *, cstring_t attach_point);
bool unit_status_can_dispel(heroabilitystatus_t const *);
void unit_removebuffs(edict_t *, bool remove_positive, bool remove_negative,
                      bool magic, bool physical, bool timed_life, bool aura, bool auto_dispel);
/* Magical dispels reject explicitly physical-only statuses; legacy unclassified buffs retain compatibility. */
bool unit_status_can_magic_dispel(heroabilitystatus_t const *);
bool unit_status_can_steal(heroabilitystatus_t const *);
heroabilitystatus_t *unit_findstatus(edict_t *, uint32_t);
heroabilitystatus_t *unit_findstatussource(edict_t *, uint32_t, edict_t const *);
void unit_statusdeath(edict_t *);
void incinerate_explode_think(edict_t *);
void monsoon_think(edict_t *);
void unit_refreshstatusflags(edict_t *);
bool unit_hasstatusstate(edict_t const *, wc3_status_state_t);
/* Modifier descriptors belong to live status slots. These APIs do not yet
 * feed combat/movement arithmetic; ability migrations do that in phase 7. */
bool unit_status_setmodifier(heroabilitystatus_t *, uint32_t index, wc3_status_modifier_t const *);
float unit_status_modifier_total(edict_t const *, wc3_status_modifier_type_t);


// skills/s_move.c — locomotion shared by Move, Follow, Attack, Build and Harvest
void unit_moveindirection(edict_t *);
void unit_moveindirection_ignore_units(edict_t *);
bool unit_snap_to_point_ignore_units(edict_t *, vec2_t const *);
void unit_changeangle(edict_t *);
void unit_changeangle_worker(edict_t *);
void unit_changeangle_interaction_ignore_units(edict_t *);
bool unit_changeangle_towards_point_ignore_units(edict_t *, vec2_t const *);
void unit_changeangle_towards_point(edict_t *, vec2_t const *);
void unit_changeangle_towards_point_worker(edict_t *, vec2_t const *);
void unit_changeangle_for_radius(edict_t *, float);
void unit_changeangle_for_radius_worker(edict_t *, float);
bool M_MoveIsValid(edict_t *self, vec2_t const *pos);
bool M_CheckAttack(edict_t *);
bool unit_is_walking(edict_t const *);
void unit_facegoal(edict_t *self);
void unit_setanimation(edict_t *, cstring_t);
void unit_setmove(edict_t *, umove_t *);
void M_MoveFrame(edict_t *);
float M_DistanceToGoal(edict_t *);
float unit_effective_speed(edict_t *);
float unit_movedistance(edict_t *);
uint32_t M_RefreshHeatmap(edict_t *, float);
uint32_t M_RefreshHeatmapForMover(edict_t const *, edict_t *, float);
uint8_t M_UnitStaticPathingFlags(edict_t const *);
uint8_t M_UnitDynamicPathingFlags(edict_t const *, uint8_t mover_flags);
bool M_UnitsShareCollisionDomain(edict_t const *, edict_t const *);
bool M_UnitMoveDisabled(edict_t const *);
bool M_IsDead(edict_t const *);
void SP_SpawnUnit(edict_t *);
uint32_t unit_spawn_aiflags(uint32_t);
bool SP_TrainUnit(edict_t *, uint32_t);
uint32_t G_ProductionQueueCount(edict_t *);
bool G_GetProductionQueueOrder(edict_t *, uint32_t index, uint32_t *ability_id, float *progress);
bool player_pay(player_t *, uint32_t);

// g_food.c
bool G_FoodLimitsEnabled(void);
int32_t G_GetEffectiveFoodCap(gameClient_t *client);
uint32_t G_GetPlayerUpkeepTier(gameClient_t *client);
int32_t G_GetUpkeepGoldRateForTier(uint32_t tier);
int32_t G_GetUpkeepLumberRateForTier(uint32_t tier);
bool G_PlayerHasFoodFor(gameClient_t *client, int32_t food_cost);
cstring_t G_FoodCommandErrorKey(gameClient_t *client, int32_t food_cost);
bool G_ReserveTrainingFood(edict_t *unit);
void G_SetUnitFoodUsed(edict_t *unit, int32_t amount);
void G_SetUnitFoodMade(edict_t *unit, int32_t amount);
void G_ActivateUnitFood(edict_t *unit);
void G_ClearUnitFood(edict_t *unit);
void G_ClearTrainingQueueFood(edict_t *producer);
bool G_CancelTrainingQueueItem(edict_t *producer, uint32_t index, bool refund);
void G_CancelTrainingQueue(edict_t *producer, bool refund);
bool G_QueueSacrifice(edict_t *producer, edict_t *worker, uint32_t result_id);
void G_SetUnitPlayer(edict_t *unit, uint32_t player);
uint32_t G_GetUnitTeamColor(edict_t const *unit);
void G_SetEntityTeamColor(entityState_t *state, uint32_t color);
void G_SetUnitTeamColor(edict_t *unit, uint32_t color);
void G_InheritUnitTeamColor(edict_t *entity, edict_t const *source);
void G_InitializeUnitTeamColor(edict_t *unit);
void G_InitializeUnitVertexColor(edict_t *unit);
void G_ApplyMapUnitTeamColor(edict_t *unit, doodad_t const *placement);
void G_InitMapPlacementUnitState(edict_t *ent, doodad_t const *placement);
void G_ChangePlayerTeamColor(player_t *player, uint32_t previous_color, uint32_t new_color);
bool G_GetUnitColorOverride(edict_t const *unit, uint32_t *color);
void G_SetUnitColorOverride(edict_t *unit, uint32_t color);
void G_ClearUnitColorOverride(edict_t *unit);
void G_RecomputePlayerUpkeep(gameClient_t *client);
void G_PlayerScoreObserveFood(gameClient_t *client);
void G_PlayerScoreSetGathered(gameClient_t *client, uint32_t state);
void G_PlayerScoreUnitTrained(edict_t *unit);
void G_PlayerScoreSnapshotHeroes(wc3ScorePlayerSnapshot_t *player);
void G_PlayerScoreExperienceGained(edict_t *hero, uint32_t amount);
uint32_t G_PlayerScoreScriptedXP(uint32_t player);
bool G_ScorePlayerEligible(gameClient_t const *client);
void G_PlayerScoreStructureBuilt(edict_t *building);
void G_PlayerScoreDeath(edict_t *victim, edict_t *attacker);
void G_PlayerScoreItemGained(edict_t *unit);
void G_PlayerScoreMercenaryHired(gameClient_t *client);
void G_PlayerScoreResourceIncome(player_t *player, uint32_t resource_state, int32_t gross_amount, int32_t credited_amount);
bool G_GetPlayerScoreValue(gameClient_t const *client, uint32_t score, int32_t *value);
int32_t G_ApplyResourceIncome(player_t *player, uint32_t resource_state, int32_t gross_amount);
int32_t G_CreditResourceIncome(player_t *player, edict_t *source, uint32_t resource_state, int32_t gross_amount);
bool G_UnitCanReviveHeroes(edict_t const *altar);
bool G_HeroCanBeRevivedAt(edict_t const *altar, edict_t const *hero);

// skills/s_rally.c
bool G_UnitHasRally(edict_t const *producer);
void G_ResetRallyTarget(edict_t *producer);
bool G_SetRallyPoint(edict_t *producer, vec2_t const *point);
bool G_SetRallyEntity(edict_t *producer, edict_t *target);
rallyTargetType_t G_ResolveRallyTarget(edict_t *producer, vec2_t *point, edict_t * *target);
bool G_ApplyRallyOrder(edict_t *producer, edict_t *produced);
void G_InvalidateRallyTarget(edict_t *target);
void G_UpdateRallyIndicator(gameClient_t *client);

uint32_t G_HeroReviveGoldCost(edict_t const *hero);
uint32_t G_HeroReviveLumberCost(edict_t const *hero);
float G_HeroReviveTime(edict_t const *hero);
bool G_QueueHeroRevive(edict_t *altar, edict_t *hero);
bool G_CancelHeroRevive(edict_t *altar, edict_t *hero);
void G_CancelHeroRevives(edict_t *altar);
uint8_t compress_stat(edictStat_t const *);
uint32_t G_LoadShadowTexture(cstring_t, bool);

// g_pathing.c
pathTex_t *LoadTGA(uint8_t const*, size_t);
pathTex_t *M_LoadPathTex(cstring_t filename);

// g_move.c
bool SV_CloseEnough(edict_t *, edict_t const *, float);

// g_phys.c
void G_RunEntity(edict_t *);
void G_SetHealth(edict_t *, float);
void G_SetScriptHealth(edict_t *, float);
void G_AddHealth(edict_t *, float);

void G_ApplyPermanentMaxHealthBonus(edict_t *, float);
void G_ApplyTemporaryMaxHealthBonus(edict_t *, float);
void G_ApplyTemporaryMaxManaBonus(edict_t *, float);
void G_ApplyPermanentArmorBonus(edict_t *, float);
void G_ApplyTemporaryArmorBonus(edict_t *, float);
void G_ApplyPermanentAttackDamageBonus(edict_t *, int64_t first, int64_t second);
void G_ApplyTemporaryAttackDamageBonus(edict_t *, float);
void S_EnableAbility(edict_t *, uint32_t);
void S_DisableAbility(edict_t *, uint32_t);
void S_RefreshAbilityLevel(edict_t *, ability_t const *);
bool S_UnitPolymorphed(edict_t const *unit);
BZ_ABILITY_PROC(CAbilityOnFireHuman);
void G_ApplyUnitAbilityTraits(edict_t *);
void G_SolveCollisions(void);
bool M_CheckCollision(vec2_t const *, float);
void G_PushEntity(edict_t *ent, float distance, vec2_t const *direction);
void G_PushEntity3(edict_t *ent, float distance, vec3_t const *direction);
bool G_ClosestStaticPathablePointInRectForRadiusFlags(vec2_t const *location, box2_t const *bounds,
                                                      float radius, uint8_t blocked_flags, vec2_t *out);

// g_abilities.c
void S_RunAbilityUpdates(edict_t *);
bool S_UnitAbilityEvent(edict_t *, abilityMsg_t);
bool S_UnitAbilityEventWithCall(edict_t *, abilityMsg_t, abilityCall_t const *);
bool S_UnitAbilityMoveArrive(edict_t *);
bool S_AncientIsRooted(edict_t const *);
bool S_AncientHasRootAbility(edict_t const *);
bool S_AncientCanShowRootedAttackCommand(edict_t const *);
bool S_AncientCanReceiveOrder(edict_t const *);
bool S_AncientAbilityAvailable(edict_t const *, ability_t const *);
uint32_t S_AncientAttackMask(edict_t const *);
uint32_t S_AncientRetaliationAttackMask(edict_t const *);
bool S_AncientIsMorphing(edict_t const *);
bool G_UnitIsStructure(edict_t const *);
TARGTYPE G_UnitTargetType(edict_t const *);
bool G_UnitHasBuildMenu(edict_t const *);
void S_ReleaseEntangledMineForTree(edict_t *);
void S_UnitAbilityMoveLeave(edict_t *, abilityProc_t);
bool S_UnitAbilityOrderAccepted(edict_t *, cstring_t);
abilityOrderResult_t S_UnitIssuedTargetOrder(edict_t *, cstring_t, edict_t *);
bool S_UnitQueuedOrderEvent(edict_t *, unitOrder_t const *, abilityMsg_t);
bool S_UnitTargetAbilityOrder(edict_t *, edict_t *, cstring_t);
bool S_UnitProjectileHit(edict_t *);
ability_t const *FindAbilityByOrder(cstring_t);
ability_t const *FindAbilityByClassname(cstring_t);
ability_t const *FindAbilityForCommand(cstring_t);
abilityitem_t S_AbilityItem(uint32_t code);
bool S_AbilityHasCommand(ability_t const *ability);
void S_AbilityCommand(edict_t *clent, ability_t const *ability);
ability_t const *GetAbilityByIndex(uint32_t);
uint32_t FindAbilityIndex(cstring_t);
void InitAbilities(void);
#ifdef WC3_DEBUG_AUTOCAST
int G_AutocastDebugLevel(void);
#endif
bool G_UnitAutocastIsOn(edict_t *ent, uint32_t code);
bool G_SetUnitAutocast(edict_t *ent, uint32_t code, bool enabled);
bool G_TryUnitAutocast(edict_t *ent);

// g_metadata.c
cstring_t FindConfigValue(cstring_t, cstring_t);
#ifdef BZ_TESTS
bool G_TestPushAbilityConfig(cstring_t);
void G_TestPopAbilityConfig(void);
#endif
cstring_t GetClassName(uint32_t);

// g_effects.c
cstring_t G_AbilityEffectArt(uint32_t ability_id, wc3EffectType_t type, uint32_t index);
cstring_t G_AbilityBuffArt(uint32_t buff_id);
uint32_t G_AbilityEffectCode(uint32_t ability_id, uint32_t level);
uint32_t G_SendTerrainDeformation(terrainDeform_t const *deformation);
void G_StopTerrainDeformation(uint32_t id, uint32_t fade_ms);
void G_StopAllTerrainDeformations(void);
edict_t *G_SpawnModelEffect(cstring_t model, vec2_t const *point, edict_t *target, cstring_t attach_point, bool temporary);
edict_t *G_SpawnAbilityEffectAtPoint(uint32_t ability_id, wc3EffectType_t type, uint32_t index, vec2_t const *point, bool temporary);
edict_t *G_SpawnAbilityEffectTarget(uint32_t ability_id, wc3EffectType_t type, uint32_t index, edict_t *target, cstring_t attach_point, bool temporary);
edict_t *G_SpawnStatusEffectTarget(uint32_t status_id, edict_t *target, cstring_t attach_point);
void G_DestroyStatusEffectTarget(uint32_t status_id, edict_t *target);
void G_DestroyEffect(edict_t *effect);
uint32_t G_AbilityLightningId(uint32_t ability_id, uint32_t index);
gLightning_t *G_LightningAdd(lightningAddParams_t const *params);
bool G_LightningValid(gLightning_t const *effect);
void G_LightningAttach(gLightning_t *effect, edict_t const *source, edict_t const *target);
void G_LightningUpdateAttached(gLightning_t *effect);
void G_LightningMove(gLightning_t *effect, vec3_t const *source, vec3_t const *target);
void G_LightningColor(gLightning_t *effect, color32_t color);
void G_LightningScriptColor(gLightning_t *effect, color32_t color, float const *precise);
void G_LightningRemove(gLightning_t *effect);
gLightning_t *G_SpawnAbilityLightning(abilityLightningParams_t const *params);
edict_t *G_SpawnOwnedAbilityEffectTarget(edict_t *owner, uint32_t ability_id, wc3EffectType_t type, uint32_t index, edict_t *target, cstring_t attach_point);
edict_t *G_SpawnOwnedAbilityEffectAtPoint(edict_t *owner, uint32_t ability_id, wc3EffectType_t type, uint32_t index, vec2_t const *point);
void G_DestroyOwnedEffects(edict_t *owner);
void G_EffectThink(edict_t *);
void G_EffectValidateTarget(edict_t *);

// hud/hud_resource_text.c
void G_ResourceGainEvent(edict_t *source, uint32_t recipient, uint32_t resource_state, int32_t amount);
void G_BountyGainEvent(edict_t *victim, uint32_t recipient, uint32_t resource_state, int32_t amount);

// hud/hud_unit.c
uint8_t G_GetCommandButtons(edict_t *ent, gameCommandButton_t *buttons, uint8_t max_buttons);
bool G_BuildCommandButton(edict_t *ent, cstring_t code, bool research, uint32_t level, gameCommandButton_t *button);
bool G_BuildAllEnabled(void);
bool G_WorkerCanBuild(edict_t *worker, uint32_t building_id);
bool G_ProducerCanTrain(edict_t *producer, uint32_t unit_id);
bool G_ProducerCanResearch(edict_t *producer, uint32_t upgrade_id);
bool G_ProducerCanUpgrade(edict_t *producer, uint32_t unit_id);
bool G_BuildingUpgradeActive(edict_t const *building);
bool G_BuildingIsUnsummoning(edict_t const *building);
void G_GetBuildingUpgradeCosts(buildingUpgradeCostParams_t const *params);
buildCommandState_t G_GetBuildCommandState(gameClient_t *client, edict_t *worker, uint32_t building_id, string_t reason, uint32_t reason_size);
buildCommandState_t G_GetTrainCommandState(gameClient_t *client, edict_t *producer, uint32_t unit_id, string_t reason, uint32_t reason_size);
bool G_HeroRecruitmentAllowed(gameClient_t *client, uint32_t hero_id, string_t reason, uint32_t reason_size);
buildCommandState_t G_GetResearchCommandState(gameClient_t *client, edict_t *producer, uint32_t upgrade_id, int32_t *next_level, string_t reason, uint32_t reason_size);
buildCommandState_t G_GetBuildingUpgradeCommandState(buildingUpgradeCommandParams_t const *params);
void G_ShowBuildCommandError(edict_t *clent, buildCommandState_t state, cstring_t reason);
int32_t G_UpgradeGoldCost(uint32_t upgrade_id, int32_t level_value);
int32_t G_UpgradeLumberCost(uint32_t upgrade_id, int32_t level_value);
float G_UpgradeResearchTime(uint32_t upgrade_id, int32_t level_value);
bool G_QueueResearch(edict_t *producer, uint32_t upgrade_id);
bool G_StartBuildingUpgrade(edict_t *building, uint32_t unit_id);
bool G_CancelBuildingUpgrade(edict_t *building);
void G_StopBuildingUpgrade(edict_t *building, bool refund);
void G_RunBuildingUpgradeFrame(edict_t *building);
void G_UpdateBuildingUpgradeAnimation(edict_t *building);
void G_ApplyPlayerUpgradesToUnit(edict_t *unit);
void G_RebasePlayerUpgradesOnUnit(edict_t *unit, gameClient_t *old_owner,
                                  gameClient_t *new_owner);
bool G_UnitAbilityResearchAvailable(edict_t const *unit, uint32_t ability_id);
bool G_UnitAbilityResearchVisible(edict_t const *unit, uint32_t ability_id);
bool G_UnitAbilityResearchRequirement(edict_t const *unit, uint32_t ability_id,
                                      uint32_t *research_id, int32_t *required_level);
uint32_t G_GetUnitUpgradeForClass(edict_t const *unit, cstring_t wanted_class);
bool G_ChargeBuilding(gameClient_t *client, uint32_t building_id);
void G_RefundBuilding(gameClient_t *client, uint32_t building_id);
void G_SnapBuildingPoint(uint32_t building_id, vec2_t *point);
void G_GetBuildPlacementPathingFlags(uint32_t building_id, uint8_t *prevented, uint8_t *required);
buildPlacementResult_t G_EvaluateBuildPlacement(edict_t *builder, uint32_t building_id, vec2_t const *requested, vec2_t *snapped);
buildPlacementResult_t G_EvaluateRootPlacement(edict_t *unit, vec2_t const *requested, vec2_t *snapped);
bool G_DisplaceBuildOccupants(edict_t *builder, edict_t *building);
bool G_ExecuteBuildOrder(edict_t *builder, uint32_t building_id, vec2_t const *location);
bool G_IssueBuildOrder(edict_t *builder, uint32_t building_id, vec2_t const *location);
bool G_IssueUnitBuildOrder(edict_t *builder, uint32_t building_id, vec2_t const *location, bool queue, uint32_t issuer_player);
bool G_FindBuildOnTarget(uint32_t building_id, vec2_t const *point, edict_t * *out);
float G_BuildApproachDistance(uint32_t building_id);
bool G_StartHumanConstruction(edict_t *builder, edict_t *building);
bool G_StartOrcConstruction(edict_t *builder, edict_t *building);
bool G_StartUndeadConstruction(edict_t *builder, edict_t *building);
bool G_StartNightElfConstruction(edict_t *builder, edict_t *building);
bool G_StartNagaConstruction(edict_t *builder, edict_t *building);
bool G_StartNightElfOverlayConstruction(edict_t *builder, edict_t *building);
bool G_StartTinyConstruction(edict_t *builder, edict_t *building, float duration_seconds);
void G_RunConstructionFrame(edict_t *building);
void G_UpdateConstructionAnimation(edict_t *building);
void G_StopConstruction(edict_t *building);
bool G_CancelStructureConstruction(edict_t *building);
void G_CompleteConstruction(edict_t *building);
bool G_UnitHasHumanRepair(edict_t *ent);
bool S_OrderRepair(edict_t *ent, edict_t *target, uint32_t preferred);
bool S_SetRepairAutocast(edict_t *ent, bool enabled);
bool S_RepairSmart(edict_t *ent, edict_t *target);
void S_CancelRepair(edict_t *ent);
bool S_RepairWorkerAdvancingHumanConstruction(edict_t const *worker, edict_t const *building);
void G_SetPlayerTechMaxAllowed(gameClient_t *client, uint32_t techid, int32_t maximum);
int32_t G_GetPlayerTechMaxAllowed(gameClient_t *client, uint32_t techid);
void G_SetPlayerTechResearched(gameClient_t *client, uint32_t techid, int32_t level_value);
void G_AddPlayerTechResearched(gameClient_t *client, uint32_t techid, int32_t levels);
int32_t G_GetPlayerTechResearchedLevel(gameClient_t *client, uint32_t techid);
bool G_UnitUsesUpgrade(edict_t const *unit, uint32_t upgrade_id);
int32_t G_ImpalingBoltResearchLevel(edict_t const *unit);
int32_t G_SpikedBarricadesResearchLevel(edict_t const *unit);
bool G_SpikedBarricadesModernEnabled(void);
int32_t G_PlayerRequirementCount(gameClient_t *client, uint32_t techid);
float G_UnitUpgradeEffectBonus(edict_t const *unit, uint32_t effect);
#define ID_UPGRADE_EFFECT_MAX_MANA MAKEFOURCC('r', 'm', 'n', 'x')
int32_t G_GetPlayerTechInProgress(gameClient_t *client, uint32_t techid);
void G_AddPlayerTechInProgress(gameClient_t *client, uint32_t techid, int32_t levels);
int32_t G_GetPlayerTechCountValue(gameClient_t *client, uint32_t techid);
void G_InvalidateCommands(gameClient_t *client);
void G_InvalidateUnitCommands(edict_t *unit);
bool G_BuildInventoryItem(edict_t *ent, edict_t *item, uint8_t slot, gameInventoryItem_t *out);
uint8_t G_GetInventory(edict_t *ent, gameInventoryItem_t *items, uint8_t max_items);
uint8_t G_GetBuildQueue(edict_t *ent, gameQueueItem_t *queue, uint8_t max_queue);
int32_t G_MoonGlaiveResearchLevel(edict_t const *unit);

// g_ai.c
edict_t *G_GetMainSelectedUnit(gameClient_t *);
void G_RecordClientRepeatSpell(gameClient_t *, uint32_t unit_type, uint32_t spell_code);
bool G_GetClientRepeatSpell(gameClient_t *, uint32_t unit_type, uint32_t *spell_code);
void G_ClearClientRepeatSpells(gameClient_t *);
bool G_SelectedSubgroupAutocastAllOn(gameClient_t *, edict_t *, uint32_t);
void Get_Commands_f(edict_t *);
void CMD_CancelCommand(edict_t *ent);
bool G_ClearBuildPlacementMode(edict_t *clent);
bool G_CancelBuildPlacement(edict_t *clent);
void G_ShowRootPlacementCursor(edict_t *clent, edict_t *unit);
void G_ClearRootPlacementCursor(edict_t *clent);
bool build_menu_send_builder(edict_t *clent, vec2_t const *location);
void build_menu_selectlocation(edict_t *ent, uint32_t building_id);
void Get_Portrait_f(edict_t *);
void G_RefreshInventoryLayer(edict_t *);
void G_InvalidateUnitInfoPanel(edict_t *);
void G_InvalidateUnitPortrait(edict_t *);
void G_RefreshInfoPanel(edict_t *);
void G_UpdateClientInfoPanels(void);
void UI_WriteSelectedPortraitLayer(edict_t *);
void G_RefreshResourceBar(edict_t *);
void G_AccumulatePlayerFood(gameClient_t *client);
void G_InitClientUIState(gameClient_t *client);
void G_UpdateClientResourceBars(void);
bool G_UnitIsWorker(edict_t const *ent);
bool G_UnitIsIdleWorker(edict_t const *ent);
bool G_UnitShowsIdleWorkerShortcut(gameClient_t *client, edict_t const *ent);
bool G_UnitShowsHeroShortcut(gameClient_t *client, edict_t const *ent);
edict_t *G_GetNextIdleWorker(gameClient_t *client, uint32_t after);
void G_InvalidateUnitShortcuts(gameClient_t *client);
void G_InvalidateAllUnitShortcuts(void);
void G_InvalidateUnitShortcutsForUnit(edict_t *ent);
void G_AlertHeroShortcutDamage(edict_t *ent);
void G_ActivateHeroButton(edict_t *clent, uint32_t number);
void G_ActivateHeroKey(edict_t *clent, uint32_t slot);
void G_ActivateIdleWorkerShortcut(edict_t *clent, uint32_t hinted_number);
void G_UpdateClientUnitShortcuts(void);
void G_ClearUnitShortcutVitals(gameClient_t *client);
void G_SendUnitShortcutVitals(edict_t *clent, bool clear);
void UI_WriteUnitShortcutLayer(edict_t *ent);
void UI_AddCancelButton(edict_t *);
void UI_SetGamepadBuildMenu(bool active);
void UI_WriteCommandButtonFrame(gameCommandButton_t const *button);
void UI_AddCommandButton(cstring_t);
void UI_AddCommandButtonExtended(cstring_t code, bool research, uint32_t level);
void UI_WriteTooltipFrame(void);
void UI_SetCurrentClient(gameClient_t *client);
void UI_ShowInterface(edict_t *, bool, float);
void UI_ShowText(edict_t *, vec2_t const *, cstring_t, float);
void UI_ShowTimedPlayerText(edict_t *, vec2_t const *, cstring_t, float);
void UI_ShowTransientText(edict_t *, vec2_t const *, cstring_t, float);
void UI_WriteCommandError(edict_t *, cstring_t);
void UI_RecordTransmissionMessage(edict_t *);
void UI_ClearTextMessages(edict_t *);
void UI_InvalidateDialoguePresentation(edict_t *);
void UI_WriteDialoguePresentation(edict_t *);
cstring_t GetBuildCommand(unitRace_t);
void UI_RenderRoute(edict_t *, cstring_t);
void UI_ShowMainMenu(edict_t *);
void UI_ShowGameMenuOptions(edict_t *);
void UI_ShowGameMenuOptionsSound(edict_t *);
void UI_ShowGameMenuEndGame(edict_t *);
void UI_ShowGameMenuConfirmExit(edict_t *);
void UI_ShowGameMenuSave(edict_t *);
bool UI_ShowGameMenuLoad(edict_t *);
void UI_ShowRealmSelect(edict_t *, bool);
void UI_ShowSinglePlayerMenu(edict_t *);
void UI_ShowMultiplayerMenu(edict_t *);
void UI_ShowMultiplayerCreateMenu(edict_t *);
void UI_ShowMultiplayerGameSetupMenu(edict_t *, uint32_t);
void UI_ShowGameInterface(edict_t *);
void UI_WriteHoverLayout(edict_t *);
void UI_WriteCinematicLayer(edict_t *);
void UI_ShowMapSelectMenu(edict_t *, cstring_t);
void UI_ShowMultiplayerCreateMapInfo(edict_t *);
void UI_ClearCreateGameSlots(void);
void UI_AddCreateGameSlot(uint32_t, cstring_t, cstring_t, cstring_t, uint32_t);

// p_fdf.c
void UI_PrintClasses(void);
void UI_ClearTemplates(void);
void UI_ResetHud(void);
void UI_LoadHud(void);
void UI_LoadHudLoading(void);
void UI_LoadHudTimerDialogs(void);
void UI_WriteTimerDialogs(edict_t *ent);
void UI_LoadHudLeaderboards(void);
void UI_WriteLeaderboard(edict_t *ent);
void UI_WriteLoadingLayout(edict_t *ent, mapInfo_t const *info);
void UI_ParseFDF(cstring_t);
bool UI_ParseFDF_Buffer(cstring_t, string_t);
void UI_SetAllPoints(frameDef_t *);
void UI_SetParent(frameDef_t *, frameDef_t const *);
void UI_SetText(frameDef_t *, cstring_t, ...);
void UI_SetOnClick(frameDef_t *, cstring_t, ...);
void UI_SetTextPointer(frameDef_t *, cstring_t);
void UI_SetSize(frameDef_t *, float, float);
void UI_SetTexture(frameDef_t *, cstring_t, bool);
void UI_SetTexture2(frameDef_t *, cstring_t, bool);
#ifdef BZ_TESTS
void UI_TestResetInfoPanelIconCache(void);
cstring_t UI_TestResolveTypedInfoPanelIcon(cstring_t prefix, cstring_t type, bool has_upgrade);
uint16_t UI_TestSelectedTimedStatusStat(gameClient_t *client, edict_t *selected);
#endif
void UI_WriteLayout(edict_t *, frameDef_t const *, uint32_t);
void UI_WriteStart(uint32_t);
void UI_ClearLayer(edict_t *, uint32_t);
void UI_ShowGameResult(edict_t *, uint32_t);
struct wc3ScoreView_s;
bool UI_ShowScoreScreen(edict_t *, wc3ScoreSnapshot_t const *, uint32_t, uint32_t,
                        struct wc3ScoreView_s const *);
void UI_FlushPendingGameResults(void);
void UI_HideGameResult(edict_t *);
/* JASS interactive choice dialogs: the registry and click authority live in the game. */
jassDialog_t *G_JassDialog(handle_t);
jassDialogButton_t *G_JassDialogButton(handle_t);
jassDialog_t *G_JassDialogById(uint32_t);
jassDialogButton_t *G_JassDialogButtonById(uint32_t);
jassDialog_t *G_JassDialogCreate(void);
void G_JassDialogSetMessage(jassDialog_t *, cstring_t);
jassDialogButton_t *G_JassDialogAddButton(jassDialog_t *, cstring_t, jassDialogButtonOptions_t const *);
void G_JassDialogDestroy(jassDialog_t *);
void G_JassDialogClear(jassDialog_t *);
void G_JassDialogDisplay(player_t *, jassDialog_t *, bool);
void G_JassDialogClick(edict_t *, uint32_t, uint32_t);
void UI_JassDialogShow(edict_t *, jassDialog_t const *);
void UI_JassDialogHide(edict_t *);
void UI_JassDialogRestore(edict_t *);
void UI_ShowQuests(edict_t *);
void UI_HideQuests(edict_t *);
void UI_ShowAllies(edict_t *);
void UI_AlliesToggle(edict_t *, uint32_t, PLAYERALLIANCE);
void UI_AlliesToggleVictory(edict_t *);
void UI_AlliesAccept(edict_t *);
void UI_AlliesCancel(edict_t *);
void UI_ShowLog(edict_t *);
void UI_WriteWithTriggers(edict_t *, frameDef_t const *, uint32_t, uiTrigger_t const *);
void UI_SetPoint(frameDef_t *, UIFRAMEPOINT, frameDef_t const *, UIFRAMEPOINT, float, float);
void UI_InitFrame(frameDef_t *, FRAMETYPE);
void UI_SetHidden(frameDef_t *, bool);
void UI_InheritFrom(frameDef_t *, cstring_t);
uint32_t UI_FindFrameNumber(cstring_t);
uint32_t UI_LoadTexture(cstring_t, bool);
cstring_t UI_GetString(cstring_t);
frameDef_t *UI_Spawn(FRAMETYPE, frameDef_t *);
frameDef_t *UI_FindFrame(cstring_t);
frameDef_t *UI_FindFrameNear(frameDef_t const *, cstring_t);
frameDef_t *UI_FindChildFrame(frameDef_t *, cstring_t);
frameDef_t *UI_FindChildFrameType(frameDef_t *, FRAMETYPE);

cstring_t Theme_String(cstring_t, cstring_t);
cstring_t Theme_PlayerString(gameClient_t *, cstring_t, cstring_t);
cstring_t Theme_UnitString(cstring_t unit_race, cstring_t key, cstring_t def);
void UI_UpdateCursorPresentation(gameClient_t *client);
bool G_SignalCommand(edict_t *ent, uint32_t argc, cstring_t argv[]);
uint32_t G_SignalColorImage(gameClient_t *client);
edict_t *G_GetDraggedItem(gameClient_t *client);
void G_UpdateItemDrag(gameClient_t *client);
bool G_CancelTargetMode(edict_t *clent);
float Theme_Float(cstring_t, cstring_t);

// ui_write.c
void UI_WriteFrame(frameDef_t const *);
void UI_WriteFrameValue(frameDef_t const *, float);
uint32_t UI_GetWrittenFrameNumber(frameDef_t const *);
void UI_WriteFrameWithChildren(frameDef_t const *, frameDef_t const *);
void UI_WriteFrameWithChildrenWithTriggers(edict_t *, frameDef_t const *, frameDef_t const *, uiTrigger_t const *);
bool UI_BuildFrameForWrite(frameDef_t const *frame,
                           uiFrame_t *out,
                           uint8_t *typedata,
                           uint32_t typedata_max,
                           string_t textbuf,
                           uint32_t textbuf_max);

// g_metadata.c
cstring_t UnitMetaString(edict_t *, uint32_t);
int32_t UnitMetaInteger(edict_t *, uint32_t);
bool UnitMetaBoolean(edict_t *, uint32_t);
float UnitMetaReal(edict_t *, uint32_t);

void InitUnitData(void);
void ShutdownUnitData(void);
void G_SetMapUnitOverrides(mapInfo_t const *);
void G_SetMapAbilityOverrides(mapInfo_t const *);
bool G_IsReignOfChaosMap(mapInfo_t const *);
uint32_t G_MapGameDataSet(mapInfo_t const *);
void G_MapGameDataPrefix(wc3MapGameDataPrefixParams_t const *params);
void G_ApplyTilesetWaterHeight(mapInfo_t const *info);
#ifdef BZ_TESTS
/* Test-only parsed SLK fixture view preserving the production row schema. */
typedef struct { cstring_t text; void *rows; uint32_t count; } slkTestData_t;
bool G_SLKStoreOptional(cstring_t);
slkTestData_t *G_SetSLKRows(cstring_t, slkTestData_t *);
slkTestData_t *G_SetProfileRows(slkTestData_t *);
#endif
void G_RegisterSelectSounds(edict_t *, cstring_t);
void G_RegisterGlobalSounds(void);  /* register world sounds (tree fall, etc.) at map init */
void G_ResetSoundPresentationState(void);
soundPolicy_t const *G_SoundIndexPolicy(int index);
void G_PlaySound(vec3_t const *origin, edict_t *ent, int channel, int index, float volume, float attenuation, float timeofs);
float G_SoundIndexVolume(int);
uint32_t G_SoundIndexDuration(int);
int G_UISoundIndex(cstring_t);
void G_PlayUISoundForPlayer(edict_t *, cstring_t);
int G_AbilityEffectSoundIndex(uint32_t ability_id, bool looped);
void G_PlayAbilityEffectSound(uint32_t ability_id, vec2_t const *point);
uint32_t G_UnitAckSoundVariantCount(cstring_t label, cstring_t suffix);
int G_UnitAckSoundVariantIndex(cstring_t label, cstring_t suffix, uint32_t variant);
uint32_t G_UnitCombatSoundVariantCount(cstring_t key);
int G_UnitCombatSoundVariantIndex(cstring_t key, uint32_t variant);
bool G_SoundLabelDescriptor(cstring_t alias, string_t path, size_t path_size, int *sound_index, float *volume);
void G_PlayCombatImpactSound(edict_t *attacker, edict_t *target);
void G_SetConstructionLoopSound(edict_t *building, bool active);

/* Resolved JASS sound playback state used by sound natives and presentation dispatch. */
typedef struct {
    float volume;
    vec3_t origin;
    edict_t *emitter;
    bool positioned;
} jassSoundPlayback_t;


/* Client-owned background music presentation.  The game resolves Warcraft
 * skin/Music.SLK data per recipient and emits reliable svc_music commands. */
void G_MusicResetState(void);
void G_MusicSyncClient(gameClient_t *client);
void G_MusicSetMap(cstring_t music_name, bool random, int32_t index);
void G_MusicClearMap(void);
void G_MusicPlay(cstring_t music_name, int32_t start_ms, int32_t fade_ms);
void G_MusicStop(bool fade_out);
void G_MusicResume(void);
void G_MusicPlayThematic(cstring_t music_name, int32_t start_ms);
bool G_MusicAcceptFinished(gameClient_t *client, uint32_t session_id);
void G_MusicTrackSelected(gameClient_t *client, uint32_t session_id, int32_t index, int32_t position_ms, uint32_t played_mask);
void G_MusicThematicSnapshot(gameClient_t *client, uint32_t thematic_session_id, uint32_t restore_session_id,
                             int32_t index, int32_t position_ms, uint32_t played_mask);
void G_MusicMapTransitionFinished(gameClient_t *client);
void G_MusicExplicitFinished(gameClient_t *client);
void G_MusicThematicFinished(gameClient_t *client);
void G_MusicEndThematic(void);
void G_MusicSetVolume(int32_t volume);
void G_MusicSetPosition(int32_t millisecs);
void G_MusicSetThematicVolume(int32_t volume);
void G_MusicSetThematicPosition(int32_t millisecs);
int32_t G_AudioDurationFromMemory(cstring_t filename, uint8_t const *data, uint32_t size);
int32_t G_SoundFileDuration(cstring_t filename);
void G_JassSoundRuntimeInit(handle_t sound);
void G_JassSoundMarkStarted(handle_t sound);
uint32_t G_JassSoundRemainingDuration(handle_t sound);
void G_JassSoundSetVolume(handle_t sound, float volume);
void G_JassSoundSetPosition(handle_t sound, vec3_t const *position);
void G_JassSoundAttach(handle_t sound, edict_t *unit);
void G_JassSoundPlayback(handle_t sound, jassSoundPlayback_t *playback);
void G_SendPointConfirmation(edict_t *, vec2_t const *, bool attack);
void G_QueueReadySound(edict_t *);
void G_QueueOwnerSoundAlias(edict_t *, cstring_t);
void G_QueueOwnerUISound(edict_t *, cstring_t);
void G_BindAltMinimapIcon(gameClient_t *);
void G_SendMinimapPing(gameClient_t *, vec2_t const *, float, color32_t, uint32_t);
wc3MinimapContact_t G_WC3_MinimapMarkerForEntity(edict_t const *, entityState_t const *);
void G_SendOwnerMinimapAlert(edict_t *);
void G_ResetAttackAlerts(void);
void G_WC3_AttackAlert(edict_t *victim, edict_t *attacker);
color32_t G_SmartTargetIndicatorColor(uint32_t, edict_t const *);
void G_SendWidgetIndicator(edict_t *, color32_t, player_t *);
void G_SendWidgetGlowIndicator(edict_t *, color32_t, player_t *);
void G_CommandErrorReset(void);
void G_UpdateCommandError(edict_t *);
cstring_t G_ResolveCommandErrorText(gameClient_t const *, cstring_t);
void G_ShowCommandErrorKey(edict_t *, cstring_t, cstring_t);
void G_ShowCommandErrorText(edict_t *, cstring_t);
void G_ShowCommandNotificationText(edict_t *, cstring_t);
extern int g_treeFallSounds[3];     /* Sound\Destructibles\TreeFall{1,2,3}.wav configstring indices */
extern uint8_t g_numTreeFallSounds;

// g_command.c
uint32_t G_SelectionLimit(void);
int32_t G_CompareSelectionOrder(edict_t const *, edict_t const *);
uint32_t G_GetOrderedSelectedUnits(gameClient_t *, edict_t * *, uint32_t);
void G_SelectEntity(gameClient_t *, edict_t *);
void G_DeselectEntity(gameClient_t *, edict_t *);
bool G_IsEntitySelected(gameClient_t *, edict_t *);
bool G_FocusSelectedUnit(gameClient_t *, edict_t *);
bool G_CycleSelectionSubgroup(gameClient_t *);
bool G_CycleSelectionSubgroupBackward(gameClient_t *);
void G_ResetSelectionFocus(gameClient_t *);
bool G_UnitCanBeSelected(gameClient_t *, edict_t const *);
bool G_UnitCanControl(gameClient_t *, edict_t const *);
bool G_UnitCanSpendResources(gameClient_t *, edict_t const *);
bool G_CanViewTeamResources(uint32_t viewer, uint32_t owner);
selectionRelation_t G_SelectionRelation(uint32_t viewer, edict_t const *ent);
edict_t *G_GetMainControllableUnit(gameClient_t *);
void G_UpdateClientSelections(void);
void G_SyncClientSelection(gameClient_t *);
void G_ResetSelectionSoundState(void);
void G_ClearUnitResponses(edict_t const *);
uint32_t G_UnitResponseRequest(edict_t const *, int);
void G_AcceptSoundVariant(int, uint32_t);
bool G_SoundVariantIsLast(int, uint32_t);
bool G_QueueUnitResponseSound(edict_t *, int);
bool G_UnitResponseTalking(edict_t const *);
void G_UpdateUnitResponsePresentation(void);
void G_QueueSelectionSound(edict_t *, bool);
void G_QueueAttackOrderSound(edict_t *);
void G_ClientCommand(edict_t *, uint32_t, cstring_t[]);
bool G_CheatsEnabled(void);
bool G_ReadRawcode(cstring_t s, uint32_t *out);
void G_ClientSetCameraPosition(edict_t *, vec2_t const *);

//  s_skills.c
float AB_Data(cstring_t, uint32_t, uint32_t);
uint32_t GetAbilityIndex(abilityProc_t);
void S_SpellTargetApproachThink(edict_t *);
void G_ResetHeroPassiveCaches(void);
void S_AuraProviderOwnershipChanged(edict_t *unit);

// g_combat.c
int G_AttackDamage(edict_t *, edict_t *, int);
int G_AttackDamageWithType(edict_t *, edict_t *, int, uint32_t);
float G_AttackTypeDamageMultiplier(uint32_t, uint32_t);
bool G_AttackTypeDamageMultiplierIsDefault(uint32_t, uint32_t);
bool T_DamageReal(edict_t *target, edict_t *attacker, float damage);
void T_Damage(edict_t *, edict_t *, int);

// g_utils.c
bool G_UnitIsWorldActive(edict_t const *);
void G_FreeEdict(edict_t *);
void G_DeferFreeEdict(edict_t *);
bool G_IsDeferredFree(edict_t const *);
void G_RunDeferredFrees(void);
void G_ResetDeferredFrees(void);
event_t *G_MakeEvent(EVENTTYPE);
void G_RetireEvent(event_t *);
uint32_t G_EventRegistryHighWater(void);
void G_RebuildEventRegistryCache(void);
void G_SetEventSubject(event_t *, edict_t *);
void G_SetPlayerEventSubject(event_t *, edict_t *);
void G_UnitEnteredWorld(edict_t *ent);
void G_RunDamagedHandlersNow(edict_t *target, edict_t *source, float damage);
bool T_ScriptDamage(edict_t *target, edict_t *attacker, float amount,
                    uint32_t const *attack_type, uint32_t const *damage_type);
cstring_t G_MapItemText(cstring_t category, cstring_t field);
bool G_MapItemHasInstantRestock(uint32_t id);
extern bool g_common_events_legacy; /* loaded common.j predates the mouse-event renumbering */
extern char g_chat_text[256], g_chat_match[256]; /* last chat line, read by GetEventPlayerChatString* */
void G_PlayerChat(edict_t *ent, cstring_t text);
bool G_EventSubjectIsCurrent(event_t *);
void G_UnitPositionChanged(edict_t *, vec2_t const *);
void G_JassVariableChanged(cstring_t, float, float);
bool G_LimitMatches(uint32_t, float, float);
quest_t *G_MakeQuest(void);
bool G_RegionContains(region_t const *, vec2_t const *);
void G_RemoveQuest(quest_t *);
void G_InitPlayerAlliances(mapInfo_t const *);
void G_SetPlayerAlliance(player_t const *, player_t const *, PLAYERALLIANCE, bool);
bool G_GetPlayerAlliance(player_t const *, player_t const *, PLAYERALLIANCE);
bool G_PlayerTreatsPlayerAsAlly(uint32_t, uint32_t);
selectionRelation_t G_PlayerRelation(uint32_t, uint32_t);

// m_unit.c
bool unit_issueorder(edict_t *, cstring_t, vec2_t const *);
bool unit_issueimmediateorder(edict_t *, cstring_t);
bool unit_issuetargetorder(edict_t *, cstring_t, edict_t *);
bool G_TransformUnitType(edict_t *, uint32_t);
bool G_IssueUnitPointOrder(edict_t *, cstring_t, vec2_t const *, bool, uint32_t, float);
/* Preserve a group's pre-reserved member slot through Shift FIFO activation. */
bool G_IssueGroupSmartOrder(edict_t *, vec2_t const *slot, bool queued,
                            uint32_t issuer_player, float group_speed,
                            uint32_t group_move_id, vec2_t const *group_goal);
bool G_IssueGroupMoveOrder(edict_t *, vec2_t const *slot, bool queued,
                           uint32_t issuer_player, float group_speed,
                           uint32_t group_move_id, vec2_t const *group_goal);
bool G_IssueUnitTargetOrder(edict_t *, cstring_t, edict_t *, bool, uint32_t);
bool G_QueueUnitOrder(edict_t *, cstring_t, unitOrderTargetType_t, vec2_t const *, edict_t *, uint32_t, float, uint32_t);
bool G_UnitHasActiveOrder(edict_t const *);
void G_PublishIssuedPointOrder(edict_t *, uint32_t, vec2_t const *, uint32_t, cstring_t);
void G_PublishIssuedImmediateOrder(edict_t *, uint32_t, uint32_t, cstring_t );
uint32_t G_GetIssuedOrderId(edict_t const *);
bool G_GetIssuedOrderPoint(edict_t const *, vec2_t *);
edict_t *G_GetIssuedOrderTarget(edict_t const *);
void G_ClearIssuedOrderState(edict_t *);
bool G_GetActiveUnitOrder(edict_t const *, unitOrder_t *);
bool G_GetQueuedUnitOrder(edict_t const *, uint32_t index, unitOrder_t *);
void G_ClearActiveUnitOrder(edict_t *);
void G_SetActiveUnitOrder(edict_t *, unitOrder_t const *);
uint32_t G_OrderId(cstring_t );
cstring_t G_OrderId2String(uint32_t);
uint32_t G_OrderDefinitionCount(void);
bool G_OrderDefinitionInfo(uint32_t index, uint32_t *id, cstring_t  *name, uint32_t *ability);
bool G_UnitStartNextQueuedOrder(edict_t *);
/* A user successor wins over internal gold/lumber auto-return and resume. */
bool S_HarvestYieldQueuedOrder(edict_t *);
void S_HarvestRememberGoal(edict_t *, edict_t *);
bool S_HarvestRememberedGoalValid(edict_t const *, edict_t const *);
bool S_HarvestIssueReturnResources(edict_t *);
void G_ClearUnitOrderQueue(edict_t *);
uint32_t G_UnitQueuedOrderCount(edict_t const *);
void unit_birth(edict_t *);
void unit_die(edict_t *, edict_t *);
void G_SpawnSummonMagicalEffect(edict_t *);
void unit_begin_decay(edict_t *);
void G_RestartCorpseBoneDecayAfterCargo(edict_t *);
edict_t *unit_create(uint32_t, uint32_t, vec2_t const *, float);
edict_t *unit_createorfind(uint32_t, uint32_t, vec2_t const *, float);
bool unit_additemtoslot(edict_t *, edict_t *, uint32_t);
bool unit_additem(edict_t *, edict_t *);
bool unit_addstatus(edict_t *, cstring_t, uint32_t);
bool unit_addtimedstatus(edict_t *, cstring_t, uint32_t, float);
wc3_status_apply_check_t unit_status_checkapplication(edict_t const *, status_application_t const *);
heroabilitystatus_t *unit_applystatus(edict_t *, status_application_t const *);
uint32_t G_UnitStatusLevel(edict_t const *, uint32_t);
uint32_t G_UnitStatusBuffCode(heroabilitystatus_t const *);
bool unit_statusshowstimedbar(uint32_t);
float unit_statusremainingfraction(heroabilitystatus_t const *);
heroabilitystatus_t const *unit_findtimedbarstatus(edict_t const *);
void unit_learnability(edict_t *, uint32_t);
uint32_t G_UnitGrantedAbilityLevel(edict_t const *ent, uint32_t abilcode);
uint32_t G_UnitAbilityLevel(edict_t const *ent, uint32_t abilcode);
uint32_t G_UnitSetAbilityLevel(edict_t *ent, uint32_t abilcode, int32_t level);
void G_SetPlayerAbilityAvailable(gameClient_t *client, uint32_t abilid, bool avail);
void G_ClearPlayerAbilityAvailability(gameClient_t *client);
bool G_IsPlayerAbilityAvailable(gameClient_t const *client, uint32_t abilid);
bool G_IsUnitAbilityAvailable(edict_t const *unit, uint32_t abilid);
cstring_t G_ObjectName(uint32_t objectId);
extern edict_t *eventsolditem;
bool G_HeroHasCandidateSkill(edict_t const *ent, uint32_t abilcode);
void G_HeroInitializeProgression(edict_t *ent);
uint32_t G_HeroSkillRequiredLevel(edict_t *ent, uint32_t abilcode);
heroSkillState_t G_HeroSkillState(edict_t *ent, uint32_t abilcode, uint32_t *next_level, uint32_t *required_level);
bool G_HeroLearnSkill(edict_t *ent, uint32_t abilcode);
bool G_HeroModifySkillPoints(edict_t *ent, int32_t delta);
bool G_HeroRetrainSkills(edict_t *ent);

void G_GameCacheInit(gameCache_t *cache, cstring_t campaign);
bool G_GameCacheSave(gameCache_t *cache);
void G_GameCacheFlush(gameCache_t *cache);
void G_GameCacheFlushMission(gameCache_t *cache, cstring_t mission);
void G_GameCacheFlushEntry(gameCache_t *cache, cstring_t mission, cstring_t key, gameCacheValueType_t type);
bool G_GameCacheStoreInteger(gameCache_t *cache, cstring_t mission, cstring_t key, int32_t value);
bool G_GameCacheStoreReal(gameCache_t *cache, cstring_t mission, cstring_t key, float value);
bool G_GameCacheStoreBoolean(gameCache_t *cache, cstring_t mission, cstring_t key, bool value);
bool G_GameCacheStoreString(gameCache_t *cache, cstring_t mission, cstring_t key, cstring_t value);
bool G_GameCacheStoreUnit(gameCache_t *cache, cstring_t mission, cstring_t key, edict_t const *unit);
bool G_GameCacheHave(gameCache_t const *cache, cstring_t mission, cstring_t key, gameCacheValueType_t type);
int32_t G_GameCacheGetInteger(gameCache_t const *cache, cstring_t mission, cstring_t key);
float G_GameCacheGetReal(gameCache_t const *cache, cstring_t mission, cstring_t key);
bool G_GameCacheGetBoolean(gameCache_t const *cache, cstring_t mission, cstring_t key);
cstring_t G_GameCacheGetString(gameCache_t const *cache, cstring_t mission, cstring_t key);
edict_t *G_GameCacheRestoreUnit(gameCache_t const *cache, cstring_t mission, cstring_t key,
                              uint32_t player, vec2_t const *location, float facing);

void G_RecomputeHeroStats(edict_t *);
uint32_t G_MaxHeroLevel(void);
uint32_t G_HeroXPForLevel(uint32_t level);
uint32_t G_HeroLevelForXP(uint32_t xp);
void G_HeroApplyLevel(edict_t *, uint32_t level);
void G_HeroSetXP(edict_t *, uint32_t xp);
void G_HeroSetXPForLevel(edict_t *, uint32_t xp);
bool G_HeroStripLevels(edict_t *, uint32_t levels);
void G_GrantKillXP(edict_t *victim, edict_t *killer);
void G_AwardKillBounty(edict_t *victim, edict_t *killer);
bool G_ReviveHero(edict_t *, float x, float y);
bool G_UnitIsRaisableCorpse(edict_t const *);
bool G_UnitIsRaisableStoredCorpse(edict_t const *);
int32_t G_CorpseUnitLevel(edict_t const *);
void G_ReviveCorpse(edict_t *, float life_fraction);
void G_ReviveCorpseAsSummon(edict_t *, float life_fraction);
bool G_BalanceIsHero(UnitBalance_t const *balance);
bool G_UnitIsHero(edict_t const *ent);
float G_UnitDissipatePresentationAlpha(edict_t const *ent);
float G_UnitArmorValue(edict_t const *ent);
bool S_SpellCooldownReady(edict_t *caster, uint32_t code);
float S_SpellCooldownRemaining(edict_t *caster, uint32_t code);
float S_SpellCooldownLength(edict_t *caster, uint32_t code);
bool S_SpellCooldownWindow(edict_t *caster, uint32_t code, abilityCooldownWindow_t *window);
float S_SpellCooldownFraction(edict_t *caster, uint32_t code, uint32_t level);
void S_SpellStartCooldownDuration(edict_t *caster, uint32_t code, float seconds);
void S_SpellStartCooldown(edict_t *caster, uint32_t code, uint32_t level);
void S_SpellEndCooldown(edict_t *caster, uint32_t code);
void S_SpellResetCooldowns(edict_t *caster);
cstring_t S_SpellString(uint32_t code, cstring_t field, uint32_t level);

void order_attack(edict_t *, edict_t *);
bool S_OrderAttack(edict_t *self, edict_t *target);
bool S_AttackCanTarget(edict_t const *attacker, edict_t const *target);
bool S_UnitAttackSlotEnabled(edict_t const *attacker, uint32_t slot);
#define WC3_ATTACK_CLASS_MELEE 1u // bit; either active slot can provide a melee attack
#define WC3_ATTACK_CLASS_RANGED 2u // bit; independent of melee on mixed units
uint8_t S_UnitAttackClasses(edict_t const *unit);
bool S_AttackCanAutoAcquire(edict_t const *attacker, edict_t const *target);
void order_move(edict_t *, edict_t *);
bool move_is_active_order_walk(edict_t const *);
void move_start_displacement(edict_t *, vec2_t const *);
void M_StartWispTreeEgress(edict_t *, edict_t *);
void move_cancel_displacement(edict_t *);
bool move_displacement_active(edict_t const *);
bool move_displacement_reached(edict_t *);
void order_stop(edict_t *);
void order_stop_cleanup(edict_t *);
void order_stop_queued(edict_t *);
void G_CreepGuardInit(edict_t *);
void G_CreepGuardAutoCombat(edict_t *);
void G_CreepGuardSetEnabled(edict_t *, bool);
void G_CreepGuardDamaged(edict_t *);
void G_CreepGuardCallForHelp(edict_t *, edict_t *);
void G_CreepGuardConstructionStarted(edict_t *);
void G_CreepGuardLurePlaced(edict_t *);
void G_CreepGuardTick(edict_t *);
bool G_CreepGuardCombatEnd(edict_t *);
void G_CreepGuardExplicitOrder(edict_t *);
void G_SetUnitGuardPosition(edict_t *);
void G_ClearUnitGuardPosition(edict_t *);
void order_attackmove(edict_t *, edict_t *);
void order_patrol(edict_t *, edict_t *);
void order_patrol_resume(edict_t *);
void G_ClearPatrolContinuation(edict_t *);
bool G_ResumePatrolContinuation(edict_t *); /* after the authoritative FIFO empties */
bool G_CanStartUnitFollow(edict_t const *, edict_t const *);
void order_follow(edict_t *, edict_t *);
void order_follow_resume(edict_t *);
extern umove_t holdpos_move_stand;
extern umove_t holdpos_move_stand_ready;
void unit_stand(edict_t *);
bool G_ActorHasSkill(edict_t const *, cstring_t);
void G_RefreshSpellBooks(edict_t *);
bool G_ActorAddSkill(edict_t *, uint32_t);
bool G_ActorRemoveSkill(edict_t *, uint32_t);
bool G_ActorSetSkillPermanent(edict_t *, uint32_t, bool);
bool G_ActorSkillPermanent(edict_t *, uint32_t);
void G_FreeActorSkills(edict_t *);
bool S_GoldMineIsMine(edict_t const *);
bool S_GoldMineIsOverlay(edict_t const *);
bool S_UnitTypeIsGoldMine(uint32_t);
bool S_UnitTypeReturnsGold(uint32_t);
uint32_t S_GoldMineMaximumGold(edict_t const *);
float S_GoldMineMiningDuration(edict_t const *);
uint32_t S_GoldMineCapacity(edict_t const *);
bool S_GoldMineCanHarvest(edict_t const *);
bool S_GoldMineWorkerIsInside(edict_t const *);
bool S_MilitiaTargetOrder(edict_t *, cstring_t, edict_t *);
bool S_MilitiaIsActive(edict_t const *);
void S_CancelMilitiaPairing(edict_t *);
void S_MilitiaExpire(edict_t *);
bool S_StatusIsEnsnare(uint32_t);
void S_GoldMineInitUnit(edict_t *);
void S_GoldMineReleaseWorker(edict_t *);
bool S_MineOverlayBind(edict_t *, edict_t *);
void S_MineOverlayBindPreplaced(void);
void S_MineOverlayRelease(edict_t *);
edict_t *S_CreateBlightedGoldmine(uint32_t, vec2_t const *, float);
void S_GoldMineSetResourceAmount(edict_t *, uint32_t);
bool S_AcolyteHarvestOrder(edict_t *, edict_t *);
bool S_AcolyteHarvestAutoStart(edict_t *);
void S_AcolyteHarvestRelease(edict_t *);
bool S_AcolyteHarvestIsActive(edict_t const *);
bool S_EntangleCommandHidden(edict_t const *, uint32_t);
bool S_AutoEntangleNearby(edict_t *, bool instant);
bool S_HarvestCanLumber(edict_t const *);
bool S_HarvestCanGold(edict_t const *);
bool S_WispHarvestCanLumber(edict_t const *);
void S_WispHarvestRelease(edict_t *);
void S_MoonWellEffectsRelease(edict_t *);
void harvest_start(edict_t *, edict_t *);
void wisp_harvest_start(edict_t *, edict_t *);
void harvest_gold_start(edict_t *, edict_t *);
bool harvest_gold_order(edict_t *, edict_t *);
bool harvest_auto_start_gold(edict_t *);
bool harvest_auto_start_lumber(edict_t *);
bool harvest_lumber_return_to(edict_t *, edict_t *);
bool harvest_gold_return_to(edict_t *, edict_t *);
void cargo_drop_all(edict_t *);
void S_CargoInitUnit(edict_t *);
bool S_CargoTryLoad(edict_t *, edict_t *);
bool S_CorpseCargoTryLoad(edict_t *, edict_t *);
bool S_CargoOrderBoard(edict_t *, edict_t *);
bool S_CargoOrderNearestEntangledMine(edict_t *);
bool S_CargoAttacksEnabled(edict_t const *);
edict_t *S_CargoTransportForUnit(edict_t const *);
void S_CargoReleaseUnit(edict_t *);
bool S_CargoIsBurrow(edict_t *);
bool S_CargoIsCorpseHolder(edict_t *);
bool S_CorpseCargoIsStored(edict_t const *);
bool S_CorpseCargoPosition(edict_t const *, vec2_t *);
uint32_t S_CargoCapacity(edict_t *);
edict_t *S_CargoUnitAt(edict_t const *, uint32_t);
bool S_CargoUnloadAt(edict_t *, uint32_t);
bool S_CargoBeginUnloadAll(edict_t *);
void S_CargoStandDown(edict_t *);
bool S_WaygateIsGate(edict_t const *);
bool S_WaygateIsActive(edict_t const *);
bool S_WaygateGetDestination(edict_t const *, vec2_t *);
void S_WaygateSetDestination(edict_t *, vec2_t const *);
void S_WaygateSetActive(edict_t *, bool);
void blight_mine_think(edict_t *);
void blizzard_think(edict_t *);
void flame_strike_tick(edict_t *);
void siphon_mana_think(edict_t *);
void rain_of_fire_think(edict_t *);
void rain_of_fire_burn_think(edict_t *);
void starfall_think(edict_t *);
void death_and_decay_think(edict_t *);
void tranquility_think(edict_t *);
void earthquake_think(edict_t *);
void far_sight_think(edict_t *);
void chain_lightning_think(edict_t *);
void unsummon_think(edict_t *);
void whirlwind_think(edict_t *);
void stampede_channel_think(edict_t *);
void stampede_beast_prethink(edict_t *);
void stampede_blast_think(edict_t *);
void volcano_think(edict_t *);
void pocket_factory_think(edict_t *);
void stasis_trap_think(edict_t *);
void rain_of_chaos_think(edict_t *);
void inferno_think(edict_t *);
void mass_teleport_think(edict_t *);
void divine_shield_think(edict_t *);
void dark_portal_think(edict_t *);
void exhume_think(edict_t *);
void graveyard_think(edict_t *);
void corpse_cargo_approach_think(edict_t *);
void cannibalize_approach_think(edict_t *);
void healing_spray_think(edict_t *);
void cannibalize_think(edict_t *);
void possession_two_think(edict_t *);
void lsh_think(edict_t *);
bool move_smartlocation(edict_t *, vec2_t const *);
bool move_selectlocation(edict_t *, vec2_t const *);
bool move_should_arrive(edict_t *, float);
float move_settle_distance(edict_t *);
bool move_is_blocked(edict_t *, float, float);
bool move_is_settled_near_goal(edict_t *, float, float);
bool move_is_terminal_hold(edict_t const *);
void move_reset_progress(edict_t *);
edict_t *G_FindNearestEnemy(edict_t *, float);
float G_AcquisitionRange(edict_t const *);
float G_FollowStopRange(edict_t const *follower, edict_t const *target);
bool G_ShouldAcquireThisFrame(edict_t const *);

// p_jass.c
jass_t *jass_newstate(void);
void jass_close(jass_t *);
bool jass_dofile(jass_t *, cstring_t);
bool jass_dofilenative(jass_t *, cstring_t);
void jass_callbyname(jass_t *, cstring_t, bool);
cstring_t jass_functionname(struct jass_function const *);
void jass_executetrigger(jass_t *, trigger_t *, edict_t *);
bool jass_dobuffer(jass_t *, string_t);
void jass_runevents(jass_t *);

// g_events.c
void G_RunEntities(void);
void G_RunEvents(void);
/* Host save/restore lifecycle; the basic filename is only visible during these callbacks. */
bool G_Checkpoint(gameCheckpointPhase_t phase, cstring_t name);
cstring_t G_GetSaveBasicFilename(void);
void G_DrainPausedResultEvents(void);

// g_items.c
void SP_SpawnItem(edict_t *);
item_t *G_ItemState(edict_t const *item); /* validated item identity; reads never allocate */
bool G_IsItem(edict_t const *item);
uint32_t G_InventoryCapacity(edict_t const *unit);
void G_RefreshInventoryAfterTechChange(gameClient_t const *owner, uint32_t techid);
bool G_InventoryCanUseItems(edict_t const *unit);
bool G_InventoryCanGetItems(edict_t const *unit);
bool G_InventoryCanDropItems(edict_t const *unit);
bool G_ItemDroppable(edict_t const *item);
bool G_ItemAbilitiesPreventDrop(edict_t *unit, edict_t const *item);
bool G_ItemAbilityScriptedRemove(edict_t *unit, edict_t const *item);
bool G_ItemAbilityScriptedReattach(edict_t *unit, edict_t const *item);
bool G_DetachItemAtScripted(edict_t *unit, uint32_t slot);
bool G_ReattachItemAtScripted(edict_t *unit, edict_t *item, uint32_t slot);
void G_DropInventoryOnDeath(edict_t *unit);
/* Forced RemoveUnit retires carried items without the death-drop rules. */
void G_ReleaseInventoryOnUnitRemoval(edict_t *unit);
bool G_UnitHasInventory(edict_t *unit);
uint32_t G_ItemCharges(edict_t const *item);
void G_SetItemCharges(edict_t *item, uint32_t charges);
void G_ConsumeItemCharge(edict_t *item);
void G_CompleteItemUse(edict_t *unit, edict_t *item);
void G_RunConsumedItemFrees(void);
cstring_t G_ItemAbilityList(edict_t const *item);
uint32_t G_ItemCooldownCode(edict_t const *item, uint32_t ability_code);
void G_StartItemCooldown(edict_t *unit, edict_t const *item, uint32_t ability_code, uint32_t level);
int32_t G_FindFreeInventorySlot(edict_t const *unit);
bool G_CanPickupItem(edict_t *unit, edict_t *item);
bool G_AddItemToSlot(edict_t *unit, edict_t *item, uint32_t slot);
bool G_AddItemToSlotInternal(edict_t *unit, edict_t *item, uint32_t slot, bool publish_event);
bool G_PickupItem(edict_t *unit, edict_t *item);
bool G_TransferCarriedItem(edict_t *recipient, edict_t *item);
bool G_OrderPickupItem(edict_t *unit, edict_t *item);
bool G_UnitIsPickingUpItem(edict_t const *unit);
bool G_DropItemAt(edict_t *unit, uint32_t slot, vec2_t const *position);
bool G_DropItemAtScripted(edict_t *unit, uint32_t slot, vec2_t const *position);
bool G_DropItem(edict_t *unit, uint32_t slot);
bool G_OrderDropItemAt(edict_t *unit, edict_t *item, vec2_t const *position);
bool G_OrderGiveItemTarget(edict_t *source, edict_t *item, edict_t *recipient);
void G_RemoveItem(edict_t *item);
void G_UseItem(edict_t *unit, uint32_t slot);
void G_UseItemWithController(edict_t *unit, uint32_t slot, edict_t *controller);
uint32_t G_ItemTypeFromClass(cstring_t cls);

// g_stock.c / neutral shops
bool G_IsItemShop(edict_t const *shop);
bool G_IsUnitShop(edict_t const *shop);
uint32_t G_UpdateShopItemStock(edict_t *shop);
bool G_ShopItemRequirementsSatisfied(gameClient_t *client, uint32_t item_id, string_t reason, uint32_t reason_size);
bool G_CanUseItemShop(gameClient_t *client, edict_t const *shop);
bool G_CanUseUnitShop(gameClient_t *client, edict_t const *shop);
float G_ShopActivationRadius(edict_t const *shop);
edict_t *G_FindShopPatron(gameClient_t *client, edict_t *shop);
edict_t *G_FindUnitShopPatron(gameClient_t *client, edict_t *shop);
void G_UpdateShopPatronEffect(gameClient_t *client);
uint8_t G_GetShopItemButtons(shopItemButtonsParams_t *params);
uint8_t G_GetShopUnitButtons(shopItemButtonsParams_t *params);
uint8_t G_GetShopButtons(shopItemButtonsParams_t *params);
void G_UpdateSelectedShopStock(gameClient_t *client);
bool G_ShopSellsItem(edict_t *shop, uint32_t item_id);
bool G_ShopSellsUnit(edict_t *shop, uint32_t unit_id);
bool G_ShopPurchaseItem(edict_t *clent, edict_t *shop, uint32_t item_id);
bool G_ShopPurchaseUnit(edict_t *clent, edict_t *shop, uint32_t unit_id);
cstring_t G_SelectHeroProperName(edict_t const *hero);
bool G_ShopPawnItem(shopPawnItemParams_t *params);

// g_destructable.c
void G_SetDestructableScriptBinding(bool enabled);
void G_ActivateScriptedDestructable(edict_t *ent,
                                    float x,
                                    float y,
                                    float z,
                                    float facing,
                                    float scale,
                                    uint32_t variation);
bool G_IsDestructable(edict_t const *ent);
void G_RestoreDestructableData(edict_t *ent);
bool G_DestructableIsAttackable(edict_t const *ent);
bool G_DestructableIsWalkable(edict_t const *ent);
bool G_DestructableCanBeAttackedBy(edict_t const *attacker, edict_t const *target);
bool G_DestructableAcceptsSmartAttack(edict_t const *attacker, edict_t const *target);
void G_InitializeDestructablePlacement(edict_t *ent, doodad_t const *placement);
bool G_DestructableApplyDamage(edict_t *ent, edict_t *attacker, float damage);
bool G_KillDestructable(edict_t *ent, edict_t *killer);
bool G_SetDestructableDeadState(edict_t *ent, bool process_death);
bool G_RemoveDestructable(edict_t *ent);
bool G_SetDestructableLife(edict_t *ent, float life);
bool G_RestoreDestructable(edict_t *ent, float life, bool birth);
uint32_t G_SelectDropItem(droppableItem_t const *entries, uint32_t count, uint32_t roll);
uint32_t G_SelectRandomTableItem(mapRandomItem_t const *entries, uint32_t count, uint32_t roll);
mapRandomItemTable_t const *G_FindRandomItemTable(uint32_t table_number);
void G_SpawnDestructableLoot(edict_t *ent);
void G_DestructableStartDeathAnimation(edict_t *ent);
void G_DestructableStartAliveAnimation(edict_t *ent, bool birth);

bool G_IsDoodad(edict_t const *ent);
void G_DoodadAnimationEnd(edict_t *ent);
bool G_DoodadSetAnimation(edict_t *ent, cstring_t anim_name, bool random_animation);
/* Area-animation selection request preserving center/radius and authored animation properties. */
typedef struct {
    float x, y, radius;
    uint32_t doodad_id;
    bool nearest_only, random_animation;
    cstring_t anim_name;
} doodadAnimationRadiusParams_t;
uint32_t G_SetDoodadAnimationRadius(doodadAnimationRadiusParams_t const *params);
uint32_t G_SetDoodadAnimationRect(box2_t const *rect, uint32_t doodad_id,
                               cstring_t anim_name, bool random_animation);
void tree_die(edict_t *ent, edict_t *attacker);

// ui_init
void UI_Init(void);

// globals
extern struct game_locals game;
extern struct game_export globals;
extern struct game_import gi;
extern struct level_locals level;

/* Sparse lifecycles use typed pools, attached by direct pointers or the component list.
 * Reads never allocate; owning transitions establish records explicitly. */
/* Most pools peak in the hundreds across the retail campaigns (measured with
 * G_PoolsReportPeaks). Map-placed destructables each own a persistent record
 * and peak near 5,000 (NightElf04, UndeadX01), so that pool is sized separately. */
#define DESTRUCTABLE_POOL_CAP 8192
#define LIFECYCLE_POOL_CAP 2048
void G_PoolsReset(void);
void G_PoolsReportPeaks(void);
void G_PoolsReleaseEdict(edict_t *ent);
void *G_GetComponent(edict_t const *ent, componentId_t id);
/* Restore and caller-owned test fixtures attach records they already hold;
 * gameplay attaches through the typed G_Add* entries. */
void G_AttachComponent(edict_t *ent, component_t *record, componentId_t id);
/* Detached zeroed storage for restore, which attaches only fully decoded records. */
void *G_AllocDetachedComponent(componentId_t id);
/* Per row: reads never allocate; G_Add* explicitly attaches and returns an existing
 * record unchanged; G_Free* unlinks and releases it, or does nothing when absent. */
#define G_COMPONENT_API(id, ID, member, Name, type, cap, fields) \
    static inline type *G_Get##Name(edict_t const *ent) { return G_GetComponent(ent, COMPONENT_##ID); } \
    type *G_Add##Name(edict_t *ent); \
    void G_Free##Name(edict_t *ent);
G_COMPONENTS(G_COMPONENT_API)
#undef G_COMPONENT_API
/* A queue item or building researches while its record names an upgrade; completed research frees the record. */
static inline bool G_UnitIsResearching(edict_t const *ent) { research_t const *r = G_GetResearch(ent); return r && r->upgrade; }
/* Queue membership and the awaiting-revival corpse are distinct states; both are read from any entity. */
static inline bool G_HeroIsReviving(edict_t const *ent) { revival_t const *r = G_GetRevival(ent); return r && r->reviving; }
static inline bool G_HeroAwaitsRevival(edict_t const *ent) { revival_t const *r = G_GetRevival(ent); return r && r->awaiting; }
unitState_t *G_AllocUnitState(void);
void G_FreeUnitState(edict_t *ent);
void G_InitUnitState(edict_t *ent);
unitSounds_t *G_AllocSounds(void);
void G_FreeSounds(edict_t *ent);
void G_InitSounds(edict_t *ent);
attackMissile_t *G_AllocMissile(void);
void G_FreeMissile(edict_t *ent);
void G_InitMissile(edict_t *ent);
inventory_t *G_AllocInventory(void);
void G_FreeInventory(edict_t *ent);
void G_InitInventory(edict_t *ent);
harvest_t *G_AllocHarvest(void);
void G_FreeHarvest(edict_t *ent);
void G_InitHarvest(edict_t *ent);
visibility_t *G_AllocVisibility(void);
void G_FreeVisibility(edict_t *ent);
void G_InitVisibility(edict_t *ent);
unitOrders_t *G_AllocOrders(void);
void G_FreeOrders(edict_t *ent);
void G_InitUnitOrders(edict_t *ent);
movement_t *G_AllocMovement(void);
void G_FreeMovement(edict_t *ent);
routeCache_t *G_AllocRoute(void);
void G_FreeRoute(edict_t *ent);
wander_t *G_AllocWander(void);
void G_FreeWander(edict_t *ent);
void G_BeginMovement(edict_t *ent);
extern struct edict_s *g_edicts;

/* Simulation clock reader. Spell-rank parameters named `level` shadow the global in
 * several skill functions, so clock reads go through this instead of `level.time`. */
static inline uint32_t G_Time(void) { return level.time; }

extern unitMeta_t const UnitsMetaData[];

#endif
