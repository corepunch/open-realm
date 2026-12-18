/*
 * t_destructable.c â€” Breakable destructable lifecycle tests.
 *
 * Covers placement life/flags, normal combat damage, callback-independent
 * one-time death, targetability, death animation state, and reversible static
 * pathing footprints.
 */
#ifdef BZ_TESTS

#include "test.h"
#include "../g_local.h"

void setup_test_pathmap(uint32_t width, uint32_t height, uint8_t const *cells);
void setup_test_world(void);
void reset_entities(void);
void CM_SetupTestWorldBounds(box2_t const *bounds);
bool CM_LineIsWalkableForRadius(vec2_t const *a, vec2_t const *b, float radius);
bool CM_PointIsPathableForRadius(vec2_t const *location, float radius);
uint32_t CM_BuildHeatmapForRadius(edict_t *goalentity, float radius);
bool CM_FlowCanReach(uint32_t generation, float x, float y);
edict_t *Waypoint_add(vec2_t const *spot);
bool unit_issuetargetorder(edict_t *self, cstring_t order, edict_t *target);
void T_Damage(edict_t *target, edict_t *attacker, int damage);
bool run_test_jass(cstring_t src);
bool G_TestFixOrc07BridgeRestoreScript(char *script);
slkTestData_t *parse_slk_string(char const *slk_text);
void free_slk_rows(slkTestData_t *rows);

static int destructable_test_model_index(cstring_t filename) {
    return filename && *filename ? 1 : 0;
}

TEST(wc3_destructable, spawn_uses_authored_selection_circle_size_and_radius_fallback) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"ID\"\nC;Y1;X2;K\"file\"\nC;Y1;X3;K\"radius\"\n"
        "C;Y1;X4;K\"selcircsize\"\nC;Y1;X5;K\"maxHealth\"\nC;Y1;X6;K\"targetType\"\n"
        "C;Y2;X1;K\"Tst1\"\nC;Y2;X2;K\"Test\"\nC;Y2;X3;K80\n"
        "C;Y2;X4;K240\nC;Y2;X5;K100\nC;Y2;X6;K\"debris\"\n"
        "C;Y3;X1;K\"Tst2\"\nC;Y3;X2;K\"Test\"\nC;Y3;X3;K80\n"
        "C;Y3;X5;K100\nC;Y3;X6;K\"debris\"\n"
        "C;Y4;X1;K\"DTg1\"\nC;Y4;X2;K\"Gate\"\nC;Y4;X3;K128\n"
        "C;Y4;X4;K512\nC;Y4;X5;K500\nC;Y4;X6;K\"debris\"\nE\n";
    slkTestData_t *rows = parse_slk_string(slk), *saved = G_SetSLKRows("DestructableData", rows);
    int (*old_model_index)(cstring_t) = game_test_media.ModelIndex;
    edict_t *authored, *fallback, *gate;

    reset_entities(); setup_test_world();
    game_test_media.ModelIndex = destructable_test_model_index;
    authored = G_Spawn(); authored->class_id = MAKEFOURCC('T','s','t','1'); SP_CallSpawn(authored);
    fallback = G_Spawn(); fallback->class_id = MAKEFOURCC('T','s','t','2'); SP_CallSpawn(fallback);
    gate = G_Spawn(); gate->class_id = MAKEFOURCC('D','T','g','1'); SP_CallSpawn(gate);

    T_FEQ(authored->s.radius, 120.0f, 0.001f);
    T_FEQ(fallback->s.radius, 80.0f, 0.001f);
    T_FEQ(gate->s.radius, 256.0f, 0.001f);

    game_test_media.ModelIndex = old_model_index;
    G_SetSLKRows("DestructableData", saved);
    free_slk_rows(rows);
}

TEST(wc3_destructable, unknown_entity_without_data_is_not_destructable) {
    edict_t ent = { .inuse = true, .class_id = MAKEFOURCC('d', 'u', 'm', 'y') };
    T_ASSERT(!G_IsDestructable(&ent));
}

typedef struct {
    uint16_t width;
    uint16_t height;
    color32_t map[1];
} one_cell_pathtex_t;

static one_cell_pathtex_t destructable_blocked_death_pathtex = {
    .width = 1,
    .height = 1,
    .map = { { 0, 0, 1, 255 } },
};

typedef struct {
    uint16_t width, height;
    color32_t map[15];
} bridge_band_pathtex_t;

/* Clear padding | blocked rail | clear deck | blocked rail | clear padding. */
static bridge_band_pathtex_t destructable_bridge_band_pathtex = {
    .width = 5,
    .height = 3,
    .map = {
        {0,0,0,255}, {0,0,1,255}, {0,0,0,255}, {0,0,1,255}, {0,0,0,255},
        {0,0,0,255}, {0,0,1,255}, {0,0,0,255}, {0,0,1,255}, {0,0,0,255},
        {0,0,0,255}, {0,0,1,255}, {0,0,0,255}, {0,0,1,255}, {0,0,0,255},
    },
};

typedef enum {
    BRIDGE_X,
    BRIDGE_Y,
    BRIDGE_DIAGONAL,
} bridge_axis_t;

typedef struct {
    uint32_t id;
    uint16_t width, height;
    bridge_axis_t axis;
    cstring_t mask;
} human06_bridge_fixture_t;

/* These masks are the red channel of the retail pathing TGAs; LoadTGA stores
 * that channel in COLOR32.b, which is the routing blocker channel. */
static cstring_t const human06_bridge_large135_mask =
    "..................####.........." "..................####.........."
    "................####............" "................####............"
    "..............####.............." "..............####.............."
    "............####................" "............####................"
    "..........####................##" "..........####................##"
    "........####................####" "........####................####"
    "......####................######" "......####................######"
    "....####................######.." "....####................######.."
    "..####................######...." "..####................######...."
    "####................######......" "####................######......"
    "##................######........" "##................######........"
    "................######.........." "................######.........."
    "..............######............" "..............######............"
    "............######.............." "............######.............."
    "..........######................" "..........######................"
    "........######.................." "........######..................";

static cstring_t const human06_bridge_extra0_mask =
    "################################" "################################"
    "####....####........####....####" "####....####........####....####"
    "................................" "................................"
    "................................" "................................"
    "................................" "................................"
    "................................" "................................"
    "................................" "................................"
    "................................" "................................"
    "................................" "................................"
    "################################" "################################"
    "################################" "################################";

static cstring_t const human06_bridge_extra90_mask =
    "####..............####" "####..............####" "####..............####" "####..............####"
    "##................####" "##................####" "##................####" "##................####"
    "####..............####" "####..............####" "####..............####" "####..............####"
    "##................####" "##................####" "##................####" "##................####"
    "##................####" "##................####" "##................####" "##................####"
    "####..............####" "####..............####" "####..............####" "####..............####"
    "##................####" "##................####" "##................####" "##................####"
    "####..............####" "####..............####" "####..............####" "####..............####";

static human06_bridge_fixture_t const human06_bridge_fixtures[] = {
    { MAKEFOURCC('Y', 'T', '1', '9'), 32, 32, BRIDGE_DIAGONAL, human06_bridge_large135_mask },
    { MAKEFOURCC('Y', 'T', '2', '0'), 32, 22, BRIDGE_X, human06_bridge_extra0_mask },
    { MAKEFOURCC('Y', 'T', '2', '2'), 22, 32, BRIDGE_Y, human06_bridge_extra90_mask },
};

typedef struct {
    uint16_t width, height;
    color32_t map[32 * 32];
} human06_bridge_pathtex_t;

static human06_bridge_pathtex_t make_human06_bridge_pathtex(human06_bridge_fixture_t const *fixture) {
    human06_bridge_pathtex_t pathtex = { .width = fixture->width, .height = fixture->height };

    FOR_LOOP(y, fixture->height) FOR_LOOP(x, fixture->width) {
        pathtex.map[x + y * fixture->width] = MAKE(color32_t, .r = 255, .g = 255,
            .b = fixture->mask[x + y * fixture->width] == '.' ? 0 : 255, .a = 255);
    }
    return pathtex;
}

static edict_t *make_test_destructable(float life, float x, float y) {
    edict_t *ent = G_Spawn();

    ent->class_id = MAKEFOURCC('B', '0', '0', 'X');
    ent->s.class_id = ent->class_id;
    G_BindEntityData(ent);
    ent->s.model = 1;
    ent->s.scale = 1.0f;
    ent->s.origin = (vec3_t){ x, y, 0.0f };
    ent->targtype = TARG_DEBRIS;
    ent->health.value = life;
    ent->health.max_value = life;
    G_AddDestructable(ent);
    G_GetDestructable(ent)->placement_solid = true;
    G_GetDestructable(ent)->alive_collision = 1.0f;
    G_GetDestructable(ent)->pathing_active = true;
    ent->collision = 1.0f;
    return ent;
}

/* Blight rasterization must only sweep existing destructables when cells
 * change. A new destructable is initialized separately by SP_CallSpawn. */
static edict_t *make_blight_test_probe(float x, float y) {
    edict_t *ent = make_test_destructable(100.0f, x, y);
    ent->s.origin2 = (vec2_t){ x, y };
    return ent;
}

