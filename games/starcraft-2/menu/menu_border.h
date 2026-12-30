#ifndef sc2_menu_border_h
#define sc2_menu_border_h

#include "menu_local.h"

/* NineSlice images are a single intact panel. Stretch its central texels
 * and keep the corners at their authored size, even on a narrow control. */
static inline void SC2_DrawNineSlice(drawImage_t image, size2_t size) {
    rect_t dst = image.screen, uv = image.uv;
    float w = size.width * fabsf(uv.w), h = size.height * fabsf(uv.h);
    if (w < 3 || h < 3 || (dst.w <= w && dst.h <= h)) {
        mi.GetRenderer()->DrawImageEx(&image);
        return;
    }
    float sx = floorf((w - 1) * 0.5f), sy = floorf((h - 1) * 0.5f);
    float dx = MIN(sx, dst.w * 0.5f), dy = MIN(sy, dst.h * 0.5f);
    float xs[] = { 0, dx, dst.w - dx, dst.w }, ys[] = { 0, dy, dst.h - dy, dst.h };
    float us[] = { 0, sx / w, 1 - sx / w, 1 }, vs[] = { 0, sy / h, 1 - sy / h, 1 };
    FOR_LOOP(y, 3) FOR_LOOP(x, 3) {
        if (xs[x + 1] <= xs[x] || ys[y + 1] <= ys[y]) continue;
        image.screen = (rect_t){ dst.x + xs[x], dst.y + ys[y], xs[x + 1] - xs[x], ys[y + 1] - ys[y] };
        image.uv = (rect_t){ uv.x + uv.w * us[x], uv.y + uv.h * vs[y],
                            uv.w * (us[x + 1] - us[x]), uv.h * (vs[y + 1] - vs[y]) };
        mi.GetRenderer()->DrawImageEx(&image);
    }
}

/* Render SC2 border atlases from fixed-size cells; size is the source texture dimensions. */
static inline void SC2_DrawBorder(drawImage_t image, size2_t size, bool horizontal) {
    refExport_t *renderer = mi.GetRenderer();

    rect_t const screen = image.screen, uv = image.uv;
    float const cell_w = horizontal ? size.width / 10.0f : size.width / 4.0f;
    float const cell_h = horizontal ? size.height : size.height / 8.0f;
    float const cap_x = MIN(MAX(cell_w, 0.0f), screen.w * 0.5f);
    float const cap_y = MIN(MAX(cell_h, 0.0f), screen.h * 0.5f);
    float const mid_w = MAX(0.0f, screen.w - 2.0f * cap_x);
    float const mid_h = MAX(0.0f, screen.h - 2.0f * cap_y);
    static uint8_t const order[9] = { 8, 4, 5, 6, 7, 0, 1, 2, 3 };

    for (unsigned i = 0; i < 9; i++) {
        unsigned const part = order[i];
        rect_t rect, source;
        float angle = 0.0f;
        if (horizontal) {
            source = (rect_t){ uv.x + uv.w * (float)part / 10.0f, uv.y, uv.w / 10.0f, uv.h };
        } else if (part <= 3) {
            source = (rect_t){ uv.x + uv.w * (float)part / 4.0f, uv.y, uv.w / 4.0f, uv.h / 8.0f };
        } else if (part <= 7) {
            source = (rect_t){ uv.x, uv.y + uv.h * (float)(part - 3) / 8.0f, uv.w, uv.h / 8.0f };
        } else {
            source = (rect_t){ uv.x, uv.y + uv.h * 5.0f / 8.0f, uv.w / 4.0f, uv.h / 8.0f };
        }

        switch (part) {
        case 0: rect = (rect_t){ screen.x, screen.y, cap_x, cap_y }; break;
        case 1: rect = (rect_t){ screen.x + screen.w - cap_x, screen.y, cap_x, cap_y }; break;
        case 2: rect = (rect_t){ screen.x, screen.y + screen.h - cap_y, cap_x, cap_y }; break;
        case 3: rect = (rect_t){ screen.x + screen.w - cap_x, screen.y + screen.h - cap_y, cap_x, cap_y }; break;
        case 4: case 5: {
            bool const top = part == 4;
            float const x = screen.x + cap_x, y = top ? screen.y : screen.y + screen.h - cap_y;
            if (horizontal) {
                rect = (rect_t){ x + (mid_w - cap_y) * 0.5f, y + (cap_y - mid_w) * 0.5f, cap_y, mid_w };
                angle = 90.0f;
            } else rect = (rect_t){ x, y, mid_w, cap_y };
            break;
        }
        case 6: case 7: {
            bool const left = part == 6;
            float const x = left ? screen.x : screen.x + screen.w - cap_x;
            float const y = screen.y + cap_y;
            if (horizontal) rect = (rect_t){ x, y, cap_x, mid_h };
            else {
                rect = (rect_t){ x + (cap_x - mid_h) * 0.5f, y + (mid_h - cap_x) * 0.5f,
                                 mid_h, cap_x };
                angle = -90.0f;
            }
            break;
        }
        case 8: rect = (rect_t){ screen.x + cap_x, screen.y + cap_y, mid_w, mid_h }; break;
        default: continue;
        }
        if (rect.w <= 0.0f || rect.h <= 0.0f) continue;

        drawImage_t piece = image;
        piece.screen = rect;
        piece.uv = source;
        piece.angle = image.angle + angle;
        renderer->DrawImageEx(&piece);
    }
}

#endif
