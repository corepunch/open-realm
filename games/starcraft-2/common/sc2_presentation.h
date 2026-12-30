#ifndef SC2_PRESENTATION_H
#define SC2_PRESENTATION_H

#include "sc2_combat.h"
#include "sc2_tech_tree.h"

/* Stable Galaxy UserData field type IDs as returned by UserDataFieldType. */
typedef enum {
    SC2_USERDATA_ABILCMD,
    SC2_USERDATA_ACTOR,
    SC2_USERDATA_COLOR,
    SC2_USERDATA_COMPARE,
    SC2_USERDATA_FIXED,
    SC2_USERDATA_GAMELINK,
    SC2_USERDATA_IMAGE,
    SC2_USERDATA_INT,
    SC2_USERDATA_MODEL,
    SC2_USERDATA_MOVIE,
    SC2_USERDATA_SOUND,
    SC2_USERDATA_STRING,
    SC2_USERDATA_TEXT,
    SC2_USERDATA_UNIT,
    SC2_USERDATA_UPGRADE,
    SC2_USERDATA_USER,
    SC2_USERDATA_TYPE_COUNT
} sc2UserDataTypeId_t;

#define SC2_COMMAND_SLOTS 15 // native CommandPanel is three rows of five
#define SC2_COMBAT_GRAPH_NODES 32
#define SC2_COMBAT_PERIODS 32
#define SC2_COMBAT_BEHAVIOR_WEAPONS 8
#define SC2_COMBAT_MOVERS 4

typedef struct {
    char face[64], type[32], abilcmd[128], submenu[64];
    uint32_t row, column, index;
    bool removed, row_present, column_present;
} sc2CardButton_t;

typedef struct {
    char id[64], parent[64], icon[256], name[128], tooltip[128], hotkey[128];
} sc2ButtonFace_t;

typedef struct {
    char name[128], icon[256], wireframe[256], portrait[256], portrait_image[256];
    float armor, shield_armor;
    sc2CardButton_t cards[SC2_COMMAND_SLOTS];
} sc2UnitPresentation_t;

typedef struct {
    char id[64], parent[64], effect[64], display_effect[64], target_filters[256], icon[256];
    char marker_link[64];
    float range, minimum_range, period, damage, splash;
    uint64_t target_required, target_excluded;
    char acquire_filters[256];
    uint64_t acquire_required, acquire_excluded;
    bool disabled, continuous_scan, require_enabled_attack_ability;
    bool effect_authored;
    bool marker_present, marker_link_present, marker_invalid;
    uint32_t marker_match_flags, marker_match_mask;
    uint8_t options_mask;
    sc2DamageEffect_t effects[SC2_DAMAGE_EFFECTS];
    uint8_t effect_count;
} sc2WeaponPresentation_t;

enum { SC2_COMBAT_DAMAGE=1, SC2_COMBAT_SET, SC2_COMBAT_PERSISTENT,
       SC2_COMBAT_LAUNCH_MISSILE, SC2_COMBAT_SWITCH, SC2_COMBAT_ENUM_AREA,
       SC2_COMBAT_USE_MAGAZINE, SC2_COMBAT_APPLY_BEHAVIOR, SC2_COMBAT_REMOVE_BEHAVIOR,
       SC2_COMBAT_RELEASE_MAGAZINE, SC2_COMBAT_MODIFY_UNIT, SC2_COMBAT_CREATE_UNIT,
       SC2_COMBAT_TRANSFER_BEHAVIOR, SC2_COMBAT_ISSUE_ORDER, SC2_COMBAT_DESTROY_PERSISTENT,
       SC2_COMBAT_UNSUPPORTED, SC2_COMBAT_KIND_COUNT };
