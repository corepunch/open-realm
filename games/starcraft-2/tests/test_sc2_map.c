/*
 * test_sc2_map.c - StarCraft II map fixture coverage.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "common.h"
#include "common/net.h"
#include "games/starcraft-2/common/sc2_coords.h"
#include "games/starcraft-2/common/sc2_map.h"
#include "test.h"
#include "games/starcraft-2/renderer/sc2/r_sc2map.h"
#include "games/starcraft-2/renderer/sc2/sc2_shadow.h"
#include "games/starcraft-2/renderer/sc2/r_sc2_ramps.h"
#include "games/starcraft-2/renderer/m3/r_m3.h"
#include "games/warcraft-3/renderer/w3m/r_terrain_layers.h"

#ifndef TEST_SC2_MPQ
#define TEST_SC2_MPQ "build/tests/test-sc2.SC2Maps"
#endif

#define TEST_SC2_SRC_DIR "games/starcraft-2/tests/resources-src"
#define TEST_SC2_TINY_DIR TEST_SC2_SRC_DIR "/Maps/Test/Tiny.SC2Map"
#define TEST_SC2_SHORT_TERRAIN_DIMENSIONS 0
#define TEST_SC2_ZERO_TERRAIN_DIMENSIONS  1
#define TEST_SC2_HUGE_TERRAIN_DIMENSIONS  2

static bool sc2_tests_initialized;
static uint32_t short_terrain_dimensions;
static cstring_t test_catalog_profile_after_load(cstring_t name,cstring_t fallback) {
    return !strcmp(name,"sc2_catalog_profile") ? "void" : fallback;
}

static float test_grid_height(void const *data, uint32_t x, uint32_t y) {
    float const *heights = data;

    return heights[x + y * 3];
}

/* Grid derivatives stay smooth regardless of render-cell triangulation or omitted cliff cells. */
TEST(sc2_map, shared_grid_normals) {
    float flat[9] = {0};
    float slope[9] = {0,1,2, 0,1,2, 0,1,2};
    terrainNormals_t grid = { flat, test_grid_height, 3, 3, 1.0f };
    vec3_t normal = R_TerrainGridNormal(&grid, 1, 1);

    T_FEQ(normal.x, 0.0f, 0.0001f); T_FEQ(normal.y, 0.0f, 0.0001f); T_FEQ(normal.z, 1.0f, 0.0001f);
    grid.data = slope; normal = R_TerrainGridNormal(&grid, 1, 1);
    T_FEQ(normal.x, -0.707107f, 0.0001f); T_FEQ(normal.y, 0.0f, 0.0001f); T_FEQ(normal.z, 0.707107f, 0.0001f);
}

/* Camera-only spatial filtering suppresses narrow depressions without changing exact terrain queries. */
TEST(sc2_map, camera_height_blurs_narrow_depressions) {
    uint32_t const side = 17, count = side * side;
    sc2MapHeightMap_t *layer = MemAlloc(sizeof(*layer) + count * sizeof(*layer->data));
    sc2Map_t map = { .MapInfo = { .width = 16, .height = 16 }, .cell_size = 1.0f, .t3HeightMap = layer };
    uint32_t i;

    memset(layer, 0, sizeof(*layer) + count * sizeof(*layer->data));
    layer->width = side; layer->height = side;
    for (i = 0; i < count; i++) layer->data[i].height = 11;
    T_FEQ(sc2_map_broad_height_at_point(&map, 8.0f, 8.0f), 10.0f, 0.001f);
    layer->data[8 + 8 * side].height = 1;
    T_FEQ(sc2_map_height_at_point(&map, 8.0f, 8.0f), 0.0f, 0.001f);
    T_FEQ(sc2_map_broad_height_at_point(&map, 8.0f, 8.0f), 10.0f, 0.001f);
    MemFree(layer);
}

TEST(sc2_map, flying_unit_height_is_terrain_relative) {
    T_FEQ(sc2_unit_world_height(0.4f, 3.75f, true), 4.15f, 0.001f);
    T_FEQ(sc2_unit_world_height(0.4f, 3.75f, false), 0.4f, 0.001f);
}

TEST(sc2_map, ramp_join_matches_ground_triangles) {
    float height[] = { 0, 0, 0, 4 };
    /* A diagonal cliff lip at the cell center lies on the emitted 00--11 edge. */
    T_FEQ(r_sc2_ground_triangle_height(height, (vec2_t){0.5f,0.5f}), 2, 0.0001f);
    T_FEQ(r_sc2_ground_triangle_height(height, (vec2_t){0.75f,0.5f}), 2, 0.0001f);
    T_FEQ(r_sc2_ground_triangle_height(height, (vec2_t){0.5f,0.75f}), 2, 0.0001f);
}

TEST(sc2_map, ramp_footprints_select_authored_straight_and_diagonal_meshes) {
    /* TRaynor01's actual ramp boxes, with only their four outside tier samples needed here. */
    sc2MapSyncCliffLevel_t *grid = calloc(1, sizeof(*grid) + 136*160*sizeof(uint16_t));
    grid->width = 136; grid->height = 160;
    FOR_LOOP(i, 136*160) grid->data[i] = 64;
    sc2Map_t map = { .t3SyncCliffLevel = grid };
    sc2Ramp_t ramp = { .lo = 1, .hi = 2,
        .mid = { .up = {0,1}, .right = {1,0}, .center = {102,34}, .width = 2, .height = 2 },
        .edge = { { .up = {0,1}, .right = {1,0}, .center = {99,34}, .width = 1, .height = 2 },
            { .up = {0,1}, .right = {1,0}, .center = {105,34}, .width = 1, .height = 2 } } };
    grid->data[98+36*136] = grid->data[106+36*136] = 128;
    sc2RampPiece_t left = r_sc2_ramp_piece(&map, &ramp, 0), right = r_sc2_ramp_piece(&map, &ramp, 1);
    T_STREQ(left.config, "BQRC"); T_EQ(left.rotation, 0);
    T_STREQ(right.config, "BCRQ"); T_EQ(right.rotation, 1);
    T_FEQ(left.bounds.max.y-left.bounds.min.y, 4, 0.001f);
    map.t3Terrain.ramps = &ramp; ARRAY_COUNT(map.t3Terrain.ramps) = 1;
    T_ASSERT(r_sc2_ramp_covers_ground(&map, (vec2_t){99,34}));
    T_ASSERT(!r_sc2_ramp_covers_ground(&map, (vec2_t){101,34}));
    ramp.mid = (sc2RampBox_t){ .up = {-0.7071068f,-0.7071068f}, .right = {-0.7071068f,0.7071068f}, .center = {50,90}, .width = 2.828427f, .height = 2.828427f };
    ramp.edge[0] = (sc2RampBox_t){ .up = {0,-1}, .right = {-1,0}, .center = {52,88}, .width = 2, .height = 2 };
    ramp.edge[1] = (sc2RampBox_t){ .up = {0,-1}, .right = {-1,0}, .center = {48,92}, .width = 2, .height = 2 };
    left = r_sc2_ramp_piece(&map, &ramp, 0); right = r_sc2_ramp_piece(&map, &ramp, 1);
    T_STREQ(left.config, "BQQR"); T_EQ(left.rotation, 1);
    /* This cyclic configuration resolves to the archive's QBRQ orientation, not lexicographic BRQQ. */
    T_STREQ(right.config, "BRQQ"); T_EQ(right.rotation, 3);
    /* BQQR is L-shaped: its NE 2x2 block is absent. After rotation, keep only the NW block. */
    T_ASSERT(r_sc2_ramp_covers_ground(&map, (vec2_t){50.5f,87.5f}));
    T_ASSERT(r_sc2_ramp_covers_ground(&map, (vec2_t){52.5f,89.5f}));
    T_ASSERT(!r_sc2_ramp_covers_ground(&map, (vec2_t){51.5f,88.5f}));
    T_ASSERT(r_sc2_ramp_covers_ground(&map, (vec2_t){53,87}));
    T_ASSERT(!r_sc2_ramp_covers_ground(&map, (vec2_t){51,89}));
    free(grid);
}

TEST(sc2_map, cliff_weld_requires_matching_height_and_normal_hemisphere) {
    vertex_t base = {.position={1,2,3},.normal={1,0,0}};
    vertex_t seam = {.position={1,2,3},.normal={0.5f,0.5f,0}};
    vertex_t stacked = {.position={1,2,4},.normal={1,0,0}};
    vertex_t opposed = {.position={1,2,3},.normal={-1,0,0}};
    vertex_t zero = {.position={1,2,3},.normal={0,0,0}};

    T_ASSERT(R_CliffWeldCompatible(&base, 1, &seam, 2, 0.001f));
    T_ASSERT(!R_CliffWeldCompatible(&base, 1, &seam, 1, 0.001f));
    T_ASSERT(!R_CliffWeldCompatible(&base, 1, &stacked, 2, 0.001f));
    T_ASSERT(!R_CliffWeldCompatible(&base, 1, &opposed, 2, 0.001f));
    T_ASSERT(!R_CliffWeldCompatible(&base, 1, &zero, 2, 0.001f));
}

TEST(sc2_map, m3_division_faces_pack_into_model_ranges) {
    uint16_t a[] = {0,1,2}, b[] = {2,3,0}, indices[6];
    m3Divisions_t divisions[2] = {{.facesNum=3,.faces=a}, {.facesNum=3,.faces=b}};
    T_EQ((int)m3_pack_division_faces(divisions, 2, indices), 6);
    T_EQ((int)divisions[0].indexofs, 0); T_EQ((int)divisions[1].indexofs, 6);
    T_EQ(indices[0], 0); T_EQ(indices[3], 2); T_EQ(indices[5], 0);
}

TEST(sc2_map, hard_tile_matrix_maps_prism_to_authored_surface) {
    sc2MapHardTile_t tile = {
        .position = { 10, 20, 3 },
        .normal = { 0,0,1 },
        .start = { -2,0,0 },
        .end = { 2,0,0 },
        .scale = { 1.5f, 1 },
    };
    mat4_t matrix;
    vec3_t start_left, end_right, long_end, width_edge, top;

    r_sc2_hard_tile_matrix(&tile, &matrix);
    start_left = Matrix4_multiply_vector3(&matrix, &(vec3_t){-.5f,-.5f,1});
    end_right = Matrix4_multiply_vector3(&matrix, &(vec3_t){.5f,.5f,1});
    long_end = Matrix4_multiply_vector3(&matrix, &(vec3_t){0,.5f,1});
    width_edge = Matrix4_multiply_vector3(&matrix, &(vec3_t){.5f,0,1});
    top = Matrix4_multiply_vector3(&matrix, &(vec3_t){0,0,1});
    T_FEQ(start_left.x, 8, .0001f); T_FEQ(start_left.y, 21.5f, .0001f); T_FEQ(start_left.z, 3, .0001f);
    T_FEQ(end_right.x, 12, .0001f); T_FEQ(end_right.y, 18.5f, .0001f); T_FEQ(end_right.z, 3, .0001f);
    T_FEQ(long_end.x, 12, .0001f); T_FEQ(long_end.y, 20, .0001f);
    T_FEQ(width_edge.x, 10, .0001f); T_FEQ(width_edge.y, 18.5f, .0001f);
    T_FEQ(top.x, 10, .0001f); T_FEQ(top.y, 20, .0001f); T_FEQ(top.z, 3, .0001f);
}

/* The old road max(authored Z, terrain+.05) hid rings at terrain+.02. */
TEST(sc2_map, hard_tile_surface_matches_terrain_below_selection) {
    vertex_t ground[] = {
        {.position={0,0,2.5f}, .normal={0,0,1}},
        {.position={1,0,2.5f}, .normal={0,0,1}},
        {.position={1,1,2.5f}, .normal={0,0,1}} }, road[3], out[18];
    memcpy(road, ground, sizeof(road));
    FOR_LOOP(i, 3) road[i].position.z = 3;
    uint32_t n = r_sc2_clip_road(road, ground, out);
    T_EQ(n, 3);
    FOR_LOOP(i, n) T_FEQ(out[i].position.z, 2.5f, .0001f);
    FOR_LOOP(i, 3) ground[i].position.z = 3.08f;
    n = r_sc2_clip_road(road, ground, out);
    T_EQ(n, 3);
    FOR_LOOP(i, n) T_FEQ(out[i].position.z, 3.08f, .0001f);
}

/* A wide road crosses the diagonal of a non-planar cell; UV and coverage survive the cut. */
TEST(sc2_map, hard_tile_clips_at_terrain_diagonal) {
    vertex_t road[] = {
        {.position={-1,-1,9}, .texcoord={-1,-1}},
        {.position={3,-1,9}, .texcoord={3,-1}},
        {.position={-1,3,9}, .texcoord={-1,3}} };
    vertex_t corners[] = {
        {.position={0,0,0}, .normal={0,0,1}}, {.position={1,0,0}, .normal={0,0,1}},
        {.position={1,1,4}, .normal={0,0,1}}, {.position={0,1,0}, .normal={0,0,1}} };
    float area = 0;
    FOR_LOOP(tri, 2) {
        vertex_t ground[] = { corners[0], corners[tri+1], corners[tri+2] }, out[18];
        uint32_t n = r_sc2_clip_road(road, ground, out);
        T_EQ(n, r_sc2_clip_road(road, ground, NULL)); T_ASSERT(n >= 3);
        for (uint32_t i = 0; i < n; i += 3) {
            vec3_t center = {0};
            area += fabsf(r_sc2_road_side(out[i].position, out[i+1].position, out[i+2].position)) * .5f;
            FOR_LOOP(j, 3) {
                vertex_t v = out[i+j];
                T_FEQ(v.texcoord.x, v.position.x, .0001f); T_FEQ(v.texcoord.y, v.position.y, .0001f);
                T_FEQ(v.position.z, 4*MIN(v.position.x,v.position.y), .0001f);
                center = Vector3_add(&center, &v.position);
            }
            center = Vector3_scale(&center, 1.0f/3);
            T_FEQ(center.z, 4*MIN(center.x,center.y), .0001f);
        }
    }
    T_FEQ(area, 1, .0001f);
    FOR_LOOP(i, 3) road[i].position.x += 10;
    T_EQ(r_sc2_clip_road(road, corners, NULL), 0);
    FOR_LOOP(i, 3) road[i] = corners[0];
    T_EQ(r_sc2_clip_road(road, corners, NULL), 0);
}

/* Cliff M3s are two-sided and can use the opposite winding from grid terrain. */
TEST(sc2_map, road_covers_cliff_top_at_bridge_approach) {
    vertex_t road[] = {
        {.position={0,0,8}}, {.position={2,0,8}}, {.position={2,2,8}} };
    vertex_t cliff[] = {
        {.position={2,2,7.8f}, .normal={0,0,1}},
        {.position={2,0,8}, .normal={0,0,1}},
        {.position={0,0,8}, .normal={0,0,1}} }, out[18];
    uint32_t n = r_sc2_clip_road(road, cliff, out);
    T_EQ(n, 3);
    float area = 0;
    for (uint32_t i = 0; i < n; i += 3)
        area += fabsf(r_sc2_road_side(out[i].position, out[i+1].position, out[i+2].position)) * .5f;
    T_FEQ(area, 2, .0001f);
}

TEST(sc2_map, road_cliff_depth_clips_canyon_wall) {
    sc2RoadTri_t road = { .verts = {
        {.position={0,0,8}}, {.position={2,0,8}}, {.position={2,2,8}} }, .depth = .6f };
    vertex_t cliff[] = {
        {.position={0,0,8}}, {.position={2,0,8}}, {.position={2,2,6}} }, out[54];
    uint32_t n = r_sc2_clip_road_cliff(&road, cliff, out);
    T_ASSERT(n >= 3); T_EQ(n, r_sc2_clip_road_cliff(&road, cliff, NULL));
    float area = 0;
    for (uint32_t i = 0; i < n; i += 3)
        area += fabsf(r_sc2_road_side(out[i].position, out[i+1].position, out[i+2].position)) * .5f;
    /* Only the top 0.6 of the two-unit slope receives the road, with no whole-triangle holes. */
    T_FEQ(area, 1.02f, .0001f);
    FOR_LOOP(i, n) {
        T_ASSERT(out[i].position.z >= 7.4f-.0001f);
        T_FEQ(out[i].position.z, 8-out[i].position.y, .0001f);
    }
    FOR_LOOP(i, 3) cliff[i].position.z = 2;
    T_EQ(r_sc2_clip_road_cliff(&road, cliff, out), 0);
    FOR_LOOP(i, 3) cliff[i].position.z = 10;
    T_EQ(r_sc2_clip_road_cliff(&road, cliff, out), 0);
    road.verts[1] = road.verts[0];
    T_EQ(r_sc2_clip_road_cliff(&road, cliff, out), 0);
}

static uint32_t listed_count;
static PATHSTR listed_map;

void Key_Init(void) {
}

void Key_WriteBindings(FILE *file) {
    (void)file;
}

void Cmd_ForwardToServer(cstring_t text) {
    (void)text;
}

void CL_SetGameplayBindings(void) {
}

void CL_Connect(cstring_t host, unsigned short port) { (void)host; (void)port; }

void CL_BeginLoadingMap(cstring_t mapName) {
    (void)mapName;
}

void CL_ControlGroupsLoad(cstring_t name) { (void)name; }

void CL_Shutdown(void) {
}

void SV_Map(cstring_t pFilename) {
    (void)pFilename;
}

bool SV_GetSaveMap(cstring_t name, string_t map, uint32_t map_size) {
    (void)name; (void)map; (void)map_size;
    return false;
}

bool SV_LoadGame(cstring_t name, cstring_t map) {
    (void)name; (void)map;
    return false;
}

void SV_Shutdown(void) {
}

void Sys_Quit(void) {
}

void PF_Sleep(uint32_t msec) {
    (void)msec;
}

static void setup_sc2_tests(void) {
    if (sc2_tests_initialized) {
        return;
    }

    cstring_t argv[] = { "test_sc2", "-config", "" };
    Com_Init(3, argv);
    T_ASSERT(FS_AddArchive(TEST_SC2_MPQ) != NULL);
    cstring_t data_root=getenv("SC2_TEST_DATA_ROOT");
    if (data_root && *data_root) T_ASSERT(FS_AddDataDirectory(data_root));
    sc2_tests_initialized = true;
}

static void use_sc2_fs_host(void) {
    SC2_MapSetHost(&(sc2MapHost_t){
        .read_file = FS_ReadFile,
        .free_file = FS_FreeFile,
        .mem_alloc = MemAlloc,
        .mem_free = MemFree,
    });
}

