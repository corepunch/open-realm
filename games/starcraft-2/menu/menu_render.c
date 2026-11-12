/*
 * menu_render.c — SC2 menu frame layout solving and rendering.
 *
 * Solves sc2BaseFrame_t anchor positions to screen rectangles and draws
 * images/text/models through the renderer API, mirroring the WC3 menu
 * renderer pattern but operating on the SC2Layout frame tree.
 */

#include "menu_local.h"
#include "menu_screen.h"

#define SC2_MAX_DRAW_DEPTH 64

typedef struct {
    rect_t rect;
    bool solved;
} sc2FrameRuntime_t;

static sc2FrameRuntime_t runtimes[SC2_MAX_FRAMES];
static rect_t scene_rect;
static bool scene_rect_valid;
static sc2BaseFrame_t *menu_frames;
static uint32_t menu_frame_count;

sc2LayoutImport_t sc2_layout_import;

#define SC2_MENU_MAX_IMAGES 256
#define SC2_MENU_MAX_FONTS  32

static struct { char name[256]; texture_t const *tex; } menu_images[SC2_MENU_MAX_IMAGES];
static int menu_image_count;
static struct { char name[256]; uint32_t size; font_t const *font; } menu_fonts[SC2_MENU_MAX_FONTS];
static int menu_font_count;

static int SC2_MenuFS_ReadFile(cstring_t filename, void **buf) { return mi.FS_ReadFile(filename, buf); }
static void SC2_MenuFS_FreeFile(void *buf) { mi.FS_FreeFile(buf); }

static int SC2_MenuImageIndex(cstring_t name) {
    if (!name || !*name) return 0;
    for (int i = 1; i < menu_image_count; i++)
        if (!strcmp(menu_images[i].name, name)) return i;
    if (menu_image_count >= SC2_MENU_MAX_IMAGES) return 0;
    int idx = menu_image_count ? menu_image_count : 1;
    if (!menu_image_count) menu_image_count = 1;
    strncpy(menu_images[idx].name, name, sizeof(menu_images[0].name) - 1);
    menu_images[idx].tex = NULL;
    menu_image_count = idx + 1;
    return idx;
}

static int SC2_MenuModelIndex(cstring_t name) { return mi.ModelIndex ? mi.ModelIndex(name) : 0; }

static int SC2_MenuFontIndex(cstring_t name, uint32_t size) {
    if (!name || !*name) return 0;
    for (int i = 1; i < menu_font_count; i++)
        if (menu_fonts[i].size == size && !strcmp(menu_fonts[i].name, name)) return i;
    if (menu_font_count >= SC2_MENU_MAX_FONTS) return 0;
    int idx = menu_font_count ? menu_font_count : 1;
    if (!menu_font_count) menu_font_count = 1;
    strncpy(menu_fonts[idx].name, name, sizeof(menu_fonts[0].name) - 1);
    menu_fonts[idx].size = size;
    menu_fonts[idx].font = NULL;
    menu_font_count = idx + 1;
    return idx;
}

static texture_t const *SC2_GetTexture(int index) {
    if (index <= 0 || index >= menu_image_count) return NULL;
    if (!menu_images[index].tex && menu_images[index].name[0]) {
        refExport_t *renderer = mi.GetRenderer();
        if (renderer) menu_images[index].tex = renderer->LoadTexture(menu_images[index].name);
    }
    return menu_images[index].tex;
}

static font_t const *SC2_GetFont(int index) {
    if (index <= 0 || index >= menu_font_count) return NULL;
    if (!menu_fonts[index].font && menu_fonts[index].name[0]) {
        refExport_t *renderer = mi.GetRenderer();
        if (renderer) menu_fonts[index].font = renderer->LoadFont(menu_fonts[index].name, menu_fonts[index].size);
    }
    return menu_fonts[index].font;
}

void SC2_InitLayoutHost(void) {
    sc2_layout_import = (sc2LayoutImport_t){
        .FS_ReadFile = SC2_MenuFS_ReadFile,
        .FS_FreeFile = SC2_MenuFS_FreeFile,
        .ImageIndex  = SC2_MenuImageIndex,
        .ModelIndex  = SC2_MenuModelIndex,
        .FontIndex   = SC2_MenuFontIndex,
    };
}

bool SC2_MenuBuildLayout(void) {
    if (!SC2_LayoutBuildMainMenu()) {
        fprintf(stderr, "SC2_Menu: failed to build main menu layout\n");
        return false;
    }
    menu_frames = SC2_LayoutGetFrames(&menu_frame_count);
    fprintf(stderr, "SC2_Menu: built %u glue frames\n", (unsigned)menu_frame_count);
    return menu_frame_count > 0;
}

