#include "test.h"
#include "renderer/r_local.h"

refImport_t ri;
struct render_globals tr;
static rect_t font_test_scene;
static bool font_test_enabled;
static cstring_t font_test_scale = "1.0";

static cstring_t font_test_cvar(cstring_t name, cstring_t fallback) {
    if (!strcmp(name, "r_font_lowres_sharp")) return font_test_enabled ? "1" : "0";
    if (!strcmp(name, "r_font_scale")) return font_test_scale;
    return fallback;
}

rect_t R_UISceneRect(void) { return font_test_scene; }

/* Include production helpers so the test exercises the renderer's thresholds
 * and coordinate conversion without requiring a GL context or font asset. */
#include "renderer/r_font.c"

TEST(renderer_font, font_scale_uses_finite_value_and_clamps_to_supported_range) {
    cstring_t (*saved_cvar)(cstring_t, cstring_t) = ri.CvarString;

    ri.CvarString = font_test_cvar;
    font_test_scale = "1.25";
    T_FEQ(R_FontScale(), 1.25f, 0.0001f);
    font_test_scale = "0.1";
    T_FEQ(R_FontScale(), 0.5f, 0.0001f);
    font_test_scale = "4.0";
    T_FEQ(R_FontScale(), 2.0f, 0.0001f);
    font_test_scale = "nan";
    T_FEQ(R_FontScale(), 1.0f, 0.0001f);

    ri.CvarString = saved_cvar;
    font_test_scale = "1.0";
}

TEST(renderer_font, low_resolution_anchor_snapping_uses_drawable_pixel_scale) {
    size2_t saved_size = tr.drawableSize;
    rect_t saved_scene = font_test_scene;
    cstring_t (*saved_cvar)(cstring_t, cstring_t) = ri.CvarString;
    vec2_t snapped;

    ri.CvarString = font_test_cvar;
    font_test_enabled = true;
    tr.drawableSize = (size2_t){640, 480};
    T_ASSERT(R_LowResSharpFonts());
    font_test_scene = (rect_t){100.0f, 50.0f, 400.0f, 300.0f};
    snapped = R_SnapTextAnchor((vec2_t){111.4f, 64.4f});
    T_FEQ(snapped.x, 111.25f, 0.0001f);
    T_FEQ(snapped.y, 64.375f, 0.0001f);

    font_test_enabled = false;
    T_ASSERT(!R_LowResSharpFonts());
    font_test_enabled = true;
    tr.drawableSize = (size2_t){1024, 768};
    T_ASSERT(!R_LowResSharpFonts());
    tr.drawableSize = (size2_t){640, 700};
    T_ASSERT(!R_LowResSharpFonts());

    tr.drawableSize = saved_size;
    font_test_scene = saved_scene;
    ri.CvarString = saved_cvar;
}

/* Feed process_text a cached fixed-advance font. Capture the actual submitted
 * quads as well as the size used to position the tooltip, without GL or assets. */
enum { FONT_TEST_QUADS = 32 };
static rect_t font_quads[FONT_TEST_QUADS];
static color32_t font_colors[FONT_TEST_QUADS];
static unsigned font_count;

static handle_t font_alloc(long size) { return malloc((size_t)size); }
texture_t *R_AllocateTexture(uint32_t w, uint32_t h) { abort(); }
void R_LoadTextureMipLevel(texture_t *texture, texMip_t const *mip) { abort(); }
void R_ReleaseTexture(texture_t *texture) { abort(); }
void R_DrawImageEx(drawImage_t const *image) { abort(); }
void R_DrawImageBatch(texture_t const *texture, SHADERTYPE shader, BLEND_MODE blend,
                      float glow, float radial, bool clipped, rect_t const *clip,
                      vertex_t const *vertices, uint32_t count, bool repeat) {}
vertex_t *R_AddQuad(vertex_t *v, rect_t const *screen, rect_t const *uv, color32_t color, float z) {
    if (font_count < FONT_TEST_QUADS) {
        font_quads[font_count] = *screen;
        font_colors[font_count] = color;
    }
    font_count++;
    return v + 6;
}

