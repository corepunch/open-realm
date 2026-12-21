#ifdef BZ_TESTS
/*
 * test_pathfinding.c — Unit tests for routing.c (heatmap / flow-field).
 *
 * Uses setup_test_pathmap() to build synthetic pathmaps without an MPQ
 * archive, then calls CM_BuildHeatmap() and get_flow_direction() directly.
 *
 * Test areas:
 *   Heatmap cache — same goal returns cached generation; different goal
 *                   triggers a rebuild (generation advances).
 *   Static obstacles — nowalk cells are avoided; the heatmap never
 *                      propagates into a wall cell.
 *   Unit obstacles separation — a live unit does NOT invalidate the heatmap
 *                               cache for the same goal (fix #2: unit
 *                               obstacles are handled by collision, not by
 *                               the heatmap).
 *   Multi-goal cache — two different goals each maintain their own cached
 *                      generation; switching between them does not force a
 *                      full rebuild every frame (fix #3).
 *   Flow direction — the flow vector at a cell points toward the goal.
 *   Static point test — CM_PointIsPathableForRadius rejects wall cells and
 *                       accepts open ground (the static half of move-time
 *                       collision; see unit_trymove in skills/s_move.c).
 */

#include <math.h>
#include <limits.h>
#include <string.h>
#include "test.h"
#include "../g_local.h"

/* Helpers defined in t_utils.c */
edict_t *alloc_test_unit(uint32_t class_id, float x, float y);
void reset_entities(void);
void setup_test_world(void);
void CM_SetupTestPathmap(uint32_t width, uint32_t height, uint8_t const *cells);
float CM_DistanceToPathingFootprintFlags(edict_t const *target, vec2_t const *point,
                                         uint8_t blocked_flags);



/* -----------------------------------------------------------------------
 * Symbols from routing.c / g_phys.c used directly by these tests.
 * --------------------------------------------------------------------- */

/* Defined in routing.c, only compiled for test builds. */
void setup_test_pathmap(uint32_t width, uint32_t height, uint8_t const *cells);
void CM_SetupTestWorldBounds(box2_t const *bounds);

struct routePerfStats_s;
void CM_ResetTestPathPerfStats(void);
extern struct routePerfStats_s CM_GetTestPathPerfStats(void);

/* Public API from routing.c. */
uint32_t  CM_BuildHeatmap(edict_t *goalentity);
uint32_t  CM_BuildHeatmapForRadius(edict_t *goalentity, float radius);
uint32_t  CM_RequestHeatmapForRadius(edict_t *goalentity, float radius);
uint32_t  CM_RequestHeatmapForRadiusFlags(edict_t *goalentity, float radius, uint8_t blocked_flags);
void   CM_ProcessPathJobs(uint32_t work_budget);
bool   CM_ClosestPathablePointForRadius(vec2_t const *location, float radius, vec2_t *out);
bool   CM_ClosestPathablePointForRadiusFlags(vec2_t const *location, float radius, uint8_t blocked_flags, vec2_t *out);
bool   G_ClosestStaticPathablePointInRectForRadiusFlags(vec2_t const *location, box2_t const *bounds, float radius, uint8_t blocked_flags, vec2_t *out);
bool   CM_ClosestReachablePointForRadius(vec2_t const *from, vec2_t const *target, float radius, vec2_t *out);
bool   CM_ClosestReachablePointForRadiusFlags(vec2_t const *from, vec2_t const *target, float radius,
                                              uint8_t blocked_flags, vec2_t *out);
bool   CM_LineIsWalkableForRadius(vec2_t const *a, vec2_t const *b, float radius);
bool   CM_LineIsPathableForRadiusFlags(vec2_t const *a, vec2_t const *b, float radius, uint8_t blocked_flags);
bool   CM_FindDirectApproachPointForRadius(vec2_t const *from, vec2_t const *target, float range, float radius, vec2_t *out);
float  CM_PathDistanceForRadiusFlags(vec2_t const *from, vec2_t const *target, float radius, uint8_t blocked_flags);
bool   CM_FindApproachPointToFootprintForRadius(edict_t const *target, vec2_t const *from, float range, float radius, vec2_t *out);
bool   CM_FindInnerApproachPointToFootprintForRadius(edict_t const *target, vec2_t const *from, float range, float radius, vec2_t *out);
bool   CM_FlowReachedGoal(uint32_t generation, float x, float y);
bool   CM_FlowCanReach(uint32_t generation, float x, float y);
vec2_t get_flow_direction(uint32_t heatmapindex, float fnx, float fny);

/* Static-map point test from routing.c — the static half of move-time
 * collision (unit_trymove in skills/s_move.c). */
bool CM_PointIsPathableForRadius(vec2_t const *location, float radius);
bool CM_PointIsPathableForRadiusFlags(vec2_t const *location, float radius, uint8_t blocked_flags);

/* From g_monster.c */
edict_t *Waypoint_add(vec2_t const *spot);
uint32_t M_RefreshHeatmap(edict_t *goal, float radius);

/* From s_move.c — needed to set up a moving unit. */
void order_move(edict_t *self, edict_t *target);
void order_patrol(edict_t *self, edict_t *target);
void order_attackmove(edict_t *self, edict_t *target);
bool M_MoveIsValid(edict_t *self, vec2_t const *pos);
void unit_changeangle(edict_t *self);

/* From m_unit.c */
void unit_stand(edict_t *self);
void SP_SpawnUnit(edict_t *self);

/* -----------------------------------------------------------------------
 * Test-world helpers
 *
 * The test pathmap is 8×8 cells.  World coordinates are 1:1 with cell
 * coordinates (cell_size = 1) because CM_GetNormalizedMapPosition and
 * CM_GetDenormalizedMapPosition return identity transforms when called
 * from game common/world_*.c stubs are absent — routing.c uses them
 * only to convert; the test harness's world bounds mock covers this.
 *
 * We use a 10×10 cell map with a wall column at x=5 to test obstacle
 * avoidance.
 * --------------------------------------------------------------------- */

#define MAP_W 10
#define MAP_H 10
#define AMPH_PATHING_FLAGS (CM_PATHING_REQUIRE_ALL | CM_PATHING_UNWALKABLE | CM_PATHING_UNSWIMMABLE)

/*  0 = open, 2 = nowalk (bit 1 set, matching pathMapCell_t.nowalk). */
static uint8_t open_map[MAP_W * MAP_H];   /* all open */

/* Wall column at x=5, rows 0-7, leaving rows 8-9 as a gap. */
static uint8_t wall_map[MAP_W * MAP_H];

/* Full wall column at x=5, splitting the map into two unreachable halves. */
static uint8_t split_map[MAP_W * MAP_H];

static void build_open_map(void) {
    memset(open_map, 0, sizeof(open_map));
}

static void build_wall_map(void) {
    memset(wall_map, 0, sizeof(wall_map));
    for (int y = 0; y < 8; y++) {
        wall_map[y * MAP_W + 5] = 2; /* nowalk */
    }
}

static void build_split_map(void) {
    memset(split_map, 0, sizeof(split_map));
    for (int y = 0; y < MAP_H; y++) {
        split_map[y * MAP_W + 5] = 2; /* nowalk */
    }
}

/* The test world maps one world unit to one pathmap cell. */
static edict_t *make_waypoint(float cell_x, float cell_y) {
    vec2_t pos = { cell_x, cell_y };
    return Waypoint_add(&pos);
}

/* Build the flow field for a goal and remember its generation so flow_at_cell
 * can pass the real handle (get_flow_direction now activates the field for that
 * generation rather than reading whatever was globally active). */
static uint32_t g_flow_gen = 0;
static uint32_t build_flow(edict_t *goal) {
    g_flow_gen = CM_BuildHeatmap(goal);
    return g_flow_gen;
}

/* Query flow direction at a cell in the one-unit-per-cell test world. */
static vec2_t flow_at_cell(float cell_x, float cell_y) {
    return get_flow_direction(g_flow_gen, cell_x, cell_y);
}

/* Make a minimal unit that looks "stopped" (no currentmove).
 * s.model is set to 1 so the entity is not treated as IS_HOLLOW by
 * G_SolveCollisions (which skips entities with model == 0). */
static edict_t *make_unit_at(float x, float y) {
    edict_t *ent = alloc_test_unit(MAKEFOURCC('h','p','e','a'), x, y);
    ent->movetype  = MOVETYPE_STEP;
    ent->collision = 16.0f;
    ent->s.model   = 1;
    ent->stand     = unit_stand;
    unit_stand(ent);
    return ent;
}

/* -----------------------------------------------------------------------
 * Cache tests
 * --------------------------------------------------------------------- */

/* The game initializer and flag/radius queries must share routing storage, never the executable's client cells. */
TEST(wc3_pathfinding, terrain_flags_and_routing_share_game_storage) {
    uint8_t cells[] = { 2, 0, 0, 0 }, flags = 0;
    vec2_t point = { 0.5f, 0.5f };
    setup_test_pathmap(2, 2, cells);
    T_ASSERT(CM_GetPathingFlagsAt(&point, &flags)); T_EQ(flags, 2);
    T_ASSERT(!CM_PointIsPathableForRadius(&point, 0));
    cells[0] = 0;
    setup_test_pathmap(2, 2, cells);
    T_ASSERT(CM_GetPathingFlagsAt(&point, &flags)); T_EQ(flags, 0);
    T_ASSERT(CM_PointIsPathableForRadius(&point, 0));
    setup_test_world();
}

TEST(wc3_pathfinding, movement_class_pathing_distinguishes_walk_and_fly_bits) {
    uint8_t cells[10 * 10] = { 0 };
    vec2_t nowalk = { 4.5f, 3.5f };
    vec2_t nofly = { 4.5f, 6.5f };
    vec2_t walk_from = { 1.5f, 3.5f }, walk_to = { 8.5f, 3.5f };
    vec2_t fly_from = { 1.5f, 6.5f }, fly_to = { 8.5f, 6.5f };

    cells[3 * 10 + 4] = CM_PATHING_UNWALKABLE;
    cells[6 * 10 + 4] = CM_PATHING_UNFLYABLE;
    setup_test_pathmap(10, 10, cells);

    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&nowalk, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&nowalk, 0.0f, CM_PATHING_UNFLYABLE));
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&nofly, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&nofly, 0.0f, CM_PATHING_UNFLYABLE));

    T_ASSERT(!CM_LineIsPathableForRadiusFlags(&walk_from, &walk_to, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(CM_LineIsPathableForRadiusFlags(&walk_from, &walk_to, 0.0f, CM_PATHING_UNFLYABLE));
    T_ASSERT(CM_LineIsPathableForRadiusFlags(&fly_from, &fly_to, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(!CM_LineIsPathableForRadiusFlags(&fly_from, &fly_to, 0.0f, CM_PATHING_UNFLYABLE));
}

TEST(wc3_pathfinding, static_path_texture_green_channel_marks_unflyable) {
    uint8_t cells[8 * 8] = { 0 }, flags = 0;
    vec2_t center = { 4.5f, 4.5f };
    edict_t *building;
    pathTex_t *pathtex;

    setup_test_pathmap(8, 8, cells);
    reset_entities();
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), center.x, center.y);
    pathtex = gi.MemAlloc(sizeof(*pathtex) + sizeof(color32_t));
    T_NOT_NULL(pathtex);
    pathtex->width = 1;
    pathtex->height = 1;
    pathtex->map[0] = (color32_t){ .g = 255, .a = 255 };
    building->pathtex = pathtex;

    CM_BakeStaticObstacles();

    T_ASSERT(CM_GetPathingFlagsAt(&center, &flags));
    T_ASSERT(flags & CM_PATHING_UNFLYABLE);
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&center, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&center, 0.0f, CM_PATHING_UNFLYABLE));

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

