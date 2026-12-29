#include "games/starcraft-2/game/sc2_economy.h"

TEST(sc2_economy, resource_transactions_are_atomic_and_bounded) {
    sc2PlayerState_t saved = sc2_players[1];
    memset(&sc2_players[1], 0, sizeof(sc2_players[1]));
    sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS] = 100.0f;
    sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE] = 35.0f;

    T_ASSERT(SC2_EconomyCanSpend(1, 75.0f, 20.0f));
    T_ASSERT(!SC2_EconomyCanSpend(1, 101.0f, 0.0f));
    T_ASSERT(!SC2_EconomyCanSpend(1, 20.0f, 36.0f));
    T_ASSERT(SC2_EconomySpend(1, 75.0f, 20.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS], 25.0f, 0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE], 15.0f, 0.001f);
    T_ASSERT(!SC2_EconomySpend(1, 26.0f, 16.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS], 25.0f, 0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE], 15.0f, 0.001f);
    T_ASSERT(SC2_EconomyRefund(1, 12.5f, 5.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS], 37.5f, 0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE], 20.0f, 0.001f);
    T_ASSERT(!SC2_EconomySpend(32, 1.0f, 0.0f));
    T_ASSERT(!SC2_EconomySpend(1, -1.0f, 0.0f));
    T_ASSERT(!SC2_EconomyRefund(1, 0.0f, NAN));
    sc2_players[1] = saved;
}

TEST(sc2_economy, supply_reservations_and_provider_lifecycle_are_explicit) {
    sc2PlayerState_t saved = sc2_players[1];
    memset(&sc2_players[1], 0, sizeof(sc2_players[1]));
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP] = 5.0f;

    T_ASSERT(SC2_EconomyCanReserveSupply(1, 3.0f));
    T_ASSERT(SC2_EconomyReserveSupply(1, 3.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED], 3.0f, 0.001f);
    T_ASSERT(!SC2_EconomyReserveSupply(1, 3.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED], 3.0f, 0.001f);
    T_ASSERT(SC2_EconomyChangeSupplyCap(1, 4.0f));
    T_ASSERT(SC2_EconomyReserveSupply(1, 3.0f));
    T_ASSERT(SC2_EconomyChangeSupplyCap(1, -8.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP], 1.0f, 0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED], 6.0f, 0.001f);
    T_ASSERT(!SC2_EconomyCanReserveSupply(1, 0.5f));
    T_ASSERT(SC2_EconomyCanReserveSupply(1, 0.0f));
    T_ASSERT(SC2_EconomyReserveSupply(1, 0.0f));
    T_ASSERT(SC2_EconomyReleaseSupply(1, 2.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED], 4.0f, 0.001f);
    T_ASSERT(!SC2_EconomyReleaseSupply(1, 5.0f));
    T_ASSERT(!SC2_EconomyChangeSupplyCap(1, -2.0f));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP], 1.0f, 0.001f);
    sc2_players[1] = saved;
}

TEST(sc2_economy, unit_supply_accounting_tracks_owner_and_removal) {
    sc2PlayerState_t saved_one=sc2_players[1], saved_two=sc2_players[2];
    edict_t unit={0};
    memset(&sc2_players[1],0,sizeof(sc2_players[1]));
    memset(&sc2_players[2],0,sizeof(sc2_players[2]));
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=10.0f;
    sc2_players[2].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=6.0f;
    unit.inuse=true; unit.s.player=1; unit.unit.initialized=true;
    unit.unit.supplies_used=2.0f; unit.unit.supplies_made=4.0f;

    T_ASSERT(SC2_EconomyAccountUnit(&unit));
    T_ASSERT(!SC2_EconomyAccountUnit(&unit));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],2.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],14.0f,0.001f);
    unit.s.player=2;
    T_ASSERT(SC2_EconomyOwnerChanged(&unit,1));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],0.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],10.0f,0.001f);
    T_FEQ(sc2_players[2].properties[SC2_PLAYER_PROP_SUPPLY_USED],2.0f,0.001f);
    T_FEQ(sc2_players[2].properties[SC2_PLAYER_PROP_SUPPLY_CAP],10.0f,0.001f);
    T_ASSERT(SC2_EconomyUnaccountUnit(&unit));
    T_ASSERT(!SC2_EconomyUnaccountUnit(&unit));
    T_FEQ(sc2_players[2].properties[SC2_PLAYER_PROP_SUPPLY_USED],0.0f,0.001f);
    T_FEQ(sc2_players[2].properties[SC2_PLAYER_PROP_SUPPLY_CAP],6.0f,0.001f);
    sc2_players[1]=saved_one; sc2_players[2]=saved_two;
}

