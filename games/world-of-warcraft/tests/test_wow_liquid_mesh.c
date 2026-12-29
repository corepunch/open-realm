#include "test.h"
#include <stdint.h>
#include <string.h>
#include "games/world-of-warcraft/renderer/wow/r_wowmap_liquid.h"

TEST(wow_adt_liquid_mesh, visible_cells_emit_two_diagonal_triangles_and_skip_dry_cells) {
    wowLiquid_t liquid = {0};
    vec3_t points[8 * 8 * 6];
    wowLiquidBuild_t build = { 100.0f, 200.0f, 2.0f, points, 0 };
    liquid.mask = (uint64_t)1 << (2 * 8 + 3);
    liquid.z[2][3] = 4.0f; liquid.z[2][4] = 5.0f;
    liquid.z[3][4] = 6.0f; liquid.z[3][3] = 7.0f;
    Wow_BuildLiquidPoints(&liquid, &build);
    T_EQ(build.count, 6);
    T_ASSERT(points[0].x == 96.0f && points[0].y == 194.0f && points[0].z == 4.0f);
    T_ASSERT(points[2].x == 94.0f && points[2].y == 192.0f && points[2].z == 6.0f);
    T_ASSERT(points[3].x == points[0].x && points[3].y == points[0].y);
    liquid.mask = 0; build.count = 0;
    Wow_BuildLiquidPoints(&liquid, &build);
    T_EQ(build.count, 0);
}

TEST(wow_adt_liquid_mesh, flat_full_layer_collapses_to_one_quad) {
    wowLiquid_t liquid = {0};
    vec3_t points[8 * 8 * 6];
    wowLiquidBuild_t build = { 10.0f, 20.0f, 1.0f, points, 0 };
    liquid.mask = UINT64_MAX;
    for (int y = 0; y < 9; y++) for (int x = 0; x < 9; x++) liquid.z[y][x] = 3.0f;
    Wow_BuildLiquidPoints(&liquid, &build);
    T_EQ(build.count, 6);
    T_ASSERT(points[2].x == 2.0f && points[2].y == 12.0f && points[2].z == 3.0f);
}

TEST(wow_adt_liquid_mesh, complete_sloped_grid_keeps_all_corners_and_repeating_phase) {
    wowLiquid_t liquid = {.mask = UINT64_MAX};
    vec3_t points[8 * 8 * 6];
    wowLiquidBuild_t build = {100, 200, 2, points, 0};
    liquid.z[8][8] = 4;
    Wow_BuildLiquidPoints(&liquid, &build);
    T_EQ(build.count, 384);
    T_FEQ(points[382].z, 4, 0);
    T_FEQ(Wow_LiquidPhase(0), 0, 0);
    T_FEQ(Wow_LiquidPhase(4000), 0.5f, 0);
    T_FEQ(Wow_LiquidPhase(8000), 0, 0);
}
