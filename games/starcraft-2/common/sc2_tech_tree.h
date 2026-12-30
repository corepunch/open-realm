#ifndef SC2_TECH_TREE_H
#define SC2_TECH_TREE_H

#include "common/common.h"

#define SC2_TECH_ID_LEN 64
#define SC2_TECH_SLOT_LEN 64
#define SC2_TECH_SOURCE_LEN 128
#define SC2_TECH_BUILT_ON_MAX 8

typedef enum {
    SC2_TECH_ACTION_BUILD = 0,
    SC2_TECH_ACTION_TRAIN,
    SC2_TECH_ACTION_RESEARCH,
    SC2_TECH_ACTION_MORPH,
    SC2_TECH_ACTION_HARVEST,
    SC2_TECH_ACTION_UNKNOWN,
} sc2TechActionKind_t;

typedef enum {
    SC2_TECH_BUTTON_DEFAULT = 0,
    SC2_TECH_BUTTON_RESTRICTED,
    SC2_TECH_BUTTON_SUPPRESSED,
    SC2_TECH_BUTTON_UNKNOWN,
} sc2TechButtonState_t;

typedef enum {
    SC2_TECH_LOOKUP_FOUND = 0,
    SC2_TECH_LOOKUP_MISSING,
    SC2_TECH_LOOKUP_UNRESOLVED,
    SC2_TECH_LOOKUP_AMBIGUOUS,
} sc2TechLookupStatus_t;

typedef enum {
    SC2_TECH_REQ_USE = 0,
    SC2_TECH_REQ_SHOW,
} sc2TechRequirementKind_t;

typedef enum {
    SC2_TECH_NODE_UNINTERPRETED = 0,
    SC2_TECH_NODE_AND,
    SC2_TECH_NODE_OR,
    SC2_TECH_NODE_NOT,
    SC2_TECH_NODE_LITERAL,
    SC2_TECH_NODE_COUNT_UNIT,
    SC2_TECH_NODE_COUNT_UPGRADE,
    SC2_TECH_NODE_ALLOW_UNIT,
    SC2_TECH_NODE_COMPARE,
    SC2_TECH_NODE_UNRESOLVED,
} sc2TechRequirementNodeKind_t;

typedef enum {
    SC2_TECH_COMPARE_NONE = 0,
    SC2_TECH_COMPARE_EQ,
    SC2_TECH_COMPARE_NE,
    SC2_TECH_COMPARE_LT,
    SC2_TECH_COMPARE_LE,
    SC2_TECH_COMPARE_GT,
    SC2_TECH_COMPARE_GE,
} sc2TechCompare_t;

typedef enum {
    SC2_TECH_COUNT_QUEUED_ONLY = 0,
    SC2_TECH_COUNT_QUEUED_OR_BETTER = 1,
    SC2_TECH_COUNT_IN_PROGRESS_ONLY = 2,
    SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER = 3,
    SC2_TECH_COUNT_COMPLETE_ONLY = 4,
    SC2_TECH_COUNT_INCOMPLETE_ONLY = 5,
    SC2_TECH_COUNT_REVIVABLE_ONLY = 6,
} sc2TechCountMode_t;