/* Each digit is the expected glyph count for one row (0 = explicit blank). */
static void check_font_rows_color(cstring_t text, float columns, uint8_t flags,
                                  cstring_t scale, cstring_t rows, color32_t color) {
    refImport_t saved = ri;
    texture_t texture = { .width = 256, .height = 256 };
    glyphSet_t set = { .image = &texture };
    font_t font = { .height = 12, .size = 12 };
    for (unsigned i = 0; i < MAX_GLYPHSET; i++) {
        font.sets[i] = &set;
        set.glyphs[i] = (stbtt_bakedchar){ .xadvance = 16, .x1 = 12, .y1 = 12 };
    }
    ri.MemAlloc = font_alloc;
    ri.MemFree = free;
    ri.CvarString = font_test_cvar;
    font_test_scale = scale;
    float const unit = INV_SCALE_X(16.0f);
    float const advance = unit * R_FontScale();
    float const height = R_GetFontHeight(&font);
    drawText_t dt = { .font = &font, .text = text, .color = color,
                      .textWidth = columns * unit, .lineHeight = 1.25f, .flags = flags,
                      .rect = { .x = 0.585f, .y = 0.12f, .w = columns * unit, .h = 0.4f },
                      .halign = FONT_JUSTIFYLEFT, .valign = FONT_JUSTIFYTOP };
    font_count = 0;
    vec2_t const size = R_GetTextSize(&dt);
    R_DrawText(&dt);
    ri = saved;
    font_test_scale = "1.0";

    unsigned n = 0, widest = 0;
    for (unsigned row = 0; rows[row]; row++) {
        unsigned const length = rows[row] - '0';
        widest = MAX(widest, length);
        for (unsigned x = 0; x < length; x++, n++) {
            if (n >= font_count || n >= FONT_TEST_QUADS) continue;
            T_FEQ(font_quads[n].x, dt.rect.x + advance * x, 0.000001f);
            T_FEQ(font_quads[n].y, dt.rect.y + height * dt.lineHeight * row, 0.000001f);
        }
    }
    T_EQ(font_count, n);
    T_FEQ(size.x, widest * advance, 0.000001f);
    T_FEQ(size.y, height * (1 + (strlen(rows) - 1) * dt.lineHeight), 0.000001f);
}

static void check_font_rows(cstring_t text, float columns, uint8_t flags,
                            cstring_t scale, cstring_t rows) {
    check_font_rows_color(text, columns, flags, scale, rows, COLOR32_WHITE);
}