TEST(wc3_destructable, blight_point_noop_skips_destructable_rescan) {
    vec2_t const point = { 32.0f, 32.0f };
    edict_t *late, *after_clear;

    reset_entities();
    setup_test_world();
    G_SetBlightPoint(&point, true);
    T_ASSERT(G_IsPointBlighted(&point));
    late = make_blight_test_probe(point.x, point.y);
    T_ASSERT(!G_GetDestructable(late)->blighted);

    /* No new cells: the existing-world scan must not visit this uninitialized
     * probe. Real spawns call G_BlightInitializeDestructable instead. */
    G_SetBlightPoint(&point, true);
    T_ASSERT(!G_GetDestructable(late)->blighted);
    G_BlightInitializeDestructable(late);
    T_ASSERT(G_GetDestructable(late)->blighted);

    G_SetBlightPoint(&point, false);
    T_ASSERT(!G_IsPointBlighted(&point));
    T_ASSERT(G_GetDestructable(late)->blighted); /* one-way tint */
    after_clear = make_blight_test_probe(point.x, point.y);
    G_SetBlightPoint(&point, false);
    T_ASSERT(!G_GetDestructable(after_clear)->blighted);
    G_SetBlightPoint(&point, true);
    T_ASSERT(G_GetDestructable(after_clear)->blighted);
}

TEST(wc3_destructable, blight_radius_noop_skips_destructable_rescan) {
    vec2_t const point = { 32.0f, 32.0f };
    edict_t *probe;

    reset_entities();
    setup_test_world();
    G_SetBlightRadius(&point, 96.0f, true);
    T_ASSERT(G_IsPointBlighted(&point));
    probe = make_blight_test_probe(point.x, point.y);
    G_SetBlightRadius(&point, 96.0f, true);
    T_ASSERT(!G_GetDestructable(probe)->blighted);

    G_SetBlightRadius(&point, 96.0f, false);
    T_ASSERT(!G_IsPointBlighted(&point));
    G_SetBlightRadius(&point, 96.0f, true);
    T_ASSERT(G_IsPointBlighted(&point));
    T_ASSERT(G_GetDestructable(probe)->blighted);
}

TEST(wc3_destructable, blight_rect_noop_skips_destructable_rescan) {
    box2_t const rect = { { 0.0f, 0.0f }, { 128.0f, 128.0f } };
    vec2_t const point = { 32.0f, 32.0f };
    edict_t *probe;

    reset_entities();
    setup_test_world();
    G_SetBlightRect(&rect, true);
    T_ASSERT(G_IsPointBlighted(&point));
    probe = make_blight_test_probe(point.x, point.y);
    G_SetBlightRect(&rect, true);
    T_ASSERT(!G_GetDestructable(probe)->blighted);

    G_SetBlightRect(&rect, false);
    T_ASSERT(!G_IsPointBlighted(&point));
    G_SetBlightRect(&rect, true);
    T_ASSERT(G_IsPointBlighted(&point));
    T_ASSERT(G_GetDestructable(probe)->blighted);
}

static uint32_t blight_image_index_calls;

static int blight_test_image_index(cstring_t path) {
    (void)path;
    blight_image_index_calls++;
    return 99;
}

TEST(wc3_destructable, blight_presentation_is_initial_and_one_way) {
    static DestructableData_t const data = {
        .textureFile = "ReplaceableTextures\\Cliff\\Cliff1.tga",
    };
    vec2_t point = { 32.0f, 32.0f };
    int (*old_image_index)(cstring_t) = game_test_media.ImageIndex;
    edict_t *tree;

    setup_test_world();
    tree = make_test_destructable(100.0f, 32.0f, 32.0f);
    tree->data.DestructableData = &data;
    tree->s.image = 42;
    G_SetBlightPoint(&point, true);
    T_ASSERT(G_IsPointBlighted(&point));
    T_ASSERT(G_IsDestructable(tree));
    blight_image_index_calls = 0;
    game_test_media.ImageIndex = blight_test_image_index;
    G_BlightInitializeDestructable(tree);
    game_test_media.ImageIndex = old_image_index;
    T_ASSERT(G_GetDestructable(tree)->blighted);
    T_ASSERT(G_UnitHasFlag(tree, UNIT_FLAG_VERTEX_COLOR_SET));
    T_EQ(tree->vertex_color.r, 120);
    T_EQ(tree->vertex_color.g, 185);
    T_EQ(tree->vertex_color.b, 72);
    T_EQ(tree->vertex_color.a, 255);
    T_EQ(tree->s.image, 42);
    T_EQ(blight_image_index_calls, 0);
    G_SetBlightPoint(&point, false);
    T_ASSERT(G_GetDestructable(tree)->blighted);
}

static edict_t *make_destructable_test_attacker(float x, float y) {
    static UnitWeapons_t const weapons = { .attacksEnabled = 3 };
    edict_t *ent = G_Spawn();

    ent->class_id = MAKEFOURCC('h', 'f', 'o', 'o');
    ent->s.class_id = ent->class_id;
    G_BindEntityData(ent);
    ent->data.UnitWeapons = &weapons;
    ent->s.model = 1;
    ent->s.origin = (vec3_t){ x, y, 0.0f };
    ent->health.value = 100.0f;
    ent->health.max_value = 100.0f;
    G_InitUnitOrders(ent);
    G_InitUnitState(ent);
    ent->svflags |= SVF_MONSTER;
    ent->unit_state->attack1.type = ATK_NORMAL;
    ent->unit_state->attack1.targetsAllowed = 256u; /* TARGET_FLAG_DEBRIS */
    return ent;
}

TEST(wc3_destructable, metadata_loads_alive_and_dead_bridge_resources) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"ID\"\n"
        "C;Y1;X2;K\"file\"\n"
        "C;Y1;X3;K\"pathTex\"\n"
        "C;Y1;X4;K\"pathTexDeath\"\n"
        "C;Y1;X5;K\"walkable\"\n"
        "C;Y2;X1;K\"LT05\"\n"
        "C;Y2;X2;K\"Doodads\\Terrain\\WoodBridgeLarge45\\WoodBridgeLarge45.mdx\"\n"
        "C;Y2;X3;K\"PathTextures\\CityBridgeLarge45.tga\"\n"
        "C;Y2;X4;K\"PathTextures\\CityBridgeLarge45Death.tga\"\n"
        "C;Y2;X5;K1\n"
        "E\n";
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *saved = G_SetSLKRows("DestructableData", rows);
    DestructableData_t const *bridge = G_DestructableData(MAKEFOURCC('L', 'T', '0', '5'));

    T_STREQ(bridge->file, "Doodads\\Terrain\\WoodBridgeLarge45\\WoodBridgeLarge45.mdx");
    T_STREQ(bridge->pathingTexture, "PathTextures\\CityBridgeLarge45.tga");
    T_STREQ(bridge->deathPathingTexture, "PathTextures\\CityBridgeLarge45Death.tga");
    T_ASSERT(bridge->walkable);

    G_SetSLKRows("DestructableData", saved);
    free_slk_rows(rows);
}

TEST(wc3_destructable, wood_bridge_uses_authoritative_animation_intervals) {
    animation_t animations[] = {
        { .name = "Stand", .interval = { 133, 1333 }, .flags = 0 },
        { .name = "Death", .interval = { 2000, 3000 }, .flags = 1 },
        { .name = "Birth", .interval = { 3333, 10000 }, .flags = 1 },
    };
    animation_t const *stand = G_SelectAnimationForProperties(animations, 3, "stand", NULL);
    animation_t const *death = G_SelectAnimationForProperties(animations, 3, "death", NULL);
    animation_t const *birth = G_SelectAnimationForProperties(animations, 3, "birth", NULL);

    T_NOT_NULL(stand);
    T_EQ(stand->interval[0], 133);
    T_EQ(stand->interval[1], 1333);
    T_EQ(stand->flags, 0);
    T_NOT_NULL(death);
    T_EQ(death->interval[0], 2000);
    T_EQ(death->interval[1], 3000);
    T_EQ(death->flags, 1);
    T_NOT_NULL(birth);
    T_EQ(birth->interval[0], 3333);
    T_EQ(birth->interval[1], 10000);
    T_EQ(birth->flags, 1);
}

TEST(wc3_destructable, placement_applies_life_flags_and_editor_id) {
    edict_t *dest = make_test_destructable(200.0f, 0.0f, 0.0f);
    doodad_t placement = {
        .flags = 2,
        .treeLife = 40,
        .unitID = 12345,
    };

    G_InitializeDestructablePlacement(dest, &placement);

    T_FEQ(dest->health.value, 80.0f, 0.01f);
    T_EQ(G_GetDestructable(dest)->editor_id, 12345);
    T_ASSERT(G_GetDestructable(dest)->placement_solid);
    T_ASSERT(G_GetDestructable(dest)->pathing_active);
    T_ASSERT(!(dest->s.renderfx & RF_HIDDEN));
    T_ASSERT(G_DestructableIsAttackable(dest));
}

TEST(wc3_destructable, hidden_nonsolid_placement_is_not_targetable) {
    edict_t *dest = make_test_destructable(100.0f, 0.0f, 0.0f);
    doodad_t placement = { .flags = 0, .treeLife = 100 };

    G_InitializeDestructablePlacement(dest, &placement);

    T_ASSERT(dest->s.renderfx & RF_HIDDEN);
    T_ASSERT(dest->s.flags & EF_NOT_SELECTABLE);
    T_ASSERT(!G_GetDestructable(dest) || !G_GetDestructable(dest)->placement_solid);
    T_ASSERT(!G_GetDestructable(dest) || !G_GetDestructable(dest)->pathing_active);
    T_ASSERT(!G_DestructableIsAttackable(dest));
}

