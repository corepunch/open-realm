#include "test.h"
#include "renderer/r_local.h"
#include "renderer/r_shader.h"
#include "games/warcraft-3/renderer/mdx/r_mdx.h"
#include "games/warcraft-3/renderer/r_world_colors.h"

wc3WorldColors_t r_wc3WorldColors;

struct render_globals tr;
refImport_t ri;
mdlx_state_t mdlx;
mat4_t node_matrices[MDX_MAX_NODES];
static uint32_t drawn[16], draw_count;
static uint32_t depth_mask_calls;

/* Keep material evaluation and submission intact; capture only the GPU boundary. */
#undef R_Call
static void TestRCall(cstring_t name) {
    if (!strcmp(name, "glDepthMask")) depth_mask_calls++;
}
#define R_Call(func, ...) TestRCall(#func)
#include "games/warcraft-3/renderer/mdx/r_mdx_geoset.c"

static bool world_capture;
static texture_t world_plain;
static texture_t const *world_bound[4];
static uint32_t world_bind_count, world_fog;
static vec4_t world_tint;
texture_t const *R_FindTextureByID(uint32_t id) {
    return world_capture && id == 153 ? &world_plain : NULL;
}
void R_BindTexture(texture_t const *tex, uint32_t unit) {
    if (!world_capture || unit != 0) return;
    if (world_bind_count < sizeof(world_bound) / sizeof(*world_bound))
        world_bound[world_bind_count] = tex;
    world_bind_count++;
    world_fog = mdlx.shader->state.fogEnable;
    world_tint = mdlx.shader->state.geosetColor;
}
void R_SetAlphaKeyState(bool enabled) { (void)enabled; }
texture_t const *R_W3CliffReplacementAt(float x, float y) { (void)x; (void)y; return NULL; }
void R_UploadShader(shaderProg_t *prog, void const *state) { (void)prog; (void)state; }
void R_StatsDraw(GLenum mode, uint32_t count, uint32_t instances) {
    (void)mode; (void)instances; T_ASSERT(draw_count < sizeof(drawn) / sizeof(*drawn)); drawn[draw_count++] = count;
}
void MDLX_GetModelKeytrackValue(mdxModel_t const *model, mdxKeyTrack_t const *track, uint32_t time, handle_t out) {
    (void)model; (void)track; (void)time; (void)out; T_ASSERT(false);
}
void MDLX_GetAnimatedColorTrackValue(mdxModel_t const *model, mdxKeyTrack_t const *track, uint32_t time, vec3_t *out) {
    (void)model; (void)track; (void)time; (void)out; T_ASSERT(false);
}
void MDLX_GetGeosetAnimationStaticColor(mdxGeosetAnim_t const *anim, vec3_t *out) { *out = anim->staticColor; }

TEST(mdx_geoset, alpha_work_classifies_opaque_tinted_blended_and_ribbons) {
    mdxMaterialLayer_t layers[2] = { { .blendMode = BLEND_MODE_NONE },
                                    { .blendMode = BLEND_MODE_ALPHAKEY } };
    mdxMaterial_t first = { .num_layers = 2, .layers = layers }, second = { 0 };
    mdxGeoset_t geoset = { 0 };
    mdxRibbonEmitter_t ribbon = { 0 };
    mdxModel_t model = { .materials = &first, .geosets = &geoset };
    renderEntity_t entity = { 0 };

    T_ASSERT(!MDLX_ModelHasAlphaWork(NULL, &model));
    T_ASSERT(!MDLX_ModelHasAlphaWork(&entity, NULL));
    T_ASSERT(!MDLX_ModelHasAlphaWork(&entity, &model));
    entity.tint = (color32_t){ .a = 0 }; /* An unset zero tint defaults white. */
    T_ASSERT(!MDLX_ModelHasAlphaWork(&entity, &model));
    entity.tint_valid = true;
    T_ASSERT(MDLX_ModelHasAlphaWork(&entity, &model));
    entity.tint = (color32_t){ .r = 255, .g = 255, .b = 255, .a = 255 };
    T_ASSERT(!MDLX_ModelHasAlphaWork(&entity, &model));
    entity.tint.a = 254; /* Nearly opaque still moves layers to alpha. */
    T_ASSERT(MDLX_ModelHasAlphaWork(&entity, &model));
    entity.tint_valid = false;
    entity.tint.a = 0;

    first.next = &second;
    second.layers = (mdxMaterialLayer_t[]){ { .blendMode = BLEND_MODE_ADD } };
    second.num_layers = 1;
    T_ASSERT(MDLX_ModelHasAlphaWork(&entity, &model));
    second.layers[0].blendMode = BLEND_MODE_MODULATE;
    T_ASSERT(MDLX_ModelHasAlphaWork(&entity, &model));
    second.layers[0].blendMode = BLEND_MODE_NONE;
    T_ASSERT(!MDLX_ModelHasAlphaWork(&entity, &model));
    first.layers[1].blendMode = BLEND_MODE_BLEND;
    T_ASSERT(MDLX_ModelHasAlphaWork(&entity, &model));
    first.layers[1].blendMode = BLEND_MODE_ALPHAKEY;

    model.ribbons = &ribbon;
    T_ASSERT(MDLX_ModelHasAlphaWork(&entity, &model));
    model.ribbons = NULL;
    T_ASSERT(!MDLX_ModelHasAlphaWork(&entity, &model));
}

