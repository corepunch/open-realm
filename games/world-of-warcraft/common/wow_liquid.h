#ifndef WOW_LIQUID_H
#define WOW_LIQUID_H

#include "common/stb_dbc.h"

/* Swimmable terrain surfaces shared by the ADT collision and rendering backends. */
enum { WOW_LIQUID_WATER, WOW_LIQUID_OCEAN };

/* Rows and columns follow MCNK order. Bit 8*y+x covers the cell between
 * z[y][x] and z[y+1][x+1]. Split along that diagonal in both consumers. */
typedef struct {
    uint64_t mask;
    float z[9][9];
    uint8_t kind;
} wowLiquid_t;

/* The map owns a lazy LiquidType.dbc index. Classic tiles need no database. */
typedef struct {
    uint8_t const *data;
    uint32_t size;
    stbDbcCache_t *types;
    stbDbcIO_t const *io;
} wowLiquidSource_t;

/* The layer is borrowed only for this call. index = MCNK row * 16 + column. */
typedef void (*wowLiquidVisitor_t)(void *ctx, uint32_t index, wowLiquid_t const *liquid);
bool Wow_VisitAdtLiquids(wowLiquidSource_t const *src, wowLiquidVisitor_t visit, void *ctx);

#endif
