static bool sc2_retail_hud_screen_position(sc2CardButton_t const *card,uint32_t *position) {
    if (!card || !position) return false;
    if (!card->row_present || !card->column_present) {
        *position=card->index;
        return *position<SC2_COMMAND_SLOTS;
    }
    if (card->row>=3u || card->column>=5u) return false;
    *position=card->row*5u+card->column;
    return *position<SC2_COMMAND_SLOTS;
}

static bool sc2_retail_hud_render_card(edict_t *client,edict_t const *unit,
                                        sc2CardButton_t const *card,
                                        sc2BaseFrame_t frames[2]) {
    static char button_name[32];
    uint32_t position=0;
    if (!sc2_retail_hud_screen_position(card,&position)) return false;
    *frames=(sc2BaseFrame_t){.number=0,.sc2_type=SC2_FRAMETYPE_COMMAND_PANEL,
                             .parent_index=UINT32_MAX};
    frames[1]=(sc2BaseFrame_t){.number=1,.sc2_type=SC2_FRAMETYPE_COMMAND_BUTTON,
                               .parent_index=0};
    snprintf(button_name,sizeof(button_name),"CommandButton%02u",position);
    frames[1].name=button_name;
    SC2_HUD_PrepareCommandPanel(frames,2,frames,client,unit);
    return true;
}

static void sc2_retail_hud_click_index(edict_t *client,uint32_t index) {
    char argument[16];
    snprintf(argument,sizeof(argument),"%u",index);
    SC2_ClientCommand(client,2,(cstring_t[]){"cardbutton",argument});
}

TEST(sc2_retail_hud, named_scv_build_card_dispatches_real_build) {
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,2);
    uint32_t const first=globals.num_edicts,player=1;
    SC2_TechTreeReset(); SC2_ProductionReset(); SC2_HarvestReset();
    T_ASSERT(SC2_EconomyCredit(player,10000.0f,10000.0f));
    T_ASSERT(SC2_EconomyChangeSupplyCap(player,200.0f));
    edict_t *depot=(edict_t *)SC2_GalaxyCreateUnit("SupplyDepot",(int)player,60.0f,60.0f,0.0f);
    edict_t *worker=(edict_t *)SC2_GalaxyCreateUnit("SCV",(int)player,68.0f,68.0f,0.0f);
    T_ASSERT(depot!=NULL && worker!=NULL);
    if (!depot || !worker) goto cleanup;
    for (uint32_t i=globals.max_clients;i<globals.num_edicts;i++) sc2_edicts[i].selected&=~(1u<<player);
    worker->selected=1u<<player;
    sc2_clients[0].ps.number=player;

    uint32_t default_count=0;
    T_EQ(SC2_MapUnitCardEntries("SCV","",NULL,0,&default_count),SC2_TECH_LOOKUP_FOUND);
    sc2CardButton_t *default_cards=default_count ? calloc(default_count,sizeof(*default_cards)) : NULL;
    T_ASSERT(default_cards!=NULL);
    if (!default_cards) goto cleanup;
    T_EQ(SC2_MapUnitCardEntries("SCV","",default_cards,default_count,&default_count),SC2_TECH_LOOKUP_FOUND);
    sc2CardButton_t const *build_menu=NULL;
    for (uint32_t i=0;i<default_count;i++) if (default_cards[i].submenu[0]) {
        build_menu=&default_cards[i];
        break;
    }
    T_ASSERT(build_menu!=NULL);
    if (!build_menu) { free(default_cards); goto cleanup; }
    sc2CardButton_t selected_menu=*build_menu;
    free(default_cards);
    build_menu=&selected_menu;
    sc2BaseFrame_t frames[2];
    T_ASSERT(sc2_retail_hud_render_card(&sc2_edicts[0],worker,build_menu,frames));
    T_EQ(frames[1].type,FT_COMMANDBUTTON);
    T_ASSERT(frames[1].onclick!=NULL);
    sc2_retail_hud_click_index(&sc2_edicts[0],build_menu->index);
    T_ASSERT(!strcmp(sc2_clients[0].command_card,build_menu->submenu));

    uint32_t build_count=0;
    T_EQ(SC2_MapUnitCardEntries("SCV",build_menu->submenu,NULL,0,&build_count),SC2_TECH_LOOKUP_FOUND);
    sc2CardButton_t *build_cards=build_count ? calloc(build_count,sizeof(*build_cards)) : NULL;
    T_ASSERT(build_cards!=NULL);
    if (!build_cards) goto cleanup;
    T_EQ(SC2_MapUnitCardEntries("SCV",build_menu->submenu,build_cards,build_count,&build_count),SC2_TECH_LOOKUP_FOUND);
    sc2CardButton_t const *barracks_button=NULL;
    for (uint32_t i=0;i<build_count;i++)
        if (!strcmp(build_cards[i].abilcmd,"TerranBuild,Build4")) barracks_button=&build_cards[i];
    T_ASSERT(barracks_button!=NULL);
    if (!barracks_button) { free(build_cards); goto cleanup; }
    sc2CardButton_t selected_barracks=*barracks_button;
    free(build_cards);
    barracks_button=&selected_barracks;
    sc2TechAction_t const *action=NULL;
    T_EQ(SC2_MapTechActionByAbilCmd("SCV","TerranBuild","Build4",&action),SC2_TECH_LOOKUP_FOUND);
    T_ASSERT(action!=NULL);
    T_ASSERT(action && SC2_TechTreeSetAbilityAllowed(player,action->ability_id,action->command_index,true));
    T_ASSERT(sc2_retail_hud_render_card(&sc2_edicts[0],worker,barracks_button,frames));
    T_EQ(frames[1].type,FT_COMMANDBUTTON);
    T_ASSERT(frames[1].onclick!=NULL);
    sc2_retail_hud_click_index(&sc2_edicts[0],barracks_button->index);
    T_ASSERT(SC2_PendingAction(&sc2_edicts[0],NULL)==action);
    SC2_ClientCommand(&sc2_edicts[0],3,(cstring_t[]){"point","72","68"});
    T_ASSERT(worker->production && worker->production->count==1);