enum { SC2_COMBAT_LINK_CHILD=1, SC2_COMBAT_LINK_INITIAL, SC2_COMBAT_LINK_PERIODIC,
       SC2_COMBAT_LINK_LAUNCH, SC2_COMBAT_LINK_IMPACT, SC2_COMBAT_LINK_SWITCH_CASE,
       SC2_COMBAT_LINK_SWITCH_DEFAULT, SC2_COMBAT_LINK_AREA, SC2_COMBAT_LINK_EXPIRE,
       SC2_COMBAT_LINK_FINAL, SC2_COMBAT_LINK_AMMO_EFFECT, SC2_COMBAT_LINK_TARGET_LOCATION,
       SC2_COMBAT_LINK_VALIDATOR, SC2_COMBAT_LINK_SPAWN_EFFECT, SC2_COMBAT_LINK_TRANSFER_LAUNCH,
       SC2_COMBAT_LINK_ORDER_EFFECT };
enum { SC2_COMBAT_PREDICATE_NONE, SC2_COMBAT_PREDICATE_FILTERS,
       SC2_COMBAT_PREDICATE_RADIUS, SC2_COMBAT_PREDICATE_UNIT_TYPE,
       SC2_COMBAT_PREDICATE_BEHAVIOR_COUNT, SC2_COMBAT_PREDICATE_PLAYER_REQUIREMENT,
       SC2_COMBAT_PREDICATE_MARKER_COUNT, SC2_COMBAT_PREDICATE_LOCATION_RANGE,
       SC2_COMBAT_PREDICATE_CLIFF_LEVEL, SC2_COMBAT_PREDICATE_VITAL,
       SC2_COMBAT_PREDICATE_COMBINE, SC2_COMBAT_PREDICATE_MISSILE_ACTIVE,
       SC2_COMBAT_PREDICATE_BEHAVIOR_STATE, SC2_COMBAT_PREDICATE_WEAPON_RANGE };
enum { SC2_COMBAT_SCOPE_SOURCE=1, SC2_COMBAT_SCOPE_TARGET=2 };
enum { SC2_COMBAT_MODIFY_HIDE=1u, SC2_COMBAT_MODIFY_NULLIFY_MISSILE=2u };
enum { SC2_COMBAT_MARKER_MATCH_LINK=1u, SC2_COMBAT_MARKER_MATCH_ID=2u };
enum { SC2_COMBAT_CREATE_BIRTH=1u, SC2_COMBAT_CREATE_DROPOFF=2u, SC2_COMBAT_CREATE_OFFSET_BY_RADIUS=4u,
       SC2_COMBAT_CREATE_PLACEMENT=8u, SC2_COMBAT_CREATE_PROVIDE_FOOD=16u, SC2_COMBAT_CREATE_TECH_COMPLETE=32u,
       SC2_COMBAT_CREATE_USE_FOOD=64u, SC2_COMBAT_CREATE_NORMALIZE_SPAWN_OFFSET=128u,
       SC2_COMBAT_CREATE_SET_FACING=256u };
enum { SC2_COMBAT_PREDICATE_AND=1, SC2_COMBAT_PREDICATE_OR=2, SC2_COMBAT_PREDICATE_NOT=3 };
enum { SC2_COMBAT_VITAL_VALUE_DEFAULT, SC2_COMBAT_VITAL_VALUE_FRACTION };
enum { SC2_COMBAT_UNIT_TYPE_EXACT, SC2_COMBAT_UNIT_TYPE_SELECT_ALIAS };
enum { SC2_COMBAT_SEARCH_OFFSET_BY_UNIT_RADIUS=1u, SC2_COMBAT_SEARCH_EXTEND_BY_UNIT_RADIUS=2u,
       SC2_COMBAT_SEARCH_CALL_FOR_HELP=4u, SC2_COMBAT_SEARCH_EXCLUDE_CENTER=8u,
       SC2_COMBAT_SEARCH_EXCLUDE_OUTER_TARGET=16u, SC2_COMBAT_SEARCH_OFFSET_AREA_BY_ANGLE=32u };