enum {
    SC2_TECH_VALUE_MINERALS = 1u << 0,
    SC2_TECH_VALUE_VESPENE = 1u << 1,
    SC2_TECH_VALUE_SUPPLY_REQUIRED = 1u << 2,
    SC2_TECH_VALUE_SUPPLY_PROVIDED = 1u << 3,
    SC2_TECH_VALUE_DURATION = 1u << 4,
    SC2_TECH_VALUE_QUANTITY = 1u << 5,
    /* Present only when a producer links an authored CAbilQueue QueueSize. */
    SC2_TECH_VALUE_QUEUE_CAPACITY = 1u << 6,
    SC2_TECH_VALUE_REFUND_MINERALS = 1u << 7,
    SC2_TECH_VALUE_REFUND_VESPENE = 1u << 8,
    SC2_TECH_VALUE_COMMAND_INDEX = 1u << 9,
    SC2_TECH_VALUE_BUTTON = 1u << 10,
    SC2_TECH_VALUE_BUTTON_STATE = 1u << 11,
    SC2_TECH_VALUE_USE_REQUIREMENT = 1u << 12,
    SC2_TECH_VALUE_SHOW_REQUIREMENT = 1u << 13,
    SC2_TECH_VALUE_UNIT_COST_SOURCE = 1u << 14,
    SC2_TECH_VALUE_RESOURCE_TYPE = 1u << 15,
    SC2_TECH_VALUE_RESOURCE_STATE = 1u << 16,
    SC2_TECH_VALUE_BUILD_TIME = 1u << 17,
    SC2_TECH_VALUE_MORPH_UNIT = 1u << 18,
    SC2_TECH_VALUE_PEON_MAINTAINED = 1u << 19,
    SC2_TECH_VALUE_PEON_HIDE = 1u << 20,
    SC2_TECH_VALUE_PEON_KILL_FINISH = 1u << 21,
    SC2_TECH_VALUE_KILL_ON_CANCEL = 1u << 22,
    SC2_TECH_VALUE_KILL_ON_FINISH = 1u << 23,
    SC2_TECH_VALUE_RESOURCE_DROPOFF = 1u << 24,
    SC2_TECH_VALUE_MAX_LEVEL = 1u << 25,
    SC2_TECH_VALUE_UPGRADE_ID = 1u << 26,
};

enum {
    SC2_TECH_RESOURCE_MINERALS = 0,
    SC2_TECH_RESOURCE_VESPENE = 1,
    SC2_TECH_RESOURCE_TERRAZINE = 2,
    SC2_TECH_RESOURCE_CUSTOM = 3,
    SC2_TECH_RESOURCE_COUNT = 4,
};

enum {
    SC2_TECH_RESOURCE_STATE_RAW = 1u << 0,
    SC2_TECH_RESOURCE_STATE_HARVESTABLE = 1u << 1,
};

enum {
    SC2_TECH_HARVEST_RANGE = 1u << 0,
    SC2_TECH_HARVEST_ACQUIRE_RADIUS = 1u << 1,
    SC2_TECH_HARVEST_ALLOWED = 1u << 2,
    SC2_TECH_HARVEST_ACQUIRE = 1u << 3,
    SC2_TECH_HARVEST_DESTROY = 1u << 4,
    SC2_TECH_HARVEST_AMOUNT_MULTIPLIER = 1u << 5,
    SC2_TECH_HARVEST_TIME_MULTIPLIER = 1u << 6,
    SC2_TECH_HARVEST_AMOUNT_REQUEST = 1u << 7,
    SC2_TECH_RESOURCE_CAPACITY = 1u << 8,
    SC2_TECH_RESOURCE_CONTENTS = 1u << 9,
    SC2_TECH_RESOURCE_HARVEST_TIME = 1u << 10,
    SC2_TECH_RESOURCE_HARVEST_AMOUNT = 1u << 11,
    SC2_TECH_RESOURCE_RETURN_DELAY = 1u << 12,
    SC2_TECH_RESOURCE_IDEAL_HARVESTERS = 1u << 13,
    SC2_TECH_RESOURCE_CARRY_BEHAVIOR = 1u << 14,
    SC2_TECH_RESOURCE_REQUIRED_ALLIANCE = 1u << 15,
    SC2_TECH_RESOURCE_REMOVE_WHEN_EMPTY = 1u << 16,
    SC2_TECH_RESOURCE_HIDE_HARVESTERS = 1u << 17,
    SC2_TECH_RESOURCE_ENABLED_SEARCH_RADIUS = 1u << 18,
    SC2_TECH_RESOURCE_ENABLED_SEARCH_FILTERS = 1u << 19,
};

typedef enum {
    SC2_TECH_COST_NONE = 0,
    SC2_TECH_COST_UNIT,
    SC2_TECH_COST_UPGRADE,
    SC2_TECH_COST_ABILITY,
} sc2TechCostSource_t;

typedef struct {
    uint32_t ordinal;
    char unit_id[SC2_TECH_ID_LEN];
    uint32_t quantity;
    uint32_t value_mask;
} sc2TechOutput_t;

