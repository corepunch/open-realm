#ifndef G_SC2_LOCAL_H
#define G_SC2_LOCAL_H

#include "common/common.h"
#include "server/game.h"
#include "server/routing.h"
#include "games/starcraft-2/common/sc2_map.h"
#include "games/warcraft-3/jass/jass_api.h"
#include "games/starcraft-2/game/galaxy/galaxy_host.h"
#include "games/starcraft-2/game/sc2_economy.h"
#include "games/starcraft-2/game/sc2_techtree.h"
#include "games/starcraft-2/game/sc2_harvest.h"
#include "games/starcraft-2/game/sc2_production.h"

#define SC2_MAX_CLIENTS 1
/* TRaynor01 alone places 2657 map objects; leave headroom above that for
 * cinematic/galaxy-spawned units (dropship, cargo, later Init0xUnits triggers)
 * so SC2_GalaxyCreateUnit never silently starves out of edicts. */
#define SC2_MAX_EDICTS  4096

/* Movement is simulation state, owned by g_sc2.c like WC3's edict movement fields. */
typedef struct {
    bool moving;
    bool mobile;
    bool flying;
    vec2_t target;
    routePath_t path;
    float speed, height;
    float height_start, height_target, height_elapsed, height_duration;
    animation_t const *anim;
    uint32_t animtime;
} sc2MoveState_t;

struct client_s {
    player_t ps;
    uint64_t hud_hash;
    uint32_t pending_order;
    sc2TechAction_t const *pending_action;
    uint32_t pending_producer;
    char command_card[64];
    bool minimap_signal;
};

/* Like WC3 g_local.h, the game owns the full edict and the server only sees the leading fields.
 * Per-unit simulation state lives here instead of in arrays indexed by edict number. */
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
    uint32_t combat_identity;
    box2_t areabounds;

    // keep above in sync with server.h
    sc2UnitState_t unit; /* vitals, flags, catalog links; Galaxy natives read it through sc2_galaxy_unit_state */
    sc2EconomyUnitState_t economy; /* owner-accounted supply; lifecycle follows the edict */
    bool economy_supply_provider_active;
    bool construction_complete;
    uint32_t attached_to;
    uint32_t attached_owner_identity;
    sc2HarvestState_t harvest; /* worker/resource loop state, owned by Harvest ability */
    sc2ProductionQueue_t *production;
    sc2MoveState_t move;
    struct { uint32_t kind, target, next_attack, revision; vec2_t origin, destination; bool returning;
             bool turreted;    /* weapon has CWeapon.TurretName; body faces movement, turret tracks target */
             float turret_angle; /* world-space turret heading (radians); matches s.angle when not attacking */
           } order;
};

extern struct game_import gi;
extern struct game_export globals;

/* Level-local state for the Galaxy VM and cinematic system. */
typedef struct {
    vec2_t origin;
    vec3_t angles;
    float distance, fov;
} sc2Camera_t;



typedef struct {
    jass_t *vm;
    bool   scriptsStarted;
    uint32_t selection_dirty; /* player bits whose selection a Galaxy script changed this frame */
    float  cinefade;       /* 0=clear … 1=fully black (written to client ps.cinefade) */
    bool   cinematic;      /* true while cinematic bars/overlay is active */
    struct {
        sc2Camera_t old, state;
        uint32_t start_time, end_time;
        uint8_t log_stage;
    } camera;
} sc2Level_t;

extern sc2Level_t sc2_level;

int          G_RegisterModel(cstring_t filename);
animation_t const *G_GetAnimation(uint32_t modelindex, cstring_t animname);
void         G_FreeModels(void);
#ifdef BZ_TESTS
bool         G_TestModelHasAnimations(uint32_t modelindex);
#endif