TEST(wc3_destructable, generated_script_reuses_and_activates_hidden_placement) {
    doodad_t placement = { .flags = 0, .treeLife = 100, .unitID = 77 };
    edict_t *dest, *created;
    uint32_t count;

    setup_test_world();
    dest = make_test_destructable(100.0f, 64.0f, 96.0f);
    G_InitializeDestructablePlacement(dest, &placement);
    count = globals.num_edicts;
    G_SetDestructableScriptBinding(true);
    created = G_CreateDestructable(dest->class_id, 64.0f, 96.0f, 0.0f, 0.5f, 1.25f, 2);
    G_SetDestructableScriptBinding(false);

    T_ASSERT(created == dest);
    T_EQ(globals.num_edicts, count);
    T_ASSERT(G_GetDestructable(dest)->script_bound);
    T_ASSERT(G_GetDestructable(dest)->placement_solid);
    T_ASSERT(!(dest->s.renderfx & (RF_HIDDEN | RF_NO_SHADOW)));
    T_ASSERT(!(dest->s.flags & EF_NOT_SELECTABLE));
    T_FEQ(dest->health.value, dest->health.max_value, 0.01f);
    T_FEQ(dest->s.origin2.x, 64.0f, 0.01f);
    T_FEQ(dest->s.origin2.y, 96.0f, 0.01f);
}

TEST(wc3_destructable, instant_kill_cheat_makes_gate_damage_lethal) {
    edict_t *dest, *attacker;

    setup_test_world();
    dest = make_test_destructable(500.0f, 0.0f, 0.0f);
    dest->class_id = MAKEFOURCC('L', 'T', 'g', '1');
    dest->s.class_id = dest->class_id;
    dest->targtype = TARG_WALL;
    attacker = make_destructable_test_attacker(10.0f, 0.0f);
    attacker->s.player = 0;
    attacker->unit_state->attack1.targetsAllowed = 128u; /* TARGET_FLAG_WALL */
    game.clients[0].cheat_instant_kill = true;

    dest->s.renderfx |= RF_HIDDEN;
    T_Damage(dest, attacker, 1);
    T_ASSERT(!G_GetDestructable(dest) || !G_GetDestructable(dest)->dead);
    T_FEQ(dest->health.value, 499.0f, 0.01f);

    dest->s.renderfx &= ~RF_HIDDEN;
    T_Damage(dest, attacker, 1);

    T_ASSERT(G_GetDestructable(dest)->dead);
    T_FEQ(dest->health.value, 0.0f, 0.01f);
}

TEST(wc3_destructable, lethal_damage_does_not_require_die_callback) {
    edict_t *dest = make_test_destructable(25.0f, 0.0f, 0.0f);
    edict_t *attacker = make_destructable_test_attacker(10.0f, 0.0f);

    dest->die = NULL;
    T_Damage(dest, attacker, 25);

    T_ASSERT(G_GetDestructable(dest)->dead);
    T_FEQ(dest->health.value, 0.0f, 0.01f);
    T_ASSERT(dest->svflags & SVF_DEADMONSTER);
    T_ASSERT(dest->s.flags & EF_NOT_SELECTABLE);
    T_ASSERT(dest->s.renderfx & RF_NO_SHADOW);
    T_ASSERT(!(dest->s.renderfx & RF_HIDDEN));
    T_ASSERT(!G_DestructableIsAttackable(dest));
    T_NOT_NULL(dest->currentmove);
    T_STREQ(dest->currentmove->animation, "death");
}

static int death_callback_count;

static void count_death_callback(edict_t *self, edict_t *attacker) {
    (void)self;
    (void)attacker;
    death_callback_count++;
}

TEST(wc3_destructable, death_transition_event_and_callback_fire_once) {
    edict_t *dest = make_test_destructable(10.0f, 0.0f, 0.0f);
    edict_t *attacker = make_destructable_test_attacker(10.0f, 0.0f);

    death_callback_count = 0;
    dest->die = count_death_callback;
    T_Damage(dest, attacker, 10);
    T_Damage(dest, attacker, 10);
    G_KillDestructable(dest, attacker);

    T_EQ(death_callback_count, 1);
    T_EQ(level.events.write, 1);
    T_EQ(level.events.queue[0].type, EVENT_UNIT_DEATH);
    T_ASSERT(level.events.queue[0].edict == dest);
    T_ASSERT(level.events.queue[0].source == attacker);
}

TEST(wc3_destructable, smart_order_attacks_neutral_destructable) {
    edict_t *attacker = make_destructable_test_attacker(0.0f, 0.0f);
    edict_t *dest = make_test_destructable(50.0f, 32.0f, 0.0f);

    dest->s.player = PLAYER_NEUTRAL_PASSIVE;

    T_ASSERT(unit_issuetargetorder(attacker, "smart", dest));
    T_ASSERT(attacker->goalentity == dest);
    T_ASSERT(attacker->combatentity == dest);
}

TEST(wc3_destructable, smart_order_requires_destructable_target_mask) {
    edict_t *attacker = make_destructable_test_attacker(0.0f, 0.0f);
    edict_t *dest = make_test_destructable(50.0f, 32.0f, 0.0f);

    attacker->unit_state->attack1.targetsAllowed = 64u; /* TARGET_FLAG_TREE only */

    T_ASSERT(!unit_issuetargetorder(attacker, "smart", dest));
    T_ASSERT(attacker->goalentity == NULL);
}

TEST(wc3_destructable, tree_requires_explicit_attack) {
    edict_t *attacker = make_destructable_test_attacker(0.0f, 0.0f);
    edict_t *dest = make_test_destructable(50.0f, 32.0f, 0.0f);

    dest->targtype = TARG_TREE;
    /* Standard melee targs1 commonly contains debris but not tree. Retail
     * still lets explicit Attack cut a tree down. */
    attacker->unit_state->attack1.targetsAllowed = 256u; /* TARGET_FLAG_DEBRIS */

    T_ASSERT(!unit_issuetargetorder(attacker, "smart", dest));
    T_ASSERT(unit_issuetargetorder(attacker, "attack", dest));
    T_ASSERT(attacker->goalentity == dest);
}

TEST(wc3_destructable, explicit_attack_rejects_disallowed_destructable_class) {
    edict_t *attacker = make_destructable_test_attacker(0.0f, 0.0f);
    edict_t *dest = make_test_destructable(50.0f, 32.0f, 0.0f);

    dest->targtype = TARG_BRIDGE;
    attacker->unit_state->attack1.targetsAllowed = 256u; /* TARGET_FLAG_DEBRIS only */

    T_ASSERT(!unit_issuetargetorder(attacker, "smart", dest));
    T_ASSERT(!unit_issuetargetorder(attacker, "attack", dest));
    T_ASSERT(attacker->goalentity == NULL);
}

TEST(wc3_destructable, explicit_attack_accepts_allowed_bridge) {
    edict_t *attacker = make_destructable_test_attacker(0.0f, 0.0f);
    edict_t *dest = make_test_destructable(50.0f, 32.0f, 0.0f);

    dest->targtype = TARG_BRIDGE;
    attacker->unit_state->attack1.targetsAllowed = 1024u; /* TARGET_FLAG_BRIDGE */

    T_ASSERT(!unit_issuetargetorder(attacker, "smart", dest));
    T_ASSERT(unit_issuetargetorder(attacker, "attack", dest));
    T_ASSERT(attacker->goalentity == dest);
}

TEST(wc3_destructable, dead_remains_reject_attack_orders) {
    edict_t *attacker = make_destructable_test_attacker(0.0f, 0.0f);
    edict_t *dest = make_test_destructable(1.0f, 32.0f, 0.0f);

    G_KillDestructable(dest, attacker);

    T_ASSERT(!unit_issuetargetorder(attacker, "smart", dest));
    T_ASSERT(!unit_issuetargetorder(attacker, "attack", dest));
}

TEST(wc3_destructable, death_removes_alive_static_footprint) {
    uint8_t cells[8 * 8] = { 0 };
    vec2_t center = { 4.0f, 4.0f };
    edict_t *dest;

    setup_test_pathmap(8, 8, cells);
    dest = make_test_destructable(10.0f, center.x, center.y);
    CM_BakeStaticObstacles();
    T_ASSERT(!CM_PointIsPathableForRadius(&center, 0.0f));

    G_KillDestructable(dest, NULL);
    T_ASSERT(CM_PointIsPathableForRadius(&center, 0.0f));
}

TEST(wc3_destructable, death_replacement_pathing_remains_blocking) {
    uint8_t cells[8 * 8] = { 0 };
    vec2_t center = { 4.0f, 4.0f };
    edict_t *dest;

    setup_test_pathmap(8, 8, cells);
    dest = make_test_destructable(10.0f, center.x, center.y);
    G_AddDestructable(dest);
    G_GetDestructable(dest)->death_pathtex = (pathTex_t *)&destructable_blocked_death_pathtex;

    G_KillDestructable(dest, NULL);

    T_ASSERT(G_GetDestructable(dest)->pathing_active);
    T_ASSERT(dest->pathtex == (pathTex_t *)&destructable_blocked_death_pathtex);
    T_ASSERT(!CM_PointIsPathableForRadius(&center, 0.0f));
}