TEST(sc2_economy, reserved_supply_is_transferred_to_created_unit_once) {
    sc2PlayerState_t saved=sc2_players[1];
    memset(&sc2_players[1],0,sizeof(sc2_players[1]));
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=5.0f;
    edict_t unit={0}; unit.inuse=true; unit.s.player=1; unit.unit.initialized=true;
    unit.unit.supplies_used=1.0f; unit.unit.supplies_made=2.0f;

    T_ASSERT(SC2_EconomyReserveSupply(1,2.0f));
    T_ASSERT(SC2_EconomyAccountUnit(&unit));
    T_ASSERT(SC2_EconomyCommitReservedUnit(&unit,2.0f,true));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],1.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],7.0f,0.001f);
    T_ASSERT(!SC2_EconomyCommitReservedUnit(&unit,2.0f,true));
    T_ASSERT(SC2_EconomyUnaccountUnit(&unit));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],0.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],5.0f,0.001f);
    sc2_players[1]=saved;
}

TEST(sc2_economy, construction_provider_supply_activates_at_completion) {
    sc2PlayerState_t saved=sc2_players[1];
    memset(&sc2_players[1],0,sizeof(sc2_players[1]));
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=4.0f;
    edict_t building={0}; building.inuse=true; building.s.player=1; building.unit.initialized=true;
    building.unit.supplies_made=8.0f;
    T_ASSERT(SC2_EconomyAccountUnitState(&building,false));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],4.0f,0.001f);
    T_ASSERT(SC2_EconomyCompleteUnit(&building));
    T_ASSERT(SC2_EconomyCompleteUnit(&building));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],12.0f,0.001f);
    T_ASSERT(SC2_EconomyUnaccountUnit(&building));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],4.0f,0.001f);
    sc2_players[1]=saved;
}

TEST(sc2_economy, death_releases_supply_and_revive_restores_it_once) {
    sc2PlayerState_t saved=sc2_players[1];
    memset(&sc2_players[1],0,sizeof(sc2_players[1]));
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=8.0f;
    edict_t unit={0}; unit.inuse=true; unit.s.player=1; unit.unit.initialized=true;
    unit.unit.supplies_used=2.0f; unit.unit.supplies_made=4.0f;
    T_ASSERT(SC2_EconomyAccountUnit(&unit));
    T_ASSERT(SC2_EconomyUnitDied(&unit));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],0.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],8.0f,0.001f);
    T_ASSERT(SC2_EconomyUnitRevived(&unit));
    T_ASSERT(!SC2_EconomyUnitRevived(&unit));
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],2.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],12.0f,0.001f);
    sc2_players[1]=saved;
}

TEST(sc2_economy, unit_changed_death_revive_remove_accounting_is_balanced) {
    struct game_import const saved_imports=gi;
    edict_t *const saved_edicts=globals.edicts;
    uint32_t const saved_num=globals.num_edicts;
    uint32_t const saved_max_clients=globals.max_clients;
    sc2Level_t const saved_level=sc2_level;
    edict_t const saved_edict=sc2_edicts[1];
    sc2PlayerState_t const saved_player=sc2_players[1];
    memset(&sc2_edicts[1],0,sizeof(sc2_edicts[1]));
    memset(&sc2_players[1],0,sizeof(sc2_players[1]));
    gi.GetTime=sc2_test_clock; gi.LinkEntity=sc2_test_link; gi.UnlinkEntity=sc2_test_link;
    globals.edicts=sc2_edicts; globals.num_edicts=2; globals.max_clients=1;
    globals.max_edicts=SC2_MAX_EDICTS;
    sc2_edicts[1].inuse=true; sc2_edicts[1].s.number=1; sc2_edicts[1].s.player=1;
    sc2_edicts[1].unit=(sc2UnitState_t){.initialized=true,.supplies_used=2.0f,.supplies_made=4.0f,
        .vitals={{10.0f,10.0f,0.0f}}};
    sc2_edicts[1].economy_supply_provider_active=true;
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=8.0f;
    T_ASSERT(SC2_EconomyAccountUnit(&sc2_edicts[1]));
    SC2_UnitChanged(&sc2_edicts[1]);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],2.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],12.0f,0.001f);
    sc2_edicts[1].unit.vitals[0].value=0.0f; SC2_UnitChanged(&sc2_edicts[1]);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],0.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],8.0f,0.001f);
    sc2_edicts[1].unit.vitals[0].value=10.0f; SC2_UnitChanged(&sc2_edicts[1]);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],2.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],12.0f,0.001f);
    SC2_UnitRemove(&sc2_edicts[1]);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED],0.0f,0.001f);
    T_FEQ(sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP],8.0f,0.001f);
    sc2_edicts[1]=saved_edict; sc2_players[1]=saved_player;
    globals.edicts=saved_edicts; globals.num_edicts=saved_num; globals.max_clients=saved_max_clients;
    gi=saved_imports;
    sc2_level=saved_level;
}