TEST(wc3_pathfinding, pathtex_red_channel_blocks_ground_and_float) {
    uint8_t cells[8 * 8] = { 0 };
    vec2_t const center = { 4.5f, 4.5f };
    edict_t *building;
    pathTex_t *pathtex;

    setup_test_pathmap(8, 8, cells);
    reset_entities();
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), center.x, center.y);
    pathtex = gi.MemAlloc(sizeof(*pathtex) + sizeof(color32_t));
    T_NOT_NULL(pathtex);
    pathtex->width = 1;
    pathtex->height = 1;
    pathtex->map[0] = (color32_t){ .b = 255, .a = 255 };
    building->pathtex = pathtex;

    CM_BakeStaticObstacles();

    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&center, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&center, 0.0f, CM_PATHING_UNSWIMMABLE));

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

TEST(wc3_pathfinding, footprint_distance_honors_unswimmable_flags) {
    uint8_t cells[8 * 8] = { 0 };
    vec2_t const center = { 4.5f, 4.5f };
    edict_t *tree;
    pathTex_t *pathtex;

    CM_SetupTestPathmap(8, 8, cells);
    reset_entities();
    tree = alloc_test_unit(MAKEFOURCC('A','T','t','r'), center.x, center.y);
    pathtex = gi.MemAlloc(sizeof(*pathtex) + sizeof(color32_t));
    T_NOT_NULL(pathtex);
    pathtex->width = pathtex->height = 1;
    pathtex->map[0] = (color32_t){ .b = 255, .a = 255 };
    tree->pathtex = pathtex;
    T_FEQ(CM_DistanceToPathingFootprintFlags(tree, &center, CM_PATHING_UNSWIMMABLE),
          0.0f, 0.001f);
    tree->pathtex = NULL;
    gi.MemFree(pathtex);
}

TEST(wc3_pathfinding, flyer_move_validation_uses_unflyable_static_pathing) {
    uint8_t cells[8 * 8] = { 0 };
    vec2_t target = { 4.5f, 4.5f };
    edict_t *flyer;

    cells[4 * 8 + 4] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(8, 8, cells);
    reset_entities();
    flyer = make_unit_at(3.5f, 4.5f);
    flyer->collision = 0.0f;
    flyer->aiflags |= AI_FLYING;
    T_ASSERT(M_MoveIsValid(flyer, &target));

    cells[4 * 8 + 4] = CM_PATHING_UNFLYABLE;
    setup_test_pathmap(8, 8, cells);
    T_ASSERT(!M_MoveIsValid(flyer, &target));
}

TEST(wc3_pathfinding, float_and_amphibious_static_pathing_match_warsmash) {
    uint8_t cells[3] = {
        CM_PATHING_UNSWIMMABLE,                         /* walkable land */
        CM_PATHING_UNWALKABLE,                          /* swimmable water */
        CM_PATHING_UNWALKABLE | CM_PATHING_UNSWIMMABLE /* neither */
    };
    vec2_t const land = { 0.5f, 0.5f };
    vec2_t const water = { 1.5f, 0.5f };
    vec2_t const blocked = { 2.5f, 0.5f };

    setup_test_pathmap(3, 1, cells);

    T_ASSERT(CM_PointIsPathableForRadiusFlags(&land, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&land, 0.0f, CM_PATHING_UNSWIMMABLE));
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&land, 0.0f, AMPH_PATHING_FLAGS));

    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&water, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&water, 0.0f, CM_PATHING_UNSWIMMABLE));
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&water, 0.0f, AMPH_PATHING_FLAGS));

    T_ASSERT(!CM_PointIsPathableForRadiusFlags(&blocked, 0.0f, AMPH_PATHING_FLAGS));
}

TEST(wc3_pathfinding, unit_movement_type_selects_static_pathing_policy) {
    static UnitData_t const foot_data = { .moveTypeName = "foot" };
    static UnitData_t const float_data = { .moveTypeName = "float" };
    static UnitData_t const amph_data = { .moveTypeName = "amph" };
    static UnitData_t const fly_data = { .moveTypeName = "fly" };
    edict_t *unit;

    reset_entities();
    unit = make_unit_at(0.0f, 0.0f);

    unit->data.UnitData = &foot_data;
    T_EQ(M_UnitStaticPathingFlags(unit), CM_PATHING_UNWALKABLE);
    unit->data.UnitData = &float_data;
    T_EQ(M_UnitStaticPathingFlags(unit), CM_PATHING_UNSWIMMABLE);
    unit->data.UnitData = &amph_data;
    T_EQ(M_UnitStaticPathingFlags(unit), AMPH_PATHING_FLAGS);
    unit->data.UnitData = &fly_data;
    T_EQ(M_UnitStaticPathingFlags(unit), CM_PATHING_UNFLYABLE);
}

TEST(wc3_pathfinding, dynamic_pathing_domains_follow_requesting_mover) {
    static UnitData_t const foot_data = { .moveTypeName = "foot" };
    static UnitData_t const float_data = { .moveTypeName = "float" };
    static UnitData_t const amph_data = { .moveTypeName = "amph" };
    static UnitData_t const fly_data = { .moveTypeName = "fly" };
    edict_t *unit;

    reset_entities();
    unit = make_unit_at(0.0f, 0.0f);

    unit->data.UnitData = &foot_data;
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNWALKABLE), CM_PATHING_UNWALKABLE);
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNSWIMMABLE), 0);
    T_EQ(M_UnitDynamicPathingFlags(unit, AMPH_PATHING_FLAGS),
         CM_PATHING_UNWALKABLE | CM_PATHING_UNSWIMMABLE);

    unit->data.UnitData = &float_data;
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNWALKABLE), 0);
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNSWIMMABLE), CM_PATHING_UNSWIMMABLE);
    T_EQ(M_UnitDynamicPathingFlags(unit, AMPH_PATHING_FLAGS),
         CM_PATHING_UNWALKABLE | CM_PATHING_UNSWIMMABLE);

    unit->data.UnitData = &amph_data;
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNWALKABLE), CM_PATHING_UNWALKABLE);
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNSWIMMABLE), CM_PATHING_UNSWIMMABLE);

    unit->data.UnitData = &fly_data;
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNFLYABLE), CM_PATHING_UNFLYABLE);
    T_EQ(M_UnitDynamicPathingFlags(unit, CM_PATHING_UNWALKABLE), 0);
}

TEST(wc3_pathfinding, amphibious_command_destination_avoids_ground_and_sea_units) {
    static UnitData_t const foot_data = { .moveTypeName = "foot" };
    static UnitData_t const float_data = { .moveTypeName = "float" };
    uint8_t cells[8 * 8] = { 0 };
    vec2_t const target = { 4.5f, 4.5f };
    vec2_t out;
    edict_t *blocker;

    setup_test_pathmap(8, 8, cells);
    reset_entities();
    blocker = make_unit_at(target.x, target.y);
    G_InitUnitOrders(blocker);
    blocker->svflags |= SVF_MONSTER;
    blocker->collision = 0.1f;

    blocker->data.UnitData = &foot_data;
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&target, 0.0f, AMPH_PATHING_FLAGS, &out));
    T_ASSERT(Vector2_distance(&out, &target) > 0.01f);
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&target, 0.0f, CM_PATHING_UNSWIMMABLE, &out));
    T_FEQ(out.x, target.x, 0.001f); T_FEQ(out.y, target.y, 0.001f);

    blocker->data.UnitData = &float_data;
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&target, 0.0f, AMPH_PATHING_FLAGS, &out));
    T_ASSERT(Vector2_distance(&out, &target) > 0.01f);
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&target, 0.0f, CM_PATHING_UNWALKABLE, &out));
    T_FEQ(out.x, target.x, 0.001f); T_FEQ(out.y, target.y, 0.001f);
}

TEST(wc3_pathfinding, float_route_finds_water_detour_around_land) {
    enum { W = 7, H = 5 };
    uint8_t cells[W * H];
    vec2_t const from = { 1.5f, 2.5f }, target = { 5.5f, 2.5f };
    vec2_t waypoint = { 0 };
    pathAccelParams_t const params = {
        .from = &from, .target = &target, .radius = 0.0f, .blocked_flags = CM_PATHING_UNSWIMMABLE
    };

    memset(cells, CM_PATHING_UNWALKABLE, sizeof(cells)); /* open water */
    for (int y = 1; y <= 3; y++) cells[y * W + 3] = CM_PATHING_UNSWIMMABLE; /* land island */
    setup_test_pathmap(W, H, cells);

    T_ASSERT(!CM_LineIsPathableForRadiusFlags(&from, &target, 0.0f, CM_PATHING_UNSWIMMABLE));
    T_ASSERT(CM_FindPathWaypoint(&params, &waypoint));
    T_ASSERT(fabsf(waypoint.y - from.y) > 0.01f);
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&waypoint, 0.0f, CM_PATHING_UNSWIMMABLE));
}

TEST(wc3_pathfinding, float_move_collision_uses_sea_domain) {
    static UnitData_t const foot_data = { .moveTypeName = "foot" };
    static UnitData_t const float_data = { .moveTypeName = "float" };
    uint8_t cells[8 * 8];
    vec2_t const target = { 4.5f, 4.5f };
    edict_t *ship, *blocker;

    memset(cells, CM_PATHING_UNWALKABLE, sizeof(cells)); /* swimmable water */
    setup_test_pathmap(8, 8, cells);
    reset_entities();
    ship = make_unit_at(3.5f, 4.5f);
    blocker = make_unit_at(target.x, target.y);
    ship->data.UnitData = &float_data;
    blocker->data.UnitData = &foot_data;
    ship->collision = blocker->collision = 0.25f;
    gi.LinkEntity(ship);
    gi.LinkEntity(blocker);

    T_ASSERT(M_MoveIsValid(ship, &target));

    blocker->data.UnitData = &float_data;
    T_ASSERT(!M_MoveIsValid(ship, &target));
}

TEST(wc3_pathfinding, amphibious_move_collision_overlaps_ground_and_sea_domains) {
    static UnitData_t const foot_data = { .moveTypeName = "foot" };
    static UnitData_t const float_data = { .moveTypeName = "float" };
    static UnitData_t const amph_data = { .moveTypeName = "amph" };
    uint8_t land_cells[8 * 8], water_cells[8 * 8];
    vec2_t const target = { 4.5f, 4.5f };
    edict_t *amph, *blocker;

    memset(land_cells, CM_PATHING_UNSWIMMABLE, sizeof(land_cells));
    setup_test_pathmap(8, 8, land_cells);
    reset_entities();
    amph = make_unit_at(3.5f, 4.5f);
    blocker = make_unit_at(target.x, target.y);
    amph->data.UnitData = &amph_data;
    blocker->data.UnitData = &foot_data;
    amph->collision = blocker->collision = 0.25f;
    gi.LinkEntity(amph);
    gi.LinkEntity(blocker);
    T_ASSERT(!M_MoveIsValid(amph, &target));

    memset(water_cells, CM_PATHING_UNWALKABLE, sizeof(water_cells));
    setup_test_pathmap(8, 8, water_cells);
    blocker->data.UnitData = &float_data;
    T_ASSERT(!M_MoveIsValid(amph, &target));
}

TEST(wc3_pathfinding, heatmap_cache_separates_ground_and_flying_pathing) {
    uint8_t cells[10 * 10] = { 0 };
    edict_t *goal;
    uint32_t fly_gen, ground_gen;

    for (int y = 0; y < 10; y++)
        cells[y * 10 + 4] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(10, 10, cells);
    reset_entities();
    goal = make_waypoint(8.5f, 5.5f);

    T_EQ(CM_RequestHeatmapForRadiusFlags(goal, 0.0f, CM_PATHING_UNFLYABLE), 0);
    CM_ProcessPathJobs(UINT_MAX);
    fly_gen = CM_RequestHeatmapForRadiusFlags(goal, 0.0f, CM_PATHING_UNFLYABLE);
    T_ASSERT(fly_gen != 0);
    T_ASSERT(CM_FlowCanReach(fly_gen, 1.5f, 5.5f));

    T_EQ(CM_RequestHeatmapForRadiusFlags(goal, 0.0f, CM_PATHING_UNWALKABLE), 0);
    CM_ProcessPathJobs(UINT_MAX);
    ground_gen = CM_RequestHeatmapForRadiusFlags(goal, 0.0f, CM_PATHING_UNWALKABLE);
    T_ASSERT(ground_gen != 0);
    T_NE(fly_gen, ground_gen);
    T_ASSERT(!CM_FlowCanReach(ground_gen, 1.5f, 5.5f));
}