enum { SC2_COMBAT_MOVER_NONE, SC2_COMBAT_MOVER_GUIDED, SC2_COMBAT_MOVER_BALLISTIC };
enum { SC2_BEHAVIOR_STATE_BENIGN=1u, SC2_BEHAVIOR_STATE_PASSIVE=2u,
       SC2_BEHAVIOR_STATE_CLOAK=4u, SC2_BEHAVIOR_STATE_SUPPRESS_ENERGY=8u };
/* Validator order is preserved; phases retain their separate authored arrays. */
enum { SC2_BEHAVIOR_VALIDATOR_ACTIVE=0, SC2_BEHAVIOR_VALIDATOR_APPLY=1,
       SC2_BEHAVIOR_VALIDATOR_REMOVE=2, SC2_BEHAVIOR_VALIDATOR_DISABLE=3 };
enum { SC2_MAGAZINE_LOCATION_NONE, SC2_MAGAZINE_LOCATION_UNIT, SC2_MAGAZINE_LOCATION_POINT };
enum { SC2_COMBAT_LOCATION_NONE, SC2_COMBAT_LOCATION_SOURCE_UNIT, SC2_COMBAT_LOCATION_CASTER_UNIT,
       SC2_COMBAT_LOCATION_SOURCE_UNIT_OR_POINT, SC2_COMBAT_LOCATION_CASTER_UNIT_OR_POINT,
       SC2_COMBAT_LOCATION_SOURCE_POINT, SC2_COMBAT_LOCATION_TARGET_POINT,
       SC2_COMBAT_LOCATION_TARGET_UNIT, SC2_COMBAT_LOCATION_TARGET_UNIT_OR_POINT,
       SC2_COMBAT_LOCATION_CASTER_POINT, SC2_COMBAT_LOCATION_ORIGIN_POINT };
enum { SC2_COMBAT_TIME_SCALE_GLOBAL=1, SC2_COMBAT_TIME_SCALE_CASTER=2 };
typedef struct { char id[64], validator[64]; float time, radius, arc; uint32_t max_count; uint8_t role, index, flags, property_mask; int16_t predicate_index; } sc2CombatEffectLink_t;
typedef struct {
    uint8_t kind, compare, scope, other_scope, unit_type_mode, location, vital_value_type;
    float value, value2;
    char unit_type[32];
    char reference[64];
    char other_effect[64];
    uint64_t required, excluded;
    uint8_t other_location;
    uint8_t child_count, child_mask, combine_op;
    bool find, find_present, negate;
} sc2CombatPredicate_t;
typedef struct {
    char link[64];
    float if_range_lte, speed, flight_time, gravity;
    uint8_t driver;
    bool if_range_lte_present;
} sc2CombatMoverChoice_t;
typedef struct {
    char id[64];
    uint8_t kind;
    bool channeled;
    bool persist_until_destroyed, persist_until_destroyed_present;
    uint8_t link_count;
    uint32_t period_count;
    uint8_t periods_count, periodic_offset_count;
    float duration, speed, flight_time, gravity, initial_delay, expire_delay;
    uint8_t mover_driver;
    uint8_t launch_location, impact_location, target_location, min_count_error;
    uint8_t which_location, time_scale_source;
    char periodic_validator[64];
    uint8_t weapon_filter_slot_mask;
    sc2CombatPredicate_t periodic_predicate;
    int8_t periodic_predicate_index;
    bool periodic_validator_supported, effect_failure, impact_optional;
    bool effect_predicate_supported;
    bool effect_predicate_weapon_filters;
    bool effect_predicate_search_filters;
    bool search_filters_present;
    bool validate_weapon, validate_weapon_present;
    int8_t effect_predicate_index;
    char ammo_unit[64], mover[64];
    sc2CombatMoverChoice_t movers[SC2_COMBAT_MOVERS];
    uint8_t mover_count;
    bool ammo_unit_present, ammo_unit_generated;
    char behavior_id[64];
    uint8_t behavior_scope;
    char ability_id[64];
    uint8_t transfer_launch_scope, transfer_impact_scope, order_unit_scope, order_target_location;
    char spawn_unit[64];
    char destroy_effect[64];
    float spawn_range;
    uint32_t spawn_count;
    uint32_t destroy_count;
    uint8_t destroy_owner_scope, destroy_location;
    bool destroy_count_present;
    uint32_t create_flags;
    uint32_t modify_flags, marker_match_flags;
    char marker_link[64], vital[16];
    float vital_change;
    bool vital_change_present;
    float periods[SC2_COMBAT_PERIODS];
    float initial_offset[3], periodic_offsets[SC2_COMBAT_PERIODS][3];
    uint64_t primary_required, primary_excluded;
    uint64_t source_required, source_excluded;
    uint64_t search_required, search_excluded;
    uint8_t search_flags;
    uint32_t max_count;
    sc2CombatPredicate_t predicates[SC2_DAMAGE_EFFECTS];
    uint8_t predicate_count;
    sc2RadiusTest_t radius_tests[SC2_DAMAGE_VALIDATORS];
    uint8_t radius_test_count;
    sc2CombatEffectLink_t links[SC2_DAMAGE_EFFECTS];
    sc2DamageEffect_t damage;
} sc2CombatEffect_t;
typedef struct {
    sc2WeaponPresentation_t weapon;
    sc2CombatEffect_t const *effects; /* cache-owned; valid until SC2_MapLoad */
    uint32_t effect_count;
    bool weapon_context_used;
    char failed_effect[64], failed_validator[64];
} sc2WeaponCombatView_t;
typedef struct {
    char effect_id[64], validator_id[64];
} sc2CombatGraphDiagnostic_t;