static handle_t read_test_disk_path(cstring_t filename, uint32_t *size) {
    FILE *file;
    long file_size;
    uint8_t *data;
    struct stat st;

    if (size) *size = 0;
    if (!filename || !*filename)
        return NULL;
    if (stat(filename, &st) != 0 || !S_ISREG(st.st_mode))
        return NULL;
    file = fopen(filename, "rb");
    if (!file)
        return NULL;
    if (fseek(file, 0, SEEK_END) != 0 || (file_size = ftell(file)) < 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    data = MemAlloc(file_size ? file_size : 1);
    if (!data) {
        fclose(file);
        return NULL;
    }
    if (file_size > 0 && fread(data, 1, file_size, file) != (size_t)file_size) {
        MemFree(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    if (size) *size = (uint32_t)file_size;
    return data;
}

static void normalize_disk_path(string_t path) {
    if (!path) return;
    for (string_t p = path; *p; p++) {
        if (*p == '\\') *p = '/';
    }
}

static handle_t read_test_disk_file(cstring_t filename, uint32_t *size) {
    char path[MAX_PATHLEN * 2];
    handle_t data;

    data = read_test_disk_path(filename, size);
    if (data)
        return data;

    snprintf(path, sizeof(path), "%s", filename ? filename : "");
    normalize_disk_path(path);
    data = read_test_disk_path(path, size);
    if (data)
        return data;

    snprintf(path, sizeof(path), "%s/%s", TEST_SC2_SRC_DIR, filename ? filename : "");
    normalize_disk_path(path);
    return read_test_disk_path(path, size);
}

static void use_sc2_disk_host(void) {
    SC2_MapSetHost(&(sc2MapHost_t){
        .read_file = read_test_disk_file,
        .free_file = MemFree,
        .mem_alloc = MemAlloc,
        .mem_free = MemFree,
    });
}

static bool test_path_leaf_is(cstring_t filename, cstring_t leaf) {
    cstring_t base;

    if (!filename || !leaf)
        return false;
    base = filename + strlen(filename);
    while (base > filename && base[-1] != '/' && base[-1] != '\\') {
        base--;
    }
    return !strcmp(base, leaf);
}

static handle_t read_test_no_manifest_file(cstring_t filename, uint32_t *size) {
    if (test_path_leaf_is(filename, "GameData.xml")) {
        if (size) *size = 0;
        return NULL;
    }
    return read_test_disk_file(filename, size);
}

static void use_sc2_no_manifest_disk_host(void) {
    SC2_MapSetHost(&(sc2MapHost_t){
        .read_file = read_test_no_manifest_file,
        .free_file = MemFree,
        .mem_alloc = MemAlloc,
        .mem_free = MemFree,
    });
}

static uint32_t short_terrain_width(uint32_t width) {
    if (short_terrain_dimensions == TEST_SC2_ZERO_TERRAIN_DIMENSIONS)
        return 0;
    if (short_terrain_dimensions == TEST_SC2_HUGE_TERRAIN_DIMENSIONS)
        return 0xffffffffu;
    return width;
}

static uint32_t short_terrain_height(uint32_t height) {
    if (short_terrain_dimensions == TEST_SC2_ZERO_TERRAIN_DIMENSIONS)
        return 0;
    if (short_terrain_dimensions == TEST_SC2_HUGE_TERRAIN_DIMENSIONS)
        return 0xffffffffu;
    return height;
}

static handle_t make_short_height_map(uint32_t *size) {
    sc2MapHeightMap_t *layer = MemAlloc(sizeof(*layer));

    if (!layer)
        return NULL;
    memset(layer, 0, sizeof(*layer));
    layer->fourcc = MAKEFOURCC('H','M','A','P');
    layer->width = short_terrain_width(9);
    layer->height = short_terrain_height(7);
    if (size) *size = sizeof(*layer);
    return layer;
}

static handle_t make_short_sync_height_map(uint32_t *size) {
    sc2MapSyncHeightMap_t *layer = MemAlloc(sizeof(*layer));

    if (!layer)
        return NULL;
    memset(layer, 0, sizeof(*layer));
    layer->fourcc = MAKEFOURCC('S','M','A','P');
    layer->width = short_terrain_width(9);
    layer->height = short_terrain_height(7);
    if (size) *size = sizeof(*layer);
    return layer;
}

static handle_t make_short_cell_flags(uint32_t *size) {
    sc2MapCellFlags_t *layer = MemAlloc(sizeof(*layer));

    if (!layer)
        return NULL;
    memset(layer, 0, sizeof(*layer));
    layer->fourcc = MAKEFOURCC('L','F','C','T');
    layer->width = short_terrain_width(8);
    layer->height = short_terrain_height(6);
    if (size) *size = sizeof(*layer);
    return layer;
}

static handle_t make_short_sync_cliff_level(uint32_t *size) {
    sc2MapSyncCliffLevel_t *layer = MemAlloc(sizeof(*layer));

    if (!layer)
        return NULL;
    memset(layer, 0, sizeof(*layer));
    layer->fourcc = MAKEFOURCC('C','L','I','F');
    layer->width = short_terrain_width(8);
    layer->height = short_terrain_height(6);
    if (size) *size = sizeof(*layer);
    return layer;
}

static handle_t make_short_texture_masks(uint32_t *size) {
    sc2MapTextureMasks_t *layer = MemAlloc(sizeof(*layer));

    if (!layer)
        return NULL;
    memset(layer, 0, sizeof(*layer));
    layer->fourcc = MAKEFOURCC('M','A','S','K');
    layer->width = short_terrain_width(4);
    layer->height = short_terrain_height(4);
    if (size) *size = sizeof(*layer);
    return layer;
}

static handle_t make_short_hard_tiles(uint32_t *size) {
    uint8_t *layer = MemAlloc(32);

    if (!layer) return NULL;
    memset(layer, 0, 32); memcpy(layer, "HRDT", 4);
    layer[4] = 102; layer[24] = 1; layer[28] = 1;
    if (size) *size = 32;
    return layer;
}

static handle_t read_test_short_terrain_file(cstring_t filename, uint32_t *size) {
    if (size) *size = 0;
    if (test_path_leaf_is(filename, "t3HeightMap"))
        return make_short_height_map(size);
    if (test_path_leaf_is(filename, "t3SyncHeightMap"))
        return make_short_sync_height_map(size);
    if (test_path_leaf_is(filename, "t3CellFlags"))
        return make_short_cell_flags(size);
    if (test_path_leaf_is(filename, "t3SyncCliffLevel"))
        return make_short_sync_cliff_level(size);
    if (test_path_leaf_is(filename, "t3TextureMasks"))
        return make_short_texture_masks(size);
    if (test_path_leaf_is(filename, "t3HardTile"))
        return make_short_hard_tiles(size);
    return read_test_disk_file(filename, size);
}

static void use_sc2_short_terrain_host(uint32_t dimensions) {
    short_terrain_dimensions = dimensions;
    SC2_MapSetHost(&(sc2MapHost_t){
        .read_file = read_test_short_terrain_file,
        .free_file = MemFree,
        .mem_alloc = MemAlloc,
        .mem_free = MemFree,
    });
}

static void collect_map(cstring_t path, void *userData) {
    (void)userData;
    listed_count++;
    if (path && !strcmp(path, "Maps\\Test\\Tiny.SC2Map")) {
        snprintf(listed_map, sizeof(listed_map), "%s", path ? path : "");
    }
}

TEST(sc2_map, sc2_fixture_archive_lists_map_root) {
    setup_sc2_tests();
    use_sc2_fs_host();
    listed_count = 0;
    listed_map[0] = '\0';

    T_ASSERT(FS_ListMaps(collect_map, NULL) >= 1);
    T_ASSERT(listed_count >= 1);
    T_STREQ(listed_map, "Maps\\Test\\Tiny.SC2Map");
}

TEST(sc2_map, sc2_fixture_short_name_resolves) {
    PATHSTR path;

    setup_sc2_tests();
    use_sc2_fs_host();
    T_EQ(FS_ResolveMapPath("Tiny", path, sizeof(path)), FS_MAP_RESOLVE_OK);
    T_STREQ(path, "Maps\\Test\\Tiny.SC2Map");
}

static void assert_tiny_map_catalog_overrides(sc2Map_t *map) {
    T_EQ(map->catalog.footprints, 3);
    T_STREQ(map->objects[1].model, "Assets\\Units\\Terran\\MarineManifestModel\\MarineManifestModel.m3");
    T_STREQ(map->objects[1].footprint, "FootprintMarine");
    T_STREQ(map->objects[1].mover, "Ground");
    T_EQ(map->objects[1].unit_flags, SC2_UNIT_FLAG_MOVABLE);
    T_FEQ(map->objects[1].radius, 0.875f, 0.001f);
    T_FEQ(map->objects[1].move_height, 1.25f, 0.001f);
    T_FEQ(map->objects[1].footprint_width, 1.0f, 0.001f);
    T_FEQ(map->objects[1].footprint_height, 1.0f, 0.001f);
    T_FEQ(map->objects[1].footprint_radius, 0.5f, 0.001f);
    T_STREQ(map->objects[3].footprint, "FootprintDoodad1x1");
    T_FEQ(map->objects[3].footprint_width, 1.0f, 0.001f);
    T_FEQ(map->objects[3].footprint_height, 1.0f, 0.001f);
    T_FEQ(map->objects[3].footprint_radius, 0.7072f, 0.001f);
    T_STREQ(map->objects[6].model, "Assets\\Buildings\\Terran\\SupplyDepotCatalogModel\\SupplyDepotCatalogModel.m3");
    T_STREQ(map->objects[6].footprint, "Footprint2x2");
    T_STREQ(map->objects[6].mover, "None");
    T_EQ(map->objects[6].unit_flags, SC2_UNIT_FLAG_STRUCTURE);
    T_FEQ(map->objects[6].footprint_width, 2.0f, 0.001f);
    T_FEQ(map->objects[6].footprint_height, 2.0f, 0.001f);
    T_FEQ(map->objects[6].footprint_radius, 1.4143f, 0.001f);
    T_STREQ(map->t3Terrain.terrain_textures[0].diffuse, "Assets\\Textures\\Terrain\\FixtureGrass_Diffuse.dds");
    T_STREQ(map->t3Terrain.terrain_textures[0].normal, "Assets\\Textures\\Terrain\\FixtureGrass_Diffuse_normal.dds");
    T_STREQ(map->t3Terrain.cliff_sets[0].mesh, "CliffNatural0");
}

static void assert_tiny_map_known_file_catalog_fallback(sc2Map_t *map) {
    T_EQ(map->catalog.footprints, 3);
    T_STREQ(map->objects[1].model, "Assets\\Units\\Terran\\MarineCatalogModel\\MarineCatalogModel.m3");
    T_STREQ(map->objects[1].footprint, "FootprintMarine");
    T_STREQ(map->objects[1].mover, "Ground");
    T_FEQ(map->objects[1].radius, 0.75f, 0.001f);
    T_STREQ(map->objects[6].model, "Assets\\Buildings\\Terran\\SupplyDepotCatalogModel\\SupplyDepotCatalogModel.m3");
    T_FEQ(map->objects[6].footprint_radius, 1.4143f, 0.001f);
    T_STREQ(map->t3Terrain.terrain_textures[0].diffuse, "Assets\\Textures\\Terrain\\FixtureGrass_Diffuse.dds");
    T_STREQ(map->t3Terrain.cliff_sets[0].mesh, "CliffNatural0");
}

TEST(sc2_map, campaign_object_capacity) { T_EQ(SC2_MAX_MAP_OBJECTS, 4096); }

/* Version 3 CAM_ records carry their lens on disk and must reject short or unknown layouts. */
TEST(sc2_map, m3_camera_v3_record_layout_and_lens) {
    uint8_t bytes[80] = {0};
    m3Camera_t camera;
    uint32_t bone = 3, flags = 0;
    Reference name = { .nEntries = 8, .ref = 12 };
    memcpy(bytes + 0, &bone, sizeof(bone));
    memcpy(bytes + 4, &name, sizeof(name));
    memcpy(bytes + 16 + offsetof(m3Float32AnimRef_t, initValue), &(float){0.7853982f}, sizeof(float));
    memcpy(bytes + 36, &flags, sizeof(flags));
    memcpy(bytes + 40 + offsetof(m3Float32AnimRef_t, initValue), &(float){900.0f}, sizeof(float));
    memcpy(bytes + 60 + offsetof(m3Float32AnimRef_t, initValue), &(float){0.25f}, sizeof(float));

    T_EQ(sizeof(m3Camera_t), 80);
    T_EQ(offsetof(m3Camera_t, bone_index), 0);
    T_EQ(offsetof(m3Camera_t, name), 4);
    T_EQ(offsetof(m3Camera_t, fov), 16);
    T_EQ(offsetof(m3Camera_t, flags), 36);
    T_EQ(offsetof(m3Camera_t, far_clip), 40);
    T_EQ(offsetof(m3Camera_t, near_clip), 60);
    T_ASSERT(!M3_ParseCameraRecord(bytes, sizeof(bytes) - 1, 3, &camera));
    T_ASSERT(!M3_ParseCameraRecord(bytes, sizeof(bytes), 2, &camera));
    T_ASSERT(M3_ParseCameraRecord(bytes, sizeof(bytes), 3, &camera));
    T_EQ(camera.bone_index, 3);
    T_EQ(camera.name.nEntries, 8);
    T_FEQ(camera.fov.initValue, 0.7853982f, 0.000001f);
    T_FEQ(camera.far_clip.initValue, 900.0f, 0.0001f);
    T_FEQ(camera.near_clip.initValue, 0.25f, 0.0001f);
}

TEST(sc2_map, m3_ring_layer_coordinates) {
    T_EQ(M3_MeshUVIndex(0), 0);
    T_EQ(M3_MeshUVIndex(1), 1);
    T_EQ(M3_MeshUVIndex(9), 2);
    T_EQ(M3_MeshUVIndex(10), 3);
    /* V runs around the mesh. The DDS bands run across it. */
    mat3_t uv = M3_LayerUVMatrix((vec2_t){1, 1}, -(float)M_PI / 2, (vec2_t){-1, -4.5f});
    T_FEQ(uv.v[0], 0, 0.00001f);
    T_FEQ(uv.v[1], -1, 0.00001f);
    T_FEQ(uv.v[3], 1, 0.00001f);
    T_FEQ(uv.v[4], 0, 0.00001f);
    T_FEQ(uv.v[6], -1, 0.00001f);
    T_FEQ(uv.v[7], -4.5f, 0.00001f);
    uv = M3_LayerUVMatrix((vec2_t){2, 6}, 0, (vec2_t){0});
    T_FEQ(uv.v[0], 2, 0.00001f);
    T_FEQ(uv.v[4], 6, 0.00001f);
}

TEST(sc2_map, m3_particle_record_and_pose) {
    uint8_t bytes[1316] = {0};
    memcpy(bytes, &(uint32_t){7}, 4);
    memcpy(bytes + 4, &(uint32_t){9}, 4);
    memcpy(bytes + 140, &(float){0.3f}, 4);
    memcpy(bytes + 216, &(vec3_t){0.24f, 0.72f, 0.22f}, 12);
    memcpy(bytes + 288, &(color32_t){12, 45, 98, 210}, 4);
    memcpy(bytes + 404, &(float){9}, 4);
    m3ParticleV12_t const *e = M3_ParticleRecords(bytes, sizeof(bytes), 12, 1);
    T_ASSERT(e != NULL);
    T_ASSERT(!M3_ParticleRecords(bytes, sizeof(bytes) - 1, 12, 1));
    T_ASSERT(!M3_ParticleRecords(bytes, sizeof(bytes), 12, 2));
    T_ASSERT(!M3_ParticleRecords(bytes, sizeof(bytes), 13, 1));
    T_EQ(e->bone, 7);
    T_EQ(e->material, 9);
    T_FEQ(e->rate.initValue, 9, 0.0001f);
    T_FEQ(e->lifetime.initValue, 0.3f, 0.0001f);
    T_EQ(e->colors[0].initValue.a, 210);
    mat4_t bone = { .v = {0, 0.5f, 0, 0, -0.5f, 0, 0, 0, 0, 0, 0.5f, 0, 3, 5, 7, 1} };
    vec3_t sizes = M3_ParticleSizes(e, &bone);
    T_FEQ(sizes.y, 0.36f, 0.0001f);
}

TEST(sc2_map, camera_pitch_converts_to_orbit_euler) {
    vec3_t euler = SC2_EulerFromCamera(56.0f, 180.0f);
    vec3_t native;
    T_FEQ(euler.x, -34.0f, 0.001f);
    T_FEQ(euler.y, 0.0f, 0.001f);
    T_FEQ(euler.z, 0.0f, 0.001f);
    native = SC2_CameraFromEuler(&euler, 2.5f);
    T_FEQ(native.x, 56.0f, 0.001f);
    T_FEQ(native.y, 180.0f, 0.001f);
    T_FEQ(native.z, 2.5f, 0.001f);
    euler = SC2_EulerFromCamera(34.9f, 193.9f);
    T_FEQ(euler.x, -55.1f, 0.001f);
}

/* The retail bridge view is from negative Y at yaw 180; test the actual quaternion/view path. */
TEST(sc2_map, camera_eye_side_and_upright_basis) {
    FOR_LOOP(i, 5) {
        float yaw = i * 90.0f, pitch = 56.0f;
        vec3_t angles = SC2_EulerFromCamera(pitch, yaw);
        quaternion_t quat = Quaternion_fromEuler(&angles, ROTATE_ZYX);
        mat4_t view, inv;
        Matrix4_identity(&view); Matrix4_translate(&view, &(vec3_t){ 0, 0, -34 });
        Matrix4_rotateQuat(&view, &quat); Matrix4_inverse(&view, &inv);
        T_FEQ(inv.v[12], 34 * sinf(DEG2RAD(yaw)) * cosf(DEG2RAD(pitch)), 0.001f);
        T_FEQ(inv.v[13], 34 * cosf(DEG2RAD(yaw)) * cosf(DEG2RAD(pitch)), 0.001f);
        T_FEQ(inv.v[14], 34 * sinf(DEG2RAD(pitch)), 0.001f);
        T_ASSERT(view.v[9] > 0); /* World up projects toward screen up. */
    }
}

TEST(sc2_map, sc2_map_loads_xml_objects_and_terrain) {
    sc2Map_t *map;
    sc2MapObject_t unit;

    setup_sc2_tests();
    use_sc2_fs_host();
    T_ASSERT(SC2_MapLoad("Maps\\Test\\Tiny.SC2Map"));
    T_ASSERT(SC2_MapConversationStateIndexCount("StoryTips") == 1);
    T_STREQ(SC2_MapConversationStateIndex("StoryTips", 1), "StoryTips|Marine");
    T_NULL(SC2_MapConversationStateIndex("StoryTips", 2));
    T_ASSERT(SC2_MapConversationStateIndexCount("OrderedTest") == 2);
    T_ASSERT(SC2_MapConversationStateIndexCount("OrderedAlias") == 2);
    T_STREQ(SC2_MapConversationStateIndex("OrderedAlias", 1), "OrderedAlias|First");
    T_STREQ(SC2_MapConversationStateIndex("OrderedAlias", 2), "OrderedAlias|Second");
    T_STREQ(SC2_MapConversationField("OrderedAlias|Second", "Name"), "Alias Name");
    T_STREQ(SC2_MapConversationField("OrderedAlias|Second", "Value:Default"), "7");
    T_STREQ(SC2_MapConversationField("StoryTips|Marine", "Name"), "ConversationState/StoryTips/Marine");
    T_STREQ(SC2_MapConversationField("StoryTips|Marine", "ImagePath"), "Assets/Textures/MarineOverride.dds");
    T_STREQ(SC2_MapConversationField("StoryTips|Marine", "Text:Description"), "Map description");
    T_STREQ(SC2_MapConversationField("StoryTips|Marine", "Text:Loading Screen Restart"), "Restart description");
    T_NULL(SC2_MapConversationField("StoryTips|Missing", "ImagePath"));
    map = SC2_MapCurrent();

    T_ASSERT(SC2_MapResolveUnit("Marine", &unit));
    T_STREQ(unit.model, "Assets\\Units\\Terran\\MarineManifestModel\\MarineManifestModel.m3");
    T_STREQ(unit.mover, "Ground");
    T_FEQ(unit.radius, 0.875f, 0.001f);
    T_FEQ(unit.unit_properties[0],73,0.001f); T_FEQ(unit.unit_properties[2],117,0.001f);
    T_FEQ(unit.unit_properties[3],1.5f,0.001f); T_FEQ(unit.unit_properties[4],0,0.001f);
    T_FEQ(unit.unit_properties[6],31,0.001f); T_FEQ(unit.unit_properties[8],11,0.001f);
    T_FEQ(unit.unit_properties[20],3.75f,0.001f); T_FEQ(unit.unit_properties[12],2,0.001f);
    T_FEQ(unit.move_height, 1.25f, 0.001f);
    {
        sc2TechUnitEconomy_t economy;
        T_ASSERT(SC2_MapUnitEconomy("Marine", &economy));
        T_FEQ(economy.mineral_cost,50,0.001f); T_FEQ(economy.vespene_cost,25,0.001f);
        T_FEQ(economy.build_time,18,0.001f); T_FEQ(economy.supply_required,2,0.001f);
        T_ASSERT(!(economy.value_mask & SC2_TECH_VALUE_RESOURCE_DROPOFF));
        T_ASSERT(SC2_MapUnitEconomy("SupplyDepot", &economy));
        T_FEQ(economy.supply_provided,8,0.001f);
        T_ASSERT((economy.resource_dropoff_present_mask & 3u)==3u);
        T_ASSERT((economy.resource_dropoff_mask & 1u)!=0 && (economy.resource_dropoff_mask & 2u)==0);
        T_ASSERT(economy.value_mask & SC2_TECH_VALUE_RESOURCE_DROPOFF);
        T_ASSERT(SC2_MapUnitEconomy("FixtureGasBuilding", &economy));
        T_ASSERT(economy.built_on_present && economy.built_on_count==1);
        T_STREQ(economy.built_on[0],"FixtureGeyser");
        sc2MapObject_t fixture_structure;
        T_ASSERT(SC2_MapResolveUnit("FixtureStructure",&fixture_structure));
        T_ASSERT(fixture_structure.unit_flags&SC2_UNIT_FLAG_STRUCTURE);
        {
            sc2TechHarvestInfo_t harvest;
            sc2TechResourceBehavior_t resource;
            T_ASSERT(SC2_MapHarvestInfo("FixtureHarvest", &harvest));
            T_FEQ(harvest.acquire_radius,10,0.001f);
            T_ASSERT(harvest.resource_allowed_present_mask & (1u<<SC2_TECH_RESOURCE_MINERALS));
            T_ASSERT(harvest.resource_allowed[SC2_TECH_RESOURCE_MINERALS]);
            T_ASSERT(harvest.resource_allowed_present_mask & (1u<<SC2_TECH_RESOURCE_VESPENE));
            T_ASSERT(!harvest.resource_allowed[SC2_TECH_RESOURCE_VESPENE]);
            T_ASSERT(harvest.resource_amount_request_present_mask & (1u<<SC2_TECH_RESOURCE_MINERALS));
            T_FEQ(harvest.resource_amount_request[SC2_TECH_RESOURCE_MINERALS],30,0.001f);
            T_ASSERT(SC2_MapResourceBehavior("FixtureMineralResource", &resource));
            T_FEQ(resource.capacity,1800,0.001f); T_FEQ(resource.contents,700,0.001f);
            T_FEQ(resource.harvest_time,2.5f,0.001f); T_FEQ(resource.harvest_amount,5,0.001f);
            T_ASSERT(resource.value_mask&SC2_TECH_RESOURCE_REMOVE_WHEN_EMPTY); T_ASSERT(resource.remove_when_empty);
            T_ASSERT(resource.value_mask&SC2_TECH_RESOURCE_HIDE_HARVESTERS); T_ASSERT(resource.hide_harvesters);
            T_ASSERT(resource.resource_type_mask & (1u<<SC2_TECH_RESOURCE_MINERALS));
            T_ASSERT(resource.resource_state_mask & SC2_TECH_RESOURCE_STATE_HARVESTABLE);
            T_ASSERT(SC2_MapResourceBehavior("FixtureRawGas", &resource));
            T_ASSERT(resource.value_mask & SC2_TECH_RESOURCE_CONTENTS);
            T_ASSERT(!(resource.value_mask & SC2_TECH_RESOURCE_HARVEST_TIME));
        }
        {
            sc2TechRequirement_t const *use,*show;
            sc2TechReqNode_t const *and_node,*count_node,*allow_node;
            sc2TechAlias_t const *alias;
            T_EQ(SC2_MapTechRequirementCount("HaveFixture",SC2_TECH_REQ_USE),1);
            T_EQ(SC2_MapTechRequirementCount("HaveFixture",SC2_TECH_REQ_SHOW),1);
            use=SC2_MapTechRequirement("HaveFixture",SC2_TECH_REQ_USE);
            show=SC2_MapTechRequirementAt("HaveFixture",SC2_TECH_REQ_SHOW,0);
            T_ASSERT(use && show && use->present && show->present);
            and_node=SC2_MapTechRequirementNode(use->root_node);
            T_ASSERT(and_node && and_node->kind==SC2_TECH_NODE_AND && and_node->child_count==3);
            count_node=SC2_MapTechRequirementChild(and_node,0);
            T_ASSERT(count_node && count_node->kind==SC2_TECH_NODE_COUNT_UNIT);
            T_STREQ(count_node->state,"CompleteOnlyAtUnit"); T_STREQ(count_node->unlock,"Barracks");
            alias=SC2_MapTechRequirementAlias(count_node,0);
            T_ASSERT(alias); T_STREQ(alias->source_id,"Alias_Barracks"); T_STREQ(alias->unit_id,"Barracks");
            allow_node=SC2_MapTechRequirementNode(show->root_node);
            T_ASSERT(allow_node && allow_node->kind==SC2_TECH_NODE_ALLOW_UNIT);
            T_STREQ(allow_node->link,"Marine");
            use=SC2_MapTechRequirement("LongRequirement",SC2_TECH_REQ_USE);
            T_ASSERT(use && !use->unresolved);
            const sc2TechReqNode_t *long_literal=SC2_MapTechRequirementNode(use->root_node);
            T_ASSERT(long_literal && long_literal->kind==SC2_TECH_NODE_LITERAL && long_literal->has_value);
            T_FEQ(long_literal->value,1,0.001f);
            const sc2TechReqNode_t *eq=SC2_MapTechRequirementChild(and_node,2);
            const sc2TechReqNode_t *zero=SC2_MapTechRequirementChild(eq,0);
            T_ASSERT(eq && eq->kind==SC2_TECH_NODE_COMPARE && eq->compare==SC2_TECH_COMPARE_EQ);
            T_ASSERT(zero && zero->kind==SC2_TECH_NODE_LITERAL && zero->has_value);
            T_FEQ(zero->value,0,0.001f);
        }
        {
            sc2UpgradeInfo_t upgrade;
            T_ASSERT(SC2_MapUpgradeInfo("FixtureUpgrade",&upgrade));
            T_ASSERT(upgrade.value_mask & SC2_TECH_VALUE_MAX_LEVEL);
            T_EQ(upgrade.max_level,1);
        }
        {
            sc2TechAction_t const *action=NULL;
            sc2TechOutput_t const *output;
            sc2CardButton_t fixture_card[SC2_COMMAND_SLOTS];
            T_EQ(SC2_MapUnitCard("ProducerFixture","",fixture_card),SC2_TECH_LOOKUP_FOUND);
            T_STREQ(fixture_card[0].abilcmd,"FixtureTrain,Train2");
            T_EQ(SC2_MapTechActionCount("ProducerFixture"),1);
            action=SC2_MapTechAction("ProducerFixture",0);
            T_ASSERT(action && action->kind==SC2_TECH_ACTION_TRAIN);
            T_STREQ(action->ability_id,"FixtureTrain"); T_STREQ(action->command_slot,"Train2");
            T_ASSERT(!(action->value_mask&SC2_TECH_VALUE_COMMAND_INDEX)); T_EQ(action->command_index,-1);
            T_ASSERT(action->value_mask&SC2_TECH_VALUE_DURATION); T_FEQ(action->duration,12,0.001f);
            T_ASSERT(action->value_mask&SC2_TECH_VALUE_QUEUE_CAPACITY); T_EQ(action->queue_capacity,5);
            T_ASSERT(action->button_state==SC2_TECH_BUTTON_RESTRICTED);
            T_STREQ(action->use_requirement_id,"HaveFixture");
            output=SC2_MapTechActionOutput(action,0);
            T_ASSERT(output); T_STREQ(output->unit_id,"Marine");
            T_EQ(SC2_MapTechActionByAbilCmd("ProducerFixture","FixtureTrain","Train2",&action),SC2_TECH_LOOKUP_FOUND);
            T_EQ(SC2_MapTechActionByCommand("FixtureTrain",1,&action),SC2_TECH_LOOKUP_MISSING);
            T_EQ(SC2_MapTechActionCount("AbilityOnlyProducer"),1);
            action=SC2_MapTechAction("AbilityOnlyProducer",0);
            T_ASSERT(action && action->kind==SC2_TECH_ACTION_TRAIN && action->output_count==1);
            T_STREQ(action->command_slot,"Train2"); T_ASSERT(action->value_mask&SC2_TECH_VALUE_BUTTON); T_ASSERT(action->button_id[0]);
            T_ASSERT(action->value_mask&SC2_TECH_VALUE_QUEUE_CAPACITY); T_EQ(action->queue_capacity,1);
            T_EQ(SC2_MapTechActionCount("UnindexedProducer"),1);
            action=SC2_MapTechAction("UnindexedProducer",0);
            T_ASSERT(action && action->kind==SC2_TECH_ACTION_MORPH);
            T_STREQ(action->command_slot,"Execute"); T_ASSERT(!(action->value_mask&SC2_TECH_VALUE_COMMAND_INDEX));
            T_ASSERT(action->value_mask&SC2_TECH_VALUE_DURATION); T_FEQ(action->duration,80,0.001f);
            output=SC2_MapTechActionOutput(action,0); T_ASSERT(output); T_STREQ(output->unit_id,"Lair");
            T_EQ(SC2_MapTechActionCount("NamedProducer"),1);
            action=SC2_MapTechAction("NamedProducer",0);
            T_ASSERT(action && action->kind==SC2_TECH_ACTION_BUILD);
            T_STREQ(action->card_id,"WorkerBuild"); T_STREQ(action->command_slot,"Build3");
            T_ASSERT(!(action->value_mask&SC2_TECH_VALUE_COMMAND_INDEX)); T_EQ(action->command_index,-1);
        }
    }
    {
        /* Parent arrays come first; the map layer removes slot 1 (move), skips a repeated Stimpack,
         * and appends MapAbil. A Turret-only WeaponArray element is not a weapon. */
        char links[8][SC2_LINK_LEN];
        T_EQ(SC2_MapUnitLinks("Marine", SC2_LINK_ABIL, links, 8), 4);
        T_STREQ(links[0], "stop"); T_STREQ(links[1], "attack"); T_STREQ(links[2], "Stimpack"); T_STREQ(links[3], "MapAbil");
        T_EQ(SC2_MapUnitLinks("Marine", SC2_LINK_ABIL, links, 2), 2);
        T_EQ(SC2_MapUnitLinks("Marine", SC2_LINK_WEAPON, links, 8), 1); T_STREQ(links[0], "GuassRifle");
        T_EQ(SC2_MapUnitLinks("Marine", SC2_LINK_BEHAVIOR, links, 8), 1); T_STREQ(links[0], "MarineShield");
        T_EQ(SC2_MapUnitLinks("SupplyDepot", SC2_LINK_ABIL, links, 8), 0);
        T_EQ(SC2_MapUnitLinks("SupplyDepot", SC2_LINK_TECH_ALIAS, links, 8), 1); T_STREQ(links[0],"Alias_SupplyDepot");
        T_EQ(SC2_MapUnitLinks("Missing", SC2_LINK_ABIL, links, 8), 0);
    }

    {
        sc2UnitPresentation_t presentation;
        sc2ButtonFace_t face;
        T_ASSERT(SC2_MapUnitPresentation("Marine", &presentation));
        T_STREQ(presentation.name, "Unit/Name/Marine");
        T_FEQ(presentation.armor, 2, 0.001f);
        float armor=0,shield_armor=0;
        T_ASSERT(SC2_MapUnitDefense("Marine",&armor,&shield_armor));
        T_FEQ(armor,2,0.001f); T_FEQ(shield_armor,0,0.001f);
        float damage_minimum=0;
        T_ASSERT(SC2_MapDamageMinimum(&damage_minimum)); T_FEQ(damage_minimum,0.25f,0.001f);
        T_STREQ(presentation.icon, "Assets/Textures/MarineIcon.dds");
        T_STREQ(presentation.wireframe, "Assets/Textures/MarineWire.dds");
        T_STREQ(presentation.portrait_image, "Assets\\Textures\\MarinePortrait_Static.dds");
        T_ASSERT(!*presentation.cards[0].face);
        T_ASSERT(!*presentation.cards[1].face);
        T_STREQ(presentation.cards[8].face, "Stop");
        {
            sc2CardButton_t card[SC2_COMMAND_SLOTS];
            sc2CardButton_t entries[4];
            sc2CardButton_t const *view=NULL,*same_view=NULL;
            uint32_t entry_count=0;
            T_EQ(SC2_MapUnitCard("Marine", "WorkerBuild", card), SC2_TECH_LOOKUP_FOUND);
            T_STREQ(card[5].face, "BuildFirst"); T_STREQ(card[5].abilcmd, "Build,Build1");
            T_ASSERT(!*card[6].face); /* the map layer removes the inherited named-card position */
            T_STREQ(card[10].face, "BuildMapAdded"); T_STREQ(card[10].abilcmd, "Build,Build3");
            T_EQ(SC2_MapUnitCardEntries("Marine", "WorkerBuild", NULL, 0, &entry_count), SC2_TECH_LOOKUP_FOUND);
            T_EQ(entry_count, 2);
            T_EQ(SC2_MapUnitCardEntries("Marine", "WorkerBuild", entries, 4, &entry_count), SC2_TECH_LOOKUP_FOUND);
            T_EQ(entry_count, 2);
            T_EQ(entries[0].index, 0); T_STREQ(entries[0].face, "BuildFirst");
            T_EQ(entries[1].index, 2); T_STREQ(entries[1].face, "BuildMapAdded");
            T_EQ(SC2_MapUnitCard("SubmenuFixture", "", card), SC2_TECH_LOOKUP_FOUND);
            T_STREQ(card[10].submenu, "WorkerBuild"); T_EQ(card[10].index, 4);
            T_EQ(SC2_MapUnitCardEntries("SubmenuFixture", "WorkerBuild", entries, 4, &entry_count), SC2_TECH_LOOKUP_FOUND);
            T_EQ(entry_count, 2);
            T_EQ(entries[0].index, 0); T_STREQ(entries[0].face, "FirstCandidate");
            T_EQ(entries[1].index, 1); T_STREQ(entries[1].face, "SecondCandidate");
            T_EQ(SC2_MapUnitCardView("SubmenuFixture", "WorkerBuild", &view, &entry_count), SC2_TECH_LOOKUP_FOUND);
            T_EQ(entry_count, 2); T_ASSERT(view!=NULL);
            T_EQ(SC2_MapUnitCardView("SubmenuFixture", "WorkerBuild", &same_view, &entry_count), SC2_TECH_LOOKUP_FOUND);
            T_ASSERT(view==same_view);
            T_EQ(SC2_MapUnitCard("SubmenuFixture", "WorkerBuild", card), SC2_TECH_LOOKUP_AMBIGUOUS);
            T_EQ(SC2_MapUnitCardView("BadIndexFixture", "Bad", &view, &entry_count), SC2_TECH_LOOKUP_UNRESOLVED);
            T_EQ(SC2_MapUnitCard("Marine", "MissingCard", card), SC2_TECH_LOOKUP_MISSING);
        }
        T_ASSERT(SC2_MapButtonFace("Stop", &face));
        T_STREQ(face.name, "Button/Name/Stop");
        T_STREQ(face.hotkey, "Button/Hotkey/Stop");
        T_STREQ(face.icon, "Assets/Textures/Stop.dds");
        T_ASSERT(SC2_MapUnitTargetFlags("Marine") & (1ull << 9));
        T_ASSERT(!(SC2_MapUnitTargetFlags("Marine") & (1ull << 26)));
    }

    T_STREQ(map->map_name, "SC2 Tiny Fixture");
    T_EQ(map->MapInfo.fourcc, MAKEFOURCC('I','p','a','M'));
    T_EQ(map->MapInfo.width, 8);
    T_EQ(map->MapInfo.height, 6);
    T_STREQ((char const *)map->MapInfo.data, "SC2 Tiny Fixture");
    T_EQ(map->num_objects, 7);
    assert_tiny_map_catalog_overrides(map);

    T_STREQ(map->objects[0].name, "StartGame02");
    T_EQ(map->objects[0].id, 10);
    T_EQ(map->objects[0].type, SC2_OBJECT_CAMERA);
    T_FEQ(map->objects[0].position.x, 10.0f, 0.001f);
    T_FEQ(map->objects[0].position.y, 10.0f, 0.001f);
    T_FEQ(map->objects[0].camera.target.x, 10.0f, 0.001f);
    T_FEQ(map->objects[0].camera.target.y, 10.0f, 0.001f);
    T_FEQ(map->objects[0].camera.distance, 34.0f, 0.001f);
    T_FEQ(map->objects[0].camera.pitch, 56.0f, 0.001f);
    T_FEQ(map->objects[0].camera.yaw, 179.9584f, 0.001f);
    T_FEQ(map->objects[0].camera.fov, 27.7998f, 0.001f);
    T_FEQ(map->objects[0].camera.znear, 0.0998f, 0.001f);
    T_FEQ(map->objects[0].camera.zfar, 400.0f, 0.001f);
    {
        sc2MapCamera_t cam;
        T_ASSERT(SC2_MapDefaultCamera(&cam));
        T_ASSERT(cam.fov > 0.0f);
        T_ASSERT(cam.znear > 0.0f);
        T_ASSERT(cam.zfar > 0.0f);
        T_FEQ(cam.fov, map->objects[0].camera.fov, 0.001f);
        T_FEQ(cam.znear, map->objects[0].camera.znear, 0.001f);
        T_FEQ(cam.zfar, map->objects[0].camera.zfar, 0.001f);
    }

    T_STREQ(map->objects[1].name, "Marine");
    T_EQ(map->objects[1].id, 1);
    T_EQ(map->objects[1].type, SC2_OBJECT_UNIT);
    T_FEQ(map->objects[1].position.x, 3.5f, 0.001f);
    T_FEQ(map->objects[1].position.y, 3.5f, 0.001f);
    T_FEQ(map->objects[1].position.z, 0.25f, 0.001f);
    T_FEQ(map->objects[1].angle, 0.75f, 0.001f);
    T_EQ(map->objects[1].player, 2);
    T_EQ(map->objects[1].section, 7);
    T_EQ(map->objects[1].resources, 50);

    T_STREQ(map->objects[3].name, "BillboardTall");
    T_EQ(map->objects[3].id, 3);
    T_EQ(map->objects[3].type, SC2_OBJECT_DOODAD);
    T_STREQ(map->objects[3].model, "Assets\\Doodads\\BillboardTall\\BillboardTall_00.m3");
    T_FEQ(map->objects[3].position.z, 8.0f, 0.001f);
    T_EQ(map->objects[3].flags, SC2_OBJECT_HEIGHT_ABSOLUTE | SC2_OBJECT_FORCE_PLACEMENT);
    T_EQ(map->objects[3].tint_color.r, 10);
    T_EQ(map->objects[3].tint_color.g, 20);
    T_EQ(map->objects[3].tint_color.b, 30);
    T_EQ(map->objects[3].tint_color.a, 128);

    T_STREQ(map->objects[4].name, "MineralField");
    T_EQ(map->objects[4].type, SC2_OBJECT_DOODAD);
    T_STREQ(map->objects[4].model, "Assets\\Doodads\\Terran\\MineralField\\MineralField.m3");
    T_FEQ(map->objects[4].position.x, 4.0f, 0.001f);
    T_FEQ(map->objects[4].position.y, 3.0f, 0.001f);
    T_FEQ(map->objects[4].position.z, 0.0f, 0.001f);

    T_STREQ(map->objects[5].name, "StartPoint01");
    T_EQ(map->objects[5].id, 5);
    T_EQ(map->objects[5].type, SC2_OBJECT_POINT);
    T_STREQ(map->objects[5].type_name, "StartLocation");
    T_STREQ(map->objects[5].model, "Assets\\Editor\\StartLocation\\StartLocation.m3");
    T_STREQ(map->objects[5].anim_props, "Stand");
    T_STREQ(map->objects[5].sound, "Assets\\Sounds\\StartLocation.ogg");
    T_STREQ(map->objects[5].attach_id, "StartAttach");
    T_EQ(map->objects[5].object_id, 1);
    T_STREQ(map->objects[5].object_type, "Unit");
    T_FEQ(map->objects[5].pathing_soft_radius, 1.5f, 0.001f);
    T_FEQ(map->objects[5].pathing_hard_radius, 0.75f, 0.001f);
    T_FEQ(map->objects[5].position.x, 2.0f, 0.001f);
    T_FEQ(map->objects[5].angle, 0.5f, 0.001f);
    T_EQ(map->objects[5].section, 9);
    T_EQ(map->objects[5].color.r, 200);
    T_EQ(map->objects[5].color.g, 180);
    T_EQ(map->objects[5].color.b, 160);
    T_EQ(map->objects[5].color.a, 255);

    T_STREQ(map->objects[6].name, "SupplyDepot");
    T_EQ(map->objects[6].id, 6);
    T_EQ(map->objects[6].type, SC2_OBJECT_UNIT);
    T_FEQ(map->objects[6].position.x, 6.0f, 0.001f);
    T_FEQ(map->objects[6].position.y, 1.0f, 0.001f);
    T_EQ(map->objects[6].player, 2);

    T_STREQ(map->t3Terrain.tile_set, "Fixture");
    T_FEQ(map->t3Terrain.height_quantize_bias, 0.0f, 0.001f);
    T_FEQ(map->t3Terrain.height_quantize_scale, 1.0f, 0.001f);
    T_FEQ(map->t3Terrain.standard_height, 0.0f, 0.001f);
    T_EQ(map->t3Terrain.fog_enabled, true);
    T_FEQ(map->t3Terrain.fog_density, 0.25f, 0.001f);
    T_FEQ(map->t3Terrain.fog_falloff, 0.5f, 0.001f);
    T_FEQ(map->t3Terrain.fog_start_height, -1.5f, 0.001f);
    T_EQ(map->t3Terrain.fog_color.a, 255);
    T_EQ(map->t3Terrain.fog_color.r, 10);
    T_EQ(map->t3Terrain.fog_color.g, 20);
    T_EQ(map->t3Terrain.fog_color.b, 30);
    T_EQ(map->t3Terrain.num_terrain_textures, 2);
    T_STREQ(map->t3Terrain.terrain_textures[1].diffuse, "Assets\\Textures\\Terrain\\FixtureDirt_Diffuse.dds");

    T_EQ(map->t3Terrain.num_cliff_sets, 1);
    T_STREQ(map->t3Terrain.cliff_sets[0].name, "FixtureCliff0");
    T_EQ(ARRAY_COUNT(map->t3Terrain.ramps), 1);
    if (ARRAY_COUNT(map->t3Terrain.ramps)) {
        sc2Ramp_t const *ramp = map->t3Terrain.ramps;
        T_EQ(ramp->hi, 2); T_EQ(ramp->lo, 1); T_EQ(ramp->variant[0], 2); T_EQ(ramp->variant[1], ~0u);
        T_FEQ(ramp->edge[0].center.x, 1, 0.001f); T_FEQ(ramp->edge[0].height, 2, 0.001f);
        T_FEQ(ramp->mid.width, 2, 0.001f); T_FEQ(ramp->mid.up.y, 1, 0.001f);
    }
    T_EQ(map->t3Terrain.num_cliff_cells, 2);
    T_EQ(map->t3Terrain.cliff_cells[0].index, 0);
    T_EQ(map->t3Terrain.cliff_cells[0].flags, 1);
    T_EQ(map->t3Terrain.cliff_cells[0].cliff_set, 0);
    T_EQ(map->t3Terrain.cliff_cells[0].variant, 2);
    T_EQ(map->t3Terrain.cliff_cells[1].index, 1);
    T_EQ(map->t3Terrain.cliff_cells[1].flags, 3);

    T_EQ(map->lighting.enabled, true);
    T_STREQ(map->lighting.id, "Fixture");
    T_FEQ(map->lighting.ambient_color.x, 0.1f, 0.001f);
    T_FEQ(map->lighting.ambient_color.y, 0.2f, 0.001f);
    T_FEQ(map->lighting.ambient_color.z, 0.3f, 0.001f);
    T_EQ(map->lighting.colorize, true);
    T_FEQ(map->lighting.colorization_blend, 0.3f, 0.001f);
    T_FEQ(sc2_light_ambient(&map->lighting).z, 0.09f, 0.001f);
    T_EQ(map->lighting.directional[SC2_LIGHT_KEY].enabled, true);
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].color.x, 0.4f, 0.001f);
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].color.y, 0.5f, 0.001f);
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].color.z, 0.6f, 0.001f);
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].color_multiplier, 2.0f, 0.001f);
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].spec_color_multiplier, 3.0f, 0.001f);
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].direction.z, -1.0f, 0.001f);
    T_EQ(map->lighting.directional[SC2_LIGHT_FILL].enabled, true);
    T_FEQ(map->lighting.directional[SC2_LIGHT_FILL].color_multiplier, 4.0f, 0.001f);
    T_FEQ(map->lighting.directional[SC2_LIGHT_FILL].direction.x, 1.0f, 0.001f);
    T_EQ(map->lighting.directional[SC2_LIGHT_BACK].enabled, true);
    T_FEQ(map->lighting.directional[SC2_LIGHT_BACK].color_multiplier, 5.0f, 0.001f);
    T_FEQ(map->lighting.directional[SC2_LIGHT_BACK].direction.y, 1.0f, 0.001f);
}