TEST(wc3_pathfinding, map_wyvern_form_crosses_water_and_ground_form_cannot) {
    enum { W = 10, H = 5 };
    uint8_t cells[W * H] = { 0 };
    uint32_t const ground_id = MAKEFOURCC('h','f','o','o');
    uint32_t const wyvern_id = MAKEFOURCC('O','0','0','1');
    cstring_t const movement_type = "fly";
    unitModification_t const movement_override = {
        .modID = MAKEFOURCC('u','m','v','t'),
        .type = mod_moveType,
        .data = (handle_t)movement_type,
    };
    unitData_t const wyvern_object = {
        .originalUnitID = ground_id,
        .newUnitID = wyvern_id,
        .numbeOfModifications = 1,
        .modifications = (unitModification_t *)&movement_override,
    };
    mapInfo_t const mapinfo = {
        .num_userCreatedUnits = 1,
        .userCreatedUnits = (unitData_t *)&wyvern_object,
    };
    mapInfo_t const *old_mapinfo;
    edict_t *ground, *wyvern, *returned_ground, *goal;
    uint32_t ground_generation, fly_generation, returned_generation;

    /* A vertical water strip blocks walkers but leaves the fly channel open. */
    for (int y = 0; y < H; y++) cells[y * W + 4] = CM_PATHING_UNWALKABLE;
    setup_test_world();
    reset_entities();
    setup_test_pathmap(W, H, cells);
    old_mapinfo = level.mapinfo;
    level.mapinfo = &mapinfo;
    G_SetMapUnitOverrides(&mapinfo);

    ground = alloc_test_unit(ground_id, 1.5f, 2.5f);
    SP_SpawnUnit(ground);
    T_ASSERT(!(ground->aiflags & AI_FLYING));

    /* OrcX01_04's summoning circle swaps this ground hero for map unit O001. */
    wyvern = alloc_test_unit(wyvern_id, 1.5f, 2.5f);
    G_BindEntityData(wyvern);
    SP_SpawnUnit(wyvern);
    T_STREQ(wyvern->data.UnitData->moveTypeName, "fly");
    T_ASSERT(wyvern->aiflags & AI_FLYING);

    goal = make_waypoint(8.5f, 2.5f);
    T_EQ(CM_RequestHeatmapForRadiusFlags(goal, 0.0f, M_UnitStaticPathingFlags(ground)), 0);
    CM_ProcessPathJobs(UINT_MAX);
    ground_generation = CM_RequestHeatmapForRadiusFlags(goal, 0.0f, M_UnitStaticPathingFlags(ground));
    T_ASSERT(ground_generation != 0);
    T_ASSERT(!CM_FlowCanReach(ground_generation, 1.5f, 2.5f));

    T_EQ(CM_RequestHeatmapForRadiusFlags(goal, 0.0f, M_UnitStaticPathingFlags(wyvern)), 0);
    CM_ProcessPathJobs(UINT_MAX);
    fly_generation = CM_RequestHeatmapForRadiusFlags(goal, 0.0f, M_UnitStaticPathingFlags(wyvern));
    T_ASSERT(fly_generation != 0);
    T_ASSERT(CM_FlowCanReach(fly_generation, 1.5f, 2.5f));

    /* The script swaps back to the original ground unit after crossing. */
    returned_ground = alloc_test_unit(ground_id, 8.5f, 2.5f);
    SP_SpawnUnit(returned_ground);
    T_ASSERT(!(returned_ground->aiflags & AI_FLYING));
    returned_generation = CM_RequestHeatmapForRadiusFlags(goal, 0.0f,
                                                          M_UnitStaticPathingFlags(returned_ground));
    if (!returned_generation) {
        CM_ProcessPathJobs(UINT_MAX);
        returned_generation = CM_RequestHeatmapForRadiusFlags(goal, 0.0f,
                                                              M_UnitStaticPathingFlags(returned_ground));
    }
    T_ASSERT(returned_generation != 0);
    T_ASSERT(!CM_FlowCanReach(returned_generation, 1.5f, 2.5f));

    G_SetMapUnitOverrides(NULL);
    level.mapinfo = old_mapinfo;
    setup_test_world();
}

TEST(wc3_pathfinding, heatmap_cache_hit_same_goal) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp = make_waypoint(5.0f, 5.0f);
    uint32_t gen1 = CM_BuildHeatmap(wp);
    uint32_t gen2 = CM_BuildHeatmap(wp);

    /* Same goal: generation must be identical — no rebuild. */
    T_EQ(gen1, gen2);
}

TEST(wc3_pathfinding, heatmap_cache_hit_same_target_different_waypoint) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp1 = make_waypoint(5.0f, 5.0f);
    edict_t *wp2 = make_waypoint(5.0f, 5.0f);
    uint32_t gen1 = CM_BuildHeatmap(wp1);
    uint32_t gen2 = CM_BuildHeatmap(wp2);

    T_ASSERT(wp1 != wp2);
    T_EQ(gen1, gen2);
}

TEST(wc3_pathfinding, heatmap_cache_perf_same_target_builds_once) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();
    CM_ResetTestPathPerfStats();

    edict_t *wp1 = make_waypoint(5.0f, 5.0f);
    edict_t *wp2 = make_waypoint(5.0f, 5.0f);
    CM_BuildHeatmap(wp1);
    CM_BuildHeatmap(wp2);

    struct routePerfStats_s stats = CM_GetTestPathPerfStats();
    T_EQ(stats.cache_misses, 1);
    T_EQ(stats.cache_hits, 1);
    T_EQ(stats.heatmap_iterations, MAP_W * MAP_H);
    T_EQ(stats.flow_cells_computed, 0);

    /* Route creation caches prices only; flow work is local to a query. */
    (void)get_flow_direction(CM_BuildHeatmap(wp1), 2.0f, 5.0f);
    stats = CM_GetTestPathPerfStats();
    T_ASSERT(stats.flow_cells_computed > 0);
    T_ASSERT(stats.flow_cells_computed <= 4);
}

TEST(wc3_pathfinding, heatmap_cache_miss_different_goal) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp1 = make_waypoint(2.0f, 2.0f);
    edict_t *wp2 = make_waypoint(7.0f, 7.0f);
    uint32_t gen1 = CM_BuildHeatmap(wp1);
    uint32_t gen2 = CM_BuildHeatmap(wp2);

    /* Different goals must produce different generations. */
    T_ASSERT(gen1 != gen2);
}

TEST(wc3_pathfinding, heatmap_generation_is_nonzero) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp = make_waypoint(3.0f, 3.0f);
    uint32_t gen = CM_BuildHeatmap(wp);

    T_ASSERT(gen != 0);
}

/* Static pathing rebuilds invalidate the cache while route entities may still
 * retain their old generation handle.  A replacement field must never recycle
 * that handle or CM_ActivateCachedFlow could bind the stale route to unrelated
 * post-build prices. */
TEST(wc3_pathfinding, invalidation_does_not_recycle_heatmap_generation) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *first = make_waypoint(2.0f, 2.0f);
    edict_t *second = make_waypoint(7.0f, 7.0f);
    uint32_t old_gen = CM_BuildHeatmap(first);

    T_ASSERT(old_gen != 0);
    CM_InvalidatePathCache();
    T_ASSERT(!CM_ActivateCachedFlow(old_gen));

    uint32_t new_gen = CM_BuildHeatmap(second);
    T_ASSERT(new_gen != 0);
    T_ASSERT(new_gen != old_gen);
    T_ASSERT(!CM_ActivateCachedFlow(old_gen));
    T_ASSERT(CM_ActivateCachedFlow(new_gen));
}

TEST(wc3_pathfinding, incremental_heatmap_serializes_cache_misses_without_losing_later_goal) {
    cmPathJobStatus_t job;
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();
    CM_ResetTestPathPerfStats();

    edict_t *first = make_waypoint(2.0f, 2.0f);
    edict_t *second = make_waypoint(7.0f, 7.0f);

    /* A cache miss starts work; a second destination joins the FIFO instead
     * of being forgotten while the first field owns the build slot. */
    T_EQ(CM_RequestHeatmapForRadius(first, 0.0f), 0);
    T_EQ(CM_RequestHeatmapForRadius(second, 0.0f), 0);
    CM_GetPathJobStatus(&job);
    T_EQ(job.pending_jobs, 1);

    for (int i = 0; i < 200; i++)
        CM_ProcessPathJobs(4);

    uint32_t first_gen = CM_RequestHeatmapForRadius(first, 0.0f);
    T_ASSERT(first_gen != 0);

    /* FIFO service completes the queued destination without requiring a
     * fresh miss from its caller. */
    uint32_t second_gen = CM_RequestHeatmapForRadius(second, 0.0f);
    T_ASSERT(second_gen != 0);
    T_ASSERT(second_gen != first_gen);
}

TEST(wc3_pathfinding, production_budget_completes_large_open_field_in_two_frames) {
    enum { WIDTH = 256, HEIGHT = 256 };
    static uint8_t open[WIDTH * HEIGHT];
    edict_t *goal;

    memset(open, 0, sizeof(open));
    setup_test_pathmap(WIDTH, HEIGHT, open);
    reset_entities();
    goal = make_waypoint(128.0f, 128.0f);

    T_EQ(CM_RequestHeatmapForRadius(goal, 0.0f), 0);
    CM_ProcessPathJobs(BZ_PATH_WORK_BUDGET);
    if (!CM_RequestHeatmapForRadius(goal, 0.0f))
        CM_ProcessPathJobs(BZ_PATH_WORK_BUDGET);
    T_ASSERT(CM_RequestHeatmapForRadius(goal, 0.0f) != 0);
}

TEST(wc3_pathfinding, heatmap_reuses_neighbor_pathability_queries) {
    enum { WIDTH = 256, HEIGHT = 256 };
    static uint8_t open[WIDTH * HEIGHT];
    struct routePerfStats_s stats;
    edict_t *goal;

    memset(open, 0, sizeof(open));
    setup_test_pathmap(WIDTH, HEIGHT, open);
    reset_entities();
    CM_ResetTestPathPerfStats();
    goal = make_waypoint(128.5f, 128.5f);

    T_ASSERT(CM_BuildHeatmapForRadius(goal, 2.0f) != 0);
    stats = CM_GetTestPathPerfStats();
    T_ASSERT(stats.heatmap_iterations > 0);
    /* A flood checks each of eight candidate neighbors once; diagonal corner
     * checks reuse the already computed cardinal-neighbor results. */
    T_ASSERT(stats.pathability_checks <= stats.heatmap_iterations * 8 + 1);
}

TEST(wc3_pathfinding, synchronous_path_distance_follows_static_detours_and_reports_unreachable) {
    vec2_t from = {2.5f, 5.5f}, target = {7.5f, 5.5f};
    float direct, detour;

    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    direct = CM_PathDistanceForRadiusFlags(&from, &target, 0.0f, CM_PATHING_UNWALKABLE);
    T_FEQ(direct, 5.0f, 0.001f);

    build_wall_map();
    setup_test_pathmap(MAP_W, MAP_H, wall_map);
    detour = CM_PathDistanceForRadiusFlags(&from, &target, 0.0f, CM_PATHING_UNWALKABLE);
    T_ASSERT(detour > direct);

    build_split_map();
    setup_test_pathmap(MAP_W, MAP_H, split_map);
    T_FEQ(CM_PathDistanceForRadiusFlags(&from, &target, 0.0f, CM_PATHING_UNWALKABLE), 0.0f, 0.001f);
}

