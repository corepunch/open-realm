/* Optional real-data roster integration: run once on each checked-in race map. */
#include "shared/test.h"
#define SC2_ROSTER_COUNT(array) (sizeof(array) / sizeof((array)[0]))

TEST(sc2_control, unit_mobility_uses_catalog_data) {
    sc2MapObject_t object = { .type = SC2_OBJECT_UNIT };
    T_ASSERT(!SC2_ObjectIsMobile(&object));
    object.unit_properties[20] = 2.0f;
    T_ASSERT(SC2_ObjectIsMobile(&object));
    object.unit_properties[20] = 0.0f;
    strcpy(object.mover, "None");
    T_ASSERT(!SC2_ObjectIsMobile(&object));
    strcpy(object.mover, "Ground");
    T_ASSERT(SC2_ObjectIsMobile(&object));
    object.mover[0] = '\0';
    object.unit_flags = SC2_UNIT_FLAG_MOVABLE;
    T_ASSERT(SC2_ObjectIsMobile(&object));
}

TEST(sc2_control, modeldata_token_inheritance_is_opt_in_and_explicit) {
    cstring_t xml = "<Catalog>"
        "<CModel id='Unit'><?token id='Race' value='Neutral'?><?token id='Prefix' value='Units/'?></CModel>"
        "<CModel id='MarineBase' parent='Unit'><Model value='Assets/##Prefix####Race##/##id##/##id##.m3'/>"
        "<?token id='Race' value='Terran'?></CModel><CModel id='Marine' parent='MarineBase'/>"
        "<CModel id='ProbeRoot'><?token id='Race' value='Neutral'?><?token id='Prefix' value='Probes/'?></CModel>"
        "<CModel id='ZealotBase' parent='ProbeRoot'><Model value='Assets/##Prefix####Race##/##id##/##id##.m3'/>"
        "<?token id='Race' value='Protoss'?></CModel><CModel id='Zealot' parent='ZealotBase'/>"
        "<CModel id='EmptyRoot'><?token id='Prefix' value='Parent/'?></CModel>"
        "<CModel id='EmptyUnit' parent='EmptyRoot'><Model value='Assets/##Prefix####id##.m3'/>"
        "<?token id='Prefix' value=''?></CModel>"
        "<CModel id='AttrUnit' Race='Terran' Prefix='Attr/'><Model value='Assets/##Prefix####Race##/##id##.m3'/>"
        "<?token id='Race' value='Protoss'?></CModel>"
        "<CModel id='MissingPrefix'><Model value='Assets/##Prefix####id##.m3'/></CModel></Catalog>";
    char path[256];
    T_ASSERT(SC2_TestModelDataDefaultSkipsPI(xml));
    T_ASSERT(SC2_TestResolveModelDataPath(xml, "Marine", path, sizeof(path)));
    T_ASSERT(!strcmp(path, "Assets\\Units\\Terran\\Marine\\Marine.m3"));
    T_ASSERT(SC2_TestResolveModelDataPath(xml, "Zealot", path, sizeof(path)));
    T_ASSERT(!strcmp(path, "Assets\\Probes\\Protoss\\Zealot\\Zealot.m3"));
    T_ASSERT(SC2_TestResolveModelDataPath(xml, "EmptyUnit", path, sizeof(path)));
    T_ASSERT(!strcmp(path, "Assets\\EmptyUnit.m3"));
    T_ASSERT(SC2_TestResolveModelDataPath(xml, "AttrUnit", path, sizeof(path)));
    T_ASSERT(!strcmp(path, "Assets\\Attr\\Protoss\\AttrUnit.m3"));
    T_ASSERT(!SC2_TestResolveModelDataPath(xml, "MissingPrefix", path, sizeof(path)));
}

TEST(sc2_control, cunit_string_inheritance_and_empty_override) {
    cstring_t xml = "<Catalog>"
        "<CUnit id='Parent'><Actor value='ParentActor'/><Mover value='Fly'/></CUnit>"
        "<CUnit id='Child' parent='Parent'><Actor value='ChildActor'/></CUnit>"
        "<CUnit id='EmptyMover' parent='Parent'><Mover value=''/></CUnit></Catalog>";
    char actor[128], mover[64];
    T_ASSERT(SC2_TestResolveUnitStrings(xml, "Child", actor, sizeof(actor), mover, sizeof(mover)));
    T_STREQ(actor, "ChildActor");
    T_STREQ(mover, "Fly");
    T_ASSERT(SC2_TestResolveUnitStrings(xml, "EmptyMover", actor, sizeof(actor), mover, sizeof(mover)));
    T_STREQ(actor, "ParentActor");
    T_STREQ(mover, "");
}

