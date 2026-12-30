#include "sc2_map.h"
#include "sc2_utils.h"
#include "common/mpq.h"
#include "common/tinyxml.h"
#include <ctype.h>
#include <stddef.h>
#include <stdlib.h>
#include <strings.h>

#define SC2_MAX_CATALOG_MODELS       12288 // 10,721 distinct models in five retail layers; 14.6% headroom.
#define SC2_MAX_CATALOG_ACTORS       8192
#define SC2_MAX_CATALOG_UNITS        8192
#define SC2_MAX_CATALOG_LINKS        16384 // CUnit array elements; stock Core+Liberty+campaign stay well under this
#define SC2_MAX_UNIT_LINK_ENTRIES    64 // array elements in one CUnit node; stock Liberty maximum is 24
#define SC2_MAX_CATALOG_FOOTPRINTS   1024
#define SC2_MAX_CATALOG_TERRAIN_TEX  512
#define SC2_MAX_CATALOG_CLIFFS       256
#define SC2_MAX_CATALOG_TILES        512 // entries; covers dependency and map-local CTile catalogs
#define SC2_MAX_CATALOG_SOUNDS       16384 // 13,163 distinct retail CSounds; 24.5% headroom.
#define SC2_HARD_TILE_HEADER_SIZE    28 // bytes; HRDT v102 header through block count
#define SC2_HARD_TILE_RECORD_SIZE    58 // bytes; center, normal, endpoints, width/depth and flags
#define SC2_HARD_TILE_NAME_PREFIX    3 // bytes; separator uint16_t followed by a zero byte
#define SC2_HARD_TILE_NAME_SUFFIX    4 // bytes; unknown uint32_t after the terminated CTile ID
#define SC2_MAX_CATALOG_PARENT_DEPTH 8
#define SC2_MAX_CATALOG_INCLUDE_DEPTH 8
#define SC2_ARRAY_LEN(x)             ((uint32_t)(sizeof(x) / sizeof((x)[0])))
#define SC2_XML_STRING_FIELD(name, field) { name, offsetof(sc2MapObject_t, field), SC2_XML_FIELD_STRING, sizeof(((sc2MapObject_t *)0)->field) }
#define SC2_XML_FIELD(name, field, type)  { name, offsetof(sc2MapObject_t, field), type, 0 }
#define SC2_STRUCT_XML_STRING_FIELD(struct_type, name, field) { name, offsetof(struct_type, field), SC2_XML_FIELD_STRING, sizeof(((struct_type *)0)->field) }
#define SC2_STRUCT_XML_FIELD(struct_type, name, field, field_type) { name, offsetof(struct_type, field), field_type, 0 }
#define SC2_TERRAIN_XML_STRING_FIELD(name, field) { name, offsetof(sc2MapTerrain_t, field), SC2_XML_FIELD_STRING, sizeof(((sc2MapTerrain_t *)0)->field) }
#define SC2_TERRAIN_XML_FIELD(name, field, type)  { name, offsetof(sc2MapTerrain_t, field), type, 0 }
#define SC2_LIGHTING_XML_FIELD(name, field, type) { name, offsetof(sc2MapLighting_t, field), type, 0 }
#define SC2_DIRECTIONAL_LIGHT_XML_FIELD(name, field, type) { name, offsetof(sc2DirectionalLight_t, field), type, 0 }

#include "sc2_userdata.h"
#include "sc2_catalog_query_build.h"

typedef struct {
    handle_t archive;
    handle_t archive_data;
    char   base[MAX_PATHLEN];
} sc2MapSource_t;

typedef struct {
    char id[64];
    char parent[64];
    char race[64], prefix[64], coop[64], base_key[64], name[64];
    char path[256], image[256];
    int variants; /* -1 inherits; zero selects the unsuffixed model. */
    uint8_t token_mask;
} sc2CatalogModel_t;
enum { SC2_MODEL_TOKEN_RACE = 1, SC2_MODEL_TOKEN_PREFIX = 2, SC2_MODEL_TOKEN_COOP = 4,
       SC2_MODEL_TOKEN_BASE_KEY = 8, SC2_MODEL_TOKEN_NAME = 16 };

typedef struct {
    char id[64];
    char model[64];
    char footprint[64];
    char parent[64], unit_name[64], portrait[64], icon[256], wireframe[256];
    bool has_model, has_footprint;
} sc2CatalogActor_t;

typedef struct {
    char id[64];
    char actor[64];
    char select_alias[64];
    char footprint[64];
    char mover[64];
    uint8_t string_mask;
    uint32_t flags;
    char parent[64];
    float properties[24]; uint32_t property_mask;
    bool has_radius, has_height;
    float radius, height;
    uint32_t first_card, last_card;
    char name[128];
    char resource_type[32], resource_state[32];
    float mineral_cost, vespene_cost, build_time;
    uint32_t economy_mask, resource_dropoff_present_mask, resource_dropoff_mask;
    bool built_on_present;
    uint32_t built_on_count;
    char built_on[SC2_TECH_BUILT_ON_MAX][SC2_TECH_ID_LEN];
    uint8_t source_root_index;
    uint32_t tech_action_first,tech_action_count;
    bool tech_actions_ready;
    bool tech_queue_capacity_resolved,tech_queue_capacity_present;
    uint32_t tech_queue_capacity;
    float armor, shield_armor;
    bool has_armor, has_shield_armor;
    uint32_t first_link, last_link; /* 1-based into sc2Catalog_t.links, in load order; 0 = none */
    uint64_t target_flags, target_mask;
    uint64_t galaxy_flag_values[2], galaxy_flag_mask[2];
    uint16_t galaxy_attribute_values, galaxy_attribute_mask;
} sc2CatalogUnit_t;

enum {
    SC2_UNIT_STRING_ACTOR = 1u << 0,
    SC2_UNIT_STRING_FOOTPRINT = 1u << 1,
    SC2_UNIT_STRING_MOVER = 1u << 2,
    SC2_UNIT_STRING_SELECT_ALIAS = 1u << 3,
};

/* One AbilArray/WeaponArray/BehaviorArray element. index<0 appends to the inherited array. */
typedef struct {
    char link[SC2_LINK_LEN], turret[SC2_LINK_LEN];
    bool has_turret, disabled, has_disabled;
    uint32_t next;
    int8_t index;
    uint8_t kind;
    bool removed;
} sc2CatalogLink_t;

typedef struct {
    char name[64];
    char model[256];
    char footprint[64];
    char mover[64];
    float radius;
    float footprint_width;
    float footprint_height;
    float footprint_radius;
    float move_height;
    uint32_t unit_flags, variation;
    float unit_properties[24];
} sc2ResolvedObjectModel_t;

typedef struct {
    char id[64];
    float width;
    float height;
    float radius;
} sc2CatalogFootprint_t;

typedef struct {
    char id[64];
    char diffuse[256];
    char normal[256];
} sc2CatalogTerrainTex_t;

typedef struct {
    char id[64];
    char mesh[64];
} sc2CatalogCliff_t;

typedef struct {
    char id[64];
    char model[256];
} sc2CatalogTile_t;

typedef struct {
    char id[96];
    char parent[96];
    char path[256];
} sc2CatalogSound_t;

typedef struct sc2_convtext {
    struct sc2_convtext *next;
    char id[64], text[256];
} sc2Convtext_t;

typedef struct sc2_convvalue {
    struct sc2_convvalue *next;
    char id[64], value[64];
} sc2Convvalue_t;

typedef struct sc2_convitem {
    struct sc2_convitem *next;
    char kind, id[64], value[128], ability[64], command[16];
} sc2Convitem_t;

static struct { cstring_t tag; char kind; } const sc2_conv_item_kinds[] = {
    { "InfoModel", 'M' },
    { "InfoUpgrade", 'U' },
    { "InfoAbilCmd", 'A' },
};



typedef struct sc2_conversation {
    struct sc2_conversation *next;
    sc2Convtext_t *text;
    sc2Convvalue_t *values;
    sc2Convitem_t *items;
    char id[128], group[64], parent[64], name[256], image[256], movie[256], edge[32], attach[64];
    int catalog_index;
} sc2Conversation_t;

typedef struct sc2_conversation_group {
    struct sc2_conversation_group *next;
    char id[64], parent[64];
    sc2Conversation_t **ordered;
    uint32_t ordered_count;
    bool ordered_ready;
} sc2ConversationGroup_t;


typedef struct { sc2CardButton_t button; char card_id[64]; uint32_t next; bool index_present; } sc2CatalogCard_t;
typedef struct sc2ResolvedCardView {
    struct sc2ResolvedCardView *next;
    uint32_t unit_index,count;
    char card_id[64];
    sc2CardButton_t buttons[];
} sc2ResolvedCardView_t;
enum { SC2_EFFECT_DAMAGE=1, SC2_EFFECT_SET };
enum { SC2_EF_AMOUNT=1, SC2_EF_FILTER=2, SC2_EF_OFFSET=4, SC2_EF_EXCLUDE=8, SC2_EF_EXCLUDE_OUTER=16,
       SC2_EF_KILL=32, SC2_EF_NO_KILL_CREDIT=64, SC2_EF_ARMOR_REDUCTION=128 };
typedef struct {
    char id[64], parent[64];
    char children[SC2_DAMAGE_EFFECTS][64], validators[SC2_DAMAGE_VALIDATORS][64];
    sc2DamageEffect_t damage;
    char filters[256];
    uint32_t fields, area_mask, child_mask, validator_mask;
    uint16_t attribute_bonus_mask, attribute_bonus_removed_mask;
    uint8_t kind, area_fields[SC2_DAMAGE_AREAS];
    bool invalid;
} sc2CatalogDamage_t;
typedef struct {
    char id[64], class_name[48], field[64], compare[16], type[32], which[32], other_which[32];
    char parent[64], filters[256], unit_type[32], reference[64], location[32], other_location[32], other_effect[64], children[SC2_DAMAGE_EFFECTS][64];
    float value;
    uint16_t fields;
    uint8_t child_count;
    bool supported, filter_validator, find, find_present, negate;
} sc2CatalogValidator_t;
typedef struct { sc2CombatEffect_t value; char parent[64],invalid_field[32]; uint32_t fields,periods_mask,offsets_mask,create_flags_mask,mover_present_mask,mover_removed_mask; uint8_t modify_flags_mask,modify_fields,weapon_filter_slot_mask; bool invalid,effect_failure_present,validate_weapon_present,validators_present,marker_present,vital_present,spawn_effect_present,spawn_unit_present,spawn_range_present,spawn_count_present,destroy_effect_present,destroy_count_present,destroy_owner_present,destroy_location_present,transfer_launch_present,transfer_impact_present,order_ability_present,order_target_present,order_unit_present,persist_until_destroyed_present; } sc2CatalogCombat_t;
typedef struct { char id[64],parent[64],class_name[32]; float max_speed,acceleration,flight_time,gravity; uint8_t fields,driver; } sc2CatalogMover_t;
typedef struct sc2CombatViewCache { struct sc2CombatViewCache *next; char weapon_id[64],context_weapon_id[64]; sc2CombatGraphDiagnostic_t *diagnostic; uint32_t count; bool valid,is_effect_graph,weapon_context_used; sc2WeaponPresentation_t weapon; sc2CombatEffect_t effects[]; } sc2CombatViewCache_t;
typedef struct { sc2TechResourceBehavior_t value; char parent[SC2_TECH_ID_LEN]; uint8_t source_root_index; } sc2CatalogResourceBehavior_t;
typedef struct { sc2TechHarvestInfo_t value; char parent[SC2_TECH_ID_LEN]; uint32_t present_mask; uint8_t source_root_index; } sc2CatalogHarvest_t;
typedef struct { sc2TechRequirement_t value; uint32_t node_name; } sc2CatalogRequirement_t;
typedef struct { sc2TechReqNode_t value; uint32_t name,child_names[8]; uint8_t child_count,child_mask; bool child_overflow; } sc2CatalogReqNode_t;
typedef struct { char id[SC2_TECH_ID_LEN],parent[SC2_TECH_ID_LEN]; uint32_t max_level,value_mask; uint8_t source_root_index; } sc2CatalogUpgrade_t;
typedef struct { char id[SC2_TECH_ID_LEN],parent[SC2_TECH_ID_LEN],class_name[SC2_TECH_SLOT_LEN],morph_unit_id[SC2_TECH_ID_LEN],activity[SC2_TECH_SLOT_LEN],requirements[8][SC2_TECH_ID_LEN]; uint32_t fields,queue_capacity; uint8_t source_root_index,requirement_count; bool peon_maintained,peon_hide,peon_kill_finish,kill_on_cancel,kill_on_finish,external,requirement_overflow,toggle,toggle_present,energy_cost_present; float refund_minerals,refund_vespene,energy_cost; } sc2CatalogAbility_t;
typedef struct { uint32_t ability_index; char behavior[SC2_TECH_ID_LEN]; } sc2CatalogAbilityBehavior_t;
typedef struct { uint32_t ability_index; char slot[SC2_TECH_SLOT_LEN],button_id[SC2_TECH_ID_LEN],button_state[SC2_TECH_SLOT_LEN],requirements[8][SC2_TECH_ID_LEN],outputs[4][SC2_TECH_ID_LEN],upgrade_id[SC2_TECH_ID_LEN],manage[32],death_effect[64],release_effect[64],charge_ability[64]; uint8_t requirement_count,output_count,source_root_index,magazine_flags,charge_location; uint32_t fields,quantity_mask; uint16_t count_start,count_max; float mineral_cost,vespene_cost,duration; uint32_t quantity[4]; bool removed,requirement_overflow,output_overflow,external,auto_build,auto_build_on,leash_retarget; } sc2CatalogAbilityInfo_t;
typedef struct { uint32_t ability_index; char slot[SC2_TECH_SLOT_LEN],button_id[SC2_TECH_ID_LEN],button_state[SC2_TECH_SLOT_LEN],requirements[8][SC2_TECH_ID_LEN]; uint8_t requirement_count,source_root_index; uint32_t fields; bool removed,requirement_overflow; } sc2CatalogAbilityCommand_t;
typedef struct { char type[64], instance[128]; } sc2ResolvedDefaultUserRef_t;
typedef struct { char id[64],parent[64],class_name[32],periodic_effect[64],initial_effect[64],final_effect[64],expire_effect[64],validators[8][64],requirements[8][64],weapon_enable[SC2_COMBAT_BEHAVIOR_WEAPONS][64],weapon_disable[SC2_COMBAT_BEHAVIOR_WEAPONS][64]; float period,duration,energy_rate; uint16_t max_stack_count; uint32_t fields; uint8_t validator_count,validator_phase[8],requirement_count,weapon_enable_count,weapon_disable_count,state_flags,state_flags_mask; bool hidden,energy_rate_present,validator_overflow,max_stack_count_invalid; } sc2CatalogBehavior_t;
typedef struct sc2BehaviorRuntimeCache { struct sc2BehaviorRuntimeCache *next; sc2UnitBehaviorRuntime_t value; } sc2BehaviorRuntimeCache_t;
typedef struct { char class_name[SC2_TECH_SLOT_LEN],slot[SC2_TECH_SLOT_LEN]; uint32_t command_index; } sc2CatalogAbilitySlot_t;
typedef struct {
    uint32_t cards_count, buttons_count, weapons_count, damage_count;
    float damage_minimum;
    bool damage_minimum_present, damage_minimum_invalid;
    sc2CatalogCard_t cards[16384];
    sc2ResolvedCardView_t *card_views;
    sc2ButtonFace_t buttons[2048];
    sc2WeaponPresentation_t weapons[2048];
    uint16_t weapon_fields[2048];
    uint8_t weapon_classes[2048];
    sc2CatalogDamage_t damage[4096];
    sc2CatalogValidator_t validators[2048];
    uint32_t validators_count;
    sc2CatalogCombat_t *combat_effects;
    uint32_t combat_effects_count,combat_effects_capacity;
    sc2CatalogMover_t movers[2048];
    uint32_t movers_count;
    sc2CombatViewCache_t *combat_views;
    sc2CatalogResourceBehavior_t *resource_behaviors;
    uint32_t resource_behaviors_count, resource_behaviors_capacity;
    sc2CatalogHarvest_t *harvest_abilities;
    uint32_t harvest_abilities_count, harvest_abilities_capacity;
    sc2CatalogRequirement_t *requirements;
    uint32_t requirements_count, requirements_capacity;
    sc2CatalogReqNode_t *requirement_nodes;
    uint32_t requirement_nodes_count, requirement_nodes_capacity;
    char **tech_strings;
    uint32_t tech_strings_count, tech_strings_capacity;
    uint32_t *requirement_children;
    uint32_t requirement_children_count, requirement_children_capacity;
    sc2TechAlias_t *tech_aliases;
    uint32_t tech_aliases_count,tech_aliases_capacity;
    sc2CatalogUpgrade_t *upgrades;
    uint32_t upgrades_count, upgrades_capacity;
    sc2CatalogAbility_t *abilities;
    uint32_t abilities_count, abilities_capacity;
    sc2CatalogAbilityBehavior_t *ability_behavior_links;
    uint32_t ability_behavior_links_count,ability_behavior_links_capacity;
    sc2CatalogBehavior_t *behaviors;
    uint32_t behaviors_count,behaviors_capacity;
    sc2BehaviorRuntimeCache_t *behavior_runtime_views;
    sc2CatalogAbilityInfo_t *ability_infos;
    uint32_t ability_infos_count, ability_infos_capacity;
    sc2CatalogAbilityCommand_t *ability_commands;
    uint32_t ability_commands_count, ability_commands_capacity;
    sc2CatalogAbilitySlot_t *ability_slots;
    uint32_t ability_slots_count, ability_slots_capacity;
    sc2TechAction_t *tech_actions;
    uint32_t tech_actions_count, tech_actions_capacity;
    sc2TechOutput_t *tech_outputs;
    uint32_t tech_outputs_count, tech_outputs_capacity;
    sc2TechRequirement_t *action_requirements;
    uint32_t action_requirements_count, action_requirements_capacity;
    sc2Conversation_t *conv;
    sc2ConversationGroup_t *conv_groups;
    sc2UserDataCatalog_t userdata;
    sc2CatalogQueryStore_t *catalog_queries[109]; /* allocated per queried catalog kind */
    sc2ResolvedDefaultUserRef_t *resolved_default_user_refs;
    uint32_t resolved_default_user_ref_count, resolved_default_user_ref_capacity;
    sc2CatalogLinkReplacement_t *catalog_replacements;
    uint32_t catalog_replacements_count,catalog_replacements_capacity;
    char catalog_query_map_path[MAX_PATHLEN];
    uint32_t models_count;
    uint32_t actors_count;
    uint32_t units_count;
    uint32_t footprints_count;
    uint32_t terrain_tex_count;
    uint32_t cliffs_count;
    uint32_t tiles_count;
    uint32_t sounds_count;
    sc2CatalogModel_t models[SC2_MAX_CATALOG_MODELS];
    sc2CatalogActor_t actors[SC2_MAX_CATALOG_ACTORS];
    sc2CatalogUnit_t units[SC2_MAX_CATALOG_UNITS];
    sc2CatalogFootprint_t footprints[SC2_MAX_CATALOG_FOOTPRINTS];
    sc2CatalogTerrainTex_t terrain_tex[SC2_MAX_CATALOG_TERRAIN_TEX];
    sc2CatalogCliff_t cliffs[SC2_MAX_CATALOG_CLIFFS];
    sc2CatalogTile_t tiles[SC2_MAX_CATALOG_TILES];
    sc2CatalogSound_t sounds[SC2_MAX_CATALOG_SOUNDS];
    uint32_t links_count;
    sc2CatalogLink_t links[SC2_MAX_CATALOG_LINKS];
    uint8_t current_source_root_index;
} sc2Catalog_t;

enum {
    SC2_WEAPON_FIELD_EFFECT = 1u << 0,
    SC2_WEAPON_FIELD_ICON = 1u << 1,
    SC2_WEAPON_FIELD_RANGE = 1u << 2,
    SC2_WEAPON_FIELD_PERIOD = 1u << 3,
    SC2_WEAPON_FIELD_DISPLAY_EFFECT = 1u << 4,
    SC2_WEAPON_FIELD_TARGET_FILTERS = 1u << 5,
    SC2_WEAPON_FIELD_MINIMUM_RANGE = 1u << 6,
    SC2_WEAPON_FIELD_ACQUIRE_FILTERS = 1u << 7,
    SC2_WEAPON_FIELD_OPTIONS = 1u << 8,
    SC2_WEAPON_FIELD_MARKER = 1u << 9,
};
enum { SC2_WEAPON_CLASS_NONE, SC2_WEAPON_CLASS_BASE, SC2_WEAPON_CLASS_LEGACY, SC2_WEAPON_CLASS_STRAFE };

#define SC2_XML_FIELD_DWORD      BZ_FIELD_U32
#define SC2_XML_FIELD_FLOAT      BZ_FIELD_FLOAT
#define SC2_XML_FIELD_STRING     BZ_FIELD_CHAR_ARRAY
#define SC2_XML_FIELD_VEC3       BZ_FIELD_VEC3
#define SC2_XML_FIELD_COLOR_ARGB BZ_FIELD_COLOR32_ARGB
#define SC2_XML_FIELD_COLOR_RGBA BZ_FIELD_COLOR32_RGBA

typedef struct {
    cstring_t        name;
    size_t        offset;
    bzFieldType_t type;
    uint32_t         size;
} sc2XmlField_t;

typedef struct {
    cstring_t name;
    uint32_t  flag;
} sc2XmlFlag_t;

typedef struct {
    cstring_t               node_name;
    sc2XmlField_t const *fields;
    uint32_t                num_fields;
} sc2XmlNodeFields_t;

static sc2MapHost_t sc2_host;
static sc2Map_t     sc2_map;
/* Kept alive after map load (not freed) so galaxy scripts can resolve models
 * for units created at runtime (UnitCreate/UnitCargoCreate) that are never
 * placed as map objects and therefore never enter sc2_map.objects[]. */
static sc2Catalog_t *sc2_persistent_catalog;
static bool sc2_finalize_tech_aliases(sc2Catalog_t *catalog);
static void sc2_build_all_tech_actions(void);

static cstring_t const sc2_liberty_catalog_roots[] = {
    "Mods/Core.SC2Mod/Base.SC2Data",
    "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data",
    "Campaigns/LibertyStory.SC2Campaign/Base.SC2Data",
    "Campaigns/Liberty.SC2Campaign/Base.SC2Data",
    NULL,
};
static cstring_t const sc2_swarm_catalog_roots[] = {
    "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
    "Mods/SwarmMulti.SC2Mod/Base.SC2Data", NULL,
};
static cstring_t const sc2_void_catalog_roots[] = {
    "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
    "Mods/SwarmMulti.SC2Mod/Base.SC2Data", "Mods/Void.SC2Mod/Base.SC2Data",
    "Mods/VoidMulti.SC2Mod/Base.SC2Data", "Mods/BalanceMulti.SC2Mod/Base.SC2Data", NULL,
};
static cstring_t const sc2_swarmstory_catalog_roots[] = {
    "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
    "Mods/SwarmMulti.SC2Mod/Base.SC2Data", "Campaigns/Swarm.SC2Campaign/Base.SC2Data",
    "Campaigns/SwarmStory.SC2Campaign/Base.SC2Data", NULL,
};
static cstring_t const sc2_voidstory_catalog_roots[] = {
    "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
    "Mods/SwarmMulti.SC2Mod/Base.SC2Data", "Mods/Void.SC2Mod/Base.SC2Data",
    "Mods/VoidMulti.SC2Mod/Base.SC2Data", "Mods/BalanceMulti.SC2Mod/Base.SC2Data",
    "Campaigns/Swarm.SC2Campaign/Base.SC2Data", "Campaigns/Void.SC2Campaign/Base.SC2Data",
    "Campaigns/VoidStory.SC2Campaign/Base.SC2Data", NULL,
};
static cstring_t const sc2_novastory_catalog_roots[] = {
    "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
    "Mods/SwarmMulti.SC2Mod/Base.SC2Data", "Mods/Void.SC2Mod/Base.SC2Data",
    "Mods/VoidMulti.SC2Mod/Base.SC2Data", "Mods/BalanceMulti.SC2Mod/Base.SC2Data",
    "Campaigns/Swarm.SC2Campaign/Base.SC2Data", "Campaigns/Void.SC2Campaign/Base.SC2Data",
    "Campaigns/VoidStory.SC2Campaign/Base.SC2Data", "Mods/NovaStoryAssets.SC2Mod/Base.SC2Data",
    "Mods/MissionPacks/CampaignCommon.SC2Mod/Base.SC2Data",
    "Mods/MissionPacks/NovaCampaign.SC2Mod/Base.SC2Data", NULL,
};
static cstring_t const sc2_catalog_source_names[] = {
    "Mods/Core.SC2Mod/Base.SC2Data", "Mods/Liberty.SC2Mod/Base.SC2Data",
    "Mods/LibertyMulti.SC2Mod/Base.SC2Data", "Campaigns/LibertyStory.SC2Campaign/Base.SC2Data",
    "Campaigns/Liberty.SC2Campaign/Base.SC2Data", "Mods/Swarm.SC2Mod/Base.SC2Data",
    "Mods/SwarmMulti.SC2Mod/Base.SC2Data", "Campaigns/SwarmStory.SC2Campaign/Base.SC2Data",
    "Mods/Void.SC2Mod/Base.SC2Data", "Mods/VoidMulti.SC2Mod/Base.SC2Data",
    "Mods/BalanceMulti.SC2Mod/Base.SC2Data", "Campaigns/VoidStory.SC2Campaign/Base.SC2Data",
    "Map", "Unknown",
    "Campaigns/Swarm.SC2Campaign/Base.SC2Data", "Campaigns/Void.SC2Campaign/Base.SC2Data",
    "Mods/NovaStoryAssets.SC2Mod/Base.SC2Data", "Mods/MissionPacks/CampaignCommon.SC2Mod/Base.SC2Data",
    "Mods/MissionPacks/NovaCampaign.SC2Mod/Base.SC2Data",
};
enum { SC2_SOURCE_ROOT_MAP=12, SC2_SOURCE_ROOT_UNKNOWN=13 };
static xmlDoc *sc2_read_catalog_xml(cstring_t root,cstring_t filename);
static cstring_t const *sc2_active_catalog_roots=sc2_liberty_catalog_roots;
static char sc2_active_catalog_profile[16]="liberty";
static bool sc2_active_catalog_roots_available;
static bool sc2_catalog_root_available(cstring_t root) {
    static cstring_t const probes[]={"GameData.xml","GameData\\GameData.xml","GameData\\WeaponData.xml",
        "GameData\\AbilData.xml","GameData\\ObjectiveData.xml","GameData\\UnitData.xml",NULL};
    for (uint32_t i=0;probes[i];++i) { xmlDoc *doc=sc2_read_catalog_xml(root,probes[i]); if (doc) { xmlFreeDoc(doc); return true; } }
    return false;
}
static bool sc2_select_catalog_profile(void) {
    cstring_t requested=sc2_host.cvar_string ? sc2_host.cvar_string("sc2_catalog_profile","liberty") : "liberty";
    if (!requested || !*requested) requested="liberty";
    if (strcmp(requested,"liberty") && strcmp(requested,"swarm") && strcmp(requested,"void") && strcmp(requested,"swarmstory") && strcmp(requested,"voidstory") && strcmp(requested,"novastory")) {
        fprintf(stderr,"SC2 catalog profile '%s' unknown; map load rejected\n",requested);
        return false;
    }
    cstring_t const *candidate=!strcmp(requested,"swarmstory") ? sc2_swarmstory_catalog_roots : !strcmp(requested,"novastory") ? sc2_novastory_catalog_roots : !strcmp(requested,"voidstory") ? sc2_voidstory_catalog_roots : !strcmp(requested,"swarm") ? sc2_swarm_catalog_roots : !strcmp(requested,"void") ? sc2_void_catalog_roots : sc2_liberty_catalog_roots;
    uint32_t first_extra=(!strcmp(requested,"swarm")||!strcmp(requested,"void")||!strcmp(requested,"swarmstory")||!strcmp(requested,"voidstory")||!strcmp(requested,"novastory")) ? 3 : UINT32_MAX;
    sc2_active_catalog_roots_available=sc2_catalog_root_available(candidate[0]);
    if (first_extra!=UINT32_MAX) for (uint32_t i=first_extra;candidate[i];i++) {
        if (!sc2_catalog_root_available(candidate[i])) { fprintf(stderr,"SC2 catalog profile '%s': missing data root '%s'\n",requested,candidate[i]); return false; }
    }
    snprintf(sc2_active_catalog_profile,sizeof(sc2_active_catalog_profile),"%s",requested);
    sc2_active_catalog_roots=candidate;
    return true;
}
static cstring_t const *sc2_catalog_roots(void) {
    return sc2_active_catalog_roots;
}

static cstring_t const sc2_catalog_known_files[] = {
    "GameData\\GameData.xml",
    "GameData\\AbilData.xml",
    "GameData\\BehaviorData.xml",
    "GameData\\ButtonData.xml",
    "GameData\\WeaponData.xml",
    "GameData\\EffectData.xml",
    "GameData\\MoverData.xml",
    "GameData\\RequirementData.xml",
    "GameData\\RequirementNodeData.xml",
    "GameData\\UpgradeData.xml",
    "GameData\\ValidatorData.xml",
    "GameData\\UnitData.xml",
    "GameData\\ModelData.xml",
    "GameData\\ActorData.xml",
    "GameData\\FootprintData.xml",
    "GameData\\TerrainTexData.xml",
    "GameData\\CliffData.xml",
    "GameData\\TileData.xml",
    "GameData\\SoundData.xml",
    "GameData\\ConversationStateData.xml",
    "GameData\\UserData.xml",
    NULL,
};

static sc2XmlField_t const sc2_conv_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2Conversation_t, "Id", id),
    SC2_STRUCT_XML_STRING_FIELD(sc2Conversation_t, "Name", name),
    SC2_STRUCT_XML_STRING_FIELD(sc2Conversation_t, "ImagePath", image),
    SC2_STRUCT_XML_STRING_FIELD(sc2Conversation_t, "MoviePath", movie),
    SC2_STRUCT_XML_STRING_FIELD(sc2Conversation_t, "ImageEdge", edge),
    SC2_STRUCT_XML_STRING_FIELD(sc2Conversation_t, "ImageAttach", attach),

};

static sc2XmlField_t const sc2_conv_item_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2Convitem_t, "Id", id),
    SC2_STRUCT_XML_STRING_FIELD(sc2Convitem_t, "Upgrade", value),
    SC2_STRUCT_XML_STRING_FIELD(sc2Convitem_t, "Model", value),
    SC2_STRUCT_XML_STRING_FIELD(sc2Convitem_t, "Abil", ability),
    SC2_STRUCT_XML_STRING_FIELD(sc2Convitem_t, "Cmd", command),
};

static sc2XmlField_t const sc2_conv_text_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2Convtext_t, "Id", id),
    SC2_STRUCT_XML_STRING_FIELD(sc2Convtext_t, "Text", text),
};

static bool sc2_mapinfo_fourcc(sc2MapInfo_t const *mapInfo);
static bool sc2_parse_xml_field(void *base, sc2XmlField_t const *fields, uint32_t num_fields, cstring_t name, cstring_t value);
static cstring_t sc2_object_type_name(sc2ObjectType_t type);

static handle_t sc2_alloc(long size) {
    return sc2_host.mem_alloc ? sc2_host.mem_alloc(size) : NULL;
}

static void sc2_free(handle_t mem) {
    if (!mem) return;
    if (sc2_host.mem_free) sc2_host.mem_free(mem);
}

static handle_t sc2_read_file(cstring_t filename, uint32_t *size) {
    return sc2_host.read_file ? sc2_host.read_file(filename, size) : NULL;
}

static void sc2_free_file(handle_t file) {
    if (!file) return;
    if (sc2_host.free_file) sc2_host.free_file(file);
}

static bool sc2_file_exists(cstring_t path) {
    uint32_t size = 0;
    handle_t data;

    if (!path || !*path) return false;
    data = sc2_read_file(path, &size);
    if (data) sc2_free_file(data);
    return data && size > 0;
}

/* Conversation strings share the catalog lifetime, including replacement on the next map load. */
static void sc2_free_catalog(sc2Catalog_t *catalog) {
    while (catalog->combat_views) { sc2CombatViewCache_t *next=catalog->combat_views->next; free(catalog->combat_views->diagnostic); free(catalog->combat_views); catalog->combat_views=next; }
    while (catalog->card_views) {
        sc2ResolvedCardView_t *next=catalog->card_views->next;
        free(catalog->card_views);
        catalog->card_views=next;
    }
    free(catalog->resource_behaviors);
    free(catalog->catalog_replacements);
    free(catalog->combat_effects);
    free(catalog->harvest_abilities);
    free(catalog->requirements);
    free(catalog->requirement_nodes);
    for (uint32_t i=0;i<catalog->tech_strings_count;i++) free(catalog->tech_strings[i]);
    free(catalog->tech_strings);
    free(catalog->requirement_children);
    free(catalog->tech_aliases);
    free(catalog->upgrades);
    free(catalog->abilities);
    free(catalog->ability_behavior_links);
    free(catalog->behaviors);
    sc2BehaviorRuntimeCache_t *behavior_view=catalog->behavior_runtime_views;
    while (behavior_view) { sc2BehaviorRuntimeCache_t *next=behavior_view->next; free(behavior_view); behavior_view=next; }
    free(catalog->ability_infos);
    free(catalog->ability_commands);
    free(catalog->ability_slots);
    free(catalog->tech_actions);
    free(catalog->tech_outputs);
    free(catalog->action_requirements);
    for (uint32_t i=0;i<SC2_ARRAY_LEN(catalog->catalog_queries);++i) if (catalog->catalog_queries[i]) { sc2_cq_store_destroy(catalog->catalog_queries[i]); free(catalog->catalog_queries[i]); }
    free(catalog->resolved_default_user_refs);
    sc2_userdata_free(&catalog->userdata);
    while (catalog->conv) {
        sc2Conversation_t *next = catalog->conv->next;
        while (catalog->conv->text) {
            sc2Convtext_t *text = catalog->conv->text;
            catalog->conv->text = text->next; sc2_free(text);
        }
        while (catalog->conv->values) {
            sc2Convvalue_t *value = catalog->conv->values;
            catalog->conv->values = value->next; sc2_free(value);
        }
        while (catalog->conv->items) {
            sc2Convitem_t *item = catalog->conv->items;
            catalog->conv->items = item->next; sc2_free(item);
        }
        sc2_free(catalog->conv); catalog->conv = next;
    }
    while (catalog->conv_groups) {
        sc2ConversationGroup_t *next = catalog->conv_groups->next;
        free(catalog->conv_groups->ordered);
        sc2_free(catalog->conv_groups);
        catalog->conv_groups = next;
    }
    sc2_free(catalog);
}

static void sc2_map_clear(void) {
    SAFE_DELETE(sc2_persistent_catalog, sc2_free_catalog);
    SAFE_DELETE(sc2_map.t3Terrain.ramps, sc2_free);
    ARRAY_COUNT(sc2_map.t3Terrain.ramps) = 0;
    SAFE_DELETE(sc2_map.t3CellFlags, sc2_free);
    SAFE_DELETE(sc2_map.t3SyncCliffLevel, sc2_free);
    SAFE_DELETE(sc2_map.t3HeightMap, sc2_free);
    SAFE_DELETE(sc2_map.t3SyncHeightMap, sc2_free);
    SAFE_DELETE(sc2_map.t3TextureMasks, sc2_free);
    SAFE_DELETE(sc2_map.hard_tiles, sc2_free);
    memset(&sc2_map, 0, sizeof(sc2_map));
}

static sc2MapInfo_t *sc2_ensure_mapinfo(void) {
    if (!sc2_map.MapInfo.fourcc)
        sc2_map.MapInfo.fourcc = MAKEFOURCC('M','a','p','I');
    return &sc2_map.MapInfo;
}

static uint32_t sc2_map_width(void) {
    return sc2_map.MapInfo.width;
}

static uint32_t sc2_map_height(void) {
    return sc2_map.MapInfo.height;
}

static bool sc2_source_open(sc2MapSource_t *source, cstring_t mapFilename) {
    uint32_t size = 0;
    memset(source, 0, sizeof(*source));
    if (mapFilename && *mapFilename) {
        source->archive_data = sc2_read_file(mapFilename, &size);
        if (source->archive_data && size > 0 &&
            SFileOpenArchiveFromMemory(source->archive_data, size, 0, &source->archive)) {
            return true;
        }
        snprintf(source->base, sizeof(source->base), "%s", mapFilename);
    }
    return true;
}

static void sc2_source_close(sc2MapSource_t *source) {
    if (source->archive) SFileCloseArchive(source->archive);
    sc2_free_file(source->archive_data);
    memset(source, 0, sizeof(*source));
}

static handle_t sc2_source_read(sc2MapSource_t *source, cstring_t filename, uint32_t *size) {
    PATHSTR path;
    handle_t file;
    uint32_t file_size;
    uint8_t *data;

    if (size) *size = 0;
    if (!source || !filename || !*filename) return NULL;

    if (source->archive) {
        if (!SFileOpenFileEx(source->archive, filename, SFILE_OPEN_FROM_MPQ, &file)) {
            snprintf(path, sizeof(path), "%s", filename);
            for (char *p = path; *p; p++) if (*p == '/') *p = '\\';
            if (!SFileOpenFileEx(source->archive, path, SFILE_OPEN_FROM_MPQ, &file))
                return NULL;
        }
        file_size = SFileGetFileSize(file, NULL);
        data = sc2_alloc(file_size + 1);
        if (!SFileReadFile(file, data, file_size, NULL, NULL)) {
            SFileCloseFile(file);
            sc2_free(data);
            return NULL;
        }
        SFileCloseFile(file);
        data[file_size] = 0;
        if (size) *size = file_size;
        return data;
    }

    if (!source->base[0])
        return sc2_read_file(filename, size);
    /* base + separator + filename can exceed PATHSTR; use a wider stack buffer */
    char wide_path[MAX_PATHLEN + MAX_PATHLEN];
    snprintf(wide_path, sizeof(wide_path), "%s/%s", source->base, filename);
    data = sc2_read_file(wide_path, size);
    if (!data) {
        snprintf(wide_path, sizeof(wide_path), "%s\\%s", source->base, filename);
        data = sc2_read_file(wide_path, size);
    }
    return data;
}

static int sc2_xml_options_for_file(cstring_t filename) {
    cstring_t base;
    if (!filename) return 0;
    base = strrchr(filename, '\\');
    if (!base) base = strrchr(filename, '/');
    base = base ? base + 1 : filename;
    return !strcasecmp(base, "ModelData.xml") ? XML_PARSE_RETAIN_PI : 0;
}

static xmlDoc *sc2_read_xml(sc2MapSource_t *source, cstring_t filename) {
    uint32_t size = 0;
    uint8_t *data = sc2_source_read(source, filename, &size);
    xmlDoc *doc = NULL;
    if (data && size > 0) {
        doc = xmlReadMemory((char const *)data, (int)size, filename, NULL,
                            XML_PARSE_RECOVER | XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING |
                            sc2_xml_options_for_file(filename));
    }
    sc2_free_file(data);
    return doc;
}

static xmlDoc *sc2_read_global_xml(cstring_t filename) {
    uint32_t size = 0;
    uint8_t *data = sc2_read_file(filename, &size);
    xmlDoc *doc = NULL;

    if (!data && filename) {
        PATHSTR path;
        snprintf(path, sizeof(path), "%s", filename);
        for (char *p = path; *p; p++) if (*p == '\\') *p = '/';
        data = sc2_read_file(path, &size);
    }
    if (data && size > 0) {
        doc = xmlReadMemory((char const *)data, (int)size, filename, NULL,
                            XML_PARSE_RECOVER | XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING |
                            sc2_xml_options_for_file(filename));
    }
    sc2_free_file(data);
    return doc;
}

static uint8_t *sc2_read_disk_file(cstring_t filename, uint32_t *size) {
    FILE *file;
    long file_size;
    uint8_t *data;

    if (size) *size = 0;
    if (!filename || !*filename)
        return NULL;
    file = fopen(filename, "rb");
    if (!file)
        return NULL;
    if (fseek(file, 0, SEEK_END) != 0 || (file_size = ftell(file)) < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = sc2_alloc(file_size + 1);
    if (!data) {
        fclose(file);
        return NULL;
    }
    if (file_size > 0 && fread(data, 1, file_size, file) != (size_t)file_size) {
        fclose(file);
        sc2_free(data);
        return NULL;
    }
    fclose(file);
    data[file_size] = 0;
    if (size) *size = (uint32_t)file_size;
    return data;
}

static xmlDoc *sc2_read_catalog_xml_from_archive(cstring_t archive_name, cstring_t filename) {
    uint32_t archive_size = 0;
    uint32_t file_size;
    uint8_t *archive_data;
    uint8_t *data;
    handle_t archive;
    handle_t file;
    xmlDoc *doc = NULL;
    PATHSTR path;

    if (!archive_name || !*archive_name || !filename || !*filename)
        return NULL;
    archive_data = sc2_read_disk_file(archive_name, &archive_size);
    if (!archive_data || archive_size == 0 ||
        !SFileOpenArchiveFromMemory(archive_data, archive_size, 0, &archive)) {
        sc2_free(archive_data);
        return NULL;
    }
    if (!SFileOpenFileEx(archive, filename, SFILE_OPEN_FROM_MPQ, &file)) {
        snprintf(path, sizeof(path), "%s", filename);
        for (char *p = path; *p; p++) if (*p == '\\') *p = '/';
        if (!SFileOpenFileEx(archive, path, SFILE_OPEN_FROM_MPQ, &file)) {
            SFileCloseArchive(archive);
            sc2_free(archive_data);
            return NULL;
        }
    }
    file_size = SFileGetFileSize(file, NULL);
    data = sc2_alloc(file_size + 1);
    if (data && SFileReadFile(file, data, file_size, NULL, NULL)) {
        data[file_size] = 0;
        doc = xmlReadMemory((char const *)data, (int)file_size, filename, NULL,
                            XML_PARSE_RECOVER | XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING |
                            sc2_xml_options_for_file(filename));
    }
    sc2_free(data);
    SFileCloseFile(file);
    SFileCloseArchive(archive);
    sc2_free(archive_data);
    return doc;
}

static xmlDoc *sc2_read_catalog_xml(cstring_t root, cstring_t filename) {
    PATHSTR path;
    PATHSTR archive_path;
    xmlDoc *doc;
    cstring_t data_dir;

    if (!root || !*root) return sc2_read_global_xml(filename);
    /* Catalog roots already include Base.SC2Data; repeating it hid the base light/model catalogs. */
    snprintf(path, sizeof(path), "%s/%s", root, filename);
    doc = sc2_read_global_xml(path);
    if (doc)
        return doc;
    data_dir = sc2_host.cvar_string ? sc2_host.cvar_string("data", "") : "";
    if (data_dir && *data_dir) {
        snprintf(archive_path, sizeof(archive_path), "%s/%s", data_dir, root);
        return sc2_read_catalog_xml_from_archive(archive_path, filename);
    }
    snprintf(archive_path, sizeof(archive_path), "%s", root);
    return sc2_read_catalog_xml_from_archive(archive_path, filename);
}

static xmlDoc *sc2_read_map_catalog_xml(sc2MapSource_t *source, cstring_t filename) {
    PATHSTR path;
    xmlDoc *doc;

    snprintf(path, sizeof(path), "Base.SC2Data/%s", filename);
    for (char *p = path; *p; p++) if (*p == '\\') *p = '/';
    doc = sc2_read_xml(source, path);
    if (doc)
        return doc;
    snprintf(path, sizeof(path), "Base.SC2Data\\%s", filename);
    for (char *p = path; *p; p++) if (*p == '/') *p = '\\';
    return sc2_read_xml(source, path);
}

static bool sc2_catalog_include_path(cstring_t in, string_t out, uint32_t out_size) {
    char path[MAX_PATHLEN];
    uint32_t len;

    if (!in || !*in || !out || !out_size)
        return false;
    if (strlen(in) >= sizeof(path) || strlen(in) >= out_size)
        return false;
    if (in[0] == '/' || in[0] == '\\' || strchr(in, ':'))
        return false;
    snprintf(path, sizeof(path), "%s", in);
    for (char *p = path; *p; p++) if (*p == '\\') *p = '/';
    len = (uint32_t)strlen(path);
    if (!len)
        return false;
    for (uint32_t i = 0; i <= len; ) {
        uint32_t start = i;

        while (i < len && path[i] != '/') i++;
        if (i == start || (i == start + 1 && path[start] == '.') ||
            (i == start + 2 && path[start] == '.' && path[start + 1] == '.'))
            return false;
        i++;
    }
    snprintf(out, out_size, "%s", path);
    for (char *p = out; *p; p++) if (*p == '/') *p = '\\';
    return true;
}

static xmlDoc *sc2_read_layer_catalog_xml(sc2MapSource_t *source, cstring_t root_name, cstring_t filename) {
    return source ? sc2_read_map_catalog_xml(source, filename) : sc2_read_catalog_xml(root_name, filename);
}

typedef struct { sc2MapSource_t *map_source; } sc2CatalogQueryReadContext_t;
static xmlDoc *sc2_catalog_query_read_doc(void *context,cstring_t root,cstring_t path) {
    sc2CatalogQueryReadContext_t *read=(sc2CatalogQueryReadContext_t *)context;
    bool map_root=root && !strcmp(root,"Map");
    return sc2_read_layer_catalog_xml(map_root && read ? read->map_source : NULL,map_root ? NULL : root,path);
}

static bool sc2_xml_attr(xmlNode *node, cstring_t attr_name, string_t buffer, uint32_t size) {
    if (!node || !attr_name || !buffer || !size) return false;
    for (xmlAttr *attr = node->properties; attr; attr = attr->next) {
        xmlChar *text;

        if (!sc2_streqi((char const *)attr->name, attr_name))
            continue;
        text = xmlNodeListGetString(node->doc, attr->children, 1);
        if (!text) return false;
        snprintf(buffer, size, "%s", (char const *)text);
        xmlFree(text);
        return buffer[0] != '\0';
    }
    return false;
}

static bool sc2_xml_has_attr(xmlNode *node, cstring_t attr_name) {
    if (!node || !attr_name) return false;
    for (xmlAttr *attr = node->properties; attr; attr = attr->next)
        if (sc2_streqi((char const *)attr->name, attr_name)) return true;
    return false;
}

static cstring_t sc2_xml_content(xmlNode *node, char *buffer, uint32_t size) {
    xmlChar *text;
    if (!node || !buffer || size == 0) return NULL;
    text = xmlNodeGetContent(node);
    if (!text) return NULL;
    snprintf(buffer, size, "%s", (char const *)text);
    xmlFree(text);
    return buffer;
}

static void sc2_add_terrain_texture(cstring_t path) {
    sc2TerrainTexture_t *texture;
    char buffer[256];
    char *ext;

    if (!path || !*path || sc2_map.t3Terrain.num_terrain_textures >= SC2_MAX_TERRAIN_TEXTURES)
        return;
    snprintf(buffer, sizeof(buffer), "%s", path);
    for (char *p = buffer; *p; p++) {
        if (*p == '/') *p = '\\';
    }
    if (sc2_path_has_dir(buffer)) {
        sc2_append_extension(buffer, sizeof(buffer), ".dds");
    }
    FOR_LOOP(i, sc2_map.t3Terrain.num_terrain_textures) {
        if (!strcasecmp(sc2_map.t3Terrain.terrain_textures[i].diffuse, buffer)) {
            return;
        }
    }

    texture = &sc2_map.t3Terrain.terrain_textures[sc2_map.t3Terrain.num_terrain_textures++];
    snprintf(texture->diffuse, sizeof(texture->diffuse), "%s", buffer);
    snprintf(texture->normal, sizeof(texture->normal), "%s", buffer);
    ext = sc2_path_has_dir(texture->normal) ? strrchr(texture->normal, '.') : NULL;
    if (ext && sc2_has_extension_i(texture->normal, ".dds")) {
        snprintf(ext, sizeof(texture->normal) - (uint32_t)(ext - texture->normal), "_normal.dds");
    }
}

static void sc2_parse_terrain_value(cstring_t key, cstring_t value) {
    if (!key || !value || !*value)
        return;
    if (sc2_contains_i(key, "normal")) {
        uint32_t index = sc2_map.t3Terrain.num_terrain_textures ? sc2_map.t3Terrain.num_terrain_textures - 1 : 0;
        if (index < SC2_MAX_TERRAIN_TEXTURES) {
            snprintf(sc2_map.t3Terrain.terrain_textures[index].normal,
                     sizeof(sc2_map.t3Terrain.terrain_textures[index].normal),
                     "%s",
                     value);
        }
    } else if (sc2_contains_i(key, "texture") ||
               sc2_contains_i(key, "diffuse") ||
               sc2_contains_i(key, "blend") ||
               sc2_contains_i(key, "file") ||
               strstr(value, ".dds") ||
               strstr(value, ".DDS")) {
        sc2_add_terrain_texture(value);
    }
}

static bool sc2_parse_argb_color(cstring_t text, color32_t *color) {
    uint32_t a, r, g, b;

    if (!text || !color)
        return false;
    if (sscanf(text, "%u,%u,%u,%u", &a, &r, &g, &b) == 4) {
        *color = (color32_t){ (uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a };
        return true;
    }
    if (sscanf(text, "%u,%u,%u", &r, &g, &b) == 3) {
        *color = (color32_t){ (uint8_t)r, (uint8_t)g, (uint8_t)b, 255 };
        return true;
    }
    return false;
}

static bool sc2_parse_rgba_color(cstring_t text, color32_t *color) {
    uint32_t r, g, b, a;

    if (!text || !color)
        return false;
    if (sscanf(text, "%u,%u,%u,%u", &r, &g, &b, &a) == 4) {
        *color = (color32_t){ (uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a };
        return true;
    }
    if (sscanf(text, "%u,%u,%u", &r, &g, &b) == 3) {
        *color = (color32_t){ (uint8_t)r, (uint8_t)g, (uint8_t)b, 255 };
        return true;
    }
    return false;
}

static float sc2_abs_float(float value) {
    return value < 0.0f ? -value : value;
}

static bool sc2_parse_float_pair(cstring_t text, float *x, float *y) {
    float a, b;

    if (!text || !x || !y) return false;
    if (sscanf(text, "%f,%f", &a, &b) != 2) return false;
    *x = a;
    *y = b;
    return true;
}

static bool sc2_parse_footprint_area(cstring_t text, float *width, float *height) {
    float x0, y0, x1, y1;

    if (!text || !width || !height) return false;
    if (sscanf(text, "%f,%f,%f,%f", &x0, &y0, &x1, &y1) != 4) return false;
    *width = sc2_abs_float(x1 - x0);
    *height = sc2_abs_float(y1 - y0);
    return *width > 0.0f && *height > 0.0f;
}

static sc2XmlField_t const sc2_terrain_data_fields[] = {
    SC2_TERRAIN_XML_FIELD("FogDensity", fog_density, SC2_XML_FIELD_FLOAT),
    SC2_TERRAIN_XML_FIELD("FogFalloff", fog_falloff, SC2_XML_FIELD_FLOAT),
    SC2_TERRAIN_XML_FIELD("FogStartHeight", fog_start_height, SC2_XML_FIELD_FLOAT),
    SC2_TERRAIN_XML_FIELD("FogStartingHeight", fog_start_height, SC2_XML_FIELD_FLOAT),
    SC2_TERRAIN_XML_FIELD("FogColor", fog_color, SC2_XML_FIELD_COLOR_ARGB),
};

static sc2XmlField_t const sc2_light_data_fields[] = {
    SC2_LIGHTING_XML_FIELD("Colorize", colorize, SC2_XML_FIELD_DWORD),
    SC2_LIGHTING_XML_FIELD("AmbientColor", ambient_color, SC2_XML_FIELD_VEC3),
    SC2_LIGHTING_XML_FIELD("ColorizationBlend", colorization_blend, SC2_XML_FIELD_FLOAT),
};

static sc2XmlField_t const sc2_directional_light_fields[] = {
    SC2_DIRECTIONAL_LIGHT_XML_FIELD("Color", color, SC2_XML_FIELD_VEC3),
    SC2_DIRECTIONAL_LIGHT_XML_FIELD("ColorMultiplier", color_multiplier, SC2_XML_FIELD_FLOAT),
    SC2_DIRECTIONAL_LIGHT_XML_FIELD("SpecColorMultiplier", spec_color_multiplier, SC2_XML_FIELD_FLOAT),
    SC2_DIRECTIONAL_LIGHT_XML_FIELD("Direction", direction, SC2_XML_FIELD_VEC3),
};

static void sc2_parse_terrain_data_node(xmlNode *node, cstring_t terrain_id) {
    char id[64];
    char value[256];

    if (!node || node->type != XML_ELEMENT_NODE)
        return;
    if (sc2_streqi((char const *)node->name, "CTerrain") && sc2_xml_attr(node, "id", id, sizeof(id)))
        terrain_id = id;
    if (terrain_id && sc2_streqi(terrain_id, sc2_map.t3Terrain.tile_set) &&
        sc2_xml_attr(node, "value", value, sizeof(value)) &&
        sc2_parse_xml_field(&sc2_map.t3Terrain,
                            sc2_terrain_data_fields,
                            SC2_ARRAY_LEN(sc2_terrain_data_fields),
                            (char const *)node->name,
                            value)) {
        sc2_map.t3Terrain.fog_enabled = true;
    }
    for (xmlNode *child = node->children; child; child = child->next)
        sc2_parse_terrain_data_node(child, terrain_id);
}

static struct {
    cstring_t name;
    int    index;
} const sc2_light_indices[] = {
    { "Key",  SC2_LIGHT_KEY },
    { "Fill", SC2_LIGHT_FILL },
    { "Back", SC2_LIGHT_BACK },
};

static int sc2_light_index(cstring_t index) {
    FOR_LOOP(i, SC2_ARRAY_LEN(sc2_light_indices))
        if (sc2_streqi(index, sc2_light_indices[i].name)) return sc2_light_indices[i].index;
    return -1;
}

static void sc2_init_directional_light(sc2DirectionalLight_t *light) {
    if (!light || light->enabled)
        return;
    light->enabled = true;
    light->color = (vec3_t){ 1.0f, 1.0f, 1.0f };
    light->color_multiplier = 1.0f;
    light->spec_color_multiplier = 1.0f;
    light->direction = (vec3_t){ 0.0f, 0.0f, -1.0f };
}

static void sc2_parse_light_data_value(xmlNode *node, int light_index, cstring_t name, cstring_t value) {
    sc2DirectionalLight_t *light;

    if (!node || !name || !value || !*value)
        return;
    if (light_index >= 0 && light_index < SC2_MAX_DIRECTIONAL_LIGHTS) {
        light = &sc2_map.lighting.directional[light_index];
        sc2_init_directional_light(light);
        sc2_parse_xml_field(light,
                            sc2_directional_light_fields,
                            SC2_ARRAY_LEN(sc2_directional_light_fields),
                            name,
                            value);
        return;
    }
    sc2_parse_xml_field(&sc2_map.lighting,
                        sc2_light_data_fields,
                        SC2_ARRAY_LEN(sc2_light_data_fields),
                        name,
                        value);
}

static void sc2_parse_light_data_node(xmlNode *node, cstring_t light_id, int light_index) {
    char id[64];
    char value[256];
    cstring_t field;

    if (!node || node->type != XML_ELEMENT_NODE)
        return;
    if (sc2_streqi((char const *)node->name, "CLight")) {
        if (!sc2_xml_attr(node, "id", id, sizeof(id)) || !sc2_streqi(id, sc2_map.t3Terrain.tile_set))
            return;
        snprintf(sc2_map.lighting.id, sizeof(sc2_map.lighting.id), "%s", id);
        sc2_map.lighting.enabled = true;
        light_id = sc2_map.lighting.id;
        light_index = -1;
    }
    if (light_id && sc2_streqi(light_id, sc2_map.t3Terrain.tile_set)) {
        if (sc2_streqi((char const *)node->name, "DirectionalLight") &&
            sc2_xml_attr(node, "index", id, sizeof(id))) {
            light_index = sc2_light_index(id);
        }
        for (xmlAttr *attr = node->properties; attr; attr = attr->next) {
            xmlChar *text = xmlNodeListGetString(node->doc, attr->children, 1);
            if (text) {
                sc2_parse_light_data_value(node, light_index, (char const *)attr->name, (char const *)text);
                xmlFree(text);
            }
        }
        field = (char const *)node->name;
        if (sc2_streqi(field, "Param") && sc2_xml_attr(node, "index", id, sizeof(id))) field = id;
        if (sc2_xml_attr(node, "value", value, sizeof(value)))
            sc2_parse_light_data_value(node, light_index, field, value);
    }
    for (xmlNode *child = node->children; child; child = child->next)
        sc2_parse_light_data_node(child, light_id, light_index);
}

static void sc2_parse_cliff_set_node(xmlNode *node) {
    char value[64];
    uint32_t index;

    if (!node || !sc2_streqi((char const *)node->name, "cliffSet"))
        return;
    if (!sc2_xml_attr(node, "i", value, sizeof(value)))
        return;
    index = (uint32_t)strtoul(value, NULL, 10);
    if (index >= SC2_MAX_CLIFF_SETS)
        return;
    if (!sc2_xml_attr(node, "name", sc2_map.t3Terrain.cliff_sets[index].name, sizeof(sc2_map.t3Terrain.cliff_sets[index].name)))
        return;
    sc2_map.t3Terrain.num_cliff_sets = MAX(sc2_map.t3Terrain.num_cliff_sets, index + 1);
}

static void sc2_parse_cliff_cell_node(xmlNode *node) {
    sc2CliffCell_t *cell;
    char value[64];

    if (!node || !sc2_streqi((char const *)node->name, "cc") || sc2_map.t3Terrain.num_cliff_cells >= SC2_MAX_CLIFF_CELLS)
        return;
    cell = &sc2_map.t3Terrain.cliff_cells[sc2_map.t3Terrain.num_cliff_cells];
    memset(cell, 0, sizeof(*cell));
    if (!sc2_xml_attr(node, "i", value, sizeof(value)))
        return;
    cell->index = (uint32_t)strtoul(value, NULL, 10);
    if (sc2_xml_attr(node, "f", value, sizeof(value))) cell->flags = (uint32_t)strtoul(value, NULL, 10);
    if (sc2_xml_attr(node, "cid", value, sizeof(value))) cell->cliff_set = (uint32_t)strtoul(value, NULL, 10);
    if (sc2_xml_attr(node, "cvar", value, sizeof(value))) cell->variant = (uint32_t)strtoul(value, NULL, 10);
    sc2_map.t3Terrain.num_cliff_cells++;
}

static void sc2_map_try_size_field(cstring_t key, cstring_t value) {
    sc2MapInfo_t *mapInfo = sc2_ensure_mapinfo();
    vec3_t v;
    if (!mapInfo || !key || !value || !*value) return;
    if ((sc2_contains_i(key, "width") || sc2_streqi(key, "x")) && atoi(value) > 0)
        mapInfo->width = (uint32_t)atoi(value);
    else if ((sc2_contains_i(key, "height") || sc2_streqi(key, "y")) && atoi(value) > 0)
        mapInfo->height = (uint32_t)atoi(value);
    else if ((sc2_contains_i(key, "size") || sc2_contains_i(key, "bounds")) && sc2_parse_vec3(value, &v)) {
        if (v.x > 0) mapInfo->width = (uint32_t)v.x;
        if (v.y > 0) mapInfo->height = (uint32_t)v.y;
    } else if ((sc2_contains_i(key, "name") || sc2_contains_i(key, "title")) && !sc2_map.map_name[0]) {
        snprintf(sc2_map.map_name, sizeof(sc2_map.map_name), "%s", value);
    }
}

static void sc2_parse_mapinfo_node(xmlNode *node) {
    char value[256];
    if (!node || node->type != XML_ELEMENT_NODE) return;
    for (xmlAttr *attr = node->properties; attr; attr = attr->next) {
        xmlChar *text = xmlNodeListGetString(node->doc, attr->children, 1);
        if (text) {
            cstring_t key = sc2_streqi((char const *)attr->name, "value") ?
                         (char const *)node->name : (char const *)attr->name;
            sc2_map_try_size_field(key, (char const *)text);
            xmlFree(text);
        }
    }
    if (sc2_xml_content(node, value, sizeof(value)) && sc2_has_nonspace(value))
        sc2_map_try_size_field((char const *)node->name, value);
    for (xmlNode *child = node->children; child; child = child->next)
        sc2_parse_mapinfo_node(child);
}

static bool sc2_parse_mapinfo_binary(sc2MapSource_t *source) {
    uint32_t size = 0;
    uint8_t *data = sc2_source_read(source, "MapInfo", &size);
    uint32_t header_size = (uint32_t)(sizeof(sc2_map.MapInfo) - sizeof(sc2_map.MapInfo.data));

    if (!data || size < header_size) {
        sc2_free_file(data);
        return false;
    }
    memset(&sc2_map.MapInfo, 0, sizeof(sc2_map.MapInfo));
    memcpy(&sc2_map.MapInfo, data, MIN(size, (uint32_t)sizeof(sc2_map.MapInfo)));
    sc2_free_file(data);
    if (!sc2_mapinfo_fourcc(&sc2_map.MapInfo)) {
        memset(&sc2_map.MapInfo, 0, sizeof(sc2_map.MapInfo));
        return false;
    }
    if (!sc2_map.map_name[0] && sc2_map.MapInfo.data[0])
        snprintf(sc2_map.map_name, sizeof(sc2_map.map_name), "%.*s",
                 (int)(sizeof(sc2_map.map_name) - 1), (char const *)sc2_map.MapInfo.data);
    return true;
}

static void sc2_parse_mapinfo(sc2MapSource_t *source) {
    xmlDoc *doc;

    if (sc2_parse_mapinfo_binary(source))
        return;
    doc = sc2_read_xml(source, "MapInfo");
    if (!doc) doc = sc2_read_xml(source, "MapInfo.xml");
    if (!doc) return;
    sc2_ensure_mapinfo();
    sc2_parse_mapinfo_node(xmlDocGetRootElement(doc));
    xmlFreeDoc(doc);
}

static sc2XmlField_t const sc2_terrain_height_map_fields[] = {
    SC2_TERRAIN_XML_STRING_FIELD("tileSet", tile_set),
};

static sc2XmlField_t const sc2_terrain_vert_data_fields[] = {
    SC2_TERRAIN_XML_FIELD("quantizeBias", height_quantize_bias, SC2_XML_FIELD_FLOAT),
    SC2_TERRAIN_XML_FIELD("quantizeScale", height_quantize_scale, SC2_XML_FIELD_FLOAT),
    SC2_TERRAIN_XML_FIELD("standardHeight", standard_height, SC2_XML_FIELD_FLOAT),
};

static sc2XmlNodeFields_t const sc2_terrain_node_fields[] = {
    { "heightMap", sc2_terrain_height_map_fields, SC2_ARRAY_LEN(sc2_terrain_height_map_fields) },
    { "vertData",  sc2_terrain_vert_data_fields,  SC2_ARRAY_LEN(sc2_terrain_vert_data_fields) },
};

static void sc2_parse_terrain_field(xmlNode *node, cstring_t name, cstring_t value) {
    FOR_LOOP(i, SC2_ARRAY_LEN(sc2_terrain_node_fields)) {
        sc2XmlNodeFields_t const *mapping = &sc2_terrain_node_fields[i];
        if (sc2_streqi((char const *)node->name, mapping->node_name)) {
            sc2_parse_xml_field(&sc2_map.t3Terrain, mapping->fields, mapping->num_fields, name, value);
            return;
        }
    }
}

/* Scalar attributes use the XML schema; the nested oriented-box grammar is one explicit production. */
static sc2XmlField_t const sc2_ramp_fields[] = {
    { "dir", offsetof(sc2Ramp_t, dir), BZ_FIELD_U32 },
    { "hi", offsetof(sc2Ramp_t, hi), BZ_FIELD_U32 },
    { "lo", offsetof(sc2Ramp_t, lo), BZ_FIELD_U32 },
    { "cid", offsetof(sc2Ramp_t, cid), BZ_FIELD_U32 },
    { "leftLoVar", offsetof(sc2Ramp_t, variant[0]), BZ_FIELD_U32 },
    { "leftHiVar", offsetof(sc2Ramp_t, variant[1]), BZ_FIELD_U32 },
    { "rightLoVar", offsetof(sc2Ramp_t, variant[2]), BZ_FIELD_U32 },
    { "rightHiVar", offsetof(sc2Ramp_t, variant[3]), BZ_FIELD_U32 },
};
static struct { cstring_t name; size_t offset; } const sc2_ramp_boxes[] = {
    { "leftLo", offsetof(sc2Ramp_t, edge[0]) },
    { "leftHi", offsetof(sc2Ramp_t, edge[1]) },
    { "rightLo", offsetof(sc2Ramp_t, edge[2]) },
    { "rightHi", offsetof(sc2Ramp_t, edge[3]) },
    { "base", offsetof(sc2Ramp_t, base) },
    { "mid", offsetof(sc2Ramp_t, mid) },
};

static void sc2_parse_ramp_list(xmlNode *node) {
    if (!sc2_streqi((cstring_t)node->name, "rampList")) return;
    uint32_t count = 0;
    for (xmlNode *child = node->children; child; child = child->next)
        if (sc2_streqi((cstring_t)child->name, "ramp")) count++;
    SAFE_DELETE(sc2_map.t3Terrain.ramps, sc2_free);
    sc2_map.t3Terrain.ramps = count ? sc2_alloc(count * sizeof(sc2Ramp_t)) : NULL;
    ARRAY_COUNT(sc2_map.t3Terrain.ramps) = 0;
    for (xmlNode *child = node->children; child; child = child->next) {
        if (!sc2_streqi((cstring_t)child->name, "ramp")) continue;
        sc2Ramp_t *ramp = &sc2_map.t3Terrain.ramps[ARRAY_COUNT(sc2_map.t3Terrain.ramps)++];
        memset(ramp, 0, sizeof(*ramp));
        for (xmlAttr *attr = child->properties; attr; attr = attr->next) {
            xmlChar *value = xmlNodeListGetString(child->doc, attr->children, 1);
            if (!value) continue;
            sc2_parse_xml_field(ramp, sc2_ramp_fields, SC2_ARRAY_LEN(sc2_ramp_fields), (cstring_t)attr->name, (cstring_t)value);
            FOR_LOOP(i, SC2_ARRAY_LEN(sc2_ramp_boxes)) {
                if (!sc2_streqi((cstring_t)attr->name, sc2_ramp_boxes[i].name)) continue;
                sc2RampBox_t *box = (sc2RampBox_t *)((char *)ramp + sc2_ramp_boxes[i].offset);
                if (sscanf((cstring_t)value, "u(%f, %f) r(%f, %f) c=(%f, %f) w=%f h=%f", &box->up.x, &box->up.y, &box->right.x, &box->right.y, &box->center.x, &box->center.y, &box->width, &box->height) != 8)
                    fprintf(stderr, "SC2 ramp: invalid %s box '%s'\n", sc2_ramp_boxes[i].name, value);
            }
            xmlFree(value);
        }
    }
}

static void sc2_parse_terrain_node(xmlNode *node) {
    char value[256];

    if (!node || node->type != XML_ELEMENT_NODE)
        return;
    sc2_parse_ramp_list(node);
    sc2_parse_cliff_set_node(node);
    sc2_parse_cliff_cell_node(node);
    for (xmlAttr *attr = node->properties; attr; attr = attr->next) {
        xmlChar *text = xmlNodeListGetString(node->doc, attr->children, 1);
        if (text) {
            cstring_t key = (sc2_contains_i((char const *)node->name, "texture") &&
                          sc2_streqi((char const *)attr->name, "name")) ?
                         (char const *)node->name : (char const *)attr->name;
            sc2_parse_terrain_field(node, (char const *)attr->name, (char const *)text);
            sc2_parse_terrain_value(key, (char const *)text);
            xmlFree(text);
        }
    }
    if (sc2_xml_content(node, value, sizeof(value)) && sc2_has_nonspace(value)) {
        sc2_parse_terrain_value((char const *)node->name, value);
    }
    for (xmlNode *child = node->children; child; child = child->next) {
        sc2_parse_terrain_node(child);
    }
}

static void sc2_parse_terrain(sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_xml(source, "t3Terrain.xml");
    if (!doc) doc = sc2_read_xml(source, "t3Terrain");
    if (!doc) return;
    sc2_parse_terrain_node(xmlDocGetRootElement(doc));
    xmlFreeDoc(doc);
}

static void sc2_parse_terrain_data(sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_xml(source, "Base.SC2Data/GameData/TerrainData.xml");
    if (!doc) doc = sc2_read_xml(source, "Base.SC2Data\\GameData\\TerrainData.xml");
    if (!doc) return;
    sc2_parse_terrain_data_node(xmlDocGetRootElement(doc), NULL);
    xmlFreeDoc(doc);
}

static void sc2_parse_terrain_data_catalog_file(cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\TerrainData.xml");
    if (!doc) return;
    sc2_parse_terrain_data_node(xmlDocGetRootElement(doc), NULL);
    xmlFreeDoc(doc);
}

static void sc2_parse_terrain_data_catalogs(void) {
    cstring_t const *roots=sc2_catalog_roots();
    if (!roots) return;
    for (uint32_t i = 0; roots[i]; i++) sc2_parse_terrain_data_catalog_file(roots[i]);
    sc2_parse_terrain_data_catalog_file("");
}

static void sc2_parse_light_data(sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_xml(source, "Base.SC2Data/GameData/LightData.xml");
    if (!doc) doc = sc2_read_xml(source, "Base.SC2Data\\GameData\\LightData.xml");
    if (!doc) return;
    sc2_parse_light_data_node(xmlDocGetRootElement(doc), NULL, -1);
    xmlFreeDoc(doc);
}

static void sc2_parse_light_data_catalog_file(cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\LightData.xml");
    if (!doc) return;
    sc2_parse_light_data_node(xmlDocGetRootElement(doc), NULL, -1);
    xmlFreeDoc(doc);
}

static void sc2_parse_light_data_catalogs(void) {
    cstring_t const *roots=sc2_catalog_roots();
    if (!roots) return;
    for (uint32_t i = 0; roots[i]; i++) sc2_parse_light_data_catalog_file(roots[i]);
    sc2_parse_light_data_catalog_file("");
}

static void sc2_set_object_model(sc2MapObject_t *object) {
    if (!object->model[0] && object->name[0] && object->type == SC2_OBJECT_UNIT)
        snprintf(object->model, sizeof(object->model), "Assets\\Units\\Terran\\%s\\%s.m3", object->name, object->name);
}

static sc2XmlField_t const sc2_object_fields[] = {
    SC2_XML_FIELD("Id", id, SC2_XML_FIELD_DWORD),
    SC2_XML_STRING_FIELD("Name", name),
    SC2_XML_STRING_FIELD("Model", model),
    SC2_XML_STRING_FIELD("File", model),
    SC2_XML_FIELD("Position", position, SC2_XML_FIELD_VEC3),
    SC2_XML_FIELD("x", position.x, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("y", position.y, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("z", position.z, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("Rotation", angle, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("Angle", angle, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("Yaw", angle, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("Scale", scale, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("Variation", variation, SC2_XML_FIELD_DWORD),
    SC2_XML_FIELD("Player", player, SC2_XML_FIELD_DWORD),
    SC2_XML_FIELD("Owner", player, SC2_XML_FIELD_DWORD),
    SC2_XML_FIELD("Section", section, SC2_XML_FIELD_DWORD),
    SC2_XML_FIELD("Resources", resources, SC2_XML_FIELD_DWORD),
    SC2_XML_FIELD("TintColor", tint_color, SC2_XML_FIELD_COLOR_RGBA),
    SC2_XML_FIELD("Color", color, SC2_XML_FIELD_COLOR_RGBA),
};

static sc2XmlField_t const sc2_unit_fields[] = {
    SC2_XML_STRING_FIELD("UnitType", name),
};

static sc2XmlField_t const sc2_doodad_fields[] = {
    SC2_XML_STRING_FIELD("Type", name),
};

static sc2XmlField_t const sc2_point_fields[] = {
    SC2_XML_STRING_FIELD("Type", type_name),
    SC2_XML_STRING_FIELD("AnimProps", anim_props),
    SC2_XML_STRING_FIELD("Sound", sound),
    SC2_XML_STRING_FIELD("AttachID", attach_id),
    SC2_XML_FIELD("ObjectID", object_id, SC2_XML_FIELD_DWORD),
    SC2_XML_STRING_FIELD("ObjectType", object_type),
    SC2_XML_FIELD("PathingSoftRadius", pathing_soft_radius, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("PathingHardRadius", pathing_hard_radius, SC2_XML_FIELD_FLOAT),
};

static sc2XmlField_t const sc2_camera_fields[] = {
    SC2_XML_FIELD("CameraTarget", camera.target, SC2_XML_FIELD_VEC3),
    SC2_XML_FIELD("Target", camera.target, SC2_XML_FIELD_VEC3),
};

static sc2XmlField_t const sc2_camera_value_fields[] = {
    SC2_XML_FIELD("Distance", camera.distance, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("Pitch", camera.pitch, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("Yaw", camera.yaw, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("FieldOfView", camera.fov, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("NearClip", camera.znear, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("FarClip", camera.zfar, SC2_XML_FIELD_FLOAT),
    SC2_XML_FIELD("HeightOffset", camera.height_offset, SC2_XML_FIELD_FLOAT),
};

static sc2XmlFlag_t const sc2_object_flags[] = {
    { "HeightAbsolute", SC2_OBJECT_HEIGHT_ABSOLUTE },
    { "HeightOffset",   SC2_OBJECT_HEIGHT_OFFSET },
    { "ForcePlacement", SC2_OBJECT_FORCE_PLACEMENT },
};

static bool sc2_parse_xml_field(void *base, sc2XmlField_t const *fields, uint32_t num_fields, cstring_t name, cstring_t value) {
    if (!base || !fields || !name || !value || !*value)
        return false;
    FOR_LOOP(i, num_fields) {
        sc2XmlField_t const *field = &fields[i];
        char *out = (char *)base + field->offset;
        if (!sc2_streqi(name, field->name))
            continue;
        switch (field->type) {
            case SC2_XML_FIELD_DWORD:
                *(uint32_t *)out = (uint32_t)strtoul(value, NULL, 10);
                return true;
            case SC2_XML_FIELD_FLOAT:
                *(float *)out = strtof(value, NULL);
                return true;
            case SC2_XML_FIELD_STRING:
                snprintf(out, field->size, "%s", value);
                return true;
            case SC2_XML_FIELD_VEC3:
                return sc2_parse_vec3(value, (vec3_t *)out);
            case SC2_XML_FIELD_COLOR_ARGB:
                return sc2_parse_argb_color(value, (color32_t *)out);
            case SC2_XML_FIELD_COLOR_RGBA:
                return sc2_parse_rgba_color(value, (color32_t *)out);
            default: return false; /* BZ_FIELD_BOOL / BZ_FIELD_CSTR / BZ_FIELD_FOURCC not used in SC2 XML */
        }
    }
    return false;
}

/* Catalog scalar children share one DDX-style decoder; nested productions stay with their owning grammar. */
static bool sc2_parse_xml_child_field(void *base, sc2XmlField_t const *fields, uint32_t num_fields,
                                      xmlNode *node, cstring_t attr_name) {
    char value[256];

    if (!node || node->type != XML_ELEMENT_NODE || !sc2_xml_attr(node, attr_name, value, sizeof(value))) return false;
    return sc2_parse_xml_field(base, fields, num_fields, (cstring_t)node->name, value);
}

static void sc2_parse_object_field(sc2MapObject_t *object, sc2XmlField_t const *fields, uint32_t num_fields, cstring_t key, cstring_t value, bool *has_position) {
    if (sc2_parse_xml_field(object, fields, num_fields, key, value) &&
        (sc2_streqi(key, "Position") || sc2_streqi(key, "CameraTarget") ||
         sc2_streqi(key, "x") || sc2_streqi(key, "y")) &&
        has_position)
        *has_position = true;
}

static void sc2_parse_object_fields(sc2MapObject_t *object, sc2ObjectType_t type, cstring_t key, cstring_t value, bool *has_position) {
    sc2_parse_object_field(object, sc2_object_fields, SC2_ARRAY_LEN(sc2_object_fields), key, value, has_position);
    switch (type) {
        case SC2_OBJECT_UNIT:
            sc2_parse_object_field(object, sc2_unit_fields, SC2_ARRAY_LEN(sc2_unit_fields), key, value, has_position);
            break;
        case SC2_OBJECT_DOODAD:
            sc2_parse_object_field(object, sc2_doodad_fields, SC2_ARRAY_LEN(sc2_doodad_fields), key, value, has_position);
            break;
        case SC2_OBJECT_POINT:
            sc2_parse_object_field(object, sc2_point_fields, SC2_ARRAY_LEN(sc2_point_fields), key, value, has_position);
            break;
        case SC2_OBJECT_CAMERA:
            sc2_parse_object_field(object, sc2_camera_fields, SC2_ARRAY_LEN(sc2_camera_fields), key, value, has_position);
            break;
    }
}

static struct {
    cstring_t          name;
    sc2ObjectType_t type;
    bool            contains;
} const sc2_object_types[] = {
    { "ObjectUnit",   SC2_OBJECT_UNIT,   true }, { "Unit",   SC2_OBJECT_UNIT,   false },
    { "ObjectDoodad", SC2_OBJECT_DOODAD, true }, { "Doodad", SC2_OBJECT_DOODAD, false },
    { "ObjectPoint",  SC2_OBJECT_POINT,  true }, { "Point",  SC2_OBJECT_POINT,  false },
    { "ObjectCamera", SC2_OBJECT_CAMERA, true }, { "Camera", SC2_OBJECT_CAMERA, false },
};

static bool sc2_object_type(xmlNode *node, sc2ObjectType_t *type) {
    cstring_t name = (char const *)node->name;

    FOR_LOOP(i, SC2_ARRAY_LEN(sc2_object_types)) {
        if ((sc2_object_types[i].contains && sc2_contains_i(name, sc2_object_types[i].name)) ||
            (!sc2_object_types[i].contains && sc2_streqi(name, sc2_object_types[i].name))) {
            *type = sc2_object_types[i].type;
            return true;
        }
    }
    return false;
}

static void sc2_object_flag(sc2MapObject_t *object, xmlNode *node) {
    char index[64];
    char value[64];

    if (!object || !sc2_contains_i((char const *)node->name, "Flag"))
        return;
    if (!sc2_xml_attr(node, "Index", index, sizeof(index)) ||
        !sc2_xml_attr(node, "Value", value, sizeof(value)) ||
        !atoi(value))
        return;
    FOR_LOOP(i, SC2_ARRAY_LEN(sc2_object_flags)) {
        if (sc2_streqi(index, sc2_object_flags[i].name)) {
            object->flags |= sc2_object_flags[i].flag;
            return;
        }
    }
}

static void sc2_parse_object_node(xmlNode *node) {
    sc2MapObject_t object;
    bool has_position = false;
    sc2ObjectType_t type;
    char value[256];

    if (!node || node->type != XML_ELEMENT_NODE) return;
    if (!sc2_object_type(node, &type)) {
        for (xmlNode *child = node->children; child; child = child->next)
            sc2_parse_object_node(child);
        return;
    }
    memset(&object, 0, sizeof(object));
    object.scale = 1.0f;
    object.type = type;

    for (xmlAttr *attr = node->properties; attr; attr = attr->next) {
        xmlChar *text = xmlNodeListGetString(node->doc, attr->children, 1);
        if (text) {
            sc2_parse_object_fields(&object, type, (char const *)attr->name, (char const *)text, &has_position);
            xmlFree(text);
        }
    }
    for (xmlNode *child = node->children; child; child = child->next) {
        char index[64];
        if (child->type != XML_ELEMENT_NODE)
            continue;
        sc2_object_flag(&object, child);
        if (type == SC2_OBJECT_CAMERA &&
            sc2_contains_i((char const *)child->name, "CameraValue") &&
            sc2_xml_attr(child, "Index", index, sizeof(index)) &&
            sc2_xml_attr(child, "Value", value, sizeof(value))) {
            sc2_parse_object_field(&object,
                                   sc2_camera_value_fields,
                                   SC2_ARRAY_LEN(sc2_camera_value_fields),
                                   index,
                                   value,
                                   NULL);
            continue;
        }
        if (sc2_xml_content(child, value, sizeof(value))) {
            sc2_parse_object_fields(&object, type, (char const *)child->name, value, &has_position);
        }
    }

    if (has_position && (object.name[0] || object.model[0] ||
        (type==SC2_OBJECT_POINT && (object.type_name[0] || object.object_type[0])))) {
        if (sc2_map.num_objects < SC2_MAX_MAP_OBJECTS) {
            sc2_set_object_model(&object);
            sc2_map.objects[sc2_map.num_objects++] = object;
        }
    }
}

static void sc2_parse_objects(sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_xml(source, "Objects");
    if (!doc) doc = sc2_read_xml(source, "Objects.xml");
    if (!doc) return;
    sc2_parse_object_node(xmlDocGetRootElement(doc));
    xmlFreeDoc(doc);
}

static bool sc2_region_values(cstring_t text,float *out,uint32_t count) {
    if(!text||!out||!count)return false;
    for(uint32_t i=0;i<count;i++) { char *end; out[i]=strtof(text,&end); if(end==text||!isfinite(out[i]))return false; while(isspace((unsigned char)*end))end++; if(i+1<count){if(*end!=',')return false;text=end+1;}else {while(isspace((unsigned char)*end))end++;return *end=='\0';} }
    return false;
}
static void sc2_parse_regions(sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_xml(source, "Regions");
    if (!doc) doc = sc2_read_xml(source, "Regions.xml");
    if (!doc) return;
    for (xmlNode *n = xmlDocGetRootElement(doc)->children; n; n = n->next) {
        char id[32], name[96];
        if (n->type != XML_ELEMENT_NODE || !sc2_streqi((char const *)n->name,"region") ||
            !sc2_xml_attr(n,"id",id,sizeof(id))) continue;
        if (sc2_map.num_regions == SC2_MAX_MAP_REGIONS) { fprintf(stderr,"SC2 map: region capacity exhausted\n"); break; }
        sc2MapRegion_t *r=&sc2_map.regions[sc2_map.num_regions++];
        r->id=(uint32_t)strtoul(id,NULL,10); r->first_shape=sc2_map.num_region_shapes;
        for (xmlNode *c=n->children;c;c=c->next) {
            if (c->type != XML_ELEMENT_NODE) continue;
            if (sc2_streqi((char const *)c->name,"name") && sc2_xml_attr(c,"value",name,sizeof(name))) snprintf(r->name,sizeof(r->name),"%s",name);
            if (!sc2_streqi((char const *)c->name,"shape")) continue;
            char type[24]="rect"; sc2_xml_attr(c,"type",type,sizeof(type));
            bool positive=true;
            for(xmlNode *m=c->children;m;m=m->next) if(m->type==XML_ELEMENT_NODE&&sc2_streqi((char const *)m->name,"negative")) positive=false;
            float cx=0,cy=0,a=0,b=0; bool center=false,have_a=false,have_b=false,quad=false;
            for (xmlNode *v=c->children;v;v=v->next) {
                char value[128];
                if(v->type!=XML_ELEMENT_NODE||!sc2_xml_attr(v,"value",value,sizeof(value))) continue;
                float vals[4];
                if(sc2_streqi((char const *)v->name,"center")&&sc2_region_values(value,vals,2)){cx=vals[0];cy=vals[1];center=true;}
                else if(sc2_streqi((char const *)v->name,"width")&&sc2_region_values(value,vals,1)){a=vals[0];have_a=true;}
                else if(sc2_streqi((char const *)v->name,"height")&&sc2_region_values(value,vals,1)){b=vals[0];have_b=true;}
                else if(sc2_streqi((char const *)v->name,"radius")&&sc2_region_values(value,vals,1)){a=vals[0];have_a=true;}
                else if(sc2_streqi((char const *)v->name,"quad")&&sc2_region_values(value,vals,4)){cx=vals[0];cy=vals[1];a=vals[2];b=vals[3];quad=true;}
            }
            if (sc2_map.num_region_shapes == SC2_MAX_REGION_SHAPES) { fprintf(stderr,"SC2 map: shape capacity exhausted at region id=%u\n",r->id); continue; }
            sc2MapRegionShape_t *s=&sc2_map.region_shapes[sc2_map.num_region_shapes]; memset(s,0,sizeof(*s)); s->positive=positive;
            if(sc2_streqi(type,"circle")&&center&&have_a&&a>=0) { s->kind=2;s->x1=cx;s->y1=cy;s->x2=a; }
            else if(sc2_streqi(type,"diamond")&&center&&have_a&&have_b&&a>0&&b>0) { s->kind=3;s->x1=cx;s->y1=cy;s->x2=a*0.5f;s->y2=b*0.5f; }
            else if(sc2_streqi(type,"rect")&&quad) { s->kind=1;s->x1=MIN(cx,a);s->y1=MIN(cy,b);s->x2=MAX(cx,a);s->y2=MAX(cy,b); }
            else { fprintf(stderr,"SC2 map: malformed region shape id=%u type=%s\n",r->id,type);continue; }
            sc2_map.num_region_shapes++; r->shape_count++;
        }
    }
    xmlFreeDoc(doc);
}

/* Catalog layers override only supplied fields; absent values retain their dependency's definition. */
static void sc2_catalog_add_model(sc2Catalog_t *catalog, sc2CatalogModel_t const *src) {
    sc2CatalogModel_t *model = NULL;
    FOR_LOOP(i, catalog->models_count)
        if (!strcasecmp(catalog->models[i].id, src->id)) { model = &catalog->models[i]; break; }
    if (!model) {
        if (catalog->models_count >= SC2_MAX_CATALOG_MODELS) {
            fprintf(stderr, "SC2 catalog: model capacity exhausted at %s\n", src->id); return;
        }
        model = &catalog->models[catalog->models_count++]; model->variants = -1;
        snprintf(model->id, sizeof(model->id), "%s", src->id);
    }
    if (*src->parent) snprintf(model->parent, sizeof(model->parent), "%s", src->parent);
    if (src->token_mask & SC2_MODEL_TOKEN_RACE) { snprintf(model->race, sizeof(model->race), "%s", src->race); model->token_mask |= SC2_MODEL_TOKEN_RACE; }
    if (src->token_mask & SC2_MODEL_TOKEN_PREFIX) { snprintf(model->prefix, sizeof(model->prefix), "%s", src->prefix); model->token_mask |= SC2_MODEL_TOKEN_PREFIX; }
    if (src->token_mask & SC2_MODEL_TOKEN_COOP) { snprintf(model->coop, sizeof(model->coop), "%s", src->coop); model->token_mask |= SC2_MODEL_TOKEN_COOP; }
    if (src->token_mask & SC2_MODEL_TOKEN_BASE_KEY) { snprintf(model->base_key, sizeof(model->base_key), "%s", src->base_key); model->token_mask |= SC2_MODEL_TOKEN_BASE_KEY; }
    if (src->token_mask & SC2_MODEL_TOKEN_NAME) { snprintf(model->name, sizeof(model->name), "%s", src->name); model->token_mask |= SC2_MODEL_TOKEN_NAME; }
    if (*src->path) snprintf(model->path, sizeof(model->path), "%s", src->path);
    if (*src->image) snprintf(model->image,sizeof(model->image),"%s",src->image);
    if (src->variants >= 0) model->variants = src->variants;
    sc2_normalize_slashes(model->path);
}

static void sc2_catalog_add_sound(sc2Catalog_t *catalog, sc2CatalogSound_t const *src) {
    sc2CatalogSound_t *sound = NULL;
    FOR_LOOP(i, catalog->sounds_count)
        if (!strcasecmp(catalog->sounds[i].id, src->id)) { sound = &catalog->sounds[i]; break; }
    if (!sound) {
        if (catalog->sounds_count >= SC2_MAX_CATALOG_SOUNDS) {
            fprintf(stderr, "SC2 catalog: sound capacity exhausted at %s\n", src->id); return;
        }
        sound = &catalog->sounds[catalog->sounds_count++];
        snprintf(sound->id, sizeof(sound->id), "%s", src->id);
    }
    if (*src->parent) snprintf(sound->parent, sizeof(sound->parent), "%s", src->parent);
    if (*src->path) snprintf(sound->path, sizeof(sound->path), "%s", src->path);
    sc2_normalize_slashes(sound->path);
}

static void sc2_catalog_add_actor(sc2Catalog_t *catalog, cstring_t id, sc2CatalogActor_t const *source) {
    sc2CatalogActor_t *actor;

    if (!catalog || !id || !*id || !source) return;
    FOR_LOOP(i, catalog->actors_count) {
        if (!strcasecmp(catalog->actors[i].id, id)) {
            if (source->has_model) {
                snprintf(catalog->actors[i].model, sizeof(catalog->actors[i].model), "%s", source->model);
                catalog->actors[i].has_model = true;
            }
            if (source->has_footprint) {
                snprintf(catalog->actors[i].footprint, sizeof(catalog->actors[i].footprint), "%s", source->footprint);
                catalog->actors[i].has_footprint = true;
            }
            if (*source->parent) snprintf(catalog->actors[i].parent, sizeof(catalog->actors[i].parent), "%s", source->parent);
            if (*source->unit_name) snprintf(catalog->actors[i].unit_name, sizeof(catalog->actors[i].unit_name), "%s", source->unit_name);
            return;
        }
    }
    if (catalog->actors_count >= SC2_MAX_CATALOG_ACTORS) return;
    actor = &catalog->actors[catalog->actors_count++];
    *actor = *source;
    snprintf(actor->id, sizeof(actor->id), "%s", id);
}

static sc2XmlFlag_t const sc2_unit_flags[] = {
    { "Movable",   SC2_UNIT_FLAG_MOVABLE },
    { "Worker",    SC2_UNIT_FLAG_WORKER },
    { "Resource",  SC2_UNIT_FLAG_RESOURCE },
    { "Structure", SC2_UNIT_FLAG_STRUCTURE },
};

static uint32_t sc2_unit_flag(cstring_t name) {
    if (!name || !*name) return 0;
    FOR_LOOP(i, SC2_ARRAY_LEN(sc2_unit_flags))
        if (sc2_streqi(name, sc2_unit_flags[i].name)) return sc2_unit_flags[i].flag;
    return 0;
}

static sc2CatalogUnit_t *sc2_catalog_add_unit(sc2Catalog_t *catalog,
                                 cstring_t id,
                                 cstring_t actor_id,
                                 cstring_t footprint,
                                 cstring_t mover,
                                 uint32_t flags,
                                 float radius,
                                 bool has_radius,
                                 float height,
                                 bool has_height, sc2CatalogUnit_t const *src) {
    sc2CatalogUnit_t *unit;

    if (!catalog || !id || !*id)
        return NULL;
    FOR_LOOP(i, catalog->units_count) {
        if (!strcasecmp(catalog->units[i].id, id)) {
            if (src->string_mask & SC2_UNIT_STRING_ACTOR)
                snprintf(catalog->units[i].actor, sizeof(catalog->units[i].actor), "%s", src->actor);
            else if (actor_id && *actor_id)
                snprintf(catalog->units[i].actor, sizeof(catalog->units[i].actor), "%s", actor_id);
            if (src->string_mask & SC2_UNIT_STRING_FOOTPRINT)
                snprintf(catalog->units[i].footprint, sizeof(catalog->units[i].footprint), "%s", src->footprint);
            else if (footprint && *footprint)
                snprintf(catalog->units[i].footprint, sizeof(catalog->units[i].footprint), "%s", footprint);
            if (src->string_mask & SC2_UNIT_STRING_MOVER)
                snprintf(catalog->units[i].mover, sizeof(catalog->units[i].mover), "%s", src->mover);
            else if (mover && *mover)
                snprintf(catalog->units[i].mover, sizeof(catalog->units[i].mover), "%s", mover);
            if (src->string_mask & SC2_UNIT_STRING_SELECT_ALIAS)
                snprintf(catalog->units[i].select_alias, sizeof(catalog->units[i].select_alias), "%s", src->select_alias);
            catalog->units[i].string_mask |= src->string_mask;
            if (*src->name) snprintf(catalog->units[i].name,sizeof(catalog->units[i].name),"%s",src->name);
            if (src->has_armor) { catalog->units[i].armor=src->armor; catalog->units[i].has_armor=true; }
            if (src->has_shield_armor) { catalog->units[i].shield_armor=src->shield_armor; catalog->units[i].has_shield_armor=true; }
            if (*src->parent) snprintf(catalog->units[i].parent,sizeof(catalog->units[i].parent),"%s",src->parent);
            if (src->economy_mask & SC2_TECH_VALUE_MINERALS) catalog->units[i].mineral_cost=src->mineral_cost;
            if (src->economy_mask & SC2_TECH_VALUE_VESPENE) catalog->units[i].vespene_cost=src->vespene_cost;
            if (src->economy_mask & SC2_TECH_VALUE_BUILD_TIME) catalog->units[i].build_time=src->build_time;
            if (src->economy_mask & SC2_TECH_VALUE_RESOURCE_TYPE) snprintf(catalog->units[i].resource_type,sizeof(catalog->units[i].resource_type),"%s",src->resource_type);
            if (src->economy_mask & SC2_TECH_VALUE_RESOURCE_STATE) snprintf(catalog->units[i].resource_state,sizeof(catalog->units[i].resource_state),"%s",src->resource_state);
            catalog->units[i].economy_mask |= src->economy_mask;
            for (int r=0;r<SC2_TECH_RESOURCE_COUNT;r++) if (src->resource_dropoff_present_mask & (1u<<r)) {
                catalog->units[i].resource_dropoff_present_mask |= 1u<<r;
                catalog->units[i].resource_dropoff_mask = (catalog->units[i].resource_dropoff_mask & ~(1u<<r)) | (src->resource_dropoff_mask & (1u<<r));
            }
            if (src->built_on_present) {
                catalog->units[i].built_on_present=true;
                catalog->units[i].built_on_count=src->built_on_count;
                memcpy(catalog->units[i].built_on,src->built_on,sizeof(src->built_on));
            }
            catalog->units[i].source_root_index=src->source_root_index;
            for (int p=0;p<24;p++) if (src->property_mask & (1u<<p)) catalog->units[i].properties[p]=src->properties[p];
            catalog->units[i].property_mask |= src->property_mask;
            catalog->units[i].target_flags=(catalog->units[i].target_flags & ~src->target_mask) | src->target_flags;
            catalog->units[i].target_mask |= src->target_mask;
            for (int w=0;w<2;w++) { catalog->units[i].galaxy_flag_values[w]=(catalog->units[i].galaxy_flag_values[w]&~src->galaxy_flag_mask[w])|src->galaxy_flag_values[w]; catalog->units[i].galaxy_flag_mask[w]|=src->galaxy_flag_mask[w]; }
            catalog->units[i].galaxy_attribute_values=(catalog->units[i].galaxy_attribute_values&~src->galaxy_attribute_mask)|src->galaxy_attribute_values;
            catalog->units[i].galaxy_attribute_mask|=src->galaxy_attribute_mask;
            catalog->units[i].flags |= flags;
            if (has_radius) {
                catalog->units[i].has_radius = true;
                catalog->units[i].radius = radius;
            }
            if (has_height) {
                catalog->units[i].has_height = true;
                catalog->units[i].height = height;
            }
            return &catalog->units[i];
        }
    }
    if (catalog->units_count >= SC2_MAX_CATALOG_UNITS) { fprintf(stderr,"SC2 CUnit catalog full: dropped '%s'\n",id); return NULL; }
    unit = &catalog->units[catalog->units_count++];
    *unit = *src;
    snprintf(unit->id, sizeof(unit->id), "%s", id);
    snprintf(unit->actor, sizeof(unit->actor), "%s", actor_id ? actor_id : "");
    snprintf(unit->footprint, sizeof(unit->footprint), "%s", footprint ? footprint : "");
    snprintf(unit->mover, sizeof(unit->mover), "%s", mover ? mover : "");
    unit->string_mask = src->string_mask;
    unit->flags = flags;
    unit->has_radius = has_radius;
    unit->radius = has_radius ? radius : 0.0f;
    unit->has_height = has_height;
    unit->height = has_height ? height : 0.0f;
    unit->first_card = unit->last_card = 0;
    unit->first_link = unit->last_link = 0;
    return unit;
}

/* Later layers append after earlier ones, so resolution replays every definition in load order. */
static void sc2_catalog_add_links(sc2Catalog_t *catalog, sc2CatalogUnit_t *unit, sc2CatalogLink_t const *links, uint32_t count) {
    if (!unit) return;
    FOR_LOOP(i, count) {
        if (catalog->links_count + 1 >= SC2_MAX_CATALOG_LINKS) {
            fprintf(stderr, "SC2 CUnit array catalog full: dropped '%s' entries of '%s'\n", links[i].link, unit->id);
            return;
        }
        uint32_t n = ++catalog->links_count;
        catalog->links[n] = links[i]; catalog->links[n].next = 0;
        if (unit->last_link) catalog->links[unit->last_link].next = n; else unit->first_link = n;
        unit->last_link = n;
    }
}

static int sc2_unit_link_kind(cstring_t name) {
    if (sc2_streqi(name, "AbilArray")) return SC2_LINK_ABIL;
    if (sc2_streqi(name, "WeaponArray")) return SC2_LINK_WEAPON;
    if (sc2_streqi(name, "BehaviorArray")) return SC2_LINK_BEHAVIOR;
    if (sc2_streqi(name, "TechAliasArray")) return SC2_LINK_TECH_ALIAS;
    return -1;
}

static void sc2_catalog_add_terrain_tex(sc2Catalog_t *catalog, cstring_t id, cstring_t diffuse, cstring_t normal) {
    sc2CatalogTerrainTex_t *tex;

    if (!catalog || !id || !*id || !diffuse || !*diffuse) return;
    FOR_LOOP(i, catalog->terrain_tex_count) {
        if (!strcasecmp(catalog->terrain_tex[i].id, id)) {
            snprintf(catalog->terrain_tex[i].diffuse, sizeof(catalog->terrain_tex[i].diffuse), "%s", diffuse);
            snprintf(catalog->terrain_tex[i].normal, sizeof(catalog->terrain_tex[i].normal), "%s", normal ? normal : "");
            sc2_normalize_slashes(catalog->terrain_tex[i].diffuse);
            sc2_normalize_slashes(catalog->terrain_tex[i].normal);
            return;
        }
    }
    if (catalog->terrain_tex_count >= SC2_MAX_CATALOG_TERRAIN_TEX) return;
    tex = &catalog->terrain_tex[catalog->terrain_tex_count++];
    snprintf(tex->id, sizeof(tex->id), "%s", id);
    snprintf(tex->diffuse, sizeof(tex->diffuse), "%s", diffuse);
    snprintf(tex->normal, sizeof(tex->normal), "%s", normal ? normal : "");
    sc2_normalize_slashes(tex->diffuse);
    sc2_normalize_slashes(tex->normal);
}

static void sc2_catalog_add_cliff(sc2Catalog_t *catalog, cstring_t id, cstring_t mesh) {
    sc2CatalogCliff_t *cliff;

    if (!catalog || !id || !*id || !mesh || !*mesh) return;
    FOR_LOOP(i, catalog->cliffs_count) {
        if (!strcasecmp(catalog->cliffs[i].id, id)) {
            snprintf(catalog->cliffs[i].mesh, sizeof(catalog->cliffs[i].mesh), "%s", mesh);
            return;
        }
    }
    if (catalog->cliffs_count >= SC2_MAX_CATALOG_CLIFFS) return;
    cliff = &catalog->cliffs[catalog->cliffs_count++];
    snprintf(cliff->id, sizeof(cliff->id), "%s", id);
    snprintf(cliff->mesh, sizeof(cliff->mesh), "%s", mesh);
}

static void sc2_catalog_add_tile(sc2Catalog_t *catalog, cstring_t id, cstring_t model) {
    sc2CatalogTile_t *tile;

    if (!catalog || !id || !*id || !model || !*model) return;
    FOR_LOOP(i, catalog->tiles_count) {
        if (strcasecmp(catalog->tiles[i].id, id)) continue;
        snprintf(catalog->tiles[i].model, sizeof(catalog->tiles[i].model), "%s", model);
        sc2_normalize_slashes(catalog->tiles[i].model);
        return;
    }
    if (catalog->tiles_count >= SC2_MAX_CATALOG_TILES) return;
    tile = &catalog->tiles[catalog->tiles_count++];
    snprintf(tile->id, sizeof(tile->id), "%s", id);
    snprintf(tile->model, sizeof(tile->model), "%s", model);
    sc2_normalize_slashes(tile->model);
}

static void sc2_catalog_add_footprint(sc2Catalog_t *catalog,
                                      cstring_t id,
                                      float width,
                                      float height,
                                      float radius) {
    sc2CatalogFootprint_t *footprint;

    if (!catalog || !id || !*id || (width <= 0.0f && height <= 0.0f && radius <= 0.0f))
        return;
    if (radius <= 0.0f)
        radius = MAX(width, height) * 0.5f;
    if (width <= 0.0f)
        width = radius * 2.0f;
    if (height <= 0.0f)
        height = radius * 2.0f;
    FOR_LOOP(i, catalog->footprints_count) {
        if (!strcasecmp(catalog->footprints[i].id, id)) {
            catalog->footprints[i].width = width;
            catalog->footprints[i].height = height;
            catalog->footprints[i].radius = radius;
            return;
        }
    }
    if (catalog->footprints_count >= SC2_MAX_CATALOG_FOOTPRINTS) return;
    footprint = &catalog->footprints[catalog->footprints_count++];
    snprintf(footprint->id, sizeof(footprint->id), "%s", id);
    footprint->width = width;
    footprint->height = height;
    footprint->radius = radius;
}

static sc2CatalogModel_t const *sc2_catalog_model(sc2Catalog_t const *catalog, cstring_t id) {
    if (!catalog || !id || !*id) return NULL;
    FOR_LOOP(i, catalog->models_count) {
        if (!strcasecmp(catalog->models[i].id, id)) return &catalog->models[i];
    }
    return NULL;
}

static bool sc2_append_text(string_t out, uint32_t out_size, uint32_t *pos, cstring_t text) {
    uint32_t len;

    if (!out || !out_size || !pos || !text) return false;
    len = (uint32_t)strlen(text);
    if (*pos + len >= out_size) return false;
    memcpy(out + *pos, text, len);
    *pos += len;
    out[*pos] = '\0';
    return true;
}

typedef struct {
    char race[64], prefix[64], coop[64], base_key[64], name[64];
    uint8_t mask;
} sc2ModelTokens_t;

static bool sc2_catalog_expand_model_path_tokens(cstring_t path, cstring_t id,
                                                sc2ModelTokens_t const *tokens,
                                                string_t out, uint32_t out_size) {
    uint32_t pos = 0;

    if (!path || !*path || !id || !*id || !out || !out_size) return false;
    out[0] = '\0';
    for (cstring_t p = path; *p; ) {
        if (!strncmp(p, "##id##", 6)) {
            if (!sc2_append_text(out, out_size, &pos, id)) return false;
            p += 6;
        } else if (!strncmp(p, "##Race##", 8)) {
            if (!tokens || !(tokens->mask & SC2_MODEL_TOKEN_RACE) || !sc2_append_text(out, out_size, &pos, tokens->race)) return false;
            p += 8;
        } else if (!strncmp(p, "##Prefix##", 10)) {
            if (!tokens || !(tokens->mask & SC2_MODEL_TOKEN_PREFIX) || !sc2_append_text(out, out_size, &pos, tokens->prefix)) return false;
            p += 10;
        } else if (!strncmp(p, "##COOP##", 8)) {
            if (!tokens || !(tokens->mask & SC2_MODEL_TOKEN_COOP) || !sc2_append_text(out, out_size, &pos, tokens->coop)) return false;
            p += 8;
        } else if (!strncmp(p, "##baseKey##", 11)) {
            if (!tokens || !(tokens->mask & SC2_MODEL_TOKEN_BASE_KEY) || !sc2_append_text(out, out_size, &pos, tokens->base_key)) return false;
            p += 11;
        } else if (!strncmp(p, "##name##", 8)) {
            if (!tokens || !(tokens->mask & SC2_MODEL_TOKEN_NAME) || !sc2_append_text(out, out_size, &pos, tokens->name)) return false;
            p += 8;
        } else if (!strncmp(p, "##", 2)) {
            return false;
        } else {
            if (pos + 1 >= out_size) return false;
            out[pos++] = *p++;
            out[pos] = '\0';
        }
    }
    sc2_normalize_slashes(out);
    return out[0] != '\0';
}

static bool sc2_catalog_expand_model_path(cstring_t path, cstring_t id, cstring_t race,
                                          string_t out, uint32_t out_size) {
    sc2ModelTokens_t tokens = {0};
    if (race) { snprintf(tokens.race, sizeof(tokens.race), "%s", race); tokens.mask |= SC2_MODEL_TOKEN_RACE; }
    if (id) { snprintf(tokens.name, sizeof(tokens.name), "%s", id); tokens.mask |= SC2_MODEL_TOKEN_NAME; }
    return sc2_catalog_expand_model_path_tokens(path, id, &tokens, out, out_size);
}

static bool sc2_catalog_resolve_model_path_r(sc2Catalog_t const *catalog,
                                             sc2CatalogModel_t const *model,
                                             sc2ModelTokens_t *tokens,
                                             cstring_t *path,
                                             uint32_t depth) {
    if (!catalog || !model || depth > SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    if (!tokens || !path) return false;
    if (!*path && model->path[0]) *path = model->path;
    if (!(tokens->mask & SC2_MODEL_TOKEN_RACE) && (model->token_mask & SC2_MODEL_TOKEN_RACE)) { snprintf(tokens->race, sizeof(tokens->race), "%s", model->race); tokens->mask |= SC2_MODEL_TOKEN_RACE; }
    if (!(tokens->mask & SC2_MODEL_TOKEN_PREFIX) && (model->token_mask & SC2_MODEL_TOKEN_PREFIX)) { snprintf(tokens->prefix, sizeof(tokens->prefix), "%s", model->prefix); tokens->mask |= SC2_MODEL_TOKEN_PREFIX; }
    if (!(tokens->mask & SC2_MODEL_TOKEN_COOP) && (model->token_mask & SC2_MODEL_TOKEN_COOP)) { snprintf(tokens->coop, sizeof(tokens->coop), "%s", model->coop); tokens->mask |= SC2_MODEL_TOKEN_COOP; }
    if (!(tokens->mask & SC2_MODEL_TOKEN_BASE_KEY) && (model->token_mask & SC2_MODEL_TOKEN_BASE_KEY)) { snprintf(tokens->base_key, sizeof(tokens->base_key), "%s", model->base_key); tokens->mask |= SC2_MODEL_TOKEN_BASE_KEY; }
    if (!(tokens->mask & SC2_MODEL_TOKEN_NAME) && (model->token_mask & SC2_MODEL_TOKEN_NAME)) { snprintf(tokens->name, sizeof(tokens->name), "%s", model->name); tokens->mask |= SC2_MODEL_TOKEN_NAME; }
    if (model->parent[0]) {
        return sc2_catalog_resolve_model_path_r(catalog,
                                                sc2_catalog_model(catalog, model->parent),
                                                tokens,
                                                path,
                                                depth + 1);
    }
    return *path != NULL;
}

/* VariationCount selects numbered assets; the map's Variation is part of the model lookup key. */
static bool sc2_catalog_model_path(sc2Catalog_t const *catalog, cstring_t id, sc2MapObject_t *object) {
    sc2CatalogModel_t const *model = sc2_catalog_model(catalog, id), *cur = model;
    sc2ModelTokens_t tokens = {0};
    cstring_t path_template = NULL;
    char path[sizeof(object->model)];
    if (!sc2_catalog_resolve_model_path_r(catalog, model, &tokens, &path_template, 0) || !path_template ||
        !sc2_catalog_expand_model_path_tokens(path_template, id, &tokens, path, sizeof(path)))
        return false;
    FOR_LOOP(depth, SC2_MAX_CATALOG_PARENT_DEPTH) {
        if (!cur || cur->variants >= 0) break;
        cur = sc2_catalog_model(catalog, cur->parent);
    }
    if (cur && cur->variants > 0) {
        char *ext = strrchr(path, '.');
        char suffix[16];
        if (!ext) { fprintf(stderr, "SC2 catalog: model stem has no extension: %s\n", path); return false; }
        if (object->variation >= (uint32_t)cur->variants)
            fprintf(stderr, "SC2 catalog: variation %u exceeds count %d for %s; preserving requested asset\n", object->variation, cur->variants, id);
        /* The original path is a catalog stem, not an existing unsuffixed M3. */
        *ext = 0;
        snprintf(suffix, sizeof(suffix), "_%02u.m3", object->variation);
        strlcpy(object->model, path, sizeof(object->model));
        strlcat(object->model, suffix, sizeof(object->model));
    } else snprintf(object->model, sizeof(object->model), "%s", path);
    return true;
}

static cstring_t sc2_catalog_cliff_mesh(sc2Catalog_t const *catalog, cstring_t id) {
    if (!catalog || !id || !*id) return NULL;
    FOR_LOOP(i, catalog->cliffs_count) {
        if (!strcasecmp(catalog->cliffs[i].id, id)) return catalog->cliffs[i].mesh;
    }
    return NULL;
}

static bool sc2_cliff_mesh_exists(cstring_t mesh) {
    char path[256];

    if (!mesh || !*mesh) return false;
    snprintf(path, sizeof(path), "Assets\\Cliffs\\%s\\%s_ABBB_00.m3", mesh, mesh);
    return sc2_file_exists(path);
}

static cstring_t sc2_cliff_mesh_fallback(cstring_t name) {
    uint32_t len;

    if (!name || !*name) return NULL;
    if (sc2_cliff_mesh_exists(name)) return name;
    len = (uint32_t)strlen(name);
    if (len >= 6 && !strcasecmp(name + len - 6, "Cliff0") && sc2_cliff_mesh_exists("CliffNatural0"))
        return "CliffNatural0";
    if (len >= 6 && !strcasecmp(name + len - 6, "Cliff1") && sc2_cliff_mesh_exists("CliffMade0"))
        return "CliffMade0";
    return NULL;
}

static sc2CatalogActor_t const *sc2_catalog_actor(sc2Catalog_t const *catalog, cstring_t id) {
    if (!catalog || !id || !*id) return NULL;
    FOR_LOOP(i, catalog->actors_count) {
        if (!strcasecmp(catalog->actors[i].id, id)) return &catalog->actors[i];
    }
    return NULL;
}

static cstring_t sc2_catalog_actor_model_r(sc2Catalog_t const *catalog, cstring_t id, uint32_t depth) {
    sc2CatalogActor_t const *actor = sc2_catalog_actor(catalog, id);
    if (!actor || depth > SC2_MAX_CATALOG_PARENT_DEPTH) return NULL;
    if (actor->has_model) return actor->model[0] ? actor->model : NULL;
    if (*actor->parent) return sc2_catalog_actor_model_r(catalog, actor->parent, depth + 1);
    return NULL;
}

static cstring_t sc2_catalog_actor_model(sc2Catalog_t const *catalog, cstring_t id) {
    sc2CatalogActor_t const *actor = sc2_catalog_actor(catalog, id);
    cstring_t model = sc2_catalog_actor_model_r(catalog, id, 0);
    cstring_t unit_name = actor && actor->unit_name[0] ? actor->unit_name : actor ? actor->id : NULL;
    static char expanded[128];
    char const *token = model ? strstr(model, "##unitName##") : NULL;
    if (!model) model = actor ? actor->id : NULL;
    if (!model || !token) return model;
    size_t prefix = (size_t)(token - model);
    if (prefix >= sizeof(expanded)) prefix = sizeof(expanded) - 1;
    memcpy(expanded, model, prefix);
    expanded[prefix] = '\0';
    strncat(expanded, unit_name ? unit_name : "", sizeof(expanded) - strlen(expanded) - 1);
    strncat(expanded, token + strlen("##unitName##"), sizeof(expanded) - strlen(expanded) - 1);
    return expanded;
}

static cstring_t sc2_catalog_actor_footprint_r(sc2Catalog_t const *catalog, cstring_t id, uint32_t depth) {
    sc2CatalogActor_t const *actor = sc2_catalog_actor(catalog, id);
    if (!actor || depth > SC2_MAX_CATALOG_PARENT_DEPTH) return NULL;
    if (actor->has_footprint) return actor->footprint[0] ? actor->footprint : NULL;
    return *actor->parent ? sc2_catalog_actor_footprint_r(catalog, actor->parent, depth + 1) : NULL;
}

static cstring_t sc2_catalog_actor_footprint(sc2Catalog_t const *catalog, cstring_t id) {
    return sc2_catalog_actor_footprint_r(catalog, id, 0);
}

static sc2CatalogUnit_t const *sc2_catalog_unit(sc2Catalog_t const *catalog, cstring_t id) {
    if (!catalog || !id || !*id) return NULL;
    FOR_LOOP(i, catalog->units_count) {
        if (!strcasecmp(catalog->units[i].id, id)) return &catalog->units[i];
    }
    return NULL;
}

static sc2CatalogFootprint_t const *sc2_catalog_footprint(sc2Catalog_t const *catalog, cstring_t id) {
    if (!catalog || !id || !*id) return NULL;
    FOR_LOOP(i, catalog->footprints_count) {
        if (!strcasecmp(catalog->footprints[i].id, id)) return &catalog->footprints[i];
    }
    return NULL;
}

static cstring_t sc2_catalog_terrain_diffuse(sc2Catalog_t const *catalog, cstring_t id, cstring_t *normal) {
    char key[64];

    if (normal) *normal = NULL;
    if (!catalog || !id || !*id) return NULL;
    snprintf(key, sizeof(key), "%s", id);
    if (sc2_has_extension_i(key, ".dds")) {
        char *ext = strrchr(key, '.');
        if (ext) *ext = '\0';
    }
    FOR_LOOP(i, catalog->terrain_tex_count) {
        if (!strcasecmp(catalog->terrain_tex[i].id, key)) {
            if (normal) *normal = catalog->terrain_tex[i].normal;
            return catalog->terrain_tex[i].diffuse;
        }
    }
    return NULL;
}

static bool sc2_terrain_texture_path_from_tileset(cstring_t id,
                                                  string_t diffuse,
                                                  uint32_t diffuse_size,
                                                  string_t normal,
                                                  uint32_t normal_size) {
    char suffix[128];
    char path[256];
    uint32_t tile_len;

    if (!id || !*id || !sc2_map.t3Terrain.tile_set[0] || !diffuse || !normal)
        return false;
    tile_len = (uint32_t)strlen(sc2_map.t3Terrain.tile_set);
    if (strncasecmp(id, sc2_map.t3Terrain.tile_set, tile_len) || !id[tile_len])
        return false;
    sc2_camel_to_underscore(id + tile_len, suffix, sizeof(suffix));
    snprintf(path, sizeof(path), "Assets\\Textures\\%s_%s.dds", sc2_map.t3Terrain.tile_set, suffix);
    if (!sc2_file_exists(path))
        return false;
    snprintf(diffuse, diffuse_size, "%s", path);
    snprintf(path, sizeof(path), "Assets\\Textures\\%s_%sNormal.dds", sc2_map.t3Terrain.tile_set, suffix);
    snprintf(normal, normal_size, "%s", sc2_file_exists(path) ? path : diffuse);
    return true;
}

static sc2XmlField_t const sc2_catalog_model_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogModel_t, "Model", path),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogModel_t, "Image", image),
    SC2_STRUCT_XML_FIELD(sc2CatalogModel_t, "VariationCount", variants, SC2_XML_FIELD_DWORD),
};

static sc2XmlField_t const sc2_catalog_sound_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogSound_t, "AssetArray", path),
};

static sc2XmlField_t const sc2_catalog_actor_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogActor_t, "PortraitModel", portrait),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogActor_t, "UnitIcon", icon),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogActor_t, "Model", model),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogActor_t, "Footprint", footprint),
};

static sc2XmlField_t const sc2_catalog_unit_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogUnit_t, "Name", name),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogUnit_t, "SelectAlias", select_alias),
    SC2_STRUCT_XML_FIELD(sc2CatalogUnit_t, "LifeArmor", armor, SC2_XML_FIELD_FLOAT),
    SC2_STRUCT_XML_FIELD(sc2CatalogUnit_t, "ShieldArmor", shield_armor, SC2_XML_FIELD_FLOAT),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogUnit_t, "Actor", actor),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogUnit_t, "Footprint", footprint),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogUnit_t, "Mover", mover),
    SC2_STRUCT_XML_FIELD(sc2CatalogUnit_t, "Radius", radius, SC2_XML_FIELD_FLOAT),
    SC2_STRUCT_XML_FIELD(sc2CatalogUnit_t, "Height", height, SC2_XML_FIELD_FLOAT),
};

static sc2XmlField_t const sc2_catalog_terrain_tex_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogTerrainTex_t, "Texture", diffuse),
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogTerrainTex_t, "Normalmap", normal),
};

static sc2XmlField_t const sc2_catalog_cliff_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogCliff_t, "CliffMesh", mesh),
};

static sc2XmlField_t const sc2_catalog_tile_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogTile_t, "Material", model),
};

static void sc2_model_set_token(sc2CatalogModel_t *model, cstring_t token, cstring_t value) {
    if (sc2_streqi(token, "Race")) { snprintf(model->race, sizeof(model->race), "%s", value); model->token_mask |= SC2_MODEL_TOKEN_RACE; }
    else if (sc2_streqi(token, "Prefix")) { snprintf(model->prefix, sizeof(model->prefix), "%s", value); model->token_mask |= SC2_MODEL_TOKEN_PREFIX; }
    else if (sc2_streqi(token, "COOP")) { snprintf(model->coop, sizeof(model->coop), "%s", value); model->token_mask |= SC2_MODEL_TOKEN_COOP; }
    else if (sc2_streqi(token, "baseKey")) { snprintf(model->base_key, sizeof(model->base_key), "%s", value); model->token_mask |= SC2_MODEL_TOKEN_BASE_KEY; }
    else if (sc2_streqi(token, "name")) { snprintf(model->name, sizeof(model->name), "%s", value); model->token_mask |= SC2_MODEL_TOKEN_NAME; }
}

static void sc2_parse_model_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        sc2CatalogModel_t model = { .variants = -1 };
        if (node->type != XML_ELEMENT_NODE || !sc2_contains_i((char const *)node->name, "CModel")) continue;
        if (!sc2_xml_attr(node, "id", model.id, sizeof(model.id))) continue;
        sc2_xml_attr(node, "parent", model.parent, sizeof(model.parent));
        if (sc2_xml_has_attr(node, "Race")) {
            sc2_xml_attr(node, "Race", model.race, sizeof(model.race));
            model.token_mask |= SC2_MODEL_TOKEN_RACE;
        }
        if (sc2_xml_has_attr(node, "Prefix")) {
            sc2_xml_attr(node, "Prefix", model.prefix, sizeof(model.prefix));
            model.token_mask |= SC2_MODEL_TOKEN_PREFIX;
        }
        if (sc2_xml_has_attr(node, "COOP")) {
            sc2_xml_attr(node, "COOP", model.coop, sizeof(model.coop));
            model.token_mask |= SC2_MODEL_TOKEN_COOP;
        }
        if (sc2_xml_has_attr(node, "baseKey")) {
            sc2_xml_attr(node, "baseKey", model.base_key, sizeof(model.base_key));
            model.token_mask |= SC2_MODEL_TOKEN_BASE_KEY;
        }
        if (sc2_xml_has_attr(node, "name")) {
            sc2_xml_attr(node, "name", model.name, sizeof(model.name));
            model.token_mask |= SC2_MODEL_TOKEN_NAME;
        }
        for (xmlNode *child = node->children; child; child = child->next) {
            if (child->type == XML_PI_NODE && sc2_streqi((cstring_t)child->name, "token")) {
                char token[64], value[64];
                if (!sc2_xml_attr(child, "id", token, sizeof(token)) ||
                    !sc2_xml_has_attr(child, "value")) continue;
                value[0] = '\0';
                (void)sc2_xml_attr(child, "value", value, sizeof(value));
                sc2_model_set_token(&model, token, value);
            } else {
                sc2_parse_xml_child_field(&model, sc2_catalog_model_fields,
                                          SC2_ARRAY_LEN(sc2_catalog_model_fields), child, "value");
            }
        }
        sc2_catalog_add_model(catalog, &model);
    }
}

#ifdef BZ_TESTS
bool SC2_TestModelDataDefaultSkipsPI(cstring_t xml) {
    xmlDoc *plain;
    bool has_pi = false;
    if (!xml) return false;
    plain = xmlReadMemory(xml, (int)strlen(xml), "plain.xml", NULL, XML_PARSE_RECOVER);
    if (!plain) return false;
    for (xmlNode *element = xmlDocGetRootElement(plain)->children; element; element = element->next)
        for (xmlNode *child = element->children; child; child = child->next)
            if (child->type == XML_PI_NODE) has_pi = true;
    xmlFreeDoc(plain);
    return !has_pi;
}

bool SC2_TestResolveModelDataPath(cstring_t xml, cstring_t model_id, string_t output, uint32_t output_size) {
    xmlDoc *doc;
    sc2Catalog_t *catalog = NULL;
    sc2MapObject_t object = {0};
    bool ok = false;
    if (!xml || !model_id || !output || !output_size) return false;
    output[0] = '\0';
    doc = xmlReadMemory(xml, (int)strlen(xml), "tokens.xml", NULL,
                        XML_PARSE_RECOVER | XML_PARSE_RETAIN_PI);
    if (!doc) return false;
    catalog = (sc2Catalog_t *)calloc(1, sizeof(*catalog));
    if (!catalog) { xmlFreeDoc(doc); return false; }
    sc2_parse_model_catalog_doc(catalog, doc);
    if (sc2_catalog_model_path(catalog, model_id, &object)) {
        snprintf(output, output_size, "%s", object.model);
        ok = true;
    }
    free(catalog);
    xmlFreeDoc(doc);
    return ok;
}
#endif

static void sc2_parse_sound_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        sc2CatalogSound_t sound = {0};
        if (node->type != XML_ELEMENT_NODE || !sc2_streqi((char const *)node->name, "CSound")) continue;
        if (!sc2_xml_attr(node, "id", sound.id, sizeof(sound.id))) continue;
        sc2_xml_attr(node, "parent", sound.parent, sizeof(sound.parent));
        for (xmlNode *child = node->children; child; child = child->next)
            sc2_parse_xml_child_field(&sound, sc2_catalog_sound_fields, SC2_ARRAY_LEN(sc2_catalog_sound_fields), child, "File");
        sc2_catalog_add_sound(catalog, &sound);
    }
}

static void sc2_parse_model_catalog_file(sc2Catalog_t *catalog, cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\ModelData.xml");

    sc2_parse_model_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_model_catalog_source(sc2Catalog_t *catalog, sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_map_catalog_xml(source, "GameData\\ModelData.xml");

    sc2_parse_model_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_actor_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root;

    if (!doc) return;
    root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        char id[64];
        char unit_name[64] = "";
        sc2CatalogActor_t actor = {0};
        bool actor_node;

        if (node->type != XML_ELEMENT_NODE) continue;
        actor_node = sc2_contains_i((char const *)node->name, "CActorUnit") ||
                     sc2_contains_i((char const *)node->name, "CActorDoodad");
        if (!actor_node || !sc2_xml_attr(node, "id", id, sizeof(id))) continue;
        sc2_xml_attr(node, "unitName", unit_name, sizeof(unit_name));
        snprintf(actor.unit_name, sizeof(actor.unit_name), "%s", unit_name);
        sc2_xml_attr(node, "parent", actor.parent, sizeof(actor.parent));
        for (xmlNode *child=node->children;child;child=child->next) {
            sc2_parse_xml_child_field(&actor,sc2_catalog_actor_fields,SC2_ARRAY_LEN(sc2_catalog_actor_fields),child,"value");
            if (sc2_streqi((cstring_t)child->name, "Model") &&
                (sc2_xml_has_attr(child, "value") || sc2_xml_has_attr(child, "Value"))) actor.has_model = true;
            if (sc2_streqi((cstring_t)child->name, "Footprint") &&
                (sc2_xml_has_attr(child, "value") || sc2_xml_has_attr(child, "Value"))) actor.has_footprint = true;
            if (sc2_streqi((cstring_t)child->name,"Wireframe"))
                for (xmlNode *image=child->children;image;image=image->next)
                    if (sc2_streqi((cstring_t)image->name,"Image")) sc2_xml_attr(image,"value",actor.wireframe,sizeof(actor.wireframe));
        }
        sc2_catalog_add_actor(catalog, id, &actor);
        if (unit_name[0]) sc2_catalog_add_actor(catalog, unit_name, &actor);
        for (uint32_t i=0;i<catalog->actors_count;i++) {
            sc2CatalogActor_t *dst=&catalog->actors[i];
            if (strcmp(dst->id,id) && (!unit_name[0] || strcmp(dst->id,unit_name))) continue;
            #define SC2_ACTOR_COPY(field) if (*actor.field) snprintf(dst->field,sizeof(dst->field),"%s",actor.field)
            SC2_ACTOR_COPY(parent); SC2_ACTOR_COPY(portrait); SC2_ACTOR_COPY(icon); SC2_ACTOR_COPY(wireframe);
            #undef SC2_ACTOR_COPY
        }
    }
}

static void sc2_parse_actor_catalog_file(sc2Catalog_t *catalog, cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\ActorData.xml");

    sc2_parse_actor_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_actor_catalog_source(sc2Catalog_t *catalog, sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_map_catalog_xml(source, "GameData\\ActorData.xml");

    sc2_parse_actor_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

/* Property slots are the native c_unitProp indices; omitted scalar fields inherit. */
static cstring_t const sc2_unit_property_fields[24] = {
    "LifeStart", NULL, "LifeMax", "LifeRegenRate", "EnergyStart", NULL, "EnergyMax", "EnergyRegenRate",
    "ShieldStart", NULL, "ShieldMax", "ShieldRegenRate", NULL, NULL, NULL, NULL, NULL, NULL,
    "Acceleration", "Height", "Speed", "TurningRate", NULL, "Radius"
};

static int sc2_unit_property_index(cstring_t name) {
    FOR_LOOP(i, SC2_ARRAY_LEN(sc2_unit_property_fields))
        if (sc2_unit_property_fields[i] && sc2_streqi(name, sc2_unit_property_fields[i])) return (int)i;
    /* Retail Liberty uses plural shield vitals; keep singular fixture/profile spellings. */
    if (sc2_streqi(name, "ShieldsStart")) return 8;
    if (sc2_streqi(name, "ShieldsMax")) return 10;
    return -1;
}

static sc2XmlField_t const sc2_button_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2ButtonFace_t, "Icon", icon),
    SC2_STRUCT_XML_STRING_FIELD(sc2ButtonFace_t, "Name", name),
    SC2_STRUCT_XML_STRING_FIELD(sc2ButtonFace_t, "Tooltip", tooltip),
    SC2_STRUCT_XML_STRING_FIELD(sc2ButtonFace_t, "Hotkey", hotkey),
};
static sc2XmlField_t const sc2_weapon_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2WeaponPresentation_t, "Effect", effect),
    SC2_STRUCT_XML_STRING_FIELD(sc2WeaponPresentation_t, "DisplayEffect", display_effect),
    SC2_STRUCT_XML_STRING_FIELD(sc2WeaponPresentation_t, "TargetFilters", target_filters),
    SC2_STRUCT_XML_STRING_FIELD(sc2WeaponPresentation_t, "Icon", icon),
    SC2_STRUCT_XML_FIELD(sc2WeaponPresentation_t, "Range", range, SC2_XML_FIELD_FLOAT),
    SC2_STRUCT_XML_FIELD(sc2WeaponPresentation_t, "MinimumRange", minimum_range, SC2_XML_FIELD_FLOAT),
    SC2_STRUCT_XML_FIELD(sc2WeaponPresentation_t, "Period", period, SC2_XML_FIELD_FLOAT),
    SC2_STRUCT_XML_STRING_FIELD(sc2WeaponPresentation_t, "AcquireFilters", acquire_filters),
};
static sc2XmlField_t const sc2_card_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CardButton_t, "Face", face),
    SC2_STRUCT_XML_STRING_FIELD(sc2CardButton_t, "Type", type),
    SC2_STRUCT_XML_STRING_FIELD(sc2CardButton_t, "AbilCmd", abilcmd),
    SC2_STRUCT_XML_STRING_FIELD(sc2CardButton_t, "Submenu", submenu),
    SC2_STRUCT_XML_STRING_FIELD(sc2CardButton_t, "SubmenuCardId", submenu),
    SC2_STRUCT_XML_FIELD(sc2CardButton_t, "Row", row, SC2_XML_FIELD_DWORD),
    SC2_STRUCT_XML_FIELD(sc2CardButton_t, "Column", column, SC2_XML_FIELD_DWORD),
};

#include "sc2_combat_catalog.h"
static void sc2_finalize_legacy_target_filters(sc2Catalog_t *catalog);

static void sc2_parse_presentation_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    sc2_parse_combat_catalog_doc(catalog,doc);
    xmlNode *root=xmlDocGetRootElement(doc);
    for (xmlNode *node=root ? root->children : NULL; node; node=node->next) {
        char id[64], parent[64];
        cstring_t tag=(cstring_t)node->name;
        if (sc2_contains_i(tag,"CMover")) {
            if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
                char is_default[8];
                if (!sc2_xml_attr(node,"default",is_default,sizeof(is_default)) || !atoi(is_default)) continue;
                snprintf(id,sizeof(id),"$%s",tag);
            }
            sc2CatalogMover_t *mover=NULL;
            FOR_LOOP(i,catalog->movers_count) if (!strcmp(catalog->movers[i].id,id)) { mover=&catalog->movers[i]; break; }
            if (!mover) {
                if (catalog->movers_count==SC2_ARRAY_LEN(catalog->movers)) { fprintf(stderr,"SC2 mover catalog full: %s\n",id); continue; }
                mover=&catalog->movers[catalog->movers_count++]; snprintf(mover->id,sizeof(mover->id),"%s",id);
            }
            snprintf(mover->class_name,sizeof(mover->class_name),"%s",tag);
            if (sc2_xml_attr(node,"parent",parent,sizeof(parent))) snprintf(mover->parent,sizeof(mover->parent),"%s",parent);
            for (xmlNode *phase=node->children;phase;phase=phase->next) {
                char driver[32];
                if (sc2_xml_attr(phase,"Driver",driver,sizeof(driver))) {
                    if (!strcmp(driver,"Ballistic")) mover->driver=SC2_COMBAT_MOVER_BALLISTIC;
                    else if (!strcmp(driver,"Guided")) mover->driver=SC2_COMBAT_MOVER_GUIDED;
                    mover->fields|=16;
                }
                char phase_value[64];
                if (sc2_xml_attr(phase,"MaxSpeed",phase_value,sizeof(phase_value))) { mover->max_speed=strtof(phase_value,NULL); mover->fields|=1; }
                if (sc2_xml_attr(phase,"Acceleration",phase_value,sizeof(phase_value))) { mover->acceleration=strtof(phase_value,NULL); mover->fields|=2; }
                if (sc2_xml_attr(phase,"FlightTime",phase_value,sizeof(phase_value))) { mover->flight_time=strtof(phase_value,NULL); mover->fields|=4; }
                if (sc2_xml_attr(phase,"Gravity",phase_value,sizeof(phase_value))) { mover->gravity=strtof(phase_value,NULL); mover->fields|=8; }
                for (xmlNode *field=phase->children;field;field=field->next) {
                char value[64];
                if (sc2_streqi((cstring_t)field->name,"MaxSpeed") && sc2_xml_attr(field,"value",value,sizeof(value))) { mover->max_speed=strtof(value,NULL); mover->fields|=1; }
                else if (sc2_streqi((cstring_t)field->name,"Acceleration") && sc2_xml_attr(field,"value",value,sizeof(value))) { mover->acceleration=strtof(value,NULL); mover->fields|=2; }
                else if (sc2_streqi((cstring_t)field->name,"FlightTime") && sc2_xml_attr(field,"value",value,sizeof(value))) { mover->flight_time=strtof(value,NULL); mover->fields|=4; }
                else if (sc2_streqi((cstring_t)field->name,"Gravity") && sc2_xml_attr(field,"value",value,sizeof(value))) { mover->gravity=strtof(value,NULL); mover->fields|=8; }
                }
            }
            continue;
        }
        bool button=sc2_streqi(tag,"CButton"), weapon=sc2_contains_i(tag,"CWeapon");
        uint8_t weapon_class=sc2_streqi(tag,"CWeapon") ? SC2_WEAPON_CLASS_BASE :
            sc2_streqi(tag,"CWeaponLegacy") ? SC2_WEAPON_CLASS_LEGACY :
            sc2_streqi(tag,"CWeaponStrafe") ? SC2_WEAPON_CLASS_STRAFE : SC2_WEAPON_CLASS_NONE;
        if (!button && !weapon) continue;
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
            char def[8];
            if (!sc2_xml_attr(node,"default",def,sizeof(def)) || !atoi(def)) continue;
            snprintf(id,sizeof(id),"$%s",tag);
        }
        void *row=NULL;
        uint32_t *count=button ? &catalog->buttons_count : &catalog->weapons_count;
        size_t stride=button ? sizeof(catalog->buttons[0]) : sizeof(catalog->weapons[0]);
        void *rows=button ? (void *)catalog->buttons : (void *)catalog->weapons;
        uint32_t capacity=button ? SC2_ARRAY_LEN(catalog->buttons) : SC2_ARRAY_LEN(catalog->weapons);
        for (uint32_t i=0;i<*count;i++) if (!strcmp((char *)rows+i*stride,id)) { row=(char *)rows+i*stride; break; }
        if (!row) {
            if (*count==capacity) { fprintf(stderr,"SC2 %s catalog full: '%s'\n",tag,id); continue; }
            row=(char *)rows+(*count)++*stride;
            snprintf(row,64,"%s",id);
        }
        if (sc2_xml_attr(node,"parent",parent,sizeof(parent))) snprintf((char *)row+64,64,"%s",parent);
        uint32_t weapon_index=weapon ? (uint32_t)((sc2WeaponPresentation_t *)row-catalog->weapons) : 0;
        if (weapon && weapon_class) {
            if (catalog->weapon_classes[weapon_index] && catalog->weapon_classes[weapon_index]!=weapon_class) {
                fprintf(stderr,"SC2 weapon '%s' changes catalog class\n",id);
                catalog->weapon_classes[weapon_index]=SC2_WEAPON_CLASS_NONE;
            } else catalog->weapon_classes[weapon_index]=weapon_class;
        }
        for (xmlNode *child=node->children;child;child=child->next) {
            if (button) sc2_parse_xml_child_field(row,sc2_button_fields,SC2_ARRAY_LEN(sc2_button_fields),child,"value");
            else if (weapon) {
                char value[8];
                if (sc2_streqi((cstring_t)child->name,"Marker")) {
                    sc2WeaponPresentation_t *weapon_row=(sc2WeaponPresentation_t *)row;
                    weapon_row->marker_present=true;
                    catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_MARKER;
                    weapon_row->marker_link_present=sc2_xml_attr(child,"Link",weapon_row->marker_link,sizeof(weapon_row->marker_link));
                    for (xmlNode *flag=child->children;flag;flag=flag->next) {
                        char index[32], enabled[8];
                        uint32_t bit=0;
                        if (!sc2_streqi((cstring_t)flag->name,"MatchFlags")) continue;
                        if (!sc2_xml_attr(flag,"index",index,sizeof(index)) || !sc2_xml_attr(flag,"value",enabled,sizeof(enabled))) { weapon_row->marker_invalid=true; continue; }
                        if (!strcmp(index,"Link")) bit=SC2_COMBAT_MARKER_MATCH_LINK;
                        else if (!strcmp(index,"Id")) bit=SC2_COMBAT_MARKER_MATCH_ID;
                        if (!bit) { weapon_row->marker_invalid=true; continue; }
                        weapon_row->marker_match_mask|=bit;
                        if (atoi(enabled)) weapon_row->marker_match_flags|=bit;
                        else weapon_row->marker_match_flags&=~bit;
                    }
                    continue;
                }
                bool has_value=sc2_xml_attr(child,"value",value,sizeof(value));
                if (!has_value && sc2_streqi((cstring_t)child->name,"Effect") && sc2_xml_has_attr(child,"value")) {
                    ((sc2WeaponPresentation_t *)row)->effect[0]='\0';
                    catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_EFFECT;
                } else if (has_value) {
                    if (sc2_streqi((cstring_t)child->name,"Effect")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_EFFECT;
                    else if (sc2_streqi((cstring_t)child->name,"DisplayEffect")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_DISPLAY_EFFECT;
                    else if (sc2_streqi((cstring_t)child->name,"TargetFilters")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_TARGET_FILTERS;
                    else if (sc2_streqi((cstring_t)child->name,"Icon")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_ICON;
                    else if (sc2_streqi((cstring_t)child->name,"Range")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_RANGE;
                    else if (sc2_streqi((cstring_t)child->name,"Period")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_PERIOD;
                    else if (sc2_streqi((cstring_t)child->name,"MinimumRange")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_MINIMUM_RANGE;
                    else if (sc2_streqi((cstring_t)child->name,"AcquireFilters")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_ACQUIRE_FILTERS;
                    else if (sc2_streqi((cstring_t)child->name,"Options")) catalog->weapon_fields[weapon_index]|=SC2_WEAPON_FIELD_OPTIONS;
                }
                sc2_parse_xml_child_field(row,sc2_weapon_fields,SC2_ARRAY_LEN(sc2_weapon_fields),child,"value");
                if (weapon && sc2_streqi((cstring_t)child->name,"Options")) {
                    char option[64],enabled[8];
                    if (sc2_xml_attr(child,"index",option,sizeof(option)) && sc2_xml_attr(child,"value",enabled,sizeof(enabled))) {
                        if (!strcmp(option,"Disabled")) { ((sc2WeaponPresentation_t *)row)->disabled=atoi(enabled)!=0; ((sc2WeaponPresentation_t *)row)->options_mask|=1; }
                        else if (!strcmp(option,"ContinuousScan")) { ((sc2WeaponPresentation_t *)row)->continuous_scan=atoi(enabled)!=0; ((sc2WeaponPresentation_t *)row)->options_mask|=2; }
                        else if (!strcmp(option,"RequireEnabledAttackAbil")) { ((sc2WeaponPresentation_t *)row)->require_enabled_attack_ability=atoi(enabled)!=0; ((sc2WeaponPresentation_t *)row)->options_mask|=4; }
                    }
                }
            }

        }
    }
}

static void sc2_parse_unit_cards(sc2Catalog_t *catalog, sc2CatalogUnit_t *unit, xmlNode *node) {
    for (xmlNode *layout=node->children;layout;layout=layout->next) {
        char index[64], card_id[64]="";
        if (!sc2_streqi((cstring_t)layout->name,"CardLayouts")) continue;
        sc2_xml_attr(layout,"CardId",card_id,sizeof(card_id));
        uint32_t slot=0;
        for (xmlNode *child=layout->children;child;child=child->next) {
            if (!sc2_streqi((cstring_t)child->name,"LayoutButtons")) continue;
            if (catalog->cards_count+1==SC2_ARRAY_LEN(catalog->cards)) { fprintf(stderr,"SC2 command cards full: '%s'\n",unit->id); return; }
            sc2CatalogCard_t *card=&catalog->cards[++catalog->cards_count];
            snprintf(card->card_id,sizeof(card->card_id),"%s",card_id);
            card->index_present=sc2_xml_attr(child,"index",index,sizeof(index));
            if (card->index_present) {
                char *end=NULL;
                unsigned long parsed=strtoul(index,&end,10);
                card->button.index=(!index[0] || !end || *end || parsed>=UINT32_MAX) ? UINT32_MAX : (uint32_t)parsed;
                if (card->button.index<UINT32_MAX) slot=MAX(slot,card->button.index+1u);
            } else card->button.index=slot++;
            for (uint32_t i=0;i<SC2_ARRAY_LEN(sc2_card_fields);i++) {
                char value[256];
                if (sc2_xml_attr(child,sc2_card_fields[i].name,value,sizeof(value)))
                    sc2_parse_xml_field(&card->button,sc2_card_fields,SC2_ARRAY_LEN(sc2_card_fields),sc2_card_fields[i].name,value);
            }
            card->button.row_present=sc2_xml_attr(child,"Row",index,sizeof(index));
            card->button.column_present=sc2_xml_attr(child,"Column",index,sizeof(index));
            card->button.removed=sc2_xml_attr(child,"removed",index,sizeof(index)) && atoi(index);
            if (unit->last_card) catalog->cards[unit->last_card].next=catalog->cards_count;
            else unit->first_card=catalog->cards_count;
            unit->last_card=catalog->cards_count;
        }
    }
}

/* ETargetFilter bit numbers from retail TriggerLibs/GameData/Game.galaxy. */
static int sc2_catalog_target_bit(cstring_t name) {
    static struct { cstring_t name; int bit; } const fields[]={
        {"Self",0},{"Player",1},{"Ally",2},{"Neutral",3},{"Enemy",4},
        {"Air",5},{"Ground",6},{"Light",7},{"Armored",8},{"Biological",9},{"Robotic",10},
        {"Mechanical",11},{"Psionic",12},{"Massive",13},{"Structure",14},{"Hover",15},
        {"Heroic",16},{"Worker",18},{"RawResource",19},{"Resource",19},{"HarvestableResource",20},{"Missile",21},
        {"Destructible",22},{"Item",23},{"Uncommandable",24},{"CanHaveEnergy",25},{"CanHaveShields",26},
        {"PreventDefeat",27},{"PreventReveal",28},{"Buried",29},{"Cloaked",30},{"Visible",31},{"Stasis",32},
        {"UnderConstruction",33},{"Dead",34},{"Revivable",35},{"PlayerRevivable",35},{"Hidden",36},
        {"Hallucination",37},{"Invulnerable",38},{"HasEnergy",39},{"HasShields",40},
        {"Benign",SC2_TARGET_BENIGN},{"Passive",SC2_TARGET_PASSIVE},{"Detector",SC2_TARGET_DETECTOR},
        {"Radar",SC2_TARGET_RADAR},{"Stunned",SC2_TARGET_STUNNED},{"Summoned",SC2_TARGET_SUMMONED},
        {"Unstoppable",SC2_TARGET_UNSTOPPABLE},{"Outer",SC2_TARGET_OUTER},{"Resistant",SC2_TARGET_RESISTANT},
        {"Silenced",SC2_TARGET_SILENCED},{"Dazed",SC2_TARGET_DAZED},{"MapBoss",SC2_TARGET_MAP_BOSS},
        {"Decaying",SC2_TARGET_DECAYING},{"Raisable",SC2_TARGET_RAISABLE},{"HeroUnit",SC2_TARGET_HERO_UNIT},
        {"NonBuildingUnit",SC2_TARGET_NON_BUILDING_UNIT},{"GroundUnit",SC2_TARGET_GROUND_UNIT},
        {"AirUnit",SC2_TARGET_AIR_UNIT},{"Powerup",SC2_TARGET_POWERUP},{"PowerupOrItem",SC2_TARGET_POWERUP_OR_ITEM},
        {"NeutralHostile",SC2_TARGET_NEUTRAL_HOSTILE}
    };
    FOR_LOOP(i,SC2_ARRAY_LEN(fields)) if (!strcmp(name,fields[i].name)) return fields[i].bit;
    return -1;
}
static int sc2_catalog_galaxy_flag(cstring_t name) {
    static cstring_t const names[]={
        "Bounce","Turnable","Movable","Worker","CreateVisible",
        "Unclickable","Uncommandable","Unhighlightable","Untooltipable","Unselectable",
        "Untargetable","Uncursorable","Hero","HiddenCargoUI","IndividualSubgroups",
        "NoDraw","PreventReveal","PreventDefeat","PreventDestroy","PenaltyRevealed",
        "Uncloakable","Missile","Undetectable","Unradarable","UseLineOfSight",
        "KillCredit","TownAlert","Invulnerable","Destructible","Cloaked",
        "Buried","NoScore","IgnoreTerrainZInit","TurnBeforeMove","AlwaysThreatens",
        "NoDeathEvent","NoPortraitTalk","TownCamera","AIThreatGround","AIThreatAir",
        "AILifetime","AISplash","AIHighPrioTarget","AISplitter","AIDefense",
        "AICaster","AISupport","AICantAddToWave","ShowResources","ArmorDisabledWhileConstructing",
        "Pawnable","AIFleeDamageDisabled","AIPressForwardDisabled","AIObservatory","ForceCollisionCheck",
        "AIChangeling","ShareControl","BuiltOnOptional","AcquireRally","AIAllowSuicideOverride",
        "AIForceTactical","VisionTestCenterOnly","Unstoppable","AIPreferBurrow","ClearRallyOnDeath",
        "ClearRallyOnTargetLost","SelectableWhileDead","TargetableWhileDead",
        "IgnoreAttackAlert","PreferLastAttackTarget",
        "ResumeLastMoveOrder","AIResourceBlocker","ArmySelect","Resistant","PlayerRevivable",
        "AIMakeIgnore","AIPreplacedForceBully","StatTrackAbilities","StatTrackDamageDone","StatTrackDamageReceived",
        "StatTrackCreation","CameraFollow","LeechBehaviorShieldDamage","TownStructureWall","TownStructureGate",
        "TownStructureTownHall","TownStructureCannonTower","TownStructureMoonwell",
        "TownStructureCore","HideFromHarvestingCount",
        "TreatStructureAsUnitForSelection","NonBuildingUnit","NeverThink","GrantLevelKillXP","UseOuterRadius",
        "FootprintAlwaysIgnoreHeight","FootprintPersistRotate"
    };
    for (int i=0;i<SC2_ARRAY_LEN(names);i++) if (!strcmp(name,names[i])) return i;
    return -1;
}
static int sc2_catalog_galaxy_attribute(cstring_t name) {
    static cstring_t const names[]={
        "Light","Armored","Biological","Mechanical","Robotic","Psionic","Massive",
        "Structure","Hover","Heroic","Summoned","User1","MapBoss"
    };
    for (int i=0;i<SC2_ARRAY_LEN(names);i++) if (!strcmp(name,names[i])) return i;
    return -1;
}
static void sc2_parse_unit_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root;

    if (!doc) return;
    root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        char id[64];
        sc2CatalogUnit_t unit = {0};
        bool has_radius = false, has_height = false;

        if (node->type != XML_ELEMENT_NODE || !sc2_contains_i((char const *)node->name, "CUnit"))
            continue;
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
            char def[16]; if (!sc2_xml_attr(node,"default",def,sizeof(def)) || !atoi(def)) continue;
            snprintf(id,sizeof(id),"$CUnit");
        }
        sc2_xml_attr(node,"parent",unit.parent,sizeof(unit.parent));
        sc2CatalogLink_t links[SC2_MAX_UNIT_LINK_ENTRIES];
        uint32_t link_n = 0;
        for (xmlNode *child = node->children; child; child = child->next) {
            char value[64];
            if (sc2_streqi((cstring_t)child->name,"Attributes") || sc2_streqi((cstring_t)child->name,"FlagArray") || sc2_streqi((cstring_t)child->name,"PlaneArray")) {
                char index[64];
                if (sc2_xml_attr(child,"index",index,sizeof(index)) && sc2_xml_attr(child,"value",value,sizeof(value))) {
                    int bit=sc2_catalog_target_bit(index);
                    if (bit>=0) { unit.target_mask|=1ull<<bit; if (atoi(value)) unit.target_flags|=1ull<<bit; else unit.target_flags&=~(1ull<<bit); }
                    if (sc2_streqi((cstring_t)child->name,"FlagArray")) {
                        int flag=sc2_catalog_galaxy_flag(index);
                        if (flag>=0) {
                            uint64_t flag_bit=1ull<<(flag%64);
                            unit.galaxy_flag_mask[flag/64]|=flag_bit;
                            if (atoi(value)) unit.galaxy_flag_values[flag/64]|=flag_bit;
                            else unit.galaxy_flag_values[flag/64]&=~flag_bit;
                        }
                    }
                    if (sc2_streqi((cstring_t)child->name,"Attributes")) {
                        int attribute=sc2_catalog_galaxy_attribute(index);
                        if (attribute>=0) {
                            uint16_t attribute_bit=(uint16_t)(1u<<attribute);
                            unit.galaxy_attribute_mask|=attribute_bit;
                            if (atoi(value)) unit.galaxy_attribute_values|=attribute_bit;
                            else unit.galaxy_attribute_values&=(uint16_t)~attribute_bit;
                        }
                        if (sc2_streqi(index,"Structure") && atoi(value)) unit.flags|=SC2_UNIT_FLAG_STRUCTURE;
                    }
                }
            }
            int kind = child->type == XML_ELEMENT_NODE ? sc2_unit_link_kind((char const *)child->name) : -1;
            if (kind >= 0) {
                sc2CatalogLink_t *e = &links[link_n];
                char index[16];
                if (link_n == SC2_MAX_UNIT_LINK_ENTRIES) { fprintf(stderr,"SC2 CUnit '%s': array entries dropped\n",id); continue; }
                *e = (sc2CatalogLink_t){ .kind = (uint8_t)kind, .index = -1 };
                if (sc2_xml_attr(child, "index", index, sizeof(index))) e->index = (int8_t)MIN(127, MAX(0, atoi(index)));
                e->removed = sc2_xml_attr(child, "removed", value, sizeof(value)) && atoi(value);
                sc2_xml_attr(child, "Link", e->link, sizeof(e->link));
                if (kind==SC2_LINK_TECH_ALIAS && !e->link[0]) sc2_xml_attr(child,"value",e->link,sizeof(e->link));
                sc2_xml_attr(child, "Turret", e->turret, sizeof(e->turret));
                for (xmlAttr *attr=child->properties;attr;attr=attr->next)
                    if (sc2_streqi((cstring_t)attr->name,"Turret")) e->has_turret=true;
                for (xmlNode *option=child->children;option;option=option->next) {
                    char name[64],enabled[8];
                    if (!sc2_streqi((cstring_t)option->name,"Options") || !sc2_xml_attr(option,"index",name,sizeof(name)) || !sc2_xml_attr(option,"value",enabled,sizeof(enabled))) continue;
                    if (!strcmp(name,"Disabled")) { e->disabled=atoi(enabled)!=0; e->has_disabled=true; }
                }
                /* An indexed turret override belongs to the inherited weapon slot. */
                if (e->removed || e->link[0] || (e->index >= 0 && e->has_turret)) link_n++;
                continue;
            }
            int property = child->type == XML_ELEMENT_NODE ? sc2_unit_property_index((char const *)child->name) : -1;
            if (property >= 0 && sc2_xml_attr(child,"value",value,sizeof(value))) {
                unit.properties[property]=strtof(value,NULL); unit.property_mask |= 1u<<property;
            }
            if (sc2_streqi((char const *)child->name,"Food") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                float food=strtof(value,NULL); unit.properties[12]=MAX(0,-food); unit.properties[13]=MAX(0,food);
                unit.property_mask |= (1u<<12)|(1u<<13);
            unit.economy_mask |= SC2_TECH_VALUE_SUPPLY_REQUIRED | SC2_TECH_VALUE_SUPPLY_PROVIDED;
        }
        if (child->type == XML_ELEMENT_NODE && sc2_xml_attr(child,"value",value,sizeof(value))) {
            char index[64];
            if (sc2_streqi((char const *)child->name,"CostResource") && sc2_xml_attr(child,"index",index,sizeof(index))) {
                if (sc2_streqi(index,"Minerals")) { unit.mineral_cost=strtof(value,NULL); unit.economy_mask |= SC2_TECH_VALUE_MINERALS; }
                else if (sc2_streqi(index,"Vespene")) { unit.vespene_cost=strtof(value,NULL); unit.economy_mask |= SC2_TECH_VALUE_VESPENE; }
            } else if (sc2_streqi((char const *)child->name,"BuildTime")) {
                unit.build_time=strtof(value,NULL); unit.economy_mask |= SC2_TECH_VALUE_BUILD_TIME;
            } else if (sc2_streqi((char const *)child->name,"ResourceType")) {
                snprintf(unit.resource_type,sizeof(unit.resource_type),"%s",value); unit.economy_mask |= SC2_TECH_VALUE_RESOURCE_TYPE;
            } else if (sc2_streqi((char const *)child->name,"ResourceState")) {
                snprintf(unit.resource_state,sizeof(unit.resource_state),"%s",value); unit.economy_mask |= SC2_TECH_VALUE_RESOURCE_STATE;
            } else if (sc2_streqi((char const *)child->name,"BuiltOn")) {
                if (!unit.built_on_present) { unit.built_on_present=true; unit.built_on_count=0; }
                if (unit.built_on_count<SC2_TECH_BUILT_ON_MAX)
                    snprintf(unit.built_on[unit.built_on_count++],SC2_TECH_ID_LEN,"%s",value);
                else fprintf(stderr,"SC2 CUnit '%s': BuiltOn entries dropped\n",id);
            } else if (sc2_streqi((char const *)child->name,"ResourceDropOff") && sc2_xml_attr(child,"index",index,sizeof(index))) {
                int resource=sc2_streqi(index,"Minerals") ? 0 : sc2_streqi(index,"Vespene") ? 1 : sc2_streqi(index,"Terrazine") ? 2 : sc2_streqi(index,"Custom") ? 3 : -1;
                if (resource>=0) {
                    unit.resource_dropoff_present_mask |= 1u<<resource;
                    if (atoi(value)) unit.resource_dropoff_mask |= 1u<<resource;
                    unit.economy_mask |= SC2_TECH_VALUE_RESOURCE_DROPOFF;
                }
            }
            }

            bool string_field = child->type == XML_ELEMENT_NODE && sc2_xml_has_attr(child, "value") &&
                (sc2_streqi((char const *)child->name, "Actor") ||
                 sc2_streqi((char const *)child->name, "Footprint") ||
                 sc2_streqi((char const *)child->name, "Mover"));
            if (string_field) {
                char text[64] = {0};
                (void)sc2_xml_attr(child, "value", text, sizeof(text));
                if (sc2_streqi((char const *)child->name, "Actor")) {
                    snprintf(unit.actor, sizeof(unit.actor), "%s", text);
                    unit.string_mask |= SC2_UNIT_STRING_ACTOR;
                } else if (sc2_streqi((char const *)child->name, "Footprint")) {
                    snprintf(unit.footprint, sizeof(unit.footprint), "%s", text);
                    unit.string_mask |= SC2_UNIT_STRING_FOOTPRINT;
                } else {
                    snprintf(unit.mover, sizeof(unit.mover), "%s", text);
                    unit.string_mask |= SC2_UNIT_STRING_MOVER;
                }
            } else if (sc2_parse_xml_child_field(&unit, sc2_catalog_unit_fields, SC2_ARRAY_LEN(sc2_catalog_unit_fields), child, "value")) {
                if (sc2_streqi((char const *)child->name, "SelectAlias")) unit.string_mask|=SC2_UNIT_STRING_SELECT_ALIAS;
                if (sc2_streqi((char const *)child->name, "LifeArmor")) unit.has_armor=true;
                if (sc2_streqi((char const *)child->name, "ShieldArmor")) unit.has_shield_armor=true;
                if (sc2_streqi((char const *)child->name, "Radius")) has_radius = unit.radius > 0.0f;
                if (sc2_streqi((char const *)child->name, "Height")) has_height = true;
            } else if (child->type == XML_ELEMENT_NODE && sc2_contains_i((char const *)child->name, "Flag")) {
                char index[64];
                if ((sc2_xml_attr(child, "index", index, sizeof(index)) ||
                     sc2_xml_attr(child, "Index", index, sizeof(index))) &&
                    (sc2_xml_attr(child, "value", value, sizeof(value)) ||
                     sc2_xml_attr(child, "Value", value, sizeof(value))) &&
                    atoi(value)) {
                    unit.flags |= sc2_unit_flag(index);
                }
            }
        }

        sc2CatalogUnit_t *stored=sc2_catalog_add_unit(catalog,id,unit.actor,unit.footprint,unit.mover,unit.flags,
            unit.radius,has_radius,unit.height,has_height,&unit);
        if (stored) stored->source_root_index=catalog->current_source_root_index;
        sc2_catalog_add_links(catalog,stored,links,link_n);
        if (stored) sc2_parse_unit_cards(catalog,stored,node);
    }
}

static void sc2_parse_unit_catalog_file(sc2Catalog_t *catalog, cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\UnitData.xml");

    sc2_parse_unit_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_unit_catalog_source(sc2Catalog_t *catalog, sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_map_catalog_xml(source, "GameData\\UnitData.xml");

    sc2_parse_unit_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_footprint_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root;

    if (!doc) return;
    root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        char id[64];
        float width = 0.0f;
        float height = 0.0f;
        float radius = 0.0f;

        if (node->type != XML_ELEMENT_NODE || !sc2_contains_i((char const *)node->name, "CFootprint"))
            continue;
        if (!sc2_xml_attr(node, "id", id, sizeof(id))) continue;
        for (xmlNode *child = node->children; child; child = child->next) {
            char value[64];
            float child_width;
            float child_height;

            if (child->type != XML_ELEMENT_NODE) continue;
            if (sc2_streqi((char const *)child->name, "Layers") &&
                sc2_xml_attr(child, "Area", value, sizeof(value)) &&
                sc2_parse_footprint_area(value, &child_width, &child_height) &&
                child_width * child_height >= width * height) {
                width = child_width;
                height = child_height;
            } else if (sc2_streqi((char const *)child->name, "Size") &&
                       sc2_xml_attr(child, "value", value, sizeof(value)) &&
                       sc2_parse_float_pair(value, &child_width, &child_height) &&
                       child_width > 0.0f && child_height > 0.0f) {
                width = child_width;
                height = child_height;
            } else if (sc2_streqi((char const *)child->name, "Shape")) {
                if (sc2_xml_attr(child, "Radius", value, sizeof(value)) ||
                    sc2_xml_attr(child, "radius", value, sizeof(value))) {
                    sscanf(value, "%f", &radius);
                }
                for (xmlNode *shape = child->children; shape; shape = shape->next) {
                    if (shape->type == XML_ELEMENT_NODE &&
                        sc2_streqi((char const *)shape->name, "Radius") &&
                        sc2_xml_attr(shape, "value", value, sizeof(value))) {
                        sscanf(value, "%f", &radius);
                    }
                }
            }
        }
        sc2_catalog_add_footprint(catalog, id, width, height, radius);
    }
}

static void sc2_parse_footprint_catalog_file(sc2Catalog_t *catalog, cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\FootprintData.xml");

    sc2_parse_footprint_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_footprint_catalog_source(sc2Catalog_t *catalog, sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_map_catalog_xml(source, "GameData\\FootprintData.xml");

    sc2_parse_footprint_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_terrain_tex_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root;

    if (!doc) return;
    root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        char id[64];
        sc2CatalogTerrainTex_t tex = {0};

        if (node->type != XML_ELEMENT_NODE || !sc2_contains_i((char const *)node->name, "CTerrainTex"))
            continue;
        if (!sc2_xml_attr(node, "id", id, sizeof(id))) continue;
        for (xmlNode *child = node->children; child; child = child->next)
            sc2_parse_xml_child_field(&tex, sc2_catalog_terrain_tex_fields, SC2_ARRAY_LEN(sc2_catalog_terrain_tex_fields), child, "value");
        sc2_catalog_add_terrain_tex(catalog, id, tex.diffuse, tex.normal);
    }
}

static void sc2_parse_terrain_tex_catalog_file(sc2Catalog_t *catalog, cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\TerrainTexData.xml");

    sc2_parse_terrain_tex_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_terrain_tex_catalog_source(sc2Catalog_t *catalog, sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_map_catalog_xml(source, "GameData\\TerrainTexData.xml");

    sc2_parse_terrain_tex_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_cliff_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root;

    if (!doc) return;
    root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        char id[64];
        sc2CatalogCliff_t cliff = {0};

        if (node->type != XML_ELEMENT_NODE || !sc2_contains_i((char const *)node->name, "CCliff"))
            continue;
        if (!sc2_xml_attr(node, "id", id, sizeof(id))) continue;
        for (xmlNode *child = node->children; child; child = child->next)
            sc2_parse_xml_child_field(&cliff, sc2_catalog_cliff_fields, SC2_ARRAY_LEN(sc2_catalog_cliff_fields), child, "value");
        sc2_catalog_add_cliff(catalog, id, cliff.mesh);
    }
}

static void sc2_parse_cliff_catalog_file(sc2Catalog_t *catalog, cstring_t root_name) {
    xmlDoc *doc = sc2_read_catalog_xml(root_name, "GameData\\CliffData.xml");

    sc2_parse_cliff_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_cliff_catalog_source(sc2Catalog_t *catalog, sc2MapSource_t *source) {
    xmlDoc *doc = sc2_read_map_catalog_xml(source, "GameData\\CliffData.xml");

    sc2_parse_cliff_catalog_doc(catalog, doc);
    xmlFreeDoc(doc);
}

static void sc2_parse_tile_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root;

    if (!doc) return;
    root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        char id[64];
        sc2CatalogTile_t tile = {0};

        if (node->type != XML_ELEMENT_NODE || !sc2_streqi((char const *)node->name, "CTile")) continue;
        if (!sc2_xml_attr(node, "id", id, sizeof(id))) continue;
        for (xmlNode *child = node->children; child; child = child->next)
            sc2_parse_xml_child_field(&tile, sc2_catalog_tile_fields, SC2_ARRAY_LEN(sc2_catalog_tile_fields), child, "value");
        sc2_catalog_add_tile(catalog, id, tile.model);
    }
}

/* Indices use both compact attributes and child value tags; dependency layers merge by group|index. */
static sc2ConversationGroup_t *sc2_catalog_conversation_group(sc2Catalog_t *catalog, cstring_t id, bool create) {
    sc2ConversationGroup_t *group = catalog->conv_groups;
    while (group && strcmp(group->id, id)) group = group->next;
    if (!group && create) {
        group = sc2_alloc(sizeof(*group));
        if (!group) return NULL;
        memset(group, 0, sizeof(*group));
        strlcpy(group->id, id, sizeof(group->id));
        group->next = catalog->conv_groups;
        catalog->conv_groups = group;
    }
    return group;
}

static void sc2_parse_conversation_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root = xmlDocGetRootElement(doc);
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        char group[64], parent[64] = "", index_text[32];
        if (node->type != XML_ELEMENT_NODE || strcmp((cstring_t)node->name, "CConversationState")) continue;
        if (!sc2_xml_attr(node, "id", group, sizeof(group))) continue;
        sc2_xml_attr(node, "parent", parent, sizeof(parent));
        sc2ConversationGroup_t *group_data = sc2_catalog_conversation_group(catalog, group, true);
        if (group_data && parent[0]) strlcpy(group_data->parent, parent, sizeof(group_data->parent));
        for (xmlNode *idx = node->children; idx; idx = idx->next) {
            sc2Conversation_t row = {0};
            char key[256], val[256];
            int catalog_index = -1;
            if (idx->type != XML_ELEMENT_NODE || strcmp((cstring_t)idx->name, "Indices")) continue;
            if (sc2_xml_attr(idx, "index", index_text, sizeof(index_text))) catalog_index = atoi(index_text);
            FOR_LOOP(i, SC2_ARRAY_LEN(sc2_conv_fields)) {
                cstring_t field = sc2_conv_fields[i].name;
                if (sc2_xml_attr(idx, field, val, sizeof(val)))
                    sc2_parse_xml_field(&row, sc2_conv_fields, SC2_ARRAY_LEN(sc2_conv_fields), field, val);
            }
            for (xmlNode *child = idx->children; child; child = child->next) {
                if (child->type != XML_ELEMENT_NODE) continue;
                sc2_parse_xml_child_field(&row, sc2_conv_fields, SC2_ARRAY_LEN(sc2_conv_fields), child, "value");
            }
            if (!row.id[0]) { fprintf(stderr, "SC2 conversation: missing index ID in %s\n", group); continue; }
            snprintf(key, sizeof(key), "%s|%s", group, row.id);
            sc2Conversation_t *out = catalog->conv;
            while (out && strcmp(out->id, key)) out = out->next;
            if (!out) {
                int next_index = 0;
                for (sc2Conversation_t *entry = catalog->conv; entry; entry = entry->next)
                    if (!strcmp(entry->group, group) && entry->catalog_index >= next_index)
                        next_index = entry->catalog_index + 1;
                out = sc2_alloc(sizeof(*out));
                memset(out, 0, sizeof(*out)); out->next = catalog->conv; catalog->conv = out;
                strlcpy(out->id, key, sizeof(out->id));
                strlcpy(out->group, group, sizeof(out->group));
                out->catalog_index = catalog_index >= 0 ? catalog_index : next_index;
            }
            if (catalog_index >= 0) out->catalog_index = catalog_index;
            if (parent[0]) strlcpy(out->parent, parent, sizeof(out->parent));
            for (uint32_t i = 1; i < SC2_ARRAY_LEN(sc2_conv_fields); i++) {
                cstring_t text = (cstring_t)&row + sc2_conv_fields[i].offset;
                if (*text) strlcpy((string_t)out + sc2_conv_fields[i].offset, text, sc2_conv_fields[i].size);
            }
            /* InfoText is a repeated keyed production; preserve every authored text ID, including empty values. */
            for (xmlNode *child = idx->children; child; child = child->next) {
                sc2Convtext_t info = {0};
                if (child->type != XML_ELEMENT_NODE || strcmp((cstring_t)child->name, "InfoText")) continue;
                FOR_LOOP(i, SC2_ARRAY_LEN(sc2_conv_text_fields)) {
                    cstring_t field = sc2_conv_text_fields[i].name;
                    if (sc2_xml_attr(child, field, val, sizeof(val)))
                        sc2_parse_xml_field(&info, sc2_conv_text_fields, SC2_ARRAY_LEN(sc2_conv_text_fields), field, val);
                }
                for (xmlNode *sub = child->children; sub; sub = sub->next)
                    sc2_parse_xml_child_field(&info, sc2_conv_text_fields, SC2_ARRAY_LEN(sc2_conv_text_fields), sub, "value");
                if (!info.id[0]) { fprintf(stderr, "SC2 conversation: missing InfoText ID in %s\n", key); continue; }
                sc2Convtext_t *text = out->text;
                while (text && strcmp(text->id, info.id)) text = text->next;
                if (!text) { text = sc2_alloc(sizeof(*text)); info.next = out->text; out->text = text; }
                else info.next = text->next;
                *text = info;
            }
            for (xmlNode *child = idx->children; child; child = child->next) {
                sc2Convvalue_t info = {0};
                if (child->type != XML_ELEMENT_NODE || strcmp((cstring_t)child->name, "InfoValue")) continue;
                if (!sc2_xml_attr(child, "Id", info.id, sizeof(info.id))) continue;
                sc2_xml_attr(child, "Value", info.value, sizeof(info.value));
                sc2Convvalue_t *value = out->values;
                while (value && strcmp(value->id, info.id)) value = value->next;
                if (!value) { value = sc2_alloc(sizeof(*value)); info.next = out->values; out->values = value; }
                else info.next = value->next;
                *value = info;
            }
            for (xmlNode *child = idx->children; child; child = child->next) {
                sc2Convitem_t info = {0};
                if (child->type != XML_ELEMENT_NODE) continue;
                for (uint32_t k = 0; k < SC2_ARRAY_LEN(sc2_conv_item_kinds); k++)
                    if (!strcmp((cstring_t)child->name, sc2_conv_item_kinds[k].tag)) info.kind = sc2_conv_item_kinds[k].kind;
                if (!info.kind) continue;
                FOR_LOOP(i, SC2_ARRAY_LEN(sc2_conv_item_fields)) {
                    cstring_t field = sc2_conv_item_fields[i].name;
                    if (sc2_xml_attr(child, field, val, sizeof(val)))
                        sc2_parse_xml_field(&info, sc2_conv_item_fields, SC2_ARRAY_LEN(sc2_conv_item_fields), field, val);
                }
                if (!info.id[0]) continue;
                if (info.kind == 'U' && !info.value[0]) sc2_xml_attr(child, "Upgrade", info.value, sizeof(info.value));
                if (info.kind == 'M' && !info.value[0]) sc2_xml_attr(child, "Model", info.value, sizeof(info.value));
                sc2Convitem_t *item = out->items;
                while (item && (item->kind != info.kind || strcmp(item->id, info.id))) item = item->next;
                if (!item) { item = sc2_alloc(sizeof(*item)); info.next = out->items; out->items = item; }
                else info.next = item->next;
                *item = info;
            }
        }
    }
}

static sc2XmlField_t const sc2_tech_requirement_node_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2TechReqNode_t, "Link", link),
    SC2_STRUCT_XML_STRING_FIELD(sc2TechReqNode_t, "State", state),
    SC2_STRUCT_XML_STRING_FIELD(sc2TechReqNode_t, "Unlock", unlock),
    SC2_STRUCT_XML_FIELD(sc2TechReqNode_t, "Value", value, SC2_XML_FIELD_FLOAT),
};

#include "sc2_tech_catalog_parse.h"

enum { SC2_CB_PERIOD=1u<<0, SC2_CB_DURATION=1u<<1, SC2_CB_PERIODIC=1u<<2,
       SC2_CB_INITIAL=1u<<3, SC2_CB_FINAL=1u<<4, SC2_CB_EXPIRE=1u<<5, SC2_CB_HIDDEN=1u<<6,
       SC2_CB_VALIDATORS=1u<<7, SC2_CB_ENABLE=1u<<8, SC2_CB_DISABLE=1u<<9, SC2_CB_REQUIREMENTS=1u<<10, SC2_CB_STATE_FLAGS=1u<<11, SC2_CB_ENERGY_RATE=1u<<12, SC2_CB_APPLY_VALIDATORS=1u<<13, SC2_CB_REMOVE_VALIDATORS=1u<<14, SC2_CB_MAX_STACK_COUNT=1u<<15, SC2_CB_DISABLE_VALIDATORS=1u<<16 };
static void sc2_behavior_clear_validator_phase(sc2CatalogBehavior_t *behavior,uint8_t phase) {
    uint32_t write=0;
    FOR_LOOP(i,behavior->validator_count) if (behavior->validator_phase[i]!=phase) {
        if (write!=i) {
            snprintf(behavior->validators[write],sizeof(behavior->validators[write]),"%s",behavior->validators[i]);
            behavior->validator_phase[write]=behavior->validator_phase[i];
        }
        write++;
    }
    behavior->validator_count=(uint8_t)write;
}
static sc2CatalogBehavior_t *sc2_catalog_behavior_get(sc2Catalog_t *catalog,cstring_t id) {
    FOR_LOOP(i,catalog->behaviors_count) if (!strcmp(catalog->behaviors[i].id,id)) return &catalog->behaviors[i];
    if (catalog->behaviors_count==catalog->behaviors_capacity) {
        uint32_t capacity=catalog->behaviors_capacity ? catalog->behaviors_capacity*2 : 32;
        sc2CatalogBehavior_t *grown=realloc(catalog->behaviors,(size_t)capacity*sizeof(*grown));
        if (!grown) return NULL;
        catalog->behaviors=grown; catalog->behaviors_capacity=capacity;
    }
    sc2CatalogBehavior_t *behavior=&catalog->behaviors[catalog->behaviors_count++];
    memset(behavior,0,sizeof(*behavior)); snprintf(behavior->id,sizeof(behavior->id),"%s",id);
    return behavior;
}
static void sc2_parse_behavior_catalog_doc(sc2Catalog_t *catalog,xmlDoc *doc) {
    xmlNode *root=doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        if (node->type!=XML_ELEMENT_NODE || strncasecmp((cstring_t)node->name,"CBehavior",9)) continue;
        char id[64],value[128];
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) continue;
        sc2CatalogBehavior_t *behavior=sc2_catalog_behavior_get(catalog,id);
        if (!behavior) continue;
        snprintf(behavior->class_name,sizeof(behavior->class_name),"%s",(cstring_t)node->name);
        sc2_xml_attr(node,"parent",behavior->parent,sizeof(behavior->parent));
        uint32_t local_fields=0;
        for (xmlNode *child=node->children;child;child=child->next) {
            cstring_t name=(cstring_t)child->name;
            if (sc2_streqi(name,"Period") && sc2_xml_attr(child,"value",value,sizeof(value))) { behavior->period=strtof(value,NULL); behavior->fields|=SC2_CB_PERIOD; }
            else if (sc2_streqi(name,"Duration") && sc2_xml_attr(child,"value",value,sizeof(value))) { behavior->duration=strtof(value,NULL); behavior->fields|=SC2_CB_DURATION; }
            else if (sc2_streqi(name,"MaxStackCount") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                char *end=NULL; unsigned long count=strtoul(value,&end,10);
                if (end==value || *end || count>UINT16_MAX) behavior->max_stack_count_invalid=true;
                else behavior->max_stack_count=(uint16_t)count;
                behavior->fields|=SC2_CB_MAX_STACK_COUNT;
            }
            else if (sc2_streqi(name,"PeriodicEffect") && sc2_xml_attr(child,"value",behavior->periodic_effect,sizeof(behavior->periodic_effect))) behavior->fields|=SC2_CB_PERIODIC;
            else if (sc2_streqi(name,"InitialEffect") && sc2_xml_attr(child,"value",behavior->initial_effect,sizeof(behavior->initial_effect))) behavior->fields|=SC2_CB_INITIAL;
            else if (sc2_streqi(name,"FinalEffect") && sc2_xml_attr(child,"value",behavior->final_effect,sizeof(behavior->final_effect))) behavior->fields|=SC2_CB_FINAL;
            else if (sc2_streqi(name,"ExpireEffect") && sc2_xml_attr(child,"value",behavior->expire_effect,sizeof(behavior->expire_effect))) behavior->fields|=SC2_CB_EXPIRE;
            else if (sc2_streqi(name,"InfoFlags") && sc2_xml_attr(child,"index",value,sizeof(value)) && !strcmp(value,"Hidden") && sc2_xml_attr(child,"value",value,sizeof(value))) { behavior->hidden=atoi(value)!=0; behavior->fields|=SC2_CB_HIDDEN; }
            else if ((sc2_streqi(name,"ValidatorArray") || sc2_streqi(name,"ApplyValidatorArray") || sc2_streqi(name,"RemoveValidatorArray") || sc2_streqi(name,"DisableValidatorArray")) &&
                    (sc2_xml_attr(child,"value",value,sizeof(value)) || sc2_xml_attr(child,"Link",value,sizeof(value)))) {
                uint8_t phase=SC2_BEHAVIOR_VALIDATOR_ACTIVE;
                uint32_t phase_field=SC2_CB_VALIDATORS;
                if (sc2_streqi(name,"ApplyValidatorArray")) { phase=SC2_BEHAVIOR_VALIDATOR_APPLY; phase_field=SC2_CB_APPLY_VALIDATORS; }
                else if (sc2_streqi(name,"RemoveValidatorArray")) { phase=SC2_BEHAVIOR_VALIDATOR_REMOVE; phase_field=SC2_CB_REMOVE_VALIDATORS; }
                else if (sc2_streqi(name,"DisableValidatorArray")) { phase=SC2_BEHAVIOR_VALIDATOR_DISABLE; phase_field=SC2_CB_DISABLE_VALIDATORS; }
                if (!(local_fields&phase_field)) sc2_behavior_clear_validator_phase(behavior,phase);
                if (behavior->validator_count<SC2_ARRAY_LEN(behavior->validators)) {
                    uint32_t at=behavior->validator_count++;
                    snprintf(behavior->validators[at],sizeof(behavior->validators[at]),"%s",value);
                    behavior->validator_phase[at]=phase;
                } else {
                    behavior->validator_overflow=true;
                    fprintf(stderr,"SC2 behavior '%s': validator phase capacity exceeded\n",id);
                }
                behavior->fields|=phase_field; local_fields|=phase_field;
            } else if ((sc2_streqi(name,"RequirementArray") || sc2_streqi(name,"Requirements")) && sc2_xml_attr(child,"value",value,sizeof(value))) {
                if (!(local_fields&SC2_CB_REQUIREMENTS)) behavior->requirement_count=0;
                if (behavior->requirement_count<SC2_ARRAY_LEN(behavior->requirements)) snprintf(behavior->requirements[behavior->requirement_count++],64,"%s",value);
                behavior->fields|=SC2_CB_REQUIREMENTS; local_fields|=SC2_CB_REQUIREMENTS;
            } else if (sc2_streqi(name,"Modification")) {
                for (xmlNode *mod=child->children;mod;mod=mod->next) {
                    char value[64]; if (!sc2_xml_attr(mod,"value",value,sizeof(value))) continue;
                    if (sc2_streqi((cstring_t)mod->name,"WeaponEnableArray")) {
                        if (!(local_fields&SC2_CB_ENABLE)) behavior->weapon_enable_count=0;
                        if (behavior->weapon_enable_count<SC2_COMBAT_BEHAVIOR_WEAPONS) snprintf(behavior->weapon_enable[behavior->weapon_enable_count++],64,"%s",value);
                        behavior->fields|=SC2_CB_ENABLE; local_fields|=SC2_CB_ENABLE;
                    } else if (sc2_streqi((cstring_t)mod->name,"WeaponDisableArray")) {
                        if (!(local_fields&SC2_CB_DISABLE)) behavior->weapon_disable_count=0;
                        if (behavior->weapon_disable_count<SC2_COMBAT_BEHAVIOR_WEAPONS) snprintf(behavior->weapon_disable[behavior->weapon_disable_count++],64,"%s",value);
                        behavior->fields|=SC2_CB_DISABLE; local_fields|=SC2_CB_DISABLE;
                    } else if (sc2_streqi((cstring_t)mod->name,"StateFlags")) {
                        char flag[64];
                        if (!sc2_xml_attr(mod,"index",flag,sizeof(flag))) continue;
                        uint8_t bit=!strcmp(flag,"Benign") ? SC2_BEHAVIOR_STATE_BENIGN : !strcmp(flag,"Passive") ? SC2_BEHAVIOR_STATE_PASSIVE :
                            !strcmp(flag,"Cloak") ? SC2_BEHAVIOR_STATE_CLOAK : !strcmp(flag,"SuppressEnergy") ? SC2_BEHAVIOR_STATE_SUPPRESS_ENERGY : 0;
                        if (!bit) continue;
                        behavior->state_flags_mask|=bit;
                        if (atoi(value)) behavior->state_flags|=bit; else behavior->state_flags&=(uint8_t)~bit;
                        behavior->fields|=SC2_CB_STATE_FLAGS;
                    } else if (sc2_streqi((cstring_t)mod->name,"VitalRegenArray")) {
                        char vital[32];
                        if (!sc2_xml_attr(mod,"index",vital,sizeof(vital)) || strcmp(vital,"Energy")) continue;
                        behavior->energy_rate=strtof(value,NULL); behavior->energy_rate_present=true;
                        behavior->fields|=SC2_CB_ENERGY_RATE;
                    }
                }
            }
        }
    }
}


static void sc2_parse_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    (void)sc2_parse_userdata_doc(&catalog->userdata,doc);
    xmlNode *root=xmlDocGetRootElement(doc);
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        char is_default[8];
        if (node->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)node->name,"CGame")) continue;
        if (!sc2_xml_attr(node,"default",is_default,sizeof(is_default)) || !atoi(is_default)) continue;
        for (xmlNode *field=node->children;field;field=field->next) if (sc2_streqi((cstring_t)field->name,"DamageMinimum")) {
            char text[64],*end=NULL;
            if (!sc2_xml_attr(field,"value",text,sizeof(text))) { catalog->damage_minimum_invalid=true; continue; }
            float value=strtof(text,&end);
            catalog->damage_minimum_present=true;
            catalog->damage_minimum_invalid=end==text || *end || !isfinite(value) || value<0;
            if (!catalog->damage_minimum_invalid) catalog->damage_minimum=value;
            else fprintf(stderr,"SC2 CGame default: invalid DamageMinimum '%s'\n",text);
        }
    }
    sc2_parse_behavior_catalog_doc(catalog,doc);
    sc2_parse_resource_behavior_doc(catalog,doc);
    sc2_parse_harvest_ability_doc(catalog,doc);
    sc2_parse_requirement_data_doc(catalog,doc);
    sc2_parse_requirement_node_data_doc(catalog,doc);
    sc2_parse_upgrade_data_doc(catalog,doc);
    sc2_parse_ability_doc(catalog,doc);
    sc2_parse_presentation_catalog_doc(catalog, doc);
    sc2_parse_unit_catalog_doc(catalog, doc);
    sc2_parse_model_catalog_doc(catalog, doc);
    sc2_parse_actor_catalog_doc(catalog, doc);
    sc2_parse_footprint_catalog_doc(catalog, doc);
    sc2_parse_terrain_tex_catalog_doc(catalog, doc);
    sc2_parse_cliff_catalog_doc(catalog, doc);
    sc2_parse_tile_catalog_doc(catalog, doc);
    sc2_parse_sound_catalog_doc(catalog, doc);
    sc2_parse_conversation_doc(catalog, doc);
}

static void sc2_parse_catalog_layer_doc(sc2Catalog_t *catalog,
                                        sc2MapSource_t *source,
                                        cstring_t root_name,
                                        xmlDoc *doc,
                                        uint32_t depth) {
    xmlNode *root;

    if (!catalog || !doc)
        return;
    root = xmlDocGetRootElement(doc);
    if (!root || root->type != XML_ELEMENT_NODE)
        return;
    if (sc2_streqi((char const *)root->name, "Catalog")) {
        sc2_parse_catalog_doc(catalog, doc);
        return;
    }
    if (!sc2_streqi((char const *)root->name, "Includes") ||
        depth >= SC2_MAX_CATALOG_INCLUDE_DEPTH)
        return;
    for (xmlNode *node = root->children; node; node = node->next) {
        char include_path[MAX_PATHLEN];
        char path[MAX_PATHLEN];
        xmlDoc *include_doc;

        if (node->type != XML_ELEMENT_NODE || !sc2_streqi((char const *)node->name, "Catalog"))
            continue;
        if (!sc2_xml_attr(node, "path", include_path, sizeof(include_path)) &&
            !sc2_xml_attr(node, "Path", include_path, sizeof(include_path)))
            continue;
        if (!sc2_catalog_include_path(include_path, path, sizeof(path)))
            continue;
        include_doc = sc2_read_layer_catalog_xml(source, root_name, path);
        if (!include_doc)
            continue;
        sc2_parse_catalog_layer_doc(catalog, source, root_name, include_doc, depth + 1);
        xmlFreeDoc(include_doc);
    }
}

static void sc2_parse_catalog_layer_fallback(sc2Catalog_t *catalog,
                                             sc2MapSource_t *source,
                                             cstring_t root_name) {
    for (uint32_t i = 0; sc2_catalog_known_files[i]; i++) {
        xmlDoc *doc = sc2_read_layer_catalog_xml(source, root_name, sc2_catalog_known_files[i]);

        sc2_parse_catalog_doc(catalog, doc);
        xmlFreeDoc(doc);
    }
}

static void sc2_parse_catalog_layer(sc2Catalog_t *catalog,
                                    sc2MapSource_t *source,
                                    cstring_t root_name) {
    uint8_t root_index=root_name ? SC2_SOURCE_ROOT_UNKNOWN : SC2_SOURCE_ROOT_MAP;
    if (root_name && *root_name) {
        FOR_LOOP(i,SC2_ARRAY_LEN(sc2_catalog_source_names)) if (i!=SC2_SOURCE_ROOT_MAP && !strcmp(sc2_catalog_source_names[i],root_name)) { root_index=(uint8_t)i; break; }
    }
    catalog->current_source_root_index=root_index;
    xmlDoc *manifest = sc2_read_layer_catalog_xml(source, root_name, "GameData.xml");

    if (manifest) {
        sc2_parse_catalog_layer_doc(catalog, source, root_name, manifest, 0);
        xmlFreeDoc(manifest);
        return;
    }
    sc2_parse_catalog_layer_fallback(catalog, source, root_name);
}

static void sc2_parse_catalogs(sc2Catalog_t *catalog, sc2MapSource_t *source) {
    cstring_t const *roots=sc2_catalog_roots();
    if (!roots) return;
    for (uint32_t i = 0; roots[i]; i++) sc2_parse_catalog_layer(catalog, NULL, roots[i]);
    /* Loose GameData-only installs keep the legacy global reader; named profiles never absorb a different mounted archive. */
    if (!sc2_active_catalog_roots_available) sc2_parse_catalog_layer(catalog, NULL, "");
    sc2_parse_catalog_layer(catalog, source, NULL);
    if (!sc2_finalize_requirement_catalog(catalog)) fprintf(stderr,"SC2 requirement catalog finalization failed\n");
}

static void sc2_resolve_terrain_textures(sc2Catalog_t const *catalog) {
    FOR_LOOP(i, sc2_map.t3Terrain.num_terrain_textures) {
        char stem[128];
        char diffuse_path[256];
        char normal_path[256];
        cstring_t normal;
        cstring_t diffuse = sc2_catalog_terrain_diffuse(catalog, sc2_map.t3Terrain.terrain_textures[i].diffuse, &normal);

        if (diffuse) {
            snprintf(sc2_map.t3Terrain.terrain_textures[i].diffuse, sizeof(sc2_map.t3Terrain.terrain_textures[i].diffuse), "%s", diffuse);
            snprintf(sc2_map.t3Terrain.terrain_textures[i].normal, sizeof(sc2_map.t3Terrain.terrain_textures[i].normal), "%s",
                     normal && *normal ? normal : diffuse);
            continue;
        }
        if (sc2_path_has_dir(sc2_map.t3Terrain.terrain_textures[i].diffuse))
            continue;
        if (sc2_terrain_texture_path_from_tileset(sc2_map.t3Terrain.terrain_textures[i].diffuse,
                                                  sc2_map.t3Terrain.terrain_textures[i].diffuse,
                                                  sizeof(sc2_map.t3Terrain.terrain_textures[i].diffuse),
                                                  sc2_map.t3Terrain.terrain_textures[i].normal,
                                                  sizeof(sc2_map.t3Terrain.terrain_textures[i].normal))) {
            continue;
        }
        sc2_camel_to_underscore(sc2_map.t3Terrain.terrain_textures[i].diffuse, stem, sizeof(stem));
        snprintf(diffuse_path, sizeof(diffuse_path), "Assets\\Textures\\%s.dds", stem);
        snprintf(normal_path, sizeof(normal_path), "Assets\\Textures\\%sNormal.dds", stem);
        if (sc2_file_exists(diffuse_path)) {
            snprintf(sc2_map.t3Terrain.terrain_textures[i].diffuse, sizeof(sc2_map.t3Terrain.terrain_textures[i].diffuse), "%s", diffuse_path);
            snprintf(sc2_map.t3Terrain.terrain_textures[i].normal, sizeof(sc2_map.t3Terrain.terrain_textures[i].normal), "%s",
                     sc2_file_exists(normal_path) ? normal_path : diffuse_path);
        }
    }
}

static void sc2_resolve_cliff_sets(sc2Catalog_t const *catalog) {
    FOR_LOOP(i, sc2_map.t3Terrain.num_cliff_sets) {
        cstring_t mesh = sc2_catalog_cliff_mesh(catalog, sc2_map.t3Terrain.cliff_sets[i].name);
        if (!mesh || !*mesh)
            mesh = sc2_cliff_mesh_fallback(sc2_map.t3Terrain.cliff_sets[i].name);
        if (mesh && *mesh) {
            snprintf(sc2_map.t3Terrain.cliff_sets[i].mesh, sizeof(sc2_map.t3Terrain.cliff_sets[i].mesh), "%s", mesh);
        } else if (sc2_map.t3Terrain.cliff_sets[i].name[0]) {
            strncpy(sc2_map.t3Terrain.cliff_sets[i].mesh,
                    sc2_map.t3Terrain.cliff_sets[i].name,
                    sizeof(sc2_map.t3Terrain.cliff_sets[i].mesh) - 1);
            sc2_map.t3Terrain.cliff_sets[i].mesh[sizeof(sc2_map.t3Terrain.cliff_sets[i].mesh) - 1] = '\0';
        }
    }
}

static void sc2_resolve_hard_tiles(sc2Catalog_t const *catalog) {
#ifdef SC2_DEBUG_CUTSCENE
    uint32_t resolved = 0, unresolved = 0;
    fprintf(stderr, "SC2 road resolve: placements=%u CTile catalog entries=%u\n",
            (unsigned)ARRAY_COUNT(sc2_map.hard_tiles), (unsigned)catalog->tiles_count);
#endif
    FOR_EACH_ARRAY(sc2MapHardTile_t, tile, sc2_map.hard_tiles) {
        FOR_LOOP(i, catalog->tiles_count) {
            if (strcasecmp(tile->tile, catalog->tiles[i].id)) continue;
            snprintf(tile->model, sizeof(tile->model), "%s", catalog->tiles[i].model);
            break;
        }
        if (!tile->model[0]) {
            char path[256];
            snprintf(path, sizeof(path), "Assets\\HardTiles\\%s\\%s.m3", tile->tile, tile->tile);
            if (sc2_file_exists(path))
                snprintf(tile->model, sizeof(tile->model), "%s", path);
            else
                fprintf(stderr, "SC2 hard tile: unresolved CTile %s\n", tile->tile);
        }
#ifdef SC2_DEBUG_CUTSCENE
        if (tile->model[0]) resolved++; else unresolved++;
        fprintf(stderr, "SC2 road resolve[%u]: CTile='%s' model='%s' center_z=%.3f terrain_z=%.3f delta=%.3f\n",
            (unsigned)(tile - sc2_map.hard_tiles), tile->tile, tile->model[0] ? tile->model : "(unresolved)",
            tile->position.z, SC2_MapHeightAtPoint(tile->position.x, tile->position.y),
            tile->position.z - SC2_MapHeightAtPoint(tile->position.x, tile->position.y));
#endif
    }
#ifdef SC2_DEBUG_CUTSCENE
    fprintf(stderr, "SC2 road resolve: resolved=%u unresolved=%u\n", (unsigned)resolved, (unsigned)unresolved);
#endif
}

static bool sc2_try_object_model_path(sc2MapObject_t *object, cstring_t prefix) {
    char path[256];

    if (!object || !prefix || !*prefix || !object->name[0]) return false;
    snprintf(path, sizeof(path), "%s\\%s\\%s.m3", prefix, object->name, object->name);
    if (sc2_file_exists(path)) {
        snprintf(object->model, sizeof(object->model), "%s", path);
        return true;
    }
    snprintf(path, sizeof(path), "%s\\%s\\%s_%02u.m3", prefix, object->name, object->name, object->variation);
    if (sc2_file_exists(path)) {
        snprintf(object->model, sizeof(object->model), "%s", path);
        return true;
    }
    snprintf(path, sizeof(path), "%s\\%s\\%s_00.m3", prefix, object->name, object->name);
    if (sc2_file_exists(path)) {
        snprintf(object->model, sizeof(object->model), "%s", path);
        return true;
    }
    return false;
}

static void sc2_resolve_object_model_candidates(sc2MapObject_t *object) {
    static struct {
        cstring_t name;
        cstring_t model;
    } const aliases[] = {
        { "Civilian", "Assets\\Units\\Terran\\ColonistMale\\ColonistMale.m3" },
        { "CivilianFemale", "Assets\\Units\\Terran\\ColonistFemale\\ColonistFemale_00.m3" },
        { "LogisticsHeadquarters", "Assets\\Doodads\\TRaynor01RadioTower\\TRaynor01RadioTower.m3" },
        { NULL, NULL },
    };
    static cstring_t const prefixes[] = {
        "Assets\\Units\\Critters",
        "Assets\\Buildings\\Terran",
        "Assets\\Buildings\\Resources",
        "Assets\\Units\\Terran",
        "Assets\\Doodads",
        "Assets\\Effects\\Terran",
        NULL,
    };

    if (!object || !object->name[0]) return;
    for (uint32_t i = 0; aliases[i].name; i++) {
        if (!strcasecmp(object->name, aliases[i].name) && sc2_file_exists(aliases[i].model)) {
            snprintf(object->model, sizeof(object->model), "%s", aliases[i].model);
            return;
        }
    }
    for (uint32_t i = 0; prefixes[i]; i++) {
        if (sc2_try_object_model_path(object, prefixes[i])) return;
    }
}

static void sc2_resolve_object_footprint(sc2Catalog_t const *catalog, sc2MapObject_t *object) {
    sc2CatalogFootprint_t const *footprint;

    if (!catalog || !object || !object->footprint[0]) return;
    footprint = sc2_catalog_footprint(catalog, object->footprint);
    if (!footprint) return;
    object->footprint_width = footprint->width;
    object->footprint_height = footprint->height;
    object->footprint_radius = footprint->radius;
}

static void sc2_resolve_unit_properties(sc2Catalog_t const *catalog, sc2CatalogUnit_t const *unit, float *values, int depth) {
    if (!unit) return;
    if (depth >= SC2_MAX_CATALOG_PARENT_DEPTH) { fprintf(stderr,"SC2 CUnit parent cycle/depth at '%s'\n",unit->id); return; }
    if (*unit->parent) {
        sc2CatalogUnit_t const *parent=sc2_catalog_unit(catalog,unit->parent);
        if (!parent) fprintf(stderr,"SC2 CUnit '%s': unresolved parent '%s'\n",unit->id,unit->parent);
        else sc2_resolve_unit_properties(catalog,parent,values,depth+1);
    }
    for (int p=0;p<24;p++) if (unit->property_mask & (1u<<p)) values[p]=unit->properties[p];
}

/* Parents first, then this unit's elements in load order: indexed elements replace or remove a slot,
 * unindexed ones append unless the link is already present (a later layer repeating its base). */
#define SC2_MAX_LINK_SLOTS 128 // slots; index attribute is clamped to 127
typedef struct { char link[SC2_MAX_LINK_SLOTS][SC2_LINK_LEN], turret[SC2_MAX_LINK_SLOTS][SC2_LINK_LEN]; bool present[SC2_MAX_LINK_SLOTS],disabled[SC2_MAX_LINK_SLOTS]; uint32_t count; } sc2LinkSlots_t;
static void sc2_resolve_unit_links(sc2Catalog_t const *catalog, sc2CatalogUnit_t const *unit, int kind, sc2LinkSlots_t *slots, int depth) {
    if (!unit || depth >= SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*unit->parent) sc2_resolve_unit_links(catalog, sc2_catalog_unit(catalog, unit->parent), kind, slots, depth + 1);
    for (uint32_t n = unit->first_link; n; n = catalog->links[n].next) {
        sc2CatalogLink_t const *e = &catalog->links[n];
        uint32_t at = e->index < 0 ? slots->count : (uint32_t)e->index;
        if (e->kind != kind) continue;
        if (e->index < 0) FOR_LOOP(i, slots->count)
            if (slots->present[i] && !strcasecmp(slots->link[i], e->link)) { at=i; break; }
        if (at >= SC2_MAX_LINK_SLOTS) continue;
        if (e->removed) { slots->present[at]=false; slots->disabled[at]=false; slots->link[at][0]=slots->turret[at][0]=0; }
        else {
            if (*e->link) { slots->present[at]=true; snprintf(slots->link[at],SC2_LINK_LEN,"%s",e->link); }
            if (e->has_turret) snprintf(slots->turret[at],SC2_LINK_LEN,"%s",e->turret);
            if (e->has_disabled) slots->disabled[at]=e->disabled;
        }
        slots->count = MAX(slots->count, at + 1);
    }
}

uint32_t SC2_MapUnitLinks(cstring_t unit_type, int kind, char (*out)[SC2_LINK_LEN], uint32_t max) {
    static sc2LinkSlots_t slots;
    uint32_t n = 0;
    if (!sc2_persistent_catalog || !unit_type || !*unit_type || kind < 0 || kind >= SC2_LINK_KINDS) return 0;
    memset(&slots, 0, sizeof(slots));
    sc2_resolve_unit_links(sc2_persistent_catalog, sc2_catalog_unit(sc2_persistent_catalog, "$CUnit"), kind, &slots, 0);
    sc2_resolve_unit_links(sc2_persistent_catalog, sc2_catalog_unit(sc2_persistent_catalog, unit_type), kind, &slots, 0);
    FOR_LOOP(i, slots.count) if (slots.present[i]) {
        if (n == max) { fprintf(stderr, "SC2 CUnit '%s': %u array links exceed unit capacity %u\n", unit_type, slots.count, max); break; }
        snprintf(out[n++], SC2_LINK_LEN, "%s", slots.link[i]);
    }
    return n;
}

uint32_t SC2_MapUnitWeapons(cstring_t type, sc2UnitWeapon_t *out, uint32_t max) {
    sc2LinkSlots_t slots={0};
    if (!sc2_persistent_catalog) return 0;
    sc2_resolve_unit_links(sc2_persistent_catalog,sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),SC2_LINK_WEAPON,&slots,0);
    sc2_resolve_unit_links(sc2_persistent_catalog,sc2_catalog_unit(sc2_persistent_catalog,type),SC2_LINK_WEAPON,&slots,0);
    uint32_t n=0;
    FOR_LOOP(i,slots.count) if (slots.present[i]) {
        if (n==max) { fprintf(stderr,"SC2 CUnit '%s': weapon capacity %u exceeded\n",type,max); break; }
        out[n]=(sc2UnitWeapon_t){0};
        snprintf(out[n].link,sizeof(out[n].link),"%s",slots.link[i]);
        snprintf(out[n].turret,SC2_LINK_LEN,"%s",slots.turret[i]);
        out[n].catalog_disabled=slots.disabled[i];
        sc2WeaponPresentation_t weapon={0};
        if (SC2_MapWeaponFields(slots.link[i],&weapon)) out[n].catalog_disabled|=weapon.disabled;
        n++;
    }
    return n;
}
static bool sc2_magazine_count_matches_ammo(sc2TechReqNode_t const *count,cstring_t ammo_unit) {
    if (!count || count->kind!=SC2_TECH_NODE_COUNT_UNIT || !ammo_unit || !*ammo_unit) return false;
    if (!strcasecmp(count->link,ammo_unit)) return true;
    if (strncasecmp(count->link,"Alias_",6)) return false;
    FOR_LOOP(i,count->alias_count) {
        sc2TechAlias_t const *alias=SC2_MapTechRequirementAlias(count,i);
        if (alias && !strcasecmp(alias->unit_id,ammo_unit)) return true;
    }
    return false;
}
static uint16_t sc2_magazine_requirement_limit_node(sc2TechReqNode_t const *node,cstring_t ammo_unit,uint32_t depth) {
    if (!node || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return 0;
    if (node->kind==SC2_TECH_NODE_COMPARE && node->compare==SC2_TECH_COMPARE_LT && node->child_count>=2) {
        sc2TechReqNode_t const *count=SC2_MapTechRequirementChild(node,0);
        sc2TechReqNode_t const *limit=SC2_MapTechRequirementChild(node,1);
        if (sc2_magazine_count_matches_ammo(count,ammo_unit) && limit && limit->kind==SC2_TECH_NODE_LITERAL &&
            limit->has_value && isfinite(limit->value) && limit->value>=0 && limit->value<=UINT16_MAX)
            return (uint16_t)limit->value;
    }
    if (node->kind!=SC2_TECH_NODE_AND) return 0;
    FOR_LOOP(i,node->child_count) {
        uint16_t limit=sc2_magazine_requirement_limit_node(SC2_MapTechRequirementChild(node,i),ammo_unit,depth+1);
        if (limit) return limit;
    }
    return 0;
}
static uint16_t sc2_magazine_requirement_limit(char const requirements[8][SC2_TECH_ID_LEN],uint8_t count,cstring_t ammo_unit) {
    FOR_LOOP(i,count) for (uint32_t kind=SC2_TECH_REQ_USE;kind<=SC2_TECH_REQ_SHOW;kind++) {
        sc2TechRequirement_t const *requirement=SC2_MapTechRequirement(requirements[i],(sc2TechRequirementKind_t)kind);
        sc2TechReqNode_t const *root=requirement && requirement->present ? SC2_MapTechRequirementNode(requirement->root_node) : NULL;
        uint16_t limit=sc2_magazine_requirement_limit_node(root,ammo_unit,0);
        if (limit) return limit;
    }
    return 0;
}
uint32_t SC2_MapUnitMagazines(cstring_t type,sc2UnitMagazine_t *out,uint32_t capacity) {
    if (!sc2_persistent_catalog || !type || !*type) return 0;
    sc2LinkSlots_t slots={0};
    sc2_resolve_unit_links(sc2_persistent_catalog,sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),SC2_LINK_ABIL,&slots,0);
    sc2_resolve_unit_links(sc2_persistent_catalog,sc2_catalog_unit(sc2_persistent_catalog,type),SC2_LINK_ABIL,&slots,0);
    uint32_t count=0;
    FOR_LOOP(slot,slots.count) if (slots.present[slot]) {
        uint32_t ability_index=UINT32_MAX;
        FOR_LOOP(i,sc2_persistent_catalog->abilities_count)
            if (!strcasecmp(sc2_persistent_catalog->abilities[i].id,slots.link[slot])) { ability_index=i; break; }
        if (ability_index==UINT32_MAX) continue;
        sc2CatalogAbility_t const *ability=&sc2_persistent_catalog->abilities[ability_index];
        if (!strstr(ability->class_name,"CAbilArmMagazine")) continue;
        bool external=ability->external;
        cstring_t parent=ability->parent;
        for (uint32_t depth=0;*parent && depth<SC2_MAX_CATALOG_PARENT_DEPTH;depth++) {
            uint32_t parent_index=UINT32_MAX;
            FOR_LOOP(i,sc2_persistent_catalog->abilities_count) if (!strcasecmp(sc2_persistent_catalog->abilities[i].id,parent)) { parent_index=i; break; }
            if (parent_index==UINT32_MAX) break;
            ability=&sc2_persistent_catalog->abilities[parent_index]; external|=ability->external; parent=ability->parent;
        }
        FOR_LOOP(i,sc2_persistent_catalog->ability_infos_count) {
            sc2CatalogAbilityInfo_t const *info=&sc2_persistent_catalog->ability_infos[i];
            if (info->ability_index!=ability_index || info->removed || !info->output_count || !info->outputs[0][0]) continue;
            if (out && count>=capacity) { fprintf(stderr,"SC2 CUnit '%s': magazine capacity %u exceeded\n",type,capacity); return count; }
            if (out) {
                out[count]=(sc2UnitMagazine_t){.index=(uint8_t)slot,.count_start=info->count_start,.count_max=info->count_max ? info->count_max : sc2_magazine_requirement_limit(info->requirements,info->requirement_count,info->outputs[0]),.build_time=info->duration,
                    .external=(info->magazine_flags&SC2_MAG_EXTERNAL)?info->external:external,
                    .auto_build=info->auto_build,.auto_build_on=info->auto_build_on,.flags_present=info->magazine_flags,.requirement_count=info->requirement_count,
                    .charge_location=info->charge_location,.leash_retarget=info->leash_retarget};
                snprintf(out[count].ability,sizeof(out[count].ability),"%s",slots.link[slot]);
                snprintf(out[count].ammo_unit,sizeof(out[count].ammo_unit),"%s",info->outputs[0]);
                snprintf(out[count].manage,sizeof(out[count].manage),"%s",info->manage);
                snprintf(out[count].death_effect,sizeof(out[count].death_effect),"%s",info->death_effect);
                snprintf(out[count].release_effect,sizeof(out[count].release_effect),"%s",info->release_effect);
                snprintf(out[count].charge_ability,sizeof(out[count].charge_ability),"%s",info->charge_ability);
                FOR_LOOP(r,info->requirement_count) snprintf(out[count].requirements[r],sizeof(out[count].requirements[r]),"%s",info->requirements[r]);
            }
            count++;
        }
    }
    return count;
}
static sc2CatalogBehavior_t const *sc2_catalog_behavior(cstring_t id) {
    FOR_LOOP(i,sc2_persistent_catalog->behaviors_count) if (!strcmp(sc2_persistent_catalog->behaviors[i].id,id)) return &sc2_persistent_catalog->behaviors[i];
    return NULL;
}
static void sc2_runtime_clear_validator_phase(sc2UnitBehaviorRuntime_t *out,uint8_t phase) {
    uint32_t write=0;
    FOR_LOOP(i,out->validator_count) if (out->validator_phase[i]!=phase) {
        if (write!=i) {
            snprintf(out->validators[write],sizeof(out->validators[write]),"%s",out->validators[i]);
            out->validator_phase[write]=out->validator_phase[i];
        }
        write++;
    }
    out->validator_count=(uint8_t)write;
}
static bool sc2_resolve_behavior_runtime(cstring_t id,sc2UnitBehaviorRuntime_t *out,uint32_t depth) {
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    sc2CatalogBehavior_t const *behavior=sc2_catalog_behavior(id);
    if (!behavior) return false;
    if (*behavior->parent) {
        if (!sc2_resolve_behavior_runtime(behavior->parent,out,depth+1)) return false;
    }
    if (behavior->max_stack_count_invalid) return false;
    if (!out->max_stack_count_present && !strcmp(behavior->class_name,"CBehaviorBuff")) {
        out->max_stack_count=1; out->max_stack_count_present=true;
    }
    if (behavior->fields&SC2_CB_MAX_STACK_COUNT) {
        out->max_stack_count=behavior->max_stack_count; out->max_stack_count_present=true;
    }
    if (behavior->fields&SC2_CB_PERIOD) out->period=behavior->period;
    if (behavior->fields&SC2_CB_DURATION) out->duration=behavior->duration;
    if (behavior->fields&SC2_CB_PERIODIC) snprintf(out->periodic_effect,sizeof(out->periodic_effect),"%s",behavior->periodic_effect);
    if (behavior->fields&SC2_CB_INITIAL) snprintf(out->initial_effect,sizeof(out->initial_effect),"%s",behavior->initial_effect);
    if (behavior->fields&SC2_CB_FINAL) snprintf(out->final_effect,sizeof(out->final_effect),"%s",behavior->final_effect);
    if (behavior->fields&SC2_CB_EXPIRE) snprintf(out->expire_effect,sizeof(out->expire_effect),"%s",behavior->expire_effect);
    if (behavior->fields&SC2_CB_HIDDEN) out->hidden=behavior->hidden;
    if (behavior->fields&SC2_CB_STATE_FLAGS) out->state_flags=(uint8_t)((out->state_flags&~behavior->state_flags_mask)|(behavior->state_flags&behavior->state_flags_mask));
    if (behavior->fields&SC2_CB_ENERGY_RATE) { out->energy_rate=behavior->energy_rate; out->energy_rate_present=behavior->energy_rate_present; }
    if (behavior->validator_overflow) return false;
    const uint32_t phase_fields[4]={SC2_CB_VALIDATORS,SC2_CB_APPLY_VALIDATORS,SC2_CB_REMOVE_VALIDATORS,SC2_CB_DISABLE_VALIDATORS};
    for (uint8_t phase=0;phase<4;phase++) if (behavior->fields&phase_fields[phase]) {
        sc2_runtime_clear_validator_phase(out,phase);
        FOR_LOOP(i,behavior->validator_count) if (behavior->validator_phase[i]==phase) {
            if (out->validator_count>=SC2_ARRAY_LEN(out->validators)) return false;
            uint32_t at=out->validator_count++;
            snprintf(out->validators[at],sizeof(out->validators[at]),"%s",behavior->validators[i]);
            out->validator_phase[at]=phase;
        }
    }
    if (behavior->fields&SC2_CB_REQUIREMENTS) { out->requirement_count=MIN(behavior->requirement_count,SC2_ARRAY_LEN(out->requirements)); memcpy(out->requirements,behavior->requirements,sizeof(out->requirements)); }
    if (behavior->fields&SC2_CB_ENABLE) { out->weapon_enable_count=MIN(behavior->weapon_enable_count,SC2_COMBAT_BEHAVIOR_WEAPONS); memcpy(out->weapon_enable,behavior->weapon_enable,sizeof(out->weapon_enable)); }
    if (behavior->fields&SC2_CB_DISABLE) { out->weapon_disable_count=MIN(behavior->weapon_disable_count,SC2_COMBAT_BEHAVIOR_WEAPONS); memcpy(out->weapon_disable,behavior->weapon_disable,sizeof(out->weapon_disable)); }
    if (behavior->fields&(SC2_CB_VALIDATORS|SC2_CB_APPLY_VALIDATORS|SC2_CB_REMOVE_VALIDATORS|SC2_CB_DISABLE_VALIDATORS)) {
        out->validators_supported=true; out->predicate_count=0;
        FOR_LOOP(i,out->validator_count) {
            uint8_t predicate=0;
            if (!sc2_compile_predicate_graph(out->validators[i],out->predicates,&out->predicate_count,&predicate)) out->validators_supported=false;
            else out->validator_predicate_index[i]=predicate;
        }
    }
    snprintf(out->link,sizeof(out->link),"%s",id);
    return true;
}
sc2UnitBehaviorRuntime_t const *SC2_MapBehaviorRuntime(cstring_t id) {
    if (!sc2_persistent_catalog || !id || !*id) return NULL;
    for (sc2BehaviorRuntimeCache_t *cached=sc2_persistent_catalog->behavior_runtime_views;cached;cached=cached->next)
        if (!strcmp(cached->value.link,id)) return &cached->value;
    sc2BehaviorRuntimeCache_t *cached=calloc(1,sizeof(*cached));
    if (!cached || !sc2_resolve_behavior_runtime(id,&cached->value,0)) { free(cached); return NULL; }
    cached->next=sc2_persistent_catalog->behavior_runtime_views;
    sc2_persistent_catalog->behavior_runtime_views=cached;
    return &cached->value;
}
uint32_t SC2_MapUnitBehaviorRuntime(cstring_t type,sc2UnitBehaviorRuntime_t *out,uint32_t capacity) {
    if (!sc2_persistent_catalog || !type || !*type) return 0;
    sc2LinkSlots_t slots={0};
    sc2_resolve_unit_links(sc2_persistent_catalog,sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),SC2_LINK_BEHAVIOR,&slots,0);
    sc2_resolve_unit_links(sc2_persistent_catalog,sc2_catalog_unit(sc2_persistent_catalog,type),SC2_LINK_BEHAVIOR,&slots,0);
    uint32_t count=0;
    FOR_LOOP(i,slots.count) if (slots.present[i]) {
        sc2UnitBehaviorRuntime_t const *behavior=SC2_MapBehaviorRuntime(slots.link[i]);
        if (!behavior) continue;
        if (out && count>=capacity) { fprintf(stderr,"SC2 CUnit '%s': behavior capacity %u exceeded\n",type,capacity); return count; }
        if (out) out[count]=*behavior;
        count++;
    }
    return count;
}

/* Resolves object->model/footprint/mover from its name via the unit->actor->model
 * catalog chain. Shared by pre-placed map objects and dynamically spawned units
 * (galaxy UnitCreate has no map object, so it builds a throwaway object here). */
static void sc2_resolve_unit_object_fields(sc2Catalog_t const *catalog,
                                           sc2CatalogUnit_t const *unit,
                                           sc2MapObject_t *object,
                                           string_t actor,
                                           uint32_t depth) {
    if (!unit || depth >= SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*unit->parent)
        sc2_resolve_unit_object_fields(catalog, sc2_catalog_unit(catalog, unit->parent),
                                       object, actor, depth + 1);
    if (unit->string_mask & SC2_UNIT_STRING_ACTOR)
        snprintf(actor, 128, "%s", unit->actor);
    if (unit->string_mask & SC2_UNIT_STRING_FOOTPRINT)
        snprintf(object->footprint, sizeof(object->footprint), "%s", unit->footprint);
    if (unit->string_mask & SC2_UNIT_STRING_MOVER)
        snprintf(object->mover, sizeof(object->mover), "%s", unit->mover);
    if (unit->has_radius) object->radius = unit->radius;
    if (unit->has_height) object->move_height = unit->height;
    object->unit_flags |= unit->flags;
}

static void sc2_resolve_object_model(sc2Catalog_t const *catalog, sc2MapObject_t *object) {
    cstring_t model_id = NULL;
    char actor[128] = {0};
    if (!object->name[0]) return;
    if (object->type == SC2_OBJECT_UNIT) {
        sc2CatalogUnit_t const *unit = sc2_catalog_unit(catalog, object->name);
        sc2_resolve_unit_properties(catalog,sc2_catalog_unit(catalog,"$CUnit"),object->unit_properties,0);
        sc2_resolve_unit_properties(catalog,unit,object->unit_properties,0);
        if (unit) {
            sc2_resolve_unit_object_fields(catalog, unit, object, actor, 0);
            if (actor[0]) {
                cstring_t actor_footprint = sc2_catalog_actor_footprint(catalog, actor);
                if (!object->footprint[0] && actor_footprint)
                    snprintf(object->footprint, sizeof(object->footprint), "%s", actor_footprint);
                model_id = sc2_catalog_actor_model(catalog, actor);
            }
        }
    }
    if (!object->footprint[0]) {
        cstring_t actor_footprint = sc2_catalog_actor_footprint(catalog, object->name);
        if (actor_footprint)
            snprintf(object->footprint, sizeof(object->footprint), "%s", actor_footprint);
    }
    sc2_resolve_object_footprint(catalog, object);
    if (!model_id) model_id = sc2_catalog_actor_model(catalog, object->name);
    if (!model_id) model_id = object->name;
    if (!sc2_catalog_model_path(catalog, model_id, object))
        sc2_resolve_object_model_candidates(object);
}

#ifdef BZ_TESTS
bool SC2_TestResolveUnitStrings(cstring_t xml, cstring_t unit_id,
                                string_t actor, uint32_t actor_size,
                                string_t mover, uint32_t mover_size) {
    xmlDoc *doc;
    sc2Catalog_t *catalog;
    sc2MapObject_t object = { .type = SC2_OBJECT_UNIT };
    char resolved_actor[128] = {0};
    sc2CatalogUnit_t const *unit;
    bool ok = false;
    if (!xml || !unit_id || !actor || !actor_size || !mover || !mover_size) return false;
    actor[0] = mover[0] = '\0';
    doc = xmlReadMemory(xml, (int)strlen(xml), "unit-strings.xml", NULL, XML_PARSE_RECOVER);
    if (!doc) return false;
    catalog = (sc2Catalog_t *)calloc(1, sizeof(*catalog));
    if (!catalog) { xmlFreeDoc(doc); return false; }
    sc2_parse_unit_catalog_doc(catalog, doc);
    unit = sc2_catalog_unit(catalog, unit_id);
    if (unit) {
        sc2_resolve_unit_object_fields(catalog, unit, &object, resolved_actor, 0);
        snprintf(actor, actor_size, "%s", resolved_actor);
        snprintf(mover, mover_size, "%s", object.mover);
        ok = true;
    }
    free(catalog);
    xmlFreeDoc(doc);
    return ok;
}

bool SC2_TestResolveActorModel(cstring_t actor_xml, cstring_t model_xml, cstring_t unit_xml,
                               cstring_t unit_id, string_t model, uint32_t model_size,
                               string_t footprint, uint32_t footprint_size) {
    xmlDoc *actor_doc = NULL, *model_doc = NULL, *unit_doc = NULL;
    sc2Catalog_t *catalog = NULL;
    sc2MapObject_t object = { .type = SC2_OBJECT_UNIT };
    bool ok = false;
    if (!actor_xml || !model_xml || !unit_xml || !unit_id || !model || !model_size || !footprint || !footprint_size) return false;
    model[0] = footprint[0] = '\0';
    actor_doc = xmlReadMemory(actor_xml, (int)strlen(actor_xml), "actors.xml", NULL, XML_PARSE_RECOVER);
    model_doc = xmlReadMemory(model_xml, (int)strlen(model_xml), "models.xml", NULL, XML_PARSE_RECOVER);
    unit_doc = xmlReadMemory(unit_xml, (int)strlen(unit_xml), "units.xml", NULL, XML_PARSE_RECOVER);
    catalog = (sc2Catalog_t *)calloc(1, sizeof(*catalog));
    if (!actor_doc || !model_doc || !unit_doc || !catalog) goto done;
    sc2_parse_actor_catalog_doc(catalog, actor_doc);
    sc2_parse_model_catalog_doc(catalog, model_doc);
    sc2_parse_unit_catalog_doc(catalog, unit_doc);
    if (!sc2_catalog_unit(catalog, unit_id)) goto done;
    snprintf(object.name, sizeof(object.name), "%s", unit_id);
    sc2_resolve_object_model(catalog, &object);
    snprintf(model, model_size, "%s", object.model);
    snprintf(footprint, footprint_size, "%s", object.footprint);
    ok = true;
done:
    if (actor_doc) xmlFreeDoc(actor_doc);
    if (model_doc) xmlFreeDoc(model_doc);
    if (unit_doc) xmlFreeDoc(unit_doc);
    free(catalog);
    return ok;
}
#endif

static void sc2_resolve_object_models(sc2Catalog_t const *catalog) {
    sc2ResolvedObjectModel_t *resolved;
    uint32_t resolved_count = 0;

    if (!sc2_map.num_objects) return;
    resolved = calloc(sc2_map.num_objects, sizeof(*resolved));
    if (!resolved) fprintf(stderr, "SC2 map: unable to allocate object model cache for %u objects\n",sc2_map.num_objects);
    FOR_LOOP(i, sc2_map.num_objects) {
        sc2MapObject_t *object = &sc2_map.objects[i];
        if (!object->name[0]) continue;
        FOR_LOOP(j, resolved_count) {
            if (!strcasecmp(resolved[j].name, object->name) && resolved[j].variation == object->variation) {
                snprintf(object->model, sizeof(object->model), "%s", resolved[j].model);
                snprintf(object->footprint, sizeof(object->footprint), "%s", resolved[j].footprint);
                snprintf(object->mover, sizeof(object->mover), "%s", resolved[j].mover);
                object->radius = resolved[j].radius;
                object->footprint_width = resolved[j].footprint_width;
                object->footprint_height = resolved[j].footprint_height;
                object->footprint_radius = resolved[j].footprint_radius;
                object->move_height = resolved[j].move_height;
                object->unit_flags = resolved[j].unit_flags;
                memcpy(object->unit_properties,resolved[j].unit_properties,sizeof(object->unit_properties));
                goto next_object;
            }
        }
        sc2_resolve_object_model(catalog, object);
        if (!object->model[0] && (object->type == SC2_OBJECT_UNIT || object->type == SC2_OBJECT_DOODAD))
            fprintf(stderr, "SC2 %s: unresolved model '%s'\n", sc2_object_type_name(object->type), object->name);
        if (resolved && resolved_count < sc2_map.num_objects) {
            snprintf(resolved[resolved_count].name, sizeof(resolved[resolved_count].name), "%s", object->name);
            snprintf(resolved[resolved_count].model, sizeof(resolved[resolved_count].model), "%s", object->model);
            snprintf(resolved[resolved_count].footprint, sizeof(resolved[resolved_count].footprint), "%s", object->footprint);
            snprintf(resolved[resolved_count].mover, sizeof(resolved[resolved_count].mover), "%s", object->mover);
            resolved[resolved_count].radius = object->radius;
            resolved[resolved_count].footprint_width = object->footprint_width;
            resolved[resolved_count].footprint_height = object->footprint_height;
            resolved[resolved_count].footprint_radius = object->footprint_radius;
            resolved[resolved_count].move_height = object->move_height;
            resolved[resolved_count].unit_flags = object->unit_flags;
            resolved[resolved_count].variation = object->variation;
            memcpy(resolved[resolved_count].unit_properties,object->unit_properties,sizeof(object->unit_properties));
            resolved_count++;
        }
next_object:
        ;
    }
    free(resolved);
}

static uint32_t sc2_count_unresolved_models(void) {
    uint32_t count = 0;

    FOR_LOOP(i, sc2_map.num_objects) {
        sc2MapObject_t const *object = &sc2_map.objects[i];

        if ((object->type == SC2_OBJECT_UNIT ||
             object->type == SC2_OBJECT_DOODAD ||
             object->type == SC2_OBJECT_POINT) &&
            object->name[0] && !object->model[0]) {
            count++;
        }
    }
    return count;
}

static void sc2_resolve_catalogs(sc2MapSource_t *source) {
    sc2Catalog_t *catalog = sc2_alloc(sizeof(*catalog));

    if (!catalog) return;
    memset(catalog, 0, sizeof(*catalog));
    sc2_parse_catalogs(catalog, source);
    sc2_resolve_terrain_textures(catalog);
    sc2_resolve_cliff_sets(catalog);
    sc2_resolve_hard_tiles(catalog);
    sc2_resolve_object_models(catalog);
    sc2_map.catalog.units = catalog->units_count;
    sc2_map.catalog.actors = catalog->actors_count;
    sc2_map.catalog.models = catalog->models_count;
    sc2_map.catalog.footprints = catalog->footprints_count;
    sc2_map.catalog.unresolved_models = sc2_count_unresolved_models();
    SAFE_DELETE(sc2_persistent_catalog, sc2_free_catalog);
    sc2_persistent_catalog = catalog;
    sc2_finalize_legacy_target_filters(catalog);
    if (!sc2_finalize_tech_aliases(catalog)) fprintf(stderr,"SC2 requirement alias finalization failed\n");
    sc2_build_all_tech_actions();
}

static uint64_t sc2_resolve_target_flags(sc2CatalogUnit_t const *unit, int depth) {
    if (!unit || depth>SC2_MAX_CATALOG_PARENT_DEPTH) return 0;
    uint64_t flags=*unit->parent ? sc2_resolve_target_flags(sc2_catalog_unit(sc2_persistent_catalog,unit->parent),depth+1) : 0;
    return (flags & ~unit->target_mask) | unit->target_flags;
}
uint64_t SC2_MapUnitTargetFlags(cstring_t type) {
    if (!sc2_persistent_catalog) return 0;
    return sc2_resolve_target_flags(sc2_catalog_unit(sc2_persistent_catalog,type),0);
}
static bool sc2_resolve_galaxy_unit_bit(sc2CatalogUnit_t const *u,int index,bool attribute,int depth) {
    if (!u || depth>SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    if (attribute) { uint16_t bit=1u<<index; if (u->galaxy_attribute_mask&bit) return (u->galaxy_attribute_values&bit)!=0; }
    else { uint64_t bit=1ull<<(index%64); if (u->galaxy_flag_mask[index/64]&bit) return (u->galaxy_flag_values[index/64]&bit)!=0; }
    if (*u->parent) return sc2_resolve_galaxy_unit_bit(sc2_catalog_unit(sc2_persistent_catalog,u->parent),index,attribute,depth+1);
    if (strcasecmp(u->id,"$CUnit"))
        return sc2_resolve_galaxy_unit_bit(sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),index,attribute,depth+1);
    return false;
}
bool SC2_MapUnitTestFlag(cstring_t type, int index) {
    return sc2_persistent_catalog && type && index >= 0 && index < 97 &&
           sc2_resolve_galaxy_unit_bit(sc2_catalog_unit(sc2_persistent_catalog, type), index, false, 0);
}
bool SC2_MapUnitTestAttribute(cstring_t type, int index) {
    return sc2_persistent_catalog && type && index >= 0 && index < 13 &&
           sc2_resolve_galaxy_unit_bit(sc2_catalog_unit(sc2_persistent_catalog, type), index, true, 0);
}

/* Dynamic units must inherit the same catalog model and movement metadata as map objects. */
bool SC2_MapResolveUnit(cstring_t unit_type, sc2MapObject_t *object) {
    sc2CatalogUnit_t const *unit;
    if (!sc2_persistent_catalog || !unit_type || !*unit_type || !object) return false;
    unit = sc2_catalog_unit(sc2_persistent_catalog, unit_type);
    if (!unit) return false;
    memset(object, 0, sizeof(*object));
    object->type = SC2_OBJECT_UNIT;
    snprintf(object->name, sizeof(object->name), "%s", unit_type);
    sc2_resolve_object_model(sc2_persistent_catalog, object);
    return true;
}

static bool sc2_resolve_unit_select_alias(sc2CatalogUnit_t const *unit,string_t alias,uint32_t depth) {
    if (!unit || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    if (*unit->parent && !sc2_resolve_unit_select_alias(sc2_catalog_unit(sc2_persistent_catalog,unit->parent),alias,depth+1)) return false;
    if (unit->string_mask&SC2_UNIT_STRING_SELECT_ALIAS) snprintf(alias,64,"%s",unit->select_alias);
    return true;
}
bool SC2_MapUnitTypeAliasMatches(cstring_t unit_type,cstring_t alias) {
    if (!sc2_persistent_catalog || !unit_type || !*unit_type || !alias || !*alias) return false;
    sc2CatalogUnit_t const *unit=sc2_catalog_unit(sc2_persistent_catalog,unit_type);
    if (!unit) return false;
    if (!strcasecmp(unit_type,alias)) return true;
    char selected_alias[64]={0};
    return sc2_resolve_unit_select_alias(unit,selected_alias,0) && *selected_alias && !strcasecmp(selected_alias,alias);
}
bool SC2_MapUnitTypeExists(cstring_t unit_type) {
    return sc2_persistent_catalog && unit_type && *unit_type && sc2_catalog_unit(sc2_persistent_catalog,unit_type)!=NULL;
}

cstring_t SC2_MapResolveUnitModel(cstring_t unit_type) {
    static sc2MapObject_t object;
    return SC2_MapResolveUnit(unit_type, &object) ? object.model : "";
}

/* Count only source rows on one unit-parent chain; this bounds lazy cache storage. */
static sc2TechLookupStatus_t sc2_count_card_rows(sc2CatalogUnit_t const *unit,cstring_t card_id,
                                                  uint32_t *count,uint32_t depth) {
    if (!unit || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return SC2_TECH_LOOKUP_UNRESOLVED;
    if (*unit->parent) {
        sc2CatalogUnit_t const *parent=sc2_catalog_unit(sc2_persistent_catalog,unit->parent);
        if (!parent || sc2_count_card_rows(parent,card_id,count,depth+1)==SC2_TECH_LOOKUP_UNRESOLVED)
            return SC2_TECH_LOOKUP_UNRESOLVED;
    }
    for (uint32_t i=unit->first_card;i;i=sc2_persistent_catalog->cards[i].next)
        if (!strcmp(sc2_persistent_catalog->cards[i].card_id,card_id)) (*count)++;
    return SC2_TECH_LOOKUP_FOUND;
}

/* Apply parent rows first, replacing or removing by sparse authored array index. */
static sc2TechLookupStatus_t sc2_apply_card_rows(sc2CatalogUnit_t const *unit,cstring_t card_id,
                                                  sc2CardButton_t *rows,uint32_t capacity,
                                                  uint32_t *count,uint32_t *next_append,
                                                  bool *found,uint32_t depth) {
    if (!unit || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return SC2_TECH_LOOKUP_UNRESOLVED;
    if (*unit->parent) {
        sc2CatalogUnit_t const *parent=sc2_catalog_unit(sc2_persistent_catalog,unit->parent);
        if (!parent || sc2_apply_card_rows(parent,card_id,rows,capacity,count,next_append,found,depth+1)!=
            SC2_TECH_LOOKUP_FOUND)
            return SC2_TECH_LOOKUP_UNRESOLVED;
    }
    for (uint32_t i=unit->first_card;i;i=sc2_persistent_catalog->cards[i].next) {
        sc2CatalogCard_t const *entry=&sc2_persistent_catalog->cards[i];
        if (strcmp(entry->card_id,card_id)) continue;
        *found=true;
        uint32_t index=entry->index_present ? entry->button.index : *next_append;
        if (index==UINT32_MAX) return SC2_TECH_LOOKUP_UNRESOLVED;
        if (index>=*next_append) *next_append=index+1u;
        uint32_t at=0;
        while (at<*count && rows[at].index!=index) at++;
        if (entry->button.removed) {
            if (at<*count) { memmove(&rows[at],&rows[at+1],(*count-at-1u)*sizeof(*rows)); (*count)--; }
        } else {
            if (at==*count) {
                if (*count>=capacity) return SC2_TECH_LOOKUP_UNRESOLVED;
                (*count)++;
            }
            rows[at]=entry->button;
            rows[at].index=index;
        }
    }
    return SC2_TECH_LOOKUP_FOUND;
}

static bool sc2_card_button_present(sc2CardButton_t const *button) {
    return button && (button->face[0] || button->type[0] || button->abilcmd[0] || button->submenu[0]);
}

/* Card views are cached for map lifetime, so HUD and dispatch reads never allocate. */
sc2TechLookupStatus_t SC2_MapUnitCardView(cstring_t type,cstring_t card_id,
                                           sc2CardButton_t const **entries,uint32_t *count) {
    if (entries) *entries=NULL;
    if (count) *count=0;
    if (!sc2_persistent_catalog || !type || !*type || !entries || !count) return SC2_TECH_LOOKUP_MISSING;
    cstring_t key=card_id ? card_id : "";
    if (strlen(key)>=sizeof(((sc2ResolvedCardView_t *)0)->card_id)) return SC2_TECH_LOOKUP_UNRESOLVED;
    sc2CatalogUnit_t const *unit=sc2_catalog_unit(sc2_persistent_catalog,type);
    if (!unit) return SC2_TECH_LOOKUP_MISSING;
    uint32_t unit_index=(uint32_t)(unit-sc2_persistent_catalog->units);
    for (sc2ResolvedCardView_t *view=sc2_persistent_catalog->card_views;view;view=view->next)
        if (view->unit_index==unit_index && !strcmp(view->card_id,key)) {
            *entries=view->buttons; *count=view->count; return SC2_TECH_LOOKUP_FOUND;
        }
    uint32_t capacity=0;
    if (sc2_count_card_rows(unit,key,&capacity,0)!=SC2_TECH_LOOKUP_FOUND || !capacity)
        return SC2_TECH_LOOKUP_MISSING;
    if ((size_t)capacity>(SIZE_MAX-sizeof(sc2ResolvedCardView_t))/sizeof(sc2CardButton_t))
        return SC2_TECH_LOOKUP_UNRESOLVED;
    sc2ResolvedCardView_t *view=calloc(1,sizeof(*view)+(size_t)capacity*sizeof(*view->buttons));
    if (!view) return SC2_TECH_LOOKUP_UNRESOLVED;
    view->unit_index=unit_index; snprintf(view->card_id,sizeof(view->card_id),"%s",key);
    uint32_t next_append=0; bool found=false;
    if (sc2_apply_card_rows(unit,key,view->buttons,capacity,&view->count,&next_append,&found,0)!=
        SC2_TECH_LOOKUP_FOUND || !found) {
        free(view); return SC2_TECH_LOOKUP_UNRESOLVED;
    }
    for (uint32_t i=1;i<view->count;i++) {
        sc2CardButton_t row=view->buttons[i]; uint32_t at=i;
        while (at && view->buttons[at-1].index>row.index) { view->buttons[at]=view->buttons[at-1]; at--; }
        view->buttons[at]=row;
    }
    view->next=sc2_persistent_catalog->card_views; sc2_persistent_catalog->card_views=view;
    *entries=view->buttons; *count=view->count;
    return SC2_TECH_LOOKUP_FOUND;
}
sc2TechLookupStatus_t SC2_MapUnitCardEntries(cstring_t type,cstring_t card_id,
                                               sc2CardButton_t *out,uint32_t capacity,
                                               uint32_t *count) {
    sc2CardButton_t const *entries=NULL; uint32_t required=0;
    if (!out && capacity) return SC2_TECH_LOOKUP_MISSING;
    sc2TechLookupStatus_t status=SC2_MapUnitCardView(type,card_id,&entries,&required);
    if (count) *count=required;
    if (status!=SC2_TECH_LOOKUP_FOUND || !out) return status;
    if (capacity<required) return SC2_TECH_LOOKUP_UNRESOLVED;
    memcpy(out,entries,(size_t)required*sizeof(*out));
    return status;
}
sc2TechLookupStatus_t SC2_MapUnitCard(cstring_t type,cstring_t card_id,
                                      sc2CardButton_t slots[SC2_COMMAND_SLOTS]) {
    sc2CardButton_t const *entries=NULL; uint32_t count=0;
    if (slots) memset(slots,0,sizeof(sc2CardButton_t)*SC2_COMMAND_SLOTS);
    if (!slots) return SC2_TECH_LOOKUP_MISSING;
    sc2TechLookupStatus_t status=SC2_MapUnitCardView(type,card_id,&entries,&count);
    if (status!=SC2_TECH_LOOKUP_FOUND) return status;
    bool collision=false;
    if (status==SC2_TECH_LOOKUP_FOUND) FOR_LOOP(i,count) {
        sc2CardButton_t const *button=&entries[i];
        uint32_t position=button->row_present && button->column_present ? button->row*5u+button->column : button->index;
        if (position>=SC2_COMMAND_SLOTS) {
            fprintf(stderr,"SC2 CUnit '%s': card entry index %u has no valid row/column\n",type,button->index);
            status=SC2_TECH_LOOKUP_UNRESOLVED;
            continue;
        }
        if (sc2_card_button_present(&slots[position])) collision=true;
        slots[position]=*button;
    }
    if (collision && status==SC2_TECH_LOOKUP_FOUND) status=SC2_TECH_LOOKUP_AMBIGUOUS;
    return status;
}
static void sc2_resolve_unit_ui(sc2CatalogUnit_t const *unit, sc2UnitPresentation_t *out, uint32_t depth) {
    if (!unit || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*unit->parent) sc2_resolve_unit_ui(sc2_catalog_unit(sc2_persistent_catalog,unit->parent),out,depth+1);
    if (*unit->name) snprintf(out->name,sizeof(out->name),"%s",unit->name);
    if (unit->has_armor) out->armor=unit->armor;
    if (unit->has_shield_armor) out->shield_armor=unit->shield_armor;
}
static bool sc2_resolve_unit_defense_r(sc2CatalogUnit_t const *unit,float *armor,float *shield_armor,
                                       char ancestors[][64],uint32_t depth) {
    if (!unit || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    for (uint32_t i=0;i<depth;i++) if (!strcmp(ancestors[i],unit->id)) return false;
    snprintf(ancestors[depth],64,"%s",unit->id);
    if (*unit->parent && !sc2_resolve_unit_defense_r(sc2_catalog_unit(sc2_persistent_catalog,unit->parent),
        armor,shield_armor,ancestors,depth+1)) return false;
    if (unit->has_armor) *armor=unit->armor;
    if (unit->has_shield_armor) *shield_armor=unit->shield_armor;
    return true;
}
bool SC2_MapUnitDefense(cstring_t type,float *armor,float *shield_armor) {
    if (armor) *armor=0;
    if (shield_armor) *shield_armor=0;
    if (!sc2_persistent_catalog || !type || !armor || !shield_armor) return false;
    sc2CatalogUnit_t const *unit=sc2_catalog_unit(sc2_persistent_catalog,type);
    if (!unit) return false;
    char ancestors[SC2_MAX_CATALOG_PARENT_DEPTH][64]={{0}};
    if (!sc2_resolve_unit_defense_r(sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),armor,shield_armor,ancestors,0) ||
        !sc2_resolve_unit_defense_r(unit,armor,shield_armor,ancestors,0)) {
        *armor=0; *shield_armor=0;
        return false;
    }
    return true;
}
bool SC2_MapDamageMinimum(float *out) {
    if (!out) return false;
    *out=0.5f;
    if (!sc2_persistent_catalog) return true;
    if (sc2_persistent_catalog->damage_minimum_invalid) return false;
    if (sc2_persistent_catalog->damage_minimum_present) *out=sc2_persistent_catalog->damage_minimum;
    return true;
}
#include "sc2_tech_catalog_api.h"

static void sc2_resolve_actor_ui(cstring_t id, sc2UnitPresentation_t *out, char *portrait, uint32_t depth) {
    if (!id || !*id || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    for (uint32_t i=0;i<sc2_persistent_catalog->actors_count;i++) {
        sc2CatalogActor_t const *actor=&sc2_persistent_catalog->actors[i];
        if (strcmp(actor->id,id)) continue;
        sc2_resolve_actor_ui(actor->parent,out,portrait,depth+1);
        if (*actor->icon) snprintf(out->icon,sizeof(out->icon),"%s",actor->icon);
        if (*actor->wireframe) snprintf(out->wireframe,sizeof(out->wireframe),"%s",actor->wireframe);
        if (*actor->portrait) snprintf(portrait,64,"%s",actor->portrait);
        return;
    }
}
bool SC2_MapUnitPresentation(cstring_t type, sc2UnitPresentation_t *out) {
    if (!sc2_persistent_catalog || !type || !out) return false;
    sc2CatalogUnit_t const *unit=sc2_catalog_unit(sc2_persistent_catalog,type);
    if (!unit) return false;
    *out=(sc2UnitPresentation_t){0};
    sc2_resolve_unit_ui(sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),out,0);
    sc2_resolve_unit_ui(unit,out,0);
    SC2_MapUnitCard(type,"",out->cards);
    char portrait[64]="";
    sc2_resolve_actor_ui(*unit->actor ? unit->actor : type,out,portrait,0);
    if (*portrait) {
        sc2CatalogModel_t const *model=sc2_catalog_model(sc2_persistent_catalog,portrait),*source=model;
        for (int depth=0;source && depth<SC2_MAX_CATALOG_PARENT_DEPTH;depth++) {
            if (*source->image) { sc2_catalog_expand_model_path(source->image,portrait,model->race,out->portrait_image,sizeof(out->portrait_image)); break; }
            source=sc2_catalog_model(sc2_persistent_catalog,source->parent);
        }
        sc2MapObject_t object={0};
        if (sc2_catalog_model_path(sc2_persistent_catalog,portrait,&object)) snprintf(out->portrait,sizeof(out->portrait),"%s",object.model);
        else fprintf(stderr,"SC2 CUnit '%s': unresolved portrait '%s'\n",type,portrait);
    }
    /* Core CUnit's ##id## default keys expand using the concrete unit id. */
    char *token=strstr(out->name,"##id##");
    if (token) {
        char value[128]; snprintf(value,sizeof(value),"%.*s%s%s",(int)(token-out->name),out->name,type,token+6);
        snprintf(out->name,sizeof(out->name),"%s",value);
    }
    return true;
}
static void sc2_resolve_face(cstring_t id, sc2ButtonFace_t *out, uint32_t depth) {
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    for (uint32_t i=0;i<sc2_persistent_catalog->buttons_count;i++) {
        sc2ButtonFace_t const *face=&sc2_persistent_catalog->buttons[i];
        if (strcmp(face->id,id)) continue;
        if (*face->parent) sc2_resolve_face(face->parent,out,depth+1);
        #define SC2_FACE_COPY(field) if (*face->field) snprintf(out->field,sizeof(out->field),"%s",face->field)
        SC2_FACE_COPY(icon); SC2_FACE_COPY(name); SC2_FACE_COPY(tooltip); SC2_FACE_COPY(hotkey);
        #undef SC2_FACE_COPY
        return;
    }
}
bool SC2_MapButtonFace(cstring_t id, sc2ButtonFace_t *out) {
    if (!sc2_persistent_catalog || !id || !out) return false;
    *out=(sc2ButtonFace_t){0};
    sc2_resolve_face("$CButton",out,0); sc2_resolve_face(id,out,0);
    for (uint32_t i=0;i<SC2_ARRAY_LEN(sc2_button_fields);i++) {
        char *field=(char *)out+sc2_button_fields[i].offset, *token=strstr(field,"##id##");
        if (!token) continue;
        char value[256]; snprintf(value,sizeof(value),"%.*s%s%s",(int)(token-field),field,id,token+6);
        snprintf(field,sc2_button_fields[i].size,"%s",value);
    }
    return *out->icon!=0;
}
static bool sc2_expand_weapon_effect(cstring_t effect,cstring_t id,string_t out,uint32_t out_size) {
    uint32_t pos=0;
    if (!effect || !id || !out || !out_size) return false;
    out[0]='\0';
    for (cstring_t p=effect;*p;) {
        cstring_t value=p;
        uint32_t length=1;
        if (!strncmp(p,"##id##",6)) { value=id; length=(uint32_t)strlen(id); p+=6; }
        else if (!strncmp(p,"##",2)) return false;
        else p++;
        if (pos+length>=out_size) return false;
        memcpy(out+pos,value,length); pos+=length; out[pos]='\0';
    }
    return true;
}
static int sc2_weapon_index(cstring_t id) {
    if (!id || !sc2_persistent_catalog) return -1;
    for (uint32_t i=0;i<sc2_persistent_catalog->weapons_count;i++)
        if (!strcmp(sc2_persistent_catalog->weapons[i].id,id)) return (int)i;
    return -1;
}
static bool sc2_resolve_weapon_r(cstring_t lookup_id,cstring_t token_id,sc2WeaponPresentation_t *out,
                                 char ancestors[][64],uint32_t depth) {
    int index=sc2_weapon_index(lookup_id);
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH || index<0) return false;
    for (uint32_t i=0;i<depth;i++) if (!strcmp(ancestors[i],lookup_id)) {
        fprintf(stderr,"SC2 weapon '%s': cyclic parent chain at '%s'\n",token_id,lookup_id);
        return false;
    }
    snprintf(ancestors[depth],64,"%s",lookup_id);
    sc2WeaponPresentation_t const *weapon=&sc2_persistent_catalog->weapons[index];
    if (*weapon->parent && !sc2_resolve_weapon_r(weapon->parent,token_id,out,ancestors,depth+1)) {
        fprintf(stderr,"SC2 weapon '%s': unresolved or cyclic parent '%s'\n",token_id,weapon->parent);
        return false;
    }
    uint16_t fields=sc2_persistent_catalog->weapon_fields[index];
    if (fields&SC2_WEAPON_FIELD_EFFECT) out->effect_authored=true;
    if (fields&SC2_WEAPON_FIELD_EFFECT) snprintf(out->effect,sizeof(out->effect),"%s",weapon->effect);
    if (fields&SC2_WEAPON_FIELD_DISPLAY_EFFECT) snprintf(out->display_effect,sizeof(out->display_effect),"%s",weapon->display_effect);
    if (fields&SC2_WEAPON_FIELD_TARGET_FILTERS) snprintf(out->target_filters,sizeof(out->target_filters),"%s",weapon->target_filters);
    if (fields&SC2_WEAPON_FIELD_ICON) snprintf(out->icon,sizeof(out->icon),"%s",weapon->icon);
    if (fields&SC2_WEAPON_FIELD_RANGE) out->range=weapon->range;
    if (fields&SC2_WEAPON_FIELD_MINIMUM_RANGE) out->minimum_range=weapon->minimum_range;
    if (fields&SC2_WEAPON_FIELD_PERIOD) out->period=weapon->period;
    if (fields&SC2_WEAPON_FIELD_ACQUIRE_FILTERS) snprintf(out->acquire_filters,sizeof(out->acquire_filters),"%s",weapon->acquire_filters);
    if (fields&SC2_WEAPON_FIELD_MARKER) {
        out->marker_present=weapon->marker_present;
        if (weapon->marker_link_present) {
            out->marker_link_present=true;
            snprintf(out->marker_link,sizeof(out->marker_link),"%s",weapon->marker_link);
        }
        out->marker_invalid|=weapon->marker_invalid;
        out->marker_match_flags=(out->marker_match_flags&~weapon->marker_match_mask)|weapon->marker_match_flags;
        out->marker_match_mask|=weapon->marker_match_mask;
    }
    if (fields&SC2_WEAPON_FIELD_OPTIONS) {
        if (weapon->options_mask&1) out->disabled=weapon->disabled;
        if (weapon->options_mask&2) out->continuous_scan=weapon->continuous_scan;
        if (weapon->options_mask&4) out->require_enabled_attack_ability=weapon->require_enabled_attack_ability;
        out->options_mask|=weapon->options_mask;
    }
    return true;
}
static bool sc2_resolve_weapon(cstring_t lookup_id,cstring_t token_id,sc2WeaponPresentation_t *out) {
    char ancestors[SC2_MAX_CATALOG_PARENT_DEPTH][64]={{0}};
    return sc2_resolve_weapon_r(lookup_id,token_id,out,ancestors,0);
}
static bool sc2_resolve_weapon_fields(cstring_t id,sc2WeaponPresentation_t *out) {
    if (!sc2_persistent_catalog || !id || !out) return false;
    *out=(sc2WeaponPresentation_t){0};
    snprintf(out->id,sizeof(out->id),"%s",id);
    int index=sc2_weapon_index(id);
    if (index<0) return false;
    uint8_t weapon_class=sc2_persistent_catalog->weapon_classes[index];
    cstring_t base=weapon_class==SC2_WEAPON_CLASS_BASE ? "$CWeapon" :
        weapon_class==SC2_WEAPON_CLASS_LEGACY ? "$CWeaponLegacy" :
        weapon_class==SC2_WEAPON_CLASS_STRAFE ? "$CWeaponStrafe" : NULL;
    if (!base) return false;
    if (weapon_class==SC2_WEAPON_CLASS_LEGACY) {
        int base_index=sc2_weapon_index("$CWeapon");
        if (base_index>=0 && !sc2_resolve_weapon("$CWeapon",id,out)) goto invalid;
    }
    if (sc2_weapon_index(base)>=0 && !sc2_resolve_weapon(base,id,out)) goto invalid;
    if (!sc2_resolve_weapon(id,id,out)) goto invalid;
    if (out->marker_invalid) {
        fprintf(stderr,"SC2 weapon '%s': unsupported Marker.MatchFlags entry\n",id);
        goto invalid;
    }
    char expanded_effect[sizeof(out->effect)];
    if (!sc2_expand_weapon_effect(out->effect,id,expanded_effect,sizeof(expanded_effect))) {
        fprintf(stderr,"SC2 weapon '%s': invalid final Effect template '%s'\n",id,out->effect);
        goto invalid;
    }
    snprintf(out->effect,sizeof(out->effect),"%s",expanded_effect);
    if (*out->display_effect) {
        char expanded_display[sizeof(out->display_effect)];
        if (!sc2_expand_weapon_effect(out->display_effect,id,expanded_display,sizeof(expanded_display))) {
            fprintf(stderr,"SC2 weapon '%s': invalid DisplayEffect template '%s'\n",id,out->display_effect);
            goto invalid;
        }
        snprintf(out->display_effect,sizeof(out->display_effect),"%s",expanded_display);
    }
    if ((!*out->effect && !out->effect_authored) || out->range<=0 || out->period<0 || (out->period==0 && !out->continuous_scan)) return false;
    if (*out->target_filters) {
        sc2DamageEffect_t filter={0};
        if (!sc2_damage_filter(out->target_filters,&filter)) {
            fprintf(stderr,"SC2 weapon '%s': unsupported TargetFilters '%s'\n",id,out->target_filters);
            goto invalid;
        }
        out->target_required=filter.required; out->target_excluded=filter.excluded;
    }
    if (*out->acquire_filters) {
        sc2DamageEffect_t filter={0};
        if (!sc2_damage_filter(out->acquire_filters,&filter)) {
            fprintf(stderr,"SC2 weapon '%s': unsupported AcquireFilters '%s'\n",id,out->acquire_filters);
            goto invalid;
        }
        out->acquire_required=filter.required; out->acquire_excluded=filter.excluded;
    }
    return true;
invalid:
    *out=(sc2WeaponPresentation_t){0};
    snprintf(out->id,sizeof(out->id),"%s",id);
    return false;
}
static void sc2_finalize_legacy_target_filters(sc2Catalog_t *catalog) {
    if (!catalog || sc2_persistent_catalog!=catalog) return;
    FOR_LOOP(i,catalog->weapons_count) {
        sc2WeaponPresentation_t fields={0};
        cstring_t weapon_id=catalog->weapons[i].id;
        if (!sc2_resolve_weapon_fields(weapon_id,&fields) || !*fields.target_filters) continue;
        char validator_id[64];
        int written=snprintf(validator_id,sizeof(validator_id),"%sTargetFilters",weapon_id);
        if (written<0 || (uint32_t)written>=sizeof(validator_id) || sc2_find_validator(validator_id)) continue;
        if (catalog->validators_count>=SC2_ARRAY_LEN(catalog->validators)) {
            fprintf(stderr,"SC2 generated target-filter validators full at weapon '%s'\n",weapon_id);
            return;
        }
        sc2CatalogValidator_t *validator=&catalog->validators[catalog->validators_count++];
        memset(validator,0,sizeof(*validator));
        snprintf(validator->id,sizeof(validator->id),"%s",validator_id);
        snprintf(validator->class_name,sizeof(validator->class_name),"CValidatorUnitFilters");
        snprintf(validator->which,sizeof(validator->which),"Target");
        snprintf(validator->filters,sizeof(validator->filters),"%s",fields.target_filters);
        validator->fields=SC2_VF_WHICH|SC2_VF_FILTERS;
        validator->supported=true;
        validator->filter_validator=true;
    }
}
bool SC2_MapWeaponPresentation(cstring_t id, sc2WeaponPresentation_t *out) {
    if (!sc2_resolve_weapon_fields(id,out)) return false;
    if (!sc2_compile_effect(out->effect,out,NULL,0,0)) {
        /* Targeting fields remain useful for authored persistent and missile graphs;
         * execution data is exposed separately by SC2_MapWeaponCombat. */
        sc2WeaponCombatView_t combat={0};
        out->effect_count=0;
        if (!SC2_MapWeaponCombat(id,&combat) || !combat.effect_count) return false;
        if (*out->display_effect) {
            sc2WeaponPresentation_t shown={0};
            if (sc2_compile_effect(out->display_effect,&shown,NULL,0,0)) {
                out->effect_count=shown.effect_count; memcpy(out->effects,shown.effects,sizeof(out->effects));
                FOR_LOOP(i,out->effect_count) {
                    out->damage=MAX(out->damage,out->effects[i].amount);
                    FOR_LOOP(a,out->effects[i].area_count) out->splash=MAX(out->splash,out->effects[i].areas[a].radius);
                }
                return true;
            }
        }
        sc2CombatEffect_t const *display=NULL,*only_damage=NULL;
        uint32_t damage_count=0;
        FOR_LOOP(i,combat.effect_count) if (combat.effects[i].kind==SC2_COMBAT_DAMAGE) {
            only_damage=&combat.effects[i]; damage_count++;
            if (*out->display_effect && !strcmp(combat.effects[i].id,out->display_effect)) display=&combat.effects[i];
        }
        if (!display && damage_count==1) display=only_damage;
        if (display) {
            out->effects[0]=display->damage; out->effect_count=1; out->damage=display->damage.amount;
            FOR_LOOP(i,display->damage.area_count) out->splash=MAX(out->splash,display->damage.areas[i].radius);
        }
        return true;
    }
    for (int i=0;i<out->effect_count;i++) {
        out->damage=MAX(out->damage,out->effects[i].amount);
        for (int a=0;a<out->effects[i].area_count;a++) out->splash=MAX(out->splash,out->effects[i].areas[a].radius);
    }
    return out->effect_count>0;
}

static bool sc2_combat_collect(cstring_t id,sc2CombatEffect_t *effects,uint32_t *count,cstring_t *ancestors,
                               uint32_t depth,sc2CombatGraphDiagnostic_t *diagnostic) {
    if (!id || !*id) { fprintf(stderr,"SC2 combat graph: empty effect reference at depth %u\n",depth); return false; }
    for (uint32_t i=0;i<depth;i++) if (!strcmp(ancestors[i],id)) { fprintf(stderr,"SC2 combat graph '%s': cyclic effect link\n",id); return false; }
    for (uint32_t i=0;i<*count;i++) if (!strcmp(effects[i].id,id)) return true;
    if (depth>=SC2_COMBAT_GRAPH_NODES) { fprintf(stderr,"SC2 combat graph '%s': link depth exceeded\n",id); return false; }
    if (*count>=SC2_COMBAT_GRAPH_NODES) { fprintf(stderr,"SC2 combat graph '%s': node capacity %u exceeded\n",id,SC2_COMBAT_GRAPH_NODES); return false; }
    ancestors[depth]=id;
    sc2CombatEffect_t *effect=&effects[(*count)++];
    if (!sc2_resolve_runtime_effect(id,effect,diagnostic)) return false;
    for (uint32_t i=0;i<effect->link_count;i++) {
        uint8_t role=effect->links[i].role;
        if (role==SC2_COMBAT_LINK_TRANSFER_LAUNCH || role==SC2_COMBAT_LINK_ORDER_EFFECT) {
            sc2CombatEffect_t reference={.periodic_predicate_index=-1,.effect_predicate_index=-1,.effect_predicate_supported=true};
            if (!sc2_resolve_runtime_effect(effect->links[i].id,&reference,diagnostic)) {
                fprintf(stderr,"SC2 combat effect '%s': unresolved scoped reference role %u link '%s'\n",
                    effect->id,role,effect->links[i].id);
                return false;
            }
            continue;
        }
        if (role==SC2_COMBAT_LINK_CHILD || role==SC2_COMBAT_LINK_INITIAL || role==SC2_COMBAT_LINK_PERIODIC ||
            role==SC2_COMBAT_LINK_LAUNCH || role==SC2_COMBAT_LINK_IMPACT || role==SC2_COMBAT_LINK_EXPIRE ||
            role==SC2_COMBAT_LINK_FINAL || role==SC2_COMBAT_LINK_SWITCH_CASE || role==SC2_COMBAT_LINK_SWITCH_DEFAULT || role==SC2_COMBAT_LINK_AREA ||
            role==SC2_COMBAT_LINK_AMMO_EFFECT || role==SC2_COMBAT_LINK_TARGET_LOCATION || role==SC2_COMBAT_LINK_SPAWN_EFFECT)
            if (!sc2_combat_collect(effect->links[i].id,effects,count,ancestors,depth+1,diagnostic)) {
                fprintf(stderr,"SC2 combat effect '%s': unresolved role %u slot %u link '%s'\n",effect->id,role,effect->links[i].index,effect->links[i].id);
                return false;
            }
    }
    return true;
}
static sc2CombatViewCache_t *sc2_cache_combat_view(cstring_t id,sc2WeaponPresentation_t const *weapon,
                                                    sc2CombatEffect_t const *effects,uint32_t count,bool valid,
                                                    sc2CombatGraphDiagnostic_t const *diagnostic) {
    sc2CombatViewCache_t *view=malloc(sizeof(*view)+(size_t)count*sizeof(view->effects[0]));
    if (!view) return NULL;
    memset(view,0,sizeof(*view)); snprintf(view->weapon_id,sizeof(view->weapon_id),"%s",id);
    if (!valid && diagnostic && diagnostic->validator_id[0]) {
        view->diagnostic=malloc(sizeof(*view->diagnostic));
        if (view->diagnostic) *view->diagnostic=*diagnostic;
    }
    view->count=count; view->valid=valid;
    if (weapon) view->weapon=*weapon;
    if (count && effects) memcpy(view->effects,effects,(size_t)count*sizeof(effects[0]));
    view->next=sc2_persistent_catalog->combat_views; sc2_persistent_catalog->combat_views=view;
    return view;
}
static void sc2_combat_view_copy_diagnostic(sc2WeaponCombatView_t *out,sc2CombatViewCache_t const *cached) {
    if (!cached->diagnostic) return;
    snprintf(out->failed_effect,sizeof(out->failed_effect),"%s",cached->diagnostic->effect_id);
    snprintf(out->failed_validator,sizeof(out->failed_validator),"%s",cached->diagnostic->validator_id);
}
static bool sc2_combat_bind_weapon_filters(cstring_t graph_id,sc2CombatEffect_t *effects,uint32_t count,
                                           sc2WeaponPresentation_t const *weapon,bool *context_used) {
    if (context_used) *context_used=false;
    /* Weapon field resolution already validated authored filter tokens. */
    bool has_valid_target_filters=weapon && (weapon->target_required || weapon->target_excluded);
    FOR_LOOP(i,count) if (effects[i].effect_predicate_weapon_filters) {
        sc2CombatEffect_t *effect=&effects[i];
        bool matches=false,saw_missing=false;
        if (effect->effect_predicate_search_filters) {
            matches=has_valid_target_filters && effect->kind==SC2_COMBAT_ENUM_AREA && effect->search_filters_present && *weapon->target_filters &&
                effect->search_required==weapon->target_required && effect->search_excluded==weapon->target_excluded;
        } else if (effect->kind==SC2_COMBAT_MODIFY_UNIT) {
            matches=has_valid_target_filters;
        } else {
            bool supported_class=(effect->kind==SC2_COMBAT_LAUNCH_MISSILE && effect->validate_weapon) ||
                effect->kind==SC2_COMBAT_APPLY_BEHAVIOR || effect->kind==SC2_COMBAT_REMOVE_BEHAVIOR;
            matches=supported_class && effect->weapon_filter_slot_mask!=0;
        }
        FOR_LOOP(j,effect->link_count) if (effect->links[j].role==SC2_COMBAT_LINK_VALIDATOR &&
            !sc2_find_validator(effect->links[j].id)) {
            saw_missing=true;
            if (effect->effect_predicate_search_filters) {
                size_t id_length=strlen(effect->id),link_length=strlen(effect->links[j].id);
                if (link_length!=id_length+13 || strncmp(effect->links[j].id,effect->id,id_length) ||
                    strcmp(effect->links[j].id+id_length,"TargetFilters")) matches=false;
            } else if (effect->kind==SC2_COMBAT_MODIFY_UNIT) {
                if (!sc2_effect_target_filter_alias(effect->id,effect->links[j].id)) matches=false;
            } else {
                uint32_t slot=effect->links[j].index;
                if (slot>=8 || !(effect->weapon_filter_slot_mask&(1u<<slot))) matches=false;
            }
        }
        if (!matches || !saw_missing) {
            fprintf(stderr,"SC2 combat graph '%s' with weapon '%s': unresolved target-filter context at '%s' (kind=%u slots=0x%02x search=%u missing=%u)\n",
                graph_id,weapon->id,effect->id,effect->kind,effect->weapon_filter_slot_mask,
                effect->effect_predicate_search_filters?1u:0u,saw_missing?1u:0u);
            return false;
        }
        if (!effect->effect_predicate_search_filters) {
            effect->primary_required|=weapon->target_required;
            effect->primary_excluded|=weapon->target_excluded;
        }
        if (context_used) *context_used=true;
        effect->effect_predicate_weapon_filters=false;
        effect->effect_predicate_search_filters=false;
    }
    return true;
}
bool SC2_MapWeaponFields(cstring_t id,sc2WeaponPresentation_t *out) {
    return sc2_resolve_weapon_fields(id,out);
}
bool SC2_MapWeaponCombat(cstring_t id,sc2WeaponCombatView_t *out) {
    if (!out) return false;
    *out=(sc2WeaponCombatView_t){0};
    if (!sc2_persistent_catalog || !id || !*id) return false;
    sc2CombatViewCache_t *cached=sc2_persistent_catalog->combat_views;
    while (cached) {
        if (!cached->is_effect_graph && !strcmp(cached->weapon_id,id)) {
            out->weapon=cached->weapon; out->effects=cached->effects; out->effect_count=cached->count;
            out->weapon_context_used=cached->weapon_context_used;
            sc2_combat_view_copy_diagnostic(out,cached);
            return cached->valid;
        }
        cached=cached->next;
    }
    if (!sc2_resolve_weapon_fields(id,&out->weapon)) {
        fprintf(stderr,"SC2 weapon '%s': unresolved effective weapon fields\n",id);
        (void)sc2_cache_combat_view(id,&out->weapon,NULL,0,false,NULL);
        return false;
    }
    if (!*out->weapon.effect && out->weapon.effect_authored) {
        (void)sc2_cache_combat_view(id,&out->weapon,NULL,0,true,NULL);
        return true;
    }
    sc2CombatEffect_t *effects=calloc(SC2_COMBAT_GRAPH_NODES,sizeof(*effects));
    if (!effects) return false;
    cstring_t ancestors[SC2_COMBAT_GRAPH_NODES]={0};
    uint32_t count=0;
    sc2CombatGraphDiagnostic_t diagnostic={0};
    bool weapon_context_used=false;
    bool collected=sc2_combat_collect(out->weapon.effect,effects,&count,ancestors,0,&diagnostic);
    if (collected && !sc2_combat_bind_weapon_filters(id,effects,count,&out->weapon,&weapon_context_used)) collected=false;
    if (!collected) {
        fprintf(stderr,"SC2 weapon '%s': unresolved combat effect graph rooted at '%s'\n",id,out->weapon.effect);
        snprintf(out->failed_effect,sizeof(out->failed_effect),"%s",diagnostic.effect_id);
        snprintf(out->failed_validator,sizeof(out->failed_validator),"%s",diagnostic.validator_id);
        free(effects); (void)sc2_cache_combat_view(id,&out->weapon,NULL,0,false,&diagnostic); return false;
    }
    sc2CombatViewCache_t *view=sc2_cache_combat_view(id,&out->weapon,effects,count,true,NULL);
    free(effects);
    if (!view) return false;
    view->weapon_context_used=weapon_context_used; out->weapon_context_used=weapon_context_used;
    out->effects=view->effects; out->effect_count=count;
    return true;
}
bool SC2_MapWeaponDefinitionExists(cstring_t id) {
    int index=sc2_weapon_index(id);
    return index>=0 && sc2_persistent_catalog->weapon_classes[index]!=SC2_WEAPON_CLASS_NONE;
}
cstring_t SC2_MapAbilityClass(cstring_t id) {
    if (!sc2_persistent_catalog || !id || !*id) return NULL;
    FOR_LOOP(i,sc2_persistent_catalog->abilities_count)
        if (!strcasecmp(sc2_persistent_catalog->abilities[i].id,id)) return sc2_persistent_catalog->abilities[i].class_name;
    return NULL;
}
bool SC2_MapAbilityBehavior(cstring_t id,sc2AbilityBehavior_t *out) {
    if (out) memset(out,0,sizeof(*out));
    if (!sc2_persistent_catalog || !id || !*id || !out) return false;
    uint32_t index=sc2_catalog_ability_index(sc2_persistent_catalog,id);
    if (index==UINT32_MAX) return false;
    sc2CatalogAbility_t const *ability=&sc2_persistent_catalog->abilities[index];
    if (!strstr(ability->class_name,"CAbilBehavior")) return false;
    sc2CatalogAbility_t effective={0};
    sc2_resolve_ability_defaults(ability,&effective,0);
    if (effective.fields&SC2_ABIL_ENERGY_COST) {
        out->energy_cost=effective.energy_cost;
        out->energy_cost_present=effective.energy_cost_present;
    }
    sc2CatalogAbilityCommand_t on_command={0},off_command={0}; bool on_found=false,off_found=false;
    sc2_resolve_ability_command(ability,"On",&on_command,&on_found,0);
    sc2_resolve_ability_command(ability,"Off",&off_command,&off_found,0);
    if (on_found) { out->on_requirement_count=MIN(on_command.requirement_count,SC2_ARRAY_LEN(out->on_requirements)); memcpy(out->on_requirements,on_command.requirements,sizeof(out->on_requirements)); }
    if (off_found) { out->off_requirement_count=MIN(off_command.requirement_count,SC2_ARRAY_LEN(out->off_requirements)); memcpy(out->off_requirements,off_command.requirements,sizeof(out->off_requirements)); }
    char chain[SC2_MAX_CATALOG_PARENT_DEPTH][SC2_TECH_ID_LEN]; uint32_t count=0;
    for (uint32_t depth=0;ability && depth<SC2_MAX_CATALOG_PARENT_DEPTH;depth++) {
        snprintf(chain[count++],sizeof(chain[0]),"%s",ability->id);
        ability=*ability->parent ? sc2_catalog_ability_id(sc2_persistent_catalog,ability->parent) : NULL;
    }
    while (count) {
        ability=sc2_catalog_ability_id(sc2_persistent_catalog,chain[--count]);
        if (!ability) continue;
        if (ability->toggle_present) { out->toggle=ability->toggle; out->toggle_present=true; }
        uint32_t ability_index=(uint32_t)(ability-sc2_persistent_catalog->abilities);
        FOR_LOOP(i,sc2_persistent_catalog->ability_behavior_links_count) if (sc2_persistent_catalog->ability_behavior_links[i].ability_index==ability_index) {
            cstring_t behavior_id=sc2_persistent_catalog->ability_behavior_links[i].behavior;
            bool duplicate=false;
            for (uint32_t j=0;j<out->behavior_count;j++) if (!strcasecmp(out->behaviors[j],behavior_id)) duplicate=true;
            if (!duplicate) {
                if (out->behavior_count>=SC2_ARRAY_LEN(out->behaviors)) {
                    fprintf(stderr,"SC2 ability '%s': inherited BehaviorArray exceeds public capacity\n",id);
                    memset(out,0,sizeof(*out)); return false;
                }
                snprintf(out->behaviors[out->behavior_count++],sizeof(out->behaviors[0]),"%s",behavior_id);
            }
        }
    }
    return out->behavior_count>0 || out->toggle_present;
}
cstring_t SC2_MapCatalogProfile(void) {
    return sc2_active_catalog_profile;
}
cstring_t SC2_MapCatalogRoot(uint32_t index) {
    cstring_t const *roots=sc2_catalog_roots();
    if (!roots) return NULL;
    for (uint32_t i=0;roots[i];i++) if (i==index) return roots[i];
    return NULL;
}
void SC2_MapCatalogLayoutIncludes(cstring_t descriptor, sc2MapLayoutIncludeFn visit, void *context) {
    if (!descriptor || !*descriptor || !visit) return;
    cstring_t const *roots=sc2_catalog_roots();
    if (!roots) return;
    for (uint32_t i=0;roots[i];i++) {
        xmlDoc *doc=sc2_read_catalog_xml(roots[i],descriptor);
        if (!doc) continue;
        xmlNode *root=xmlDocGetRootElement(doc);
        if (root) for (xmlNode *node=root->children;node;node=node->next) {
            if (node->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)node->name,"Include")) continue;
            xmlChar *path=xmlGetProp(node,(xmlChar *)"path");
            if (path && *path) visit((cstring_t)path,context);
            if (path) xmlFree(path);
        }
        xmlFreeDoc(doc);
    }
}

static cstring_t sc2_catalog_query_prefix(int32_t catalog) {
    switch (catalog) {
        case 0: return "Abil"; case 3: return "Actor"; case 14: return "Behavior";
        case 17: return "Button"; case 32: return "Effect"; case 36: return "Footprint";
        case 20: return "Character"; case 45: return "Item"; case 51: return "Location";
        case 19: return "Campaign";
        case 53: return "Map"; case 54: return "Model";
        case 56: return "Mover"; case 57: return "Objective"; case 65: return "Requirement";
        case 66: return "RequirementNode"; case 74: return "Sound"; case 91: return "Tile";
        case 94: return "Unit"; case 95: return "Upgrade"; case 97: return "Validator";
        case 103: return "Weapon"; default: return NULL;
    }
}
static cstring_t const sc2_catalog_query_fallback_files[]={
    "GameData\\GameData.xml","GameData\\AbilData.xml","GameData\\HeroAbilData.xml",
    "GameData\\ActorData.xml","GameData\\BehaviorData.xml","GameData\\ButtonData.xml",
    "GameData\\EffectData.xml","GameData\\FootprintData.xml","GameData\\ItemData.xml",
    "GameData\\CharacterData.xml","GameData\\LocationData.xml","GameData\\MapData.xml","GameData\\ModelData.xml","GameData\\MoverData.xml",
    "GameData\\ObjectiveData.xml","GameData\\RequirementData.xml","GameData\\RequirementNodeData.xml",
    "GameData\\SoundData.xml","GameData\\TileData.xml","GameData\\UnitData.xml",
    "GameData\\CampaignData.xml","GameData\\sc2data.xml",
    "GameData\\UpgradeData.xml","GameData\\ValidatorData.xml","GameData\\WeaponData.xml",NULL
};
static sc2CatalogQueryStore_t *sc2_catalog_query_store(int32_t catalog) {
    if (!sc2_persistent_catalog || catalog<0 || catalog>=109 || !sc2_catalog_query_prefix(catalog)) return NULL;
    sc2CatalogQueryStore_t *store=sc2_persistent_catalog->catalog_queries[catalog];
    if (store) return store;
    store=(sc2CatalogQueryStore_t *)calloc(1,sizeof(*store));
    if (!store || !sc2_cq_store_init(store)) { free(store); return NULL; }
    sc2MapSource_t map_source;
    bool source_opened=sc2_source_open(&map_source,sc2_persistent_catalog->catalog_query_map_path);
    sc2CatalogQueryReadContext_t context={source_opened ? &map_source : NULL};
    cstring_t loose_root[]={"",NULL}; cstring_t map_root[]={"Map",NULL};
    cstring_t const *roots=sc2_active_catalog_roots_available ? sc2_catalog_roots() : loose_root;
    bool ok=source_opened && sc2_catalog_query_load_kind(store,catalog,sc2_catalog_query_prefix(catalog),roots,
                                         sc2_catalog_query_fallback_files,&context,sc2_catalog_query_read_doc);
    if (ok) ok=sc2_catalog_query_load_kind(store,catalog,sc2_catalog_query_prefix(catalog),map_root,
                                            sc2_catalog_query_fallback_files,&context,sc2_catalog_query_read_doc);
    /* Campaign is a GameData-only catalog on retail profiles whose GameData.xml
     * manifest omits campaign entries. Read its authored files in root order. */
    if(ok && catalog==19) {
        static cstring_t const campaign_files[]={"GameData\\CampaignData.xml","GameData\\sc2data.xml",NULL};
        for(uint32_t r=0;roots[r]&&ok;r++) for(uint32_t f=0;campaign_files[f]&&ok;f++) {
            xmlDoc *doc=sc2_catalog_query_read_doc(&context,roots[r],campaign_files[f]);
            if(!doc) continue;
            ok=sc2_cq_parse_doc(store,catalog,"Campaign",&context,roots[r],doc,sc2_catalog_query_read_doc,0);
            xmlFreeDoc(doc);
        }
    }
    if (source_opened) sc2_source_close(&map_source);
    if (!ok) { fprintf(stderr,"SC2 catalog query: failed to load catalog %d\n",catalog); sc2_cq_store_destroy(store); free(store); return NULL; }
    sc2_persistent_catalog->catalog_queries[catalog]=store;
    return store;
}
uint32_t SC2_MapCatalogEntryCount(int32_t catalog) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s ? sc2_catalog_query_entry_count(&s->query,catalog) : 0;
}
cstring_t SC2_MapCatalogEntryGet(int32_t catalog,uint32_t index) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s ? sc2_catalog_query_entry_get(&s->query,catalog,index) : "";
}
bool SC2_MapCatalogEntryValid(int32_t catalog,cstring_t entry) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s && sc2_catalog_query_entry_valid(&s->query,catalog,entry);
}
bool SC2_MapCatalogEntryDefault(int32_t catalog,cstring_t entry) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s && sc2_catalog_query_entry_default(&s->query,catalog,entry);
}
cstring_t SC2_MapCatalogEntryParent(int32_t catalog,cstring_t entry) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s ? sc2_catalog_query_entry_parent(&s->query,catalog,entry) : "";
}
cstring_t SC2_MapCatalogEntryScope(int32_t catalog,cstring_t entry) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s ? sc2_catalog_query_entry_scope(&s->query,catalog,entry) : "";
}
static int32_t sc2_catalog_query_id_for_scope(cstring_t scope) {
    if (!scope || scope[0]!='C') return -1;
    int32_t selected=-1; size_t best=0;
    for (int32_t i=0;i<109;++i) { cstring_t prefix=sc2_catalog_query_prefix(i); if (!prefix) continue; size_t n=strlen(prefix); if (n>best && !strncasecmp(scope+1,prefix,n)) { best=n; selected=i; } }
    return selected;
}
uint32_t SC2_MapCatalogFieldCount(cstring_t scope) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(sc2_catalog_query_id_for_scope(scope)); return s ? sc2_catalog_query_field_count(&s->query,scope) : 0;
}
cstring_t SC2_MapCatalogFieldGet(cstring_t scope,uint32_t index) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(sc2_catalog_query_id_for_scope(scope)); return s ? sc2_catalog_query_field_get(&s->query,scope,index) : "";
}
bool SC2_MapCatalogFieldExists(cstring_t scope,cstring_t field) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(sc2_catalog_query_id_for_scope(scope)); return s && sc2_catalog_query_field_exists(&s->query,scope,field);
}
bool SC2_MapCatalogFieldIsArray(cstring_t scope,cstring_t field) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(sc2_catalog_query_id_for_scope(scope)); return s && sc2_catalog_query_field_is_array(&s->query,scope,field);
}
bool SC2_MapCatalogFieldIsScope(cstring_t scope,cstring_t field) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(sc2_catalog_query_id_for_scope(scope)); return s && sc2_catalog_query_field_is_scope(&s->query,scope,field);
}
cstring_t SC2_MapCatalogFieldType(cstring_t scope,cstring_t field) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(sc2_catalog_query_id_for_scope(scope)); return s ? sc2_catalog_query_field_type(&s->query,scope,field) : "";
}
int32_t SC2_MapCatalogFieldTypeCategory(cstring_t scope,cstring_t field) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(sc2_catalog_query_id_for_scope(scope)); return s ? sc2_catalog_query_field_type_category(&s->query,scope,field) : -1;
}
uint32_t SC2_MapCatalogFieldValueCount(int32_t catalog,cstring_t entry,cstring_t path,int32_t player) {
    entry=SC2_MapCatalogLinkReplacement(player,catalog,entry);
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s ? sc2_catalog_query_field_value_count(&s->query,catalog,entry,path,player) : 0;
}
cstring_t SC2_MapCampaignEntryForSaveIndex(uint32_t wanted) {
    sc2CatalogQueryStore_t *store=sc2_catalog_query_store(19);
    if(!store) return NULL;
    uint32_t ordinal=0;
    for(uint32_t i=0;i<store->query.entry_count;i++) {
        sc2CatalogQueryEntry_t const *entry=&store->query.entries[i];
        if(entry->catalog!=19 || !(entry->flags&SC2_CATALOG_QUERY_ENTRY_DEFINED)) continue;
        cstring_t id=sc2_catalog_query_string(&store->query,entry->id);
        cstring_t save=sc2_catalog_query_field_value(&store->query,19,id,"CampaignData.SaveName",1);
        if(!save || !*save) continue;
        bool seen=false;
        for(uint32_t prior=0;prior<i;prior++) {
            sc2CatalogQueryEntry_t const *candidate=&store->query.entries[prior];
            if(candidate->catalog!=19 || !(candidate->flags&SC2_CATALOG_QUERY_ENTRY_DEFINED)) continue;
            cstring_t prior_id=sc2_catalog_query_string(&store->query,candidate->id);
            cstring_t prior_save=sc2_catalog_query_field_value(&store->query,19,prior_id,"CampaignData.SaveName",1);
            if(prior_save && *prior_save && !strcmp(prior_save,save)) { seen=true; break; }
        }
        if(seen) continue;
        if(ordinal++==wanted) return id;
    }
    return NULL;
}
cstring_t SC2_MapCatalogFieldValue(int32_t catalog,cstring_t entry,cstring_t path,int32_t player) {
    entry=SC2_MapCatalogLinkReplacement(player,catalog,entry);
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s ? sc2_cq_substitute_id(s,sc2_catalog_query_field_value(&s->query,catalog,entry,path,player),entry) : "";
}
cstring_t SC2_MapCatalogFieldValueDefault(int32_t catalog,cstring_t entry,cstring_t path) {
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); return s ? sc2_cq_substitute_id(s,sc2_catalog_query_field_value_default(&s->query,catalog,entry,path),entry) : "";
}
int32_t SC2_MapCatalogFieldValueAsInt(int32_t catalog,cstring_t entry,cstring_t path,int32_t player) {
    entry=SC2_MapCatalogLinkReplacement(player,catalog,entry);
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); int32_t result=0;
    if (s) (void)sc2_catalog_query_field_value_as_int(&s->query,catalog,entry,path,player,&result);
    return result;
}
bool SC2_MapCatalogFieldValueSet(int32_t catalog,cstring_t entry,cstring_t path,int32_t player,cstring_t value) {
    entry=SC2_MapCatalogLinkReplacement(player,catalog,entry);
    sc2CatalogQueryStore_t *s=sc2_catalog_query_store(catalog); if (!s || !value) return false;
    uint32_t text=sc2_cq_intern(s,value); if (!text) return false;
    if (!sc2_cq_grow((void **)&s->query.overrides,&s->query.override_capacity,s->query.override_count+1,sizeof(*s->query.overrides))) return false;
    return sc2_catalog_query_field_value_set(&s->query,catalog,entry,path,player,s->query.strings[text]);
}
bool SC2_MapCatalogLinkReplace(int32_t player,int32_t catalog,cstring_t old_link,cstring_t new_link) {
    if (!sc2_persistent_catalog || !old_link || !new_link) return false;
    sc2CatalogLinkReplacement_t *items=sc2_persistent_catalog->catalog_replacements;
    if (!*new_link || (sc2_persistent_catalog->catalog_replacements_count<sc2_persistent_catalog->catalog_replacements_capacity &&
        sc2_catalog_link_replacement_get(items,sc2_persistent_catalog->catalog_replacements_count,player,catalog,old_link)!=old_link))
        return sc2_catalog_link_replacement_update(items,&sc2_persistent_catalog->catalog_replacements_count,
            sc2_persistent_catalog->catalog_replacements_capacity,player,catalog,old_link,new_link);
    if (!sc2_cq_grow((void **)&sc2_persistent_catalog->catalog_replacements,
        &sc2_persistent_catalog->catalog_replacements_capacity,
        sc2_persistent_catalog->catalog_replacements_count+1,sizeof(*items))) return false;
    return sc2_catalog_link_replacement_update(sc2_persistent_catalog->catalog_replacements,
        &sc2_persistent_catalog->catalog_replacements_count,sc2_persistent_catalog->catalog_replacements_capacity,
        player,catalog,old_link,new_link);
}
cstring_t SC2_MapCatalogLinkReplacement(int32_t player,int32_t catalog,cstring_t link) {
    if (!sc2_persistent_catalog || !link) return link ? link : "";
    return sc2_catalog_link_replacement_get(sc2_persistent_catalog->catalog_replacements,
        sc2_persistent_catalog->catalog_replacements_count,player,catalog,link);
}
static sc2UserType_t *sc2_userdata_find(cstring_t type) {
    return sc2_persistent_catalog
        ? sc2_userdata_type(&sc2_persistent_catalog->userdata, type, false)
        : NULL;
}

static sc2UserValue_t *sc2_userdata_get_value(sc2UserType_t *type,
                                               cstring_t instance_id,
                                               cstring_t field_id,
                                               uint32_t index, bool create) {
    int32_t field_index = sc2_userdata_field_index(type, field_id);
    if (field_index < 0) return NULL;
    sc2UserInstance_t *instance = sc2_userdata_instance(type, instance_id, create);
    return sc2_userdata_value(type, instance, (uint32_t)field_index, index, create);
}

uint32_t SC2_MapUserDataInstanceCount(cstring_t type) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    return entry ? entry->instance_count : 0;
}

cstring_t SC2_MapUserDataInstance(cstring_t type, uint32_t index) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    return entry && index < entry->instance_count ? entry->instances[index].id : NULL;
}

bool SC2_MapUserDataInstanceExists(cstring_t type, cstring_t instance) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    if (!instance || !*instance) return false;
    return sc2_userdata_instance(entry, instance, false) != NULL;
}

uint32_t SC2_MapUserDataFieldCount(cstring_t type) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    return entry ? entry->field_count : 0;
}

cstring_t SC2_MapUserDataField(cstring_t type, uint32_t index) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    return entry && index < entry->field_count ? entry->fields[index].id : NULL;
}

int32_t SC2_MapUserDataFieldType(cstring_t type, cstring_t field) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    int32_t type_id = -1;
    return sc2_userdata_field_type(entry, field, &type_id) ? type_id : -1;
}

uint32_t SC2_MapUserDataFieldValueCount(cstring_t type, cstring_t field) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    int32_t index = sc2_userdata_field_index(entry, field);
    return index >= 0 ? entry->fields[index].count : 0;
}

bool SC2_MapUserDataFieldModifiable(cstring_t type, cstring_t field) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    int32_t index = sc2_userdata_field_index(entry, field);
    return index >= 0 && entry->fields[index].modifiable;
}

static bool sc2_userdata_catalog_default_reference_matches(cstring_t type, cstring_t instance) {
    if (!sc2_persistent_catalog || !type || !*type || !instance || !*instance) return false;
    for (size_t catalog = 0; catalog < SC2_ARRAY_LEN(sc2_persistent_catalog->catalog_queries); catalog++) {
        sc2CatalogQueryStore_t *store = sc2_persistent_catalog->catalog_queries[catalog];
        if (!store) continue;
        int32_t entry = sc2_catalog_query_entry_index(&store->query, (int32_t)catalog, instance);
        if (entry < 0 || !(store->query.entries[entry].flags & SC2_CATALOG_QUERY_ENTRY_DEFAULT)) continue;
        cstring_t reference = sc2_catalog_query_field_value(&store->query, (int32_t)catalog, instance,
                                                             "UserReference", SC2_CATALOG_QUERY_ANY_PLAYER);
        reference = sc2_cq_substitute_id(store, reference, instance);
        char reference_type[128], reference_instance[256];
        if (sc2_userdata_reference_type(reference, reference_type, sizeof(reference_type)) &&
            sc2_userdata_reference_instance(reference, reference_instance, sizeof(reference_instance)) &&
            !strcmp(reference_type, type) && !strcmp(reference_instance, instance)) return true;
    }
    return false;
}

bool SC2_MapUserDataResolveDefaultReference(cstring_t type, cstring_t instance) {
    if (!type || strlen(type) >= sizeof(((sc2ResolvedDefaultUserRef_t *)0)->type) ||
        !instance || strlen(instance) >= sizeof(((sc2ResolvedDefaultUserRef_t *)0)->instance) ||
        !sc2_userdata_catalog_default_reference_matches(type, instance)) return false;
    sc2Catalog_t *catalog = sc2_persistent_catalog;
    for (uint32_t i = 0; i < catalog->resolved_default_user_ref_count; i++)
        if (!strcmp(catalog->resolved_default_user_refs[i].type, type) &&
            !strcmp(catalog->resolved_default_user_refs[i].instance, instance)) return true;
    if (catalog->resolved_default_user_ref_count == catalog->resolved_default_user_ref_capacity) {
        uint32_t next = catalog->resolved_default_user_ref_capacity ? catalog->resolved_default_user_ref_capacity * 2 : 8;
        if (next < catalog->resolved_default_user_ref_capacity ||
            next > UINT32_MAX / sizeof(*catalog->resolved_default_user_refs)) return false;
        sc2ResolvedDefaultUserRef_t *refs = realloc(catalog->resolved_default_user_refs,
            (size_t)next * sizeof(*refs));
        if (!refs) return false;
        catalog->resolved_default_user_refs = refs;
        catalog->resolved_default_user_ref_capacity = next;
    }
    sc2ResolvedDefaultUserRef_t *ref = &catalog->resolved_default_user_refs[catalog->resolved_default_user_ref_count++];
    snprintf(ref->type, sizeof(ref->type), "%s", type);
    snprintf(ref->instance, sizeof(ref->instance), "%s", instance);
    return true;
}

static bool sc2_userdata_default_reference_resolved(cstring_t type, cstring_t instance) {
    if (!sc2_persistent_catalog || !type || !instance) return false;
    for (uint32_t i = 0; i < sc2_persistent_catalog->resolved_default_user_ref_count; i++) {
        sc2ResolvedDefaultUserRef_t const *ref = &sc2_persistent_catalog->resolved_default_user_refs[i];
        if (!strcmp(ref->type, type) && !strcmp(ref->instance, instance)) return true;
    }
    return false;
}

bool SC2_MapUserDataGet(cstring_t type, cstring_t instance, cstring_t field,
                        uint32_t index, string_t out, uint32_t out_size) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    if (!entry || !instance || !field || !out || !out_size) return false;
    sc2UserInstance_t *row = sc2_userdata_instance(entry, instance, false);
    if (!row && !*instance && SC2_MapUserDataInstanceExists(type, "[Default]"))
        row = sc2_userdata_instance(entry, "[Default]", false);
    if (!row && *instance && sc2_userdata_default_reference_resolved(type, instance) &&
        SC2_MapUserDataInstanceExists(type, "[Default]"))
        row = sc2_userdata_instance(entry, "[Default]", false);
    if (!row) return false;
    int32_t field_index = sc2_userdata_field_index(entry, field);
    if (field_index < 0 || index >= entry->fields[field_index].count) return false;
    sc2UserValue_t *value = sc2_userdata_value(entry, row, (uint32_t)field_index, index, false);
    cstring_t text = value ? (value->override_value ? value->override_value : value->authored_value) : NULL;
    if (!text && strcmp(instance, "[Default]")) {
        value = sc2_userdata_get_value(entry, "[Default]", field, index, false);
        text = value ? (value->override_value ? value->override_value : value->authored_value) : NULL;
    }
    if (!text) text = sc2_userdata_typed_default(entry->fields[field_index].type_name);
    if (!text || strlen(text) >= out_size) return false;
    memcpy(out, text, strlen(text) + 1);
    return true;
}

bool SC2_MapUserDataSet(cstring_t type, cstring_t instance, cstring_t field,
                        uint32_t index, cstring_t text) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    int32_t field_index = sc2_userdata_field_index(entry, field);
    if (field_index < 0 || !instance || !text || !entry->fields[field_index].modifiable) return false;
    sc2UserInstance_t *row = sc2_userdata_instance(entry, instance, false);
    if (!row && !*instance && SC2_MapUserDataInstanceExists(type, "[Default]"))
        row = sc2_userdata_instance(entry, instance, true);
    if (!row) return false;
    char *copy = strdup(text);
    if (!copy) return false;
    sc2UserValue_t *value = sc2_userdata_value(entry, row, (uint32_t)field_index, index, true);
    if (!value) { free(copy); return false; }
    free(value->override_value);
    value->override_value = copy;
    return true;
}

bool SC2_MapUserDataReset(cstring_t type, cstring_t instance, cstring_t field,
                          int32_t index) {
    sc2UserType_t *entry = sc2_userdata_find(type);
    sc2UserInstance_t *row = sc2_userdata_instance(entry, instance, false);
    if (!row || index < -1) return false;
    int32_t field_index = field ? sc2_userdata_field_index(entry, field) : -1;
    if (field && field_index < 0) return false;
    if (field_index >= 0 && index >= 0 && (uint32_t)index >= entry->fields[field_index].count)
        return false;
    for (uint32_t i = 0; i < row->value_count; i++) {
        sc2UserValue_t *value = &row->values[i];
        if ((field_index < 0 || value->field_index == (uint32_t)field_index) &&
            (index < 0 || value->index == (uint32_t)index) && value->override_value) {
            free(value->override_value);
            value->override_value = NULL;
        }
    }
    return true;
}

bool SC2_MapUserDataResetAll(void) {
    if (!sc2_persistent_catalog) return false;
    sc2UserDataCatalog_t *catalog = &sc2_persistent_catalog->userdata;
    for (uint32_t t = 0; t < catalog->type_count; t++)
        for (uint32_t i = 0; i < catalog->types[t].instance_count; i++)
            (void)SC2_MapUserDataReset(catalog->types[t].id,
                                       catalog->types[t].instances[i].id,
                                       NULL, -1);
    for (uint32_t t = 0; t < catalog->type_count; t++)
        if (catalog->types[t].empty_reference_created)
            (void)SC2_MapUserDataReset(catalog->types[t].id, "", NULL, -1);
    return true;
}
bool SC2_MapCombatEffectGraph(cstring_t id,sc2CombatEffect_t const **effects,uint32_t *count) {
    if (effects) *effects=NULL; if (count) *count=0;
    if (!sc2_persistent_catalog || !id || !*id || !effects || !count) return false;
    for (sc2CombatViewCache_t *cached=sc2_persistent_catalog->combat_views;cached;cached=cached->next)
        if (cached->is_effect_graph && !*cached->context_weapon_id && !strcmp(cached->weapon_id,id)) { *effects=cached->effects; *count=cached->count; return cached->valid; }
    sc2CombatEffect_t *nodes=calloc(SC2_COMBAT_GRAPH_NODES,sizeof(*nodes));
    if (!nodes) return false;
    cstring_t ancestors[SC2_COMBAT_GRAPH_NODES]={0}; uint32_t node_count=0;
    bool valid=sc2_combat_collect(id,nodes,&node_count,ancestors,0,NULL);
    if (valid) FOR_LOOP(i,node_count) if (nodes[i].effect_predicate_weapon_filters) {
        fprintf(stderr,"SC2 combat effect graph '%s': target-filter validator requires weapon context\n",id);
        valid=false; break;
    }
    sc2CombatViewCache_t *view=sc2_cache_combat_view(id,NULL,nodes,valid ? node_count : 0,valid,NULL);
    free(nodes);
    if (!view) return false;
    view->is_effect_graph=true; *effects=view->effects; *count=view->count; return valid;
}
bool SC2_MapCombatEffectGraphForWeapon(cstring_t root_id,cstring_t weapon_id,sc2WeaponCombatView_t *out) {
    if (!out) return false;
    *out=(sc2WeaponCombatView_t){0};
    if (!sc2_persistent_catalog || !root_id || !*root_id || !weapon_id || !*weapon_id) return false;
    for (sc2CombatViewCache_t *cached=sc2_persistent_catalog->combat_views;cached;cached=cached->next)
        if (cached->is_effect_graph && !strcmp(cached->weapon_id,root_id) &&
            !strcmp(cached->context_weapon_id,weapon_id)) {
            out->weapon=cached->weapon; out->effects=cached->effects; out->effect_count=cached->count;
            out->weapon_context_used=cached->weapon_context_used;
            sc2_combat_view_copy_diagnostic(out,cached); return cached->valid;
        }
    if (!sc2_resolve_weapon_fields(weapon_id,&out->weapon)) {
        fprintf(stderr,"SC2 combat graph '%s': missing weapon filter context '%s'\n",root_id,weapon_id);
        return false;
    }
    sc2CombatEffect_t *nodes=calloc(SC2_COMBAT_GRAPH_NODES,sizeof(*nodes));
    if (!nodes) return false;
    cstring_t ancestors[SC2_COMBAT_GRAPH_NODES]={0}; uint32_t node_count=0;
    bool weapon_context_used=false;
    sc2CombatGraphDiagnostic_t diagnostic={0};
    bool valid=sc2_combat_collect(root_id,nodes,&node_count,ancestors,0,&diagnostic) &&
        sc2_combat_bind_weapon_filters(root_id,nodes,node_count,&out->weapon,&weapon_context_used);
    sc2CombatViewCache_t *view=sc2_cache_combat_view(root_id,&out->weapon,nodes,valid?node_count:0,valid,&diagnostic);
    free(nodes);
    if (!view) return false;
    view->is_effect_graph=true;
    snprintf(view->context_weapon_id,sizeof(view->context_weapon_id),"%s",weapon_id);
    view->weapon_context_used=weapon_context_used; out->weapon_context_used=weapon_context_used;
    sc2_combat_view_copy_diagnostic(out,view);
    out->effects=view->effects; out->effect_count=view->count;
    return valid;
}

cstring_t SC2_MapResolveSound(cstring_t sound_id, int asset) {
    static char path[MAX_PATHLEN];
    enum { SC2_SOUND_CATALOG = 74 };
    if (!sc2_persistent_catalog || !sound_id || !*sound_id || asset < -1) return "";
    sc2CatalogQueryStore_t *store = sc2_catalog_query_store(SC2_SOUND_CATALOG);
    if (!store) return "";
    uint32_t count = sc2_catalog_query_field_value_count(&store->query, SC2_SOUND_CATALOG,
        sound_id, "AssetArray", SC2_CATALOG_QUERY_ANY_PLAYER);
    uint32_t selected = asset < 0 ? 0u : (uint32_t)asset;
    if (selected >= count) return "";
    char field[64];
    snprintf(field, sizeof(field), "AssetArray[%u].File", selected);
    cstring_t file = sc2_catalog_query_field_value(&store->query, SC2_SOUND_CATALOG,
        sound_id, field, SC2_CATALOG_QUERY_ANY_PLAYER);
    file = sc2_cq_substitute_id(store, file, sound_id);
    if (!file || !*file) return "";
    if (strstr(file, "##Race##")) {
        static cstring_t const races[] = { "Terran", "Protoss", "Zerg" };
        for (size_t i = 0; i < SC2_ARRAY_LEN(races); i++)
            if (sc2_catalog_expand_model_path(file, sound_id, races[i], path, sizeof(path)) && sc2_file_exists(path)) return path;
        return "";
    }
    return sc2_catalog_expand_model_path(file, sound_id, NULL, path, sizeof(path)) ? path : "";
}

static uint32_t sc2_sound_u32le(uint8_t const *data) {
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}
static uint64_t sc2_sound_u64le(uint8_t const *data) {
    return (uint64_t)sc2_sound_u32le(data) | ((uint64_t)sc2_sound_u32le(data + 4) << 32);
}

static bool sc2_sound_wav_length(uint8_t const *data, uint32_t size, float *length) {
    if (!data || !length || size < 12 || memcmp(data, "RIFF", 4) || memcmp(data + 8, "WAVE", 4)) return false;
    uint32_t byte_rate = 0, offset = 12;
    uint64_t data_bytes = 0;
    while (offset <= size && size - offset >= 8) {
        uint8_t const *chunk = data + offset;
        uint32_t chunk_size = sc2_sound_u32le(chunk + 4);
        uint32_t payload = offset + 8;
        if (chunk_size > size - payload) return false;
        if (!memcmp(chunk, "fmt ", 4)) {
            if (chunk_size < 16) return false;
            byte_rate = sc2_sound_u32le(data + payload + 8);
        } else if (!memcmp(chunk, "data", 4)) {
            if (UINT64_MAX - data_bytes < chunk_size) return false;
            data_bytes += chunk_size;
        }
        uint64_t next = (uint64_t)payload + chunk_size + (chunk_size & 1u);
        if (next > size) return false;
        offset = (uint32_t)next;
    }
    if (!byte_rate || !data_bytes) return false;
    *length = (float)((double)data_bytes / (double)byte_rate);
    return isfinite(*length) && *length > 0.0f;
}

static bool sc2_sound_ogg_length(uint8_t const *data, uint32_t size, float *length) {
    if (!data || !length || size < 27) return false;
    uint32_t rate = 0;
    uint64_t granule = 0;
    for (uint32_t i = 0; i + 16 <= size; i++)
        if (data[i] == 1 && !memcmp(data + i + 1, "vorbis", 6)) {
            rate = sc2_sound_u32le(data + i + 12);
            break;
        }
    for (uint32_t i = size - 14;; i--) {
        if (!memcmp(data + i, "OggS", 4)) { granule = sc2_sound_u64le(data + i + 6); break; }
        if (!i) break;
    }
    if (!rate || !granule || granule == UINT64_MAX) return false;
    *length = (float)((double)granule / (double)rate);
    return isfinite(*length) && *length > 0.0f;
}

/* WAV byte-rate/data chunks and the Ogg Vorbis final PCM granule provide exact durations. */
float SC2_MapSoundLength(cstring_t sound_id, int asset) {
    cstring_t path = SC2_MapResolveSound(sound_id, asset);
    uint8_t *data;
    uint32_t size = 0;
    float length = 0.0f;
    if (!path || !*path) return 0.0f;
    data = sc2_read_file(path, &size);
    if (!data) { fprintf(stderr, "SC2 sound: missing asset '%s' for '%s'[%d]\n", path, sound_id, asset); return 0.0f; }
    bool valid = size >= 4 && !memcmp(data, "RIFF", 4)
        ? sc2_sound_wav_length(data, size, &length)
        : sc2_sound_ogg_length(data, size, &length);
    sc2_free_file(data);
    if (!valid) { fprintf(stderr, "SC2 sound: invalid WAV/OGG timing '%s' for '%s'[%d]\n", path, sound_id, asset); return 0.0f; }
    return length;
}

static bool sc2_mapinfo_fourcc(sc2MapInfo_t const *mapInfo) {
    return mapInfo &&
        (mapInfo->fourcc == MAKEFOURCC('I','p','a','M') ||
         mapInfo->fourcc == MAKEFOURCC('M','a','p','I'));
}

static cstring_t sc2_object_type_name(sc2ObjectType_t type) {
    switch (type) {
        case SC2_OBJECT_UNIT: return "unit";
        case SC2_OBJECT_DOODAD: return "doodad";
        case SC2_OBJECT_POINT: return "point";
        case SC2_OBJECT_CAMERA: return "camera";
    }
    return "unknown";
}

static void sc2_dump_cell_flags(FILE *out, sc2MapCellFlags_t const *layer) {
    uint32_t counts[4] = { 0 };

    if (!out || !layer) return;
    FOR_LOOP(i, layer->width * layer->height) {
        if (layer->data[i] < SC2_ARRAY_LEN(counts))
            counts[layer->data[i]]++;
    }
    fprintf(out,
            "t3CellFlags: version=%u size=%ux%u counts[00]=%u counts[01]=%u counts[02]=%u counts[03]=%u\n",
            (unsigned)layer->version,
            (unsigned)layer->width,
            (unsigned)layer->height,
            (unsigned)counts[0],
            (unsigned)counts[1],
            (unsigned)counts[2],
            (unsigned)counts[3]);
}

static void sc2_dump_height_map(FILE *out, sc2MapHeightMap_t const *layer) {
    float min_height = 0.0f;
    float max_height = 0.0f;
    bool have_height = false;

    if (!out || !layer) return;
    FOR_LOOP(y, layer->height) {
        FOR_LOOP(x, layer->width) {
            float height = sc2_map_height_at_grid(&sc2_map, x, y);

            if (!have_height || height < min_height) min_height = height;
            if (!have_height || height > max_height) max_height = height;
            have_height = true;
        }
    }
    fprintf(out,
            "t3HeightMap: version=%u size=%ux%u min=%.3f max=%.3f\n",
            (unsigned)layer->version,
            (unsigned)layer->width,
            (unsigned)layer->height,
            min_height,
            max_height);
}

void SC2_MapDump(FILE *out, cstring_t filename) {
    uint32_t object_counts[4] = { 0 };

    if (!out) out = stdout;
    FOR_LOOP(i, sc2_map.num_objects) {
        if ((uint32_t)sc2_map.objects[i].type < SC2_ARRAY_LEN(object_counts))
            object_counts[sc2_map.objects[i].type]++;
    }
    fprintf(out, "sc2map: file=%s\n", filename && *filename ? filename : "(current)");
    fprintf(out,
            "MapInfo: version=%u size=%ux%u name=\"%s\"\n",
            (unsigned)sc2_map.MapInfo.version,
            (unsigned)sc2_map.MapInfo.width,
            (unsigned)sc2_map.MapInfo.height,
            sc2_map.map_name);
    if (sc2_map.t3CellFlags)
        sc2_dump_cell_flags(out, sc2_map.t3CellFlags);
    if (sc2_map.t3HeightMap)
        sc2_dump_height_map(out, sc2_map.t3HeightMap);
    if (sc2_map.t3SyncHeightMap) {
        fprintf(out,
                "t3SyncHeightMap: version=%u size=%ux%u\n",
                (unsigned)sc2_map.t3SyncHeightMap->version,
                (unsigned)sc2_map.t3SyncHeightMap->width,
                (unsigned)sc2_map.t3SyncHeightMap->height);
    }
    if (sc2_map.t3SyncCliffLevel) {
        fprintf(out,
                "t3SyncCliffLevel: version=%u size=%ux%u\n",
                (unsigned)sc2_map.t3SyncCliffLevel->version,
                (unsigned)sc2_map.t3SyncCliffLevel->width,
                (unsigned)sc2_map.t3SyncCliffLevel->height);
    }
    if (sc2_map.t3TextureMasks) {
        fprintf(out,
                "t3TextureMasks: version=%u size=%ux%u bytes=%u\n",
                (unsigned)sc2_map.t3TextureMasks->version,
                (unsigned)sc2_map.t3TextureMasks->width,
                (unsigned)sc2_map.t3TextureMasks->height,
                (unsigned)sc2_map.t3TextureMasksSize);
    }
    fprintf(out,
            "Objects: units=%u doodads=%u points=%u cameras=%u total=%u\n",
            (unsigned)object_counts[SC2_OBJECT_UNIT],
            (unsigned)object_counts[SC2_OBJECT_DOODAD],
            (unsigned)object_counts[SC2_OBJECT_POINT],
            (unsigned)object_counts[SC2_OBJECT_CAMERA],
            (unsigned)sc2_map.num_objects);
    fprintf(out,
            "Catalog: units=%u actors=%u models=%u footprints=%u unresolvedModels=%u\n",
            (unsigned)sc2_map.catalog.units,
            (unsigned)sc2_map.catalog.actors,
            (unsigned)sc2_map.catalog.models,
            (unsigned)sc2_map.catalog.footprints,
            (unsigned)sc2_map.catalog.unresolved_models);
    FOR_LOOP(i, sc2_map.num_objects) {
        sc2MapObject_t const *object = &sc2_map.objects[i];

        fprintf(out,
                "Object[%u]: type=%s id=%u name=%s model=%s footprint=%s size=%.3fx%.3f fpRadius=%.3f mover=%s unitFlags=0x%08x pos=%.3f,%.3f,%.3f radius=%.3f\n",
                (unsigned)i,
                sc2_object_type_name(object->type),
                (unsigned)object->id,
                object->name,
                object->model,
                object->footprint,
                object->footprint_width,
                object->footprint_height,
                object->footprint_radius,
                object->mover,
                (unsigned)object->unit_flags,
                object->position.x,
                object->position.y,
                object->position.z,
                object->radius);
    }
}

static uint8_t *sc2_read_binary_layer(sc2MapSource_t *source,
                                    cstring_t filename,
                                    uint32_t min_size,
                                    uint32_t expected_fourcc,
                                    uint32_t *out_size) {
    uint32_t size = 0;
    uint32_t fourcc = 0;
    uint8_t *data = sc2_source_read(source, filename, &size);
    uint8_t *copy;

    if (out_size) *out_size = 0;
    if (!data || size < min_size || size < sizeof(fourcc)) {
        sc2_free_file(data);
        return NULL;
    }
    memcpy(&fourcc, data, sizeof(fourcc));
    if (fourcc != expected_fourcc) {
        sc2_free_file(data);
        return NULL;
    }
    copy = sc2_alloc(size);
    if (!copy) {
        sc2_free_file(data);
        return NULL;
    }
    memcpy(copy, data, size);
    sc2_free_file(data);
    if (out_size) *out_size = size;
    return copy;
}

static bool sc2_binary_layer_payload_valid(uint32_t size,
                                           uint32_t header_size,
                                           uint32_t width,
                                           uint32_t height,
                                           uint32_t sample_size) {
    size_t count;
    size_t payload_size;
    size_t total_size;

    if (!width || !height || !sample_size)
        return false;
    if ((size_t)width > (size_t)-1 / (size_t)height)
        return false;
    count = (size_t)width * (size_t)height;
    if (count > ((size_t)-1 - (size_t)header_size) / (size_t)sample_size)
        return false;
    payload_size = count * (size_t)sample_size;
    total_size = (size_t)header_size + payload_size;
    return (size_t)size >= total_size;
}

static void sc2_parse_height_map(sc2MapSource_t *source) {
    uint32_t size = 0;

    sc2_map.t3HeightMap = (sc2MapHeightMap_t *)sc2_read_binary_layer(source,
                                                                     "t3HeightMap",
                                                                     sizeof(sc2MapHeightMap_t),
                                                                     MAKEFOURCC('H','M','A','P'),
                                                                     &size);
    if (sc2_map.t3HeightMap &&
        !sc2_binary_layer_payload_valid(size,
                                        sizeof(sc2MapHeightMap_t),
                                        sc2_map.t3HeightMap->width,
                                        sc2_map.t3HeightMap->height,
                                        sizeof(sc2MapHeightSample_t))) {
        SAFE_DELETE(sc2_map.t3HeightMap, sc2_free);
    }
}

static void sc2_parse_sync_height_map(sc2MapSource_t *source) {
    uint32_t size = 0;

    sc2_map.t3SyncHeightMap = (sc2MapSyncHeightMap_t *)sc2_read_binary_layer(source,
                                                                             "t3SyncHeightMap",
                                                                             sizeof(sc2MapSyncHeightMap_t),
                                                                             MAKEFOURCC('S','M','A','P'),
                                                                             &size);
    if (sc2_map.t3SyncHeightMap &&
        !sc2_binary_layer_payload_valid(size,
                                        sizeof(sc2MapSyncHeightMap_t),
                                        sc2_map.t3SyncHeightMap->width,
                                        sc2_map.t3SyncHeightMap->height,
                                        sizeof(sc2MapSyncHeightSample_t))) {
        SAFE_DELETE(sc2_map.t3SyncHeightMap, sc2_free);
    }
}

static void sc2_parse_cell_flags(sc2MapSource_t *source) {
    uint32_t size = 0;

    sc2_map.t3CellFlags = (sc2MapCellFlags_t *)sc2_read_binary_layer(source,
                                                                     "t3CellFlags",
                                                                     sizeof(sc2MapCellFlags_t),
                                                                     MAKEFOURCC('L','F','C','T'),
                                                                     &size);
    if (sc2_map.t3CellFlags &&
        !sc2_binary_layer_payload_valid(size,
                                        sizeof(sc2MapCellFlags_t),
                                        sc2_map.t3CellFlags->width,
                                        sc2_map.t3CellFlags->height,
                                        sizeof(uint8_t))) {
        SAFE_DELETE(sc2_map.t3CellFlags, sc2_free);
    }
}

static void sc2_parse_sync_cliff_level(sc2MapSource_t *source) {
    uint32_t size = 0;

    sc2_map.t3SyncCliffLevel = (sc2MapSyncCliffLevel_t *)sc2_read_binary_layer(source,
                                                                               "t3SyncCliffLevel",
                                                                               sizeof(sc2MapSyncCliffLevel_t),
                                                                               MAKEFOURCC('C','L','I','F'),
                                                                               &size);
    if (sc2_map.t3SyncCliffLevel &&
        !sc2_binary_layer_payload_valid(size,
                                        sizeof(sc2MapSyncCliffLevel_t),
                                        sc2_map.t3SyncCliffLevel->width,
                                        sc2_map.t3SyncCliffLevel->height,
                                        sizeof(uint16_t))) {
        SAFE_DELETE(sc2_map.t3SyncCliffLevel, sc2_free);
    }
}

static void sc2_parse_texture_masks(sc2MapSource_t *source) {
    sc2_map.t3TextureMasks = (sc2MapTextureMasks_t *)sc2_read_binary_layer(source,
                                                                           "t3TextureMasks",
                                                                           sizeof(sc2MapTextureMasks_t),
                                                                           MAKEFOURCC('M','A','S','K'),
                                                                           &sc2_map.t3TextureMasksSize);
    if (sc2_map.t3TextureMasks &&
        !sc2_binary_layer_payload_valid(sc2_map.t3TextureMasksSize,
                                        sizeof(sc2MapTextureMasks_t),
                                        sc2_map.t3TextureMasks->width,
                                        sc2_map.t3TextureMasks->height,
                                        sizeof(uint8_t))) {
        SAFE_DELETE(sc2_map.t3TextureMasks, sc2_free);
        sc2_map.t3TextureMasksSize = 0;
    }
}

static bool sc2_hard_tile_layout(uint8_t const *data, uint32_t size, uint32_t *count) {
    size_t offset = SC2_HARD_TILE_HEADER_SIZE;
    uint32_t blocks, total = 0;

    if (!data || size < SC2_HARD_TILE_HEADER_SIZE) return false;
    memcpy(&blocks, data + 24, sizeof(blocks));
    FOR_LOOP(i, blocks) {
        uint32_t num;
        size_t bytes;

        if (offset + sizeof(num) > size) return false;
        memcpy(&num, data + offset, sizeof(num)); offset += sizeof(num);
        if (num > SC2_MAX_HARD_TILES - total) return false;
        bytes = (size_t)num * SC2_HARD_TILE_RECORD_SIZE;
        if (bytes > size - offset || SC2_HARD_TILE_NAME_PREFIX + SC2_HARD_TILE_NAME_SUFFIX > size - offset - bytes) return false;
        offset += bytes + SC2_HARD_TILE_NAME_PREFIX;
        while (offset < size && data[offset]) offset++;
        if (offset >= size || SC2_HARD_TILE_NAME_SUFFIX >= size - offset) return false;
        total += num; offset += 1 + SC2_HARD_TILE_NAME_SUFFIX;
    }
    if (offset != size) return false;
    *count = total;
    return true;
}

/* HRDT stores each block's tile ID after its placement records, requiring a validated two-pass decode. */
static void sc2_parse_hard_tiles(sc2MapSource_t *source) {
    uint32_t size = 0, count = 0, blocks;
    uint8_t *data = sc2_read_binary_layer(source, "t3HardTile", SC2_HARD_TILE_HEADER_SIZE,
                                        MAKEFOURCC('H','R','D','T'), &size);
    size_t offset = SC2_HARD_TILE_HEADER_SIZE;

    if (!data) { fprintf(stderr, "SC2 road parse: t3HardTile absent\n"); return; }
    fprintf(stderr, "SC2 road parse: HRDT bytes=%u\n", (unsigned)size);
    if (!sc2_hard_tile_layout(data, size, &count)) {
        fprintf(stderr, "SC2 hard tile: invalid HRDT layout (%u bytes)\n", (unsigned)size);
        sc2_free(data); return;
    }
    memcpy(&blocks, data + 24, sizeof(blocks));
    fprintf(stderr, "SC2 road parse: layout valid blocks=%u placements=%u\n", (unsigned)blocks, (unsigned)count);
    if (!count) { sc2_free(data); return; }
    sc2_map.hard_tiles = sc2_alloc((long)(count * sizeof(*sc2_map.hard_tiles)));
    if (!sc2_map.hard_tiles) {
        fprintf(stderr, "SC2 road parse: allocation failed for %u placements\n", (unsigned)count);
        sc2_free(data); return;
    }
    memset(sc2_map.hard_tiles, 0, count * sizeof(*sc2_map.hard_tiles));
    FOR_LOOP(block, blocks) {
        uint32_t num, first = ARRAY_COUNT(sc2_map.hard_tiles);
        uint8_t const *records, *name, *name_end;

        memcpy(&num, data + offset, sizeof(num)); offset += sizeof(num); records = data + offset;
        name = records + (size_t)num * SC2_HARD_TILE_RECORD_SIZE + SC2_HARD_TILE_NAME_PREFIX;
        for (name_end = name; *name_end; name_end++);
        fprintf(stderr, "SC2 road parse block[%u]: CTile='%.*s' placements=%u first=%u record_offset=%u\n",
            (unsigned)block, (int)(name_end - name), (char const *)name, (unsigned)num,
            (unsigned)first, (unsigned)(records - data));
        FOR_LOOP(i, num) {
            sc2MapHardTile_t *tile = &sc2_map.hard_tiles[first + i];
            uint8_t const *record = records + (size_t)i * SC2_HARD_TILE_RECORD_SIZE;
            uint32_t len = (uint32_t)(name_end - name);

            memcpy(tile->tile, name, MIN(len, sizeof(tile->tile) - 1));
            memcpy(&tile->position, record, sizeof(tile->position));
            memcpy(&tile->normal, record + 12, sizeof(tile->normal));
            memcpy(&tile->start, record + 24, sizeof(tile->start));
            memcpy(&tile->end, record + 36, sizeof(tile->end));
            memcpy(&tile->scale, record + 48, sizeof(tile->scale));
            memcpy(&tile->flags, record + 56, sizeof(tile->flags));
        }
        ARRAY_COUNT(sc2_map.hard_tiles) += num;
        offset = (size_t)(name_end - data) + 1 + SC2_HARD_TILE_NAME_SUFFIX;
    }
    fprintf(stderr, "SC2 road parse: decoded=%u final_offset=%u/%u\n",
            (unsigned)ARRAY_COUNT(sc2_map.hard_tiles), (unsigned)offset, (unsigned)size);
    sc2_free(data);
}

void SC2_MapSetHost(sc2MapHost_t const *host) {
    memset(&sc2_host, 0, sizeof(sc2_host));
    if (host) sc2_host = *host;
}

bool SC2_MapLoad(cstring_t mapFilename) {
    sc2MapSource_t source;
    sc2_map_clear();
    if (!sc2_select_catalog_profile()) return false;
    sc2_map.cell_size = SC2_CELL_SIZE;
    if (!sc2_source_open(&source, mapFilename)) {
        return false;
    }
    sc2_parse_mapinfo(&source);
    sc2_parse_terrain(&source);
    sc2_parse_terrain_data_catalogs();
    sc2_parse_terrain_data(&source);
    sc2_parse_light_data_catalogs();
    sc2_parse_light_data(&source);
    sc2_parse_height_map(&source);
    /* t3SyncHeightMap is not visible terrain height; merging it creates cliff spikes. */
    sc2_parse_sync_height_map(&source);
    sc2_parse_cell_flags(&source);
    sc2_parse_sync_cliff_level(&source);
    sc2_parse_texture_masks(&source);
    sc2_parse_hard_tiles(&source);
    sc2_parse_objects(&source);
    sc2_parse_regions(&source);
    sc2_resolve_catalogs(&source);
    if (sc2_persistent_catalog && mapFilename) snprintf(sc2_persistent_catalog->catalog_query_map_path,sizeof(sc2_persistent_catalog->catalog_query_map_path),"%s",mapFilename);
    sc2_resolve_resource_behavior_types();
    sc2_source_close(&source);
    sc2_map.origin.x = 0.0f;
    sc2_map.origin.y = 0.0f;
    fprintf(stderr, "SC2_MapLoad: %s %ux%u objects=%u hardTiles=%u\n",
            sc2_map.map_name, (unsigned)sc2_map_width(), (unsigned)sc2_map_height(),
            (unsigned)sc2_map.num_objects, (unsigned)ARRAY_COUNT(sc2_map.hard_tiles));
    return true;
}

void SC2_MapShutdown(void) {
    sc2_map_clear();
}

sc2Map_t *SC2_MapCurrent(void) {
    return &sc2_map;
}
sc2MapRegion_t const *SC2_MapRegionById(uint32_t id) {
    FOR_LOOP(i, sc2_map.num_regions) if (sc2_map.regions[i].id == id) return &sc2_map.regions[i];
    return NULL;
}
sc2MapRegion_t const *SC2_MapRegionByName(cstring_t name) {
    if(!name)return NULL; FOR_LOOP(i,sc2_map.num_regions) if(!strcasecmp(sc2_map.regions[i].name,name)) return &sc2_map.regions[i]; return NULL;
}
sc2MapObject_t const *SC2_MapDoodadById(uint32_t id) {
    FOR_LOOP(i, sc2_map.num_objects) if (sc2_map.objects[i].type == SC2_OBJECT_DOODAD && sc2_map.objects[i].id == id) return &sc2_map.objects[i];
    return NULL;
}

float SC2_MapHeightAtPoint(float x, float y) {
    return sc2_map_height_at_point(&sc2_map, x, y);
}

float SC2_MapAirHeightAtPoint(float x, float y) {
    return sc2_map_broad_height_at_point(&sc2_map, x, y);
}

bool SC2_MapCliffLevelAtPoint(float x,float y,int32_t *level) {
    if (level) *level=0;
    sc2MapSyncCliffLevel_t const *grid=sc2_map.t3SyncCliffLevel;
    if (!level || !grid || !grid->width || !grid->height || !isfinite(x) || !isfinite(y) ||
        !isfinite(sc2_map.cell_size) || sc2_map.cell_size<=0) return false;
    float gx=(x-sc2_map.origin.x)/sc2_map.cell_size;
    float gy=(y-sc2_map.origin.y)/sc2_map.cell_size;
    if (gx<0 || gy<0 || gx>(float)(grid->width-1) || gy>(float)(grid->height-1)) return false;
    uint32_t ix=(uint32_t)lroundf(gx),iy=(uint32_t)lroundf(gy);
    if (ix>=grid->width || iy>=grid->height) return false;
    uint16_t encoded=grid->data[ix+iy*grid->width];
    *level=(int32_t)(encoded>=64 ? encoded>>6 : encoded);
    return true;
}

box2_t SC2_MapBounds(void) {
    return (box2_t){
        .min = sc2_map.origin,
        .max = {
            sc2_map.origin.x + sc2_map_width() * sc2_map.cell_size,
            sc2_map.origin.y + sc2_map_height() * sc2_map.cell_size,
        },
    };
}

vec2_t SC2_MapNormalizedPosition(float x, float y) {
    box2_t bounds = SC2_MapBounds();
    return (vec2_t){
        (x - bounds.min.x) / MAX(1.0f, bounds.max.x - bounds.min.x),
        (y - bounds.min.y) / MAX(1.0f, bounds.max.y - bounds.min.y),
    };
}

vec2_t SC2_MapDenormalizedPosition(float x, float y) {
    box2_t bounds = SC2_MapBounds();
    return (vec2_t){
        bounds.min.x + x * (bounds.max.x - bounds.min.x),
        bounds.min.y + y * (bounds.max.y - bounds.min.y),
    };
}

uint32_t SC2_MapObjectClassId(sc2MapObject_t const *object) {
    return object && object->name[0] ? sc2_hash32(object->name) : 0;
}

bool SC2_MapDefaultCamera(sc2MapCamera_t *camera) {
    sc2MapCamera_t value = { 0 };

    if (!camera) {
        return false;
    }
    if (sc2_map.MapInfo.width && sc2_map.MapInfo.height) {
        value.target = (vec3_t){
            sc2_map.origin.x + (float)sc2_map.MapInfo.width * sc2_map.cell_size * 0.5f,
            sc2_map.origin.y + (float)sc2_map.MapInfo.height * sc2_map.cell_size * 0.5f,
            0.0f,
        };
    }
    value.distance = 34.07f;
    value.pitch = 56.0f;
    value.yaw = 179.9584f;
    value.fov = 27.7998f;
    value.znear = 0.0998f;
    value.zfar = 400.0f;

    {
        sc2MapObject_t const *chosen = NULL;
        FOR_LOOP(i, sc2_map.num_objects) {
            sc2MapObject_t const *object = &sc2_map.objects[i];
            if (object->type != SC2_OBJECT_CAMERA) continue;
            /* TRaynor01's first camera is a close cinematic (pitch 8.6, dist 4.95). Use StartGame*. */
            if (strncasecmp(object->name, "StartGame", 9)) continue;
            chosen = object;
            break;
        }
        if (chosen) {
            if (chosen->camera.target.x != 0.0f || chosen->camera.target.y != 0.0f || chosen->camera.target.z != 0.0f)
                value.target = chosen->camera.target;
            if (chosen->camera.distance > 0.0f) value.distance = chosen->camera.distance;
            if (chosen->camera.pitch != 0.0f) value.pitch = chosen->camera.pitch;
            if (chosen->camera.yaw != 0.0f) value.yaw = chosen->camera.yaw;
            if (chosen->camera.fov > 0.0f) value.fov = chosen->camera.fov;
            if (chosen->camera.znear > 0.0f) value.znear = chosen->camera.znear;
            if (chosen->camera.zfar > 0.0f) value.zfar = chosen->camera.zfar;
            if (chosen->camera.height_offset != 0.0f) value.height_offset = chosen->camera.height_offset;
        }
    }

    *camera = value;
    return true;
}

/* Galaxy state IDs are catalog group and index joined by '|', not guessed localization paths. */
static int sc2_conversation_index_compare(void const *left, void const *right) {
    sc2Conversation_t const *a = *(sc2Conversation_t * const *)left;
    sc2Conversation_t const *b = *(sc2Conversation_t * const *)right;
    if (a->catalog_index != b->catalog_index) return a->catalog_index < b->catalog_index ? -1 : 1;
    return strcmp(a->id, b->id);
}

static bool sc2_conversation_group_build(sc2Catalog_t *catalog, sc2ConversationGroup_t *group, uint32_t depth) {
    sc2ConversationGroup_t *parent;
    sc2Conversation_t **own = NULL;
    uint32_t own_count = 0;
    if (group->ordered_ready) return true;
    if (depth > 32) return false;
    parent = group->parent[0] ? sc2_catalog_conversation_group(catalog, group->parent, false) : NULL;
    if (parent) {
        if (!sc2_conversation_group_build(catalog, parent, depth + 1)) return false;
        if (parent->ordered_count) {
            group->ordered = malloc((size_t)parent->ordered_count * sizeof(*group->ordered));
            if (!group->ordered) return false;
            memcpy(group->ordered, parent->ordered, (size_t)parent->ordered_count * sizeof(*group->ordered));
            group->ordered_count = parent->ordered_count;
        }
    }
    for (sc2Conversation_t *row = catalog->conv; row; row = row->next)
        if (!strcmp(row->group, group->id)) own_count++;
    if (own_count) {
        own = malloc((size_t)own_count * sizeof(*own));
        if (!own) { free(group->ordered); group->ordered = NULL; group->ordered_count = 0; return false; }
        uint32_t at = 0;
        for (sc2Conversation_t *row = catalog->conv; row; row = row->next)
            if (!strcmp(row->group, group->id)) own[at++] = row;
        qsort(own, own_count, sizeof(*own), sc2_conversation_index_compare);
        for (uint32_t i = 0; i < own_count; i++) {
            cstring_t own_id = strchr(own[i]->id, '|');
            cstring_t own_suffix = own_id ? own_id + 1 : own[i]->id;
            uint32_t replace = group->ordered_count;
            for (uint32_t j = 0; j < group->ordered_count; j++) {
                cstring_t old_id = strchr(group->ordered[j]->id, '|');
                if (!strcmp(old_id ? old_id + 1 : group->ordered[j]->id, own_suffix)) { replace = j; break; }
            }
            if (replace < group->ordered_count) group->ordered[replace] = own[i];
            else {
                sc2Conversation_t **grown = realloc(group->ordered,
                    (size_t)(group->ordered_count + 1) * sizeof(*grown));
                if (!grown) { free(own); free(group->ordered); group->ordered = NULL; group->ordered_count = 0; return false; }
                group->ordered = grown;
                group->ordered[group->ordered_count++] = own[i];
            }
        }
        free(own);
    }
    group->ordered_ready = true;
    return true;
}

static sc2ConversationGroup_t *sc2_conversation_group(cstring_t id) {
    sc2ConversationGroup_t *group = sc2_persistent_catalog && id
        ? sc2_catalog_conversation_group(sc2_persistent_catalog, id, false) : NULL;
    if (group && !sc2_conversation_group_build(sc2_persistent_catalog, group, 0)) return NULL;
    return group;
}

uint32_t SC2_MapConversationStateIndexCount(cstring_t state_id) {
    sc2ConversationGroup_t *group = sc2_conversation_group(state_id);
    return group ? group->ordered_count : 0;
}

cstring_t SC2_MapConversationStateIndex(cstring_t state_id, uint32_t index) {
    static char result[128];
    sc2ConversationGroup_t *group = sc2_conversation_group(state_id);
    if (!group || !index || index > group->ordered_count) return NULL;
    cstring_t entry = group->ordered[index - 1]->id;
    cstring_t separator = strchr(entry, '|');
    if (!separator || snprintf(result, sizeof(result), "%s%s", state_id, separator) >= (int)sizeof(result)) return NULL;
    return result;
}

cstring_t SC2_MapConversationField(cstring_t key, cstring_t field) {
    if (!key || !field) return NULL;
    sc2Conversation_t *row = sc2_persistent_catalog ? sc2_persistent_catalog->conv : NULL;
    while (row && strcmp(row->id, key)) row = row->next;
    if (!row && key) {
        char group[64], index_id[64];
        cstring_t separator = strchr(key, '|');
        if (separator && (size_t)(separator - key) < sizeof(group) && strlen(separator + 1) < sizeof(index_id)) {
            memcpy(group, key, (size_t)(separator - key));
            group[separator - key] = '\0';
            strlcpy(index_id, separator + 1, sizeof(index_id));
            sc2ConversationGroup_t *group_data = sc2_catalog_conversation_group(sc2_persistent_catalog, group, false);
            char alias[128];
            if (group_data && group_data->parent[0] && snprintf(alias, sizeof(alias), "%s|%s", group_data->parent, index_id) < (int)sizeof(alias)) {
                row = sc2_persistent_catalog->conv;
                while (row && strcmp(row->id, alias)) row = row->next;
            }
        }
    }
    if (row && !strncmp(field, "Text:", 5)) {
        for (sc2Convtext_t *text = row->text; text; text = text->next)
            if (!strcmp(text->id, field + 5)) return text->text;
    }
    if (row && !strncmp(field, "Value:", 6)) {
        for (sc2Convvalue_t *value = row->values; value; value = value->next)
            if (!strcmp(value->id, field + 6)) return value->value;
    }
    if (row && (!strncmp(field, "Upgrade:", 8) || !strncmp(field, "Model:", 6) || !strncmp(field, "AbilCmd:", 8))) {
        cstring_t split = strchr(field, ':');
        char kind = !strncmp(field, "Upgrade:", 8) ? 'U' : !strncmp(field, "Model:", 6) ? 'M' : 'A';
        cstring_t id = split ? split + 1 : "";
        cstring_t sub = strchr(id, ':');
        size_t id_len = sub ? (size_t)(sub - id) : strlen(id);
        for (sc2Convitem_t *item = row->items; item; item = item->next)
            if (item->kind == kind && strlen(item->id) == id_len && !strncmp(item->id, id, id_len)) {
                if (!sub) return kind == 'A' ? item->ability : item->value;
                return !strcmp(sub + 1, "Cmd") ? item->command : item->ability;
            }
    }
    if (row) for (uint32_t i = 1; i < SC2_ARRAY_LEN(sc2_conv_fields); i++)
        if (!strcmp(field, sc2_conv_fields[i].name)) {
            cstring_t value = (cstring_t)row + sc2_conv_fields[i].offset;
            if (*value) return value;
        }
    if (row && row->parent[0]) {
        char parent_key[128];
        cstring_t separator = strchr(row->id, '|');
        if (separator && snprintf(parent_key, sizeof(parent_key), "%s%s", row->parent, separator) < (int)sizeof(parent_key)) {
            sc2Conversation_t *parent = sc2_persistent_catalog->conv;
            while (parent && strcmp(parent->id, parent_key)) parent = parent->next;
            if (parent) {
                if (!strncmp(field, "Text:", 5)) {
                    for (sc2Convtext_t *text = parent->text; text; text = text->next)
                        if (!strcmp(text->id, field + 5)) return text->text;
                } else if (!strncmp(field, "Value:", 6)) {
                    for (sc2Convvalue_t *value = parent->values; value; value = value->next)
                        if (!strcmp(value->id, field + 6)) return value->value;
                } else if (!strncmp(field, "Upgrade:", 8) || !strncmp(field, "Model:", 6) || !strncmp(field, "AbilCmd:", 8)) {
                    cstring_t split = strchr(field, ':');
                    char kind = !strncmp(field, "Upgrade:", 8) ? 'U' : !strncmp(field, "Model:", 6) ? 'M' : 'A';
                    cstring_t id = split ? split + 1 : "";
                    cstring_t sub = strchr(id, ':');
                    size_t id_len = sub ? (size_t)(sub - id) : strlen(id);
                    for (sc2Convitem_t *item = parent->items; item; item = item->next)
                        if (item->kind == kind && strlen(item->id) == id_len && !strncmp(item->id, id, id_len))
                            return !sub ? (kind == 'A' ? item->ability : item->value)
                                : (!strcmp(sub + 1, "Cmd") ? item->command : item->ability);
                } else {
                    for (uint32_t i = 1; i < SC2_ARRAY_LEN(sc2_conv_fields); i++)
                        if (!strcmp(field, sc2_conv_fields[i].name)) return (cstring_t)parent + sc2_conv_fields[i].offset;
                }
            }
        }
    }
    if (strcmp(field, "MoviePath") && strcmp(field, "ImageEdge") && strcmp(field, "ImageAttach") &&
        strncmp(field, "Model:", 6) && strncmp(field, "Upgrade:", 8) && strncmp(field, "AbilCmd:", 8))
        fprintf(stderr, "SC2 conversation: unresolved %s field %s\n", key, field);
    return NULL;
}