cleanup:
    if (worker) SC2_ProductionCancel(worker,true);
    for (uint32_t i=first;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse) {
        SC2_ProductionCancel(&sc2_edicts[i],true);
        SC2_HarvestEntityRemoved(&sc2_edicts[i]);
        SC2_UnitRemove(&sc2_edicts[i]);
    }
    SC2_TechTreeReset(); SC2_ProductionReset(); SC2_HarvestReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_retail_hud, show_requirement_hides_queued_research_button) {
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,2);
    uint32_t const first=globals.num_edicts,player=1;
    SC2_TechTreeReset(); SC2_ProductionReset();
    T_ASSERT(SC2_EconomyCredit(player,10000.0f,10000.0f));
    T_ASSERT(SC2_EconomyChangeSupplyCap(player,200.0f));
    edict_t *lab=(edict_t *)SC2_GalaxyCreateUnit("FactoryTechLab",(int)player,68.0f,68.0f,0.0f);
    T_ASSERT(lab!=NULL);
    if (!lab) goto cleanup;
    lab->selected=1u<<player; sc2_clients[0].ps.number=player;
    sc2TechAction_t const *action=NULL;
    T_EQ(SC2_MapTechActionByAbilCmd("FactoryTechLab","FactoryTechLabResearch","Research3",&action),
         SC2_TECH_LOOKUP_FOUND);
    T_ASSERT(action!=NULL);
    T_ASSERT(action && (action->value_mask&SC2_TECH_VALUE_SHOW_REQUIREMENT));
    if (!action) goto cleanup;
    T_ASSERT(SC2_TechTreeSetAbilityAllowed(player,action->ability_id,action->command_index,true));
    uint32_t card_count=0;
    T_EQ(SC2_MapUnitCardEntries("FactoryTechLab","",NULL,0,&card_count),SC2_TECH_LOOKUP_FOUND);
    sc2CardButton_t *cards=card_count ? calloc(card_count,sizeof(*cards)) : NULL;
    T_ASSERT(cards!=NULL);
    if (!cards) goto cleanup;
    T_EQ(SC2_MapUnitCardEntries("FactoryTechLab","",cards,card_count,&card_count),SC2_TECH_LOOKUP_FOUND);
    sc2CardButton_t const *button=NULL;
    for (uint32_t i=0;i<card_count;i++)
        if (!strcmp(cards[i].abilcmd,action->raw_abilcmd)) button=&cards[i];
    T_ASSERT(button!=NULL);
    if (!button) { free(cards); goto cleanup; }
    sc2CardButton_t selected_button=*button;
    free(cards);
    button=&selected_button;
    T_ASSERT(SC2_TechTreeActionVisibleForProducer(lab,action));
    sc2BaseFrame_t frames[2];
    T_ASSERT(sc2_retail_hud_render_card(&sc2_edicts[0],lab,button,frames));
    T_EQ(frames[1].type,FT_COMMANDBUTTON);
    T_ASSERT(frames[1].onclick!=NULL);
    sc2_retail_hud_click_index(&sc2_edicts[0],button->index);
    T_ASSERT(lab->production && lab->production->count==1);
    T_ASSERT(!SC2_TechTreeActionVisibleForProducer(lab,action));
    T_ASSERT(sc2_retail_hud_render_card(&sc2_edicts[0],lab,button,frames));
    T_EQ(frames[1].type,FT_FRAME);
    T_ASSERT(frames[1].onclick==NULL);

cleanup:
    if (lab) SC2_ProductionCancel(lab,true);
    for (uint32_t i=first;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse) {
        SC2_ProductionCancel(&sc2_edicts[i],true);
        SC2_HarvestEntityRemoved(&sc2_edicts[i]);
        SC2_UnitRemove(&sc2_edicts[i]);
    }
    SC2_TechTreeReset(); SC2_ProductionReset();
    sc2_unit_action_end_frame_world(&saved);
}