TEST(mdx_geoset, portal_base_blends_before_additive_texture_at_same_priority) {
    /* ShimmeringPortal has filters 4, 3, 2 in this file order; the final filter-2
     * white disk must be drawn first or it hides the textured planes and cylinder. */
    BLEND_MODE modes[] = { BLEND_MODE_ADDALPHA, BLEND_MODE_ADD, BLEND_MODE_BLEND };
    mdxMaterialLayer_t layers[3]; mdxMaterial_t mats[3]; mdxGeoset_t geos[3];
    mdxTexture_t texture = {0}; modelProg_t shader = {0};
    mdxModel_t model = { .materials = mats, .geosets = geos, .textures = &texture, .num_textures = 1 };
    renderEntity_t entity = {0}; uint32_t vao = 1;
    FOR_LOOP(i, 3) {
        layers[i] = (mdxMaterialLayer_t){ .blendMode = modes[i], .staticAlpha = 1, .transformId = UINT32_MAX };
        mats[i] = (mdxMaterial_t){ .layers = &layers[i], .num_layers = 1, .next = i < 2 ? &mats[i+1] : NULL };
        geos[i] = (mdxGeoset_t){ .materialID = i, .num_triangles = i+1, .num_texcoordChannels = 1,
            .vaos = &vao, .vaos_count = 1, .next = i < 2 ? &geos[i+1] : NULL };
    }
    tr.render_phase = RENDER_PHASE_ALPHA; mdlx.shader = &shader; draw_count = 0; depth_mask_calls = 0;
    MDLX_RenderGeosets(&entity, &model);
    T_EQ(draw_count, 3); T_EQ(drawn[0], 3); T_EQ(drawn[1], 2); T_EQ(drawn[2], 1);
    T_EQ(depth_mask_calls, 7); /* Six layer-state calls plus one model-level reset. */

    /* Authored priority still dominates filter order. Equal filters keep file order. */
    mats[0].priority = -1; layers[1].blendMode = BLEND_MODE_BLEND; draw_count = 0;
    MDLX_RenderGeosets(&entity, &model);
    T_EQ(draw_count, 3); T_EQ(drawn[0], 1); T_EQ(drawn[1], 2); T_EQ(drawn[2], 3);
    /* Sort individual layers of mixed materials, rather than using one material filter. */
    mdxMaterialLayer_t mixed[2] = { layers[0], layers[2] };
    mats[0].priority = 0; mats[0].layers = mixed; mats[0].num_layers = 2;
    layers[1].blendMode = BLEND_MODE_ADD; draw_count = 0;
    MDLX_RenderGeosets(&entity, &model);
    T_EQ(draw_count, 4); T_EQ(drawn[0], 1); T_EQ(drawn[1], 3); T_EQ(drawn[2], 2); T_EQ(drawn[3], 1);

    /* Opaque layers retain their solid-pass ownership when a material also has an overlay. */
    mixed[1].blendMode = BLEND_MODE_NONE; tr.render_phase = RENDER_PHASE_SOLID; draw_count = 0;
    MDLX_RenderGeosets(&entity, &model);
    T_EQ(draw_count, 1); T_EQ(drawn[0], 1);
    tr.render_phase = RENDER_PHASE_ALPHA; draw_count = 0;
    MDLX_RenderGeosets(&entity, &model);
    T_EQ(draw_count, 3); T_EQ(drawn[0], 3); T_EQ(drawn[1], 2); T_EQ(drawn[2], 1);
    mdlx.shader = NULL;
}

TEST(mdx_geoset, world_color_indices_are_whole_decimal_texture_slots) {
    char const *bad[] = { NULL, "", " \t", "-1", "-0", "+1", "1 2", "1.5", "0x4", " 2x",
                          "16", "00016 ", "255", "4294967296", "184467440737095516160", "\xff" };
    T_EQ(WC3_WorldTextureIndex("0"), 0);
    T_EQ(WC3_WorldTextureIndex("\t 0007\r\n"), 7);
    T_EQ(WC3_WorldTextureIndex(" 15 "), MAX_TEAMS - 1);
    FOR_LOOP(i, sizeof(bad) / sizeof(*bad)) T_EQ(WC3_WorldTextureIndex(bad[i]), MAX_TEAMS);
}

