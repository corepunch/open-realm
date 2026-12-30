#include "games/starcraft-2/game/g_sc2_local.h"

typedef enum { SC2_REQ_FALSE, SC2_REQ_TRUE, SC2_REQ_UNKNOWN } sc2RequirementResult_t;

static sc2TechCountMode_t sc2_tech_count_mode(cstring_t state) {
    static struct { cstring_t name; sc2TechCountMode_t mode; } const modes[]={
        {"QueuedOnly",SC2_TECH_COUNT_QUEUED_ONLY}, {"QueuedOrBetter",SC2_TECH_COUNT_QUEUED_OR_BETTER},
        {"InProgressOnly",SC2_TECH_COUNT_IN_PROGRESS_ONLY}, {"InProgressOrBetter",SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER},
        {"CompleteOnly",SC2_TECH_COUNT_COMPLETE_ONLY}, {"IncompleteOnly",SC2_TECH_COUNT_INCOMPLETE_ONLY},
        {"RevivableOnly",SC2_TECH_COUNT_REVIVABLE_ONLY}
    };
    if (!state || !*state) return SC2_TECH_COUNT_COMPLETE_ONLY;
    size_t length=strlen(state),suffix=strlen("AtUnit");
    bool at_unit=length>suffix && !strcmp(state+length-suffix,"AtUnit");
    size_t base_length=at_unit ? length-suffix : length;
    FOR_LOOP(i,(sizeof(modes)/sizeof(modes[0])))
        if (strlen(modes[i].name)==base_length && !strncmp(state,modes[i].name,base_length)) return modes[i].mode;
    return (sc2TechCountMode_t)-1;
}

static bool sc2_tech_state_at_unit(cstring_t state) {
    size_t length=state ? strlen(state) : 0,suffix=strlen("AtUnit");
    return length>suffix && !strcmp(state+length-suffix,"AtUnit");
}

static bool sc2_tech_compare(float left,sc2TechCompare_t op,float right) {
    switch (op) {
        case SC2_TECH_COMPARE_EQ: return left==right;
        case SC2_TECH_COMPARE_NE: return left!=right;
        case SC2_TECH_COMPARE_LT: return left<right;
        case SC2_TECH_COMPARE_LE: return left<=right;
        case SC2_TECH_COMPARE_GT: return left>right;
        case SC2_TECH_COMPARE_GE: return left>=right;
        default: return false;
    }
}

static sc2RequirementResult_t sc2_tech_eval_node(uint32_t player,uint32_t id,
                                                 edict_t const *producer,uint32_t *stack,uint32_t depth);

static bool sc2_tech_number(uint32_t player,uint32_t id,edict_t const *producer,
                            uint32_t *stack,uint32_t depth,float *value) {
    if (!id || depth>=64 || !value) return false;
    FOR_LOOP(i,depth) if (stack[i]==id) return false;
    sc2TechReqNode_t const *node=SC2_MapTechRequirementNode(id);
    if (!node || node->unresolved || node->kind==SC2_TECH_NODE_UNRESOLVED ||
        node->kind==SC2_TECH_NODE_UNINTERPRETED) return false;
    if (node->kind==SC2_TECH_NODE_LITERAL && node->has_value) {
        *value=node->value;
        return isfinite(*value);
    }
    stack[depth]=id;
    if (node->kind==SC2_TECH_NODE_COUNT_UNIT || node->kind==SC2_TECH_NODE_COUNT_UPGRADE) {
        if (!node->link[0]) return false;
        if (node->kind==SC2_TECH_NODE_COUNT_UNIT && sc2_tech_state_at_unit(node->state) && !producer) return false;
        sc2TechCountMode_t const mode=sc2_tech_count_mode(node->state);
        if ((int)mode<0) return false;
        uint32_t const count=node->kind==SC2_TECH_NODE_COUNT_UNIT ?
            SC2_ProductionCountRequirement(player,node,mode,producer) :
            SC2_TechTreeUpgradeCount(player,node->link,(int32_t)mode);
        *value=(float)count;
        return true;
    }
    if (node->kind==SC2_TECH_NODE_COMPARE) {
        if (node->child_count!=2 || node->compare==SC2_TECH_COMPARE_NONE) return false;
        sc2TechReqNode_t const *left=SC2_MapTechRequirementChild(node,0);
        sc2TechReqNode_t const *right=SC2_MapTechRequirementChild(node,1);
        float lhs,rhs;
        if (!left || !right || !sc2_tech_number(player,left->id,producer,stack,depth+1,&lhs) ||
            !sc2_tech_number(player,right->id,producer,stack,depth+1,&rhs)) return false;
        *value=sc2_tech_compare(lhs,node->compare,rhs) ? 1.0f : 0.0f;
        return true;
    }
    return false;
}