/* Non-colorized catalogs retain direct ambient while missing lighting uses the renderer fallback. */
TEST(sc2_map, ordinary_and_missing_light_ambient) {
    sc2MapLighting_t light = { .ambient_color = { 0.1f, 0.2f, 0.3f } };
    vec3_t ambient = sc2_light_ambient(&light);
    T_FEQ(ambient.x, 0.1f, 0.001f); T_FEQ(ambient.y, 0.2f, 0.001f); T_FEQ(ambient.z, 0.3f, 0.001f);
    ambient = sc2_light_ambient(NULL);
    T_FEQ(ambient.x, 0.35f, 0.001f); T_FEQ(ambient.y, 0.35f, 0.001f); T_FEQ(ambient.z, 0.4f, 0.001f);
}

TEST(sc2_map, sc2_map_loads_binary_terrain_layers) {
    sc2Map_t *map;

    setup_sc2_tests();
    use_sc2_fs_host();
    T_ASSERT(SC2_MapLoad("Maps\\Test\\Tiny.SC2Map"));
    map = SC2_MapCurrent();

    T_NOT_NULL(map->t3CellFlags);
    if (map->t3CellFlags) {
        T_EQ(map->t3CellFlags->fourcc, MAKEFOURCC('L','F','C','T'));
        T_EQ(map->t3CellFlags->width, 8);
        T_EQ(map->t3CellFlags->height, 6);
        T_EQ(map->t3CellFlags->data[10], 0x1a);
        T_EQ(map->t3CellFlags->data[29], 0x2d);
    }

    T_NOT_NULL(map->t3SyncCliffLevel);
    if (map->t3SyncCliffLevel) {
        T_EQ(map->t3SyncCliffLevel->fourcc, MAKEFOURCC('C','L','I','F'));
        T_EQ(map->t3SyncCliffLevel->width, 8);
        T_EQ(map->t3SyncCliffLevel->height, 6);
        T_EQ(map->t3SyncCliffLevel->data[10], 11);
        T_EQ(map->t3SyncCliffLevel->data[29], 30);
    }

    T_NOT_NULL(map->t3HeightMap);
    if (map->t3HeightMap) {
        T_EQ(map->t3HeightMap->fourcc, MAKEFOURCC('H','M','A','P'));
        T_EQ(map->t3HeightMap->width, 9);
        T_EQ(map->t3HeightMap->height, 7);
        T_EQ(map->t3HeightMap->data[0].adjustment, 0);
        T_EQ(map->t3HeightMap->data[0].height, 1);
        T_EQ(map->t3HeightMap->data[0].extra, 0);
        T_EQ(map->t3HeightMap->data[42].adjustment, 0);
        T_EQ(map->t3HeightMap->data[42].height, 13);
        T_EQ(map->t3HeightMap->data[42].extra, 0);
        T_FEQ(SC2_MapHeightAtPoint(0.0f, 0.0f), 0.0f, 0.001f);
        T_FEQ(SC2_MapHeightAtPoint(6.0f, 4.0f), 12.0f, 0.001f);
        T_FEQ(SC2_MapHeightAtPoint(map->objects[1].position.x,
                                             map->objects[1].position.y),
                        10.0f,
                        0.001f);
        T_FEQ(SC2_MapHeightAtPoint(map->objects[1].position.x,
                                             map->objects[1].position.y) + map->objects[1].position.z,
                        10.25f,
                        0.001f);
    }
    T_NOT_NULL(map->t3SyncHeightMap);
    if (map->t3SyncHeightMap) {
        T_EQ(map->t3SyncHeightMap->fourcc, MAKEFOURCC('S','M','A','P'));
        T_EQ(map->t3SyncHeightMap->width, 9);
        T_EQ(map->t3SyncHeightMap->height, 7);
        T_EQ(map->t3SyncHeightMap->data[42].height, 128);
    }

    T_NOT_NULL(map->t3TextureMasks);
    if (map->t3TextureMasks) {
        T_EQ(map->t3TextureMasks->fourcc, MAKEFOURCC('M','A','S','K'));
        T_EQ(map->t3TextureMasks->width, 4);
        T_EQ(map->t3TextureMasks->height, 4);
        T_EQ(map->t3TextureMasksSize, 80);
        T_EQ(map->t3TextureMasks->data[0], 0x12);
        T_EQ(map->t3TextureMasks->data[8], 0xab);
    }
    T_EQ(ARRAY_COUNT(map->hard_tiles), 2);
    if (ARRAY_COUNT(map->hard_tiles) == 2) {
        T_STREQ(map->hard_tiles[0].tile, "FixtureTile");
        T_STREQ(map->hard_tiles[0].model, "Assets\\HardTiles\\MarSaraRoad\\MarSaraRoad.m3");
        T_FEQ(map->hard_tiles[0].position.x, 2.0f, 0.001f);
        T_FEQ(map->hard_tiles[1].position.y, 5.0f, 0.001f);
        T_FEQ(map->hard_tiles[1].scale.x, 2.0f, 0.001f);
        T_EQ(map->hard_tiles[1].flags, 8);
    }
}