TEST(renderer_font, shadow_consumes_color_codes_without_changing_color_or_layout) {
    cstring_t const text = "|cFFFF0000甲\n|C0000FF00乙|rA|c400000FFB|R2";
    color32_t const shadow = { 0, 0, 0, 90 };
    color32_t const normal = { 211, 92, 49, 90 };
    color32_t const expected[] = {
        { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, normal, { 0, 0, 255, 64 }, normal
    };
    check_font_rows_color(text, 4, DRAW_TEXT_FIXED_COLOR, "1", "14", shadow);
    for (unsigned i = 0; i < 5; i++) {
        T_EQ(font_colors[i].r, shadow.r);
        T_EQ(font_colors[i].g, shadow.g);
        T_EQ(font_colors[i].b, shadow.b);
        T_EQ(font_colors[i].a, shadow.a);
    }
    check_font_rows_color(text, 4, 0, "1", "14", normal);
    for (unsigned i = 0; i < 5; i++) {
        T_EQ(font_colors[i].r, expected[i].r);
        T_EQ(font_colors[i].g, expected[i].g);
        T_EQ(font_colors[i].b, expected[i].b);
        T_EQ(font_colors[i].a, expected[i].a);
    }
}

/* Uniform row fitting must affect actual quads, not just the cursor advance.
 * Exercise hard breaks, UTF-8, fixed-colour shadows and a user font scale. */
TEST(renderer_font, height_multiplier_scales_glyphs_and_measurement) {
    refImport_t const saved = ri;
    texture_t texture = { .width = 256, .height = 256 };
    glyphSet_t set = { .image = &texture };
    font_t font = { .height = 16, .size = 28 };
    for (unsigned i = 0; i < MAX_GLYPHSET; i++) {
        font.sets[i] = &set;
        set.glyphs[i] = (stbtt_bakedchar){ .xadvance = 20, .xoff = 2, .yoff = 4, .x1 = 18, .y1 = 24 };
    }
    ri.MemAlloc = font_alloc;
    ri.MemFree = free;
    ri.CvarString = font_test_cvar;
    font_test_scale = "1.25";
    float const height = R_GetFontHeight(&font);
    float const fit = 0.75f;
    FOR_LOOP(layer, 2) {
        drawText_t dt = { .font = &font, .text = "|cFFFF0000甲乙|r|n丙\n丁", .color = COLOR32_WHITE,
            .flags = DRAW_TEXT_SCALE_GLYPHS | (layer ? DRAW_TEXT_FIXED_COLOR : 0),
            .rect = { .x = 0.1f, .y = 0.05f, .w = 0.5f, .h = 0.4f },
            .lineHeight = fit, .halign = FONT_JUSTIFYLEFT, .valign = FONT_JUSTIFYBOTTOM };
        float const scale = R_FontScale() * fit;
        vec2_t const size = R_GetTextSize(&dt);
        font_count = 0;
        R_DrawText(&dt);
        T_EQ(font_count, 4u);
        T_FEQ(size.x, 2 * INV_SCALE_X(20.0f) * scale, 0.000001f);
        T_FEQ(size.y, 3 * height * fit, 0.000001f);
        FOR_LOOP(i, 4) {
            float const row = i == 0 ? 0 : i - 1;
            T_FEQ(font_quads[i].x, dt.rect.x + INV_SCALE_X(i == 1 ? 22.0f : 2.0f) * scale, 0.000001f);
            T_FEQ(font_quads[i].y, dt.rect.y + dt.rect.h - height * fit * (3 - row)
                  + INV_SCALE_Y(4.0f) * scale, 0.000001f);
            T_FEQ(font_quads[i].w, INV_SCALE_X(18.0f) * scale, 0.000001f);
            T_FEQ(font_quads[i].h, INV_SCALE_Y(24.0f) * scale, 0.000001f);
        }
        T_EQ(font_colors[0].g, layer ? 255 : 0);
    }
    font_test_scale = "1.0";
    ri = saved;
}

TEST(renderer_font, long_utf8_and_ascii_runs_wrap_on_glyph_boundaries) {
    check_font_rows("测试文字甲乙丙丁戊己庚辛", 4, DRAW_WORD_WRAP, "1", "444");
    check_font_rows("甲乙1000丙丁戊己庚辛", 5, DRAW_WORD_WRAP, "1.25", "444");
    check_font_rows("ABCDEFGHIJK", 4, DRAW_WORD_WRAP, "1", "443");
    check_font_rows("甲乙丙丁戊己", 4, 0, "1", "6");
}

TEST(renderer_font, word_spacing_breaks_and_colors_survive_wrapping) {
    check_font_rows("one two", 5, DRAW_WORD_WRAP, "1", "43");
    check_font_rows("a 1234", 5, DRAW_WORD_WRAP, "1", "24");
    check_font_rows("abcd ef", 4, DRAW_WORD_WRAP, "1", "42");
    check_font_rows("a  b", 4, DRAW_WORD_WRAP, "1", "4");
    check_font_rows("ab\n|N|cffff0000甲乙丙丁戊己庚辛|R|nOK", 4, DRAW_WORD_WRAP, "1", "20442");
    T_EQ(font_colors[2].g, 0);
    T_EQ(font_colors[9].g, 0);
    T_EQ(font_colors[10].g, 255);
}
