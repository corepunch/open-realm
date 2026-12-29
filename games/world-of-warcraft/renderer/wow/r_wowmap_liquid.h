#ifndef R_WOWMAP_LIQUID_H
#define R_WOWMAP_LIQUID_H

#include "common/wow_liquid.h"

/* Tile loader scratch. A layer emits at most 64 pairs of triangles. */
typedef struct {
    float origin_x, origin_y, cell_size;
    vec3_t *points;
    uint32_t count;
} wowLiquidBuild_t;

/* Both wave directions repeat every eight seconds. Keep shader time bounded. */
static inline float Wow_LiquidPhase(uint32_t time_ms) { return (time_ms % 8000) / 8000.0f; }

/* Terrain rows run along -X and columns along -Y. Retain the shared diagonal
 * unless one rectangle represents every height and cell exactly. */
static void Wow_BuildLiquidPoints(wowLiquid_t const *liquid, wowLiquidBuild_t *build) {
    uint32_t step = 1;
    if (liquid->mask == UINT64_MAX) {
        step = 8;
        for (int y = 0; y < 9 && step == 8; ++y)
            FOR_LOOP(x, 9)
                if (liquid->z[y][x] != liquid->z[0][0]) {
                    step = 1;
                    break;
                }
    }
    for (uint32_t y = 0; y < 8; y += step) for (uint32_t x = 0; x < 8; x += step) {
        if (!(liquid->mask & (UINT64_C(1) << (y * 8 + x)))) continue;
        float x0 = build->origin_x - y * build->cell_size, x1 = build->origin_x - (y + step) * build->cell_size;
        float y0 = build->origin_y - x * build->cell_size, y1 = build->origin_y - (x + step) * build->cell_size;
        vec3_t *p = build->points + build->count;
        p[0] = p[3] = (vec3_t){x0, y0, liquid->z[y][x]};
        p[1] = (vec3_t){x0, y1, liquid->z[y][x + step]};
        p[2] = p[4] = (vec3_t){x1, y1, liquid->z[y + step][x + step]};
        p[5] = (vec3_t){x1, y0, liquid->z[y + step][x]};
        build->count += 6;
    }
}

#endif