TEST(sc2_map, sc2_map_loads_directory_fixture_without_generated_layers) {
    sc2Map_t *map;

    setup_sc2_tests();
    use_sc2_disk_host();
    T_ASSERT(SC2_MapLoad(TEST_SC2_TINY_DIR));
    map = SC2_MapCurrent();

    T_STREQ(map->map_name, "SC2 Tiny Fixture");
    T_EQ(map->MapInfo.fourcc, MAKEFOURCC('M','a','p','I'));
    T_EQ(map->MapInfo.width, 8);
    T_EQ(map->MapInfo.height, 6);
    T_EQ(map->num_objects, 7);
    assert_tiny_map_catalog_overrides(map);

    T_STREQ(map->objects[0].name, "StartGame02");
    T_EQ(map->objects[0].type, SC2_OBJECT_CAMERA);
    T_FEQ(map->objects[0].camera.distance, 34.0f, 0.001f);
    T_STREQ(map->objects[1].name, "Marine");
    T_EQ(map->objects[1].type, SC2_OBJECT_UNIT);
    T_FEQ(map->objects[1].position.x, 3.5f, 0.001f);
    T_EQ(map->objects[1].player, 2);
    T_STREQ(map->objects[4].name, "MineralField");
    T_EQ(map->objects[4].type, SC2_OBJECT_DOODAD);
    T_STREQ(map->objects[4].model, "Assets\\Doodads\\Terran\\MineralField\\MineralField.m3");
    T_STREQ(map->objects[6].name, "SupplyDepot");
    T_STREQ(map->objects[6].mover, "None");
    T_FEQ(map->objects[6].footprint_radius, 1.4143f, 0.001f);

    T_STREQ(map->t3Terrain.tile_set, "Fixture");
    T_FEQ(map->t3Terrain.height_quantize_scale, 1.0f, 0.001f);
    T_EQ(map->t3Terrain.num_terrain_textures, 2);
    T_EQ(map->t3Terrain.num_cliff_sets, 1);
    T_STREQ(map->t3Terrain.cliff_sets[0].name, "FixtureCliff0");
    T_EQ(ARRAY_COUNT(map->t3Terrain.ramps), 1);
    if (ARRAY_COUNT(map->t3Terrain.ramps)) {
        sc2Ramp_t const *ramp = map->t3Terrain.ramps;
        T_EQ(ramp->hi, 2); T_EQ(ramp->lo, 1); T_EQ(ramp->variant[0], 2); T_EQ(ramp->variant[1], ~0u);
        T_FEQ(ramp->edge[0].center.x, 1, 0.001f); T_FEQ(ramp->edge[0].height, 2, 0.001f);
        T_FEQ(ramp->mid.width, 2, 0.001f); T_FEQ(ramp->mid.up.y, 1, 0.001f);
    }
    T_EQ(map->t3Terrain.num_cliff_cells, 2);
    T_EQ(map->t3Terrain.cliff_cells[0].variant, 2);
    T_EQ(map->lighting.enabled, true);
    T_STREQ(map->lighting.id, "Fixture");
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].color_multiplier, 2.0f, 0.001f);

    T_NULL(map->t3CellFlags);
    T_NULL(map->t3SyncCliffLevel);
    T_NULL(map->t3HeightMap);
    T_NULL(map->t3SyncHeightMap);
    T_NULL(map->t3TextureMasks);
    T_EQ(map->t3TextureMasksSize, 0);

    SC2_MapShutdown();
    use_sc2_fs_host();
}

TEST(sc2_map, sc2_map_catalog_known_files_fallback_without_manifest) {
    sc2Map_t *map;

    setup_sc2_tests();
    use_sc2_no_manifest_disk_host();
    T_ASSERT(SC2_MapLoad(TEST_SC2_TINY_DIR));
    map = SC2_MapCurrent();

    T_STREQ(map->map_name, "SC2 Tiny Fixture");
    T_EQ(map->num_objects, 7);
    assert_tiny_map_known_file_catalog_fallback(map);

    SC2_MapShutdown();
    use_sc2_fs_host();
}

static void assert_tiny_map_loaded_without_binary_terrain_layers(sc2Map_t *map) {
    T_STREQ(map->map_name, "SC2 Tiny Fixture");
    T_EQ(map->MapInfo.width, 8);
    T_EQ(map->MapInfo.height, 6);
    T_EQ(map->num_objects, 7);
    T_STREQ(map->objects[1].name, "Marine");
    T_STREQ(map->t3Terrain.tile_set, "Fixture");

    T_NULL(map->t3HeightMap);
    T_NULL(map->t3SyncHeightMap);
    T_NULL(map->t3CellFlags);
    T_NULL(map->t3SyncCliffLevel);
    T_NULL(map->t3TextureMasks);
    T_EQ(map->t3TextureMasksSize, 0);
    T_ASSERT(IS_ARRAY_EMPTY(map->hard_tiles));
}

TEST(sc2_map, sc2_map_rejects_short_binary_terrain_layers) {
    sc2Map_t *map;

    setup_sc2_tests();
    use_sc2_short_terrain_host(TEST_SC2_SHORT_TERRAIN_DIMENSIONS);
    T_ASSERT(SC2_MapLoad(TEST_SC2_TINY_DIR));
    map = SC2_MapCurrent();

    assert_tiny_map_loaded_without_binary_terrain_layers(map);

    SC2_MapShutdown();
    use_sc2_fs_host();
}

TEST(sc2_map, sc2_map_rejects_zero_dimension_binary_terrain_layers) {
    sc2Map_t *map;

    setup_sc2_tests();
    use_sc2_short_terrain_host(TEST_SC2_ZERO_TERRAIN_DIMENSIONS);
    T_ASSERT(SC2_MapLoad(TEST_SC2_TINY_DIR));
    map = SC2_MapCurrent();

    assert_tiny_map_loaded_without_binary_terrain_layers(map);

    SC2_MapShutdown();
    use_sc2_fs_host();
}

TEST(sc2_map, sc2_map_rejects_huge_dimension_binary_terrain_layers) {
    sc2Map_t *map;

    setup_sc2_tests();
    use_sc2_short_terrain_host(TEST_SC2_HUGE_TERRAIN_DIMENSIONS);
    T_ASSERT(SC2_MapLoad(TEST_SC2_TINY_DIR));
    map = SC2_MapCurrent();

    assert_tiny_map_loaded_without_binary_terrain_layers(map);

    SC2_MapShutdown();
    use_sc2_fs_host();
}


/* Native unit-scale shadow coverage fits the visible ground and handles a vertical key light. */
TEST(sc2_map, shadow_camera_ground_footprint) {
    sc2shadowview_t input = { .target = {48,48,0}, .light = {.724693f,-.124265f,-.677775f}, .reach = 34 };
    mat4_t view, proj, shadow;
    vec3_t dir = {0,1,-1}; Vector3_normalize(&dir);
    vec3_t eye = Vector3_mad(&input.target, -input.reach, &dir);
    Matrix4_lookAt(&view, &eye, &dir, &(vec3_t){0,0,1});
    Matrix4_perspective(&proj, 45, 16.0f/9, 1, 1000); Matrix4_multiply(&proj, &view, &input.camera);
    T_ASSERT(sc2_shadow_matrix(&input, &shadow));
    vec3_t a = Matrix4_multiply_vector3(&shadow, &input.target);
    vec3_t b = Matrix4_multiply_vector3(&shadow, &(vec3_t){49,48,0});
    T_ASSERT(fabsf(a.x) < 1 && fabsf(a.y) < 1 && fabsf(a.z) < 1);
    T_ASSERT(Vector3_distance(&a, &b) > .01f);
    mat4_t inv; Matrix4_inverse(&input.camera, &inv);
    FOR_LOOP(i, 4) {
        vec3_t near = Matrix4_multiply_vector3(&inv, &(vec3_t){i&1?1:-1,i&2?1:-1,-1});
        vec3_t far = Matrix4_multiply_vector3(&inv, &(vec3_t){i&1?1:-1,i&2?1:-1,1});
        vec3_t ray = Vector3_sub(&far, &near), ground = Vector3_mad(&near, -near.z/ray.z, &ray);
        vec3_t clip = Matrix4_multiply_vector3(&shadow, &ground);
        T_ASSERT(fabsf(clip.x) <= 1 && fabsf(clip.y) <= 1 && fabsf(clip.z) <= 1);
    }
    input.light = (vec3_t){0,0,-1}; T_ASSERT(sc2_shadow_matrix(&input, &shadow));
    a = Matrix4_multiply_vector3(&shadow, &input.target); T_FEQ(a.x, 0, .0001f); T_FEQ(a.y, 0, .0001f);
    input.light = (vec3_t){0}; T_ASSERT(!sc2_shadow_matrix(&input, &shadow));
    input.light.z = -1; input.reach = 0; T_ASSERT(!sc2_shadow_matrix(&input, &shadow));
}

/* Dependency roots contain Base.SC2Data once; numbered model cache keys include the placed variation. */
TEST(sc2_map, catalog_root_lighting_and_model_variations) {
    setup_sc2_tests(); use_sc2_fs_host();
    T_ASSERT(SC2_MapLoad("Maps/Test/Variants.SC2Map"));
    sc2Map_t *map = SC2_MapCurrent();
    T_EQ(map->lighting.enabled, true); T_STREQ(map->lighting.id, "Variants");
    T_FEQ(map->lighting.directional[SC2_LIGHT_KEY].direction.x, .7f, .0001f);
    T_FEQ(map->lighting.ambient_color.z, .4f, .0001f);
    T_EQ(map->num_objects, 7);
    T_STREQ(map->objects[0].model, "Assets\\Doodads\\BillboardTall\\BillboardTall_00.m3");
    T_STREQ(map->objects[1].model, "Assets\\Doodads\\BillboardTall\\BillboardTall_02.m3");
    T_STREQ(map->objects[2].model, map->objects[0].model);
    T_STREQ(map->objects[3].model, "Assets\\Doodads\\AnimalCorpse\\AnimalCorpse_08.m3");
    T_STREQ(map->objects[4].model, "Assets\\Doodads\\VariantChild\\VariantChild_02.m3");
    T_STREQ(map->objects[5].model, "Assets\\Doodads\\VariantZero\\VariantZero.m3");
    T_STREQ(map->objects[6].model, "Assets\\Doodads\\BillboardTall\\BillboardTall_07.m3");
    SC2_MapShutdown();
}