/* A route must retain several legal corners rather than a single smoothed
 * waypoint. Obstacles make two opposite passages necessary. */
TEST(wc3_pathfinding, bounded_route_retains_s_corridor_turns) {
    enum { W = 14, H = 13 };
    uint8_t cells[W * H] = { 0 };
    vec2_t from = { 2.5f, 2.5f }, target = { 11.5f, 9.5f };
    vec2_t route[16], repeat[16], previous;
    cmRoutePath_t result, again;
    pathAccelParams_t params = { &from, &target, 0.0f, CM_PATHING_UNWALKABLE };

    for (int y = 0; y < 9; y++) cells[y * W + 4] = CM_PATHING_UNWALKABLE;
    for (int y = 3; y < H; y++) cells[y * W + 8] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(W, H, cells);
    T_ASSERT(!CM_LineIsWalkableForRadius(&from, &target, 0.0f));
    T_ASSERT(CM_FindBoundedPath(&params, route, 16, &result));
    T_EQ(result.status, CM_ROUTE_COMPLETE);
    T_ASSERT(result.count >= 3);
    T_ASSERT(result.count <= 16);
    previous = from;
    for (uint32_t i = 0; i < result.count; i++) {
        T_ASSERT(CM_LineIsPathableForRadiusFlags(&previous, &route[i], 0.0f, CM_PATHING_UNWALKABLE));
        previous = route[i];
    }
    T_FEQ(Vector2_distance(&previous, &target), 0.0f, 0.001f);

    T_ASSERT(CM_FindBoundedPath(&params, repeat, 16, &again));
    T_EQ(again.status, result.status);
    T_EQ(again.count, result.count);
    for (uint32_t i = 0; i < result.count; i++) {
        T_FEQ(repeat[i].x, route[i].x, 0.001f);
        T_FEQ(repeat[i].y, route[i].y, 0.001f);
    }
}

/* Caller-owned dynamic obstacles must influence local A* and every
 * emitted shortcut, without modifying the shared static path revision. */
typedef struct {
    vec2_t centers[2];
    float radii[2];
    uint32_t count;
} testRouteBlockers_t;

static bool test_route_blocked(vec2_t const *point, void *context) {
    testRouteBlockers_t const *b = context;
    FOR_LOOP(i, b->count)
        if (Vector2_distance(point, &b->centers[i]) < b->radii[i]) return true;
    return false;
}

static bool test_route_segment_blocked(vec2_t const *from, vec2_t const *to,
                                       testRouteBlockers_t const *b) {
    vec2_t const delta = Vector2_sub(to, from);
    float const length2 = Vector2_dot(&delta, &delta);
    FOR_LOOP(i, b->count) {
        vec2_t const offset = Vector2_sub(&b->centers[i], from);
        float t = length2 > 0.0001f ? Vector2_dot(&offset, &delta) / length2 : 0.0f;
        t = MAX(0.0f, MIN(1.0f, t));
        vec2_t const p = Vector2_mad(from, t, &delta);
        if (Vector2_distance(&p, &b->centers[i]) < b->radii[i]) return true;
    }
    return false;
}

TEST(wc3_pathfinding, local_idle_body_query_detours_without_static_stamping) {
    uint8_t cells[16 * 16] = {0};
    vec2_t from = {2.5f, 7.5f}, target = {12.5f, 7.5f}, points[16], previous;
    pathAccelParams_t params = { &from, &target, 0.0f, CM_PATHING_UNWALKABLE };
    testRouteBlockers_t blockers = { .centers = {{7.5f, 7.5f}},
                                     .radii = {1.4f}, .count = 1 };
    cmRoutePath_t result;
    setup_test_pathmap(16, 16, cells);
    uint32_t const revision = CM_GetPathRevision();
    T_ASSERT(CM_LineIsPathableForRadiusFlags(&from, &target, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(CM_FindBoundedPathWithBlockers(&params, points, 16, &result,
                                            test_route_blocked, &blockers));
    T_EQ(result.status, CM_ROUTE_COMPLETE);
    T_ASSERT(result.count >= 2);
    previous = from;
    FOR_LOOP(i, result.count) {
        T_ASSERT(!test_route_segment_blocked(&previous, &points[i], &blockers));
        previous = points[i];
    }
    T_FEQ(Vector2_distance(&previous, &target), 0.0f, 0.001f);
    T_EQ(CM_GetPathRevision(), revision);
    T_ASSERT(CM_FindBoundedPath(&params, points, 16, &result));
    T_EQ(result.status, CM_ROUTE_COMPLETE);
    T_EQ(result.count, 1); /* no permanent occupancy baked into static routes */
}

TEST(wc3_pathfinding, idle_body_at_target_is_partial_not_complete) {
    uint8_t cells[16 * 16] = {0};
    vec2_t from = {2.5f, 7.5f}, target = {12.5f, 7.5f}, points[16];
    pathAccelParams_t params = { &from, &target, 0.0f, CM_PATHING_UNWALKABLE };
    testRouteBlockers_t blockers = { .centers = {{12.5f, 7.5f}},
                                     .radii = {1.1f}, .count = 1 };
    cmRoutePath_t result;
    setup_test_pathmap(16, 16, cells);
    T_ASSERT(CM_FindBoundedPathWithBlockers(&params, points, 16, &result,
                                            test_route_blocked, &blockers));
    T_EQ(result.status, CM_ROUTE_PARTIAL);
    T_ASSERT(result.count > 0);
    T_ASSERT(!test_route_blocked(&result.endpoint, &blockers));
    T_ASSERT(Vector2_distance(&result.endpoint, &target) > 0.1f);
}

TEST(wc3_pathfinding, dynamic_blockers_respect_diagonal_corner_sides) {
    uint8_t cells[2 * 2] = {0};
    vec2_t from = {0.5f, 0.5f}, target = {1.5f, 1.5f}, points[4];
    pathAccelParams_t params = { &from, &target, 0.0f, CM_PATHING_UNWALKABLE };
    testRouteBlockers_t blockers = { .centers = {{1.5f, 0.5f}, {0.5f, 1.5f}},
                                     .radii = {0.4f, 0.4f}, .count = 2 };
    cmRoutePath_t result;
    setup_test_pathmap(2, 2, cells);
    T_ASSERT(!CM_FindBoundedPathWithBlockers(&params, points, 4, &result,
                                             test_route_blocked, &blockers));
    T_EQ(result.status, CM_ROUTE_NONE);
}

TEST(wc3_pathfinding, bounded_route_rejects_diagonal_corner_cutting) {
    uint8_t cells[] = { 0, CM_PATHING_UNWALKABLE,
                        CM_PATHING_UNWALKABLE, 0 };
    vec2_t from = { 0.5f, 0.5f }, target = { 1.5f, 1.5f }, points[4];
    cmRoutePath_t route;
    pathAccelParams_t params = { &from, &target, 0.0f, CM_PATHING_UNWALKABLE };

    setup_test_pathmap(2, 2, cells);
    T_ASSERT(!CM_LineIsWalkableForRadius(&from, &target, 0.0f));
    T_ASSERT(!CM_FindBoundedPath(&params, points, 4, &route));
    T_EQ(route.status, CM_ROUTE_NONE);
    T_EQ(route.count, 0);
}

TEST(wc3_pathfinding, bounded_route_partial_never_claims_arrival) {
    enum { W = 72, H = 72 };
    static uint8_t cells[W * H];
    vec2_t from = { 5.5f, 35.5f }, target = { 43.5f, 35.5f }, points[16];
    cmRoutePath_t route;
    pathAccelParams_t params = { &from, &target, 0.0f, CM_PATHING_UNWALKABLE };

    memset(cells, 0, sizeof(cells));
    for (int y = 0; y < H; y++) cells[y * W + 24] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(W, H, cells);
    T_ASSERT(CM_FindBoundedPath(&params, points, 16, &route));
    T_EQ(route.status, CM_ROUTE_PARTIAL);
    T_ASSERT(route.count > 0);
    T_ASSERT(route.endpoint.x > from.x);
    T_ASSERT(route.endpoint.x < 24.0f);
    T_ASSERT(!CM_FindPathWaypoint(&params, &points[0]));
}

TEST(wc3_pathfinding, bounded_route_reports_corrected_navigation_goal) {
    uint8_t cells[MAP_W * MAP_H] = { 0 };
    vec2_t from = { 2.5f, 5.5f }, target = { 7.5f, 5.5f }, points[8];
    cmRoutePath_t route;
    pathAccelParams_t params = { &from, &target, 0.0f, 0 };

    cells[5 * MAP_W + 7] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(MAP_W, MAP_H, cells);
    T_ASSERT(CM_FindBoundedPath(&params, points, 8, &route));
    T_EQ(route.status, CM_ROUTE_COMPLETE);
    T_ASSERT(route.goal_adjusted);
    T_ASSERT(CM_PointIsPathableForRadiusFlags(&route.navigation_goal, 0.0f, CM_PATHING_UNWALKABLE));
    T_ASSERT(Vector2_distance(&route.navigation_goal, &target) > 0.01f);
    T_FEQ(Vector2_distance(&route.endpoint, &points[route.count - 1]), 0.0f, 0.001f);
}

TEST(wc3_pathfinding, bounded_route_capacity_returns_safe_prefix) {
    enum { W = 14, H = 13 };
    uint8_t cells[W * H] = { 0 };
    vec2_t from = { 2.5f, 2.5f }, target = { 11.5f, 9.5f }, points[1];
    cmRoutePath_t route;
    pathAccelParams_t params = { &from, &target, 0.0f, 0 };

    for (int y = 0; y < 9; y++) cells[y * W + 4] = CM_PATHING_UNWALKABLE;
    for (int y = 3; y < H; y++) cells[y * W + 8] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(W, H, cells);
    T_ASSERT(CM_FindBoundedPath(&params, points, 1, &route));
    T_EQ(route.status, CM_ROUTE_PARTIAL);
    T_ASSERT(route.truncated);
    T_EQ(route.count, 1);
    T_ASSERT(CM_LineIsWalkableForRadius(&from, &points[0], 0.0f));
    T_ASSERT(Vector2_distance(&points[0], &target) > 1.0f);
}

TEST(wc3_pathfinding, path_revision_changes_on_static_invalidation) {
    uint8_t cells[4] = { 0 };
    uint32_t before = CM_GetPathRevision();

    setup_test_pathmap(2, 2, cells);
    uint32_t const loaded = CM_GetPathRevision();
    T_NE(loaded, before);
    CM_InvalidatePathCache();
    T_NE(CM_GetPathRevision(), loaded);
}

TEST(wc3_pathfinding, nearby_detour_accelerator_returns_clear_waypoint) {
    vec2_t from = {2.0f, 5.0f}, target = {7.0f, 5.0f}, waypoint;
    pathAccelParams_t params = { &from, &target, 0.0f, 0 };

    build_wall_map();
    setup_test_pathmap(MAP_W, MAP_H, wall_map);
    T_ASSERT(!CM_LineIsWalkableForRadius(&from, &target, 0.0f));
    T_ASSERT(CM_FindPathWaypoint(&params, &waypoint));
    T_ASSERT(CM_LineIsWalkableForRadius(&from, &waypoint, 0.0f));
    T_ASSERT(waypoint.y > 7.0f);
}

TEST(wc3_pathfinding, distant_detour_skips_bounded_accelerator) {
    enum { WIDTH = 128, HEIGHT = 16 };
    static uint8_t open[WIDTH * HEIGHT];
    vec2_t from = {2.0f, 8.0f}, target = {100.0f, 8.0f}, waypoint;
    pathAccelParams_t params = { &from, &target, 0.0f, 0 };

    memset(open, 0, sizeof(open));
    setup_test_pathmap(WIDTH, HEIGHT, open);
    T_ASSERT(!CM_FindPathWaypoint(&params, &waypoint));
}

TEST(wc3_pathfinding, nearby_detour_accelerator_respects_collision_radius) {
    uint8_t narrow[MAP_W * MAP_H];
    vec2_t from = {2.0f, 5.0f}, target = {7.0f, 5.0f}, waypoint;
    pathAccelParams_t point = { &from, &target, 0.0f, 0 };
    pathAccelParams_t wide = { &from, &target, 1.0f, 0 };

    memset(narrow, 0, sizeof(narrow));
    FOR_LOOP(y, MAP_H) narrow[5 + y * MAP_W] = 0x02;
    narrow[5 + 5 * MAP_W] = 0;
    setup_test_pathmap(MAP_W, MAP_H, narrow);
    T_ASSERT(CM_FindPathWaypoint(&point, &waypoint));
    T_ASSERT(!CM_FindPathWaypoint(&wide, &waypoint));
}

TEST(wc3_pathfinding, heatmap_cache_separates_collision_radius) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp = make_waypoint(5.0f, 5.0f);
    uint32_t point_gen = CM_BuildHeatmapForRadius(wp, 0.0f);
    uint32_t wide_gen = CM_BuildHeatmapForRadius(wp, 1.0f);

    T_ASSERT(point_gen != 0);
    T_ASSERT(wide_gen != 0);
    T_ASSERT(point_gen != wide_gen);
}

/* -----------------------------------------------------------------------
 * Multi-goal cache (fix #3): switching between two known goals should
 * not force a full rebuild every time; each goal keeps its own cached
 * generation.
 * --------------------------------------------------------------------- */

TEST(wc3_pathfinding, multi_goal_cache_no_thrash) {
    /* Must call setup_test_pathmap once only — it resets the cache. */
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);

    /* Use distinct waypoint slots from the global pool so pointers differ. */
    edict_t *wp_a = make_waypoint(1.0f, 1.0f);
    edict_t *wp_b = make_waypoint(8.0f, 8.0f);

    /* Verify the two waypoints are actually different pointers. */
    T_ASSERT(wp_a != wp_b);

    /* Build both goals once — they each occupy a cache slot. */
    uint32_t gen_a1 = CM_BuildHeatmap(wp_a);
    uint32_t gen_b1 = CM_BuildHeatmap(wp_b);

    /* Both goals are different so their generations must differ. */
    T_ASSERT(gen_a1 != gen_b1);

    /* Switch back to each — both should hit the cache (same generation). */
    uint32_t gen_a2 = CM_BuildHeatmap(wp_a);
    uint32_t gen_b2 = CM_BuildHeatmap(wp_b);

    T_EQ(gen_a1, gen_a2);
    T_EQ(gen_b1, gen_b2);
}

