/* Optional retail action integration. Include after t_unit_actions.h in g_sc2.c. */
typedef struct {
    cstring_t race, producer, output, upgrade, prerequisite;
    sc2TechActionKind_t kind;
} sc2RetailEconomyCase_t;
static bool sc2_retail_economy_report_started;
static void sc2_retail_economy_select_only(edict_t *unit);

static FILE *sc2_retail_economy_open_report(void) {
    cstring_t path=getenv("SC2_ECONOMY_ACTION_MATRIX_PATH");
    if(!path || !*path) return NULL;
    FILE *out=fopen(path,sc2_retail_economy_report_started ? "a" : "w");
    if(out && !sc2_retail_economy_report_started) {
        fputs("family\trace\tproducer\tcommand\taccepted\teffect\n",out);
        sc2_retail_economy_report_started=true;
    }
    return out;
}

static sc2TechAction_t const *sc2_retail_economy_find_action(cstring_t producer,
        sc2TechActionKind_t kind, cstring_t output, cstring_t expected_upgrade) {
    for (uint32_t i=0;i<SC2_MapTechActionCount(producer);i++) {
        sc2TechAction_t const *action=SC2_MapTechAction(producer,i);
        if (!action || action->kind!=kind || !action->raw_abilcmd[0]) continue;
        if(kind==SC2_TECH_ACTION_HARVEST && strcmp(action->command_slot,"Gather")) continue;
        if (kind==SC2_TECH_ACTION_RESEARCH) {
            sc2UpgradeInfo_t info;
            if (expected_upgrade && (action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) && action->upgrade_id[0] &&
                !strcmp(action->upgrade_id,expected_upgrade) && SC2_MapUpgradeInfo(expected_upgrade,&info)) return action;
            continue;
        }
        if (output && *output) {
            bool matches=false;
            for(uint32_t n=0;n<action->output_count;n++) {
                sc2TechOutput_t const *out=SC2_MapTechActionOutput(action,n);
                if(out && !strcmp(out->unit_id,output)) matches=true;
            }
            if(!matches) continue;
        }
        return action;
    }
    return NULL;
}

static sc2TechAction_t const *sc2_retail_economy_find_return(cstring_t producer) {
    for(uint32_t i=0;i<SC2_MapTechActionCount(producer);i++) {
        sc2TechAction_t const *action=SC2_MapTechAction(producer,i);
        if(action && action->kind==SC2_TECH_ACTION_HARVEST &&
           !strcmp(action->command_slot,"Return") && action->raw_abilcmd[0]) return action;
    }
    return NULL;
}

static bool sc2_retail_economy_complete_research(uint32_t player,cstring_t producer,cstring_t upgrade) {
    edict_t *building=(edict_t *)SC2_GalaxyCreateUnit(producer,(int)player,76.0f,72.0f,0.0f);
    sc2TechAction_t const *action=sc2_retail_economy_find_action(producer,SC2_TECH_ACTION_RESEARCH,"",upgrade);
    if(!building || !action || !SC2_TechTreeSetAbilityAllowed(player,action->ability_id,action->command_index,true)) return false;
    uint32_t const before=SC2_TechTreeUpgradeCount(player,upgrade,SC2_TECH_COUNT_COMPLETE_ONLY);
    sc2_retail_economy_select_only(building);
    globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",action->raw_abilcmd});
    if(!building->production || !building->production->count) return false;
    SC2_RunFrame();
    uint32_t const duration=(uint32_t)(action->duration*1000.0f);
    if(duration>600000u) return false;
    sc2_test_time+=duration ? duration : 100u;
    SC2_RunFrame();
    return SC2_TechTreeUpgradeCount(player,upgrade,SC2_TECH_COUNT_COMPLETE_ONLY)>before;
}

static void sc2_retail_economy_clear_spawned(uint32_t first) {
    for(uint32_t i=first;i<globals.num_edicts;i++) {
        edict_t *unit=&sc2_edicts[i];
        if(!unit->inuse) continue;
        SC2_ProductionCancel(unit,true);
        SC2_HarvestEntityRemoved(unit);
        SC2_UnitRemove(unit);
    }
    globals.num_edicts=first;
}

static void sc2_retail_economy_select_only(edict_t *unit) {
    if(!unit || !unit->inuse) return;
    uint32_t const player=unit->s.player;
    for(uint32_t i=globals.max_clients;i<globals.num_edicts;i++)
        sc2_edicts[i].selected&=~(1u<<player);
    unit->selected=1u<<player;
    sc2_clients[0].ps.number=player;
}

static bool sc2_retail_economy_issue(edict_t *producer, sc2TechAction_t const *action,
                                     edict_t *target, cstring_t family) {
    uint32_t player=producer->s.player;
    sc2_retail_economy_select_only(producer);
    sc2OrderKind_t order=SC2_ORDER_NONE;
    bool enabled=SC2_CommandEnabled(producer,action->raw_abilcmd,&order);
    T_ASSERT(enabled);
    if(!enabled) return false;
    globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",action->raw_abilcmd});
    if(!strcmp(family,"Build")) {
        T_ASSERT(SC2_PendingAction(&sc2_edicts[0],NULL)==action);
        globals.ClientCommand(&sc2_edicts[0],3,(cstring_t[]){"point","70","68"});
    } else if(!strcmp(family,"Harvest")) {
        T_ASSERT(SC2_PendingAction(&sc2_edicts[0],NULL)==action);
        T_ASSERT(target!=NULL);
        if(target) {
            char number[16];
            snprintf(number,sizeof(number),"%u",target->s.number);
            globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"select",number});
        }
    } else {
        T_ASSERT(producer->production!=NULL && producer->production->count>0);
        if(action->kind==SC2_TECH_ACTION_RESEARCH && producer->production) {
            uint8_t const queued=producer->production->count;
            float const minerals=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS];
            float const vespene=sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE];
            globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",action->raw_abilcmd});
            T_EQ(producer->production->count,queued);
            T_FEQ(sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS],minerals,0.001f);
            T_FEQ(sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE],vespene,0.001f);
        }
    }
    return !strcmp(family,"Build") ? producer->production && producer->production->count>0 :
           !strcmp(family,"Harvest") ? producer->harvest.phase!=SC2_HARVEST_IDLE :
           producer->production && producer->production->count>0;
}