/* Exercise production pass submission with GL calls captured, rather than judging shadowed pixels. */
static struct {
    render_phase_t render_phase;
    bool offset;
    float factor, units;
    uint32_t calls, draws;
} road_pass;
static void road_enable(GLenum cap) { T_EQ(cap, GL_POLYGON_OFFSET_FILL); road_pass.offset = true; road_pass.calls++; }
static void road_disable(GLenum cap) { T_EQ(cap, GL_POLYGON_OFFSET_FILL); road_pass.offset = false; road_pass.calls++; }
static void road_offset(GLfloat factor, GLfloat units) {
    road_pass.factor = factor; road_pass.units = units; road_pass.calls++;
}
static void road_draw(renderEntity_t const *entity, m3Model_t const *model, buffer_t const *buffer, uint32_t vertices, uint32_t indices) {
    T_ASSERT(entity->model->m3 == model); T_NOT_NULL(buffer); T_EQ(vertices, 3); T_EQ(indices, 3);
    T_ASSERT(road_pass.offset); T_ASSERT(road_pass.factor < -1); T_ASSERT(road_pass.units < -1);
    road_pass.draws++;
}
#define tr road_pass
#define glEnable road_enable
#define glDisable road_disable
#define glPolygonOffset road_offset
#define M3_RenderBuffer road_draw
#include "games/starcraft-2/renderer/sc2/r_sc2_road_draw.h"
#undef M3_RenderBuffer
#undef glPolygonOffset
#undef glDisable
#undef glEnable
#undef tr

TEST(sc2_map, road_overlay_preserves_shadow_caster_pass) {
    m3Model_t m3 = {0};
    model_t model = {.m3=&m3};
    renderEntity_t entity = {.model=&model};
    buffer_t buffer = {0};
    maplayer_t layer = {.buffer=&buffer, .num_vertices=3, .num_indices=3};
    road_pass = (__typeof__(road_pass)){.render_phase=RENDER_PHASE_LIGHTS, .offset=true, .factor=2, .units=4};
    r_sc2_draw_road_layers(&layer, &entity);
    /* Coplanar overlays add no caster surface; preserve terrain depth and the bias for later units. */
    T_EQ(road_pass.draws, 0); T_EQ(road_pass.calls, 0);
    T_ASSERT(road_pass.offset); T_FEQ(road_pass.factor, 2, 0); T_FEQ(road_pass.units, 4, 0);
    road_pass = (__typeof__(road_pass)){.render_phase=RENDER_PHASE_SOLID};
    r_sc2_draw_road_layers(&layer, &entity);
    T_EQ(road_pass.draws, 1); T_ASSERT(!road_pass.offset);
    T_FEQ(road_pass.factor, 0, 0); T_FEQ(road_pass.units, 0, 0);
    road_pass.calls = 0;
    r_sc2_draw_road_layers(NULL, &entity);
    T_EQ(road_pass.calls, 0);
}