TEST(sc2_control, actor_parent_model_and_footprint_inheritance) {
    cstring_t actor_xml = "<Catalog>"
        "<CActorUnit id='Generic' unitName='BaseUnit'><Model value='ParentModel'/><Footprint value='ParentFootprint'/></CActorUnit>"
        "<CActorUnit id='Child' parent='Generic' unitName='ChildUnit'><Footprint value='ChildFootprint'/></CActorUnit>"
        "<CActorUnit id='Override' parent='Generic' unitName='OverrideUnit'><Model value='ChildModel'/></CActorUnit>"
        "<CActorUnit id='TokenBase'><Model value='##unitName##'/></CActorUnit>"
        "<CActorUnit id='TokenChild' parent='TokenBase' unitName='TokenUnit'/>"
        "<CActorUnit id='PlainParent'/>"
        "<CActorUnit id='LeafDefault' parent='PlainParent' unitName='LeafDefaultUnit'/></Catalog>";
    cstring_t model_xml = "<Catalog>"
        "<CModel id='ParentModel'><Model value='Assets/Parent.m3'/></CModel>"
        "<CModel id='ChildModel'><Model value='Assets/Child.m3'/></CModel>"
        "<CModel id='TokenUnit'><Model value='Assets/Token.m3'/></CModel>"
        "<CModel id='PlainParent'><Model value='Assets/Generic.m3'/></CModel>"
        "<CModel id='LeafDefault'><Model value='Assets/Leaf.m3'/></CModel></Catalog>";
    cstring_t unit_xml = "<Catalog>"
        "<CUnit id='ChildUnit'><Actor value='Child'/></CUnit>"
        "<CUnit id='OverrideUnit'><Actor value='Override'/></CUnit>"
        "<CUnit id='TokenUnit'><Actor value='TokenChild'/></CUnit>"
        "<CUnit id='LeafDefaultUnit'><Actor value='LeafDefault'/></CUnit>"
        "<CUnit id='UnknownActorUnit'><Actor value='NoActor'/></CUnit></Catalog>";
    char model[128], footprint[128];
    T_ASSERT(SC2_TestResolveActorModel(actor_xml, model_xml, unit_xml, "ChildUnit",
                                       model, sizeof(model), footprint, sizeof(footprint)));
    T_STREQ(model, "Assets\\Parent.m3");
    T_STREQ(footprint, "ChildFootprint");
    T_ASSERT(SC2_TestResolveActorModel(actor_xml, model_xml, unit_xml, "OverrideUnit",
                                       model, sizeof(model), footprint, sizeof(footprint)));
    T_STREQ(model, "Assets\\Child.m3");
    T_ASSERT(SC2_TestResolveActorModel(actor_xml, model_xml, unit_xml, "TokenUnit",
                                       model, sizeof(model), footprint, sizeof(footprint)));
    T_STREQ(model, "Assets\\Token.m3");
    T_ASSERT(SC2_TestResolveActorModel(actor_xml, model_xml, unit_xml, "LeafDefaultUnit",
                                       model, sizeof(model), footprint, sizeof(footprint)));
    T_STREQ(model, "Assets\\Leaf.m3");
    T_ASSERT(!SC2_TestResolveActorModel(actor_xml, model_xml, unit_xml, "MissingUnit",
                                        model, sizeof(model), footprint, sizeof(footprint)));
}

TEST(sc2_control, missing_map_script_does_not_start_empty_vm) {
    uint32_t saved_count = sc2_gunit_n;
    void *saved_first = sc2_gunits[0];
    int placement_marker;
    SC2_InitGalaxyHost();
    sc2_gunits[0] = &placement_marker;
    sc2_gunit_n = 1;
    galaxy_set_script_dir("build/tests/no-such-sc2-map");
    T_ASSERT(galaxy_open(Game_ReadFile, gi.GetTime, gi.MemAlloc, gi.MemFree) == NULL);
    T_EQ(sc2_gunit_n, 1);
    T_ASSERT(sc2_gunits[0] == &placement_marker);
    galaxy_set_script_dir("data/TRaynor01-galaxy");
    sc2_gunit_n = saved_count;
    sc2_gunits[0] = saved_first;
}