TEST(wc3_destructable, alive_walkable_bridge_opens_terrain_until_death) {
    static DestructableData_t const bridge_data = { .walkable = true };
    uint8_t cells[8 * 8] = { 0 };
    vec2_t center = { 4.0f, 4.0f };
    edict_t *bridge, *unit;

    cells[4 + 4 * 8] = 2; /* terrain no-walk under the bridge deck */
    setup_test_pathmap(8, 8, cells);
    bridge = make_test_destructable(10.0f, center.x, center.y);
    bridge->data.DestructableData = &bridge_data;
    G_AddDestructable(bridge);
    G_GetDestructable(bridge)->alive_pathtex = (pathTex_t *)&destructable_bridge_band_pathtex;
    G_GetDestructable(bridge)->death_pathtex = (pathTex_t *)&destructable_blocked_death_pathtex;
    bridge->pathtex = G_GetDestructable(bridge)->alive_pathtex;
    bridge->collision = G_GetDestructable(bridge)->alive_collision = 32.0f;
    /* Start on the clear deck lane; approaching from x=2 would cross the
     * authored rail at x=3 and should correctly be rejected. */
    unit = make_destructable_test_attacker(center.x, center.y - 1.0f);
    /* This assertion isolates bridge surface pathing; a one-cell deck cannot
     * fit a radius-one footprint without touching its authored rails. */
    unit->collision = 0.0f;
    G_RegisterGroundSurface(bridge);
    T_ASSERT(bridge->s.flags & EF_GROUND_SURFACE);

    CM_BakeStaticObstacles();
    T_ASSERT(CM_PointIsPathableForRadius(&center, 0.0f));
    T_ASSERT(M_MoveIsValid(unit, &center));

    G_KillDestructable(bridge, NULL);
    T_ASSERT(!(bridge->s.flags & EF_GROUND_SURFACE));
    T_ASSERT(!CM_PointIsPathableForRadius(&center, 0.0f));
}

TEST(wc3_destructable, alive_walkable_bridge_preserves_clear_padding_outside_rails) {
    static DestructableData_t const bridge_data = { .walkable = true };
    uint8_t cells[9 * 7];
    vec2_t center = { 4.0f, 3.0f };
    vec2_t deck = { 4.0f, 3.0f };
    vec2_t left_outside = { 2.0f, 3.0f };
    vec2_t right_outside = { 6.0f, 3.0f };
    vec2_t left_rail = { 3.0f, 3.0f };
    edict_t *bridge;

    memset(cells, 2, sizeof(cells)); /* river no-walk across the whole footprint */
    setup_test_pathmap(9, 7, cells);
    bridge = make_test_destructable(10.0f, center.x, center.y);
    bridge->data.DestructableData = &bridge_data;
    G_AddDestructable(bridge);
    G_GetDestructable(bridge)->alive_pathtex = (pathTex_t *)&destructable_bridge_band_pathtex;
    bridge->pathtex = G_GetDestructable(bridge)->alive_pathtex;
    bridge->targtype = TARG_BRIDGE;
    bridge->s.angle = (float)M_PI / 2.0f;

    CM_BakeStaticObstacles();

    T_ASSERT(CM_PointIsPathableForRadius(&deck, 0.0f));
    T_ASSERT(!CM_PointIsPathableForRadius(&left_rail, 0.0f));
    T_ASSERT(!CM_PointIsPathableForRadius(&left_outside, 0.0f));
    T_ASSERT(!CM_PointIsPathableForRadius(&right_outside, 0.0f));
}

TEST(wc3_destructable, human06_bridge_fixtures_cross_from_both_sides) {
    static DestructableData_t const bridge_data = { .walkable = true };

    FOR_LOOP(fixture_index, sizeof(human06_bridge_fixtures) / sizeof(human06_bridge_fixtures[0])) {
        human06_bridge_fixture_t const *fixture = &human06_bridge_fixtures[fixture_index];

        uint8_t cells[64 * 64];
        human06_bridge_pathtex_t pathtex = make_human06_bridge_pathtex(fixture);
        vec2_t axis = fixture->axis == BRIDGE_X ? MAKE(vec2_t, 0.0f, 1.0f) :
            fixture->axis == BRIDGE_Y ? MAKE(vec2_t, 1.0f, 0.0f) : MAKE(vec2_t, 1.0f, -1.0f);
        float const extent = fixture->axis == BRIDGE_DIAGONAL ? 192.0f : 320.0f;
        vec2_t from = MAKE(vec2_t, -extent * axis.x, -extent * axis.y);
        vec2_t to = fixture->axis == BRIDGE_DIAGONAL ? MAKE(vec2_t, 320.0f, -192.0f) :
            MAKE(vec2_t, extent * axis.x, extent * axis.y);
        edict_t *bridge, *goal;
        uint32_t generation;

        memset(cells, 2, sizeof(cells));
        reset_entities();
        setup_test_world();
        setup_test_pathmap(64, 64, cells);
        CM_SetupTestWorldBounds(&MAKE(box2_t, .min = {-1024.0f, -1024.0f}, .max = {1024.0f, 1024.0f}));
        bridge = make_test_destructable(2500.0f, 0.0f, 0.0f);
        bridge->class_id = fixture->id;
        bridge->s.class_id = fixture->id;
        bridge->s.origin2 = (vec2_t){ 0.0f, 0.0f };
        bridge->data.DestructableData = &bridge_data;
        G_AddDestructable(bridge);
        G_GetDestructable(bridge)->alive_pathtex = (pathTex_t *)&pathtex;
        bridge->pathtex = (pathTex_t *)&pathtex;
        bridge->targtype = TARG_BRIDGE;
        G_RegisterGroundSurface(bridge);
        CM_BakeStaticObstacles();

        T_ASSERT(CM_PointIsPathableForRadius(&from, 0.0f));
        T_ASSERT(CM_PointIsPathableForRadius(&to, 0.0f));
        T_ASSERT(CM_LineIsWalkableForRadius(&from, &to, 0.0f));
        T_ASSERT(CM_LineIsWalkableForRadius(&to, &from, 0.0f));

        goal = Waypoint_add(&to);
        generation = CM_BuildHeatmapForRadius(goal, 0.0f);
        T_ASSERT(generation);
        T_ASSERT(CM_FlowCanReach(generation, from.x, from.y));
        goal->s.origin2 = from;
        goal->s.origin.x = from.x;
        goal->s.origin.y = from.y;
        generation = CM_BuildHeatmapForRadius(goal, 0.0f);
        T_ASSERT(generation);
        T_ASSERT(CM_FlowCanReach(generation, to.x, to.y));
    }
}

/* Runtime Human06 YT20 at (-800,320) is authored at angle zero.  Its model
 * runs north-to-south, so the path texture's long axis must be stamped on Y. */
TEST(wc3_destructable, human06_yt20_runtime_bridge_crosses_north_to_south) {
    static DestructableData_t const bridge_data = { .walkable = true };
    human06_bridge_pathtex_t pathtex = make_human06_bridge_pathtex(&human06_bridge_fixtures[1]);
    uint8_t cells[64 * 64];
    vec2_t deck = { 4.0f, 0.0f }, from = { 19.0f, 732.0f }, to = { 4.0f, -718.0f };
    edict_t *bridge;

    memset(cells, 0, sizeof(cells));
    FOR_LOOP(y, 22) FOR_LOOP(x, 64) cells[x + (21 + y) * 64] = 2;
    reset_entities(); setup_test_world(); setup_test_pathmap(64, 64, cells);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = {-1024.0f, -1024.0f}, .max = {1024.0f, 1024.0f}));
    bridge = make_test_destructable(2500.0f, 0.0f, 0.0f);
    bridge->class_id = MAKEFOURCC('Y', 'T', '2', '0'); bridge->s.class_id = bridge->class_id;
    bridge->s.origin2 = (vec2_t){ 0.0f, 0.0f }; bridge->data.DestructableData = &bridge_data;
    G_AddDestructable(bridge);
    G_GetDestructable(bridge)->alive_pathtex = (pathTex_t *)&pathtex; bridge->pathtex = (pathTex_t *)&pathtex;
    bridge->targtype = TARG_BRIDGE; G_RegisterGroundSurface(bridge); CM_BakeStaticObstacles();

    T_ASSERT(CM_PointIsPathableForRadius(&deck, 0.0f));
    T_ASSERT(CM_LineIsWalkableForRadius(&from, &to, 32.0f));
}