static float sc2_retail_action_supply_provided(sc2TechAction_t const *action) {
    float total=0.0f;
    if(!action) return total;
    for(uint32_t n=0;n<action->output_count;n++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,n);
        sc2TechUnitEconomy_t economy;
        if(output && SC2_MapUnitEconomy(output->unit_id,&economy) &&
           (economy.value_mask&SC2_TECH_VALUE_SUPPLY_PROVIDED))
            total+=economy.supply_provided*(float)output->quantity;
    }
    return total;
}

static float sc2_retail_action_supply_used(sc2TechAction_t const *action) {
    float total=0.0f;
    if(!action) return total;
    for(uint32_t n=0;n<action->output_count;n++) {
        sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,n);
        sc2TechUnitEconomy_t economy;
        if(output && SC2_MapUnitEconomy(output->unit_id,&economy) &&
           (economy.value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED))
            total+=economy.supply_required*(float)output->quantity;
    }
    return total;
}

static bool sc2_retail_action_expected_cost(sc2RetailEconomyCase_t const *test,
        sc2TechAction_t const *action,float *minerals,float *vespene) {
    *minerals=0.0f; *vespene=0.0f;
    if(test->kind==SC2_TECH_ACTION_BUILD || test->kind==SC2_TECH_ACTION_TRAIN) {
        for(uint32_t i=0;i<action->output_count;i++) {
            sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,i);
            sc2TechUnitEconomy_t economy;
            if(!output || !SC2_MapUnitEconomy(output->unit_id,&economy) ||
               !(economy.value_mask&SC2_TECH_VALUE_MINERALS)) return false;
            uint32_t const quantity=(output->value_mask&SC2_TECH_VALUE_QUANTITY)?output->quantity:1u;
            *minerals+=economy.mineral_cost*(float)quantity;
            if(economy.value_mask&SC2_TECH_VALUE_VESPENE)
                *vespene+=economy.vespene_cost*(float)quantity;
        }
        if(test->kind==SC2_TECH_ACTION_BUILD && action->peon_kill_finish) {
            sc2TechUnitEconomy_t peon;
            if(!SC2_MapUnitEconomy(test->producer,&peon)) return false;
            if(peon.value_mask&SC2_TECH_VALUE_MINERALS) *minerals-=peon.mineral_cost;
            if(peon.value_mask&SC2_TECH_VALUE_VESPENE) *vespene-=peon.vespene_cost;
        }
        return true;
    }
    if(test->kind==SC2_TECH_ACTION_RESEARCH) {
        if(action->value_mask&SC2_TECH_VALUE_MINERALS) *minerals=action->mineral_cost;
        if(action->value_mask&SC2_TECH_VALUE_VESPENE) *vespene=action->vespene_cost;
        return true;
    }
    if(action->value_mask&SC2_TECH_VALUE_MINERALS) *minerals=action->mineral_cost;
    if(action->value_mask&SC2_TECH_VALUE_VESPENE) *vespene=action->vespene_cost;
    return true;
}

static edict_t *sc2_retail_economy_find_spawned(uint32_t first,uint32_t player,cstring_t type) {
    for(uint32_t i=first;i<globals.num_edicts;i++) {
        edict_t *unit=&sc2_edicts[i];
        if(unit->inuse && unit->s.player==player && !strcmp(unit->unit.type,type)) return unit;
    }
    return NULL;
}

static bool sc2_retail_economy_build_at(edict_t *worker,sc2TechAction_t const *action,
                                         float x,float y) {
    if(!worker || !action || !SC2_CommandEnabled(worker,action->raw_abilcmd,NULL)) return false;
    sc2_retail_economy_select_only(worker);
    globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",action->raw_abilcmd});
    if(SC2_PendingAction(&sc2_edicts[0],NULL)!=action) return false;
    char xs[32],ys[32]; snprintf(xs,sizeof(xs),"%.3f",x); snprintf(ys,sizeof(ys),"%.3f",y);
    globals.ClientCommand(&sc2_edicts[0],3,(cstring_t[]){"point",xs,ys});
    return true;
}

static edict_t *sc2_retail_economy_wait_build(uint32_t first,uint32_t player,cstring_t type,
                                               uint32_t max_frames) {
    edict_t *building=NULL;
    for(uint32_t frame=0;frame<max_frames;frame++) {
        building=sc2_retail_economy_find_spawned(first,player,type);
        if(building && building->construction_complete) return building;
        sc2_test_time+=100u;
        SC2_RunFrame();
    }
    return sc2_retail_economy_find_spawned(first,player,type);
}