typedef struct {
    cstring_t map_name;
    int32_t spawn_owner;
    sc2RosterExpected_t const *placed;
    uint32_t placed_count;
    cstring_t const *flying, *stationary;
    uint32_t flying_count, stationary_count;
} sc2RosterSpec_t;
static cstring_t const sc2_roster_terran_flying[] = {
    "Banshee", "Battlecruiser", "Medivac", "Raven", "VikingFighter",
};
static cstring_t const sc2_roster_terran_stationary[] = { "CommandCenter", "SiegeTankSieged", "VespeneGeyser" };
static cstring_t const sc2_roster_protoss_flying[] = {
    "Carrier", "Mothership", "Observer", "Phoenix", "VoidRay", "WarpPrism",
};
static cstring_t const sc2_roster_protoss_stationary[] = { "Nexus", "VespeneGeyser" };
static cstring_t const sc2_roster_zerg_flying[] = {
    "BroodLord", "Corruptor", "Mutalisk", "Overlord", "Overseer",
};
static cstring_t const sc2_roster_zerg_stationary[] = { "Hatchery", "VespeneGeyser" };
static sc2RosterSpec_t const sc2_roster_specs[] = {
    { "Terran Test", 1, sc2_terran_roster, SC2_ROSTER_COUNT(sc2_terran_roster),
      sc2_roster_terran_flying, sc2_roster_terran_stationary,
      SC2_ROSTER_COUNT(sc2_roster_terran_flying), SC2_ROSTER_COUNT(sc2_roster_terran_stationary) },
    { "Protoss Test", 2, sc2_protoss_roster, SC2_ROSTER_COUNT(sc2_protoss_roster),
      sc2_roster_protoss_flying, sc2_roster_protoss_stationary,
      SC2_ROSTER_COUNT(sc2_roster_protoss_flying), SC2_ROSTER_COUNT(sc2_roster_protoss_stationary) },
    { "Zerg Test", 3, sc2_zerg_roster, SC2_ROSTER_COUNT(sc2_zerg_roster),
      sc2_roster_zerg_flying, sc2_roster_zerg_stationary,
      SC2_ROSTER_COUNT(sc2_roster_zerg_flying), SC2_ROSTER_COUNT(sc2_roster_zerg_stationary) },
};

static sc2RosterSpec_t const *sc2_roster_spec(sc2Map_t const *map) {
    FOR_LOOP(i, SC2_ROSTER_COUNT(sc2_roster_specs))
        if (strstr(map->map_name, sc2_roster_specs[i].map_name)) return &sc2_roster_specs[i];
    return NULL;
}
static bool sc2_roster_first(sc2RosterSpec_t const *spec, uint32_t index) {
    for (uint32_t i = 0; i < index; i++) if (!strcmp(spec->placed[i].type, spec->placed[index].type)) return false;
    return true;
}
static bool sc2_roster_has(cstring_t const *names, uint32_t count, cstring_t name) {
    FOR_LOOP(i, count) if (!strcmp(names[i], name)) return true;
    return false;
}

typedef struct { uint32_t ofs_refs, ref_count, modl[3]; } sc2RosterM3Header_t;
typedef struct { uint32_t id, offset, count, version; } sc2RosterM3Ref_t;
static bool sc2_roster_model_readable(cstring_t filename) {
    PATHSTR path;
    uint32_t size = 0, magic;
    uint8_t *data = Game_ReadFile(filename, &size);
    if (!data) {
        size_t len = strlen(filename);
        if (len < 4 || len > sizeof(path) - 3 || strcasecmp(filename + len - 3, ".m3")) return false;
        memcpy(path, filename, len + 1);
        memcpy(path + len - 3, ".m3x", 5);
        data = Game_ReadFile(path, &size);
        if (!data) return false;
    }
    bool valid = false;
    if (size >= sizeof(magic) + sizeof(sc2RosterM3Header_t)) {
        sc2RosterM3Header_t header;
        memcpy(&magic, data, sizeof(magic));
        memcpy(&header, data + sizeof(magic), sizeof(header));
        valid = magic == ID_43DM && header.ofs_refs <= size &&
                header.ref_count <= (size - header.ofs_refs) / sizeof(sc2RosterM3Ref_t);
    }
    gi.MemFree(data);
    return valid;
}

static bool sc2_roster_model_has_sequences(cstring_t filename) {
    PATHSTR path;
    uint32_t size = 0, magic;
    uint8_t *data = Game_ReadFile(filename, &size);
    sc2RosterM3Header_t header;
    if (!data) {
        size_t len = strlen(filename);
        if (len < 4 || len > sizeof(path) - 3 || strcasecmp(filename + len - 3, ".m3")) return false;
        memcpy(path, filename, len + 1);
        memcpy(path + len - 3, ".m3x", 5);
        data = Game_ReadFile(path, &size);
    }
    if (!data || size < sizeof(magic) + sizeof(header)) { if (data) gi.MemFree(data); return false; }
    memcpy(&magic, data, sizeof(magic));
    memcpy(&header, data + sizeof(magic), sizeof(header));
    if (magic != ID_43DM || header.ofs_refs > size ||
        header.ref_count > (size - header.ofs_refs) / sizeof(sc2RosterM3Ref_t)) {
        gi.MemFree(data);
        return false;
    }
    for (uint32_t i = 0; i < header.ref_count; i++) {
        sc2RosterM3Ref_t ref;
        memcpy(&ref, data + header.ofs_refs + i * sizeof(ref), sizeof(ref));
        if (ref.id == MAKEFOURCC('S','E','Q','S') && ref.count) { gi.MemFree(data); return true; }
    }
    gi.MemFree(data);
    return false;
}

