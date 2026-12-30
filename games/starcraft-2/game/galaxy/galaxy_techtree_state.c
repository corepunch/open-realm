/* Player-scoped TechTree state. Kept independent of gameplay modules so
 * galaxy_host.c and the standalone native test use the same implementation. */
#include "games/starcraft-2/game/sc2_techtree.h"

#define SC2_TECH_PERMISSION_CAPACITY 4096
#define SC2_TECHTREE_UPGRADE_CAPACITY 512
#define SC2_TECHTREE_UNIT_CAPACITY 512
enum { SC2_TECH_NAMED_CAPACITY=256, SC2_TECH_HELP_CAPACITY=256 };

typedef enum {
    SC2_TECH_NAMED_UPGRADE,
    SC2_TECH_NAMED_BEHAVIOR,
    SC2_TECH_NAMED_REQUIREMENT,
} sc2TechNamedKind_t;
typedef struct {
    uint8_t player;
    sc2TechNamedKind_t kind;
    bool value;
    char id[SC2_TECH_ID_LEN];
} sc2TechNamedPermission_t;
typedef struct {
    uint8_t player;
    bool value;
    char id[SC2_TECH_ID_LEN];
} sc2TechUnitHelp_t;

typedef struct {
    uint8_t player;
    int32_t command;
    bool allowed;
    char ability[64];
} sc2TechPermission_t;
typedef struct { uint8_t player; bool allowed; char id[SC2_TECH_ID_LEN]; } sc2TechUnitPermission_t;

static sc2TechPermission_t sc2_tech_permissions[SC2_TECH_PERMISSION_CAPACITY];
static uint32_t sc2_tech_permission_count;
static bool sc2_tech_restrictions[SC2_TECHTREE_MAX_PLAYERS];
static bool sc2_tech_requirements[SC2_TECHTREE_MAX_PLAYERS];
static bool sc2_tech_help_default[SC2_TECHTREE_MAX_PLAYERS];
static sc2TechNamedPermission_t sc2_tech_named[SC2_TECH_NAMED_CAPACITY];
static uint32_t sc2_tech_named_count;
static sc2TechUnitHelp_t sc2_tech_help[SC2_TECH_HELP_CAPACITY];
static uint32_t sc2_tech_help_count;
static sc2TechTreeDefaultQueryFn sc2_tech_default_query;
static sc2TechTreeUpgradeMaxQueryFn sc2_tech_upgrade_max_query;
static sc2TechTreeUpgradeProgressQueryFn sc2_tech_upgrade_progress_query;
static sc2TechTreeUnitProgressQueryFn sc2_tech_unit_progress_query;
static sc2TechTreeBehaviorProgressQueryFn sc2_tech_behavior_progress_query;
static sc2TechTreeUnitBehaviorProgressQueryFn sc2_tech_unit_behavior_progress_query;
static sc2TechTreeActionCountQueryFn sc2_tech_action_count_query;
static sc2TechTreeActionQueryFn sc2_tech_action_query;
static sc2TechTreeOutputQueryFn sc2_tech_output_query;
static struct {
    uint8_t player;
    uint16_t levels;
    char id[SC2_TECH_ID_LEN];
} sc2_tech_upgrades[SC2_TECHTREE_UPGRADE_CAPACITY];
static uint32_t sc2_tech_upgrade_count;
static sc2TechUnitPermission_t sc2_tech_units[SC2_TECHTREE_UNIT_CAPACITY];
static uint32_t sc2_tech_unit_count;

void SC2_TechTreeReset(void) {
    memset(sc2_tech_permissions,0,sizeof(sc2_tech_permissions));
    sc2_tech_permission_count=0;
    memset(sc2_tech_upgrades,0,sizeof(sc2_tech_upgrades));
    sc2_tech_upgrade_count=0;
    memset(sc2_tech_units,0,sizeof(sc2_tech_units));
    sc2_tech_unit_count=0;
    FOR_LOOP(i,SC2_TECHTREE_MAX_PLAYERS) sc2_tech_restrictions[i]=true;
    FOR_LOOP(i,SC2_TECHTREE_MAX_PLAYERS) { sc2_tech_requirements[i]=true; sc2_tech_help_default[i]=true; }
    sc2_tech_named_count=0; sc2_tech_help_count=0;
}