void SC2_MenuShutdownLayout(void) {
    SC2_LayoutShutdown();
    menu_frames = NULL;
    menu_frame_count = 0;
    scene_rect_valid = false;
    memset(runtimes, 0, sizeof(runtimes));
    memset(menu_images, 0, sizeof(menu_images));
    menu_image_count = 0;
    memset(menu_fonts, 0, sizeof(menu_fonts));
    menu_font_count = 0;
}

sc2BaseFrame_t *SC2_MenuFindFrame(cstring_t name) {
    return SC2_LayoutFindFrameByName(name);
}

sc2BaseFrame_t *SC2_MenuFindChild(sc2BaseFrame_t *parent, cstring_t name) {
    return SC2_LayoutFindChildFrame(parent, name);
}

void SC2_InvalidateLayout(void) {
    scene_rect_valid = false;
    FOR_LOOP(i, SC2_MAX_FRAMES) runtimes[i].solved = false;
}

rect_t SC2_GetSceneRect(void) {
    if (scene_rect_valid) return scene_rect;
    refExport_t *renderer = mi.GetRenderer();
    scene_rect = renderer ? renderer->GetUISceneRect() : (rect_t){ 0, 0, UI_BASE_WIDTH, UI_BASE_HEIGHT };
    scene_rect_valid = true;
    return scene_rect;
}

static rect_t SC2_SolveRect(sc2BaseFrame_t const *frame);

static rect_t SC2_RelativeRect(uint32_t idx) {
    if (idx >= menu_frame_count) return SC2_GetSceneRect();
    return SC2_SolveRect(&menu_frames[idx]);
}

/* Resolve an anchor point to an absolute coordinate. */
static float SC2_ResolveAnchor(sc2BaseFramePoint_t const *p, bool is_x) {
    rect_t rel = p->relative_index < menu_frame_count ? SC2_RelativeRect(p->relative_index) : SC2_GetSceneRect();
    vec2_t b = is_x ? (vec2_t){ rel.x, rel.x + rel.w } : (vec2_t){ rel.y, rel.y + rel.h };
    float anchor = (p->targetPos == FPP_MID) ? (b.x + b.y) / 2.0f : (p->targetPos == FPP_MAX ? b.y : b.x);
    return anchor + (is_x ? p->offset : -p->offset);
}

/* Solve one axis from sc2BaseFrame_t anchor points. */
static vec2_t SC2_SolveAxis(sc2BaseFrame_t const *frame, sc2BaseFramePoint_t const *pts,
                            float size, bool is_x) {
    (void)frame;
    sc2BaseFramePoint_t const *pmin = &pts[FPP_MIN], *pmid = &pts[FPP_MID], *pmax = &pts[FPP_MAX];

    if (pmid->used) {
        float anchor = SC2_ResolveAnchor(pmid, is_x);
        return (vec2_t){ anchor - size / 2.0f, size };
    }
    if (pmin->used && pmax->used) {
        float lo = SC2_ResolveAnchor(pmin, is_x);
        float hi = SC2_ResolveAnchor(pmax, is_x);
        return (vec2_t){ lo, hi - lo };
    }
    if (pmax->used) {
        float anchor = SC2_ResolveAnchor(pmax, is_x);
        return (vec2_t){ anchor - size, size };
    }
    if (pmin->used) {
        float anchor = SC2_ResolveAnchor(pmin, is_x);
        return (vec2_t){ anchor, size };
    }
    return (vec2_t){ 0, size };
}

static rect_t SC2_SolveRect(sc2BaseFrame_t const *frame) {
    uint32_t idx = frame->number;
    if (idx < SC2_MAX_FRAMES && runtimes[idx].solved) return runtimes[idx].rect;

    float w = frame->size.width, h = frame->size.height;
    vec2_t xp = SC2_SolveAxis(frame, frame->points.x, w, true);
    vec2_t yp = SC2_SolveAxis(frame, frame->points.y, h, false);
    rect_t r = { xp.x, yp.x, xp.y, yp.y };

    if (idx < SC2_MAX_FRAMES) {
        runtimes[idx].rect = r;
        runtimes[idx].solved = true;
    }
    return r;
}