static void sc2_roster_check_unit(edict_t const *ent, sc2MapObject_t const *authored,
                                  cstring_t name, uint32_t map_id, int32_t owner,
                                  bool mobile, bool flying, bool just_created) {
    sc2UnitState_t const *u = &ent->unit;
    char abil[SC2_UNIT_ABILS][SC2_LINK_LEN], behavior[SC2_UNIT_BEHAVIORS][SC2_LINK_LEN];
    sc2UnitWeapon_t weapons[SC2_UNIT_WEAPONS];
    cstring_t model = SC2_MapResolveUnitModel(name);
    uint32_t abil_n = SC2_MapUnitLinks(name, SC2_LINK_ABIL, abil, SC2_UNIT_ABILS);
    uint32_t behavior_n = SC2_MapUnitLinks(name, SC2_LINK_BEHAVIOR, behavior, SC2_UNIT_BEHAVIORS);
    uint32_t weapon_n = SC2_MapUnitWeapons(name, weapons, SC2_UNIT_WEAPONS);

    if (!model || !*model || strcmp(authored->model, model))
        fprintf(stderr, "sc2_roster: %s map id %u authored model='%s' resolved model='%s'\n",
                name, map_id, authored->model, model ? model : "(null)");
    T_ASSERT(ent->inuse); T_ASSERT(u->initialized);
    T_STREQ(u->type, name); T_EQ(u->map_id, map_id); T_EQ((int32_t)ent->s.player, owner);
    T_ASSERT(authored->model[0]); T_ASSERT(model && *model); T_STREQ(authored->model, model);
    T_ASSERT(ent->s.model > 0 && ent->s.model < G_MAX_MODELS);
    if (!ent->s.model || ent->s.model >= G_MAX_MODELS) return;
    T_STREQ(g_models[ent->s.model].filename, authored->model);
    T_ASSERT(u->vitals[0].max_value > 0.0f);
    FOR_LOOP(i, 3) {
        int p = (int)i * 4;
        float expected_start = authored->unit_properties[p];
        if (expected_start < 0.0f) expected_start = 0.0f;
        if (expected_start > u->vitals[i].max_value) expected_start = u->vitals[i].max_value;
        if (fabsf(u->vitals[i].value - expected_start) > 0.01f && just_created)
            fprintf(stderr, "sc2_roster: %s map id %u vital[%u] current=%.4f clamped_start=%.4f max=%.4f regen=%.4f\n",
                    name, map_id, i, u->vitals[i].value, expected_start,
                    u->vitals[i].max_value, u->vitals[i].regen);
        if (just_created) T_FEQ(u->vitals[i].value, expected_start, 0.01f);
        else T_ASSERT(u->vitals[i].value >= expected_start - 0.01f &&
                      u->vitals[i].value <= u->vitals[i].max_value + 0.01f);
        T_FEQ(u->vitals[i].max_value, authored->unit_properties[p + 2], 0.01f);
        T_FEQ(u->vitals[i].regen, authored->unit_properties[p + 3], 0.01f);
        T_FEQ(SC2_UnitProperty(u, p + 1), u->vitals[i].max_value > 0.0f
              ? 100.0f * u->vitals[i].value / u->vitals[i].max_value : 0.0f, 0.01f);
    }
    T_FEQ(SC2_UnitProperty(u, 12), authored->unit_properties[12], 0.01f);
    T_FEQ(SC2_UnitProperty(u, 13), authored->unit_properties[13], 0.01f);
    T_FEQ(SC2_UnitProperty(u, 14), 0.0f, 0.01f);
    T_FEQ(SC2_UnitProperty(u, 15), u->vitals[0].value + u->vitals[2].value, 0.01f);
    T_FEQ(SC2_UnitProperty(u, 17), u->vitals[0].max_value + u->vitals[2].max_value, 0.01f);
    T_FEQ(SC2_UnitProperty(u, 16), SC2_UnitProperty(u, 17) > 0.0f
          ? 100.0f * SC2_UnitProperty(u, 15) / SC2_UnitProperty(u, 17) : 0.0f, 0.01f);
    T_FEQ(SC2_UnitProperty(u, 18), authored->unit_properties[18], 0.01f);
    T_FEQ(u->speed, authored->unit_properties[20], 0.01f);
    T_FEQ(u->height, authored->unit_properties[19], 0.01f);
    T_FEQ(u->radius, authored->radius, 0.01f);
    T_FEQ(SC2_UnitProperty(u, 22), authored->resources, 0.01f);
    T_FEQ(SC2_UnitProperty(u, 23), authored->radius, 0.01f);
    T_FEQ(SC2_UnitProperty(u, 21), authored->unit_properties[21], 0.01f);
    T_EQ(u->target_flags, SC2_MapUnitTargetFlags(name));
    T_EQ(u->abil_n, abil_n); T_EQ(u->behavior_n, behavior_n); T_EQ(u->weapon_n, weapon_n);
    FOR_LOOP(i, abil_n) T_STREQ(u->abils[i].link, abil[i]);
    FOR_LOOP(i, behavior_n) T_STREQ(u->behaviors[i].link, behavior[i]);
    FOR_LOOP(i, weapon_n) {
        T_STREQ(u->weapons[i].link, weapons[i].link);
        T_STREQ(u->weapons[i].turret, weapons[i].turret);
    }
    if (ent->move.flying != flying || ent->move.mobile != mobile)
        fprintf(stderr, "sc2_roster: %s map id %u mover=%s speed=%.3f mobile=%d expected=%d flying=%d expected=%d\n",
                name, map_id, authored->mover, u->speed, ent->move.mobile, mobile, ent->move.flying, flying);
    T_EQ(ent->move.flying, flying); T_EQ(ent->move.mobile, mobile);
    if (!strcmp(name, "Marine")) T_ASSERT(u->weapon_n > 0 && u->vitals[0].max_value > 0.0f);
    if (!strcmp(name, "Raven")) T_ASSERT(u->vitals[1].max_value > 0.0f);
    if (!strcmp(name, "Zealot")) T_ASSERT(u->vitals[2].max_value > 0.0f);
    if (!strcmp(name, "Queen")) T_ASSERT(u->vitals[1].max_value > 0.0f);
}