typedef struct {
    uint32_t ordinal;
    char producer_id[SC2_TECH_ID_LEN];
    char ability_id[SC2_TECH_ID_LEN];
    char ability_class[SC2_TECH_SLOT_LEN];
    char command_slot[SC2_TECH_SLOT_LEN];
    char card_id[SC2_TECH_SLOT_LEN];
    char raw_abilcmd[SC2_TECH_SOURCE_LEN];
    char source_root[SC2_TECH_SOURCE_LEN];
    char button_id[SC2_TECH_ID_LEN];
    char button_state_name[SC2_TECH_SLOT_LEN];
    char morph_unit_id[SC2_TECH_ID_LEN];
    char upgrade_id[SC2_TECH_ID_LEN];
    char use_requirement_id[SC2_TECH_ID_LEN];
    char show_requirement_id[SC2_TECH_ID_LEN];
    sc2TechActionKind_t kind;
    sc2TechButtonState_t button_state;
    sc2TechCostSource_t cost_source;
    uint32_t first_output;
    uint32_t output_count;
    uint32_t first_requirement;
    uint32_t requirement_count;
    uint32_t value_mask;
    int32_t command_index;
    float mineral_cost;
    float vespene_cost;
    float supply_required;
    float supply_provided;
    float duration;
    float refund_minerals;
    float refund_vespene;
    uint32_t quantity;
    uint32_t queue_capacity;
    bool peon_maintained;
    bool peon_hide;
    bool peon_kill_finish;
    bool kill_on_cancel;
    bool kill_on_finish;
    bool requirements_unresolved;
    bool outputs_unresolved;
} sc2TechAction_t;

/* BuiltOn is an authored target list; absent is distinct from an empty authored list. */
typedef struct {
    char unit_id[SC2_TECH_ID_LEN];
    char source_root[SC2_TECH_SOURCE_LEN];
    char resource_type[SC2_TECH_SLOT_LEN];
    char resource_state[SC2_TECH_SLOT_LEN];
    uint32_t value_mask;
    uint32_t resource_dropoff_present_mask;
    uint32_t resource_dropoff_mask;
    bool built_on_present;
    uint32_t built_on_count;
    char built_on[SC2_TECH_BUILT_ON_MAX][SC2_TECH_ID_LEN];
    float mineral_cost;
    float vespene_cost;
    float supply_required;
    float supply_provided;
    float build_time;
} sc2TechUnitEconomy_t;

typedef struct {
    char id[SC2_TECH_ID_LEN];
    char source_root[SC2_TECH_SOURCE_LEN];
    uint32_t max_level;
    uint32_t value_mask;
    float mineral_cost;
    float vespene_cost;
    float duration;
} sc2UpgradeInfo_t;

typedef struct {
    char ability_id[SC2_TECH_ID_LEN];
    char source_root[SC2_TECH_SOURCE_LEN];
    uint32_t value_mask;
    uint32_t resource_allowed_mask;
    uint32_t resource_acquire_mask;
    uint32_t resource_destroy_mask;
    uint32_t resource_allowed_present_mask;
    uint32_t resource_acquire_present_mask;
    uint32_t resource_destroy_present_mask;
    uint32_t resource_amount_multiplier_present_mask;
    uint32_t resource_time_multiplier_present_mask;
    uint32_t resource_amount_request_present_mask;
    uint8_t resource_allowed[SC2_TECH_RESOURCE_COUNT];
    float range;
    float acquire_radius;
    float resource_amount_multiplier[SC2_TECH_RESOURCE_COUNT];
    float resource_time_multiplier[SC2_TECH_RESOURCE_COUNT];
    float resource_amount_request[SC2_TECH_RESOURCE_COUNT];
} sc2TechHarvestInfo_t;