void SC2_TechTreeBindDefaultQuery(sc2TechTreeDefaultQueryFn query) {
    sc2_tech_default_query=query;
}
void SC2_TechTreeBindUpgradeMaxQuery(sc2TechTreeUpgradeMaxQueryFn query) {
    sc2_tech_upgrade_max_query=query;
}
void SC2_TechTreeBindUpgradeProgressQuery(sc2TechTreeUpgradeProgressQueryFn query) {
    sc2_tech_upgrade_progress_query=query;
}
void SC2_TechTreeBindUnitProgressQuery(sc2TechTreeUnitProgressQueryFn query) { sc2_tech_unit_progress_query=query; }
uint32_t SC2_TechTreeUnitCount(uint32_t p,cstring_t id,int32_t mode) {
    return p<SC2_TECHTREE_MAX_PLAYERS && id && sc2_tech_unit_progress_query ? sc2_tech_unit_progress_query(p,id,mode) : 0;
}
void SC2_TechTreeBindBehaviorProgressQuery(sc2TechTreeBehaviorProgressQueryFn query) {
    sc2_tech_behavior_progress_query=query;
}
bool SC2_TechTreeBehaviorCount(uint32_t p,cstring_t id,int32_t mode,uint32_t *count) {
    if (p>=SC2_TECHTREE_MAX_PLAYERS || !id || !sc2_tech_behavior_progress_query ||
        mode<SC2_TECH_COUNT_QUEUED_ONLY || mode>SC2_TECH_COUNT_REVIVABLE_ONLY || !count) return false;
    *count=sc2_tech_behavior_progress_query(p,id,mode);
    return true;
}
void SC2_TechTreeBindUnitBehaviorProgressQuery(sc2TechTreeUnitBehaviorProgressQueryFn query) {
    sc2_tech_unit_behavior_progress_query=query;
}
bool SC2_TechTreeUnitBehaviorCount(struct edict_s const *unit,cstring_t id,int32_t mode,uint32_t *count) {
    return unit && id && sc2_tech_unit_behavior_progress_query &&
        sc2_tech_unit_behavior_progress_query(unit,id,mode,count);
}
void SC2_TechTreeBindActionQuery(sc2TechTreeActionCountQueryFn count,sc2TechTreeActionQueryFn action) { sc2_tech_action_count_query=count; sc2_tech_action_query=action; }
uint32_t SC2_TechTreeActionCount(cstring_t id) { return id && sc2_tech_action_count_query ? sc2_tech_action_count_query(id) : 0; }
sc2TechAction_t const *SC2_TechTreeAction(cstring_t id,uint32_t ordinal) { return id && sc2_tech_action_query ? sc2_tech_action_query(id,ordinal) : NULL; }
void SC2_TechTreeBindOutputQuery(sc2TechTreeOutputQueryFn output) { sc2_tech_output_query=output; }
sc2TechOutput_t const *SC2_TechTreeActionOutput(sc2TechAction_t const *action,uint32_t ordinal) { return sc2_tech_output_query ? sc2_tech_output_query(action,ordinal) : NULL; }

static bool sc2_tech_permission_args(uint32_t player,cstring_t ability,int32_t command) {
    return player<SC2_TECHTREE_MAX_PLAYERS && ability && *ability &&
        strlen(ability)<sizeof(sc2_tech_permissions[0].ability) && command>=0;
}

static sc2TechPermission_t *sc2_tech_permission(uint32_t player,cstring_t ability,int32_t command) {
    FOR_LOOP(i,sc2_tech_permission_count) {
        sc2TechPermission_t *entry=&sc2_tech_permissions[i];
        if (entry->player==player && entry->command==command && !strcmp(entry->ability,ability)) return entry;
    }
    return NULL;
}