typedef struct {
    char ability[64], ammo_unit[64];
    char manage[32], death_effect[64], release_effect[64], charge_ability[64];
    uint8_t index;
    uint8_t charge_location;
    uint16_t count_start, count_max;
    float build_time;
    char requirements[8][64];
    uint8_t requirement_count, flags_present;
    bool external, auto_build, auto_build_on, leash_retarget;
} sc2UnitMagazine_t;
typedef struct {
    char link[64], periodic_effect[64], initial_effect[64], final_effect[64], expire_effect[64];
    char validators[8][64], requirements[8][64], weapon_enable[SC2_COMBAT_BEHAVIOR_WEAPONS][64], weapon_disable[SC2_COMBAT_BEHAVIOR_WEAPONS][64];
    sc2CombatPredicate_t predicates[8];
    uint8_t validator_count, validator_phase[8], predicate_count, validator_predicate_index[8], requirement_count, weapon_enable_count, weapon_disable_count;
    uint8_t state_flags;
    float period, duration, energy_rate; /* energy_rate is authored additive energy per second */
    uint16_t max_stack_count;
    bool hidden, validators_supported, energy_rate_present, max_stack_count_present;
} sc2UnitBehaviorRuntime_t;
typedef struct {
    char behaviors[8][64];
    char on_requirements[8][64], off_requirements[8][64];
    uint8_t behavior_count, on_requirement_count, off_requirement_count;
    float energy_cost;
    bool toggle, toggle_present, energy_cost_present;
} sc2AbilityBehavior_t;

bool SC2_MapUnitPresentation(cstring_t type, sc2UnitPresentation_t *out);
/* Lightweight combat defense lookup; resolve once during unit construction and cache. */
bool SC2_MapUnitDefense(cstring_t type, float *armor, float *shield_armor);
bool SC2_MapDamageMinimum(float *out);
/* card_id is empty for the default card, or the CardId used by a SubmenuCardId button. */
sc2TechLookupStatus_t SC2_MapUnitCard(cstring_t type, cstring_t card_id,
                                      sc2CardButton_t slots[SC2_COMMAND_SLOTS]);