bool SC2_FrameContainsPoint(sc2BaseFrame_t const *frame, float x, float y) {
    rect_t r = SC2_SolveRect(frame);
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* Hit test: deepest visible frame containing the point. */
sc2BaseFrame_t *SC2_HitTest(float x, float y) {
    sc2BaseFrame_t *hit = NULL;
    for (uint32_t i = 0; i < menu_frame_count; i++) {
        sc2BaseFrame_t *f = &menu_frames[i];
        if (f->ui_flags & (SC2_UIF_HIDDEN | SC2_UIF_DISABLED)) continue;
        if (!f->on_event && !f->onclick) continue;
        if (SC2_FrameContainsPoint(f, x, y)) hit = f;
    }
    return hit;
}

void SC2_SetFrameText(sc2BaseFrame_t *frame, cstring_t text) {
    if (frame) frame->text = text;
}

void SC2_SetFrameOnClick(sc2BaseFrame_t *frame, cstring_t command) {
    if (frame) frame->onclick = command;
}

void SC2_SetFrameHidden(sc2BaseFrame_t *frame, bool hidden) {
    if (!frame) return;
    if (hidden) frame->ui_flags |= SC2_UIF_HIDDEN;
    else frame->ui_flags &= ~SC2_UIF_HIDDEN;
}

/* Draw one image frame. */
static void SC2_DrawImage(sc2BaseFrame_t const *frame, rect_t const *rect) {
    refExport_t *renderer = mi.GetRenderer();
    if (!renderer || !renderer->DrawImageEx || !frame->image) return;
    texture_t const *tex = SC2_GetTexture((int)frame->image);
    if (!tex) return;

    drawImage_t di = {
        .texture = tex,
        .shader = SHADER_UI,
        .screen = *rect,
        .uv = frame->texcoord,
        .color = frame->color,
    };
    if (frame->alpha < 1.0f) {
        di.color.a = (uint8_t)(frame->alpha * 255.0f);
    }
    renderer->DrawImageEx(&di);
}

/* Draw one text frame. */
static void SC2_DrawText(sc2BaseFrame_t const *frame, rect_t const *rect) {
    refExport_t *renderer = mi.GetRenderer();
    if (!renderer || !renderer->DrawText || !frame->text || !*frame->text) return;
    if (!frame->label.font) return;

    font_t const *font = SC2_GetFont((int)frame->label.font);
    if (!font) return;

    color32_t color = frame->text_color;
    if (!color.a && !color.r && !color.g && !color.b)
        color = (color32_t){ 255, 255, 255, 255 };
    if (!color.a) color.a = 255;

    drawText_t dt = {
        .font = font,
        .text = frame->text,
        .rect = *rect,
        .color = color,
        .textWidth = rect->w,
        .lineHeight = 1.0f,
        .halign = frame->label.textalignx,
        .valign = frame->label.textaligny,
    };
    renderer->DrawText(&dt);
}

/* Draw one frame and its children depth-first. */
static void SC2_DrawFrameRecursive(sc2BaseFrame_t *frame, int depth) {
    if (!frame || depth > SC2_MAX_DRAW_DEPTH) return;
    if (frame->ui_flags & SC2_UIF_HIDDEN) return;

    rect_t rect = SC2_SolveRect(frame);
    if (rect.w <= 0 && rect.h <= 0) return;

    /* Render based on common FT types mapped from SC2 types. */
    switch (frame->type) {
        case FT_TEXTURE:
            SC2_DrawImage(frame, &rect);
            break;
        case FT_TEXT:
            SC2_DrawText(frame, &rect);
            break;
        case FT_FRAME:
            /* Buttons and structural frames: draw image if present, then text. */
            if (frame->image) SC2_DrawImage(frame, &rect);
            if (frame->text) SC2_DrawText(frame, &rect);

            /* Hover highlight for interactive frames. */
            if ((frame->ui_flags & SC2_UIF_HOVERED) && frame->onclick) {
                refExport_t *renderer = mi.GetRenderer();
                if (renderer && renderer->DrawImageEx) {
                    drawImage_t di = {
                        .shader = SHADER_UI,
                        .screen = rect,
                        .uv = { 0, 0, 1, 1 },
                        .color = { 255, 255, 255, 40 },
                    };
                    renderer->DrawImageEx(&di);
                }
            }
            break;
        default:
            if (frame->image) SC2_DrawImage(frame, &rect);
            if (frame->text) SC2_DrawText(frame, &rect);
            break;
    }

    /* Draw children (depth-first). */
    for (uint32_t i = 0; i < menu_frame_count; i++) {
        if (menu_frames[i].parent_index == frame->number)
            SC2_DrawFrameRecursive(&menu_frames[i], depth + 1);
    }
}

void SC2_DrawFrame(sc2BaseFrame_t *frame) {
    SC2_DrawFrameRecursive(frame, 0);
}

void SC2_DrawFrames(sc2BaseFrame_t *root) {
    SC2_InvalidateLayout();
    SC2_DrawFrameRecursive(root, 0);
}