TEST(sc2_roster, map_placements_and_galaxy_create) {
    sc2Map_t *map = SC2_MapCurrent();
    sc2RosterSpec_t const *spec;
    uint32_t map_units = 0, first_created, first_edict, type_count = 0;
    char script[32768];
    size_t used;
    jass_t *saved_vm, *roster_vm;

    T_ASSERT(map != NULL);
    if (!map) return;
    spec = sc2_roster_spec(map);
    T_ASSERT(spec != NULL);
    if (!spec) return;
    T_EQ(map->num_objects, spec->placed_count);
    FOR_LOOP(i, spec->placed_count) if (sc2_roster_first(spec, i)) type_count++;

    FOR_LOOP(i, spec->placed_count) {
        sc2RosterExpected_t const *expected = &spec->placed[i];
        sc2MapObject_t const *object = &map->objects[i];
        edict_t *ent = NULL;
        T_EQ(object->type, SC2_OBJECT_UNIT); T_EQ(object->id, expected->id);
        T_STREQ(object->name, expected->type); T_EQ(object->player, expected->player);
        FOR_LOOP(n, sc2_gunit_n) {
            edict_t *candidate = sc2_gunits[n];
            if (candidate && candidate->unit.map_id == object->id) { ent = candidate; break; }
        }
        T_ASSERT(ent != NULL);
        if (ent) sc2_roster_check_unit(ent, object, expected->type, expected->id,
                                       (int32_t)expected->player,
                                       !sc2_roster_has(spec->stationary, spec->stationary_count, expected->type),
                                       sc2_roster_has(spec->flying, spec->flying_count, expected->type), false);
        map_units++;
    }
    T_EQ(map_units, spec->placed_count);
    if (map->num_objects != spec->placed_count) return;

    /* Pad group IDs beyond unit IDs so a unit handle cannot impersonate the returned group. */
    first_created = sc2_gunit_n;
    first_edict = globals.num_edicts;
    used = (size_t)snprintf(script, sizeof(script),
        "native point Point(fixed x,fixed y); native unitgroup UnitGroupEmpty();"
        "native unitgroup UnitCreate(int n,string t,int style,int p,point at,fixed facing);"
        "native unit UnitLastCreated(); native unitgroup UnitLastCreatedGroup();"
        "native unit UnitGroupUnit(unitgroup g,int i); native int UnitGetOwner(unit u);"
        "native void UnitSetOwner(unit u,int p,bool color);"
        "void sc2_roster_create(){unitgroup g;unit u;");
    T_ASSERT(used < sizeof(script));
    if (used >= sizeof(script)) return;
    for (uint32_t i = 0; i < 32; i++) {
        int n = snprintf(script + used, sizeof(script) - used, "UnitGroupEmpty();\n");
        T_ASSERT(n > 0 && (size_t)n < sizeof(script) - used);
        if (n <= 0 || (size_t)n >= sizeof(script) - used) return;
        used += (size_t)n;
    }
    for (uint32_t i = 0; i < spec->placed_count; i++) {
        cstring_t name;
        if (!sc2_roster_first(spec, i)) continue;
        name = spec->placed[i].type;
        int32_t owner = !strcmp(name, "VespeneGeyser") ? 0 : spec->spawn_owner;
        int n = snprintf(script + used, sizeof(script) - used,
            "g = UnitCreate(1, \"%s\", 0, %d, Point(%d.0,%d.0), 90.0); u = UnitLastCreated();\n"
            "if (g == UnitLastCreatedGroup() && UnitGroupUnit(g, 1) == u && UnitGetOwner(u) == %d) { UnitSetOwner(u, %d, true); }\n",
            name, owner, 8 + (i % 8) * 2, 8 + (i / 8) * 2, owner, owner + 8);
        T_ASSERT(n > 0 && (size_t)n < sizeof(script) - used);
        if (n <= 0 || (size_t)n >= sizeof(script) - used) return;
        used += (size_t)n;
    }
    T_ASSERT(used + 3 < sizeof(script));
    if (used + 3 >= sizeof(script)) return;
    memcpy(script + used, "}\0", 2);
    saved_vm = sc2_level.vm;
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    roster_vm = jass_newstate();
    T_ASSERT(roster_vm != NULL);
    if (!roster_vm) return;
    sc2_level.vm = roster_vm;
    bool compiled = jass_dobuffer_ex(roster_vm, script, JASS_MODE_GALAXY);
    if (!compiled) fprintf(stderr, "sc2_roster: Galaxy creation script compile error: %s\n", jass_rterror_message(roster_vm));
    T_ASSERT(compiled);
    if (!compiled) {
        jass_rterror_clear(roster_vm);
        jass_close(roster_vm);
        sc2_level.vm = saved_vm;
        return;
    }
    jass_callbyname(roster_vm, "sc2_roster_create", false);
    if (jass_rterror_pending(roster_vm)) fprintf(stderr, "sc2_roster: Galaxy create failed: %s\n", jass_rterror_message(roster_vm));
    T_ASSERT(!jass_rterror_pending(roster_vm));
    if (jass_rterror_pending(roster_vm)) {
        jass_rterror_clear(roster_vm);
        jass_close(roster_vm);
        sc2_level.vm = saved_vm;
        return;
    }
    T_EQ(sc2_gunit_n, first_created + type_count);

    for (uint32_t i = 0, created = 0; i < spec->placed_count; i++) {
        cstring_t name;
        if (!sc2_roster_first(spec, i)) continue;
        name = spec->placed[i].type;
        int32_t owner = !strcmp(name, "VespeneGeyser") ? 0 : spec->spawn_owner;
        edict_t *ent = sc2_gunits[first_created + created++];
        sc2MapObject_t authored;
        bool resolved = SC2_MapResolveUnit(name, &authored);
        T_ASSERT(ent != NULL); T_ASSERT(resolved);
        if (!ent || !resolved) continue;
        sc2_roster_check_unit(ent, &authored, name, 0, owner + 8,
                              !sc2_roster_has(spec->stationary, spec->stationary_count, name),
                              sc2_roster_has(spec->flying, spec->flying_count, name), true);
        T_FEQ(ent->s.origin.x, 8 + (i % 8) * 2, 0.001f);
        T_FEQ(ent->s.origin.y, 8 + (i / 8) * 2, 0.001f);
        T_FEQ(ent->s.angle, 1.5707963f, 0.001f);
    }
    T_ASSERT(globals.num_edicts >= first_edict + type_count);
    jass_close(roster_vm);
    sc2_level.vm = saved_vm;
}

