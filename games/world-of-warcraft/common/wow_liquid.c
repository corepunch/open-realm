#include "wow_liquid.h"
#include "wow_chunks.h"
#include <math.h>

/* Both consumers visit the same file-backed tile at load time. No retained ADT
 * or per-dry-chunk allocation. MH2O offsets start at the payload, MCNK offsets
 * at the eight-byte outer chunk header. */
typedef struct {
    wowLiquidSource_t const *src;
    wowLiquidVisitor_t visit;
    void *ctx;
    uint8_t const *mh2o;
    uint32_t size;
} liquidReader_t;

/* Wrath LiquidType.dbc column 3 is the SoundBank class. The foreign key
 * itself does not distinguish still, slow and fast variants of a material. */
typedef struct { uint32_t kind; } liquidTypeRow_t;
static stbDbcField_t const liquid_fields[] = {
    {3, offsetof(liquidTypeRow_t, kind), STB_DBC_U32, 1}
};

/* LVF planes are consecutive, not interleaved. The height plane comes first
 * except for depth-only oceans, which use the instance's flat surface. */
static uint8_t const liquid_stride[] = {5, 8, 1, 9};

static int liquid_kind(wowLiquidSource_t const *src, uint16_t id) {
    stbDbcCache_t *types = src->types;
    if (!Stb_DbcCacheLoad(types, "DBFilesClient\\LiquidType.dbc", src->io) ||
        types->fields < 4 || types->record_size < 16 ||
        !Stb_DbcCacheDecode(types, liquid_fields, 1, sizeof(liquidTypeRow_t), src->io)) {
        fprintf(stderr, "ADT: cannot resolve LiquidType.dbc for liquid %u\n", id);
        return -1;
    }
    int row = Stb_DbcCacheFindID(types, id, src->io);
    if (row < 0) {
        fprintf(stderr, "ADT: missing LiquidType.dbc row %u\n", id);
        return -1;
    }
    return STB_DBC_ROW(*types, liquidTypeRow_t, row)->kind;
}

/* Validate all points used by geometry and physics before publishing a layer. */
static bool emit_liquid(liquidReader_t const *reader, uint32_t index, wowLiquid_t const *layer) {
    if (!layer->mask) return true;
    FOR_LOOP(y, 9) FOR_LOOP(x, 9)
        if (!isfinite(layer->z[y][x])) return false;
    reader->visit(reader->ctx, index, layer);
    return true;
}

/* The optional trailing flow vectors do not affect the surface heights.
 * The high bit of a tile denotes fatigue water. Only a dry nibble hides it. */
static bool read_mclq(liquidReader_t const *reader, uint8_t const *chunk, uint32_t size) {
    uint32_t flags = Stb_DbcRead32(chunk);
    if (!(flags & 0x0c)) return true;
    uint32_t x = Stb_DbcRead32(chunk + 4), y = Stb_DbcRead32(chunk + 8);
    uint32_t offset = Stb_DbcRead32(chunk + 0x60), span = Stb_DbcRead32(chunk + 0x64);
    if (x >= 16 || y >= 16) return false;
    uint32_t index = y * 16 + x;
    if (reader->mh2o && Stb_DbcRead32(reader->mh2o + index * 12 + 4)) return true;
    if (span <= 8) return true;
    if (offset < 136 || offset > size || span > size - offset + 8 || span < 728) return false;
    uint8_t const *payload = chunk + offset;
    if (Stb_DbcRead32(payload - 8) != ID_QLCM) return false;
    wowLiquid_t layer = {.kind = flags & 8 ? WOW_LIQUID_OCEAN : WOW_LIQUID_WATER};
    FOR_LOOP(i, 64)
        if ((payload[656 + i] & 15) != 15) layer.mask |= UINT64_C(1) << i;
    FOR_LOOP(i, 81) layer.z[i / 9][i % 9] = Stb_DbcReadFloat(payload + 12 + i * 8);
    return emit_liquid(reader, index, &layer);
}