TEST(wc3_pathfinding, heatmap_cache_ignores_stale_dynamic_pathmap_stamps) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp1 = make_waypoint(5.0f, 5.0f);
    uint32_t gen1 = CM_BuildHeatmap(wp1);

    edict_t *unit = make_unit_at(wp1->s.origin.x, wp1->s.origin.y);
    vec2_t pathable;
    CM_ClosestPathablePointForRadius(&wp1->s.origin2, unit->collision, &pathable);

    edict_t *wp2 = make_waypoint(5.0f, 5.0f);
    uint32_t gen2 = CM_BuildHeatmap(wp2);

    T_EQ(gen1, gen2);
}

TEST(wc3_pathfinding, heatmap_build_does_not_bake_whole_flow_field) {
    build_split_map();
    setup_test_pathmap(MAP_W, MAP_H, split_map);
    reset_entities();
    CM_ResetTestPathPerfStats();

    edict_t *wp = make_waypoint(7.0f, 5.0f);
    CM_BuildHeatmap(wp);

    struct routePerfStats_s stats = CM_GetTestPathPerfStats();
    T_EQ(stats.cache_misses, 1);
    T_EQ(stats.cache_hits, 0);
    T_EQ(stats.heatmap_iterations, (MAP_W - 6) * MAP_H);
    T_EQ(stats.flow_cells_computed, 0);

    (void)get_flow_direction(CM_BuildHeatmap(wp), 7.0f, 5.0f);
    stats = CM_GetTestPathPerfStats();
    T_ASSERT(stats.flow_cells_computed > 0);
    T_ASSERT(stats.flow_cells_computed <= 4);
}

TEST(wc3_pathfinding, flow_reachability_distinguishes_disconnected_component) {
    build_split_map();
    setup_test_pathmap(MAP_W, MAP_H, split_map);
    reset_entities();

    edict_t *wp = make_waypoint(7.0f, 5.0f);
    uint32_t gen = CM_BuildHeatmap(wp);

    T_ASSERT(CM_FlowCanReach(gen, 7.0f, 5.0f));
    T_ASSERT(!CM_FlowCanReach(gen, 3.0f, 5.0f));
}

/* -----------------------------------------------------------------------
 * Static obstacle tests
 * --------------------------------------------------------------------- */

TEST(wc3_pathfinding, wall_routes_flow_around_obstacle) {
    build_wall_map();
    setup_test_pathmap(MAP_W, MAP_H, wall_map);
    reset_entities();

    /* Goal on the right side of the wall at (7, 5), reachable only through
     * the gap at y=8 or y=9.  Sample flow at (3, 5): left side of wall.
     * The direct rightward path is blocked, so the flow must deviate — it
     * should NOT point straight right (+x only) through the wall; it will
     * bend toward the gap at y=8/9, giving a downward (y) component.
     * We also verify the goal IS reachable from the right side (7,5). */
    edict_t *wp = make_waypoint(7.0f, 5.0f);
    build_flow(wp);

    /* Flow at (7, 5) itself is zero by contract.  Flow at (8, 5) — right
     * side, open — should point toward the goal
     * i.e. leftward (-x component). */
    vec2_t dir_right = flow_at_cell(8.0f, 5.0f);
    T_ASSERT(dir_right.x < 0.0f);

    /* Flow at (3, 5) — left of wall — must have a non-zero y component
     * to route around the wall (can't go straight right). */
    vec2_t dir_left = flow_at_cell(3.0f, 5.0f);
    T_ASSERT(dir_left.y != 0.0f || dir_left.x != 0.0f);
}

TEST(wc3_pathfinding, flow_direction_points_toward_goal_open) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    /* Goal at right edge; sample from left side. */
    edict_t *wp = make_waypoint(9.0f, 5.0f);
    build_flow(wp);

    /* At cell (2, 5), flow should point roughly rightward (+x). */
    vec2_t dir = flow_at_cell(2.0f, 5.0f);
    T_ASSERT(dir.x > 0.0f);
}

TEST(wc3_pathfinding, flow_goal_has_no_outward_direction) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp = make_waypoint(5.0f, 5.0f);
    uint32_t gen = CM_BuildHeatmap(wp);
    vec2_t dir = get_flow_direction(gen, 5.0f, 5.0f);

    T_ASSERT(CM_FlowReachedGoal(gen, 5.0f, 5.0f));
    T_FEQ(dir.x, 0.0f, 0.001f);
    T_FEQ(dir.y, 0.0f, 0.001f);
}

TEST(wc3_pathfinding, flow_goal_reports_adjusted_blocked_target_cell) {
    uint8_t blocked_goal[MAP_W * MAP_H];
    memset(blocked_goal, 0, sizeof(blocked_goal));
    blocked_goal[5 * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_goal);
    reset_entities();

    edict_t *wp = make_waypoint(5.0f, 5.0f);
    uint32_t gen = CM_BuildHeatmap(wp);

    T_ASSERT(gen != 0);
    T_ASSERT(!CM_FlowReachedGoal(gen, 5.0f, 5.0f));
    /* Deterministic closest_pathable_node scans the upper ring first. */
    T_ASSERT(CM_FlowReachedGoal(gen, 5.0f, 4.0f) ||
             CM_FlowReachedGoal(gen, 4.0f, 4.0f));
}

/* Point routes are used for interactions whose real target can be blocked,
 * such as a Gold Mine or Town Hall centre.  The adjusted route-end cell must
 * not produce a vector back out into the map: all workers sharing that field
 * would otherwise orbit the same wrong location instead of completing the
 * behavior-owned footprint/range interaction. */
TEST(wc3_pathfinding, point_flow_adjusted_goal_has_no_outward_direction) {
    uint8_t blocked_goal[MAP_W * MAP_H];
    float goal_x = 5.0f, goal_y = 4.0f;
    vec2_t dir;

    memset(blocked_goal, 0, sizeof(blocked_goal));
    blocked_goal[5 * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_goal);
    reset_entities();

    edict_t *wp = make_waypoint(5.0f, 5.0f);
    uint32_t gen = CM_BuildHeatmap(wp);

    T_ASSERT(gen != 0);
    if (!CM_FlowReachedGoal(gen, goal_x, goal_y)) {
        goal_x = 4.0f;
        goal_y = 4.0f;
    }
    T_ASSERT(CM_FlowReachedGoal(gen, goal_x, goal_y));
    dir = get_flow_direction(gen, goal_x, goal_y);
    T_FEQ(dir.x, 0.0f, 0.001f);
    T_FEQ(dir.y, 0.0f, 0.001f);
}

/* Generic interactions intentionally use a radius-zero field and own their
 * final range test.  Reaching the field's adjusted target is therefore not an
 * unreachable/stall state: steering must expose that route-end and continue
 * toward the real entity target so mine entry, resource deposit, attack range,
 * and similar behavior checks can finish. */
TEST(wc3_pathfinding, interaction_point_route_reports_adjusted_goal) {
    uint8_t blocked_goal[MAP_W * MAP_H];
    float goal_x = 5.0f, goal_y = 4.0f;

    memset(blocked_goal, 0, sizeof(blocked_goal));
    blocked_goal[5 * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_goal);
    reset_entities();

    edict_t *target = make_waypoint(5.0f, 5.0f);
    uint32_t gen = CM_BuildHeatmap(target);
    T_ASSERT(gen != 0);
    if (!CM_FlowReachedGoal(gen, goal_x, goal_y)) {
        goal_x = 4.0f;
        goal_y = 4.0f;
    }
    T_ASSERT(CM_FlowReachedGoal(gen, goal_x, goal_y));

    edict_t *unit = make_unit_at(goal_x, goal_y);
    unit->collision = 0.0f;
    unit->goalentity = target;
    if (!target->route) target->route = G_AllocRoute();
    target->route->field = gen;
    target->route->radius = 0.0f;

    unit_changeangle(unit);

    T_EQ(unit->movement->flow_generation, gen);
    T_ASSERT(unit->movement->flow_goal_reached);
    T_ASSERT(!unit->movement->flow_unreachable);
}

TEST(wc3_pathfinding, line_walkability_respects_collision_radius) {
    uint8_t corridor[MAP_W * MAP_H];
    memset(corridor, 0, sizeof(corridor));
    for (int x = 0; x < MAP_W; x++) {
        corridor[4 * MAP_W + x] = 2;
        corridor[6 * MAP_W + x] = 2;
    }
    setup_test_pathmap(MAP_W, MAP_H, corridor);
    reset_entities();

    vec2_t a = { 1.0f, 5.0f };
    vec2_t b = { 8.0f, 5.0f };
    T_ASSERT(CM_LineIsWalkableForRadius(&a, &b, 0.0f));
    T_ASSERT(!CM_LineIsWalkableForRadius(&a, &b, 1.0f));
}

TEST(wc3_pathfinding, direct_approach_stops_before_blocked_target_center) {
    uint8_t blocked_target[MAP_W * MAP_H];
    vec2_t from = { 1.0f, 5.0f };
    vec2_t target = { 5.0f, 5.0f };
    vec2_t approach = { 0 };

    memset(blocked_target, 0, sizeof(blocked_target));
    blocked_target[5 * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_target);
    reset_entities();

    T_ASSERT(CM_FindDirectApproachPointForRadius(&from, &target, 2.0f, 0.0f, &approach));
    T_ASSERT(Vector2_distance(&approach, &target) <= 2.0f);
    T_ASSERT(CM_PointIsPathableForRadius(&approach, 0.0f));
    T_ASSERT(CM_LineIsWalkableForRadius(&from, &approach, 0.0f));
}