static sc2RequirementResult_t sc2_tech_eval_node(uint32_t player,uint32_t id,
                                                 edict_t const *producer,uint32_t *stack,uint32_t depth) {
    if (!id || depth>=64) return SC2_REQ_UNKNOWN;
    FOR_LOOP(i,depth) if (stack[i]==id) return SC2_REQ_UNKNOWN;
    sc2TechReqNode_t const *node=SC2_MapTechRequirementNode(id);
    if (!node || node->unresolved || node->kind==SC2_TECH_NODE_UNRESOLVED ||
        node->kind==SC2_TECH_NODE_UNINTERPRETED) return SC2_REQ_UNKNOWN;
    stack[depth]=id;
    if (node->kind==SC2_TECH_NODE_LITERAL)
        return node->has_value ? (node->value!=0.0f ? SC2_REQ_TRUE : SC2_REQ_FALSE) : SC2_REQ_UNKNOWN;
    if (node->kind==SC2_TECH_NODE_COMPARE) {
        float value;
        if (!sc2_tech_number(player,id,producer,stack,depth,&value)) return SC2_REQ_UNKNOWN;
        return value!=0.0f ? SC2_REQ_TRUE : SC2_REQ_FALSE;
    }
    if (node->kind==SC2_TECH_NODE_COUNT_UNIT || node->kind==SC2_TECH_NODE_COUNT_UPGRADE) {
        bool const at_unit=node->kind==SC2_TECH_NODE_COUNT_UNIT && sc2_tech_state_at_unit(node->state);
        if (at_unit && !producer) return SC2_REQ_UNKNOWN;
        sc2TechCountMode_t const mode=at_unit ? SC2_TECH_COUNT_COMPLETE_ONLY : sc2_tech_count_mode(node->state);
        if ((int)mode<0 || !node->link[0]) return SC2_REQ_UNKNOWN;
        uint32_t count=node->kind==SC2_TECH_NODE_COUNT_UNIT ? SC2_ProductionCountRequirement(player,node,mode,producer) :
            SC2_TechTreeUpgradeCount(player,node->link,(int32_t)mode);
        bool const pass=node->has_value ?
            (node->compare==SC2_TECH_COMPARE_NONE ? (float)count>=node->value :
             sc2_tech_compare((float)count,node->compare,node->value)) : count>0;
        return pass ? SC2_REQ_TRUE : SC2_REQ_FALSE;
    }
    if (node->kind==SC2_TECH_NODE_ALLOW_UNIT)
        return SC2_TechTreeUnitAllowed(player,node->link) ? SC2_REQ_TRUE : SC2_REQ_FALSE;
    if (node->kind==SC2_TECH_NODE_NOT) {
        if (node->child_count!=1) return SC2_REQ_UNKNOWN;
        sc2TechReqNode_t const *child=SC2_MapTechRequirementChild(node,0);
        sc2RequirementResult_t const result=child ? sc2_tech_eval_node(player,child->id,producer,stack,depth+1) : SC2_REQ_UNKNOWN;
        return result==SC2_REQ_TRUE ? SC2_REQ_FALSE : result==SC2_REQ_FALSE ? SC2_REQ_TRUE : SC2_REQ_UNKNOWN;
    }
    if (node->kind==SC2_TECH_NODE_AND || node->kind==SC2_TECH_NODE_OR) {
        bool unknown=false;
        FOR_LOOP(i,node->child_count) {
            sc2TechReqNode_t const *child=SC2_MapTechRequirementChild(node,i);
            sc2RequirementResult_t const result=child ? sc2_tech_eval_node(player,child->id,producer,stack,depth+1) : SC2_REQ_UNKNOWN;
            if (node->kind==SC2_TECH_NODE_AND && result==SC2_REQ_FALSE) return SC2_REQ_FALSE;
            if (node->kind==SC2_TECH_NODE_OR && result==SC2_REQ_TRUE) return SC2_REQ_TRUE;
            unknown|=result==SC2_REQ_UNKNOWN;
        }
        if (unknown) return SC2_REQ_UNKNOWN;
        return node->kind==SC2_TECH_NODE_AND ? SC2_REQ_TRUE : SC2_REQ_FALSE;
    }
    return SC2_REQ_UNKNOWN;
}