TEST(wc3_destructable, bridge_path_texture_rotation_covers_all_quarter_turns) {
    static DestructableData_t const bridge_data = { .walkable = true };
    human06_bridge_pathtex_t pathtex = make_human06_bridge_pathtex(&human06_bridge_fixtures[1]);

    FOR_LOOP(angle, 4) {
        uint8_t cells[64 * 64];
        bool const vertical = !(angle & 1);
        vec2_t from = vertical ? MAKE(vec2_t, 0.0f, -900.0f) : MAKE(vec2_t, -900.0f, 0.0f);
        vec2_t to = vertical ? MAKE(vec2_t, 0.0f, 900.0f) : MAKE(vec2_t, 900.0f, 0.0f);
        edict_t *bridge;
        pathTexTransform_t transform;

        memset(cells, 0, sizeof(cells));
        if (vertical) FOR_LOOP(y, 32) FOR_LOOP(x, 64) cells[x + (y + 16) * 64] = 2;
        else FOR_LOOP(y, 64) FOR_LOOP(x, 32) cells[x + 16 + y * 64] = 2;
        reset_entities(); setup_test_world(); setup_test_pathmap(64, 64, cells);
        CM_SetupTestWorldBounds(&MAKE(box2_t, .min = {-1024.0f, -1024.0f}, .max = {1024.0f, 1024.0f}));
        bridge = make_test_destructable(2500.0f, 0.0f, 0.0f);
        bridge->class_id = MAKEFOURCC('Y', 'T', '2', '0'); bridge->s.class_id = bridge->class_id;
        bridge->s.origin2 = (vec2_t){ 0.0f, 0.0f }; bridge->s.angle = angle * (float)M_PI / 2.0f;
        bridge->data.DestructableData = &bridge_data;
        G_AddDestructable(bridge);
        G_GetDestructable(bridge)->alive_pathtex = (pathTex_t *)&pathtex; bridge->pathtex = (pathTex_t *)&pathtex;
        bridge->targtype = TARG_BRIDGE; G_RegisterGroundSurface(bridge); CM_BakeStaticObstacles();
        transform = CM_GetPathTexTransform(bridge);

        T_EQ(transform.turn, (angle + 1) % 4);
        T_EQ(transform.width, vertical ? 22 : 32);
        T_EQ(transform.height, vertical ? 32 : 22);
        T_ASSERT(CM_LineIsWalkableForRadius(&from, &to, 0.0f));
        G_KillDestructable(bridge, NULL);
        T_ASSERT(!CM_LineIsWalkableForRadius(&from, &to, 0.0f));
    }
}

TEST(wc3_destructable, gate_path_texture_rotation_covers_all_quarter_turns) {
    human06_bridge_pathtex_t pathtex = make_human06_bridge_pathtex(&human06_bridge_fixtures[1]);

    FOR_LOOP(angle, 4) {
        edict_t *gate;
        pathTexTransform_t transform;

        reset_entities();
        setup_test_world();
        gate = make_test_destructable(2500.0f, 0.0f, 0.0f);
        gate->class_id = MAKEFOURCC('D', 'T', 'g', '3');
        gate->s.class_id = gate->class_id;
        gate->s.angle = angle * (float)M_PI / 2.0f;
        G_AddDestructable(gate);
        G_GetDestructable(gate)->alive_pathtex = (pathTex_t *)&pathtex;
        gate->pathtex = (pathTex_t *)&pathtex;

        transform = CM_GetPathTexTransform(gate);

        T_EQ(transform.turn, (angle + 1) % 4);
        T_EQ(transform.width, !(angle & 1) ? 22 : 32);
        T_EQ(transform.height, !(angle & 1) ? 32 : 22);
    }
}

TEST(wc3_destructable, non_gate_path_texture_orientation_follows_facing_in_pathing) {
    typedef struct {
        uint16_t width, height;
        color32_t map[3];
    } path_blocker_texture_t;
    static path_blocker_texture_t const pathtex = {
        .width = 3,
        .height = 1,
        .map = { { 0, 0, 1, 255 }, { 0, 0, 1, 255 }, { 0, 0, 1, 255 } },
    };

    FOR_LOOP(angle, 4) {
        uint8_t cells[64 * 64] = { 0 };
        vec2_t const center = { 0.0f, 0.0f };
        vec2_t const along_x = { 32.0f, 0.0f };
        vec2_t const along_y = { 0.0f, 32.0f };
        edict_t *elevator;

        reset_entities();
        setup_test_world();
        setup_test_pathmap(64, 64, cells);
        CM_SetupTestWorldBounds(&MAKE(box2_t, .min = {-1024.0f, -1024.0f}, .max = {1024.0f, 1024.0f}));
        elevator = make_test_destructable(2500.0f, center.x, center.y);
        elevator->class_id = MAKEFOURCC('D', 'T', 'e', 'p');
        elevator->s.class_id = elevator->class_id;
        elevator->s.origin2 = center;
        elevator->s.angle = angle * (float)M_PI / 2.0f;
        G_AddDestructable(elevator);
        G_GetDestructable(elevator)->alive_pathtex = (pathTex_t *)&pathtex;
        elevator->pathtex = (pathTex_t *)&pathtex;

        CM_BakeStaticObstacles();

        if (angle & 1) {
            T_ASSERT(CM_PointIsPathableForRadius(&along_y, 0.0f));
            T_ASSERT(!CM_PointIsPathableForRadius(&along_x, 0.0f));
        } else {
            T_ASSERT(!CM_PointIsPathableForRadius(&along_y, 0.0f));
            T_ASSERT(CM_PointIsPathableForRadius(&along_x, 0.0f));
        }
    }
}

TEST(wc3_destructable, non_destructable_path_texture_keeps_axis_aligned_contract) {
    human06_bridge_pathtex_t pathtex = make_human06_bridge_pathtex(&human06_bridge_fixtures[1]);
    edict_t *building;
    pathTexTransform_t transform;

    reset_entities();
    setup_test_world();
    building = G_Spawn();
    building->class_id = MAKEFOURCC('h', 't', 'o', 'w');
    building->s.class_id = building->class_id;
    G_InitUnitOrders(building);
    building->svflags |= SVF_MONSTER;
    building->s.angle = (float)M_PI / 2.0f;
    building->pathtex = (pathTex_t *)&pathtex;

    transform = CM_GetPathTexTransform(building);

    T_EQ(transform.turn, 0);
    T_EQ(transform.width, 32);
    T_EQ(transform.height, 22);
}

TEST(wc3_destructable, completed_death_holds_authored_final_frame) {
    animation_t death = { .name = "Death", .interval = { 2000, 3000 }, .flags = 1 };
    edict_t *dest = make_test_destructable(10.0f, 0.0f, 0.0f);

    dest->aiflags |= AI_HOLD_FRAME;
    G_DestructableStartDeathAnimation(dest);
    T_ASSERT(!(dest->aiflags & AI_HOLD_FRAME));
    T_STREQ(dest->currentmove->animation, "death");

    dest->animation = &death;
    dest->s.frame = 2900;
    tree_decay1(dest);

    T_ASSERT(dest->aiflags & AI_HOLD_FRAME);
    T_EQ(dest->s.frame, 2999);

    G_DestructableStartAliveAnimation(dest, false);
    T_ASSERT(!(dest->aiflags & AI_HOLD_FRAME));
    T_STREQ(dest->currentmove->animation, "stand");
}

TEST(wc3_destructable, placement_retains_inline_drop_sets) {
    droppableItem_t entries[] = {
        { MAKEFOURCC('r', 'a', 't', 'f'), 100 },
    };
    droppableItemSet_t sets[] = {
        { 1, entries },
    };
    doodad_t placement = {
        .flags = 2,
        .treeLife = 100,
        .droppedItemSetPtr = (uint32_t)-1,
        .num_droppedItemSets = 1,
        .droppableItemSets = sets,
    };
    edict_t *dest = make_test_destructable(100.0f, 0.0f, 0.0f);

    G_InitializeDestructablePlacement(dest, &placement);

    T_ASSERT(G_GetDestructable(dest)->drop_sets == sets);
    T_EQ(ARRAY_COUNT(G_GetDestructable(dest)->drop_sets), 1);
    T_EQ(G_GetDestructable(dest)->item_table, (uint32_t)-1);
    T_ASSERT(!G_GetDestructable(dest) || !G_GetDestructable(dest)->loot_processed);
}

TEST(wc3_destructable, weighted_inline_drop_selection_honors_boundaries_and_remainder) {
    droppableItem_t entries[] = {
        { MAKEFOURCC('r', 'a', 't', 'f'), 30 },
        { MAKEFOURCC('r', 'd', 'e', '2'), 20 },
    };

    T_EQ(G_SelectDropItem(entries, 2, 0), entries[0].itemID);
    T_EQ(G_SelectDropItem(entries, 2, 29), entries[0].itemID);
    T_EQ(G_SelectDropItem(entries, 2, 30), entries[1].itemID);
    T_EQ(G_SelectDropItem(entries, 2, 49), entries[1].itemID);
    T_EQ(G_SelectDropItem(entries, 2, 50), 0);
    T_EQ(G_SelectDropItem(entries, 2, 99), 0);
    T_EQ(G_SelectDropItem(entries, 2, 100), 0);
}