static uint32_t world_allocs;
static handle_t WorldColorNoMemory(long size) {
    (void)size;
    ++world_allocs;
    return NULL;
}

/* Draw through production geoset selection and submission. Keep the viewer,
 * owner, actual team, synthetic palette and unrelated texture slots distinct. */
static renderEntity_t WorldColorUnit(void) {
    return (renderEntity_t){ .number = 97, .team = 6, .owner = 1,
        .flags = RF_UNIT | RF_FOW_REVEALER, .health = 190, .tint_valid = true,
        .tint = { 30, 90, 160, 255 }, .effect_flags = 0x121 };
}

static wc3WorldColors_t const world_palette = { .player = 9, .ally = 7, .enemy = 3, .active = true };

static void CheckWorldColor(renderEntity_t unit, uint32_t viewer, uint16_t variant,
                            uint32_t rdflags, wc3WorldColors_t palette, uint32_t expected) {
    struct render_globals const saved_tr = tr;
    refImport_t const saved_ri = ri;
    wc3WorldColors_t const saved_palette = r_wc3WorldColors;
    modelProg_t *saved_shader = mdlx.shader;
    modelProg_t shader = { 0 };
    texture_t colors[MAX_TEAMS] = { 0 }, glows[MAX_TEAMS] = { 0 }, skin = { 0 };
    mdxTexture_t textures[] = { { .replaceableID = TEXREPL_TEAMCOLOR },
                                { .replaceableID = TEXREPL_TEAMGLOW },
                                { .replaceableID = 21 }, { .texid = 153 } };
    mdxMaterialLayer_t layers[MDLX_STACK_DRAW_ORDER + 1] = { 0 };
    mdxMaterial_t material = { .layers = layers, .num_layers = 4 };
    uint32_t vao = 1;
    mdxGeoset_t geo = { .num_triangles = 3, .num_texcoordChannels = 1, .vaos = &vao, .vaos_count = 1 };
    mdxModel_t model = { .materials = &material, .geosets = &geo, .textures = textures, .num_textures = 4 };
    unsigned char before[sizeof(unit)];
    unit.skin = &skin;
    unit.skin_slot = 21;
    memcpy(before, &unit, sizeof(unit));
    tr.viewDef = (viewDef_t){ .player = viewer, .game_variant = variant, .rdflags = rdflags,
                              .entities = &unit, .num_entities = 1, .fogEnable = true };
    FOR_LOOP(i, MAX_TEAMS) {
        tr.texture[TEX_TEAM_COLOR + i] = &colors[i];
        tr.texture[TEX_TEAM_GLOW + i] = &glows[i];
    }
    r_wc3WorldColors = palette;
    ri.MemAlloc = WorldColorNoMemory;
    mdlx.shader = &shader;
    world_capture = true;
    /* Solid, sorted alpha and allocation-failure alpha. Padding layers are
     * opaque, hence excluded from the last pass even on its unsorted path. */
    FOR_LOOP(pass, 3) {
        tr.render_phase = pass == 0 ? RENDER_PHASE_SOLID : RENDER_PHASE_ALPHA;
        material.num_layers = pass == 2 ? MDLX_STACK_DRAW_ORDER + 1 : 4;
        FOR_LOOP(i, 4) {
            layers[i] = (mdxMaterialLayer_t){ .textureId = i, .staticAlpha = 1, .transformId = UINT32_MAX,
                .blendMode = pass == 0 ? BLEND_MODE_NONE : BLEND_MODE_BLEND };
        }
        world_bind_count = draw_count = world_allocs = 0;
        MDLX_RenderGeosets(&unit, &model);
        T_EQ(world_allocs, pass == 2 ? 1u : 0u);
        T_EQ(draw_count, 4);
        T_EQ(world_bind_count, 4);
        T_EQ(world_bound[0], &colors[expected]);
        T_EQ(world_bound[1], &glows[expected]);
        T_EQ(world_bound[2], &skin);
        T_EQ(world_bound[3], &world_plain);
        T_EQ(world_fog, 1);
        T_FEQ(world_tint.x, BYTE2FLOAT(30), 0.00001f);
        T_FEQ(world_tint.y, BYTE2FLOAT(90), 0.00001f);
        T_FEQ(world_tint.z, BYTE2FLOAT(160), 0.00001f);
        T_EQ(memcmp(before, &unit, sizeof(unit)), 0);
        T_EQ(tr.viewDef.player, viewer);
        T_EQ(tr.viewDef.game_variant, variant);
        T_EQ(tr.viewDef.rdflags, rdflags);
        T_ASSERT(tr.viewDef.fogEnable);
        T_EQ(tr.texture[TEX_TEAM_COLOR + 6], &colors[6]);
        T_EQ(tr.texture[TEX_TEAM_GLOW + 6], &glows[6]);
    }
    /* Non-body draw on the same frame must still bind the original team. */
    vertex_t verts[3] = { 0 };
    material.num_layers = 2;
    world_bind_count = draw_count = 0;
    MDLX_DrawRibbonVerts(&model, verts, 3, &material, unit.team);
    T_EQ(draw_count, 2);
    T_EQ(world_bind_count, 2);
    T_EQ(world_bound[0], &colors[6]);
    T_EQ(world_bound[1], &glows[6]);
    world_capture = false;
    memset(world_bound, 0, sizeof(world_bound));
    mdlx.shader = saved_shader;
    r_wc3WorldColors = saved_palette;
    tr = saved_tr;
    ri = saved_ri;
}

