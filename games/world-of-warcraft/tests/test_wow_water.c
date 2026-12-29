#include "shared/test.h"
#include "common/common.h"
#include "common/wow_liquid.h"
#include "common/wow_chunks.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Returned by the test_wow_game.c Game_ReadFile mock for the water map ADT. */
handle_t Wow_WaterTestReadFile(cstring_t path, uint32_t *size);
void Wow_TestInitializeGame(void);

#define WATER_TEST_MAP "World/Maps/WaterTest/WaterTest.wdt"
#define WATER_TEST_ADT "World/Maps/WaterTest/WaterTest_32_32.adt"
#define WATER_TEST_UNIT (533.333313f / 128.0f)

static void Wow_WaterTestPut32(uint8_t *dst, uint32_t value) {
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
    dst[2] = (uint8_t)(value >> 16);
    dst[3] = (uint8_t)(value >> 24);
}

static void Wow_WaterTestPutFloat(uint8_t *dst, float value) {
    memcpy(dst, &value, sizeof(value));
}

static bool Wow_WaterTestPathEq(cstring_t a, cstring_t b) {
    return a && b && !strcmp(a, b);
}

static handle_t Wow_WaterTestBuildAdt(uint32_t *size, bool with_water) {
    enum {
        MCNK_HEADER_SIZE = 0x80,
        MCVT_COUNT = 145,
        MCVT_SIZE = MCVT_COUNT * 4,
        MCLQ_SIZE = 720,
    };
    uint32_t const mcnk_size = MCNK_HEADER_SIZE + 8 + MCVT_SIZE + (with_water ? 8 + MCLQ_SIZE : 0);
    uint32_t const adt_size = 8 + mcnk_size;
    uint8_t *adt = calloc(1, adt_size);
    uint8_t *mcnk, *mcvt, *mclq;
    if (!adt) return NULL;
    uint32_t mcnk_id = ID_KNCM;
    memcpy(adt, &mcnk_id, 4);
    Wow_WaterTestPut32(adt + 4, mcnk_size);
    mcnk = adt + 8;
    Wow_WaterTestPut32(mcnk + 4, 0); /* index_x */
    Wow_WaterTestPut32(mcnk + 8, 0); /* index_y */
    Wow_WaterTestPut32(mcnk + 0x34, 1); /* area_id */
    Wow_WaterTestPutFloat(mcnk + 0x68, 1.0f);
    Wow_WaterTestPutFloat(mcnk + 0x6c, 1.0f);
    Wow_WaterTestPutFloat(mcnk + 0x70, 0.0f);

    mcvt = mcnk + MCNK_HEADER_SIZE;
    uint32_t mcvt_id = ID_TVCM;
    memcpy(mcvt, &mcvt_id, 4);
    Wow_WaterTestPut32(mcvt + 4, MCVT_SIZE);
    /* Flat terrain at z=0. */

    if (with_water) {
        uint32_t mclq_offset = (uint32_t)(mcnk - adt) + MCNK_HEADER_SIZE + 8 + MCVT_SIZE;
        mclq = mcvt + 8 + MCVT_SIZE;
        mcnk[0] = 0x04; /* HasMCLQ */
        Wow_WaterTestPut32(mcnk + 0x60, mclq_offset);
        Wow_WaterTestPut32(mcnk + 0x64, 8 + MCLQ_SIZE);
        uint32_t mclq_id = ID_QLCM;
        memcpy(mclq, &mclq_id, 4);
        Wow_WaterTestPut32(mclq + 4, MCLQ_SIZE);
        /* 81 records: four opaque bytes followed by absolute surface height. */
        uint32_t grid = 16; /* subchunk header + MCLQ min/max floats */
        for (uint32_t y = 0; y < 9; ++y) {
            for (uint32_t x = 0; x < 9; ++x) {
                uint32_t record = grid + (y * 9 + x) * 8;
                Wow_WaterTestPutFloat(mclq + record + 4, 0.0f);
            }
        }
        /* In cell (2,2), only bottom-right is elevated. The 00-to-11 split
         * yields 2.4 at local row=.4, col=.3; the other diagonal yields 0. */
        Wow_WaterTestPutFloat(mclq + grid + (3 * 9 + 3) * 8 + 4, 8.0f);
        /* Cell (4,4) is visible but fully below terrain, testing max(ground, water). */
        Wow_WaterTestPutFloat(mclq + grid + (4 * 9 + 4) * 8 + 4, -8.0f);
        Wow_WaterTestPutFloat(mclq + grid + (4 * 9 + 5) * 8 + 4, -8.0f);
        Wow_WaterTestPutFloat(mclq + grid + (5 * 9 + 4) * 8 + 4, -8.0f);
        Wow_WaterTestPutFloat(mclq + grid + (5 * 9 + 5) * 8 + 4, -8.0f);
        uint8_t *flags = mclq + grid + 81 * 8;
        memset(flags, 0x0f, 64); /* all dry */
        flags[2 * 8 + 2] = 0x04;
        flags[4 * 8 + 4] = 0x04;
    }
    *size = adt_size;
    return adt;
}

handle_t Wow_WaterTestReadFile(cstring_t path, uint32_t *size) {
    if (Wow_WaterTestPathEq(path, WATER_TEST_ADT))
        return Wow_WaterTestBuildAdt(size, true);
    if (Wow_WaterTestPathEq(path, "World/Maps/EmptyTest/EmptyTest_32_32.adt"))
        return Wow_WaterTestBuildAdt(size, false);
    return NULL;
}

static void Wow_WaterTestYield(void) {}

static void Wow_WaterTestLoad(void) {
    Wow_TestInitializeGame();
    CM_LoadMapFormat(WATER_TEST_MAP, Wow_WaterTestYield);
}

TEST(wow_water, classic_mclq_uses_the_authored_diagonal_split) {
    Wow_WaterTestLoad();
    float const sx = 1.0f - (2.4f * WATER_TEST_UNIT);
    float const sy = 1.0f - (2.3f * WATER_TEST_UNIT);
    T_FEQ(CM_GetHeightAtPoint(sx, sy), 0.0f, 0.001f);
    T_FEQ(CM_GetWaterHeightAtPoint(sx, sy), 2.4f, 0.01f);
}

TEST(wow_water, dry_cells_fall_back_to_terrain_and_water_never_lowers_ground) {
    Wow_WaterTestLoad();
    float const dry_x = 1.0f - (3.5f * WATER_TEST_UNIT);
    float const dry_y = 1.0f - (3.5f * WATER_TEST_UNIT);
    float const low_x = 1.0f - (4.5f * WATER_TEST_UNIT);
    float const low_y = 1.0f - (4.5f * WATER_TEST_UNIT);
    T_FEQ(CM_GetWaterHeightAtPoint(dry_x, dry_y), 0.0f, 0.001f);
    T_FEQ(CM_GetWaterHeightAtPoint(low_x, low_y), 0.0f, 0.001f);
}

TEST(wow_water, changing_maps_drops_cached_liquid_layers) {
    Wow_WaterTestLoad();
    float const sx = 1.0f - (2.4f * WATER_TEST_UNIT);
    float const sy = 1.0f - (2.3f * WATER_TEST_UNIT);
    T_FEQ(CM_GetWaterHeightAtPoint(sx, sy), 2.4f, 0.01f);
    CM_LoadMapFormat("World/Maps/EmptyTest/EmptyTest.wdt", Wow_WaterTestYield);
    T_FEQ(CM_GetWaterHeightAtPoint(sx, sy), 0.0f, 0.001f);
}