/* Offsets of zero denote omitted planes. Other offsets must point beyond the
 * 256 chunk descriptors and fit the entire referenced section. */
static bool liquid_range(uint32_t size, uint32_t offset, uint32_t length) {
    return offset >= 256 * 12 && offset <= size && length <= size - offset;
}

static bool read_instance(liquidReader_t const *reader, uint32_t index, uint8_t const *row) {
    uint32_t format = row[2] | (row[3] << 8);
    uint32_t x = row[12], y = row[13], w = row[14], h = row[15];
    uint32_t mask = Stb_DbcRead32(row + 16), verts = Stb_DbcRead32(row + 20);
    if (!w || !h || x + w > 8 || y + h > 8 || format >= sizeof(liquid_stride)) return false;
    if (mask && !liquid_range(reader->size, mask, (w * h + 7) / 8)) return false;
    if (verts && !liquid_range(reader->size, verts, (w + 1) * (h + 1) * liquid_stride[format])) return false;
    int kind = liquid_kind(reader->src, row[0] | (row[1] << 8));
    if (kind < 0) return false;
    if (kind > WOW_LIQUID_OCEAN) return true;
    wowLiquid_t layer = {.kind = kind};
    FOR_LOOP(i, w * h)
        if (!mask || (reader->mh2o[mask + i / 8] & (1 << (i % 8))))
            layer.mask |= UINT64_C(1) << ((y + i / w) * 8 + x + i % w);
    float level = Stb_DbcReadFloat(row + 4);
    FOR_LOOP(v, h + 1) FOR_LOOP(u, w + 1) {
        uint32_t offset = verts + (v * (w + 1) + u) * 4;
        layer.z[y + v][x + u] = verts && format != 2 ? Stb_DbcReadFloat(reader->mh2o + offset) : level;
    }
    return emit_liquid(reader, index, &layer);
}

static bool read_mh2o(liquidReader_t const *reader) {
    if (reader->size < 256 * 12) return false;
    uint32_t remaining = (reader->size - 256 * 12) / 24;
    FOR_LOOP(i, 256) {
        uint8_t const *desc = reader->mh2o + i * 12;
        uint32_t offset = Stb_DbcRead32(desc), count = Stb_DbcRead32(desc + 4);
        if (!count) continue;
        if (count > remaining || !liquid_range(reader->size, offset, count * 24)) return false;
        remaining -= count;
        FOR_LOOP(j, count)
            if (!read_instance(reader, i, reader->mh2o + offset + j * 24)) return false;
    }
    return true;
}

/* MH2O supersedes MCLQ for the chunks it describes regardless of tag order.
 * Only walk top-level headers. Large MCNK vertex and texture blocks stay cold. */
bool Wow_VisitAdtLiquids(wowLiquidSource_t const *src, wowLiquidVisitor_t visit, void *ctx) {
    liquidReader_t reader = {.src = src, .visit = visit, .ctx = ctx};
    if (!src || !src->data || !visit) return false;
    for (uint32_t pos = 0; pos < src->size; ) {
        if (src->size - pos < 8) return false;
        uint8_t const *p = src->data + pos;
        uint32_t size = Stb_DbcRead32(p + 4);
        if (size > src->size - pos - 8) return false;
        if (Stb_DbcRead32(p) == ID_O2HM) {
            if (reader.mh2o) return false;
            reader.mh2o = p + 8;
            reader.size = size;
        }
        pos += 8 + size;
    }
    if (reader.mh2o && !read_mh2o(&reader)) return false;
    for (uint32_t pos = 0; pos < src->size; ) {
        uint8_t const *p = src->data + pos;
        uint32_t size = Stb_DbcRead32(p + 4);
        if (Stb_DbcRead32(p) == ID_KNCM && (size < 128 || !read_mclq(&reader, p + 8, size))) return false;
        pos += 8 + size;
    }
    return true;
}