bool SC2_TechTreeSetAbilityAllowed(uint32_t player,cstring_t ability,int32_t command,bool allowed) {
    if (!sc2_tech_permission_args(player,ability,command)) return false;
    sc2TechPermission_t *entry=sc2_tech_permission(player,ability,command);
    if (!entry) {
        if (sc2_tech_permission_count>=SC2_TECH_PERMISSION_CAPACITY) {
            fprintf(stderr,"SC2 TechTree: permission table full for player %u abilcmd '%s',%d\n",
                    player,ability,command);
            return false;
        }
        entry=&sc2_tech_permissions[sc2_tech_permission_count++];
        entry->player=(uint8_t)player;
        entry->command=command;
        strlcpy(entry->ability,ability,sizeof(entry->ability));
    }
    entry->allowed=allowed;
    return true;
}

bool SC2_TechTreeAbilityIsAllowed(uint32_t player,cstring_t ability,int32_t command) {
    if (!sc2_tech_permission_args(player,ability,command)) return false;
    sc2TechPermission_t const *entry=sc2_tech_permission(player,ability,command);
    if (entry) return entry->allowed;
    if (!sc2_tech_restrictions[player] || !sc2_tech_default_query) return true;
    sc2TechDefaultDecision_t const decision=sc2_tech_default_query(player,ability,command);
    if (decision==SC2_TECH_DEFAULT_ALLOWED) return true;
    if (decision==SC2_TECH_DEFAULT_RESTRICTED) return false;
    fprintf(stderr,"SC2 TechTree: no authored default restriction for abilcmd '%s',%d player %u\n",
            ability,command,player);
    return false;
}

bool SC2_TechTreeSetRestrictionsEnabled(uint32_t player,bool enabled) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS) return false;
    sc2_tech_restrictions[player]=enabled;
    return true;
}

bool SC2_TechTreeRestrictionsEnabled(uint32_t player) {
    return player<SC2_TECHTREE_MAX_PLAYERS && sc2_tech_restrictions[player];
}