static bool sc2_tech_requirement_allows(uint32_t player,cstring_t requirement_id,
                                       sc2TechRequirementKind_t kind,edict_t const *producer) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS) return false;
    if (!requirement_id || !*requirement_id) return true;
    if (!SC2_TechTreeRequirementsEnabled(player) || !SC2_TechTreeSpecificRequirementEnabled(player,requirement_id)) return true;
    uint32_t const count=SC2_MapTechRequirementCount(requirement_id,kind);
    if (!count) return false;
    uint32_t stack[64];
    FOR_LOOP(i,count) {
        sc2TechRequirement_t const *requirement=SC2_MapTechRequirementAt(requirement_id,kind,i);
        if (!requirement || !requirement->present || requirement->unresolved ||
            sc2_tech_eval_node(player,requirement->root_node,producer,stack,0)!=SC2_REQ_TRUE) return false;
    }
    return true;
}

bool SC2_TechTreeRequirementAllows(uint32_t player,cstring_t requirement_id,
                                   sc2TechRequirementKind_t kind) {
    return sc2_tech_requirement_allows(player,requirement_id,kind,NULL);
}

bool SC2_TechTreeRequirementAllowsForProducer(edict_t const *producer,cstring_t requirement_id,
                                               sc2TechRequirementKind_t kind) {
    if (!producer || !producer->inuse || !producer->unit.initialized || !SC2_UnitAlive(&producer->unit)) return false;
    return sc2_tech_requirement_allows(producer->s.player,requirement_id,kind,producer);
}

static bool sc2_tech_action_command_allows(uint32_t player,sc2TechAction_t const *action) {
    if (action->value_mask&SC2_TECH_VALUE_COMMAND_INDEX)
        return SC2_TechTreeAbilityIsAllowed(player,action->ability_id,action->command_index);
    if ((action->value_mask&SC2_TECH_VALUE_BUTTON_STATE) && action->button_state==SC2_TECH_BUTTON_UNKNOWN) return false;
    if ((action->value_mask&SC2_TECH_VALUE_BUTTON_STATE) &&
        (action->button_state==SC2_TECH_BUTTON_RESTRICTED || action->button_state==SC2_TECH_BUTTON_SUPPRESSED) &&
        SC2_TechTreeRestrictionsEnabled(player)) return false;
    return true;
}
static bool sc2_tech_action_allows(edict_t const *producer,uint32_t player,
                                   sc2TechAction_t const *action,bool check_use,bool check_show) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !action || !sc2_tech_action_command_allows(player,action)) return false;
    if ((action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) && !SC2_TechTreeUpgradeAllowed(player,action->upgrade_id)) return false;
    for (uint32_t i=0;i<action->output_count;i++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,i);
        if (output && !SC2_TechTreeUnitAllowed(player,output->unit_id)) return false;
    }
    if (check_use && (action->value_mask&SC2_TECH_VALUE_USE_REQUIREMENT) &&
        !sc2_tech_requirement_allows(player,action->use_requirement_id,SC2_TECH_REQ_USE,producer)) return false;
    if (check_show && (action->value_mask&SC2_TECH_VALUE_SHOW_REQUIREMENT) &&
        !sc2_tech_requirement_allows(player,action->show_requirement_id,SC2_TECH_REQ_SHOW,producer)) return false;
    return true;
}
bool SC2_TechTreeActionAllows(uint32_t player,sc2TechAction_t const *action) {
    return sc2_tech_action_allows(NULL,player,action,true,true);
}
bool SC2_TechTreeActionAllowsForProducer(edict_t const *producer,sc2TechAction_t const *action) {
    if (!producer || !producer->inuse || producer->s.player>=SC2_TECHTREE_MAX_PLAYERS) return false;
    return sc2_tech_action_allows(producer,producer->s.player,action,true,true);
}
bool SC2_TechTreeActionVisibleForProducer(edict_t const *producer,sc2TechAction_t const *action) {
    if (!producer || !producer->inuse || producer->s.player>=SC2_TECHTREE_MAX_PLAYERS || !action) return false;
    if (!(action->value_mask&SC2_TECH_VALUE_SHOW_REQUIREMENT)) return true;
    return sc2_tech_requirement_allows(producer->s.player,action->show_requirement_id,
                                       SC2_TECH_REQ_SHOW,producer);
}