/* Resolves the full effective card array, retaining multiple entries at one physical position.
 * Pass entries=NULL/capacity=0 to query count; returned indices are effective array indices. */
sc2TechLookupStatus_t SC2_MapUnitCardEntries(cstring_t type, cstring_t card_id,
                                              sc2CardButton_t *entries, uint32_t capacity,
                                              uint32_t *count);
/* Read-only cached span for HUD and dispatch; entries live until the next SC2_MapLoad. */
sc2TechLookupStatus_t SC2_MapUnitCardView(cstring_t type, cstring_t card_id,
                                           sc2CardButton_t const **entries, uint32_t *count);
bool SC2_MapButtonFace(cstring_t face, sc2ButtonFace_t *out);
bool SC2_MapWeaponPresentation(cstring_t link, sc2WeaponPresentation_t *out);
bool SC2_MapWeaponFields(cstring_t link, sc2WeaponPresentation_t *out);
bool SC2_MapWeaponCombat(cstring_t link, sc2WeaponCombatView_t *out);
bool SC2_MapWeaponDefinitionExists(cstring_t link);
/* Authored CAbil class, for example "CAbilAttack"; NULL when the link is absent. */
cstring_t SC2_MapAbilityClass(cstring_t link);
/* Effective CAbilBehavior data. Runtime tracks the authored On/Off command state. */
bool SC2_MapAbilityBehavior(cstring_t link, sc2AbilityBehavior_t *out);
cstring_t SC2_MapCatalogProfile(void);
cstring_t SC2_MapCatalogRoot(uint32_t index);
typedef void (*sc2MapLayoutIncludeFn)(cstring_t path, void *context);
void SC2_MapCatalogLayoutIncludes(cstring_t descriptor, sc2MapLayoutIncludeFn visit, void *context);
/* UserData CUser catalog queries. Mutable authored fields live until SC2_MapLoad. */
uint32_t SC2_MapUserDataInstanceCount(cstring_t type);
cstring_t SC2_MapUserDataInstance(cstring_t type,uint32_t index);
bool SC2_MapUserDataInstanceExists(cstring_t type,cstring_t instance);
bool SC2_MapUserDataResolveDefaultReference(cstring_t type,cstring_t instance);
uint32_t SC2_MapUserDataFieldCount(cstring_t type);
cstring_t SC2_MapUserDataField(cstring_t type,uint32_t index);
int32_t SC2_MapUserDataFieldType(cstring_t type,cstring_t field);
uint32_t SC2_MapUserDataFieldValueCount(cstring_t type,cstring_t field);
bool SC2_MapUserDataFieldModifiable(cstring_t type,cstring_t field);
bool SC2_MapUserDataGet(cstring_t type,cstring_t instance,cstring_t field,uint32_t index,string_t out,uint32_t out_size);
bool SC2_MapUserDataSet(cstring_t type,cstring_t instance,cstring_t field,uint32_t index,cstring_t value);
bool SC2_MapUserDataReset(cstring_t type,cstring_t instance,cstring_t field,int32_t index);
bool SC2_MapUserDataResetAll(void);
/* Query count with out=NULL/capacity=0; rows are immutable until SC2_MapLoad. */
uint32_t SC2_MapUnitMagazines(cstring_t type, sc2UnitMagazine_t *out, uint32_t capacity);
uint32_t SC2_MapUnitBehaviorRuntime(cstring_t type, sc2UnitBehaviorRuntime_t *out, uint32_t capacity);
bool SC2_MapCombatEffectGraph(cstring_t root_id, sc2CombatEffect_t const **effects, uint32_t *count);
bool SC2_MapCombatEffectGraphForWeapon(cstring_t root_id, cstring_t weapon_id, sc2WeaponCombatView_t *out);
sc2UnitBehaviorRuntime_t const *SC2_MapBehaviorRuntime(cstring_t link);
#endif
