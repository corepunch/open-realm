TEST(sc2_production, enqueue_reserves_and_cancel_refunds_atomically) {
    edict_t const saved_unit=sc2_edicts[1];
    sc2PlayerState_t const saved_player=sc2_players[1];
    uint32_t const saved_num=globals.num_edicts, saved_max=globals.max_clients;
    edict_t *const saved_edicts=globals.edicts;
    sc2TechAction_t action={.producer_id="FixtureProducer",.ability_id="FixtureTrain",
        .kind=SC2_TECH_ACTION_TRAIN,
        .value_mask=SC2_TECH_VALUE_MINERALS|SC2_TECH_VALUE_VESPENE|SC2_TECH_VALUE_SUPPLY_REQUIRED|
          SC2_TECH_VALUE_DURATION|SC2_TECH_VALUE_QUEUE_CAPACITY|SC2_TECH_VALUE_REFUND_MINERALS|
          SC2_TECH_VALUE_REFUND_VESPENE,
        .mineral_cost=25,.vespene_cost=10,.supply_required=2,.duration=5,.queue_capacity=1,
        .refund_minerals=1,.refund_vespene=1};
    memset(&sc2_edicts[1],0,sizeof(sc2_edicts[1]));
    memset(&sc2_players[1],0,sizeof(sc2_players[1]));
    globals.edicts=sc2_edicts; globals.num_edicts=2; globals.max_clients=1;
    sc2_edicts[1].inuse=true; sc2_edicts[1].s.number=1; sc2_edicts[1].s.player=1;
    sc2_edicts[1].unit=(sc2UnitState_t){.initialized=true,.states=1u<<SC2_UNIT_SELECTABLE,
        .vitals={{100,100,0}},.abil_n=1};
    strlcpy(sc2_edicts[1].unit.type,"FixtureProducer",sizeof(sc2_edicts[1].unit.type));
    strlcpy(sc2_edicts[1].unit.abils[0].link,"FixtureTrain",sizeof(sc2_edicts[1].unit.abils[0].link));
    sc2_edicts[1].construction_complete=true;
    sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS]=100;
    sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE]=50;
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=3;
    SC2_TechTreeSetRestrictionsEnabled(1,false);
    T_ASSERT(SC2_ProductionCanEnqueue(&sc2_edicts[1],&action));
    T_ASSERT(SC2_ProductionEnqueue(&sc2_edicts[1],&action,NULL,UINT32_MAX));
    T_EQ(sc2_edicts[1].production->count,1);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS],75,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE],40,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],2,0.001f);
    T_ASSERT(!SC2_ProductionCanEnqueue(&sc2_edicts[1],&action));
    SC2_ProductionCancel(&sc2_edicts[1],true);
    T_ASSERT(sc2_edicts[1].production==NULL);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS],100,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE],50,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],0,0.001f);
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
    sc2_edicts[1]=saved_unit; sc2_players[1]=saved_player;
    globals.edicts=saved_edicts; globals.num_edicts=saved_num; globals.max_clients=saved_max;
}

TEST(sc2_production, authored_queue_capacity_limits_reservations) {
    edict_t const saved_unit=sc2_edicts[1];
    sc2PlayerState_t const saved_player=sc2_players[1];
    uint32_t const saved_num=globals.num_edicts, saved_max=globals.max_clients;
    edict_t *const saved_edicts=globals.edicts;
    sc2TechAction_t action={.producer_id="FixtureProducer",.ability_id="FixtureTrain",
        .kind=SC2_TECH_ACTION_TRAIN,
        .value_mask=SC2_TECH_VALUE_MINERALS|SC2_TECH_VALUE_VESPENE|SC2_TECH_VALUE_SUPPLY_REQUIRED|
            SC2_TECH_VALUE_DURATION|SC2_TECH_VALUE_QUEUE_CAPACITY|SC2_TECH_VALUE_REFUND_MINERALS|
            SC2_TECH_VALUE_REFUND_VESPENE,
        .mineral_cost=25,.vespene_cost=10,.supply_required=2,.duration=5,.queue_capacity=5,
        .refund_minerals=1,.refund_vespene=1};
    memset(&sc2_edicts[1],0,sizeof(sc2_edicts[1]));
    memset(&sc2_players[1],0,sizeof(sc2_players[1]));
    globals.edicts=sc2_edicts; globals.num_edicts=2; globals.max_clients=1;
    sc2_edicts[1].inuse=true; sc2_edicts[1].s.number=1; sc2_edicts[1].s.player=1;
    sc2_edicts[1].unit=(sc2UnitState_t){.initialized=true,.states=1u<<SC2_UNIT_SELECTABLE,
        .vitals={{100,100,0}},.abil_n=1};
    strlcpy(sc2_edicts[1].unit.type,"FixtureProducer",sizeof(sc2_edicts[1].unit.type));
    strlcpy(sc2_edicts[1].unit.abils[0].link,"FixtureTrain",sizeof(sc2_edicts[1].unit.abils[0].link));
    sc2_edicts[1].construction_complete=true;
    sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS]=200;
    sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE]=100;
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=10;
    SC2_TechTreeSetRestrictionsEnabled(1,false);
    for (uint32_t i=0;i<5;i++) T_ASSERT(SC2_ProductionEnqueue(&sc2_edicts[1],&action,NULL,UINT32_MAX));
    T_EQ(sc2_edicts[1].production->count,5);
    T_ASSERT(!SC2_ProductionCanEnqueue(&sc2_edicts[1],&action));
    T_ASSERT(!SC2_ProductionEnqueue(&sc2_edicts[1],&action,NULL,UINT32_MAX));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS],75,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE],50,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],10,0.001f);
    SC2_ProductionCancel(&sc2_edicts[1],true);
    T_ASSERT(sc2_edicts[1].production==NULL);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS],200,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE],100,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],0,0.001f);
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
    sc2_edicts[1]=saved_unit; sc2_players[1]=saved_player;
    globals.edicts=saved_edicts; globals.num_edicts=saved_num; globals.max_clients=saved_max;
}
