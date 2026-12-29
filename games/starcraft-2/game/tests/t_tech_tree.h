/* Catalog-facing tech and command checks use the same production map and order handlers as game.dll. */
static sc2TechDefaultDecision_t sc2_control_test_default_query(uint32_t player,cstring_t ability,int32_t command) {
    (void)player;
    if (!strcmp(ability,"FixtureAllowed") && command==1) return SC2_TECH_DEFAULT_ALLOWED;
    if (!strcmp(ability,"FixtureRestricted") && command==2) return SC2_TECH_DEFAULT_RESTRICTED;
    return SC2_TECH_DEFAULT_UNKNOWN;
}
static bool sc2_control_test_upgrade_max(cstring_t id,uint32_t *max_level) {
    if (!id || !max_level) return false;
    if (!strcmp(id,"CappedUpgrade")) { *max_level=2; return true; }
    if (!strcmp(id,"MissingUpgrade")) return false;
    return false;
}
TEST(sc2_control, campaign_upgrade_grants_saturate_at_catalog_max) {
    SC2_TechTreeReset();
    SC2_TechTreeBindUpgradeMaxQuery(sc2_control_test_upgrade_max);
    T_ASSERT(SC2_TechTreeUpgradeGrantLevels(1,"CappedUpgrade",1));
    T_EQ(SC2_TechTreeUpgradeCount(1,"CappedUpgrade",SC2_TECH_COUNT_COMPLETE_ONLY),1);
    T_ASSERT(SC2_TechTreeUpgradeGrantLevels(1,"CappedUpgrade",3));
    T_EQ(SC2_TechTreeUpgradeCount(1,"CappedUpgrade",SC2_TECH_COUNT_COMPLETE_ONLY),2);
    T_ASSERT(SC2_TechTreeUpgradeGrantLevels(1,"CappedUpgrade",1));
    T_EQ(SC2_TechTreeUpgradeCount(1,"CappedUpgrade",SC2_TECH_COUNT_COMPLETE_ONLY),2);
    T_ASSERT(!SC2_TechTreeUpgradeGrantLevels(1,"MissingUpgrade",1));
    T_ASSERT(!SC2_TechTreeUpgradeAddLevel(1,"CappedUpgrade",2));
    T_EQ(SC2_TechTreeUpgradeCount(1,"CappedUpgrade",SC2_TECH_COUNT_COMPLETE_ONLY),2);
    SC2_TechTreeReset();
    SC2_TechTreeBindCatalog();
}
TEST(sc2_control, techtree_default_callback_and_explicit_override) {
    SC2_TechTreeReset();
    SC2_TechTreeBindDefaultQuery(sc2_control_test_default_query);
    T_ASSERT(SC2_TechTreeRestrictionsEnabled(3));
    T_ASSERT(SC2_TechTreeAbilityIsAllowed(3,"FixtureAllowed",1));
    T_ASSERT(!SC2_TechTreeAbilityIsAllowed(3,"FixtureRestricted",2));
    T_ASSERT(!SC2_TechTreeAbilityIsAllowed(3,"FixtureUnknown",3));
    T_ASSERT(SC2_TechTreeSetRestrictionsEnabled(3,false));
    T_ASSERT(SC2_TechTreeAbilityIsAllowed(3,"FixtureRestricted",2));
    T_ASSERT(SC2_TechTreeSetAbilityAllowed(3,"FixtureRestricted",2,false));
    T_ASSERT(!SC2_TechTreeAbilityIsAllowed(3,"FixtureRestricted",2));
    T_ASSERT(SC2_TechTreeSetAbilityAllowed(3,"FixtureRestricted",2,true));
    T_ASSERT(SC2_TechTreeAbilityIsAllowed(3,"FixtureRestricted",2));
    SC2_TechTreeReset();
    SC2_TechTreeBindCatalog();
}

