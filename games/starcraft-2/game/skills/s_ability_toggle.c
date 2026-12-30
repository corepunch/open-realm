/* CAbilBehavior owns authored On/Off behavior toggles. */
#include "../g_sc2_local.h"
#include "s_ability_toggle.h"

static bool sc2_ability_toggle_linked(edict_t const *unit,cstring_t ability_id) {
    for (uint32_t i=0;i<unit->unit.abil_n;i++)
        if (!strcmp(unit->unit.abils[i].link,ability_id) && !unit->unit.abils[i].disabled && !unit->unit.abils[i].hidden)
            return true;
    return false;
}

static bool sc2_ability_behavior_active(edict_t const *unit,cstring_t behavior_id) {
    for (uint32_t i=0;i<unit->unit.behavior_n;i++)
        if (unit->unit.behaviors[i].count>0 && !strcmp(unit->unit.behaviors[i].link,behavior_id)) return true;
    return false;
}

static int32_t sc2_ability_behavior_count(edict_t const *unit,cstring_t behavior_id) {
    for (uint32_t i=0;i<unit->unit.behavior_n;i++)
        if (!strcmp(unit->unit.behaviors[i].link,behavior_id)) return unit->unit.behaviors[i].count;
    return 0;
}

static bool sc2_ability_toggle_button_authored(edict_t const *unit,cstring_t ability_id,cstring_t command) {
    sc2CardButton_t const *buttons=NULL; uint32_t count=0;
    if (SC2_MapUnitCardView(unit->unit.type,"",&buttons,&count)!=SC2_TECH_LOOKUP_FOUND || !buttons) return false;
    char abilcmd[128]; snprintf(abilcmd,sizeof(abilcmd),"%s,%s",ability_id,command);
    for (uint32_t i=0;i<count;i++) if (!buttons[i].removed && !strcmp(buttons[i].abilcmd,abilcmd)) return true;
    return false;
}

bool SC2_AbilityToggleCommandSupported(edict_t const *unit,cstring_t ability_id,cstring_t command) {
    if (!unit || !unit->inuse || !unit->unit.initialized || !ability_id || !*ability_id || !command || !*command ||
        (!strcmp(command,"On") && !sc2_ability_toggle_button_authored(unit,ability_id,command)) ||
        (!strcmp(command,"Off") && !sc2_ability_toggle_button_authored(unit,ability_id,command)) ||
        (strcmp(command,"On") && strcmp(command,"Off")) || !sc2_ability_toggle_linked(unit,ability_id)) return false;
    cstring_t class_name=SC2_MapAbilityClass(ability_id);
    sc2AbilityBehavior_t behavior={0};
    if (!class_name || !strstr(class_name,"CAbilBehavior") || !SC2_MapAbilityBehavior(ability_id,&behavior) ||
        !behavior.toggle_present || !behavior.toggle || !behavior.behavior_count) return false;
    for (uint32_t i=0;i<behavior.behavior_count;i++)
        if (!behavior.behaviors[i][0] || !SC2_MapBehaviorRuntime(behavior.behaviors[i]) ||
            (!strcmp(command,"On") && !SC2_TechTreeBehaviorAllowed(unit->s.player,behavior.behaviors[i]))) return false;
    return true;
}
bool SC2_AbilityToggleCommandEnabled(edict_t const *unit,cstring_t ability_id,cstring_t command) {
    if (!unit || !SC2_UnitAlive(&unit->unit) || !SC2_AbilityToggleCommandSupported(unit,ability_id,command)) return false;
    sc2AbilityBehavior_t behavior={0};
    if (!SC2_MapAbilityBehavior(ability_id,&behavior)) return false;
    bool const turning_on=!strcmp(command,"On");
    char (*requirements)[64]=turning_on ? behavior.on_requirements : behavior.off_requirements;
    uint32_t requirement_count=turning_on ? behavior.on_requirement_count : behavior.off_requirement_count;
    for (uint32_t i=0;i<requirement_count;i++)
        if (!SC2_TechTreeRequirementAllowsForProducer(unit,requirements[i],SC2_TECH_REQ_USE)) return false;
    if (turning_on && behavior.energy_cost_present &&
        SC2_UnitProperty(&unit->unit,4)+0.0001f<behavior.energy_cost) return false;
    bool any_active=false,all_active=true;
    for (uint32_t i=0;i<behavior.behavior_count;i++) {
        bool const active=sc2_ability_behavior_active(unit,behavior.behaviors[i]);
        if (!strcmp(command,"On") && !active && !SC2_CombatBehaviorCanApply(unit,behavior.behaviors[i])) return false;
        any_active|=active; all_active&=active;
    }
    if (!strcmp(command,"On")) return !all_active;
    return any_active;
}

bool SC2_AbilityToggleCommand(edict_t *unit,cstring_t ability_id,cstring_t command) {
    if (!SC2_AbilityToggleCommandEnabled(unit,ability_id,command)) return false;
    sc2AbilityBehavior_t behavior={0};
    if (!SC2_MapAbilityBehavior(ability_id,&behavior)) return false;
    bool const enabled=!strcmp(command,"On");
    float const energy_before=SC2_UnitProperty(&unit->unit,4);
    if (enabled && behavior.energy_cost_present &&
        !SC2_UnitSetProperty(&unit->unit,4,energy_before-behavior.energy_cost)) return false;
    int32_t before[8]={0};
    for (uint32_t i=0;i<behavior.behavior_count;i++) before[i]=sc2_ability_behavior_count(unit,behavior.behaviors[i]);
    for (uint32_t i=0;i<behavior.behavior_count;i++) {
        if (enabled && before[i]>0) continue;
        bool changed=true;
        if (enabled) changed=SC2_CombatBehaviorSet(unit,behavior.behaviors[i],true);
        else for (int32_t n=0;n<before[i];n++) changed&=SC2_CombatBehaviorSet(unit,behavior.behaviors[i],false);
        if (!changed) {
            for (uint32_t rollback=0;rollback<i;rollback++) {
                while (sc2_ability_behavior_count(unit,behavior.behaviors[rollback])<before[rollback])
                    if (!SC2_CombatBehaviorSet(unit,behavior.behaviors[rollback],true)) break;
                while (sc2_ability_behavior_count(unit,behavior.behaviors[rollback])>before[rollback])
                    if (!SC2_CombatBehaviorSet(unit,behavior.behaviors[rollback],false)) break;
            }
            if (enabled && behavior.energy_cost_present) SC2_UnitSetProperty(&unit->unit,4,energy_before);
            return false;
        }
    }
    bool any_active=false,all_active=true;
    for (uint32_t i=0;i<behavior.behavior_count;i++) {
        bool const active=sc2_ability_behavior_active(unit,behavior.behaviors[i]);
        any_active|=active; all_active&=active;
    }
    bool const changed=enabled ? all_active : !any_active;
    if (!changed && enabled && behavior.energy_cost_present) SC2_UnitSetProperty(&unit->unit,4,energy_before);
    return changed;
}