static sc2TechDefaultDecision_t sc2_tech_catalog_default_query(uint32_t player,cstring_t ability,int32_t command) {
    sc2TechAction_t const *action=NULL;
    if (SC2_MapTechActionByCommand(ability,command,&action)!=SC2_TECH_LOOKUP_FOUND || !action)
        return SC2_TECH_DEFAULT_ALLOWED;
    if ((action->value_mask&SC2_TECH_VALUE_BUTTON_STATE) && action->button_state==SC2_TECH_BUTTON_UNKNOWN)
        return SC2_TECH_DEFAULT_UNKNOWN;
    if ((action->value_mask&SC2_TECH_VALUE_BUTTON_STATE) &&
        (action->button_state==SC2_TECH_BUTTON_RESTRICTED || action->button_state==SC2_TECH_BUTTON_SUPPRESSED))
        return SC2_TECH_DEFAULT_RESTRICTED;
    (void)player;
    return SC2_TECH_DEFAULT_ALLOWED;
}

static bool sc2_tech_catalog_upgrade_max_query(cstring_t upgrade_id,uint32_t *max_level) {
    sc2UpgradeInfo_t info;
    if (!max_level || !SC2_MapUpgradeInfo(upgrade_id,&info) || !(info.value_mask&SC2_TECH_VALUE_MAX_LEVEL)) return false;
    *max_level=info.max_level;
    return true;
}
static uint32_t sc2_tech_catalog_unit_progress_query(uint32_t player,cstring_t unit_id,int32_t count_type) {
    if (count_type<SC2_TECH_COUNT_QUEUED_ONLY || count_type>SC2_TECH_COUNT_REVIVABLE_ONLY) return 0;
    return SC2_ProductionCountOutput(player,unit_id,(sc2TechCountMode_t)count_type);
}
static uint32_t sc2_tech_catalog_behavior_progress_query(uint32_t player,cstring_t behavior_id,int32_t count_type) {
    if (count_type<SC2_TECH_COUNT_QUEUED_ONLY || count_type>SC2_TECH_COUNT_REVIVABLE_ONLY) return 0;
    return SC2_ProductionCountBehavior(player,behavior_id,(sc2TechCountMode_t)count_type);
}
static bool sc2_tech_catalog_unit_behavior_progress_query(edict_t const *unit,cstring_t behavior_id,
                                                            int32_t count_type,uint32_t *count) {
    if (count_type<SC2_TECH_COUNT_QUEUED_ONLY || count_type>SC2_TECH_COUNT_REVIVABLE_ONLY || !count) return false;
    *count=SC2_ProductionCountUnitBehavior(unit,behavior_id,(sc2TechCountMode_t)count_type);
    return true;
}

void SC2_TechTreeBindCatalog(void) {
    SC2_TechTreeBindDefaultQuery(sc2_tech_catalog_default_query);
    SC2_TechTreeBindUpgradeMaxQuery(sc2_tech_catalog_upgrade_max_query);
    SC2_TechTreeBindUpgradeProgressQuery(SC2_ProductionCountUpgrade);
    SC2_TechTreeBindUnitProgressQuery(sc2_tech_catalog_unit_progress_query);
    SC2_TechTreeBindBehaviorProgressQuery(sc2_tech_catalog_behavior_progress_query);
    SC2_TechTreeBindUnitBehaviorProgressQuery(sc2_tech_catalog_unit_behavior_progress_query);
    SC2_TechTreeBindActionQuery(SC2_MapTechActionCount,SC2_MapTechAction);
    SC2_TechTreeBindOutputQuery(SC2_MapTechActionOutput);
}