TEST(mdx_geoset, world_color_uses_recipient_relation_without_mutating_owner_or_team) {
    renderEntity_t unit = WorldColorUnit();
    CheckWorldColor(unit, 1, 2, 0, world_palette, 9);
    unit.flags |= RF_HOSTILE | RF_ALLIED;
    CheckWorldColor(unit, 1, 2, 0, world_palette, 9); /* Owner takes priority. */
    struct { uint32_t flags, expect; } cases[] = {
        { RF_ALLIED, 7 }, { RF_ALLIED | RF_NEUTRAL, 7 }, { RF_HOSTILE, 3 },
        { RF_HOSTILE | RF_NO_FOGOFWAR, 3 }, { 0, 6 }, { RF_NEUTRAL, 6 },
        { RF_HOSTILE | RF_NEUTRAL, 6 }, { RF_ALLIED | RF_HOSTILE, 6 }
    };
    FOR_LOOP(i, sizeof(cases) / sizeof(*cases)) {
        unit = WorldColorUnit();
        unit.owner = 11;
        unit.flags |= cases[i].flags;
        CheckWorldColor(unit, 1, 2, 0, world_palette, cases[i].expect);
    }
}

TEST(mdx_geoset, world_color_requires_playable_slots_world_body_and_world_mode) {
    renderEntity_t unit = WorldColorUnit();
    uint32_t screens[] = { RDF_NOWORLDMODEL, RDF_USE_ENTITY_CAMERA, RDF_UI_SPRITE };
    uint32_t excluded[] = { RF_BUILDING, RF_PORTRAIT_LIGHTING, RF_HIDDEN };
    uint16_t modes[] = { 0, 1, 3, UINT16_MAX };
    FOR_LOOP(i, sizeof(modes) / sizeof(*modes)) CheckWorldColor(unit, 1, modes[i], 0, world_palette, 6);
    FOR_LOOP(i, sizeof(screens) / sizeof(*screens)) CheckWorldColor(unit, 1, 2, screens[i], world_palette, 6);
    FOR_LOOP(i, sizeof(excluded) / sizeof(*excluded)) {
        renderEntity_t copy = unit;
        copy.flags |= excluded[i];
        CheckWorldColor(copy, 1, 2, 0, world_palette, 6);
    }
    unit.number = 0; /* The client model2 clone can still carry RF_UNIT. */
    CheckWorldColor(unit, 1, 2, 0, world_palette, 6);
    unit = WorldColorUnit();
    unit.attachment_entity = 51;
    CheckWorldColor(unit, 1, 2, 0, world_palette, 6);
    unit = WorldColorUnit();
    unit.flags &= ~RF_UNIT;
    CheckWorldColor(unit, 1, 2, 0, world_palette, 6);
    unit = WorldColorUnit();
    unit.flags |= RF_HOSTILE;
    CheckWorldColor(unit, 12, 2, 0, world_palette, 6);
    unit.owner = 12;
    CheckWorldColor(unit, 1, 2, 0, world_palette, 6);
    CheckWorldColor(unit, 12, 2, 0, world_palette, 6);
}

TEST(mdx_geoset, world_color_falls_back_for_inactive_or_invalid_palette) {
    wc3WorldColors_t palette = world_palette;
    renderEntity_t unit = WorldColorUnit();
    palette.active = false;
    CheckWorldColor(unit, 1, 2, 0, palette, 6);
    palette.active = true;
    palette.player = MAX_TEAMS - 1;
    CheckWorldColor(unit, 1, 2, 0, palette, MAX_TEAMS - 1);
    palette.player = MAX_TEAMS;
    CheckWorldColor(unit, 1, 2, 0, palette, 6);
    unit.flags |= RF_ALLIED;
    palette.ally = MAX_TEAMS + 1;
    CheckWorldColor(unit, 2, 2, 0, palette, 6);
    unit.flags &= ~RF_ALLIED;
    unit.flags |= RF_HOSTILE;
    palette.enemy = UINT8_MAX;
    CheckWorldColor(unit, 2, 2, 0, palette, 6);
}