static bool sc2_retail_economy_run_product(sc2RetailEconomyCase_t const *test,
                                            bool *accepted_out) {
    uint32_t first=globals.num_edicts;
    uint32_t player=1;
    cstring_t upgrade=test->upgrade;
    if(test->prerequisite && *test->prerequisite) {
        edict_t *prerequisite=(edict_t *)SC2_GalaxyCreateUnit(test->prerequisite,(int)player,75.0f,75.0f,0.0f);
        T_ASSERT(prerequisite!=NULL);
        if(!prerequisite) return false;
    }
    edict_t *producer=(edict_t *)SC2_GalaxyCreateUnit(test->producer,(int)player,68.0f,68.0f,0.0f);
    T_ASSERT(producer!=NULL);
    if(!producer) return false;
    T_ASSERT(SC2_EconomyCredit(player,10000.0f,10000.0f));
    T_ASSERT(SC2_EconomyChangeSupplyCap(player,200.0f));
    sc2TechAction_t const *action=sc2_retail_economy_find_action(test->producer,test->kind,
        test->output,upgrade);
    T_ASSERT(action!=NULL);
    if(!action) { sc2_retail_economy_clear_spawned(first); return false; }
    if(test->kind==SC2_TECH_ACTION_MORPH && upgrade && *upgrade)
        T_ASSERT(sc2_retail_economy_complete_research(player,"FactoryTechLab",upgrade));
    edict_t *target=NULL;
    if(test->kind==SC2_TECH_ACTION_HARVEST) {
        cstring_t depot=!strcmp(test->race,"Terran") ? "CommandCenter" :
                        !strcmp(test->race,"Protoss") ? "Nexus" : "Hatchery";
        edict_t *hall=(edict_t *)SC2_GalaxyCreateUnit(depot,(int)player,70.0f,74.0f,0.0f);
        target=(edict_t *)SC2_GalaxyCreateUnit("MineralField",0,74.0f,70.0f,0.0f);
        T_ASSERT(hall!=NULL && target!=NULL);
        if(target) {
            T_ASSERT(target->unit.resources>0.0f);
            bool remove_when_empty=false;
            for(uint32_t n=0;n<target->unit.behavior_n;n++) {
                sc2TechResourceBehavior_t behavior;
                if(SC2_MapResourceBehavior(target->unit.behaviors[n].link,&behavior) &&
                   (behavior.value_mask&SC2_TECH_RESOURCE_REMOVE_WHEN_EMPTY) && behavior.remove_when_empty)
                    remove_when_empty=true;
            }
            T_ASSERT(remove_when_empty);
        }
    }
    uint32_t before_output=test->output && *test->output ?
        SC2_ProductionCountOutput(player,test->output,SC2_TECH_COUNT_COMPLETE_ONLY) : 0;
    uint32_t before_upgrade=upgrade && *upgrade ? SC2_TechTreeUpgradeCount(player,upgrade,SC2_TECH_COUNT_COMPLETE_ONLY) : 0;
    float before_minerals=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS];
    float before_vespene=sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE];
    float before_supply=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED];
    float before_cap=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_CAP];
    float const producer_supply=producer->unit.supplies_used;
    float harvest_credit=0.0f;
    T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,action->ability_id,action->command_index,false));
    bool denied=!SC2_CommandEnabled(producer,action->raw_abilcmd,NULL);
    T_ASSERT(denied);
    T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,action->ability_id,action->command_index,true));
    bool accepted=sc2_retail_economy_issue(producer,action,target,
        test->kind==SC2_TECH_ACTION_BUILD ? "Build" : test->kind==SC2_TECH_ACTION_HARVEST ? "Harvest" : "Queue");
    if(accepted_out) *accepted_out=accepted;
    T_ASSERT(accepted);
    if(test->kind==SC2_TECH_ACTION_HARVEST) {
        T_ASSERT(SC2_UnitSetProperty(&target->unit,22,5.0f));
        SC2_UnitChanged(target);
        for(uint32_t n=0;n<600 && producer->harvest.carried<=0.0f;n++) {
            sc2_test_time+=100u; SC2_RunFrame();
        }
        T_FEQ(producer->harvest.carried,5.0f,0.01f);
        float const carried=producer->harvest.carried;
        globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button","move,Move"});
        globals.ClientCommand(&sc2_edicts[0],3,(cstring_t[]){"point","80","70"});
        T_FEQ(producer->harvest.carried,carried,0.01f);
        T_EQ(producer->harvest.phase,SC2_HARVEST_CARRYING);
        vec2_t const before_move=producer->s.origin2;
        for(uint32_t n=0;n<10;n++) { sc2_test_time+=100u; SC2_RunFrame(); }
        T_ASSERT(Vector2_distance(&before_move,&producer->s.origin2)>0.0f);
        T_FEQ(producer->harvest.carried,carried,0.01f);
        sc2TechAction_t const *return_action=sc2_retail_economy_find_return(test->producer);
        T_ASSERT(return_action!=NULL);
        if(return_action) {
            T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,return_action->ability_id,
                                                    return_action->command_index,true));
            T_ASSERT(SC2_CommandEnabled(producer,return_action->raw_abilcmd,NULL));
            globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",return_action->raw_abilcmd});
            T_EQ(producer->harvest.phase,SC2_HARVEST_TO_DROPOFF);
            T_ASSERT(producer->harvest.scheduled);
            for(uint32_t n=0;n<600 && producer->harvest.carried>0.0f;n++) {
                sc2_test_time+=100u; SC2_RunFrame();
            }
            T_FEQ(producer->harvest.carried,0.0f,0.01f);
            T_EQ(producer->harvest.phase,SC2_HARVEST_IDLE);
            harvest_credit=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS]-before_minerals;
            T_FEQ(harvest_credit,5.0f,0.01f);
            globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",return_action->raw_abilcmd});
            T_EQ(producer->harvest.phase,SC2_HARVEST_IDLE);
            float const before_smart=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS];
            edict_t *smart_resource=(edict_t *)SC2_GalaxyCreateUnit("MineralField",0,74.0f,70.0f,0.0f);
            T_ASSERT(smart_resource!=NULL);
            if(smart_resource) {
                char number[16]; snprintf(number,sizeof(number),"%u",smart_resource->s.number);
                globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"smart",number});
                T_ASSERT(producer->harvest.phase==SC2_HARVEST_TO_RESOURCE && producer->harvest.scheduled);
                for(uint32_t n=0;n<600;n++) { sc2_test_time+=100u; SC2_RunFrame(); }
                T_ASSERT(sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS]>before_smart);
            }
        }
    } else {
        if(test->kind==SC2_TECH_ACTION_BUILD && action->peon_hide) {
            for(uint32_t tick=0;tick<600u && producer->inuse && !SC2_UnitHidden(&producer->unit);tick++) {
                sc2_test_time+=100u;
                SC2_RunFrame();
            }
            T_ASSERT(producer->inuse);
            T_ASSERT(SC2_UnitHidden(&producer->unit));
        }
        uint32_t start=sc2_test_time;
        SC2_RunFrame();
        if(test->kind==SC2_TECH_ACTION_BUILD && action->peon_maintained)
            T_ASSERT(producer->inuse);
        uint32_t duration=(uint32_t)(action->duration*1000.0f);
        T_ASSERT(duration<=600000u);
        if(duration>1u) {
            sc2_test_time=start+duration-1u;
            SC2_RunFrame();
            bool early=false;
            if(test->kind==SC2_TECH_ACTION_RESEARCH)
                early=SC2_TechTreeUpgradeCount(player,upgrade,SC2_TECH_COUNT_COMPLETE_ONLY)>before_upgrade;
            else if(test->kind==SC2_TECH_ACTION_MORPH)
                early=!strcmp(producer->unit.type,test->output);
            else
                early=SC2_ProductionCountOutput(player,test->output,SC2_TECH_COUNT_COMPLETE_ONLY)>before_output;
            T_ASSERT(!early);
        }
        sc2_test_time=start+(duration ? duration : 100u);
        SC2_RunFrame();
    }
    bool effect=false;
    if(test->kind==SC2_TECH_ACTION_HARVEST) {
        effect=accepted && harvest_credit>0.0f;
        float remaining=target && target->inuse ? target->unit.resources : 0.0f;
        float const expected_credit=5.0f-remaining;
        T_FEQ(harvest_credit,expected_credit,0.01f);
        T_ASSERT(!target->inuse);
    } else if(test->kind==SC2_TECH_ACTION_RESEARCH)
        effect=accepted && SC2_TechTreeUpgradeCount(player,upgrade,SC2_TECH_COUNT_COMPLETE_ONLY)>before_upgrade;
    else if(test->kind==SC2_TECH_ACTION_MORPH)
        effect=accepted && !strcmp(producer->unit.type,test->output);
    else
        effect=accepted && SC2_ProductionCountOutput(player,test->output,SC2_TECH_COUNT_COMPLETE_ONLY)>before_output;
    T_ASSERT(effect);
    if(test->kind!=SC2_TECH_ACTION_HARVEST) {
        float paid_minerals=before_minerals-sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS];
        float paid_vespene=before_vespene-sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE];
        float expected_minerals=0.0f,expected_vespene=0.0f;
        bool const cost_resolved=sc2_retail_action_expected_cost(test,action,&expected_minerals,&expected_vespene);
        T_ASSERT(cost_resolved);
        if(test->kind==SC2_TECH_ACTION_BUILD && !strcmp(test->output,"SpawningPool")) {
            sc2TechUnitEconomy_t pool,drone;
            T_ASSERT(SC2_MapUnitEconomy("SpawningPool",&pool));
            T_ASSERT(SC2_MapUnitEconomy("Drone",&drone));
            T_FEQ(pool.mineral_cost,250.0f,0.01f);
            T_FEQ(drone.mineral_cost,50.0f,0.01f);
            T_FEQ(expected_minerals,pool.mineral_cost-drone.mineral_cost,0.01f);
        }
        if(fabsf(paid_minerals-expected_minerals)>0.01f || fabsf(paid_vespene-expected_vespene)>0.01f)
            fprintf(stderr,"sc2 retail cost mismatch %s %s %s: minerals %.2f/%.2f gas %.2f/%.2f\n",
                test->race,test->producer,action->raw_abilcmd,paid_minerals,expected_minerals,
                paid_vespene,expected_vespene);
        T_FEQ(paid_minerals,expected_minerals,0.01f);
        T_FEQ(paid_vespene,expected_vespene,0.01f);
        float used=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_USED]-before_supply;
        float expected_used=test->kind==SC2_TECH_ACTION_RESEARCH ? 0.0f :
            sc2_retail_action_supply_used(action) -
            ((test->kind==SC2_TECH_ACTION_MORPH ||
              (test->kind==SC2_TECH_ACTION_BUILD && action->peon_kill_finish) ||
              (test->kind==SC2_TECH_ACTION_TRAIN && action->kill_on_finish)) ? producer_supply : 0.0f);
        T_FEQ(used,expected_used,0.01f);
        float cap=sc2_players[player].properties[SC2_PLAYER_PROP_SUPPLY_CAP]-before_cap;
        float expected_cap=sc2_retail_action_supply_provided(action);
        T_FEQ(cap,expected_cap,0.01f);
        if(test->kind==SC2_TECH_ACTION_TRAIN || test->kind==SC2_TECH_ACTION_BUILD) {
            uint32_t expected_count=0;
            for(uint32_t n=0;n<action->output_count;n++) {
                sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,n);
                if(output && !strcmp(output->unit_id,test->output))
                    expected_count+=output->quantity ? output->quantity : 1u;
            }
            T_ASSERT(expected_count>0);
            T_EQ(SC2_ProductionCountOutput(player,test->output,SC2_TECH_COUNT_COMPLETE_ONLY),
                 before_output+expected_count);
        }
    }
    if(test->kind==SC2_TECH_ACTION_HARVEST)
        T_ASSERT(producer->s.origin2.x!=68.0f || producer->s.origin2.y!=68.0f);
    if(test->kind==SC2_TECH_ACTION_BUILD && action->peon_kill_finish)
        T_ASSERT(!producer->inuse);
    else if(test->kind==SC2_TECH_ACTION_BUILD && action->peon_maintained) {
        if(!producer->inuse) fprintf(stderr,"sc2 retail worker fate mismatch %s %s: peon maintained but removed\n",test->race,test->producer);
        T_ASSERT(producer->inuse);
    }
    if(test->kind==SC2_TECH_ACTION_BUILD && action->peon_hide && !action->peon_kill_finish) {
        T_ASSERT(producer->inuse);
        T_ASSERT(!SC2_UnitHidden(&producer->unit));
    }
    if(test->kind==SC2_TECH_ACTION_TRAIN && action->kill_on_finish) T_ASSERT(!producer->inuse);
    if(test->kind==SC2_TECH_ACTION_TRAIN && !action->kill_on_finish) T_ASSERT(producer->inuse);
    fprintf(stderr,"sc2 retail economy %s %s %s: accepted=%d effect=%d\n",
            test->race,test->producer,action->raw_abilcmd,accepted,effect);
    sc2_retail_economy_clear_spawned(first);
    return effect;
}