TEST(sc2_roster_audit, retail_profile_units_and_heroes_initialize_and_create) {
    cstring_t manifest_path = getenv("SC2_RETAIL_ROSTER_MANIFEST");
    FILE *manifest = manifest_path ? fopen(manifest_path, "r") : NULL;
    uint32_t expected_counts[3] = {0}, seen[3] = {0}, resolved[3] = {0}, created[3] = {0};
    uint32_t unresolved = 0, create_failed = 0, missing_models = 0, no_model = 0;
    uint32_t config_mismatches = 0, vitality_mismatches = 0, speed_mismatches = 0;
    uint32_t first_edict = globals.num_edicts, first_handle = sc2_gunit_n, serial = 0;
    char line[512];
    T_ASSERT(manifest != NULL);
    if (!manifest) return;
    while (fgets(line, sizeof(line), manifest)) {
        sc2RetailRosterRow_t row;
        cstring_t race, id, mover;
        float life_start, life_max, energy_start, energy_max, shield_start, shield_max, speed;
        sc2MapObject_t object;
        edict_t *ent;
        edict_t catalog_only_ent;
        bool created_this = false;
        int race_index, owner;
        if (line[0] == '#') {
            T_ASSERT(sscanf(line, "#counts|%u|%u|%u", &expected_counts[0],
                            &expected_counts[1], &expected_counts[2]) == 3);
            continue;
        }
        if (!sc2_retail_roster_parse_row(line, &row)) {
            fprintf(stderr, "sc2_roster_audit: malformed row: %s", line);
            T_ASSERT(false);
            continue;
        }
        race = row.race; id = row.id; mover = row.mover;
        life_start = row.life_start; life_max = row.life_max;
        energy_start = row.energy_start; energy_max = row.energy_max;
        shield_start = row.shield_start; shield_max = row.shield_max; speed = row.speed;
        race_index = row.race_index;
        owner = race_index + 1;
        seen[race_index]++;
        serial++;
        if (!SC2_MapResolveUnit(id, &object)) {
            unresolved++;
            fprintf(stderr, "sc2_roster_audit: unresolved %s/%s\n", race, id);
            continue;
        }
        resolved[race_index]++;
        float expected_props[] = { life_start, life_max, energy_start, energy_max,
                                   shield_start, shield_max, speed };
        uint32_t property_indices[] = { 0, 2, 4, 6, 8, 10, 20 };
        for (uint32_t p = 0; p < SC2_ROSTER_COUNT(property_indices); p++) {
            if (isfinite(expected_props[p]) &&
                fabsf(object.unit_properties[property_indices[p]] - expected_props[p]) > 0.02f) {
                config_mismatches++;
                fprintf(stderr, "sc2_roster_audit: config %s/%s slot %u expected %.4f got %.4f\n",
                        race, id, property_indices[p], expected_props[p], object.unit_properties[property_indices[p]]);
            }
        }
        cstring_t expected_mover = !strcmp(mover, "!empty") ? "" : mover;
        if (strcmp(mover, "~") && strcasecmp(object.mover, expected_mover)) {
            config_mismatches++;
            fprintf(stderr, "sc2_roster_audit: mover %s/%s expected '%s' got '%s'\n",
                    race, id, expected_mover, object.mover);
        }
        if (!object.model[0]) {
            no_model++;
            fprintf(stderr, "sc2_roster_audit: no resolved model %s/%s\n", race, id);
        } else if (!sc2_roster_model_readable(object.model)) {
            missing_models++;
            fprintf(stderr, "sc2_roster_audit: missing M3 %s/%s: %s\n", race, id, object.model);
        }
        float x = 4.0f + (serial % 16) * 4.0f;
        float y = 4.0f + (serial / 16) * 4.0f;
        if (object.model[0]) {
            ent = (edict_t *)SC2_GalaxyCreateUnit(id, owner, x, y, 0.0f);
            created_this = true;
            if (!ent) {
                create_failed++;
                fprintf(stderr, "sc2_roster_audit: create failed %s/%s\n", race, id);
                continue;
            }
        } else {
            T_ASSERT(SC2_GalaxyCreateUnit(id, owner, x, y, 0.0f) == NULL);
            memset(&catalog_only_ent, 0, sizeof(catalog_only_ent));
            ent = &catalog_only_ent;
            SC2_UnitInit(ent, &object);
        }
        if (created_this) created[race_index]++;
        T_ASSERT(ent->unit.initialized);
        T_STREQ(ent->unit.type, id);
        if (created_this) T_EQ(ent->s.player, owner);
        if (isfinite(speed) && fabsf(ent->unit.speed - speed) > 0.02f) speed_mismatches++;
        float starts[] = { life_start, energy_start, shield_start };
        float maxima[] = { life_max, energy_max, shield_max };
        for (uint32_t v = 0; v < 3; v++) {
            bool current_mismatch = isfinite(starts[v]) && isfinite(maxima[v]) &&
                fabsf(ent->unit.vitals[v].value - fmaxf(0.0f, fminf(starts[v], maxima[v]))) > 0.02f;
            bool max_mismatch = isfinite(maxima[v]) &&
                fabsf(ent->unit.vitals[v].max_value - maxima[v]) > 0.02f;
            if (current_mismatch || max_mismatch) {
                vitality_mismatches++;
                fprintf(stderr, "sc2_roster_audit: vitals %s/%s slot %u expected %.2f/%.2f got %.2f/%.2f\n",
                        race, id, v, starts[v], maxima[v],
                        ent->unit.vitals[v].value, ent->unit.vitals[v].max_value);
            }
        }
    }
    fclose(manifest);
    T_EQ(seen[0], expected_counts[0]);
    T_EQ(seen[1], expected_counts[1]);
    T_EQ(seen[2], expected_counts[2]);
    T_EQ(config_mismatches, 0);
    T_EQ(vitality_mismatches, 0);
    T_EQ(speed_mismatches, 0);
    T_EQ(unresolved, 0);
    T_EQ(create_failed, 0);
    T_EQ(no_model, 0);
    T_EQ(missing_models, 0);
    fprintf(stderr, "sc2_roster_audit: Terran %u/%u resolved=%u created=%u; Protoss %u/%u resolved=%u created=%u; Zerg %u/%u resolved=%u created=%u; unresolved=%u create-failed=%u no-model=%u missing-M3=%u config-mismatches=%u vital-mismatches=%u speed-mismatches=%u\n",
            seen[0], expected_counts[0], resolved[0], created[0], seen[1], expected_counts[1], resolved[1], created[1],
            seen[2], expected_counts[2], resolved[2], created[2], unresolved, create_failed, no_model, missing_models,
            config_mismatches, vitality_mismatches, speed_mismatches);
    for (uint32_t i = first_handle; i < sc2_gunit_n; i++) sc2_gunits[i] = NULL;
    sc2_gunit_n = first_handle;
    for (uint32_t i = first_edict; i < globals.num_edicts; i++) memset(&sc2_edicts[i], 0, sizeof(sc2_edicts[i]));
    globals.num_edicts = first_edict;
}