TEST(wc3_destructable, death_spawns_each_inline_result_once_as_world_item) {
    droppableItem_t first_entries[] = {
        { MAKEFOURCC('r', 'a', 't', 'f'), 100 },
    };
    droppableItem_t second_entries[] = {
        { MAKEFOURCC('r', 'd', 'e', '2'), 100 },
    };
    droppableItemSet_t sets[] = {
        { 1, first_entries },
        { 1, second_entries },
    };
    doodad_t placement = {
        .flags = 2,
        .treeLife = 100,
        .droppedItemSetPtr = (uint32_t)-1,
        .num_droppedItemSets = 2,
        .droppableItemSets = sets,
    };
    edict_t *dest;
    edict_t *first;
    edict_t *second;
    uint32_t first_item;

    setup_test_world();
    dest = make_test_destructable(10.0f, 100.0f, 200.0f);
    G_InitializeDestructablePlacement(dest, &placement);
    first_item = globals.num_edicts;

    T_ASSERT(G_KillDestructable(dest, NULL));
    T_EQ(globals.num_edicts, first_item + 2);
    first = &g_edicts[first_item];
    second = &g_edicts[first_item + 1];
    T_EQ(first->class_id, first_entries[0].itemID);
    T_EQ(second->class_id, second_entries[0].itemID);
    T_ASSERT(G_IsItem(first) && G_IsItem(second));
    T_ASSERT(G_GetItem(first)->in_world && G_GetItem(second)->in_world);
    T_EQ(first->s.player, PLAYER_NEUTRAL_PASSIVE);
    T_EQ(second->s.player, PLAYER_NEUTRAL_PASSIVE);
    T_ASSERT(Vector2_distance(&first->s.origin2, &second->s.origin2) > 0.0f);
    T_ASSERT(G_GetDestructable(dest)->loot_processed);

    T_ASSERT(!G_KillDestructable(dest, NULL));
    G_SpawnDestructableLoot(dest);
    T_EQ(globals.num_edicts, first_item + 2);
}

TEST(wc3_destructable, empty_probability_remainder_spawns_no_item) {
    droppableItem_t entries[] = {
        { MAKEFOURCC('r', 'a', 't', 'f'), 0 },
    };
    droppableItemSet_t sets[] = {
        { 1, entries },
    };
    doodad_t placement = {
        .flags = 2,
        .treeLife = 100,
        .droppedItemSetPtr = (uint32_t)-1,
        .num_droppedItemSets = 1,
        .droppableItemSets = sets,
    };
    edict_t *dest;
    uint32_t before;

    setup_test_world();
    dest = make_test_destructable(10.0f, 100.0f, 200.0f);
    G_InitializeDestructablePlacement(dest, &placement);
    before = globals.num_edicts;

    T_ASSERT(G_KillDestructable(dest, NULL));
    T_EQ(globals.num_edicts, before);
    T_ASSERT(G_GetDestructable(dest)->loot_processed);
}

TEST(wc3_destructable, weighted_random_table_selection_honors_boundaries_and_remainder) {
    mapRandomItem_t entries[] = {
        { 30, MAKEFOURCC('r', 'a', 't', 'f') },
        { 20, MAKEFOURCC('r', 'd', 'e', '2') },
    };
    mapRandomItem_t saturated[] = {
        { 150, MAKEFOURCC('r', 'a', 't', 'f') },
    };

    T_EQ(G_SelectRandomTableItem(entries, 2, 0), entries[0].itemID);
    T_EQ(G_SelectRandomTableItem(entries, 2, 29), entries[0].itemID);
    T_EQ(G_SelectRandomTableItem(entries, 2, 30), entries[1].itemID);
    T_EQ(G_SelectRandomTableItem(entries, 2, 49), entries[1].itemID);
    T_EQ(G_SelectRandomTableItem(entries, 2, 50), 0);
    T_EQ(G_SelectRandomTableItem(entries, 2, 99), 0);
    T_EQ(G_SelectRandomTableItem(entries, 2, 100), 0);
    T_EQ(G_SelectRandomTableItem(saturated, 1, 99), saturated[0].itemID);
}

TEST(wc3_destructable, random_item_table_lookup_uses_table_number) {
    mapRandomItemTable_t tables[] = {
        { .tableNumber = 7 },
        { .tableNumber = 42 },
    };
    mapInfo_t *mapinfo;

    setup_test_world();
    mapinfo = (mapInfo_t *)level.mapinfo;
    mapinfo->num_randomItems = 2;
    mapinfo->randomItems = tables;

    T_ASSERT(G_FindRandomItemTable(42) == &tables[1]);
    T_NULL(G_FindRandomItemTable(1));
    T_NULL(G_FindRandomItemTable((uint32_t)-1));
}

TEST(wc3_destructable, death_spawns_map_table_sets_once_as_world_items) {
    mapRandomItem_t first_items[] = {
        { 100, MAKEFOURCC('r', 'a', 't', 'f') },
    };
    mapRandomItem_t second_items[] = {
        { 100, MAKEFOURCC('r', 'd', 'e', '2') },
    };
    mapRandomItemSet_t sets[] = {
        { 1, first_items },
        { 1, second_items },
    };
    mapRandomItemTable_t tables[] = {
        { .tableNumber = 3 },
        { .tableNumber = 42, .num_sets = 2, .sets = sets },
    };
    doodad_t placement = {
        .flags = 2,
        .treeLife = 100,
        .droppedItemSetPtr = 42,
    };
    mapInfo_t *mapinfo;
    edict_t *dest;
    uint32_t first_item;

    setup_test_world();
    mapinfo = (mapInfo_t *)level.mapinfo;
    mapinfo->num_randomItems = 2;
    mapinfo->randomItems = tables;
    dest = make_test_destructable(10.0f, 100.0f, 200.0f);
    G_InitializeDestructablePlacement(dest, &placement);
    first_item = globals.num_edicts;

    T_ASSERT(G_KillDestructable(dest, NULL));
    T_EQ(globals.num_edicts, first_item + 2);
    T_EQ(g_edicts[first_item].class_id, first_items[0].itemID);
    T_EQ(g_edicts[first_item + 1].class_id, second_items[0].itemID);
    T_ASSERT(G_IsItem(&g_edicts[first_item]));
    T_ASSERT(G_IsItem(&g_edicts[first_item + 1]));

    G_SpawnDestructableLoot(dest);
    T_EQ(globals.num_edicts, first_item + 2);
}

TEST(wc3_destructable, missing_random_item_table_spawns_nothing) {
    doodad_t placement = {
        .flags = 2,
        .treeLife = 100,
        .droppedItemSetPtr = 999,
    };
    edict_t *dest;
    uint32_t before;

    setup_test_world();
    dest = make_test_destructable(10.0f, 100.0f, 200.0f);
    G_InitializeDestructablePlacement(dest, &placement);
    before = globals.num_edicts;

    T_ASSERT(G_KillDestructable(dest, NULL));
    T_EQ(globals.num_edicts, before);
    T_ASSERT(G_GetDestructable(dest)->loot_processed);
}

TEST(wc3_destructable, empty_encoded_and_invalid_table_entries_spawn_nothing) {
    mapRandomItem_t encoded_items[] = {
        { 100, MAKEFOURCC('Y', 'Y', 'I', '0') },
    };
    mapRandomItem_t invalid_items[] = {
        { 100, MAKEFOURCC('z', 'z', 'z', 'z') },
    };
    mapRandomItemSet_t sets[] = {
        { 0, NULL },
        { 1, encoded_items },
        { 1, invalid_items },
    };
    mapRandomItemTable_t table = {
        .tableNumber = 9,
        .num_sets = 3,
        .sets = sets,
    };
    doodad_t placement = {
        .flags = 2,
        .treeLife = 100,
        .droppedItemSetPtr = 9,
    };
    mapInfo_t *mapinfo;
    edict_t *dest;
    uint32_t before;

    setup_test_world();
    mapinfo = (mapInfo_t *)level.mapinfo;
    mapinfo->num_randomItems = 1;
    mapinfo->randomItems = &table;
    dest = make_test_destructable(10.0f, 100.0f, 200.0f);
    G_InitializeDestructablePlacement(dest, &placement);
    before = globals.num_edicts;

    T_ASSERT(G_KillDestructable(dest, NULL));
    T_EQ(globals.num_edicts, before);
    T_ASSERT(G_GetDestructable(dest)->loot_processed);
}

TEST(wc3_destructable, silent_dead_state_has_no_event_or_loot) {
    edict_t *dest = make_test_destructable(100.0f, 0.0f, 0.0f);

    T_ASSERT(G_SetDestructableDeadState(dest, false));
    T_ASSERT(G_GetDestructable(dest)->dead);
    T_ASSERT(G_GetDestructable(dest)->loot_processed);
    T_EQ(level.events.write, 0);
    T_FEQ(dest->health.value, 0.0f, 0.01f);
}

TEST(wc3_destructable, restore_reenables_targeting_pathing_and_second_death) {
    edict_t *dest = make_test_destructable(100.0f, 4.0f, 4.0f);
    edict_t *attacker = make_destructable_test_attacker(8.0f, 4.0f);

    T_ASSERT(G_KillDestructable(dest, attacker));
    T_ASSERT(G_RestoreDestructable(dest, 150.0f, true));
    T_ASSERT(!G_GetDestructable(dest) || !G_GetDestructable(dest)->dead);
    T_ASSERT(!G_GetDestructable(dest) || !G_GetDestructable(dest)->loot_processed);
    T_ASSERT(!(dest->svflags & SVF_DEADMONSTER));
    T_ASSERT(!(dest->s.flags & EF_NOT_SELECTABLE));
    T_ASSERT(!(dest->s.renderfx & RF_NO_SHADOW));
    T_ASSERT(G_GetDestructable(dest)->pathing_active);
    T_ASSERT(G_DestructableIsAttackable(dest));
    T_FEQ(dest->health.value, 100.0f, 0.01f);
    T_NOT_NULL(dest->currentmove);
    T_STREQ(dest->currentmove->animation, "birth");

    T_ASSERT(G_KillDestructable(dest, attacker));
    T_EQ(level.events.write, 2);
    T_ASSERT(level.events.queue[1].source == attacker);
}