TEST(sc2_control, structure_card_and_existing_command_dispatch) {
    struct game_import saved=gi;
    struct game_export saved_globals=globals;
    struct client_s saved_client=sc2_clients[0];
    edict_t saved_edicts[2]={sc2_edicts[0],sc2_edicts[1]};
    sc2Level_t saved_level=sc2_level;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,
        .mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    T_ASSERT(SC2_MapLoad("Maps/Test/Tiny.SC2Map"));

    sc2MapObject_t structure={0},marine={0};
    T_ASSERT(SC2_MapResolveUnit("SupplyDepot",&structure));
    T_ASSERT(SC2_MapResolveUnit("Marine",&marine));
    sc2UnitPresentation_t depot_ui={0},marine_ui={0};
    T_ASSERT(SC2_MapUnitPresentation("SupplyDepot",&depot_ui));
    T_ASSERT(SC2_MapUnitPresentation("Marine",&marine_ui));
    T_ASSERT(structure.unit_flags&SC2_UNIT_FLAG_STRUCTURE);
    sc2CardButton_t const *stop_card=NULL;
    for (uint32_t slot=0;slot<SC2_COMMAND_SLOTS;slot++)
        if (!strcmp(marine_ui.cards[slot].abilcmd,"stop,Stop")) stop_card=&marine_ui.cards[slot];
    T_ASSERT(stop_card!=NULL);

    globals.edicts=sc2_edicts; globals.max_clients=1; globals.num_edicts=2;
    sc2_edicts[0]=(edict_t){.inuse=true,.client=&sc2_clients[0]};
    sc2_clients[0].ps.number=1;
    sc2_edicts[1]=(edict_t){.inuse=true,.selected=1u<<1,.s={.number=1,.player=1}};
    SC2_UnitInit(&sc2_edicts[1],&marine);
    sc2OrderKind_t stop_kind=SC2_ORDER_NONE;
    T_ASSERT(stop_card && SC2_CommandEnabled(&sc2_edicts[1],stop_card->abilcmd,&stop_kind));
    sc2_edicts[1].move.moving=true;
    SC2_ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button",stop_card ? stop_card->abilcmd : "stop,Stop"});
    T_EQ(sc2_edicts[1].order.kind,stop_kind);
    T_ASSERT(!sc2_edicts[1].move.moving);

    SC2_MapShutdown(); sc2_level=saved_level; globals=saved_globals; gi=saved;
    sc2_clients[0]=saved_client; memcpy(sc2_edicts,saved_edicts,sizeof(saved_edicts));
}