typedef struct {
    char id[SC2_TECH_ID_LEN];
    char source_root[SC2_TECH_SOURCE_LEN];
    char carry_resource_behavior[SC2_TECH_ID_LEN];
    char required_alliance[SC2_TECH_SLOT_LEN];
    char enabled_search_filters[128];
    uint32_t value_mask;
    uint32_t resource_type_mask;
    uint32_t resource_state_mask;
    float capacity;
    float contents;
    float harvest_time;
    float harvest_amount;
    float return_delay;
    float ideal_harvester_count;
    float enabled_search_radius;
    bool remove_when_empty;
    bool hide_harvesters;
} sc2TechResourceBehavior_t;

typedef struct {
    uint32_t id;
    sc2TechRequirementNodeKind_t kind;
    sc2TechCompare_t compare;
    float value;
    char link[SC2_TECH_ID_LEN];
    char state[SC2_TECH_SLOT_LEN];
    char unlock[SC2_TECH_ID_LEN];
    uint32_t first_child;
    uint32_t child_count;
    uint32_t first_alias;
    uint32_t alias_count;
    bool has_value;
    bool unresolved;
} sc2TechReqNode_t;

typedef struct {
    char id[SC2_TECH_ID_LEN];
    sc2TechRequirementKind_t kind;
    uint32_t root_node;
    bool present;
    bool unresolved;
} sc2TechRequirement_t;

typedef struct {
    char source_id[SC2_TECH_ID_LEN];
    char unit_id[SC2_TECH_ID_LEN];
} sc2TechAlias_t;

uint32_t SC2_MapTechActionCount(cstring_t producer_id);
sc2TechAction_t const *SC2_MapTechAction(cstring_t producer_id, uint32_t ordinal);
sc2TechOutput_t const *SC2_MapTechActionOutput(sc2TechAction_t const *action, uint32_t ordinal);
sc2TechRequirement_t const *SC2_MapTechActionRequirement(sc2TechAction_t const *action, uint32_t ordinal);
/* Exact authored slot lookup; numeric native command indices are never inferred from slot names. */
sc2TechLookupStatus_t SC2_MapTechActionByAbilCmd(cstring_t producer_id, cstring_t ability_id,
                                                  cstring_t command_slot,
                                                  sc2TechAction_t const **action);
sc2TechLookupStatus_t SC2_MapTechActionByCommand(cstring_t ability_id, int32_t command_index,
                                                  sc2TechAction_t const **action);
bool SC2_MapUnitEconomy(cstring_t unit_id, sc2TechUnitEconomy_t *out);
bool SC2_MapUpgradeInfo(cstring_t upgrade_id, sc2UpgradeInfo_t *out);
uint32_t SC2_MapTechUnitProducerCount(cstring_t product_id);
sc2TechAction_t const *SC2_MapTechUnitProducerAt(cstring_t product_id,uint32_t ordinal);
uint32_t SC2_MapTechUpgradeProducerCount(cstring_t upgrade_id);
sc2TechAction_t const *SC2_MapTechUpgradeProducerAt(cstring_t upgrade_id,uint32_t ordinal);
bool SC2_MapHarvestInfo(cstring_t ability_id, sc2TechHarvestInfo_t *out);
bool SC2_MapResourceBehavior(cstring_t behavior_id, sc2TechResourceBehavior_t *out);
sc2TechRequirement_t const *SC2_MapTechRequirement(cstring_t requirement_id,
                                                   sc2TechRequirementKind_t kind);
uint32_t SC2_MapTechRequirementCount(cstring_t requirement_id, sc2TechRequirementKind_t kind);
sc2TechRequirement_t const *SC2_MapTechRequirementAt(cstring_t requirement_id,
                                                     sc2TechRequirementKind_t kind,
                                                     uint32_t ordinal);
/* Node IDs are one-based indices in the map-owned immutable requirement-node table. */
sc2TechReqNode_t const *SC2_MapTechRequirementNode(uint32_t node_id);
sc2TechReqNode_t const *SC2_MapTechRequirementChild(sc2TechReqNode_t const *node, uint32_t ordinal);
/* Enumerates all resolved CUnit TechAliasArray forms for a Count.Link Alias_* node. */
sc2TechAlias_t const *SC2_MapTechRequirementAlias(sc2TechReqNode_t const *node, uint32_t ordinal);

#endif