TEST(sc2_roster_audit, retail_profile_model_files_parse) {
    cstring_t manifest_path = getenv("SC2_RETAIL_ROSTER_MANIFEST");
    cstring_t model_manifest_path = getenv("SC2_RETAIL_MODEL_PATH_MANIFEST");
    FILE *manifest = manifest_path ? fopen(manifest_path, "r") : NULL;
    FILE *model_manifest = model_manifest_path ? fopen(model_manifest_path, "w") : NULL;
    char paths[281][256];
    uint32_t path_count = 0, readable = 0, absent = 0, no_model = 0, no_animations = 0, parse_failed = 0;
    char line[512];
    T_ASSERT(manifest != NULL);
    T_ASSERT(!model_manifest_path || model_manifest != NULL);
    if (!manifest) return;
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,
                                   .mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    while (fgets(line, sizeof(line), manifest)) {
        char race[16], id[128], mover[64];
        float life_start, life_max, energy_start, energy_max, shield_start, shield_max, speed;
        sc2MapObject_t object;
        if (line[0] == '#') continue;
        if (sscanf(line, "%15[^|]|%127[^|]|%f|%f|%f|%f|%f|%f|%f|%63[^\n]",
                   race, id, &life_start, &life_max, &energy_start, &energy_max,
                   &shield_start, &shield_max, &speed, mover) != 10) {
            T_ASSERT(false);
            continue;
        }
        if (!SC2_MapResolveUnit(id, &object)) {
            T_ASSERT(false);
            continue;
        }
        if (!object.model[0]) { no_model++; continue; }
        bool seen = false;
        for (uint32_t i = 0; i < path_count; i++)
            if (!strcasecmp(paths[i], object.model)) { seen = true; break; }
        if (seen) continue;
        T_ASSERT(path_count < SC2_ROSTER_COUNT(paths));
        if (path_count >= SC2_ROSTER_COUNT(paths)) continue;
        snprintf(paths[path_count++], sizeof(paths[0]), "%s", object.model);
        if (model_manifest) fprintf(model_manifest, "%s\n", object.model);
        if (!sc2_roster_model_readable(object.model)) {
            absent++;
            fprintf(stderr, "sc2_roster_audit: absent model file %s\n", object.model);
            continue;
        }
        readable++;
        uint32_t model_index = G_RegisterModel(object.model);
        if (model_index == 0) {
            parse_failed++;
            fprintf(stderr, "sc2_roster_audit: M3 parse failed %s/%s: %s\n", race, id, object.model);
        } else if (!G_TestModelHasAnimations(model_index)) {
            if (sc2_roster_model_has_sequences(object.model)) {
                parse_failed++;
                fprintf(stderr, "sc2_roster_audit: animation parse failed %s/%s: %s\n", race, id, object.model);
            } else {
                no_animations++;
                fprintf(stderr, "sc2_roster_audit: M3 has no SEQS block %s/%s: %s\n", race, id, object.model);
            }
        } else {
            (void)G_GetAnimation(model_index, "Stand");
        }
    }
    fclose(manifest);
    if (model_manifest) fclose(model_manifest);
    fprintf(stderr, "sc2_roster_audit: model paths=%u parsed=%u no-SEQS=%u absent=%u no-model=%u parse-failed=%u\n",
            path_count, readable - parse_failed - no_animations, no_animations, absent, no_model, parse_failed);
    T_EQ(parse_failed, 0);
    G_FreeModels();
}

