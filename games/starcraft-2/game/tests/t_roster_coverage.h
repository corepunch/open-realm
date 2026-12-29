/* Default-data coverage for the checked-in race map rosters and fixture-backed unit setup. */
typedef struct {
    char race[16], id[128], mover[64];
    float life_start, life_max, energy_start, energy_max;
    float shield_start, shield_max, speed;
    int32_t race_index;
} sc2RetailRosterRow_t;

static bool sc2_retail_roster_parse_row(cstring_t line, sc2RetailRosterRow_t *row) {
    if (!line || !row || sscanf(line, "%15[^|]|%127[^|]|%f|%f|%f|%f|%f|%f|%f|%63[^\n]",
                                row->race, row->id, &row->life_start, &row->life_max,
                                &row->energy_start, &row->energy_max, &row->shield_start,
                                &row->shield_max, &row->speed, row->mover) != 10) return false;
    row->race_index = !strcmp(row->race, "Terran") ? 0 :
                      !strcmp(row->race, "Protoss") ? 1 :
                      !strcmp(row->race, "Zerg") ? 2 : -1;
    return row->race_index >= 0;
}

typedef struct {
    uint32_t id, player;
    cstring_t type;
} sc2RosterExpected_t;

#define SC2_ROSTER_ROW(id, type, player) { id, player, type }
static sc2RosterExpected_t const sc2_terran_roster[] = {
    SC2_ROSTER_ROW(1,"CommandCenter",1), SC2_ROSTER_ROW(2,"SCV",1), SC2_ROSTER_ROW(3,"SCV",1),
    SC2_ROSTER_ROW(4,"Marine",1), SC2_ROSTER_ROW(5,"Marine",1), SC2_ROSTER_ROW(6,"VespeneGeyser",0),
    SC2_ROSTER_ROW(7,"Marauder",1), SC2_ROSTER_ROW(8,"Reaper",1), SC2_ROSTER_ROW(9,"Ghost",1),
    SC2_ROSTER_ROW(10,"Hellion",1), SC2_ROSTER_ROW(11,"SiegeTank",1), SC2_ROSTER_ROW(12,"SiegeTankSieged",1),
    SC2_ROSTER_ROW(13,"Thor",1), SC2_ROSTER_ROW(14,"VikingFighter",1), SC2_ROSTER_ROW(15,"VikingAssault",1),
    SC2_ROSTER_ROW(16,"Medivac",1), SC2_ROSTER_ROW(17,"Banshee",1), SC2_ROSTER_ROW(18,"Battlecruiser",1),
    SC2_ROSTER_ROW(19,"Raven",1),
};
static sc2RosterExpected_t const sc2_protoss_roster[] = {
    SC2_ROSTER_ROW(1,"Nexus",1), SC2_ROSTER_ROW(2,"Probe",1), SC2_ROSTER_ROW(3,"Probe",1),
    SC2_ROSTER_ROW(4,"Zealot",1), SC2_ROSTER_ROW(5,"Zealot",1), SC2_ROSTER_ROW(6,"Stalker",1),
    SC2_ROSTER_ROW(7,"VespeneGeyser",0), SC2_ROSTER_ROW(8,"Sentry",1), SC2_ROSTER_ROW(9,"HighTemplar",1),
    SC2_ROSTER_ROW(10,"DarkTemplar",1), SC2_ROSTER_ROW(11,"Archon",1), SC2_ROSTER_ROW(12,"Immortal",1),
    SC2_ROSTER_ROW(13,"Colossus",1), SC2_ROSTER_ROW(14,"Observer",1), SC2_ROSTER_ROW(15,"WarpPrism",1),
    SC2_ROSTER_ROW(16,"Phoenix",1), SC2_ROSTER_ROW(17,"VoidRay",1), SC2_ROSTER_ROW(18,"Carrier",1),
    SC2_ROSTER_ROW(19,"Mothership",1),
};
static sc2RosterExpected_t const sc2_zerg_roster[] = {
    SC2_ROSTER_ROW(1,"Hatchery",1), SC2_ROSTER_ROW(2,"Drone",1), SC2_ROSTER_ROW(3,"Drone",1),
    SC2_ROSTER_ROW(4,"Zergling",1), SC2_ROSTER_ROW(5,"Zergling",1), SC2_ROSTER_ROW(6,"Roach",1),
    SC2_ROSTER_ROW(7,"VespeneGeyser",0), SC2_ROSTER_ROW(8,"Baneling",1), SC2_ROSTER_ROW(9,"Hydralisk",1),
    SC2_ROSTER_ROW(10,"Mutalisk",1), SC2_ROSTER_ROW(11,"Corruptor",1), SC2_ROSTER_ROW(12,"Infestor",1),
    SC2_ROSTER_ROW(13,"Ultralisk",1), SC2_ROSTER_ROW(14,"BroodLord",1), SC2_ROSTER_ROW(15,"Queen",1),
    SC2_ROSTER_ROW(16,"Overlord",1), SC2_ROSTER_ROW(17,"Overseer",1), SC2_ROSTER_ROW(18,"Larva",1),
};
#undef SC2_ROSTER_ROW