static void sc2_retail_economy_run_family(sc2TechActionKind_t kind, cstring_t family,
                                          sc2RetailEconomyCase_t const cases[3]) {
    cstring_t path=getenv("SC2_ECONOMY_ACTION_MATRIX_PATH");
    T_ASSERT(path && *path);
    if(!path || !*path) return;
    FILE *out=sc2_retail_economy_open_report();
    T_ASSERT(out!=NULL);
    if(!out) return;
    for(uint32_t i=0;i<3;i++) {
        sc2TechAction_t const *action=sc2_retail_economy_find_action(cases[i].producer,
            kind,cases[i].output,cases[i].upgrade);
        T_ASSERT(action!=NULL);
        bool accepted=false;
        bool effect=action && sc2_retail_economy_run_product(&cases[i],&accepted);
        fprintf(out,"%s\t%s\t%s\t%s\t%s\t%s\n",family,cases[i].race,cases[i].producer,
                action ? action->raw_abilcmd : "unresolved",accepted ? "accepted" : "not_accepted",
                effect ? "effect_confirmed" : "failed_or_unresolved");
    }
    fclose(out);
}

TEST(sc2_retail_economy, dispatch_build_train_research_morph_and_harvest_all_races) {
    static sc2RetailEconomyCase_t const cases[5][3]={
        {{"Terran","SCV","Barracks","","SupplyDepot",SC2_TECH_ACTION_BUILD},{"Protoss","Probe","Pylon","","",SC2_TECH_ACTION_BUILD},{"Zerg","Drone","SpawningPool","","Hatchery",SC2_TECH_ACTION_BUILD}},
        {{"Terran","Barracks","Marine","","SupplyDepot",SC2_TECH_ACTION_TRAIN},{"Protoss","Gateway","Zealot","","Pylon",SC2_TECH_ACTION_TRAIN},{"Zerg","Larva","Zergling","","SpawningPool",SC2_TECH_ACTION_TRAIN}},
        {{"Terran","EngineeringBay","","TerranInfantryWeaponsLevel1","",SC2_TECH_ACTION_RESEARCH},{"Protoss","Forge","","ProtossGroundWeaponsLevel1","",SC2_TECH_ACTION_RESEARCH},{"Zerg","EvolutionChamber","","ZergMeleeWeaponsLevel1","Hatchery",SC2_TECH_ACTION_RESEARCH}},
        {{"Terran","SiegeTank","SiegeTankSieged","SiegeTech","",SC2_TECH_ACTION_MORPH},{"Protoss","WarpPrism","WarpPrismPhasing","","",SC2_TECH_ACTION_MORPH},{"Zerg","Zergling","Baneling","","BanelingNest",SC2_TECH_ACTION_MORPH}},
        {{"Terran","SCV","","","",SC2_TECH_ACTION_HARVEST},{"Protoss","Probe","","","",SC2_TECH_ACTION_HARVEST},{"Zerg","Drone","","","",SC2_TECH_ACTION_HARVEST}},
    };
    static cstring_t const names[5]={"Build","Train","Research","Morph","Harvest"};
    cstring_t path=getenv("SC2_ECONOMY_ACTION_MATRIX_PATH");
    T_ASSERT(path && *path);
    if(!path || !*path) return;
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,2);
    SC2_TechTreeReset();
    SC2_ProductionReset();
    SC2_HarvestReset();
    FILE *out=sc2_retail_economy_open_report(); T_ASSERT(out!=NULL);
    if(out) fclose(out);
    for(uint32_t i=0;i<5;i++) sc2_retail_economy_run_family((sc2TechActionKind_t)i,names[i],cases[i]);
    FILE *check=fopen(path,"r"); T_ASSERT(check!=NULL);
    if(check) {
        uint32_t rows=0; char line[512];
        while(fgets(line,sizeof(line),check)) rows++;
        fclose(check); T_ASSERT(rows>=16u);
    }
    sc2_retail_economy_clear_spawned(2);
    SC2_ProductionReset();
    SC2_HarvestReset();
    SC2_TechTreeReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_retail_economy, terran_supply_depot_unlocks_barracks_then_marine) {
    cstring_t const path=getenv("SC2_ECONOMY_ACTION_MATRIX_PATH");
    T_ASSERT(path && *path);
    if(!path || !*path) return;
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,2);
    SC2_TechTreeReset(); SC2_ProductionReset(); SC2_HarvestReset();
    uint32_t const first=globals.num_edicts, player=1;
    edict_t *worker=(edict_t *)SC2_GalaxyCreateUnit("SCV",(int)player,68.0f,68.0f,0.0f);
    T_ASSERT(worker!=NULL);
    T_ASSERT(SC2_EconomyCredit(player,10000.0f,10000.0f));
    T_ASSERT(SC2_EconomyChangeSupplyCap(player,200.0f));
    sc2TechAction_t const *depot_action=sc2_retail_economy_find_action("SCV",SC2_TECH_ACTION_BUILD,"SupplyDepot","");
    sc2TechAction_t const *barracks_action=sc2_retail_economy_find_action("SCV",SC2_TECH_ACTION_BUILD,"Barracks","");
    sc2TechAction_t const *marine_action=sc2_retail_economy_find_action("Barracks",SC2_TECH_ACTION_TRAIN,"Marine","");
    T_ASSERT(depot_action && barracks_action && marine_action);
    FILE *out=sc2_retail_economy_open_report();
    edict_t *depot=NULL,*barracks=NULL;
    if(worker && depot_action && barracks_action && marine_action) {
        T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,depot_action->ability_id,depot_action->command_index,true));
        T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,barracks_action->ability_id,barracks_action->command_index,true));
        T_ASSERT(!SC2_CommandEnabled(worker,barracks_action->raw_abilcmd,NULL));
        T_ASSERT(sc2_retail_economy_build_at(worker,depot_action,70.0f,68.0f));
        depot=sc2_retail_economy_wait_build(first,player,"SupplyDepot",2400u);
        T_ASSERT(depot && depot->construction_complete);
        T_ASSERT(SC2_CommandEnabled(worker,barracks_action->raw_abilcmd,NULL));
        if(depot && depot->construction_complete) {
            T_ASSERT(sc2_retail_economy_build_at(worker,barracks_action,76.0f,68.0f));
            barracks=sc2_retail_economy_wait_build(first,player,"Barracks",3000u);
            T_ASSERT(barracks && barracks->construction_complete);
        }
    }
    if(barracks && barracks->construction_complete && marine_action) {
        T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,marine_action->ability_id,marine_action->command_index,true));
        T_ASSERT(SC2_CommandEnabled(barracks,marine_action->raw_abilcmd,NULL));
        uint32_t const before=SC2_ProductionCountOutput(player,"Marine",SC2_TECH_COUNT_COMPLETE_ONLY);
        sc2_retail_economy_select_only(barracks);
        globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",marine_action->raw_abilcmd});
        T_ASSERT(barracks->production && barracks->production->count>0);
        SC2_RunFrame();
        uint32_t const started_at=sc2_test_time;
        uint32_t const duration=(uint32_t)(marine_action->duration*1000.0f);
        T_ASSERT(duration<=600000u);
        if(duration>1u) { sc2_test_time=started_at+duration-1u; SC2_RunFrame(); }
        T_EQ(SC2_ProductionCountOutput(player,"Marine",SC2_TECH_COUNT_COMPLETE_ONLY),before);
        sc2_test_time=started_at+(duration ? duration : 100u);
        SC2_RunFrame();
        for(uint32_t tick=0;tick<5u && SC2_ProductionCountOutput(player,"Marine",SC2_TECH_COUNT_COMPLETE_ONLY)==before;tick++) {
            sc2_test_time+=100u;
            SC2_RunFrame();
        }
        T_EQ(SC2_ProductionCountOutput(player,"Marine",SC2_TECH_COUNT_COMPLETE_ONLY),before+1u);
        T_ASSERT(sc2_retail_economy_find_spawned(first,player,"Marine")!=NULL);
        if(out) fprintf(out,"Chain\tTerran\tSCV\t%s -> %s -> %s\taccepted\tcompleted_and_unlocked\n",
                        depot_action->raw_abilcmd,barracks_action->raw_abilcmd,marine_action->raw_abilcmd);
    }
    if(out) fclose(out);
    sc2_retail_economy_clear_spawned(first);
    SC2_ProductionReset(); SC2_HarvestReset(); SC2_TechTreeReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_retail_economy, siege_tech_research_unlocks_siege_mode_morph) {
    cstring_t const path=getenv("SC2_ECONOMY_ACTION_MATRIX_PATH");
    T_ASSERT(path && *path);
    if(!path || !*path) return;
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,2);
    SC2_TechTreeReset(); SC2_ProductionReset(); SC2_HarvestReset();
    uint32_t const first=globals.num_edicts, player=1;
    edict_t *lab=(edict_t *)SC2_GalaxyCreateUnit("FactoryTechLab",(int)player,68.0f,68.0f,0.0f);
    edict_t *tank=(edict_t *)SC2_GalaxyCreateUnit("SiegeTank",(int)player,72.0f,68.0f,0.0f);
    T_ASSERT(lab && tank);
    T_ASSERT(SC2_EconomyCredit(player,10000.0f,10000.0f));
    T_ASSERT(SC2_EconomyChangeSupplyCap(player,200.0f));
    sc2TechAction_t const *research=sc2_retail_economy_find_action("FactoryTechLab",SC2_TECH_ACTION_RESEARCH,"","SiegeTech");
    sc2TechAction_t const *morph=sc2_retail_economy_find_action("SiegeTank",SC2_TECH_ACTION_MORPH,"SiegeTankSieged","");
    T_ASSERT(research && morph);
    if(lab && tank && research && morph) {
        T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,research->ability_id,research->command_index,true));
        T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,morph->ability_id,morph->command_index,true));
        T_ASSERT(!SC2_CommandEnabled(tank,morph->raw_abilcmd,NULL));
        float const minerals_before=sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS];
        float const vespene_before=sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE];
        sc2_retail_economy_select_only(lab);
        globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",research->raw_abilcmd});
        bool const research_accepted=lab->production && lab->production->count>0;
        T_ASSERT(research_accepted);
        SC2_RunFrame();
        uint32_t const research_ms=(uint32_t)(research->duration*1000.0f);
        T_ASSERT(research_ms<=600000u);
        sc2_test_time+=research_ms ? research_ms : 100u;
        SC2_RunFrame();
        bool const researched=SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_COMPLETE_ONLY)>0;
        T_ASSERT(researched);
        T_FEQ(minerals_before-sc2_players[player].properties[SC2_PLAYER_PROP_MINERALS],
              (research->value_mask&SC2_TECH_VALUE_MINERALS)?research->mineral_cost:0.0f,0.01f);
        T_FEQ(vespene_before-sc2_players[player].properties[SC2_PLAYER_PROP_VESPENE],
              (research->value_mask&SC2_TECH_VALUE_VESPENE)?research->vespene_cost:0.0f,0.01f);
        T_ASSERT(SC2_CommandEnabled(tank,morph->raw_abilcmd,NULL));
        sc2_retail_economy_select_only(tank);
        globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",morph->raw_abilcmd});
        bool const morph_accepted=tank->production && tank->production->count>0;
        T_ASSERT(morph_accepted);
        if(morph_accepted) {
            SC2_RunFrame();
            uint32_t const morph_ms=(uint32_t)(morph->duration*1000.0f);
            T_ASSERT(morph_ms<=600000u);
            sc2_test_time+=morph_ms ? morph_ms : 100u;
            SC2_RunFrame();
        }
        bool const morphed=!strcmp(tank->unit.type,"SiegeTankSieged");
        T_ASSERT(morphed);
        FILE *out=sc2_retail_economy_open_report();
        if(out) {
            fprintf(out,"ResearchMorph\tTerran\tFactoryTechLab+SiegeTank\t%s -> %s\t%s\t%s\n",
                research->raw_abilcmd,morph->raw_abilcmd,
                research_accepted&&morph_accepted?"accepted":"not_accepted",
                researched&&morphed?"SiegeTech_unlocked_then_sieged":researched?"research_only":"failed");
            fclose(out);
        }
    }
    sc2_retail_economy_clear_spawned(first);
    SC2_ProductionReset(); SC2_HarvestReset(); SC2_TechTreeReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_retail_economy, retail_gas_build_and_harvest_returns_vespene) {
    static struct { cstring_t race, worker, structure, depot; } const cases[]={
        {"Terran","SCV","Refinery","CommandCenter"},
        {"Protoss","Probe","Assimilator","Nexus"},
        {"Zerg","Drone","Extractor","Hatchery"}
    };
    cstring_t path=getenv("SC2_ECONOMY_ACTION_MATRIX_PATH");
    T_ASSERT(path && *path);
    if(!path || !*path) return;
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,2);
    SC2_TechTreeReset(); SC2_ProductionReset(); SC2_HarvestReset();
    FILE *out=sc2_retail_economy_open_report(); T_ASSERT(out!=NULL);
    for(uint32_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        uint32_t first=globals.num_edicts;
        edict_t *worker=(edict_t *)SC2_GalaxyCreateUnit(cases[i].worker,1,72.0f,70.0f,0.0f);
        edict_t *hall=(edict_t *)SC2_GalaxyCreateUnit(cases[i].depot,1,70.0f,74.0f,0.0f);
        edict_t *geyser=(edict_t *)SC2_GalaxyCreateUnit("VespeneGeyser",0,74.0f,70.0f,0.0f);
        T_ASSERT(worker && hall && geyser);
        if(!worker || !hall || !geyser) { sc2_retail_economy_clear_spawned(first); continue; }
        T_ASSERT(SC2_EconomyCredit(1,10000.0f,10000.0f));
        T_ASSERT(SC2_EconomyChangeSupplyCap(1,200.0f));
        float const initial_gas=geyser->unit.resources;
        sc2TechAction_t const *build=sc2_retail_economy_find_action(cases[i].worker,
            SC2_TECH_ACTION_BUILD,cases[i].structure,"");
        sc2TechAction_t const *harvest=sc2_retail_economy_find_action(cases[i].worker,
            SC2_TECH_ACTION_HARVEST,"","");
        T_ASSERT(build && harvest);
        if(build && harvest) {
            sc2TechUnitEconomy_t structure_data;
            bool built_on_geyser=false;
            T_ASSERT(SC2_MapUnitEconomy(cases[i].structure,&structure_data));
            T_ASSERT(structure_data.built_on_present && structure_data.built_on_count>0);
            for(uint32_t n=0;n<structure_data.built_on_count;n++)
                if(!strcmp(structure_data.built_on[n],"VespeneGeyser")) built_on_geyser=true;
            T_ASSERT(built_on_geyser);
            T_ASSERT(SC2_TechTreeSetAbilityAllowed(1,build->ability_id,build->command_index,true));
            sc2_retail_economy_select_only(worker);
            globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",build->raw_abilcmd});
            T_ASSERT(SC2_PendingAction(&sc2_edicts[0],NULL)==build);
            edict_t *wrong_target=(edict_t *)SC2_GalaxyCreateUnit("Marine",0,90.0f,90.0f,0.0f);
            T_ASSERT(wrong_target!=NULL);
            float const before_invalid=sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS];
            globals.ClientCommand(&sc2_edicts[0],3,(cstring_t[]){"point","90","90"});
            T_ASSERT(!worker->production || worker->production->count==0);
            T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS],before_invalid,0.01f);
            globals.ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",build->raw_abilcmd});
            T_ASSERT(SC2_PendingAction(&sc2_edicts[0],NULL)==build);
            globals.ClientCommand(&sc2_edicts[0],3,(cstring_t[]){"point","74","70"});
            SC2_RunFrame();
            uint32_t const duration=(uint32_t)(build->duration*1000.0f);
            T_ASSERT(duration<=600000u);
            if(duration>1u) { sc2_test_time+=duration-1u; SC2_RunFrame(); }
            sc2_test_time+=duration ? 1u : 100u;
            SC2_RunFrame();
            edict_t *extractor=NULL;
            for(uint32_t n=first;n<globals.num_edicts;n++)
                if(sc2_edicts[n].inuse && sc2_edicts[n].s.player==1 &&
                   !strcmp(sc2_edicts[n].unit.type,cases[i].structure)) extractor=&sc2_edicts[n];
            T_ASSERT(extractor!=NULL);
            bool preserved=extractor && extractor->unit.resources>0.0f;
            T_ASSERT(preserved);
            if(extractor) T_FEQ(extractor->unit.resources,initial_gas,0.01f);
            if(extractor) {
                edict_t *harvester=(edict_t *)SC2_GalaxyCreateUnit(cases[i].worker,1,72.0f,70.0f,0.0f);
                T_ASSERT(harvester!=NULL);
                if(!harvester) { sc2_retail_economy_clear_spawned(first); continue; }
                float const before=sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE];
                T_ASSERT(SC2_TechTreeSetAbilityAllowed(1,harvest->ability_id,harvest->command_index,true));
                bool const accepted=sc2_retail_economy_issue(harvester,harvest,extractor,"Harvest");
                T_ASSERT(accepted);
                for(uint32_t tick=0;tick<1200;tick++) { sc2_test_time+=100u; SC2_RunFrame(); }
                bool const deposited=sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE]>before;
                bool const consumed=extractor->unit.resources<initial_gas;
                T_ASSERT(deposited); T_ASSERT(consumed);
                float const expected=initial_gas-extractor->unit.resources-harvester->harvest.carried;
                T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE]-before,expected,0.01f);
                bool const effect=accepted && deposited && consumed;
                if(out) fprintf(out,"Gas\t%s\t%s\t%s + %s\t%s\t%s\n",cases[i].race,cases[i].worker,
                    build->raw_abilcmd,harvest->raw_abilcmd,accepted?"accepted":"not_accepted",
                    effect?"gas_deposited":"no_confirmed_effect");
            }
        }
        sc2_retail_economy_clear_spawned(first);
    }
    if(out) fclose(out);
    SC2_ProductionReset(); SC2_HarvestReset(); SC2_TechTreeReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_retail_economy, upgrade_count_tracks_research_queue_and_show_owner_scope) {
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,2);
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog(); SC2_ProductionReset(); SC2_HarvestReset();
    uint32_t const first=globals.num_edicts, player=1, other_player=2;
    edict_t *lab=(edict_t *)SC2_GalaxyCreateUnit("FactoryTechLab",(int)player,68.0f,68.0f,0.0f);
    edict_t *other_lab=(edict_t *)SC2_GalaxyCreateUnit("FactoryTechLab",(int)other_player,80.0f,68.0f,0.0f);
    sc2TechAction_t const *research=sc2_retail_economy_find_action("FactoryTechLab",SC2_TECH_ACTION_RESEARCH,"","SiegeTech");
    T_ASSERT(lab && other_lab && research);
    T_ASSERT(SC2_EconomyCredit(player,10000.0f,10000.0f));
    if(lab && other_lab && research) {
        T_ASSERT(research->value_mask&SC2_TECH_VALUE_SHOW_REQUIREMENT);
        T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,research->ability_id,research->command_index,true));
        T_ASSERT(SC2_TechTreeSetAbilityAllowed(other_player,research->ability_id,research->command_index,true));
        T_ASSERT(SC2_TechTreeActionVisibleForProducer(lab,research));
        T_ASSERT(SC2_TechTreeActionVisibleForProducer(other_lab,research));
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_ONLY),0);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_ONLY),0);
        T_EQ(SC2_TechTreeUpgradeCount(other_player,"SiegeTech",SC2_TECH_COUNT_QUEUED_OR_BETTER),0);

        T_ASSERT(SC2_ProductionEnqueue(lab,research,NULL,UINT32_MAX));
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_ONLY),1);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_ONLY),0);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_OR_BETTER),1);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER),0);
        T_ASSERT(!SC2_TechTreeActionVisibleForProducer(lab,research));
        T_ASSERT(SC2_TechTreeActionVisibleForProducer(other_lab,research));
        T_ASSERT(!SC2_TechTreeActionAllowsForProducer(lab,research));
        SC2_ProductionCancel(lab,true);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_OR_BETTER),0);
        T_ASSERT(SC2_TechTreeActionVisibleForProducer(lab,research));

        T_ASSERT(SC2_ProductionEnqueue(lab,research,NULL,UINT32_MAX));
        SC2_ProductionTick();
        T_ASSERT(lab->production && lab->production->items[lab->production->head].active);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_ONLY),0);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_ONLY),1);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_OR_BETTER),1);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER),1);
        T_ASSERT(!SC2_TechTreeActionVisibleForProducer(lab,research));
        T_ASSERT(SC2_TechTreeActionVisibleForProducer(other_lab,research));
        uint32_t const started=lab->production->items[lab->production->head].started_at;
        uint32_t const duration=(uint32_t)(research->duration*1000.0f);
        T_ASSERT(duration>0 && duration<=600000u);
        sc2_test_time=started+duration-1; SC2_ProductionTick();
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_COMPLETE_ONLY),0);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_ONLY),1);
        sc2_test_time=started+duration; SC2_ProductionTick();
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_COMPLETE_ONLY),1);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_ONLY),0);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_ONLY),0);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_QUEUED_OR_BETTER),1);
        T_EQ(SC2_TechTreeUpgradeCount(player,"SiegeTech",SC2_TECH_COUNT_IN_PROGRESS_OR_BETTER),1);
        T_EQ(SC2_TechTreeUpgradeCount(other_player,"SiegeTech",SC2_TECH_COUNT_COMPLETE_ONLY),0);
        T_ASSERT(!SC2_TechTreeActionVisibleForProducer(lab,research));
        T_ASSERT(SC2_TechTreeActionVisibleForProducer(other_lab,research));
    }
    sc2_retail_economy_clear_spawned(first);
    SC2_ProductionReset(); SC2_HarvestReset(); SC2_TechTreeReset();
    sc2_unit_action_end_frame_world(&saved);
}