TEST(wc3_destructable, set_life_uses_death_and_restore_transitions) {
    edict_t *dest = make_test_destructable(100.0f, 0.0f, 0.0f);

    T_ASSERT(G_SetDestructableLife(dest, 0.0f));
    T_ASSERT(G_GetDestructable(dest)->dead);
    T_EQ(level.events.write, 1);
    T_NULL(level.events.queue[0].source);

    T_ASSERT(G_SetDestructableLife(dest, 40.0f));
    T_ASSERT(!G_GetDestructable(dest) || !G_GetDestructable(dest)->dead);
    T_FEQ(dest->health.value, 40.0f, 0.01f);
    T_STREQ(dest->currentmove->animation, "stand");
    T_EQ(level.events.write, 1);
}

TEST(wc3_destructable, remove_bypasses_death_event_and_loot) {
    edict_t *dest = make_test_destructable(100.0f, 0.0f, 0.0f);

    T_ASSERT(G_RemoveDestructable(dest));
    T_ASSERT(!dest->inuse);
    T_EQ(level.events.write, 0);
}

TEST(wc3_destructable, scripted_lifecycle_natives_use_authoritative_state) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"ID\"\n"
        "C;Y1;X2;K\"file\"\n"
        "C;Y1;X3;K\"targType\"\n"
        "C;Y1;X4;K\"HP\"\n"
        "C;Y1;X5;K\"radius\"\n"
        "C;Y2;X1;K\"B004\"\n"
        "C;Y2;X2;K\"Doodads\\Test\\Test\"\n"
        "C;Y2;X3;K\"debris\"\n"
        "C;Y2;X4;K100\n"
        "C;Y2;X5;K16\n"
        "E\n";
    slkTestData_t *rows = parse_slk_string(slk);
    edict_t *dest;

    setup_test_world();
    slkTestData_t *saved = G_SetSLKRows("DestructableData", rows);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  destructable scriptedDest = null\n"
        "  integer scriptedDeaths = 0\n"
        "endglobals\n"
        "function onScriptedDeath takes nothing returns nothing\n"
        "  set scriptedDeaths = scriptedDeaths + 1\n"
        "  call BJassAssert(GetTriggerWidget() == scriptedDest, \"wrong destructable widget\")\n"
        "  call BJassAssert(GetTriggerDestructable() == scriptedDest, \"wrong trigger destructable\")\n"
        "  call BJassAssert(GetKillingUnit() == null, \"scripted kill has a killer\")\n"
        "endfunction\n"
        "function verifyScriptedDeath takes nothing returns nothing\n"
        "  call BJassAssert(scriptedDeaths == 1, \"scripted death event count\")\n"
        "endfunction\n"
        "function removeScriptedDest takes nothing returns nothing\n"
        "  call RemoveDestructable(scriptedDest)\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  local trigger t = CreateTrigger()\n"
        "  set scriptedDest = CreateDeadDestructable('B004', 64.0, 64.0, 0.0, 1.0, 0)\n"
        "  call BJassAssert(scriptedDest != null, \"dead creation returned null\")\n"
        "  call BJassAssert(GetDestructableLife(scriptedDest) == 0.0, \"dead creation has life\")\n"
        "  call DestructableRestoreLife(scriptedDest, 60.0, true)\n"
        "  call BJassAssert(GetDestructableLife(scriptedDest) == 60.0, \"restore life failed\")\n"
        "  call TriggerRegisterDeathEvent(t, scriptedDest)\n"
        "  call TriggerAddAction(t, function onScriptedDeath)\n"
        "  call KillDestructable(scriptedDest)\n"
        "endfunction\n"));

    dest = NULL;
    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].class_id == MAKEFOURCC('B', '0', '0', '4')) {
            dest = &g_edicts[i];
            break;
        }
    }

    T_NOT_NULL(dest);
    T_ASSERT(G_GetDestructable(dest)->dead);
    T_ASSERT(G_GetDestructable(dest)->loot_processed);
    T_FEQ(dest->health.value, 0.0f, 0.01f);
    T_EQ(level.events.write, 1);

    G_RunEvents();
    jass_runevents(level.vm);
    jass_callbyname(level.vm, "verifyScriptedDeath", true);
    jass_runevents(level.vm);
    T_ASSERT(!jass_rterror_pending(level.vm));

    jass_callbyname(level.vm, "removeScriptedDest", true);
    jass_runevents(level.vm);
    T_ASSERT(!dest->inuse);

    G_SetSLKRows("DestructableData", saved);
    free_slk_rows(rows);
}

TEST(wc3_destructable, enum_filter_getter_tracks_and_restores_nested_destructables) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"ID\"\n"
        "C;Y1;X2;K\"file\"\n"
        "C;Y1;X3;K\"targType\"\n"
        "C;Y1;X4;K\"HP\"\n"
        "C;Y1;X5;K\"radius\"\n"
        "C;Y2;X1;K\"B004\"\n"
        "C;Y2;X2;K\"Doodads\\Test\\Test\"\n"
        "C;Y2;X3;K\"debris\"\n"
        "C;Y2;X4;K100\n"
        "C;Y2;X5;K16\n"
        "E\n";
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *saved;

    setup_test_world();
    saved = G_SetSLKRows("DestructableData", rows);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  destructable outerDest = null\n"
        "  destructable nestedDest = null\n"
        "  rect outerRect = null\n"
        "  rect nestedRect = null\n"
        "  integer enumKills = 0\n"
        "endglobals\n"
        "function CheckNestedDestructable takes nothing returns nothing\n"
        "  call BJassAssert(GetFilterDestructable() == GetEnumDestructable(), \"nested filter getter mismatch\")\n"
        "  set nestedDest = GetFilterDestructable()\n"
        "endfunction\n"
        "function KillEnumeratedDestructable takes nothing returns nothing\n"
        "  local destructable current = GetFilterDestructable()\n"
        "  call BJassAssert(current == GetEnumDestructable(), \"filter getter did not expose enum destructable\")\n"
        "  if nestedDest == null then\n"
        "    set outerDest = current\n"
        "    call EnumDestructablesInRect(nestedRect, null, function CheckNestedDestructable)\n"
        "    call BJassAssert(GetFilterDestructable() == outerDest, \"nested enumeration lost outer destructable\")\n"
        "  endif\n"
        "  if GetDestructableLife(current) > 0.0 then\n"
        "    set enumKills = enumKills + 1\n"
        "    call KillDestructable(GetEnumDestructable())\n"
        "  endif\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  call CreateDestructable('B004', 0.0, 0.0, 0.0, 1.0, 0)\n"
        "  call CreateDestructable('B004', 64.0, 0.0, 0.0, 1.0, 0)\n"
        "  set outerRect = Rect(-16.0, -16.0, 80.0, 16.0)\n"
        "  set nestedRect = Rect(48.0, -16.0, 80.0, 16.0)\n"
        "  call EnumDestructablesInRect(outerRect, null, function KillEnumeratedDestructable)\n"
        "  call BJassAssert(enumKills == 2, \"both destructables were not killed\")\n"
        "  call BJassAssert(nestedDest != null, \"nested destructable was not enumerated\")\n"
        "  call BJassAssert(GetEnumDestructable() == null, \"enum destructable leaked after enumeration\")\n"
        "  call BJassAssert(GetFilterDestructable() == null, \"filter destructable leaked after enumeration\")\n"
        "  call RemoveRect(outerRect)\n"
        "  call RemoveRect(nestedRect)\n"
        "endfunction\n"));

    G_SetSLKRows("DestructableData", saved);
    free_slk_rows(rows);
}