TEST(sc2_roster_models, retail_m3_paths_have_readable_headers) {
    static cstring_t const map_paths[] = {
        "Maps/TerranTest.SC2Components", "Maps/ProtossTest.SC2Components", "Maps/ZergTest.SC2Components",
    };
    SC2_MapSetHost(&(sc2MapHost_t){.read_file=Game_ReadFile,.free_file=gi.MemFree,
                                   .mem_alloc=gi.MemAlloc,.mem_free=gi.MemFree});
    for (uint32_t m = 0; m < SC2_ROSTER_COUNT(sc2_roster_specs); m++) {
        sc2Map_t const *map;
        sc2RosterSpec_t const *spec = &sc2_roster_specs[m];
        SC2_MapShutdown();
        T_ASSERT(SC2_MapLoad(map_paths[m]));
        map = SC2_MapCurrent();
        T_ASSERT(map != NULL);
        if (!map) continue;
        for (uint32_t i = 0; i < spec->placed_count; i++) {
            sc2MapObject_t authored;
            bool readable;
            uint32_t model_index;
            cstring_t name = spec->placed[i].type;
            if (!sc2_roster_first(spec, i)) continue;
            if (!SC2_MapResolveUnit(name, &authored)) {
                fprintf(stderr, "sc2_roster_models: %s has no resolved catalog entry\n", name);
                T_ASSERT(false);
                continue;
            }
            readable = sc2_roster_model_readable(authored.model);
            if (!readable)
                fprintf(stderr, "sc2_roster_models: %s model file missing or invalid M3 header: %s\n",
                        name, authored.model);
            T_ASSERT(readable);
            model_index = G_RegisterModel(authored.model);
            T_ASSERT(model_index > 0);
            if (model_index) {
                fprintf(stderr, "sc2_roster_models: parsing %s: %s\n", name, authored.model);
                (void)G_GetAnimation(model_index, "Stand");
            }
        }
    }
    G_FreeModels();
    SC2_MapShutdown();
}