static void sc2_assert_roster(sc2RosterExpected_t const *expected, uint32_t expected_n,
                              cstring_t map_path, cstring_t representative,
                              cstring_t model, cstring_t mover, bool mobile, float life, float speed, float radius,
                              cstring_t weapon) {
    bool const map_loaded=SC2_MapLoad(map_path);
    T_ASSERT(map_loaded);
    if (!map_loaded) return;
    sc2Map_t const *map=SC2_MapCurrent();
    T_NOT_NULL(map);
    if (!map) { SC2_MapShutdown(); return; }
    uint32_t unit_count=0;
    sc2MapObject_t const *rep=NULL;
    FOR_LOOP(i,map->num_objects) {
        sc2MapObject_t const *object=&map->objects[i];
        if (object->type!=SC2_OBJECT_UNIT) continue;
        unit_count++;
    }
    T_EQ(unit_count,expected_n);
    for (uint32_t e=0;e<expected_n;e++) {
        sc2MapObject_t const *found=NULL;
        FOR_LOOP(i,map->num_objects) if (map->objects[i].type==SC2_OBJECT_UNIT && map->objects[i].id==expected[e].id) { found=&map->objects[i]; break; }
        T_NOT_NULL(found);
        if (!found) continue;
        T_STREQ(found->name,expected[e].type);
        T_EQ(found->player,expected[e].player);
        if (!strcmp(expected[e].type,representative)) rep=found;
    }
    T_NOT_NULL(rep);
    if (rep) {
        sc2MapObject_t resolved={0};
        edict_t entity={.inuse=true,.s={.player=rep->player}};
        bool const unit_resolved=SC2_MapResolveUnit(representative,&resolved);
        T_ASSERT(unit_resolved);
        if (!unit_resolved) { SC2_MapShutdown(); return; }
        T_STREQ(resolved.model,model); T_STREQ(resolved.mover,mover);
        T_FEQ(resolved.unit_properties[0],life,0.001f); T_FEQ(resolved.unit_properties[20],speed,0.001f);
        T_FEQ(resolved.radius,radius,0.001f);
        T_STREQ(rep->model,model);
        SC2_UnitInit(&entity,rep);
        entity.move.mobile=SC2_ObjectIsMobile(rep);
        T_STREQ(entity.unit.type,representative); T_EQ(entity.unit.map_id,rep->id); T_EQ(entity.s.player,rep->player);
        T_EQ(entity.move.mobile,mobile);
        T_FEQ(entity.unit.vitals[0].value,life,0.001f); T_FEQ(entity.move.speed,speed,0.001f);
        T_ASSERT(entity.unit.weapon_n>0); T_STREQ(entity.unit.weapons[0].link,weapon);
    }
    SC2_MapShutdown();
}

TEST(sc2_control, checked_in_race_rosters_and_unit_setup) {
    struct game_import saved=gi;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,.mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    sc2_assert_roster(sc2_terran_roster,(uint32_t)(sizeof(sc2_terran_roster)/sizeof(sc2_terran_roster[0])),"Maps/TerranTest.SC2Components","Marine",
        "Assets\\Units\\Protoss\\MarineCoreManifestModel\\MarineCoreManifestModel.m3","None",false,73,3.75f,0.5f,"GuassRifle");
    sc2_assert_roster(sc2_protoss_roster,(uint32_t)(sizeof(sc2_protoss_roster)/sizeof(sc2_protoss_roster[0])),"Maps/ProtossTest.SC2Components","Zealot",
        "Assets\\Units\\Protoss\\ZealotFixture.m3","Ground",true,120,2.25f,0.75f,"ZealotFixtureWeapon");
    sc2_assert_roster(sc2_zerg_roster,(uint32_t)(sizeof(sc2_zerg_roster)/sizeof(sc2_zerg_roster[0])),"Maps/ZergTest.SC2Components","Zergling",
        "Assets\\Units\\Zerg\\ZerglingFixture.m3","Ground",true,35,4.25f,0.375f,"ZerglingFixtureWeapon");
    gi=saved;
}