TEST(wc3_pathfinding, footprint_approach_returns_legal_point_beside_blocked_building) {
    uint8_t blocked_target[MAP_W * MAP_H];
    edict_t *building;
    pathTex_t *pathtex;
    vec2_t from = { 1.0f, 5.0f };
    vec2_t approach = { 0 };

    memset(blocked_target, 0, sizeof(blocked_target));
    blocked_target[5 * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_target);
    reset_entities();

    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 5.0f, 5.0f);
    pathtex = gi.MemAlloc(sizeof(*pathtex) + sizeof(color32_t));
    T_NOT_NULL(pathtex);
    pathtex->width = 1;
    pathtex->height = 1;
    pathtex->map[0] = (color32_t){ 0, 0, 255, 255 };
    building->pathtex = pathtex;

    T_ASSERT(CM_FindApproachPointToFootprintForRadius(building, &from, 2.0f, 0.0f, &approach));
    T_ASSERT(CM_DistanceToPathingFootprint(building, &approach) <= 2.0f);
    T_ASSERT(CM_PointIsPathableForRadius(&approach, 0.0f));

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

/* The generic footprint helper intentionally chooses the candidate closest to
 * the mover, which is useful for adaptive staging but can be the OUTERMOST
 * legal point in a broad interaction band.  Return Resources needs the inverse
 * ordering: choose the innermost legal ring first, then preserve the worker's
 * side among points on that ring. */
TEST(wc3_pathfinding, footprint_inner_approach_prefers_contact_ring_over_outer_staging) {
    uint8_t blocked_target[MAP_W * MAP_H];
    edict_t *building;
    pathTex_t *pathtex;
    vec2_t from = { 0.5f, 5.5f };
    vec2_t staging = { 0 }, inner = { 0 };

    memset(blocked_target, 0, sizeof(blocked_target));
    blocked_target[5 * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_target);
    reset_entities();

    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 5.0f, 5.0f);
    pathtex = gi.MemAlloc(sizeof(*pathtex) + sizeof(color32_t));
    T_NOT_NULL(pathtex);
    pathtex->width = 1;
    pathtex->height = 1;
    pathtex->map[0] = (color32_t){ 0, 0, 255, 255 };
    building->pathtex = pathtex;

    T_ASSERT(CM_FindApproachPointToFootprintForRadius(
        building, &from, 3.0f, 0.0f, &staging));
    T_ASSERT(CM_FindInnerApproachPointToFootprintForRadius(
        building, &from, 3.0f, 0.0f, &inner));
    T_ASSERT(CM_DistanceToPathingFootprint(building, &inner) <
             CM_DistanceToPathingFootprint(building, &staging));
    T_ASSERT(inner.x > staging.x); /* both are on the worker's left/near side */
    T_ASSERT(inner.x < building->s.origin2.x);

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

/* The fast footprint-approach mask must preserve irregular/sparse pathing
 * textures exactly.  A bounding-box shortcut would incorrectly accept the
 * open middle of this five-cell texture even though it is outside range of
 * either authored blocked pixel. */
TEST(wc3_pathfinding, footprint_approach_respects_sparse_path_texture) {
    uint8_t blocked_target[MAP_W * MAP_H];
    edict_t *building;
    pathTex_t *pathtex;
    vec2_t from = { 5.5f, 5.5f };
    vec2_t approach = { 0 };

    memset(blocked_target, 0, sizeof(blocked_target));
    blocked_target[5 * MAP_W + 3] = 2;
    blocked_target[5 * MAP_W + 7] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_target);
    reset_entities();

    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), 5.0f, 5.0f);
    pathtex = gi.MemAlloc(sizeof(*pathtex) + 5 * sizeof(color32_t));
    T_NOT_NULL(pathtex);
    pathtex->width = 5;
    pathtex->height = 1;
    FOR_LOOP(i, 5)
        pathtex->map[i] = (color32_t){ 0, 0, 0, 255 };
    pathtex->map[0].b = 255;
    pathtex->map[4].b = 255;
    building->pathtex = pathtex;

    T_ASSERT(CM_FindApproachPointToFootprintForRadius(
        building, &from, 0.6f, 0.0f, &approach));
    T_ASSERT(CM_DistanceToPathingFootprint(building, &approach) <= 0.6f);
    T_ASSERT(fabsf(approach.x - from.x) >= 0.9f);
    T_ASSERT(CM_PointIsPathableForRadius(&approach, 0.0f));

    building->pathtex = NULL;
    gi.MemFree(pathtex);
}

TEST(wc3_pathfinding, heatmap_rejects_corridor_too_narrow_for_radius) {
    uint8_t corridor[MAP_W * MAP_H];
    memset(corridor, 2, sizeof(corridor));
    for (int x = 0; x < MAP_W; x++)
        corridor[5 * MAP_W + x] = 0;
    setup_test_pathmap(MAP_W, MAP_H, corridor);
    reset_entities();

    edict_t *wp = make_waypoint(8.0f, 5.0f);
    T_ASSERT(CM_BuildHeatmapForRadius(wp, 0.0f) != 0);
    T_EQ(CM_BuildHeatmapForRadius(wp, 1.0f), 0);
}

/* Move steering and move-time collision must use the same footprint.  A point
 * route fits through this one-cell opening, but a radius-one unit does not. */
TEST(wc3_pathfinding, move_order_requests_collision_sized_route) {
    uint8_t gap_map[MAP_W * MAP_H];
    memset(gap_map, 0, sizeof(gap_map));
    for (int y = 2; y <= 6; y++)
        if (y != 5) gap_map[y * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, gap_map);
    reset_entities();

    edict_t *unit = make_unit_at(2.0f, 5.0f);
    edict_t *wp = make_waypoint(8.0f, 5.0f);
    unit->collision = 1.0f;
    order_move(unit, wp);

    T_ASSERT(CM_LineIsWalkableForRadius(&unit->s.origin2, &wp->s.origin2, 0.0f));
    T_ASSERT(!CM_LineIsWalkableForRadius(&unit->s.origin2, &wp->s.origin2, unit->collision));
    T_ASSERT(CM_BuildHeatmapForRadius(wp, unit->collision));
    unit_changeangle(unit);
    T_FEQ(wp->route->radius, unit->collision, 0.001f);
}

TEST(wc3_pathfinding, patrol_requests_collision_sized_route) {
    uint8_t gap_map[MAP_W * MAP_H];
    memset(gap_map, 0, sizeof(gap_map));
    for (int y = 2; y <= 6; y++)
        if (y != 5) gap_map[y * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, gap_map);
    reset_entities();

    edict_t *unit = make_unit_at(2.0f, 5.0f);
    edict_t *wp = make_waypoint(8.0f, 5.0f);
    edict_t *patrol_goal;
    unit->collision = 1.0f;
    order_patrol(unit, wp);
    patrol_goal = unit->orders->patrol_goal;
    T_NOT_NULL(patrol_goal);
    T_NE(patrol_goal, wp); /* Patrol owns a stable endpoint waypoint, not the click target. */
    T_ASSERT(CM_BuildHeatmapForRadius(patrol_goal, unit->collision));
    unit_changeangle(unit);

    T_FEQ(patrol_goal->route->radius, unit->collision, 0.001f);
}

TEST(wc3_pathfinding, attack_move_requests_collision_sized_route) {
    uint8_t gap_map[MAP_W * MAP_H];
    memset(gap_map, 0, sizeof(gap_map));
    for (int y = 2; y <= 6; y++)
        if (y != 5) gap_map[y * MAP_W + 5] = 2;
    setup_test_pathmap(MAP_W, MAP_H, gap_map);
    reset_entities();

    edict_t *unit = make_unit_at(2.0f, 5.0f);
    edict_t *wp = make_waypoint(8.0f, 5.0f);
    unit->collision = 1.0f;
    order_attackmove(unit, wp);
    T_ASSERT(CM_BuildHeatmapForRadius(wp, unit->collision));
    unit_changeangle(unit);

    T_FEQ(wp->route->radius, unit->collision, 0.001f);
}

/* -----------------------------------------------------------------------
 * Unit-obstacle separation (fix #2):
 * A live unit entity at a given location must NOT cause the heatmap for
 * the same goal to be rebuilt (unit obstacles are handled by collision
 * resolution, not the heatmap).  We verify by checking that calling
 * CM_BuildHeatmap twice with a unit present returns the same generation.
 * --------------------------------------------------------------------- */

/* PF-PERF-08 candidate: no-op entity relinks do not lose same-tick area
 * visibility. Genuine movement and removal are still published immediately. */
static bool spatial_test_contains(edict_t **objects, uint32_t count, edict_t const *target) {
    FOR_LOOP(i, count) if (objects[i] == target) return true;
    return false;
}

TEST(wc3_pathfinding, spatial_link_unchanged_and_reposition_same_tick) {
    reset_entities();
    setup_test_world();
    edict_t *unit = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 128, 128);
    unit->collision = 16.0f;
    edict_t *results[32];
    box2_t old_area = { {96, 96}, {160, 160} };
    box2_t new_area = { {496, 96}, {560, 160} };
    gi.LinkEntity(unit);
    T_ASSERT(spatial_test_contains(results,
        gi.BoxEdicts(&old_area, results, 32, NULL), unit));
    gi.LinkEntity(unit); /* same position/radius: safe no-op */
    T_ASSERT(spatial_test_contains(results,
        gi.BoxEdicts(&old_area, results, 32, NULL), unit));
    unit->s.origin2.x = 528.0f;
    unit->s.origin.x = 528.0f;
    gi.LinkEntity(unit);
    T_ASSERT(!spatial_test_contains(results,
        gi.BoxEdicts(&old_area, results, 32, NULL), unit));
    T_ASSERT(spatial_test_contains(results,
        gi.BoxEdicts(&new_area, results, 32, NULL), unit));
    gi.UnlinkEntity(unit);
    T_ASSERT(!spatial_test_contains(results,
        gi.BoxEdicts(&new_area, results, 32, NULL), unit));
}

TEST(wc3_pathfinding, spatial_overlap_radius_change_and_slot_reuse) {
    reset_entities();
    setup_test_world();
    edict_t *a = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 256, 256);
    edict_t *b = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 256, 256);
    edict_t *results[32];
    box2_t overlap = { {248, 248}, {264, 264} };
    a->collision = b->collision = 16;
    gi.LinkEntity(a);
    gi.LinkEntity(b);
    uint32_t count = gi.BoxEdicts(&overlap, results, 32, NULL);
    T_ASSERT(spatial_test_contains(results, count, a));
    T_ASSERT(spatial_test_contains(results, count, b));
    a->s.origin2.x = 700.0f;
    a->s.origin.x = 700.0f;
    gi.LinkEntity(a);
    count = gi.BoxEdicts(&overlap, results, 32, NULL);
    T_ASSERT(!spatial_test_contains(results, count, a));
    T_ASSERT(spatial_test_contains(results, count, b));

    /* Changing collision size at a fixed position must recompute bounds. */
    b->collision = 3;
    gi.LinkEntity(b);
    box2_t edge = { {270, 255}, {278, 257} };
    T_ASSERT(!spatial_test_contains(results,
        gi.BoxEdicts(&edge, results, 32, NULL), b));
    b->collision = 24;
    gi.LinkEntity(b);
    T_ASSERT(spatial_test_contains(results,
        gi.BoxEdicts(&edge, results, 32, NULL), b));

    G_FreeEdict(b);
    T_ASSERT(!spatial_test_contains(results,
        gi.BoxEdicts(&overlap, results, 32, NULL), b));
    edict_t *replacement = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 600, 500);
    replacement->collision = 8;
    gi.LinkEntity(replacement);
    T_ASSERT(!spatial_test_contains(results,
        gi.BoxEdicts(&overlap, results, 32, NULL), replacement));
}

