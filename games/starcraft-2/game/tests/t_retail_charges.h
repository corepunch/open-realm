/* Retail ability toggles and charge timing through authored commands. */
#include "shared/test.h"

static int32_t sc2_retail_behavior_count(edict_t const *unit,cstring_t link) {
    for (uint32_t i=0;i<unit->unit.behavior_n;i++)
        if (!strcmp(unit->unit.behaviors[i].link,link)) return unit->unit.behaviors[i].count;
    return 0;
}

TEST(sc2_unit_actions, retail_ghost_cloak_button_cost_requirements_and_drain) {
    sc2UnitActionFrameSaved_t saved; sc2_retail_effects_begin(&saved,3);
    edict_t *ghost=&sc2_edicts[1],*control=&sc2_edicts[2];
    T_ASSERT(sc2_retail_effect_init(ghost,"Ghost",1,1,10,10));
    T_ASSERT(sc2_retail_effect_init(control,"Ghost",2,1,12,10));
    control->selected=0;
    sc2CardButton_t const *buttons=NULL; uint32_t button_count=0;
    T_EQ(SC2_MapUnitCardView("Ghost","",&buttons,&button_count),SC2_TECH_LOOKUP_FOUND);
    bool on_button=false,off_button=false;
    for (uint32_t i=0;buttons && i<button_count;i++) if (!buttons[i].removed) {
        on_button|=!strcmp(buttons[i].abilcmd,"GhostCloak,On");
        off_button|=!strcmp(buttons[i].abilcmd,"GhostCloak,Off");
    }
    T_ASSERT(on_button); T_ASSERT(off_button);
    sc2AbilityBehavior_t cloak={0};
    T_ASSERT(SC2_MapAbilityBehavior("GhostCloak",&cloak));
    T_EQ(cloak.on_requirement_count,1); T_STREQ(cloak.on_requirements[0],"UsePersonalCloaking");
    T_ASSERT(cloak.energy_cost_present); T_FEQ(cloak.energy_cost,25,0.001f);
    T_ASSERT(!SC2_CommandEnabled(ghost,"GhostCloak,On",NULL));
    T_ASSERT(SC2_TechTreeUpgradeAddLevel(1,"PersonalCloaking",1));
    T_EQ(SC2_TechTreeUpgradeCount(1,"PersonalCloaking",SC2_TECH_COUNT_COMPLETE_ONLY),1u);
    T_ASSERT(SC2_TechTreeRequirementAllowsForProducer(ghost,"UsePersonalCloaking",SC2_TECH_REQ_USE));
    T_ASSERT(SC2_UnitSetProperty(&ghost->unit,4,100));
    T_ASSERT(SC2_UnitSetProperty(&control->unit,4,100));
    T_ASSERT(SC2_CombatBehaviorCanApply(ghost,"GhostCloak"));
    T_ASSERT(SC2_CommandEnabled(ghost,"GhostCloak,On",NULL));
    SC2_CommandButton(&sc2_edicts[0],"GhostCloak,On");
    T_EQ(sc2_retail_behavior_count(ghost,"GhostCloak"),1);
    T_FEQ(SC2_UnitProperty(&ghost->unit,4),75,0.001f);
    float const ghost_before=SC2_UnitProperty(&ghost->unit,4);
    float const control_before=SC2_UnitProperty(&control->unit,4);
    sc2_retail_effect_step(sc2_test_time+2000);
    float const ghost_drain=ghost_before-SC2_UnitProperty(&ghost->unit,4);
    float const control_drain=control_before-SC2_UnitProperty(&control->unit,4);
    T_ASSERT(ghost_drain>control_drain+0.5f);
    T_ASSERT(SC2_CommandEnabled(ghost,"GhostCloak,Off",NULL));
    SC2_CommandButton(&sc2_edicts[0],"GhostCloak,Off");
    T_EQ(sc2_retail_behavior_count(ghost,"GhostCloak"),0);
    T_ASSERT(SC2_UnitSetProperty(&ghost->unit,4,20));
    T_ASSERT(!SC2_CommandEnabled(ghost,"GhostCloak,On",NULL));
    T_ASSERT(SC2_UnitSetProperty(&ghost->unit,4,100));
    SC2_CommandButton(&sc2_edicts[0],"GhostCloak,On");
    T_EQ(sc2_retail_behavior_count(ghost,"GhostCloak"),1);
    T_ASSERT(SC2_UnitSetProperty(&ghost->unit,4,0));
    sc2_retail_effect_step(sc2_test_time+1000);
    T_EQ(sc2_retail_behavior_count(ghost,"GhostCloak"),0);
    sc2_retail_effects_end(&saved);
}