static bool sc2_tech_named_set(uint32_t player,cstring_t id,sc2TechNamedKind_t kind,bool value) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !id || !*id || strlen(id)>=SC2_TECH_ID_LEN) return false;
    for (uint32_t i=0;i<sc2_tech_named_count;i++) if (sc2_tech_named[i].player==player &&
        sc2_tech_named[i].kind==kind && !strcmp(sc2_tech_named[i].id,id)) { sc2_tech_named[i].value=value; return true; }
    if (sc2_tech_named_count>=sizeof(sc2_tech_named)/sizeof(sc2_tech_named[0])) return false;
    uint32_t i=sc2_tech_named_count++; sc2_tech_named[i].player=(uint8_t)player;
    sc2_tech_named[i].kind=kind; sc2_tech_named[i].value=value; strlcpy(sc2_tech_named[i].id,id,sizeof(sc2_tech_named[i].id)); return true;
}
static bool sc2_tech_named_get(uint32_t player,cstring_t id,sc2TechNamedKind_t kind) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !id || !*id) return false;
    for (uint32_t i=0;i<sc2_tech_named_count;i++) if (sc2_tech_named[i].player==player &&
        sc2_tech_named[i].kind==kind && !strcmp(sc2_tech_named[i].id,id)) return sc2_tech_named[i].value;
    return true;
}
bool SC2_TechTreeSetUpgradeAllowed(uint32_t p,cstring_t id,bool v) {
    return sc2_tech_named_set(p,id,SC2_TECH_NAMED_UPGRADE,v);
}
bool SC2_TechTreeUpgradeAllowed(uint32_t p,cstring_t id) {
    return sc2_tech_named_get(p,id,SC2_TECH_NAMED_UPGRADE);
}
bool SC2_TechTreeSetBehaviorAllowed(uint32_t p,cstring_t id,bool v) {
    return sc2_tech_named_set(p,id,SC2_TECH_NAMED_BEHAVIOR,v);
}
bool SC2_TechTreeBehaviorAllowed(uint32_t p,cstring_t id) {
    return sc2_tech_named_get(p,id,SC2_TECH_NAMED_BEHAVIOR);
}
bool SC2_TechTreeSetRequirementsEnabled(uint32_t p,bool v) {
    if (p>=SC2_TECHTREE_MAX_PLAYERS) return false;
    sc2_tech_requirements[p]=v;
    return true;
}
bool SC2_TechTreeRequirementsEnabled(uint32_t p) {
    return p<SC2_TECHTREE_MAX_PLAYERS && sc2_tech_requirements[p];
}
bool SC2_TechTreeSetSpecificRequirementEnabled(uint32_t p,cstring_t id,bool v) {
    return sc2_tech_named_set(p,id,SC2_TECH_NAMED_REQUIREMENT,v);
}
bool SC2_TechTreeSpecificRequirementEnabled(uint32_t p,cstring_t id) {
    return sc2_tech_named_get(p,id,SC2_TECH_NAMED_REQUIREMENT);
}
bool SC2_TechTreeSetUnitHelpDefault(uint32_t p,bool v) {
    if (p>=SC2_TECHTREE_MAX_PLAYERS) return false;
    sc2_tech_help_default[p]=v;
    return true;
}
bool SC2_TechTreeUnitHelpDefault(uint32_t p) {
    return p<SC2_TECHTREE_MAX_PLAYERS && sc2_tech_help_default[p];
}
bool SC2_TechTreeSetUnitHelp(uint32_t p,cstring_t id,bool v) {
    if (p>=SC2_TECHTREE_MAX_PLAYERS || !id || !*id || strlen(id)>=SC2_TECH_ID_LEN) return false;
    for (uint32_t i=0;i<sc2_tech_help_count;i++) {
        if (sc2_tech_help[i].player==p && !strcmp(sc2_tech_help[i].id,id)) {
            sc2_tech_help[i].value=v;
            return true;
        }
    }
    if (sc2_tech_help_count>=sizeof(sc2_tech_help)/sizeof(sc2_tech_help[0])) return false;
    uint32_t i=sc2_tech_help_count++; sc2_tech_help[i].player=(uint8_t)p; sc2_tech_help[i].value=v; strlcpy(sc2_tech_help[i].id,id,sizeof(sc2_tech_help[i].id)); return true;
}
bool SC2_TechTreeUnitHelp(uint32_t p,cstring_t id) {
    if (p>=SC2_TECHTREE_MAX_PLAYERS || !id || !*id) return false;
    for (uint32_t i=0;i<sc2_tech_help_count;i++)
        if (sc2_tech_help[i].player==p && !strcmp(sc2_tech_help[i].id,id)) return sc2_tech_help[i].value;
    return sc2_tech_help_default[p];
}

bool SC2_TechTreeSetUnitAllowed(uint32_t player,cstring_t unit_id,bool allowed) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !unit_id || !*unit_id || strlen(unit_id)>=sizeof(sc2_tech_units[0].id)) return false;
    for (uint32_t i=0;i<sc2_tech_unit_count;i++)
        if (sc2_tech_units[i].player==player && !strcmp(sc2_tech_units[i].id,unit_id)) {
            sc2_tech_units[i].allowed=allowed;
            return true;
        }
    if (sc2_tech_unit_count>=SC2_TECHTREE_UNIT_CAPACITY) {
        fprintf(stderr,"SC2 TechTree: unit permission table full for player %u id '%s'\n",player,unit_id);
        return false;
    }
    sc2TechUnitPermission_t *entry=&sc2_tech_units[sc2_tech_unit_count++];
    entry->player=(uint8_t)player; entry->allowed=allowed;
    strlcpy(entry->id,unit_id,sizeof(entry->id));
    return true;
}