/* Retail catalog run writes an observable command-gate inventory. */
typedef struct {
    bool resolved, presented;
    uint32_t cards, commands, links, supported, enabled, issued, rejected;
} sc2TechTreeBuildingResult_t;
static bool sc2_tech_tree_parse_building_row(char *row, char race[24], char id[96]) {
    return sscanf(row,"%23[^|]|%95[^\r\n]",race,id)==2;
}
static sc2TechTreeBuildingResult_t sc2_tech_tree_scan_building(cstring_t id, edict_t *actor,
                                                               edict_t *client) {
    sc2TechTreeBuildingResult_t result={0};
    sc2MapObject_t object={0}; sc2UnitPresentation_t presentation={0};
    result.resolved=SC2_MapResolveUnit(id,&object);
    result.presented=result.resolved&&SC2_MapUnitPresentation(id,&presentation);
    if(!result.resolved)return result;
    *actor=(edict_t){.inuse=true,.selected=1u<<1,.s={.number=(uint32_t)(actor-sc2_edicts),.player=1}};
    SC2_UnitInit(actor,&object);
    if(!result.presented)return result;
    for(uint32_t slot=0;slot<SC2_COMMAND_SLOTS;slot++) {
        sc2CardButton_t const *button=&presentation.cards[slot];
        if(!button->face[0])continue;
        result.cards++;
        if(!button->abilcmd[0])continue;
        result.commands++;
        char ability[64],command[64];
        bool parsed=sscanf(button->abilcmd,"%63[^,],%63s",ability,command)==2;
        bool registered=false;
        if(parsed)for(uint32_t a=0;a<actor->unit.abil_n;a++)
            if(!strcmp(actor->unit.abils[a].link,ability))registered=true;
        bool enabled=parsed&&SC2_CommandEnabled(actor,button->abilcmd,NULL);
        result.links+=registered;
        result.supported+=parsed&&SC2_CommandSupported(actor,ability,command);
        result.enabled+=enabled;
        actor->order.kind=SC2_ORDER_NONE; sc2_clients[0].pending_order=SC2_ORDER_NONE;
        if(parsed)SC2_CommandButton(client,button->abilcmd);
        bool issued=sc2_clients[0].pending_order!=SC2_ORDER_NONE||actor->order.kind!=SC2_ORDER_NONE;
        T_ASSERT(issued==enabled);
        result.issued+=issued; result.rejected+=!issued;
    }
    return result;
}
static void sc2_tech_tree_write_building(FILE *out, cstring_t race, cstring_t id,
                                          sc2TechTreeBuildingResult_t const *result) {
    cstring_t status=!result->resolved?"resolve_failed":!result->presented?"presentation_failed":
        !result->cards?"no_card":!result->commands?"cards_without_command":
        result->issued?"command_accepted":"commands_rejected";
    fprintf(out,"Liberty 5-layer,%s,%s,%s,%s,%u,%u,%u,%u,%u,%u,%u,%s\n",race,id,
        result->resolved?"yes":"no",result->presented?"yes":"no",result->cards,result->commands,
        result->links,result->supported,result->enabled,result->issued,result->rejected,status);
}
TEST(sc2_tech_tree_retail, structure_card_dispatch_audit) {
    cstring_t input_path=getenv("SC2_TECH_TREE_BUILDINGS_PATH");
    cstring_t output_path=getenv("SC2_TECH_TREE_RUNTIME_CSV_PATH");
    T_ASSERT(input_path && output_path);
    if (!input_path || !output_path) return;
    FILE *input=fopen(input_path,"r"), *output=fopen(output_path,"w");
    T_ASSERT(input && output);
    if (!input || !output) { if(input)fclose(input); if(output)fclose(output); return; }
    struct game_import old_gi=gi; struct game_export old_globals=globals;
    struct client_s old_client=sc2_clients[0]; edict_t old_edicts[2]={sc2_edicts[0],sc2_edicts[1]}; sc2Level_t old_level=sc2_level;
    globals.edicts=sc2_edicts; globals.max_clients=1; globals.num_edicts=2;
    sc2_edicts[0]=(edict_t){.inuse=true,.client=&sc2_clients[0]}; sc2_clients[0].ps.number=1;
    fprintf(output,"profile,race,building_id,resolved,presentation,cards,commands,registered,supported,enabled,accepted,rejected,status\n");
    char row[512],race[24],id[96];
    uint32_t expected[3]={0},race_count[3]={0},count=0,resolved=0,presentations=0,card_count=0,accepted=0,rejected=0;
    bool have_expected=false;
    while(fgets(row,sizeof(row),input)) {
        if(row[0]=='#') { if(sscanf(row,"#counts|%u|%u|%u",&expected[0],&expected[1],&expected[2])==3)have_expected=true; continue; }
        if(!sc2_tech_tree_parse_building_row(row,race,id)){T_ASSERT(false);continue;}
        int ri=!strcmp(race,"Terran")?0:!strcmp(race,"Protoss")?1:!strcmp(race,"Zerg")?2:-1;
        T_ASSERT(ri>=0); if(ri<0)continue; count++; race_count[ri]++;
        sc2TechTreeBuildingResult_t result=sc2_tech_tree_scan_building(id,&sc2_edicts[1],&sc2_edicts[0]);
        resolved+=result.resolved; presentations+=result.presented;
        card_count+=result.cards; accepted+=result.issued; rejected+=result.rejected;
        sc2_tech_tree_write_building(output,race,id,&result);
    }
    fclose(input); fclose(output);
    T_ASSERT(have_expected); T_EQ(race_count[0],expected[0]); T_EQ(race_count[1],expected[1]); T_EQ(race_count[2],expected[2]);
    T_EQ(count,expected[0]+expected[1]+expected[2]);
    T_EQ(resolved,count); T_EQ(presentations,count);
    fprintf(stderr,"sc2_tech_tree: structures=%u resolved=%u/%u presentations=%u cards=%u accepted=%u rejected=%u; build/train/morph/research effects not exercised\n",count,resolved,count,presentations,card_count,accepted,rejected);
    sc2_level=old_level; globals=old_globals; gi=old_gi;
    sc2_clients[0]=old_client; memcpy(sc2_edicts,old_edicts,sizeof(old_edicts));
}