TEST(sc2_map, weapon_presentation_resolves_damage_and_splash) {
    setup_sc2_tests(); use_sc2_fs_host();
    T_ASSERT(SC2_MapLoad("Maps\\Test\\Tiny.SC2Map"));
    char initial_behaviors[SC2_UNIT_BEHAVIORS][SC2_LINK_LEN]={{0}};
    T_EQ(SC2_MapUnitLinks("RuntimeExpiringUnit",SC2_LINK_BEHAVIOR,initial_behaviors,SC2_UNIT_BEHAVIORS),1);
    T_STREQ(initial_behaviors[0],"RuntimeProjectileExpiry");
    sc2WeaponPresentation_t wp;
    T_ASSERT(SC2_MapWeaponPresentation("GuassRifle", &wp));
    T_FEQ(wp.range, 5.0f, 0.001f);
    T_FEQ(wp.period, 0.8608f, 0.001f);
    T_FEQ(wp.damage, 6.0f, 0.001f);
    T_FEQ(wp.splash, 0.0f, 0.001f);
    T_ASSERT(SC2_MapWeaponPresentation("SiegeTankCannon", &wp));
    T_FEQ(wp.range, 13.0f, 0.001f);
    T_FEQ(wp.damage, 40.0f, 0.001f);
    T_FEQ(wp.splash, 1.25f, 0.001f);
    T_ASSERT(SC2_MapWeaponPresentation("CrucioShockCannon", &wp));
    T_FEQ(wp.damage, 60, 0.001f);
    T_FEQ(wp.splash, 1.25f, 0.001f);
    T_EQ(wp.effect_count,2);
    T_EQ(wp.effects[0].area_count,3);
    T_FEQ(wp.effects[0].areas[0].fraction,1,0.001f);
    T_FEQ(wp.effects[0].areas[1].fraction,0.5f,0.001f);
    T_FEQ(wp.effects[0].areas[2].fraction,0.25f,0.001f);
    T_ASSERT(SC2_MapWeaponPresentation("PartialWeapon",&wp));
    T_FEQ(wp.damage,37,0.001f); T_EQ(wp.effects[0].area_count,2);
    T_FEQ(wp.effects[0].areas[0].radius,0.3f,0.001f); T_FEQ(wp.effects[0].areas[0].fraction,0.6f,0.001f);
    T_FEQ(wp.effects[0].areas[1].radius,1,0.001f); T_FEQ(wp.effects[0].areas[1].fraction,0.4f,0.001f);
    T_ASSERT(!SC2_MapWeaponPresentation("CycleWeapon", &wp)); T_EQ(wp.effect_count,0);
    T_ASSERT(!SC2_MapWeaponPresentation("BadValidatorWeapon", &wp)); T_EQ(wp.effect_count,0);
    T_ASSERT(!SC2_MapWeaponPresentation("Missing", &wp));
    T_ASSERT(SC2_MapWeaponPresentation("TemplateWeapon", &wp));
    T_STREQ(wp.effect, "TemplateWeapon"); T_FEQ(wp.range, 5, 0.001f);
    T_FEQ(wp.period, 0.8332f, 0.001f); T_FEQ(wp.damage, 7, 0.001f);
    T_ASSERT(SC2_MapWeaponPresentation("OverrideTemplateWeapon", &wp));
    T_STREQ(wp.effect, "OverrideTemplateDamage"); T_FEQ(wp.damage, 13, 0.001f);
    T_ASSERT(!SC2_MapWeaponPresentation("ZeroPeriodWeapon", &wp));
    T_STREQ(wp.effect, "ZeroPeriodWeapon"); T_FEQ(wp.range, 5, 0.001f);
    T_FEQ(wp.period, 0, 0.001f);
    T_ASSERT(!SC2_MapWeaponPresentation("UnknownTemplateWeapon", &wp));
    T_STREQ(wp.id, "UnknownTemplateWeapon"); T_STREQ(wp.effect, "");
    T_FEQ(wp.range, 0, 0.001f); T_FEQ(wp.period, 0, 0.001f);
    T_ASSERT(!SC2_MapWeaponPresentation("MissingWeaponParent", &wp));
    T_STREQ(wp.effect, ""); T_FEQ(wp.range, 0, 0.001f);
    T_ASSERT(!SC2_MapWeaponPresentation("WeaponParentCycleA", &wp));
    T_STREQ(wp.effect, ""); T_FEQ(wp.range, 0, 0.001f);
    T_ASSERT(!SC2_MapWeaponPresentation("NoLegacyEffect", &wp));
    T_STREQ(wp.effect, "");
    T_ASSERT(!SC2_MapWeaponPresentation("BadEffectToken", &wp));
    T_STREQ(wp.effect, ""); T_FEQ(wp.range, 0, 0.001f);
    sc2WeaponCombatView_t combat;
    T_ASSERT(SC2_MapWeaponCombat("RuntimeBurstWeapon",&combat));
    T_ASSERT(combat.weapon.target_required!=0); T_ASSERT(combat.weapon.target_excluded!=0);
    T_EQ(combat.effect_count,3);
    sc2CombatEffect_t const *burst=NULL,*filtered=NULL;
    FOR_LOOP(i,combat.effect_count) {
        if (!strcmp(combat.effects[i].id,"RuntimeBurst")) burst=&combat.effects[i];
        if (!strcmp(combat.effects[i].id,"RuntimeFilteredHit")) filtered=&combat.effects[i];
    }
    T_ASSERT(burst!=NULL); T_EQ(burst->kind,SC2_COMBAT_PERSISTENT); T_EQ(burst->period_count,2); T_ASSERT(burst->channeled);
    T_EQ(burst->which_location,SC2_COMBAT_LOCATION_TARGET_UNIT); T_EQ(burst->time_scale_source,SC2_COMBAT_TIME_SCALE_CASTER); T_ASSERT(burst->effect_failure);
    T_ASSERT(burst->periodic_validator_supported); T_STREQ(burst->periodic_validator,"RuntimeBehaviorValidator");
    T_ASSERT(filtered!=NULL);
    if (!burst || !filtered) { SC2_MapShutdown(); return; }
    T_FEQ(burst->periods[0],0,0.001f); T_FEQ(burst->periods[1],0.28f,0.001f);
    bool saw_initial=false,saw_periodic=false;
    FOR_LOOP(i,burst->link_count) {
        if (burst->links[i].role==SC2_COMBAT_LINK_INITIAL) saw_initial=!strcmp(burst->links[i].id,"RuntimeHit");
        if (burst->links[i].role==SC2_COMBAT_LINK_PERIODIC) { saw_periodic=!strcmp(burst->links[i].id,"RuntimeFilteredHit"); T_FEQ(burst->links[i].time,0,0.001f); }
    }
    T_ASSERT(saw_initial); T_ASSERT(saw_periodic); T_ASSERT(filtered->primary_excluded!=0);
    sc2CombatEffect_t const *burst_view=combat.effects;
    T_ASSERT(SC2_MapWeaponCombat("RuntimeOffsetBurstWeapon",&combat));
    T_EQ(combat.effects[0].period_count,11u); T_EQ(combat.effects[0].periodic_offset_count,11);
    T_FEQ(combat.effects[0].periodic_offsets[0][0],-1.25f,0.001f);
    T_FEQ(combat.effects[0].periodic_offsets[5][0],0.0f,0.001f);
    T_FEQ(combat.effects[0].periodic_offsets[10][0],1.25f,0.001f);
    T_FEQ(combat.effects[0].periodic_offsets[10][1],0.0f,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeBurstWeapon",&combat));
    T_ASSERT(combat.effects==burst_view); T_FEQ(combat.weapon.period,1,0.001f);
    T_ASSERT(combat.weapon.target_required!=0); T_ASSERT(combat.weapon.target_excluded!=0);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeMissileWeapon",&combat));
    bool saw_missile=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeLaunch")) {
        saw_missile=true; T_EQ(combat.effects[i].kind,SC2_COMBAT_LAUNCH_MISSILE); T_FEQ(combat.effects[i].speed,17,0.001f);
        T_STREQ(combat.effects[i].ammo_unit,"RuntimeAmmo");
    }
    T_ASSERT(saw_missile);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeUtilityWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_LAUNCH_MISSILE); T_ASSERT(combat.effects[0].impact_optional);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeGeneratedAmmoWeapon",&combat));
    T_ASSERT(combat.effects[0].ammo_unit_present && combat.effects[0].ammo_unit_generated);
    T_STREQ(combat.effects[0].ammo_unit,"RuntimeGeneratedAmmoLaunchWeapon"); T_EQ(combat.effects[0].mover_count,1);
    T_STREQ(combat.effects[0].movers[0].link,"RuntimeMover"); T_ASSERT(combat.effects[0].movers[0].if_range_lte_present);
    T_FEQ(combat.effects[0].movers[0].if_range_lte,5,0.001f); T_FEQ(combat.effects[0].movers[0].speed,17,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeFinishOnlyWeapon",&combat));
    T_ASSERT(combat.effects[0].ammo_unit_generated && combat.effects[0].impact_optional);
    T_EQ(combat.effects[0].mover_count,1); T_STREQ(combat.effects[0].movers[0].link,"RuntimeMover");
    bool saw_finish_only=false;
    FOR_LOOP(i,combat.effects[0].link_count) if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_FINAL)
        saw_finish_only=!strcmp(combat.effects[0].links[i].id,"RuntimeHit");
    T_ASSERT(saw_finish_only);
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeExplicitMissingAmmoWeapon",&combat));
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeUnknownLinkWeapon",&combat));
    T_ASSERT(!combat.failed_effect[0] && !combat.failed_validator[0]);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeTemplateFilterWeapon",&combat));
    T_EQ(combat.effects[0].weapon_filter_slot_mask,1);
    T_ASSERT(combat.effects[0].primary_required==combat.weapon.target_required);
    T_ASSERT(combat.effects[0].primary_excluded==combat.weapon.target_excluded);
    uint64_t ground_required=combat.effects[0].primary_required;
    T_ASSERT(SC2_MapWeaponCombat("RuntimeTemplateFilterAirWeapon",&combat));
    T_ASSERT(combat.effects[0].primary_required!=ground_required);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeNamedValidatorWeapon",&combat));
    T_ASSERT(!combat.failed_effect[0] && !combat.failed_validator[0]);
    T_ASSERT(!combat.effects[0].effect_predicate_weapon_filters);
    T_ASSERT(combat.effects[0].predicate_count>0);
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeUnknownValidatorWeapon",&combat));
    T_STREQ(combat.failed_effect,"RuntimeUnknownValidatorLaunch");
    T_STREQ(combat.failed_validator,"MissingEnergyGate");
    sc2WeaponCombatView_t cached_failure={0};
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeUnknownValidatorWeapon",&cached_failure));
    T_STREQ(cached_failure.failed_effect,combat.failed_effect);
    T_STREQ(cached_failure.failed_validator,combat.failed_validator);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeApplyTemplateSlotWeapon",&combat));
    bool apply_template_slot=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeGeneratedFilterApply")) {
        apply_template_slot=true;
        T_ASSERT(combat.effects[i].primary_required&(UINT64_C(1)<<SC2_TARGET_GROUND));
        uint32_t validator_count=0; bool generated_slot=false,named_sibling=false;
        FOR_LOOP(j,combat.effects[i].link_count) if (combat.effects[i].links[j].role==SC2_COMBAT_LINK_VALIDATOR) {
            validator_count++;
            if (combat.effects[i].links[j].index==0) generated_slot=!strcmp(combat.effects[i].links[j].id,"RuntimeGeneratedFilterApplyTargetFilters");
            if (combat.effects[i].links[j].index==1) named_sibling=!strcmp(combat.effects[i].links[j].id,"RuntimeNoMarkers");
        }
        T_EQ(validator_count,2); T_ASSERT(generated_slot); T_ASSERT(named_sibling);
    }
    T_ASSERT(apply_template_slot);
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeAdditionalUnknownFilterWeapon",&combat));
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeReusedTemplateFilterWeapon",&combat));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeAreaTemplateFilterWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_ENUM_AREA);
    T_ASSERT(combat.effects[0].search_filters_present);
    T_ASSERT(combat.effects[0].search_required==combat.weapon.target_required);
    T_ASSERT(combat.effects[0].search_excluded==combat.weapon.target_excluded);
    T_EQ(combat.effects[0].primary_required,0);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeRemoveTemplateFilterWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_REMOVE_BEHAVIOR);
    T_ASSERT(combat.effects[0].primary_required==combat.weapon.target_required);
    T_ASSERT(combat.effects[0].primary_excluded==combat.weapon.target_excluded);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeBallisticWeapon",&combat));
    T_EQ(combat.effects[0].mover_driver,SC2_COMBAT_MOVER_BALLISTIC); T_FEQ(combat.effects[0].flight_time,0.875f,0.001f); T_FEQ(combat.effects[0].gravity,12,0.001f);
    sc2CombatEffect_t const *graph_a=NULL,*graph_b=NULL; uint32_t graph_count=0,graph_count_b=0;
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeSwitch",&graph_a,&graph_count));
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeSwitch",&graph_b,&graph_count_b));
    T_ASSERT(graph_a==graph_b); T_EQ(graph_count,4); T_EQ(graph_count_b,graph_count);
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeDeep00",&graph_a,&graph_count));
    T_EQ(graph_count,11); T_STREQ(graph_a[graph_count-1].id,"RuntimeHit");
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeLayeredSet",&graph_a,&graph_count));
    sc2CombatEffect_t const *layered_set=NULL;
    FOR_LOOP(i,graph_count) if (!strcmp(graph_a[i].id,"RuntimeLayeredSet")) layered_set=&graph_a[i];
    T_ASSERT(layered_set!=NULL); if (layered_set) {
        T_EQ(layered_set->link_count,3);
        T_STREQ(layered_set->links[0].id,"RuntimeHit");
        T_STREQ(layered_set->links[1].id,"RuntimeFilteredHit");
        T_STREQ(layered_set->links[2].id,"RuntimeSelfKill");
    }
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeIndexedSet",&graph_a,&graph_count));
    sc2CombatEffect_t const *indexed_set=NULL;
    FOR_LOOP(i,graph_count) if (!strcmp(graph_a[i].id,"RuntimeIndexedSet")) indexed_set=&graph_a[i];
    T_ASSERT(indexed_set!=NULL); if (indexed_set) {
        T_EQ(indexed_set->link_count,2);
        T_STREQ(indexed_set->links[0].id,"RuntimeHit");
        T_STREQ(indexed_set->links[1].id,"RuntimeNoMarkersDamage");
    }
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeTransferRoot",&graph_a,&graph_count));
    bool saw_transfer=false;
    FOR_LOOP(i,graph_count) if (!strcmp(graph_a[i].id,"RuntimeTransferChild")) {
        saw_transfer=true; T_EQ(graph_a[i].kind,SC2_COMBAT_TRANSFER_BEHAVIOR);
        T_STREQ(graph_a[i].behavior_id,"RuntimePassiveBehavior");
        T_EQ(graph_a[i].transfer_launch_scope,SC2_COMBAT_SCOPE_SOURCE); T_EQ(graph_a[i].transfer_impact_scope,SC2_COMBAT_SCOPE_TARGET);
        T_ASSERT(graph_a[i].link_count>0); T_STREQ(graph_a[i].links[0].id,"RuntimeTransferRoot"); T_EQ(graph_a[i].links[0].role,SC2_COMBAT_LINK_TRANSFER_LAUNCH);
    }
    T_ASSERT(saw_transfer);
    T_ASSERT(!SC2_MapCombatEffectGraph("RuntimeMissingTransferRef",&graph_a,&graph_count));
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeIssueOrderRoot",&graph_a,&graph_count));
    bool saw_order=false;
    FOR_LOOP(i,graph_count) if (!strcmp(graph_a[i].id,"RuntimeIssueOrderChild")) {
        saw_order=true; T_EQ(graph_a[i].kind,SC2_COMBAT_ISSUE_ORDER); T_STREQ(graph_a[i].ability_id,"attack");
        T_EQ(graph_a[i].order_unit_scope,SC2_COMBAT_SCOPE_SOURCE); T_EQ(graph_a[i].order_target_location,SC2_COMBAT_LOCATION_TARGET_UNIT_OR_POINT);
        T_STREQ(graph_a[i].links[0].id,"RuntimeIssueOrderRoot");
    }
    T_ASSERT(saw_order);
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeDefaultPersistent",&graph_a,&graph_count));
    T_EQ(graph_a[0].which_location,SC2_COMBAT_LOCATION_TARGET_POINT); T_EQ(graph_a[0].time_scale_source,SC2_COMBAT_TIME_SCALE_GLOBAL);
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeEmptyValidatorLaunch",&graph_a,&graph_count));
    T_ASSERT(!SC2_MapCombatEffectGraph("RuntimeLaunch",&graph_b,&graph_count_b));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeContextFilterWeapon",&combat));
    bool saw_context_filter=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeLaunch")) {
        saw_context_filter=true;
        T_ASSERT(combat.effects[i].primary_required&(1ull<<SC2_TARGET_GROUND));
        T_ASSERT(combat.effects[i].primary_excluded&(1ull<<SC2_TARGET_HIDDEN));
        T_ASSERT(!combat.effects[i].effect_predicate_weapon_filters);
    }
    T_ASSERT(saw_context_filter);
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeApplyBehavior",&graph_a,&graph_count));
    T_EQ(graph_a[0].kind,SC2_COMBAT_APPLY_BEHAVIOR); T_STREQ(graph_a[0].behavior_id,"RuntimeAttackBehavior"); T_EQ(graph_a[0].behavior_scope,SC2_COMBAT_SCOPE_TARGET);
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimeRemoveBehavior",&graph_a,&graph_count));
    T_EQ(graph_a[0].kind,SC2_COMBAT_REMOVE_BEHAVIOR); T_EQ(graph_a[0].behavior_scope,SC2_COMBAT_SCOPE_SOURCE);
    T_ASSERT(!SC2_MapCombatEffectGraph("RuntimeRemoveTemplateOnly",&graph_a,&graph_count));
    sc2WeaponCombatView_t contextual_a,contextual_b;
    T_ASSERT(SC2_MapCombatEffectGraphForWeapon("RuntimeRemoveTemplateOnly","RuntimeContextFilterWeapon",&contextual_a));
    T_ASSERT(SC2_MapCombatEffectGraphForWeapon("RuntimeRemoveTemplateOnly","RuntimeTemplateFilterAirWeapon",&contextual_b));
    T_ASSERT(contextual_a.weapon_context_used); T_ASSERT(contextual_b.weapon_context_used);
    T_ASSERT(contextual_a.effects!=contextual_b.effects);
    T_ASSERT(contextual_a.effects[0].primary_required!=contextual_b.effects[0].primary_required);
    T_ASSERT(contextual_a.weapon.target_required!=contextual_b.weapon.target_required);
    T_ASSERT(SC2_MapCombatEffectGraphForWeapon("RuntimeRemoveTemplateOnly","RuntimeContextFilterWeapon",&contextual_b));
    T_ASSERT(contextual_a.effects==contextual_b.effects); T_ASSERT(contextual_a.weapon.target_required==contextual_b.weapon.target_required);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeModifyUnitWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_MODIFY_UNIT);
    T_EQ(combat.effects[0].behavior_scope,SC2_COMBAT_SCOPE_SOURCE);
    T_ASSERT(combat.effects[0].modify_flags&SC2_COMBAT_MODIFY_HIDE);
    T_ASSERT(combat.effects[0].modify_flags&SC2_COMBAT_MODIFY_NULLIFY_MISSILE);
    T_STREQ(combat.effects[0].marker_link,"Weapon/RuntimeMark");
    T_ASSERT(combat.effects[0].marker_match_flags&SC2_COMBAT_MARKER_MATCH_LINK);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeIdMarkerWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_PERSISTENT);
    T_ASSERT(combat.effects[0].marker_match_flags&SC2_COMBAT_MARKER_MATCH_ID);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeNullifyTargetWeapon",&combat));
    T_EQ(combat.effects[0].behavior_scope,SC2_COMBAT_SCOPE_TARGET);
    T_ASSERT(combat.effects[0].modify_flags&SC2_COMBAT_MODIFY_NULLIFY_MISSILE);
    T_STREQ(combat.effects[0].marker_link,"Weapon/RuntimeMissileInterceptWeapon");
    T_ASSERT(SC2_MapWeaponCombat("RuntimeConeAreaWeapon",&combat));
    T_EQ(combat.effects[0].impact_location,SC2_COMBAT_LOCATION_TARGET_UNIT);
    bool saw_arc=false;
    FOR_LOOP(i,combat.effect_count) FOR_LOOP(j,combat.effects[i].link_count)
        if (combat.effects[i].links[j].role==SC2_COMBAT_LINK_AREA) { saw_arc=true; T_FEQ(combat.effects[i].links[j].arc,90,0.001f); T_FEQ(combat.effects[i].links[j].radius,3,0.001f); }
    T_ASSERT(saw_arc);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeEnergyDrainWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_MODIFY_UNIT); T_EQ(combat.effects[0].behavior_scope,SC2_COMBAT_SCOPE_SOURCE);
    T_STREQ(combat.effects[0].vital,"Energy"); T_ASSERT(combat.effects[0].vital_change_present); T_FEQ(combat.effects[0].vital_change,-10,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeCreateUnitWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_CREATE_UNIT); T_STREQ(combat.effects[0].spawn_unit,"RuntimeChild");
    T_FEQ(combat.effects[0].spawn_range,4,0.001f); T_EQ(combat.effects[0].spawn_count,1);
    T_ASSERT(combat.effects[0].create_flags&SC2_COMBAT_CREATE_SET_FACING);
    T_ASSERT(combat.effects[0].create_flags&SC2_COMBAT_CREATE_DROPOFF);
    bool saw_spawn_effect=false;
    FOR_LOOP(i,combat.effects[0].link_count) if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_SPAWN_EFFECT) saw_spawn_effect=!strcmp(combat.effects[0].links[i].id,"RuntimeHit");
    T_ASSERT(saw_spawn_effect);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeCliffGateWeapon",&combat));
    bool saw_cliff=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeCliffGate")) {
        saw_cliff=true;
        T_ASSERT(combat.effects[i].effect_predicate_index>=0);
        if (combat.effects[i].effect_predicate_index>=0 && combat.effects[i].effect_predicate_index<combat.effects[i].predicate_count) {
            sc2CombatPredicate_t const *predicate=&combat.effects[i].predicates[combat.effects[i].effect_predicate_index];
            T_EQ(predicate->kind,SC2_COMBAT_PREDICATE_CLIFF_LEVEL); T_STREQ(predicate->other_effect,"RuntimeArcArea");
            T_EQ(predicate->other_location,SC2_COMBAT_LOCATION_TARGET_POINT);
        }
    }
    T_ASSERT(saw_cliff);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeCliffDefaultGateWeapon",&combat));
    bool saw_default_cliff=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeCliffDefaultGate")) {
        saw_default_cliff=true;
        T_ASSERT(combat.effects[i].effect_predicate_index>=0);
        if (combat.effects[i].effect_predicate_index>=0 && combat.effects[i].effect_predicate_index<combat.effects[i].predicate_count) {
            sc2CombatPredicate_t const *predicate=&combat.effects[i].predicates[combat.effects[i].effect_predicate_index];
            T_EQ(predicate->kind,SC2_COMBAT_PREDICATE_CLIFF_LEVEL);
            T_EQ(predicate->location,SC2_COMBAT_LOCATION_TARGET_POINT);
            T_EQ(predicate->other_location,SC2_COMBAT_LOCATION_NONE);
            T_FEQ(predicate->value,1,0.001f);
        }
    }
    T_ASSERT(saw_default_cliff);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeMissileActiveGateWeapon",&combat));
    bool saw_missile_active=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeMissileActiveGate")) {
        saw_missile_active=true;
        T_ASSERT(combat.effects[i].effect_predicate_index>=0);
        if (combat.effects[i].effect_predicate_index>=0 && combat.effects[i].effect_predicate_index<combat.effects[i].predicate_count)
            T_EQ(combat.effects[i].predicates[combat.effects[i].effect_predicate_index].kind,SC2_COMBAT_PREDICATE_MISSILE_ACTIVE);
    }
    T_ASSERT(saw_missile_active);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeOverrideWeapon",&combat));
    bool saw_override=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeOverride")) {
        saw_override=true; T_EQ(combat.effects[i].period_count,4); T_EQ(combat.effects[i].periods_count,1);
        T_EQ(combat.effects[i].link_count,1); T_STREQ(combat.effects[i].links[0].id,"RuntimeHit");
        T_FEQ(combat.effects[i].links[0].time,0.25f,0.001f);
    }
    T_ASSERT(saw_override);
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeMissingWeapon",&combat));
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeMissingWeapon",&combat));
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeCycleWeapon",&combat));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeSwitchWeapon",&combat));
    T_FEQ(combat.weapon.minimum_range,0.5f,0.001f);
    T_ASSERT(combat.weapon.continuous_scan); T_ASSERT(combat.weapon.require_enabled_attack_ability);
    T_EQ(combat.effects[0].kind,SC2_COMBAT_SWITCH);
    T_EQ(combat.effects[0].link_count,3);
    T_EQ(combat.effects[0].predicate_count,2);
    T_ASSERT(combat.effects[0].links[0].role==SC2_COMBAT_LINK_SWITCH_CASE);
    T_ASSERT(combat.effects[0].links[0].predicate_index>=0);
    T_ASSERT(combat.effects[0].links[0].flags&1);
    T_ASSERT(combat.effects[1].kind==SC2_COMBAT_DAMAGE);
    T_ASSERT(combat.effects[1].damage.exclude_outer); T_ASSERT(combat.effects[1].damage.exclude_target);
    T_EQ(combat.effects[0].links[2].role,SC2_COMBAT_LINK_SWITCH_DEFAULT);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeFallThroughWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_SWITCH); T_EQ(combat.effects[0].link_count,2);
    T_ASSERT(combat.effects[0].links[0].flags&1); T_EQ(combat.effects[0].links[0].predicate_index,-1);
    T_STREQ(combat.effects[0].links[1].id,"RuntimeFilteredHit");
    bool saw_effect_validator=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeFilteredHit")) {
        saw_effect_validator=true;
        T_ASSERT(combat.effects[i].effect_predicate_supported);
        T_ASSERT(combat.effects[i].effect_predicate_index>=0);
        if (combat.effects[i].effect_predicate_index>=0 && combat.effects[i].effect_predicate_index<combat.effects[i].predicate_count) {
            T_EQ(combat.effects[i].predicates[combat.effects[i].effect_predicate_index].kind,SC2_COMBAT_PREDICATE_FILTERS);
            T_ASSERT(combat.effects[i].predicates[combat.effects[i].effect_predicate_index].excluded&(1ull<<SC2_TARGET_HIDDEN));
        }
    }
    T_ASSERT(saw_effect_validator);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeGeneratedFilterWeapon",&combat));
    bool saw_generated_filter=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeGeneratedFilterHit")) {
        saw_generated_filter=true;
        if (combat.effects[i].effect_predicate_index>=0 && combat.effects[i].effect_predicate_index<combat.effects[i].predicate_count) {
            T_ASSERT(combat.effects[i].predicates[combat.effects[i].effect_predicate_index].required&(1ull<<SC2_TARGET_AIR));
            T_ASSERT(combat.effects[i].predicates[combat.effects[i].effect_predicate_index].required&(1ull<<SC2_TARGET_PASSIVE));
            T_ASSERT(!(combat.effects[i].predicates[combat.effects[i].effect_predicate_index].excluded&(1ull<<SC2_TARGET_HIDDEN)));
        }
        else T_ASSERT(false);
    }
    T_ASSERT(saw_generated_filter);
    T_ASSERT(!SC2_MapWeaponCombat("RuntimeUnrelatedFilterWeapon",&combat));
    T_ASSERT(!SC2_MapCombatEffectGraph("RuntimeContextEnergy",&graph_a,&graph_count));
    sc2WeaponPresentation_t context_weapon={0};
    T_ASSERT(SC2_MapWeaponFields("RuntimeContextEnergyWeapon",&context_weapon));
    T_ASSERT(context_weapon.target_required&(1ull<<SC2_TARGET_MISSILE));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeContextEnergyWeapon",&combat));
    T_ASSERT(combat.weapon_context_used);
    bool saw_context_energy=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimeContextEnergy")) {
        saw_context_energy=true;
        T_ASSERT(!combat.effects[i].effect_predicate_weapon_filters);
        T_ASSERT(combat.effects[i].primary_required&(1ull<<SC2_TARGET_MISSILE));
        T_EQ(combat.effects[i].behavior_scope,SC2_COMBAT_SCOPE_SOURCE);
    }
    T_ASSERT(saw_context_energy);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeCombinedWeapon",&combat));
    T_EQ(combat.effects[0].predicate_count,3); T_EQ(combat.effects[0].links[0].predicate_index,0);
    T_EQ(combat.effects[0].predicates[0].kind,SC2_COMBAT_PREDICATE_COMBINE); T_EQ(combat.effects[0].predicates[0].combine_op,SC2_COMBAT_PREDICATE_AND);
    T_EQ(combat.effects[0].predicates[0].child_count,2); T_ASSERT(combat.effects[0].predicates[0].child_mask!=0);
    sc2WeaponPresentation_t alias_weapon={0};
    T_ASSERT(SC2_MapWeaponDefinitionExists("RuntimeAliasPredicateWeapon"));
    T_ASSERT(SC2_MapWeaponFields("RuntimeAliasPredicateWeapon",&alias_weapon));
    T_STREQ(alias_weapon.effect,"RuntimeAliasPredicateSwitch");
    T_FEQ(alias_weapon.range,5,0.001f); T_FEQ(alias_weapon.period,1,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeAliasPredicateWeapon",&combat));
    if (combat.effects && combat.effect_count && combat.effects[0].predicate_count) {
        sc2CombatPredicate_t const *predicate=&combat.effects[0].predicates[0];
        T_EQ(predicate->kind,SC2_COMBAT_PREDICATE_UNIT_TYPE);
        T_EQ(predicate->unit_type_mode,SC2_COMBAT_UNIT_TYPE_SELECT_ALIAS);
        T_STREQ(predicate->unit_type,"Changeling");
        T_ASSERT(!predicate->find);
    } else T_ASSERT(false);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeNegatedPredicateWeapon",&combat));
    if (combat.effects && combat.effect_count && combat.effects[0].predicate_count) {
        sc2CombatPredicate_t const *predicate=&combat.effects[0].predicates[0];
        T_EQ(predicate->kind,SC2_COMBAT_PREDICATE_COMBINE);
        T_EQ(predicate->combine_op,SC2_COMBAT_PREDICATE_AND);
        T_ASSERT(predicate->negate);
        T_EQ(predicate->child_count,2);
    } else T_ASSERT(false);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeBehaviorCountWeapon",&combat));
    T_EQ(combat.effects[0].predicates[0].kind,SC2_COMBAT_PREDICATE_BEHAVIOR_COUNT); T_STREQ(combat.effects[0].predicates[0].reference,"RuntimePassiveBehavior");
    T_ASSERT(SC2_MapWeaponCombat("RuntimeTypedPredicateWeapon",&combat)); T_EQ(combat.effects[0].predicate_count,4);
    T_EQ(combat.effects[0].predicates[0].kind,SC2_COMBAT_PREDICATE_PLAYER_REQUIREMENT); T_ASSERT(combat.effects[0].predicates[0].find);
    T_EQ(combat.effects[0].predicates[1].kind,SC2_COMBAT_PREDICATE_LOCATION_RANGE); T_FEQ(combat.effects[0].predicates[1].value,8,0.001f);
    T_EQ(combat.effects[0].predicates[1].location,SC2_COMBAT_LOCATION_TARGET_UNIT);
    T_EQ(combat.effects[0].predicates[2].kind,SC2_COMBAT_PREDICATE_VITAL); T_STREQ(combat.effects[0].predicates[2].reference,"Energy");
    T_EQ(combat.effects[0].predicates[3].kind,SC2_COMBAT_PREDICATE_MARKER_COUNT); T_STREQ(combat.effects[0].predicates[3].reference,"RuntimeHit");
    T_ASSERT(SC2_MapWeaponCombat("RuntimeRangeEffectWeapon",&combat));
    T_EQ(combat.effects[0].effect_predicate_index,0);
    T_EQ(combat.effects[0].predicates[0].kind,SC2_COMBAT_PREDICATE_LOCATION_RANGE);
    T_FEQ(combat.effects[0].predicates[0].value,2,0.001f);
    T_EQ(combat.effects[0].predicates[0].location,SC2_COMBAT_LOCATION_TARGET_UNIT);
    T_EQ(combat.effects[0].predicates[0].other_location,SC2_COMBAT_LOCATION_TARGET_POINT);
    T_STREQ(combat.effects[0].predicates[0].other_effect,"RuntimeHit");
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimePersistFlagBase",&graph_a,&graph_count));
    T_ASSERT(graph_a[0].persist_until_destroyed && graph_a[0].persist_until_destroyed_present);
    T_ASSERT(SC2_MapCombatEffectGraph("RuntimePersistFlagChild",&graph_a,&graph_count));
    T_ASSERT(!graph_a[0].persist_until_destroyed && graph_a[0].persist_until_destroyed_present);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeAreaWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_ENUM_AREA);
    T_ASSERT(combat.effects[0].search_excluded!=0);
    T_ASSERT(combat.effects[0].search_flags!=0);
    T_EQ(combat.effects[0].link_count,1);
    T_EQ(combat.effects[0].links[0].role,SC2_COMBAT_LINK_AREA);
    T_FEQ(combat.effects[0].links[0].radius,0.75f,0.001f);
    T_EQ(combat.effects[0].max_count,UINT32_MAX); T_EQ(combat.effects[0].links[0].max_count,UINT32_MAX);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeExpiryWeapon",&combat));
    T_FEQ(combat.effects[0].initial_delay,0.2f,0.001f);
    T_FEQ(combat.effects[0].duration,0.3f,0.001f);
    T_FEQ(combat.effects[0].expire_delay,0.4f,0.001f);
    T_FEQ(combat.effects[0].initial_offset[0],1,0.001f); T_FEQ(combat.effects[0].initial_offset[2],3,0.001f);
    bool saw_expire=false,saw_final=false;
    FOR_LOOP(i,combat.effects[0].link_count) {
        if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_EXPIRE) saw_expire=!strcmp(combat.effects[0].links[i].id,"RuntimeHit");
        if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_FINAL) saw_final=!strcmp(combat.effects[0].links[i].id,"RuntimeFilteredHit");
    }
    T_ASSERT(saw_expire); T_ASSERT(saw_final);
    bool final_expire_ok=SC2_MapWeaponCombat("RuntimeFinalExpireWeapon",&combat);
    T_ASSERT(final_expire_ok);
    bool saw_runtime_expire_leaf=false,saw_runtime_final_leaf=false;
    if (final_expire_ok && combat.effect_count) {
        T_FEQ(combat.effects[0].initial_delay,0.25f,0.001f);
        T_FEQ(combat.effects[0].duration,0.2f,0.001f);
        T_FEQ(combat.effects[0].expire_delay,0.1f,0.001f);
        FOR_LOOP(i,combat.effects[0].link_count) {
            if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_EXPIRE)
                saw_runtime_expire_leaf=!strcmp(combat.effects[0].links[i].id,"RuntimeExpireLeaf");
            if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_FINAL)
                saw_runtime_final_leaf=!strcmp(combat.effects[0].links[i].id,"RuntimeFinalLeaf");
        }
    }
    T_ASSERT(saw_runtime_expire_leaf); T_ASSERT(saw_runtime_final_leaf);
    bool damage_class_default_ok=SC2_MapCombatEffectGraph("$CEffectDamage",&graph_a,&graph_count);
    T_ASSERT(damage_class_default_ok);
    bool persist_weapon_ok=SC2_MapWeaponCombat("RuntimePersistUntilDestroyedWeapon",&combat);
    T_ASSERT(persist_weapon_ok);
    bool saw_persistent_tick=false;
    if (persist_weapon_ok && combat.effect_count) {
        T_ASSERT(combat.effects[0].channeled);
        T_ASSERT(combat.effects[0].persist_until_destroyed && combat.effects[0].persist_until_destroyed_present);
        T_EQ(combat.effects[0].period_count,0);
        T_EQ(combat.effects[0].periods_count,1);
        T_FEQ(combat.effects[0].periods[0],0.1f,0.001f);
        FOR_LOOP(i,combat.effects[0].link_count) if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_PERIODIC) {
            saw_persistent_tick=!strcmp(combat.effects[0].links[i].id,"RuntimeHit");
            T_FEQ(combat.effects[0].links[i].time,0.1f,0.001f);
        }
    }
    T_ASSERT(saw_persistent_tick);
    bool damage_root_ok=SC2_MapWeaponCombat("RuntimeDamageRootWeapon",&combat);
    T_ASSERT(damage_root_ok);
    if (damage_root_ok && combat.effect_count) {
        T_FEQ(combat.effects[0].damage.amount,6,0.001f);
        T_ASSERT(combat.effects[0].damage.armor_reduction_present);
        T_FEQ(combat.effects[0].damage.armor_reduction,1,0.001f);
        T_ASSERT(combat.effects[0].damage.attribute_bonus_mask&(1u<<(SC2_TARGET_ARMORED-7)));
        T_FEQ(combat.effects[0].damage.attribute_bonus[SC2_TARGET_ARMORED-7],4,0.001f);
    }
    T_ASSERT(SC2_MapWeaponCombat("RuntimeNoArmorWeapon",&combat));
    T_ASSERT(combat.effects[0].damage.catalog_resolved);
    T_ASSERT(!combat.effects[0].damage.armor_reduction_present);
    T_FEQ(combat.effects[0].damage.armor_reduction,0,0.001f);
    bool damage_layer_ok=SC2_MapWeaponCombat("RuntimeDamageWeapon",&combat);
    T_ASSERT(damage_layer_ok);
    if (damage_layer_ok && combat.effect_count) {
        T_EQ(combat.effect_count,1);
        T_FEQ(combat.effects[0].damage.amount,8,0.001f);
        T_ASSERT(combat.effects[0].damage.armor_reduction_present);
        T_FEQ(combat.effects[0].damage.armor_reduction,0.334f,0.001f);
        T_ASSERT(combat.effects[0].damage.attribute_bonus_mask&(1u<<(SC2_TARGET_ARMORED-7)));
        T_ASSERT(combat.effects[0].damage.attribute_bonus_mask&(1u<<(SC2_TARGET_LIGHT-7)));
        T_FEQ(combat.effects[0].damage.attribute_bonus[SC2_TARGET_ARMORED-7],4,0.001f);
        T_FEQ(combat.effects[0].damage.attribute_bonus[SC2_TARGET_LIGHT-7],2,0.001f);
    }
    bool damage_zero_ok=SC2_MapWeaponCombat("RuntimeDamageZeroWeapon",&combat);
    T_ASSERT(damage_zero_ok);
    if (damage_zero_ok && combat.effect_count) {
        T_ASSERT(combat.effects[0].damage.armor_reduction_present);
        T_FEQ(combat.effects[0].damage.armor_reduction,0,0.001f);
        T_ASSERT(combat.effects[0].damage.attribute_bonus_mask&(1u<<(SC2_TARGET_ARMORED-7)));
        T_FEQ(combat.effects[0].damage.attribute_bonus[SC2_TARGET_ARMORED-7],0,0.001f);
        T_FEQ(combat.effects[0].damage.attribute_bonus[SC2_TARGET_LIGHT-7],2,0.001f);
    }
    T_ASSERT(SC2_MapWeaponCombat("RuntimeTimedBurstWeapon",&combat));
    T_EQ(combat.effects[0].period_count,2); T_EQ(combat.effects[0].periods_count,2);
    T_FEQ(combat.effects[0].initial_delay,0.1f,0.001f); T_FEQ(combat.effects[0].periods[0],0.2f,0.001f); T_FEQ(combat.effects[0].periods[1],0.3f,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeZeroInitialBurstWeapon",&combat));
    T_FEQ(combat.effects[0].initial_delay,0.2f,0.001f); T_FEQ(combat.effects[0].periods[0],0,0.001f); T_FEQ(combat.effects[0].periods[1],0.3f,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeLongBurstWeapon",&combat));
    T_EQ(combat.effects[0].period_count,10); T_EQ(combat.effects[0].periods_count,10); T_FEQ(combat.effects[0].periods[9],0.9f,0.001f);
    T_FEQ(combat.effects[0].periodic_offsets[9][1],-9,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeMagazineWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_USE_MAGAZINE);
    T_EQ(combat.effects[0].link_count,2);
    bool saw_magazine_target=false,saw_magazine_effect=false;
    FOR_LOOP(i,combat.effects[0].link_count) {
        if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_TARGET_LOCATION) { saw_magazine_target=true; T_EQ(combat.effects[0].links[i].flags,SC2_COMBAT_LOCATION_TARGET_POINT); T_STREQ(combat.effects[0].links[i].id,"RuntimeBranches"); }
        if (combat.effects[0].links[i].role==SC2_COMBAT_LINK_AMMO_EFFECT) { saw_magazine_effect=true; T_STREQ(combat.effects[0].links[i].id,"RuntimeHit"); }
    }
    T_ASSERT(saw_magazine_target); T_ASSERT(saw_magazine_effect);
    sc2UnitMagazine_t magazine={0};
    T_EQ(SC2_MapUnitMagazines("RuntimeMagazineOwner",NULL,0),1);
    T_EQ(SC2_MapUnitMagazines("RuntimeMagazineOwner",&magazine,1),1);
    sc2TechRequirement_t const *magazine_req=SC2_MapTechRequirement("RuntimeMagazineRequirement",SC2_TECH_REQ_USE);
    sc2TechReqNode_t const *magazine_root=magazine_req ? SC2_MapTechRequirementNode(magazine_req->root_node) : NULL;
    T_ASSERT(magazine_root!=NULL); if (magazine_root) { T_EQ(magazine_root->kind,SC2_TECH_NODE_COMPARE); T_EQ(magazine_root->compare,SC2_TECH_COMPARE_LT); T_EQ(magazine_root->child_count,2); }
    sc2TechReqNode_t const *magazine_count=magazine_root ? SC2_MapTechRequirementChild(magazine_root,0) : NULL;
    sc2TechReqNode_t const *magazine_limit=magazine_root ? SC2_MapTechRequirementChild(magazine_root,1) : NULL;
    T_ASSERT(magazine_count!=NULL && magazine_count->kind==SC2_TECH_NODE_COUNT_UNIT);
    T_ASSERT(magazine_limit!=NULL && magazine_limit->kind==SC2_TECH_NODE_LITERAL && magazine_limit->has_value);
    sc2TechRequirement_t const *equal_req=SC2_MapTechRequirement("RuntimeMagazineEqualRequirement",SC2_TECH_REQ_USE);
    sc2TechReqNode_t const *equal_root=equal_req ? SC2_MapTechRequirementNode(equal_req->root_node) : NULL;
    T_ASSERT(equal_root!=NULL); if (equal_root) T_EQ(equal_root->compare,SC2_TECH_COMPARE_EQ);
    T_STREQ(SC2_MapAbilityClass("RuntimeAttackAbility"),"CAbilAttack");
    T_STREQ(SC2_MapAbilityClass("RuntimeAlternateAttack"),"CAbilAttack");
    T_ASSERT(SC2_MapUnitTypeAliasMatches("RuntimeSelectAliasChild","RuntimeSelectAliasTarget"));
    T_ASSERT(!SC2_MapUnitTypeAliasMatches("RuntimeSelectAliasChild","RuntimeUnrelatedAlias"));
    T_ASSERT(SC2_MapUnitTypeAliasMatches("RuntimeAliasChangeling","Changeling"));
    sc2AbilityBehavior_t behavior_ability={0};
    T_ASSERT(SC2_MapAbilityBehavior("RuntimeToggleAbility",&behavior_ability));
    T_ASSERT(behavior_ability.toggle_present && behavior_ability.toggle);
    T_EQ(behavior_ability.behavior_count,1); T_STREQ(behavior_ability.behaviors[0],"RuntimePassiveBehavior");
    T_FEQ(behavior_ability.energy_cost,25,0.001f); T_ASSERT(behavior_ability.energy_cost_present);
    T_EQ(behavior_ability.on_requirement_count,1); T_STREQ(behavior_ability.on_requirements[0],"RuntimeAbilityRequirement");
    T_EQ(behavior_ability.off_requirement_count,0);
    sc2UnitBehaviorRuntime_t const *cloak_behavior=SC2_MapBehaviorRuntime("RuntimeCloakDrain");
    T_ASSERT(cloak_behavior!=NULL);
    if (cloak_behavior) { T_ASSERT(cloak_behavior->state_flags&SC2_BEHAVIOR_STATE_CLOAK); T_ASSERT(cloak_behavior->energy_rate_present); T_FEQ(cloak_behavior->energy_rate,-1.25f,0.001f); }
    T_STREQ(magazine.ability,"RuntimeHangar"); T_STREQ(magazine.ammo_unit,"RuntimeAmmo");
    T_EQ(magazine.count_start,3); T_EQ(magazine.count_max,8); T_FEQ(magazine.build_time,7.5f,0.001f); T_ASSERT(magazine.external);
    T_ASSERT(magazine.auto_build); T_ASSERT(!magazine.auto_build_on); T_EQ(magazine.flags_present,15);
    T_EQ(magazine.requirement_count,1); T_STREQ(magazine.requirements[0],"RuntimeMagazineRequirement");
    T_STREQ(magazine.manage,"Recall"); T_STREQ(magazine.death_effect,"RuntimeHit"); T_STREQ(magazine.release_effect,"RuntimeFilteredHit");
    T_STREQ(magazine.charge_ability,"RuntimeMagazineWeapon"); T_EQ(magazine.charge_location,SC2_MAGAZINE_LOCATION_UNIT); T_ASSERT(magazine.leash_retarget);
    sc2UnitMagazine_t no_cap_magazine={0};
    T_EQ(SC2_MapUnitMagazines("RuntimeMagazineNoCapOwner",&no_cap_magazine,1),1);
    T_EQ(no_cap_magazine.count_max,0);
    sc2UnitWeapon_t weapons[SC2_UNIT_WEAPONS];
    T_EQ(SC2_MapUnitWeapons("SiegeTankSieged",weapons,SC2_UNIT_WEAPONS),1);
    T_STREQ(weapons[0].link,"CrucioShockCannon"); T_STREQ(weapons[0].turret,"SiegeTankSieged");
    T_EQ(SC2_MapUnitWeapons("TurretOverride",weapons,SC2_UNIT_WEAPONS),1);
    T_STREQ(weapons[0].link,"CrucioShockCannon"); T_STREQ(weapons[0].turret,"OtherTurret");
    T_EQ(SC2_MapUnitWeapons("TurretCleared",weapons,SC2_UNIT_WEAPONS),1); T_STREQ(weapons[0].turret,"");
    T_EQ(SC2_MapUnitWeapons("WeaponRemoved",weapons,SC2_UNIT_WEAPONS),0);
    T_EQ(SC2_MapUnitWeapons("RuntimeWeaponDisabled",weapons,SC2_UNIT_WEAPONS),1);
    T_ASSERT(weapons[0].catalog_disabled); T_ASSERT(!weapons[0].disabled);
    T_EQ(SC2_MapUnitWeapons("RuntimeCatalogWeaponDisabled",weapons,SC2_UNIT_WEAPONS),1);
    T_ASSERT(weapons[0].catalog_disabled); T_ASSERT(!weapons[0].disabled);
    sc2UnitBehaviorRuntime_t behavior={0};
    T_EQ(SC2_MapUnitBehaviorRuntime("RuntimeWeaponDisabled",&behavior,1),1);
    T_STREQ(behavior.link,"RuntimeAttackBehavior"); T_STREQ(behavior.periodic_effect,"RuntimeHit");
    T_STREQ(behavior.final_effect,"RuntimeFilteredHit"); T_FEQ(behavior.period,0.5f,0.001f); T_FEQ(behavior.duration,4,0.001f); T_ASSERT(behavior.hidden);
    T_EQ(behavior.validator_count,1); T_STREQ(behavior.validators[0],"RuntimeBehaviorValidator");
    T_EQ(behavior.validator_phase[0],SC2_BEHAVIOR_VALIDATOR_ACTIVE);
    T_ASSERT(behavior.validators_supported); T_EQ(behavior.predicates[0].kind,SC2_COMBAT_PREDICATE_FILTERS); T_EQ(behavior.predicates[0].scope,SC2_COMBAT_SCOPE_TARGET);
    T_EQ(behavior.requirement_count,1); T_STREQ(behavior.requirements[0],"RuntimeBehaviorRequirement");
    sc2UnitBehaviorRuntime_t const *passive=SC2_MapBehaviorRuntime("RuntimePassiveBehavior");
    T_ASSERT(passive!=NULL); if (passive) { T_EQ(passive->state_flags,SC2_BEHAVIOR_STATE_PASSIVE); T_ASSERT(passive->max_stack_count_present); T_EQ(passive->max_stack_count,1); }
    sc2UnitBehaviorRuntime_t const *stack_base=SC2_MapBehaviorRuntime("RuntimeStackBase");
    T_ASSERT(stack_base!=NULL); if (stack_base) { T_ASSERT(stack_base->max_stack_count_present); T_EQ(stack_base->max_stack_count,2); }
    sc2UnitBehaviorRuntime_t const *stacked=SC2_MapBehaviorRuntime("RuntimeStackedBehavior");
    T_ASSERT(stacked!=NULL); if (stacked) { T_ASSERT(stacked->max_stack_count_present); T_EQ(stacked->max_stack_count,3); }
    sc2UnitBehaviorRuntime_t const *self_filtered=SC2_MapBehaviorRuntime("RuntimeSelfFilteredBehavior");
    T_ASSERT(self_filtered!=NULL); if (self_filtered) { T_EQ(self_filtered->state_flags,SC2_BEHAVIOR_STATE_PASSIVE); T_ASSERT(self_filtered->validators_supported); T_EQ(self_filtered->predicates[0].required&(UINT64_C(1)<<SC2_TARGET_PASSIVE),UINT64_C(1)<<SC2_TARGET_PASSIVE); }
    sc2UnitBehaviorRuntime_t const *phased=SC2_MapBehaviorRuntime("RuntimePhasedBehavior");
    T_ASSERT(phased!=NULL); if (phased) {
        T_EQ(phased->validator_count,3);
        T_EQ(phased->validator_phase[0],SC2_BEHAVIOR_VALIDATOR_ACTIVE); T_STREQ(phased->validators[0],"RuntimeBehaviorValidator");
        T_EQ(phased->validator_phase[1],SC2_BEHAVIOR_VALIDATOR_APPLY); T_STREQ(phased->validators[1],"RuntimeRequirementValidator");
        T_EQ(phased->validator_phase[2],SC2_BEHAVIOR_VALIDATOR_REMOVE); T_STREQ(phased->validators[2],"RuntimeHasPassive");
        T_STREQ(phased->final_effect,"RuntimeSelfKill"); T_ASSERT(phased->validators_supported);
    }
    sc2UnitBehaviorRuntime_t const *disable_gate=SC2_MapBehaviorRuntime("RuntimeDisableGate");
    T_ASSERT(disable_gate!=NULL); if (disable_gate) {
        T_ASSERT(disable_gate->validators_supported);
        bool saw_disable=false;
        FOR_LOOP(i,disable_gate->validator_count) if (disable_gate->validator_phase[i]==SC2_BEHAVIOR_VALIDATOR_DISABLE) {
            saw_disable=true;
            uint8_t predicate_index=disable_gate->validator_predicate_index[i];
            T_ASSERT(predicate_index<disable_gate->predicate_count);
            if (predicate_index<disable_gate->predicate_count) {
                sc2CombatPredicate_t const *predicate=&disable_gate->predicates[predicate_index];
                T_EQ(predicate->kind,SC2_COMBAT_PREDICATE_VITAL);
                T_EQ(predicate->compare,SC2_COMPARE_LT);
                T_STREQ(predicate->reference,"Life");
                T_EQ(predicate->vital_value_type,SC2_COMBAT_VITAL_VALUE_FRACTION);
                T_FEQ(predicate->value,0.333f,0.001f);
            }
        }
        T_ASSERT(saw_disable);
    }
    sc2UnitBehaviorRuntime_t const *disable_observed=SC2_MapBehaviorRuntime("RuntimeDisableObservedGate");
    T_ASSERT(disable_observed!=NULL); if (disable_observed) {
        T_STREQ(disable_observed->periodic_effect,"RuntimeFinalLeaf");
        T_ASSERT(disable_observed->validators_supported);
        T_EQ(disable_observed->validator_count,1);
        T_EQ(disable_observed->validator_phase[0],SC2_BEHAVIOR_VALIDATOR_DISABLE);
    }
    sc2UnitBehaviorRuntime_t const *remove_final=SC2_MapBehaviorRuntime("RuntimeRemoveFinalBehavior");
    T_ASSERT(remove_final!=NULL); if (remove_final) T_STREQ(remove_final->final_effect,"RuntimeSelfKill");
    T_ASSERT(SC2_MapWeaponFields("RuntimePassiveFilterWeapon",&wp));
    T_ASSERT(wp.target_excluded&(UINT64_C(1)<<SC2_TARGET_PASSIVE));
    T_ASSERT(SC2_MapWeaponFields("RuntimeCatalogMarkerBase",&wp));
    T_ASSERT(wp.marker_present && wp.marker_link_present); T_STREQ(wp.marker_link,"Weapon/RuntimeCatalogMarker");
    T_ASSERT(wp.marker_match_mask&SC2_COMBAT_MARKER_MATCH_ID); T_ASSERT(wp.marker_match_flags&SC2_COMBAT_MARKER_MATCH_ID);
    T_ASSERT(wp.marker_match_mask&SC2_COMBAT_MARKER_MATCH_LINK); T_ASSERT(wp.marker_match_flags&SC2_COMBAT_MARKER_MATCH_LINK);
    T_ASSERT(SC2_MapWeaponFields("RuntimeCatalogMarkerOverride",&wp));
    T_ASSERT(wp.marker_present && wp.marker_link_present); T_STREQ(wp.marker_link,"Weapon/RuntimeCatalogMarkerOverride");
    T_ASSERT(wp.marker_match_mask&SC2_COMBAT_MARKER_MATCH_ID); T_ASSERT(!(wp.marker_match_flags&SC2_COMBAT_MARKER_MATCH_ID));
    T_ASSERT(wp.marker_match_flags&SC2_COMBAT_MARKER_MATCH_LINK);
    T_ASSERT(!SC2_MapWeaponFields("RuntimeCatalogMarkerInvalid",&wp));
    T_ASSERT(SC2_MapWeaponFields("RuntimeRequiresPassiveWeapon",&wp));
    T_ASSERT(wp.target_required&(UINT64_C(1)<<SC2_TARGET_PASSIVE));
    T_ASSERT(SC2_MapWeaponCombat("RuntimeSelfKillWeapon",&combat));
    T_EQ(combat.effects[0].impact_location,SC2_COMBAT_LOCATION_SOURCE_UNIT); T_ASSERT(combat.effects[0].damage.kill); T_ASSERT(combat.effects[0].damage.no_kill_credit);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeNoMarkersWeapon",&combat));
    T_EQ(combat.effect_count,1); T_EQ(combat.effects[0].predicate_count,1);
    T_EQ(combat.effects[0].predicates[0].kind,SC2_COMBAT_PREDICATE_MARKER_COUNT);
    T_EQ(combat.effects[0].predicates[0].compare,SC2_COMPARE_EQ);
    T_FEQ(combat.effects[0].predicates[0].value,0,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeCanSpendEnergyWeapon",&combat));
    T_EQ(combat.effects[0].predicate_count,1);
    T_EQ(combat.effects[0].predicates[0].kind,SC2_COMBAT_PREDICATE_BEHAVIOR_STATE);
    T_STREQ(combat.effects[0].predicates[0].reference,"SuppressEnergy");
    T_ASSERT(combat.effects[0].predicates[0].find_present); T_ASSERT(!combat.effects[0].predicates[0].find);
    sc2UnitBehaviorRuntime_t const *suppressed=SC2_MapBehaviorRuntime("RuntimeSuppressEnergyBehavior");
    T_ASSERT(suppressed!=NULL); if (suppressed) T_ASSERT(suppressed->state_flags&SC2_BEHAVIOR_STATE_SUPPRESS_ENERGY);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeWeaponRangeWeapon",&combat));
    int range_predicate=combat.effects[0].effect_predicate_index;
    T_ASSERT(range_predicate>=0 && range_predicate<combat.effects[0].predicate_count);
    if (range_predicate>=0 && range_predicate<combat.effects[0].predicate_count) {
        T_EQ(combat.effects[0].predicates[range_predicate].kind,SC2_COMBAT_PREDICATE_WEAPON_RANGE);
        T_EQ(combat.effects[0].predicates[range_predicate].scope,SC2_COMBAT_SCOPE_SOURCE);
        T_EQ(combat.effects[0].predicates[range_predicate].other_scope,SC2_COMBAT_SCOPE_TARGET);
    }
    T_ASSERT(SC2_MapWeaponCombat("RuntimeDestroyPersistentWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_DESTROY_PERSISTENT);
    T_STREQ(combat.effects[0].destroy_effect,"RuntimeTemplate");
    T_EQ(combat.effects[0].destroy_count,1u); T_EQ(combat.effects[0].destroy_owner_scope,SC2_COMBAT_SCOPE_SOURCE);
    T_EQ(combat.effects[0].destroy_location,SC2_COMBAT_LOCATION_SOURCE_POINT);
    T_ASSERT(SC2_MapWeaponCombat("RuntimePartialAreaOverlayWeapon",&combat));
    bool partial_area=false;
    FOR_LOOP(i,combat.effect_count) if (!strcmp(combat.effects[i].id,"RuntimePartialAreaOverlay"))
        FOR_LOOP(j,combat.effects[i].link_count) if (combat.effects[i].links[j].role==SC2_COMBAT_LINK_AREA) {
            partial_area=true; T_STREQ(combat.effects[i].links[j].id,"RuntimeHit"); T_FEQ(combat.effects[i].links[j].radius,0.5f,0.001f);
        }
    T_ASSERT(partial_area);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeReleaseMagazineWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_RELEASE_MAGAZINE); T_EQ(combat.effects[0].behavior_scope,SC2_COMBAT_SCOPE_SOURCE);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeDefaultRemoveWeapon",&combat));
    T_EQ(combat.effects[0].kind,SC2_COMBAT_REMOVE_BEHAVIOR); T_STREQ(combat.effects[0].behavior_id,"RuntimeDefaultRemove"); T_EQ(combat.effects[0].behavior_scope,SC2_COMBAT_SCOPE_TARGET);
    T_ASSERT(SC2_MapWeaponFields("RuntimeExplicitEmptyWeapon",&wp)); T_ASSERT(wp.effect_authored); T_STREQ(wp.effect,"");
    T_ASSERT(SC2_MapWeaponCombat("RuntimeExplicitEmptyWeapon",&combat)); T_EQ(combat.effect_count,0);
    T_ASSERT(SC2_MapWeaponFields("RuntimeContinuousWeapon",&wp)); T_ASSERT(wp.continuous_scan); T_FEQ(wp.period,0,0.001f);
    T_ASSERT(SC2_MapWeaponCombat("RuntimeContinuousWeapon",&combat)); T_ASSERT(combat.weapon.continuous_scan); T_EQ(combat.effect_count,1);
    T_EQ(behavior.weapon_enable_count,1); T_STREQ(behavior.weapon_enable[0],"RuntimeSwitchWeapon");
    T_EQ(behavior.weapon_disable_count,1); T_STREQ(behavior.weapon_disable[0],"RuntimeDisabledWeapon");
    sc2UnitBehaviorRuntime_t const *behavior_view=SC2_MapBehaviorRuntime("RuntimeAttackBehavior");
    T_ASSERT(behavior_view!=NULL); T_ASSERT(behavior_view==SC2_MapBehaviorRuntime("RuntimeAttackBehavior"));
    T_ASSERT(SC2_MapWeaponDefinitionExists("RuntimeSwitchWeapon"));
    T_ASSERT(!SC2_MapWeaponDefinitionExists("RuntimeNoSuchWeapon"));
    T_STREQ(SC2_MapCatalogProfile(),"liberty");
    T_STREQ(SC2_MapCatalogRoot(0),"Mods/Core.SC2Mod/Base.SC2Data");
    T_STREQ(SC2_MapCatalogRoot(1),"Mods/Liberty.SC2Mod/Base.SC2Data");
    T_STREQ(SC2_MapCatalogRoot(2),"Mods/LibertyMulti.SC2Mod/Base.SC2Data");
    T_STREQ(SC2_MapCatalogRoot(3),"Campaigns/LibertyStory.SC2Campaign/Base.SC2Data");
    sc2MapHost_t profile_host={.cvar_string=test_catalog_profile_after_load}; SC2_MapSetHost(&profile_host);
    T_STREQ(SC2_MapCatalogProfile(),"liberty");
    T_STREQ(SC2_MapCatalogRoot(4),"Campaigns/Liberty.SC2Campaign/Base.SC2Data");
    T_ASSERT(SC2_MapCatalogRoot(5)==NULL);
    SC2_MapShutdown();
    float empty_damage_minimum=0;
    T_ASSERT(SC2_MapDamageMinimum(&empty_damage_minimum)); T_FEQ(empty_damage_minimum,0.5f,0.001f);
}

TEST(sc2_map, cliff_level_lookup_uses_authored_layer) {
    setup_sc2_tests(); use_sc2_fs_host();
    SC2_MapShutdown();
    int32_t level=-1;
    T_ASSERT(!SC2_MapCliffLevelAtPoint(0,0,&level));
    T_ASSERT(SC2_MapLoad("Maps\\Test\\Tiny.SC2Map"));
    sc2Map_t *map=SC2_MapCurrent();
    size_t bytes=sizeof(sc2MapSyncCliffLevel_t)+4*sizeof(uint16_t);
    sc2MapSyncCliffLevel_t *grid=MemAlloc(bytes);
    T_ASSERT(grid!=NULL);
    if (!grid) { SC2_MapShutdown(); return; }
    if (map->t3SyncCliffLevel) MemFree(map->t3SyncCliffLevel);
    memset(grid,0,bytes); grid->width=2; grid->height=2;
    grid->data[0]=1; grid->data[1]=64; grid->data[2]=130; grid->data[3]=3;
    map->t3SyncCliffLevel=grid;
    T_ASSERT(SC2_MapCliffLevelAtPoint(1,0,&level)); T_EQ(level,1);
    T_ASSERT(SC2_MapCliffLevelAtPoint(0,1,&level)); T_EQ(level,2);
    T_ASSERT(!SC2_MapCliffLevelAtPoint(2,0,&level));
    SC2_MapShutdown();
}

TEST(sc2_map, unit_test_flags_inherit_and_clear_catalog_bits) {
    setup_sc2_tests();
    use_sc2_fs_host();
    T_ASSERT(SC2_MapLoad("Maps\\Test\\Tiny.SC2Map"));
    if (!SC2_MapCurrent()) return;

    T_ASSERT(SC2_MapUnitTestFlag("UnitTestFlagDefault", 2));
    T_ASSERT(!SC2_MapUnitTestFlag("UnknownUnitType", 2));
    T_ASSERT(SC2_MapUnitTestFlag("UnitTestFlagBase", 96));
    T_ASSERT(SC2_MapUnitTestFlag("UnitTestFlagChild", 55));
    T_ASSERT(SC2_MapUnitTestFlag("UnitTestFlagChild", 2));
    T_ASSERT(!SC2_MapUnitTestFlag("UnitTestFlagChild", 96));
    T_ASSERT(SC2_MapUnitTestAttribute("UnitTestFlagChild", 9));
    T_ASSERT(!SC2_MapUnitTestFlag("UnitTestFlagChild", 97));
    T_ASSERT(!SC2_MapUnitTestAttribute("UnitTestFlagChild", 13));
    SC2_MapShutdown();
}

TEST(sc2_map, burrow_state_flags) {
    sc2UnitState_t u = {0};
    u.vitals[0].value = 100; u.vitals[0].max_value = 100;
    T_ASSERT(!SC2_UnitIsBurrowed(&u));
    u.states |= (1u<<SC2_UNIT_BURROWED)|(1u<<SC2_UNIT_HIDDEN)|(1u<<SC2_UNIT_MOVE_SUPPRESSED);
    T_ASSERT(SC2_UnitIsBurrowed(&u));
    T_ASSERT(u.states & (1u<<SC2_UNIT_HIDDEN));
    T_ASSERT(u.states & (1u<<SC2_UNIT_MOVE_SUPPRESSED));
    u.states &= ~((1u<<SC2_UNIT_BURROWED)|(1u<<SC2_UNIT_HIDDEN)|(1u<<SC2_UNIT_MOVE_SUPPRESSED));
    T_ASSERT(!SC2_UnitIsBurrowed(&u));
    T_ASSERT(!(u.states & (1u<<SC2_UNIT_HIDDEN)));
}

TEST(sc2_map, turret_pivot_and_snapshot_transport) {
    m3Bone_t bones[]={ {.name="Bone_Turret_Base",.nameNum=17}, {.name="Ref_TurretZ",.nameNum=12} };
    m3Model_t model={.bones=bones,.bonesNum=2};
    T_EQ(M3_FindTurretBone(&model),1);
    model.bonesNum=1; T_EQ(M3_FindTurretBone(&model),-1);
    mat4_t bone; Matrix4_identity(&bone);
    bone.v[12]=2; bone.v[13]=3; bone.v[14]=4;
    M3_RotateTurret(&bone,(float)M_PI/2);
    T_FEQ(bone.v[12],2,0.0001f); T_FEQ(bone.v[13],3,0.0001f); T_FEQ(bone.v[14],4,0.0001f);
    vec3_t point=Matrix4_multiply_vector3(&bone,&(vec3_t){1,0,0});
    T_FEQ(point.x,2,0.0001f); T_FEQ(point.y,4,0.0001f);
    M3_RotateTurret(&bone,-(float)M_PI/2);
    point=Matrix4_multiply_vector3(&bone,&(vec3_t){1,0,0});
    T_FEQ(point.x,3,0.0001f); T_FEQ(point.y,3,0.0001f);
    float angles[]={0,1.75f,-1.25f,6.28f};
    for (int i=0;i<4;i++) {
        uint8_t bytes[256]; sizeBuf_t msg; SZ_Init(&msg,bytes,sizeof(bytes));
        entityState_t from={0},to={.number=1,.model=1,.hover_value=SC2_PackTurretAngle(angles[i])},out={0};
        MSG_WriteDeltaEntity(&msg,&from,&to,true);
        uint32_t bits=0; int number=MSG_ReadEntityBits(&msg,&bits);
        MSG_ReadDeltaEntity(&msg,&out,number,bits);
        T_EQ(out.hover_value,to.hover_value);
        T_FEQ(sinf(SC2_UnpackTurretAngle(out.hover_value)),sinf(angles[i]),0.0002f);
    }
}

static sc2TechReqNode_t const *sc2_test_find_alias_node(sc2TechReqNode_t const *node,uint32_t depth) {
    if (!node || depth>=32) return NULL;
    if (node->alias_count) return node;
    for (uint32_t i=0;i<node->child_count;i++) {
        sc2TechReqNode_t const *found=sc2_test_find_alias_node(SC2_MapTechRequirementChild(node,i),depth+1);
        if (found) return found;
    }
    return NULL;
}

TEST(sc2_map, retail_catalog_action_probe) {
    static struct { char const *family,*race,*producer,*output,*upgrade; sc2TechActionKind_t kind; } const cases[]={
        {"Build","Terran","SCV","Barracks","",SC2_TECH_ACTION_BUILD},
        {"Build","Protoss","Probe","Pylon","",SC2_TECH_ACTION_BUILD},
        {"Build","Zerg","Drone","SpawningPool","",SC2_TECH_ACTION_BUILD},
        {"Train","Terran","Barracks","Marine","",SC2_TECH_ACTION_TRAIN},
        {"Train","Protoss","Gateway","Zealot","",SC2_TECH_ACTION_TRAIN},
        {"Train","Zerg","Larva","Zergling","",SC2_TECH_ACTION_TRAIN},
        {"Research","Terran","EngineeringBay","","TerranInfantryWeaponsLevel1",SC2_TECH_ACTION_RESEARCH},
        {"Research","Protoss","Forge","","ProtossGroundWeaponsLevel1",SC2_TECH_ACTION_RESEARCH},
        {"Research","Zerg","EvolutionChamber","","ZergMeleeWeaponsLevel1",SC2_TECH_ACTION_RESEARCH},
        {"Morph","Terran","SiegeTank","SiegeTankSieged","",SC2_TECH_ACTION_MORPH},
        {"Morph","Protoss","WarpPrism","WarpPrismPhasing","",SC2_TECH_ACTION_MORPH},
        {"Morph","Zerg","Zergling","Baneling","",SC2_TECH_ACTION_MORPH},
        {"Harvest","Terran","SCV","","",SC2_TECH_ACTION_HARVEST},
        {"Harvest","Protoss","Probe","","",SC2_TECH_ACTION_HARVEST},
        {"Harvest","Zerg","Drone","","",SC2_TECH_ACTION_HARVEST},
        {"GasBuild","Terran","SCV","Refinery","",SC2_TECH_ACTION_BUILD},
        {"GasBuild","Protoss","Probe","Assimilator","",SC2_TECH_ACTION_BUILD},
        {"GasBuild","Zerg","Drone","Extractor","",SC2_TECH_ACTION_BUILD},
    };
    static float const expected[18][4]={
        {150,0,0,65},{100,0,0,25},{200,0,0,65},{50,0,1,25},{100,0,2,38},{50,0,1,24},
        {100,100,0,160},{100,100,0,160},{100,100,0,160},{0,0,0,4.0417f},{0,0,0,1.5f},{25,25,0,20},
        {0,0,0,0},{0,0,0,0},{0,0,0,0},{75,0,0,30},{75,0,0,30},{25,0,0,30}
    };
    static uint32_t const expected_outputs[18]={1,1,1,1,1,2,0,0,0,1,1,1,0,0,0,1,1,1};
    static uint32_t const expected_quantity[18]={1,1,1,1,1,2,0,0,0,1,1,1,0,0,0,1,1,1};
    static uint32_t const expected_queue[18]={0,0,0,5,5,1,5,5,5,0,0,0,0,0,0,0,0,0};
    cstring_t data_root=getenv("SC2_TEST_DATA_ROOT"),path=getenv("SC2_TEST_ACTION_TSV");
    if (!data_root || !*data_root) return;
    T_ASSERT(path && *path);
    if (!path || !*path) return;
    setup_sc2_tests(); use_sc2_fs_host();
    T_ASSERT(SC2_MapLoad("Maps/TerranTest.SC2Components"));
    FILE *out=fopen(path,"w"); T_ASSERT(out!=NULL); if (!out) { SC2_MapShutdown(); return; }
    fputs("family\trace\tproducer\tkind\tability\tslot\tcommand_index\tindex_known\tbutton\tbutton_state\tuse\tshow\toutputs\toutput_count\tquantity\tminerals\tvespene\tsupply_required\tsupply_provided\tduration\tqueue_capacity\tcost_source\tpeon_maintained\tpeon_hide\tpeon_kill_finish\tkill_on_cancel\tkill_on_finish\treq_unresolved\toutputs_unresolved\n",out);
    uint32_t unresolved=0;
    for (uint32_t c=0;c<sizeof(cases)/sizeof(cases[0]);c++) {
        sc2TechAction_t const *found=NULL;
        for (uint32_t a=0;a<SC2_MapTechActionCount(cases[c].producer);a++) {
            sc2TechAction_t const *action=SC2_MapTechAction(cases[c].producer,a);
            if (!action || action->kind!=cases[c].kind) continue;
            if (cases[c].kind==SC2_TECH_ACTION_HARVEST && strcasecmp(action->command_slot,"Gather")) continue;
            bool output_match=!cases[c].output[0],upgrade_match=!cases[c].upgrade[0];
            for (uint32_t o=0;o<action->output_count;o++) {
                sc2TechOutput_t const *output=SC2_MapTechActionOutput(action,o);
                if (output && !strcasecmp(output->unit_id,cases[c].output)) output_match=true;
            }
            if (cases[c].upgrade[0] && (action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) &&
                !strcasecmp(action->upgrade_id,cases[c].upgrade)) upgrade_match=true;
            if (output_match && upgrade_match) { found=action; break; }
        }
        T_ASSERT(found!=NULL);
        if (!found) {
            unresolved++;
            fprintf(out,"%s\t%s\t%s\t%u\tUNRESOLVED\n",cases[c].family,cases[c].race,cases[c].producer,(uint32_t)cases[c].kind);
            for (uint32_t a=0;a<SC2_MapTechActionCount(cases[c].producer);a++) {
                sc2TechAction_t const *candidate=SC2_MapTechAction(cases[c].producer,a);
                fprintf(out,"#candidate\t%s\t%s\t%u\t%u\t%s\n",candidate->ability_id,candidate->command_slot,
                    (uint32_t)candidate->kind,candidate->output_count,candidate->upgrade_id);
            }
            continue;
        }
        T_FEQ(found->mineral_cost,expected[c][0],0.001f);
        T_FEQ(found->vespene_cost,expected[c][1],0.001f);
        T_FEQ(found->supply_required,expected[c][2],0.001f);
        T_FEQ(found->duration,expected[c][3],0.002f);
        T_EQ(found->output_count,expected_outputs[c]);
        if (c==0 && found->use_requirement_id[0]) {
            sc2TechRequirement_t const *requirement=SC2_MapTechRequirement(found->use_requirement_id,SC2_TECH_REQ_USE);
            sc2TechReqNode_t const *alias_node=requirement ? sc2_test_find_alias_node(SC2_MapTechRequirementNode(requirement->root_node),0) : NULL;
            bool base=false,lowered=false,dropped=false;
            T_ASSERT(alias_node); if (alias_node) {
                T_STREQ(alias_node->link,"Alias_SupplyDepot");
                T_EQ(alias_node->alias_count,3);
                for (uint32_t i=0;i<alias_node->alias_count;i++) {
                    sc2TechAlias_t const *alias=SC2_MapTechRequirementAlias(alias_node,i);
                    if (!alias) continue;
                    if (!strcasecmp(alias->unit_id,"SupplyDepot")) base=true;
                    if (!strcasecmp(alias->unit_id,"SupplyDepotLowered")) lowered=true;
                    if (!strcasecmp(alias->unit_id,"SupplyDepotDrop")) dropped=true;
                }
            }
            T_ASSERT(base && lowered && dropped);
        }
        T_EQ(found->quantity,expected_quantity[c]);
        if (expected_queue[c]) { T_ASSERT(found->value_mask&SC2_TECH_VALUE_QUEUE_CAPACITY); T_EQ(found->queue_capacity,expected_queue[c]); }
        else T_ASSERT(!(found->value_mask&SC2_TECH_VALUE_QUEUE_CAPACITY));
        if (c==0 || c==2 || c==15 || c==17) T_ASSERT(found->value_mask&SC2_TECH_VALUE_PEON_MAINTAINED);
        if (c==2 || c==17) { T_ASSERT(found->peon_hide); T_ASSERT(found->peon_kill_finish); }
        if (c==5) { T_ASSERT(found->kill_on_cancel); T_ASSERT(found->kill_on_finish); }
        if (c==11) T_ASSERT(found->kill_on_finish);
        char outputs[256]="";
        for (uint32_t o=0;o<found->output_count;o++) {
            sc2TechOutput_t const *output=SC2_MapTechActionOutput(found,o);
            if (output && output->unit_id[0]) {
                size_t used=strlen(outputs);
                snprintf(outputs+used,sizeof(outputs)-used,"%s%s",used?";":"",output->unit_id);
            }
        }
        fprintf(out,"%s\t%s\t%s\t%u\t%s\t%s\t%d\t%u\t%s\t%u\t%s\t%s\t%s\t%u\t%u\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n",
            cases[c].family,cases[c].race,cases[c].producer,(uint32_t)found->kind,found->ability_id,found->command_slot,
            found->command_index,(found->value_mask&SC2_TECH_VALUE_COMMAND_INDEX)!=0,found->button_id,(uint32_t)found->button_state,
            found->use_requirement_id,found->show_requirement_id,outputs,found->output_count,found->quantity,
            found->mineral_cost,found->vespene_cost,found->supply_required,found->supply_provided,found->duration,found->queue_capacity,
            (uint32_t)found->cost_source,found->peon_maintained,found->peon_hide,found->peon_kill_finish,
            found->kill_on_cancel,found->kill_on_finish,found->requirements_unresolved,found->outputs_unresolved);
    }
    fprintf(out,"# unresolved_rows=%u\n",unresolved);
    T_ASSERT(fclose(out)==0);
    SC2_MapShutdown();
}