TEST(wc3_destructable, set_animation_selects_only_resolved_model_sequences) {
    static cstring_t const slk =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"ID\"\n"
        "C;Y1;X2;K\"file\"\n"
        "C;Y1;X3;K\"targType\"\n"
        "C;Y1;X4;K\"HP\"\n"
        "C;Y1;X5;K\"radius\"\n"
        "C;Y2;X1;K\"B004\"\n"
        "C;Y2;X2;K\"Units/Creeps/Medivh/Medivh.mdx\"\n"
        "C;Y2;X3;K\"debris\"\n"
        "C;Y2;X4;K100\n"
        "C;Y2;X5;K16\n"
        "E\n";
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *saved;
    edict_t *valid = NULL, *missing = NULL, *fast = NULL;

    setup_test_world();
    saved = G_SetSLKRows("DestructableData", rows);
    T_ASSERT(run_test_jass(
        "globals\n"
        "  destructable validDest = null\n"
        "  destructable missingDest = null\n"
        "  destructable fastDest = null\n"
        "endglobals\n"
        "function main takes nothing returns nothing\n"
        "  set validDest = CreateDestructable('B004', 64.0, 64.0, 0.0, 1.0, 0)\n"
        "  set missingDest = CreateDestructable('B004', 128.0, 64.0, 0.0, 1.0, 0)\n"
        "  set fastDest = CreateDestructable('B004', 192.0, 64.0, 0.0, 1.0, 0)\n"
        "  call SetDestructableAnimation(validDest, \"stand alternate\")\n"
        "  call QueueDestructableAnimation(validDest, \"stand\")\n"
        "  call SetDestructableAnimationSpeed(validDest, 0.0)\n"
        "  call SetDestructableAnimationSpeed(null, 2.0)\n"
        "  call SetDestructableOccluderHeight(validDest, 256.0)\n"
        "  call BJassAssert(GetDestructableOccluderHeight(validDest) == 256.0, \"elevator height not retained\")\n"
        "  call SetDestructableAnimation(missingDest, \"death alternate\")\n"
        "  call SetDestructableAnimationSpeed(missingDest, 2.0)\n"
        "  call SetDestructableAnimation(fastDest, \"stand alternate\")\n"
        "  call SetDestructableAnimationSpeed(fastDest, 2.0)\n"
        "endfunction\n"
        "function halfSpeed takes nothing returns nothing\n"
        "  call SetDestructableAnimationSpeed(validDest, 0.5)\n"
        "endfunction\n"
        "function resetSpeed takes nothing returns nothing\n"
        "  call SetDestructableAnimationSpeed(validDest, 1.0)\n"
        "endfunction\n"
        "function negativeSpeed takes nothing returns nothing\n"
        "  call SetDestructableAnimationSpeed(validDest, -1.0)\n"
        "endfunction\n"));

    FOR_LOOP(i, globals.num_edicts) {
        edict_t *ent = &g_edicts[i];
        if (!G_IsDestructable(ent) || ent->class_id != MAKEFOURCC('B', '0', '0', '4')) continue;
        if (ent->s.origin2.x == 64.0f) valid = ent;
        if (ent->s.origin2.x == 128.0f) missing = ent;
        if (ent->s.origin2.x == 192.0f) fast = ent;
    }
    T_NOT_NULL(valid); T_NOT_NULL(missing); T_NOT_NULL(fast);
    if (valid && missing && fast) {
        T_STREQ(valid->animation_request, "stand alternate");
        T_STREQ(valid->queued_animation, "stand");
        T_FEQ(valid->animation_speed, 0.0f, 0.001f);
        T_FEQ(missing->animation_speed, 2.0f, 0.001f);
        T_FEQ(fast->animation_speed, 2.0f, 0.001f);
        T_FEQ(G_GetDestructable(valid)->occluder_height, 256.0f, 0.001f);
        T_STREQ(missing->animation_request, "death alternate");
        T_NULL(missing->animation);
        T_ASSERT(!G_UnitHasFlag(missing, UNIT_FLAG_ANIMATION_OVERRIDE));
        T_NOT_NULL(valid->animation);
        T_NOT_NULL(fast->animation);
        if (valid->animation) {
            T_STREQ(valid->animation->name, "Stand Alternate");
            T_EQ(valid->s.frame, valid->animation->interval[0]);
            T_ASSERT(G_UnitHasFlag(valid, UNIT_FLAG_ANIMATION_OVERRIDE));
            /* A frozen clip must remain in place through the real scheduler. */
            G_RunEntities();
            T_EQ(valid->s.frame, valid->animation->interval[0]);
            if (fast->animation)
                T_EQ(fast->s.frame, fast->animation->interval[0] + (uint32_t)(FRAMETIME * 2.0f));
            T_STREQ(valid->queued_animation, "stand");
            jass_callbyname(level.vm, "halfSpeed", true);
            jass_runevents(level.vm);
            T_ASSERT(!jass_rterror_pending(level.vm));
            T_FEQ(valid->animation_speed, 0.5f, 0.001f);
            G_RunEntities();
            T_EQ(valid->s.frame, valid->animation->interval[0] + (uint32_t)(FRAMETIME * 0.5f));
            valid->s.frame = valid->animation->interval[1] - 1;
            /* Exercise the live per-frame dispatch, not only the queue helper. */
            G_RunEntities();
            T_STREQ(valid->animation_request, "stand");
            T_STREQ(valid->queued_animation, "");
            T_NOT_NULL(valid->animation);
            if (valid->animation) T_EQ(valid->s.frame, valid->animation->interval[0]);
            T_FEQ(valid->animation_speed, 0.5f, 0.001f); /* queued clip preserves the multiplier */
            jass_callbyname(level.vm, "negativeSpeed", true);
            jass_runevents(level.vm);
            T_ASSERT(!jass_rterror_pending(level.vm));
            T_FEQ(valid->animation_speed, 0.0f, 0.001f);
            jass_callbyname(level.vm, "resetSpeed", true);
            jass_runevents(level.vm);
            T_ASSERT(!jass_rterror_pending(level.vm));
            T_FEQ(valid->animation_speed, 1.0f, 0.001f);
        }
    }

    G_SetSLKRows("DestructableData", saved);
    free_slk_rows(rows);
}

TEST(wc3_destructable, orc07_gemstone_restores_named_bridge) {
    static char const *slk =
        "ID;PWXL;N;E\n"
        "C;Y1;X1;K\"ID\"\n"
        "C;Y1;X2;K\"file\"\n"
        "C;Y1;X3;K\"targType\"\n"
        "C;Y1;X4;K\"HP\"\n"
        "C;Y1;X5;K\"radius\"\n"
        "C;Y1;X6;K\"walkable\"\n"
        "C;Y2;X1;K\"DTsb\"\n"
        "C;Y2;X2;K\"Doodads\\Test\\Test\"\n"
        "C;Y2;X3;K\"bridge\"\n"
        "C;Y2;X4;K2500\n"
        "C;Y2;X5;K16\n"
        "C;Y2;X6;K1\n"
        "E\n";
    char script[] =
        "globals\n"
        "  destructable gg_dest_DTsb_0099 = null\n"
        "  destructable bj_lastCreatedDestructable = null\n"
        "endglobals\n"
        "function GetLastCreatedDestructable takes nothing returns destructable\n"
        "  return bj_lastCreatedDestructable\n"
        "endfunction\n"
        "function Trig_GemstoneReturned_Actions takes nothing returns nothing\n"
        /* Exact restore call from the extracted Orc07 war3map.j. */
        "  call DestructableRestoreLife( gg_dest_DTsb_0099, GetDestructableMaxLife(GetLastCreatedDestructable()), true )\n"
        "endfunction\n"
        "function main takes nothing returns nothing\n"
        "  set gg_dest_DTsb_0099 = CreateDestructable('DTsb', 64.0, 64.0, 0.0, 1.0, 0)\n"
        "  call SetDestructableLife(gg_dest_DTsb_0099, 0.0)\n"
        "  call Trig_GemstoneReturned_Actions()\n"
        "  call BJassAssert(GetDestructableLife(gg_dest_DTsb_0099) > 0.0, \"Orc07 bridge remained dead after gemstone return\")\n"
        "endfunction\n";
    char formatted_script[] =
        "function Trig_GemstoneReturned_Actions takes nothing returns nothing\n"
        "  call DestructableRestoreLife (\n"
        "    gg_dest_DTsb_0099,\n"
        "    GetDestructableMaxLife (\n"
        "      GetLastCreatedDestructable ( )\n"
        "    ), true )\n"
        "endfunction\n";
    char unrelated_script[] = "function Other_Actions takes nothing returns nothing\nendfunction\n";
    char unchanged_script[sizeof(unrelated_script)];
    slkTestData_t *rows = parse_slk_string(slk);
    slkTestData_t *saved;
    edict_t *bridge = NULL;

    setup_test_world();
    saved = G_SetSLKRows("DestructableData", rows);
    T_ASSERT(G_TestFixOrc07BridgeRestoreScript(script));
    T_ASSERT(G_TestFixOrc07BridgeRestoreScript(script));
    T_ASSERT(strstr(script, "GetDestructableMaxLife(gg_dest_DTsb_0099") != NULL);
    T_NULL(strstr(script, "GetDestructableMaxLife(GetLastCreatedDestructable())"));
    T_ASSERT(G_TestFixOrc07BridgeRestoreScript(formatted_script));
    T_ASSERT(strstr(formatted_script, "GetDestructableMaxLife (\n") != NULL);
    memcpy(unchanged_script, unrelated_script, sizeof(unrelated_script));
    T_ASSERT(!G_TestFixOrc07BridgeRestoreScript(unrelated_script));
    T_STREQ(unrelated_script, unchanged_script);
    T_ASSERT(run_test_jass(script));

    FOR_LOOP(i, globals.num_edicts) {
        if (g_edicts[i].class_id == MAKEFOURCC('D', 'T', 's', 'b')) {
            bridge = &g_edicts[i];
            break;
        }
    }
    T_NOT_NULL(bridge);
    T_ASSERT(!G_GetDestructable(bridge) || !G_GetDestructable(bridge)->dead);
    T_ASSERT(G_DestructableIsWalkable(bridge));
    T_FEQ(bridge->health.value, 2500.0f, 0.01f);
    G_SetSLKRows("DestructableData", saved);
    free_slk_rows(rows);
}


TEST(wc3_jungle, zero_scale_destructable_keeps_its_handle_but_not_a_visible_model) {
    setup_test_world();
    edict_t *dest = make_test_destructable(100.0f, 64.0f, 96.0f);
    T_ASSERT(globals.CanSeeEntity(0, dest));
    G_ActivateScriptedDestructable(dest, 64.0f, 96.0f, 1.5f, 0, 0.0f, 0);
    T_ASSERT(dest->inuse && G_IsDestructable(dest));
    T_ASSERT(!globals.CanSeeEntity(0, dest));
    T_ASSERT(dest->health.value == 100.0f);
    G_ActivateScriptedDestructable(dest, 64.0f, 96.0f, 1.5f, 0, 2.0f, 0);
    T_ASSERT(globals.CanSeeEntity(0, dest));
}

#endif /* BZ_TESTS */