typedef enum { SC2_ORDER_NONE, SC2_ORDER_MOVE, SC2_ORDER_STOP, SC2_ORDER_HOLD, SC2_ORDER_PATROL, SC2_ORDER_ATTACK } sc2OrderKind_t;
bool SC2_CommandSupported(struct edict_s const *producer, cstring_t ability, cstring_t command);
bool SC2_CommandEnabled(edict_t const *unit, cstring_t abilcmd, sc2OrderKind_t *order_kind);
bool SC2_AttackCommandEnabled(edict_t const *unit);
void SC2_CommandButton(edict_t *client, cstring_t abilcmd);
void SC2_CommandCardButton(edict_t *client, uint32_t slot);
bool SC2_CommandPoint(edict_t *client, vec2_t const *point);
bool SC2_CommandTarget(edict_t *client, uint32_t target);
void SC2_RunOrders(edict_t *unit);
void SC2_CancelCommand(edict_t *client);
sc2TechAction_t const *SC2_PendingAction(edict_t const *client, uint32_t *producer_number);
void SC2_SetUnitAnimation(edict_t *unit, cstring_t name);
void SC2_OrderMove(edict_t *unit, vec2_t const *target);
void SC2_StopUnit(edict_t *unit);
void SC2_UpdateUnit(edict_t *unit);
edict_t *SC2_SelectedUnit(edict_t const *client);

void SC2_WeaponDamage(edict_t *unit, edict_t *target, sc2WeaponPresentation_t const *weapon);
void SC2_WeaponFire(edict_t *unit, edict_t *target, cstring_t weapon_link);
bool SC2_CombatRunEffect(edict_t *source, edict_t *target, edict_t *outer_target,
                         sc2WeaponCombatView_t const *view, cstring_t effect_id, uint32_t due_time);
bool SC2_WeaponCanTarget(edict_t const *unit, edict_t const *target,
                         sc2WeaponCombatView_t const *combat);
bool SC2_WeaponCanAcquire(edict_t const *unit, edict_t const *target,
                          sc2WeaponCombatView_t const *combat);
bool SC2_WeaponSlotCanTarget(edict_t const *unit,edict_t const *target,uint32_t slot,
                             sc2WeaponCombatView_t *combat);
bool SC2_WeaponSlotCanAcquire(edict_t const *unit,edict_t const *target,uint32_t slot,
                              sc2WeaponCombatView_t *combat);
bool SC2_CombatBehaviorSet(edict_t *unit,cstring_t behavior_id,bool enabled);
bool SC2_CombatBehaviorCanApply(edict_t const *unit,cstring_t behavior_id);
void SC2_CombatOrderChanged(edict_t *unit);
uint32_t SC2_CombatAssignIdentity(edict_t *unit);
bool SC2_AbilityToggleCommandSupported(edict_t const *unit,cstring_t ability_id,cstring_t command);
bool SC2_AbilityToggleCommandEnabled(edict_t const *unit,cstring_t ability_id,cstring_t command);
bool SC2_AbilityToggleCommand(edict_t *unit,cstring_t ability_id,cstring_t command);
bool SC2_WeaponSlotEnabled(edict_t const *unit, uint32_t slot);
void SC2_CombatTick(void);
void SC2_CombatReset(void);
uint32_t SC2_CombatProjectileCount(void);
#ifdef BZ_TESTS
typedef struct { uint32_t count,source,target,source_identity,target_identity,first_due,due; char effect_id[64]; } sc2CombatImpactObservation_t;
typedef struct { uint32_t projectile,source,target,launch,due; char ammo_unit[64]; } sc2CombatProjectileObservation_t;
typedef struct {
    uint32_t source,source_identity,target,target_identity,launch,due;
    bool physical_projectile;
    char impact_effect[64],finish_effect[64];
} sc2CombatPendingObservation_t;
uint32_t SC2_CombatTestImpactCount(void);
bool SC2_CombatTestLastImpact(sc2CombatImpactObservation_t *out);
uint32_t SC2_CombatTestLaunchCount(void);
uint32_t SC2_CombatTestProjectileCount(void);
bool SC2_CombatTestProjectileAt(uint32_t index,sc2CombatProjectileObservation_t *out);
uint32_t SC2_CombatTestPendingCount(void);
bool SC2_CombatTestPendingAt(uint32_t index,sc2CombatPendingObservation_t *out);
#endif
bool SC2_ProductionIsBuilding(edict_t const *unit);
bool SC2_ProductionTransformUnit(edict_t *unit,cstring_t new_type);
void SC2_UnitRemove(void *unit);
edict_t *SC2_ProductionCreateUnit(cstring_t unit_type, int player, float x, float y,
                                  float angle, float reserved_supply,
                                  bool account_supply_made);

/* HUD declarations are in hud/hud.h; include that separately in .c files. */
#endif