static uint32_t sc2_tech_tree_test_clock=1000;
static uint32_t sc2_tech_tree_test_time(void) { return sc2_tech_tree_test_clock; }
static void sc2_tech_tree_test_link(edict_t *ent) { (void)ent; }
TEST(sc2_tech_tree_retail, defensive_turret_fires) {
    uint32_t const old_clock=sc2_tech_tree_test_clock;
    struct game_import old_gi=gi; struct game_export old_globals=globals;
    sc2Level_t old_level=sc2_level; edict_t old_edicts[3]={sc2_edicts[0],sc2_edicts[1],sc2_edicts[2]};
    struct client_s old_client=sc2_clients[0];
    sc2MapObject_t turret={0},target_object={0};
    T_ASSERT(SC2_MapResolveUnit("PhotonCannon",&turret));
    T_ASSERT(SC2_MapResolveUnit("Marine",&target_object));
    globals.edicts=sc2_edicts; globals.max_clients=1; globals.num_edicts=3;
    sc2_edicts[0]=(edict_t){.inuse=true,.client=&sc2_clients[0]}; sc2_clients[0].ps.number=1;
    sc2_edicts[1]=(edict_t){.inuse=true,.selected=1u<<1,.s={.number=1,.player=1,.origin2={0,0}}};
    sc2_edicts[2]=(edict_t){.inuse=true,.s={.number=2,.player=2,.origin2={1,0}}};
    SC2_UnitInit(&sc2_edicts[1],&turret); SC2_UnitInit(&sc2_edicts[2],&target_object);
    SC2_CombatReset();
    gi.GetTime=sc2_tech_tree_test_time; gi.LinkEntity=sc2_tech_tree_test_link;
    T_ASSERT(SC2_CommandEnabled(&sc2_edicts[1],"attack,Execute",NULL));
    SC2_ClientCommand(&sc2_edicts[0],2,(cstring_t[]){"button","attack,Execute"});
    T_EQ(sc2_clients[0].pending_order,SC2_ORDER_ATTACK);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    T_EQ(sc2_edicts[1].order.kind,SC2_ORDER_ATTACK);
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("PhotonCannon",&combat));
    float speed=0.0f;
    for (uint32_t i=0;i<combat.effect_count;i++) if (combat.effects[i].kind==SC2_COMBAT_LAUNCH_MISSILE)
        speed=MAX(speed,combat.effects[i].speed);
    T_FEQ(speed,18.0f,0.001f);
    float before=sc2_edicts[2].unit.vitals[0].value;
    SC2_RunOrders(&sc2_edicts[1]);
    T_FEQ(sc2_edicts[2].unit.vitals[0].value,before,0.001f);
    sc2_tech_tree_test_clock=1054; SC2_RunFrame();
    T_FEQ(sc2_edicts[2].unit.vitals[0].value,before,0.001f);
    sc2_tech_tree_test_clock=1055; SC2_RunFrame();
    T_FEQ(sc2_edicts[2].unit.vitals[0].value,25.0f,0.001f);
    fprintf(stderr,"sc2_tech_tree: PhotonCannon speed %.1f impact 1000+55ms reduced Marine life %.2f -> %.2f\n",speed,before,sc2_edicts[2].unit.vitals[0].value);
    SC2_CombatReset(); sc2_tech_tree_test_clock=old_clock;
    sc2_level=old_level; globals=old_globals; gi=old_gi; sc2_clients[0]=old_client; memcpy(sc2_edicts,old_edicts,sizeof(old_edicts));
}