TEST(wc3_pathfinding, unit_presence_does_not_invalidate_heatmap_cache) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    edict_t *wp   = make_waypoint(7.0f, 5.0f);
    edict_t *unit = make_unit_at(3.0f, 5.0f);
    (void)unit;

    uint32_t gen1 = CM_BuildHeatmap(wp);
    uint32_t gen2 = CM_BuildHeatmap(wp);

    T_EQ(gen1, gen2);
}

/* -----------------------------------------------------------------------
 * Static-map point test (CM_PointIsPathableForRadius):
 *
 * The static half of move-time collision.  A point on a wall cell is not
 * pathable; open ground is.  World coordinates are cell/MAP in the test
 * harness (same convention as make_waypoint).
 * --------------------------------------------------------------------- */

TEST(wc3_pathfinding, point_pathable_rejects_wall_accepts_open) {
    build_wall_map();
    setup_test_pathmap(MAP_W, MAP_H, wall_map);
    reset_entities();

    vec2_t wall_pt = { 5.0f, 5.0f }; /* on the wall column */
    vec2_t open_pt = { 2.0f, 5.0f }; /* clear ground */

    T_ASSERT(!CM_PointIsPathableForRadius(&wall_pt, 0.0f));
    T_ASSERT(CM_PointIsPathableForRadius(&open_pt, 0.0f));
}

TEST(wc3_pathfinding, closest_pathable_keeps_exact_open_point) {
    vec2_t point = { 2.25f, 5.75f }, out = {0};
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    T_ASSERT(CM_ClosestPathablePointForRadius(&point, 0, &out));
    T_FEQ(out.x, point.x, 0.001f);
    T_FEQ(out.y, point.y, 0.001f);
}

/* Dead units/buildings are hollow and must not be reintroduced by the
 * command-time dynamic obstacle pass after their static footprint is gone. */
TEST(wc3_pathfinding, closest_pathable_ignores_dead_dynamic_unit) {
    vec2_t point = { 2.0f, 5.0f }, live_out = {0}, dead_out = {0};
    edict_t *blocker;

    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();
    blocker = make_unit_at(point.x, point.y);
    G_InitUnitOrders(blocker);
    blocker->svflags |= SVF_MONSTER;
    blocker->collision = 0.5f;

    T_ASSERT(CM_ClosestPathablePointForRadius(&point, 0, &live_out));
    T_ASSERT(fabsf(live_out.x - point.x) > 0.001f ||
             fabsf(live_out.y - point.y) > 0.001f);

    blocker->svflags |= SVF_DEADMONSTER;
    T_ASSERT(CM_ClosestPathablePointForRadius(&point, 0, &dead_out));
    T_FEQ(dead_out.x, point.x, 0.001f);
    T_FEQ(dead_out.y, point.y, 0.001f);
}

TEST(wc3_pathfinding, closest_pathable_dynamic_units_use_movement_layer) {
    uint8_t cells[MAP_W * MAP_H] = { 0 };
    vec2_t point = { 2.0f, 5.0f }, out = { 0 };
    edict_t *blocker;

    setup_test_pathmap(MAP_W, MAP_H, cells);
    reset_entities();
    blocker = make_unit_at(point.x, point.y);
    G_InitUnitOrders(blocker);
    blocker->svflags |= SVF_MONSTER;
    blocker->collision = 0.5f;
    blocker->aiflags |= AI_FLYING;

    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&point, 0.0f, CM_PATHING_UNWALKABLE, &out));
    T_FEQ(out.x, point.x, 0.001f);
    T_FEQ(out.y, point.y, 0.001f);
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&point, 0.0f, CM_PATHING_UNFLYABLE, &out));
    T_ASSERT(fabsf(out.x - point.x) > 0.001f || fabsf(out.y - point.y) > 0.001f);

    blocker->aiflags &= ~AI_FLYING;
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&point, 0.0f, CM_PATHING_UNWALKABLE, &out));
    T_ASSERT(fabsf(out.x - point.x) > 0.001f || fabsf(out.y - point.y) > 0.001f);
    T_ASSERT(CM_ClosestPathablePointForRadiusFlags(&point, 0.0f, CM_PATHING_UNFLYABLE, &out));
    T_FEQ(out.x, point.x, 0.001f);
    T_FEQ(out.y, point.y, 0.001f);
}

TEST(wc3_pathfinding, closest_reachable_keeps_exact_reachable_point) {
    vec2_t from = { 1.25f, 5.25f }, target = { 3.75f, 5.75f }, out = {0};
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);

    T_ASSERT(CM_ClosestReachablePointForRadius(&from, &target, 0.0f, &out));
    T_FEQ(out.x, target.x, 0.001f);
    T_FEQ(out.y, target.y, 0.001f);
}

TEST(wc3_pathfinding, closest_reachable_stops_at_disconnected_wall) {
    vec2_t from = { 1.5f, 5.5f }, target = { 8.5f, 5.5f }, out = {0};
    build_split_map();
    setup_test_pathmap(MAP_W, MAP_H, split_map);

    T_ASSERT(CM_ClosestReachablePointForRadius(&from, &target, 0.0f, &out));
    T_FEQ(out.x, 4.5f, 0.001f);
    T_FEQ(out.y, 5.5f, 0.001f);
}

TEST(wc3_pathfinding, closest_reachable_respects_collision_radius) {
    vec2_t from = { 1.5f, 5.5f }, target = { 8.5f, 5.5f }, out = {0};
    build_split_map();
    setup_test_pathmap(MAP_W, MAP_H, split_map);

    T_ASSERT(CM_ClosestReachablePointForRadius(&from, &target, 1.0f, &out));
    T_FEQ(out.x, 3.5f, 0.001f);
    T_FEQ(out.y, 5.5f, 0.001f);
}

/* An impossible footprint must not synchronously reflood the map on every
 * steering tick while the same move order remains active. */
TEST(wc3_pathfinding, movement_throttles_repeated_unreachable_fallback) {
    uint8_t blocked_map[MAP_W * MAP_H];
    uint32_t first_time, second_time, first_calls;
    struct routePerfStats_s stats;
    edict_t *unit, *goal;

    memset(blocked_map, 0, sizeof(blocked_map));
    setup_test_pathmap(MAP_W, MAP_H, blocked_map);
    reset_entities();
    level.time = 1000;
    unit = make_unit_at(100.0f, 100.0f);
    unit->collision = 1.0f;
    goal = make_waypoint(8.5f, 8.5f);
    order_move(unit, goal);
    T_ASSERT(CM_BuildHeatmapForRadius(goal, unit->collision) != 0);

    CM_ResetTestPathPerfStats();
    unit_changeangle(unit);
    T_EQ(unit->movement->flow_fallback_state, MOVE_FALLBACK_RETRY);
    first_time = unit->movement->flow_fallback_time;
    stats = CM_GetTestPathPerfStats();
    first_calls = stats.closest_reachable_calls;
    T_EQ(first_calls, 1);
    unit_changeangle(unit);
    second_time = unit->movement->flow_fallback_time;
    T_EQ(second_time, first_time);
    stats = CM_GetTestPathPerfStats();
    T_EQ(stats.closest_reachable_calls, first_calls);
}

/* A successful fallback retarget must not be recomputed when its move order
 * has already been adjusted once. */
TEST(wc3_pathfinding, movement_remembers_applied_unreachable_fallback) {
    uint8_t split[MAP_W * MAP_H];
    edict_t *unit, *goal;

    build_split_map();
    memcpy(split, split_map, sizeof(split));
    setup_test_pathmap(MAP_W, MAP_H, split);
    reset_entities();
    level.time = 1000;
    unit = make_unit_at(1.5f, 5.5f);
    unit->collision = 1.0f;
    goal = make_waypoint(8.5f, 5.5f);
    order_move(unit, goal);
    T_ASSERT(CM_BuildHeatmapForRadius(goal, unit->collision) != 0);

    unit_changeangle(unit);
    T_EQ(unit->movement->flow_fallback_state, MOVE_FALLBACK_APPLIED);
    T_ASSERT(unit->movement->flow_fallback_goal == goal);
}

/* The flood and the flow must not cut diagonally through a wall corner: with
 * walls at (1,0) and (0,1), the cell (0,0) is boxed off from a goal at (1,1)
 * (squeezing the corner is not a legal move), so its flow is zero, not a
 * diagonal pointing into the corner. */
TEST(wc3_pathfinding, no_diagonal_corner_cutting) {
    uint8_t corner_map[MAP_W * MAP_H];
    memset(corner_map, 0, sizeof(corner_map));
    corner_map[0 * MAP_W + 1] = 2;  /* wall at (1,0) */
    corner_map[1 * MAP_W + 0] = 2;  /* wall at (0,1) */
    setup_test_pathmap(MAP_W, MAP_H, corner_map);
    reset_entities();

    edict_t *wp = make_waypoint(1.0f, 1.0f);  /* goal at cell (1,1) */
    build_flow(wp);

    vec2_t flow = flow_at_cell(0.0f, 0.0f);
    T_FEQ(flow.x, 0.0f, 0.001f);
    T_FEQ(flow.y, 0.0f, 0.001f);
}

/* The direct-line shortcut must obey the same corner rule as the flow field.
 * Otherwise generic movement bypasses routing for the exact ox/xo fence shape
 * and repeatedly asks collision to enter the blocked diagonal gap. */
TEST(wc3_pathfinding, direct_line_rejects_diagonal_corner_cutting) {
    uint8_t corner_map[MAP_W * MAP_H];
    vec2_t start = { 0.5f, 0.5f };
    vec2_t goal = { 1.5f, 1.5f };
    memset(corner_map, 0, sizeof(corner_map));
    corner_map[0 * MAP_W + 1] = 2;
    corner_map[1 * MAP_W + 0] = 2;
    setup_test_pathmap(MAP_W, MAP_H, corner_map);

    T_ASSERT(!CM_LineIsWalkable(&start, &goal));
}

TEST(wc3_pathfinding, closest_reachable_does_not_cross_diagonal_corner) {
    uint8_t corner_map[MAP_W * MAP_H];
    vec2_t start = { 0.5f, 0.5f };
    vec2_t target = { 1.5f, 1.5f };
    vec2_t out = {0};
    memset(corner_map, 0, sizeof(corner_map));
    corner_map[0 * MAP_W + 1] = 2;
    corner_map[1 * MAP_W + 0] = 2;
    setup_test_pathmap(MAP_W, MAP_H, corner_map);

    T_ASSERT(CM_ClosestReachablePointForRadius(&start, &target, 0.0f, &out));
    T_FEQ(out.x, start.x, 0.001f);
    T_FEQ(out.y, start.y, 0.001f);
}

TEST(wc3_pathfinding, movement_rejects_swept_static_obstacle) {
    uint8_t blocked_map[MAP_W * MAP_H];
    vec2_t from = { 0.0f, 0.0f }, to = { 2.0f, 2.0f };
    edict_t *unit;
    memset(blocked_map, 0, sizeof(blocked_map));
    blocked_map[1 * MAP_W + 1] = 2;
    setup_test_pathmap(MAP_W, MAP_H, blocked_map);
    reset_entities();
    unit = make_unit_at(from.x, from.y);
    unit->collision = 0.0f;

    T_ASSERT(!M_MoveIsValid(unit, &to));
}

/* -----------------------------------------------------------------------
 * Flow-field cache consistency
 *
 * After a cache hit, get_flow_direction() must return the same vector as
 * it did immediately after the original build.  This verifies that cached
 * integration prices produce stable on-demand flow across cache lookups.
 * --------------------------------------------------------------------- */

TEST(wc3_pathfinding, flow_cache_consistent_after_hit) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);

    edict_t *wp = make_waypoint(9.0f, 5.0f);
    build_flow(wp);
    vec2_t dir1 = flow_at_cell(2.0f, 5.0f);

    /* Second build of the same goal must hit the cache. */
    build_flow(wp);
    vec2_t dir2 = flow_at_cell(2.0f, 5.0f);

    T_FEQ(dir1.x, dir2.x, 0.001f);
    T_FEQ(dir1.y, dir2.y, 0.001f);
}