bool SC2_TechTreeUnitAllowed(uint32_t player,cstring_t unit_id) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !unit_id || !*unit_id) return false;
    for (uint32_t i=0;i<sc2_tech_unit_count;i++)
        if (sc2_tech_units[i].player==player && !strcmp(sc2_tech_units[i].id,unit_id)) return sc2_tech_units[i].allowed;
    return true;
}

bool SC2_TechTreeUpgradeApplyLevel(uint32_t player,cstring_t upgrade_id,int32_t levels,uint32_t max_level) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !upgrade_id || !*upgrade_id ||
        strlen(upgrade_id)>=sizeof(sc2_tech_upgrades[0].id) || levels<0 || max_level>UINT16_MAX) return false;
    uint32_t i;
    for (i=0;i<sc2_tech_upgrade_count;i++)
        if (sc2_tech_upgrades[i].player==player && !strcmp(sc2_tech_upgrades[i].id,upgrade_id)) break;
    uint32_t current=i<sc2_tech_upgrade_count ? sc2_tech_upgrades[i].levels : 0;
    if (current>max_level || (uint32_t)levels>max_level-current) return false;
    if (i==sc2_tech_upgrade_count && levels) {
        if (i>=SC2_TECHTREE_UPGRADE_CAPACITY) {
            fprintf(stderr,"SC2 TechTree: upgrade state full for player %u id '%s'\n",player,upgrade_id);
            return false;
        }
        sc2_tech_upgrades[i].player=(uint8_t)player;
        strlcpy(sc2_tech_upgrades[i].id,upgrade_id,sizeof(sc2_tech_upgrades[i].id));
        sc2_tech_upgrade_count++;
    }
    if (levels) sc2_tech_upgrades[i].levels=(uint16_t)(current+(uint32_t)levels);
    return true;
}

bool SC2_TechTreeUpgradeAddLevel(uint32_t player,cstring_t upgrade_id,int32_t levels) {
    uint32_t max_level=0;
    return sc2_tech_upgrade_max_query && sc2_tech_upgrade_max_query(upgrade_id,&max_level) &&
        SC2_TechTreeUpgradeApplyLevel(player,upgrade_id,levels,max_level);
}

bool SC2_TechTreeUpgradeGrantLevels(uint32_t player,cstring_t upgrade_id,int32_t levels) {
    uint32_t max_level=0;
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !upgrade_id || !*upgrade_id || levels<0 ||
        !sc2_tech_upgrade_max_query || !sc2_tech_upgrade_max_query(upgrade_id,&max_level)) return false;
    uint32_t const current=SC2_TechTreeUpgradeCount(player,upgrade_id,SC2_TECH_COUNT_COMPLETE_ONLY);
    if (current>max_level) return false;
    uint32_t grant=MIN((uint32_t)levels,max_level-current);
    return SC2_TechTreeUpgradeApplyLevel(player,upgrade_id,(int32_t)grant,max_level);
}

uint32_t SC2_TechTreeUpgradeCount(uint32_t player,cstring_t upgrade_id,int32_t count_type) {
    if (player>=SC2_TECHTREE_MAX_PLAYERS || !upgrade_id || !*upgrade_id ||
        count_type<SC2_TECH_COUNT_QUEUED_ONLY || count_type>SC2_TECH_COUNT_REVIVABLE_ONLY) return 0;
    uint32_t completed=0;
    for (uint32_t i=0;i<sc2_tech_upgrade_count;i++)
        if (sc2_tech_upgrades[i].player==player && !strcmp(sc2_tech_upgrades[i].id,upgrade_id)) {
            completed=sc2_tech_upgrades[i].levels; break;
        }
    if (count_type==SC2_TECH_COUNT_COMPLETE_ONLY) return completed;
    if (!sc2_tech_upgrade_progress_query) return
        (count_type==SC2_TECH_COUNT_QUEUED_OR_BETTER || count_type==SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER) ? completed : 0;
    uint32_t pending=sc2_tech_upgrade_progress_query(player,upgrade_id,count_type);
    if (count_type==SC2_TECH_COUNT_QUEUED_OR_BETTER || count_type==SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER)
        return completed+pending;
    return pending;
}
