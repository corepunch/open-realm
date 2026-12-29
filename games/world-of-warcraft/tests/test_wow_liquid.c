#include "test.h"
#include "common/wow_liquid.h"
#include "common/wow_chunks.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Exercise the disk parser and DBC lookup with unaligned, non-stock rows. */
typedef struct {
    uint32_t count, index;
    wowLiquid_t layer;
} liquidResult_t;

static uint32_t type_reads;

static void *read_types(cstring_t path, uint32_t *size) {
    uint32_t rows[] = {ID_WDBC, 3, 4, 16, 0, 27, 0, 0, 0, 42, 0, 0, 1, 55, 0, 0, 2};
    T_STREQ(path, "DBFilesClient\\LiquidType.dbc");
    type_reads++;
    *size = sizeof(rows);
    return memcpy(malloc(*size), rows, *size);
}

static stbDbcIO_t const liquid_io = {read_types, free, malloc, free};

static void collect_layer(void *ctx, uint32_t index, wowLiquid_t const *layer) {
    liquidResult_t *out = ctx;
    out->count++;
    out->index = index;
    out->layer = *layer;
}

static void put32(uint8_t *p, uint32_t value) { memcpy(p, &value, 4); }
static void put_float(uint8_t *p, float value) { memcpy(p, &value, 4); }

TEST(wow_liquid, classic_masks_heights_and_offsets) {
    uint8_t bytes[8 + 128 + 8 + 720] = {0};
    uint8_t *mcnk = bytes + 8, *sub = mcnk + 128, *payload = sub + 8;
    wowLiquidSource_t src = {.data = bytes, .size = sizeof(bytes)};
    liquidResult_t out = {0};
    put32(bytes, ID_KNCM);
    put32(bytes + 4, sizeof(bytes) - 8);
    put32(mcnk, 0x08);
    put32(mcnk + 4, 3);
    put32(mcnk + 8, 11);
    put32(mcnk + 0x60, 136);
    put32(mcnk + 0x64, 728);
    put32(sub, ID_QLCM);
    put32(sub + 4, 720);
    memset(payload + 656, 0x0f, 64);
    payload[656] = 0x8a; /* fatigue water is visible */
    payload[656 + 63] = 0x01;
    put_float(payload + 12, -3.25f);
    put_float(payload + 12 + 80 * 8, 19.5f);
    T_ASSERT(Wow_VisitAdtLiquids(&src, collect_layer, &out));
    T_EQ(out.count, 1);
    T_EQ(out.index, 11 * 16 + 3);
    T_EQ(out.layer.kind, WOW_LIQUID_OCEAN);
    T_EQ(out.layer.mask, (UINT64_C(1) << 63) | 1);
    T_FEQ(out.layer.z[0][0], -3.25f, 0);
    T_FEQ(out.layer.z[8][8], 19.5f, 0);
    put32(mcnk, 0x10);
    T_ASSERT(Wow_VisitAdtLiquids(&src, collect_layer, &out));
    put32(mcnk, 0x04);
    memset(payload + 656, 0xff, 64);
    T_ASSERT(Wow_VisitAdtLiquids(&src, collect_layer, &out));
    T_EQ(out.count, 1);
    put32(mcnk + 0x60, UINT32_MAX);
    T_ASSERT(!Wow_VisitAdtLiquids(&src, collect_layer, &out));
    put32(bytes + 4, UINT32_MAX);
    T_ASSERT(!Wow_VisitAdtLiquids(&src, collect_layer, &out));
}

TEST(wow_liquid, wrath_packed_rectangle_and_type_cache) {
    enum { table = 256 * 12, mask = table + 48, verts = mask + 2 };
    uint8_t bytes[8 + verts + 20 * 5] = {0};
    uint8_t *data = bytes + 8, *entry = data + 117 * 12, *row = data + table;
    stbDbcCache_t types = {0};
    wowLiquidSource_t src = {.data = bytes, .size = sizeof(bytes), .types = &types, .io = &liquid_io};
    liquidResult_t out = {0};
    type_reads = 0;
    put32(bytes, ID_O2HM);
    put32(bytes + 4, sizeof(bytes) - 8);
    put32(entry, table);
    put32(entry + 4, 2);
    row[0] = 27;
    row[12] = 3; row[13] = 2; row[14] = 3; row[15] = 4;
    put32(row + 16, mask);
    put32(row + 20, verts);
    data[mask] = 0x11;
    data[mask + 1] = 0x08;
    put_float(data + verts + 19 * 4, 23.75f);
    memcpy(row + 24, row, 24);
    row[24] = 55; /* magma */
    T_ASSERT(Wow_VisitAdtLiquids(&src, collect_layer, &out));
    T_EQ(out.count, 1);
    T_EQ(out.index, 117);
    T_EQ(out.layer.mask, (UINT64_C(1) << 19) | (UINT64_C(1) << 28) | (UINT64_C(1) << 45));
    T_FEQ(out.layer.z[6][6], 23.75f, 0);
    T_EQ(out.layer.kind, WOW_LIQUID_WATER);
    row += 24;
    row[0] = 42; row[2] = 2;
    put_float(row + 4, 7.5f);
    put32(row + 16, 0);
    T_ASSERT(Wow_VisitAdtLiquids(&src, collect_layer, &out));
    T_EQ(out.count, 3);
    T_EQ(out.layer.kind, WOW_LIQUID_OCEAN);
    T_FEQ(out.layer.z[3][4], 7.5f, 0);
    T_EQ(out.layer.mask, UINT64_C(0x38383838) << 16);
    T_EQ(type_reads, 1);
    put32(entry + 4, 1);
    row -= 24;
    row[12] = 6;
    T_ASSERT(!Wow_VisitAdtLiquids(&src, collect_layer, &out));
    row[12] = 3;
    put32(row + 16, UINT32_MAX);
    T_ASSERT(!Wow_VisitAdtLiquids(&src, collect_layer, &out));
    put32(row + 16, 0);
    put32(row + 20, verts + 1);
    T_ASSERT(!Wow_VisitAdtLiquids(&src, collect_layer, &out));
    put32(row + 20, 0);
    put_float(row + 4, NAN);
    T_ASSERT(!Wow_VisitAdtLiquids(&src, collect_layer, &out));
    put32(entry + 4, UINT32_MAX);
    T_ASSERT(!Wow_VisitAdtLiquids(&src, collect_layer, &out));
    Stb_DbcCacheFree(&types, &liquid_io);
}