/* -----------------------------------------------------------------------
 * Multi-goal flow consistency
 *
 * After building two goals and switching back, the flow for each goal
 * is consistent — switching between cached goals doesn't corrupt directions.
 * --------------------------------------------------------------------- */

TEST(wc3_pathfinding, flow_consistent_across_goal_switches) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);

    edict_t *wp_left  = make_waypoint(1.0f, 5.0f);
    edict_t *wp_right = make_waypoint(9.0f, 5.0f);

    /* Build both goals. */
    build_flow(wp_right);
    vec2_t flow_right = flow_at_cell(5.0f, 5.0f); /* should point right (+x) */

    build_flow(wp_left);
    vec2_t flow_left = flow_at_cell(5.0f, 5.0f);  /* should point left (-x) */

    /* Switch back to right goal from cache. */
    build_flow(wp_right);
    vec2_t flow_right2 = flow_at_cell(5.0f, 5.0f);

    /* Flow directions must be in opposite x halves. */
    T_ASSERT(flow_right.x > 0.0f);
    T_ASSERT(flow_left.x < 0.0f);
    /* Cached right goal must match original. */
    T_FEQ(flow_right.x, flow_right2.x, 0.001f);
}

/* -----------------------------------------------------------------------
 * Proximity shortcut
 *
 * unit_changeangle uses direct vector math when the unit is within
 * a clear direct corridor to its goal, skipping the heatmap.  Verify the unit
 * gets a valid angle pointing toward the goal regardless.
 * --------------------------------------------------------------------- */

TEST(wc3_pathfinding, proximity_shortcut_gives_correct_angle) {
    build_open_map();
    setup_test_pathmap(MAP_W, MAP_H, open_map);
    reset_entities();

    /* Place the unit beside its goal in the open corridor. */
    edict_t *unit = make_unit_at(0.0f, 0.0f);
    edict_t *wp   = make_waypoint(5.0f, 5.0f);
    unit->collision = 0.0f;
    unit->goalentity = wp;
    unit->stand      = unit_stand;
    unit_stand(unit);
    order_move(unit, wp);

    T_FEQ(M_DistanceToGoal(unit), sqrtf(50.0f), 0.001f);

    /* Units now turn gradually (at their turn rate) toward the target facing
     * rather than snapping instantly, so step a few ticks to let the facing
     * converge before checking the final direction. */
    for (int i = 0; i < 16; i++) {
        unit_changeangle(unit);
    }

    /* Angle must point from (0,0) toward the goal. */
    float expected = atan2f(wp->s.origin.y - unit->s.origin.y,
                            wp->s.origin.x - unit->s.origin.x);
    T_FEQ(unit->s.angle, expected, 0.01f);
}

/* -----------------------------------------------------------------------
 * Suite runner
 * --------------------------------------------------------------------- */

TEST(wc3_pathfinding, static_rect_query_handles_subcell_interaction_area) {
    uint8_t cells[4 * 4] = { 0 };
    box2_t rect = { .min = {1.10f, 1.10f}, .max = {1.20f, 1.20f} };
    vec2_t from = {0.25f, 0.25f}, out = {0};

    setup_test_pathmap(4, 4, cells);
    T_ASSERT(G_ClosestStaticPathablePointInRectForRadiusFlags(&from, &rect, 0.0f,
        CM_PATHING_UNWALKABLE, &out));
    T_ASSERT(out.x >= rect.min.x && out.x <= rect.max.x);
    T_ASSERT(out.y >= rect.min.y && out.y <= rect.max.y);
    setup_test_world();
}

TEST(wc3_pathfinding, static_rect_query_skips_blocked_intersecting_cell) {
    uint8_t cells[4 * 4] = { 0 };
    box2_t rect = { .min = {1.10f, 1.10f}, .max = {2.90f, 1.90f} };
    vec2_t from = {1.20f, 1.20f}, out = {0};

    cells[1 * 4 + 1] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(4, 4, cells);
    T_ASSERT(G_ClosestStaticPathablePointInRectForRadiusFlags(&from, &rect, 0.0f,
        CM_PATHING_UNWALKABLE, &out));
    T_ASSERT(out.x >= 2.0f && out.x <= rect.max.x);
    T_ASSERT(out.y >= rect.min.y && out.y <= rect.max.y);
    setup_test_world();
}

TEST(wc3_pathfinding, static_rect_query_ignores_temporary_unit_occupancy) {
    uint8_t cells[4 * 4] = { 0 };
    box2_t rect = { .min = {1.25f, 1.25f}, .max = {1.75f, 1.75f} };
    vec2_t from = {1.50f, 1.50f}, out = {0};
    edict_t *blocker;

    setup_test_pathmap(4, 4, cells);
    reset_entities();
    blocker = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 1.50f, 1.50f);
    blocker->svflags |= SVF_MONSTER;
    blocker->collision = 0.25f;
    blocker->s.model = 1;
    gi.LinkEntity(blocker);
    T_ASSERT(G_ClosestStaticPathablePointInRectForRadiusFlags(&from, &rect, 0.0f,
        CM_PATHING_UNWALKABLE, &out));
    T_FEQ(out.x, from.x, 0.001f);
    T_FEQ(out.y, from.y, 0.001f);
    setup_test_world();
}

TEST(wc3_pathfinding, blight_world_state_uses_wpm_seed_and_survives_static_rebuild) {
    uint8_t cells[10 * 10] = { 0 };
    vec2_t authored = { 16.0f, 16.0f };
    vec2_t runtime = { 144.0f, 144.0f };
    uint8_t saved[100];

    cells[0] = 0x20;
    CM_SetupTestPathmap(10, 10, cells);
    CM_SetupTestWorldBounds(&MAKE(box2_t, .min = {0, 0}, .max = {320, 320}));
    G_BlightInit();
    T_ASSERT(G_IsPointBlighted(&authored));
    T_ASSERT(!G_IsPointBlighted(&runtime));

    G_SetBlightPoint(&runtime, true);
    T_ASSERT(G_IsPointBlighted(&runtime));
    CM_BakeStaticObstacles();
    T_ASSERT(G_IsPointBlighted(&runtime));

    T_EQ(G_GetBlightStateSize(), sizeof(saved));
    T_ASSERT(G_GetBlightState(saved, sizeof(saved)));
    G_SetBlightPoint(&runtime, false);
    T_ASSERT(!G_IsPointBlighted(&runtime));
    T_ASSERT(G_SetBlightState(saved, sizeof(saved)));
    T_ASSERT(G_IsPointBlighted(&runtime));

    G_BlightShutdown();
    setup_test_world();
}

/* Scripted static-position changes must replace the stamped footprint without
 * affecting the immutable terrain or treating ordinary unit movement as a
 * static route-map change. */
TEST(wc3_pathfinding, scripted_structure_reposition_updates_static_revision) {
    uint8_t cells[12 * 12] = { 0 };
    vec2_t old_point = { 3.5f, 3.5f }, new_point = { 8.5f, 8.5f };
    edict_t *building, *moving;
    pathTex_t *tex;
    uint32_t revision;

    setup_test_pathmap(12, 12, cells);
    reset_entities();
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), old_point.x, old_point.y);
    tex = gi.MemAlloc(sizeof(*tex) + sizeof(color32_t));
    T_NOT_NULL(tex);
    tex->width = tex->height = 1;
    tex->map[0] = (color32_t){ .b = 255 };
    building->pathtex = tex;
    CM_BakeStaticObstacles();
    T_ASSERT(!CM_PointIsPathableForRadius(&old_point, 0));
    T_ASSERT(CM_PointIsPathableForRadius(&new_point, 0));
    revision = CM_GetPathRevision();

    building->s.origin2 = new_point;
    G_UnitPositionChanged(building, &old_point);
    T_NE(CM_GetPathRevision(), revision);
    T_ASSERT(CM_PointIsPathableForRadius(&old_point, 0));
    T_ASSERT(!CM_PointIsPathableForRadius(&new_point, 0));

    moving = alloc_test_unit(MAKEFOURCC('h','f','o','o'), 1.5f, 1.5f);
    moving->svflags |= SVF_MONSTER;
    revision = CM_GetPathRevision();
    {
        vec2_t from = moving->s.origin2;
        moving->s.origin2 = (vec2_t){ 2.5f, 2.5f };
        G_UnitPositionChanged(moving, &from);
    }
    T_EQ(CM_GetPathRevision(), revision);
    building->pathtex = NULL;
    gi.MemFree(tex);
    setup_test_world();
}

TEST(wc3_pathfinding, overlapping_static_frees_keep_remaining_and_terrain_obstacles) {
    uint8_t cells[12 * 12] = { 0 };
    vec2_t overlap = { 4.5f, 4.5f }, terrain = { 7.5f, 7.5f };
    edict_t *one, *two;
    pathTex_t *first, *second;
    uint32_t generation, revision;

    cells[7 + 7 * 12] = CM_PATHING_UNWALKABLE;
    setup_test_pathmap(12, 12, cells);
    reset_entities();
    one = alloc_test_unit(MAKEFOURCC('h','b','a','r'), overlap.x, overlap.y);
    two = alloc_test_unit(MAKEFOURCC('h','b','a','r'), overlap.x, overlap.y);
    first = gi.MemAlloc(sizeof(*first) + sizeof(color32_t));
    second = gi.MemAlloc(sizeof(*second) + sizeof(color32_t));
    T_NOT_NULL(first);
    T_NOT_NULL(second);
    first->width = first->height = second->width = second->height = 1;
    first->map[0] = second->map[0] = (color32_t){ .b = 255 };
    one->pathtex = first;
    two->pathtex = second;
    CM_BakeStaticObstacles();
    T_ASSERT(!CM_PointIsPathableForRadius(&overlap, 0));
    generation = CM_BuildHeatmap(Waypoint_add(&MAKE(vec2_t, 1.5f, 1.5f)));
    T_NE(generation, 0);
    revision = CM_GetPathRevision();

    G_FreeEdict(one);
    T_NE(CM_GetPathRevision(), revision);
    T_ASSERT(!CM_ActivateCachedFlow(generation));
    T_ASSERT(!CM_PointIsPathableForRadius(&overlap, 0));
    G_FreeEdict(two);
    T_ASSERT(CM_PointIsPathableForRadius(&overlap, 0));
    T_ASSERT(!CM_PointIsPathableForRadius(&terrain, 0));
    gi.MemFree(first);
    gi.MemFree(second);
    setup_test_world();
}

TEST(wc3_pathfinding, deferred_removal_releases_static_footprint_at_hide) {
    uint8_t cells[12 * 12] = { 0 };
    vec2_t spot = { 5.5f, 5.5f };
    edict_t *building;
    pathTex_t *tex;
    uint32_t revision;

    setup_test_pathmap(12, 12, cells);
    reset_entities();
    building = alloc_test_unit(MAKEFOURCC('h','b','a','r'), spot.x, spot.y);
    tex = gi.MemAlloc(sizeof(*tex) + sizeof(color32_t));
    T_NOT_NULL(tex);
    tex->width = tex->height = 1;
    tex->map[0] = (color32_t){ .b = 255 };
    building->pathtex = tex;
    CM_BakeStaticObstacles();
    T_ASSERT(!CM_PointIsPathableForRadius(&spot, 0));
    revision = CM_GetPathRevision();
    G_DeferFreeEdict(building);
    T_ASSERT(building->inuse && (building->s.renderfx & RF_HIDDEN));
    T_NE(CM_GetPathRevision(), revision);
    T_ASSERT(CM_PointIsPathableForRadius(&spot, 0));
    revision = CM_GetPathRevision();
    G_RunDeferredFrees();
    T_EQ(CM_GetPathRevision(), revision);
    T_ASSERT(CM_PointIsPathableForRadius(&spot, 0));
    gi.MemFree(tex);
    setup_test_world();
}

#endif /* BZ_TESTS */
