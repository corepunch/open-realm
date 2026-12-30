#include "test.h"
#include "renderer/r_local.h"
#include "renderer/r_game.h"
#include "renderer/r_emit.h"
#include "renderer/r_blp.h"
#include "games/warcraft-3/renderer/w3m/r_war3map.h"
#include "games/warcraft-3/renderer/mdx/r_mdx.h"
#include "renderer/r_shader.h"
#include <stdarg.h>
#include <stdlib.h>
#include <setjmp.h>

/* The WC3 minimap batching tests compile r_game.c in a separate headless
 * renderer translation unit. Capture the production submission geometry. */
uint32_t test_marker_batch_calls;
bool test_marker_batch_capture;
uint32_t test_marker_batch_counts[3];
uint32_t test_marker_batch_texture_ids[3];
vertex_t test_marker_batch_vertices[3][12];
void R_DrawImageBatch(texture_t const *texture, SHADERTYPE shader, BLEND_MODE blend,
                      float glow, float radial, bool has_clip, rect_t const *clip,
                      vertex_t const *vertices, uint32_t count, bool repeat) {
    if (!test_marker_batch_capture) return;
    T_EQ(shader, SHADER_UI);
    T_EQ(blend, BLEND_MODE_NONE);
    T_FEQ(glow, 0.0f, 0.001f);
    T_FEQ(radial, 0.0f, 0.001f);
    T_ASSERT(!has_clip && !clip && !repeat);
    T_ASSERT(texture && vertices && count && !(count % 6u));
    uint32_t slot = test_marker_batch_calls++;
    if (slot >= 3) return;
    test_marker_batch_counts[slot] = count;
    test_marker_batch_texture_ids[slot] = texture->texid;
    memcpy(test_marker_batch_vertices[slot], vertices, MIN(count, 12u) * sizeof(*vertices));
}

static cparticle_t emitted[16];
static uint32_t emit_count;
cparticle_t *R_SpawnParticle(void) {
    T_ASSERT(emit_count < 16);
    emitted[emit_count] = (cparticle_t){ .size_value_scale = 1, .size_time_scale = 1 };
    return &emitted[emit_count++];
}
texture_t const *MDLX_GetTexture(mdxModel_t const *model, uint32_t team, uint32_t tex, uint32_t repl, texture_t const *over, uint32_t slot) {
    (void)model; (void)team; (void)tex; (void)repl; (void)over; (void)slot; return NULL;
}
void MDLX_ReleaseSprites(mdxModel_t *model) { (void)model; }

/* The headless game-renderer harness links its own MDX_RenderModel stub; the
 * real classifier is covered by test-mdx-geoset, so provide its contract here
 * for the alpha-filter integration tests. */
bool MDLX_ModelHasAlphaWork(renderEntity_t const *entity, mdxModel_t const *model) {
    color32_t const color = (entity && (entity->tint_valid || entity->tint.a))
        ? entity->tint : COLOR32_WHITE;
    if (!entity || !model) return false;
    if (model->ribbons) return true;
    if (color.a != 255) return model->geosets != NULL;
    FOR_EACH_LIST(mdxMaterial_t, material, model->materials) {
        FOR_LOOP(i, material->num_layers)
            if (material->layers[i].blendMode >= BLEND_MODE_BLEND) return true;
    }
    return false;
}

/* Test-only counter in the real MDX sequence selector. */
void MDLX_TestResetSequenceSearches(void);
uint32_t MDLX_TestSequenceSearches(void);
void MDLX_TestResetKeyframeSearchStats(void);
uint32_t MDLX_TestKeyframeBoundSearches(void);
uint32_t MDLX_TestKeyframeSpanHits(void);
uint32_t MDLX_TestKeyframeBracketHits(void);
uint32_t MDLX_TestKeyframeBracketAdvances(void);
void MDLX_TestResetPoseTrackSamples(void);
uint32_t MDLX_TestPoseTrackSamples(void);
void MDLX_TestSetLocalPoseCache(bool enabled);
void MDLX_TestClearLocalPoseCacheOverride(void);
void MDLX_TestResetLocalPoseCacheHits(void);
uint32_t MDLX_TestLocalPoseCacheHits(void);

/* The pre-optimisation eight-corner implementation is intentionally kept
 * independent of the production support-point test. */
static int renderer_test_frustum_box_corners(frustum3_t const *frustum, box3_t const *box, mat4_t const *matrix) {
    vec3_t corners[8];
    for (int k = 0; k < 8; k++) {
        vec3_t local = {
            (k & 1) ? box->max.x : box->min.x,
            (k & 2) ? box->max.y : box->min.y,
            (k & 4) ? box->max.z : box->min.z,
        };
        corners[k] = Matrix4_multiply_vector3(matrix, &local);
    }
    for (int i = 0; i < FRUSTUM_NUM_PLANES; i++) {
        int any_inside = 0;
        for (int k = 0; k < 8; k++) {
            if (Plane3_MultiplyVector3(&frustum->planes[i], &corners[k]) > 0.0f) {
                any_inside = 1;
                break;
            }
        }
        if (!any_inside) return 0;
    }
    return 1;
}

/* Independently preserve the pre-patch-47 corner order and > 0 rule.
 * This is deliberately not an invocation of the production fallback. */
static int renderer_test_frustum_aabox_corners(frustum3_t const *frustum, box3_t const *box) {
    vec3_t const corners[8] = {
        { box->min.x, box->min.y, box->min.z },
        { box->max.x, box->min.y, box->min.z },
        { box->min.x, box->max.y, box->min.z },
        { box->max.x, box->max.y, box->min.z },
        { box->min.x, box->min.y, box->max.z },
        { box->max.x, box->min.y, box->max.z },
        { box->min.x, box->max.y, box->max.z },
        { box->max.x, box->max.y, box->max.z },
    };
    for (int p = 0; p < FRUSTUM_NUM_PLANES; p++) {
        int any = 0;
        for (int k = 0; k < 8; k++) {
            if (Plane3_MultiplyVector3(&frustum->planes[p], &corners[k]) > 0.0f) {
                any = 1;
                break;
            }
        }
        if (!any) return 0;
    }
    return 1;
}

TEST(renderer_model, axis_aligned_frustum_box_matches_all_corners) {
    mat4_t projection;
    frustum3_t frustum;
    Matrix4_identity(&projection);
    Frustum_Calculate(&projection, &frustum);

    /* Real frustum planes and deterministic boxes exercising all six faces,
     * different extents, inside/outside/overlap, and zero-area axes. */
    for (int i = 0; i < 864; i++) {
        box3_t box;
        float const cx = ((i * 37) % 89 - 44) * 0.095f;
        float const cy = ((i * 47) % 83 - 41) * 0.099f;
        float const cz = ((i * 59) % 79 - 39) * 0.103f;
        float const dx = (i % 7) * 0.41f;
        float const dy = ((i / 7) % 8) * 0.32f;
        float const dz = ((i / 13) % 6) * 0.25f;
        box.min = (vec3_t){cx - dx, cy - dy, cz - dz};
        box.max = (vec3_t){cx + dx, cy + dy, cz + dz};
        T_EQ(Frustum_ContainsAABox(&frustum, &box),
             renderer_test_frustum_aabox_corners(&frustum, &box));
    }

    /* Synthetic oblique planes catch wrong support-axis selection and
     * cancellation when the farthest corner differs from plane to plane. */
    for (int p = 0; p < FRUSTUM_NUM_PLANES; p++) {
        frustum.planes[p].a = ((p * 7) % 9 - 4) * 0.27f;
        frustum.planes[p].b = ((p * 5) % 11 - 5) * 0.16f;
        frustum.planes[p].c = ((p * 3) % 7 - 3) * 0.31f;
        frustum.planes[p].d = ((p * 13) % 7 - 3) * 0.12f;
    }
    for (int i = 0; i < 864; i++) {
        float const x = ((i * 31) % 41 - 20) * 0.2f;
        float const y = ((i * 17) % 43 - 21) * 0.18f;
        float const z = ((i * 23) % 47 - 23) * 0.11f;
        box3_t const box = {
            .min = { x, y, z },
            .max = { x + (i % 11) * 0.39f,
                     y + (i % 9) * 0.28f, z + (i % 13) * 0.21f },
        };
        T_EQ(Frustum_ContainsAABox(&frustum, &box),
             renderer_test_frustum_aabox_corners(&frustum, &box));
    }
}

TEST(renderer_model, axis_aligned_frustum_box_preserves_contact_and_invalid_values) {
    frustum3_t frustum;
    mat4_t projection;
    Matrix4_identity(&projection);
    Frustum_Calculate(&projection, &frustum);

    /* Strict > 0: a box which just touches a plane can be outside. Exercise
     * either side of all three axes, including rounding to the same float. */
    for (int axis = 0; axis < 3; axis++) {
        for (int sign = -1; sign <= 1; sign += 2) {
            for (int step = -8; step <= 8; step++) {
                box3_t box = { .min = {-0.5f, -0.5f, -0.5f},
                               .max = { 0.5f, 0.5f, 0.5f} };
                float const contact = sign * 1.0f + step * 0.00000012f;
                if (axis == 0) box.min.x = box.max.x = contact;
                if (axis == 1) box.min.y = box.max.y = contact;
                if (axis == 2) box.min.z = box.max.z = contact;
                T_EQ(Frustum_ContainsAABox(&frustum, &box),
                     renderer_test_frustum_aabox_corners(&frustum, &box));
            }
        }
    }

    box3_t specials[] = {
        { .min = {-1, -1, -1}, .max = {1, 1, 1} },
        { .min = {2, -1, -1}, .max = {-2, 1, 1} }, /* inverted */
        { .min = {-INFINITY, -1, -1}, .max = {1, 1, 1} },
        { .min = {-1, -1, -1}, .max = {INFINITY, 1, 1} },
        { .min = {NAN, -1, -1}, .max = {1, 1, 1} },
        { .min = {-1, -1, -1}, .max = {1, NAN, 1} },
        { .min = {-1.0e30f, -1.0e30f, -1.0e30f},
          .max = {1.0e30f, 1.0e30f, 1.0e30f} },
        { .min = {-1.0e-30f, -1.0e-30f, -1.0e-30f},
          .max = {1.0e-30f, 1.0e-30f, 1.0e-30f} },
    };
    for (size_t i = 0; i < sizeof(specials) / sizeof(specials[0]); i++) {
        T_EQ(Frustum_ContainsAABox(&frustum, &specials[i]),
             renderer_test_frustum_aabox_corners(&frustum, &specials[i]));
    }
    /* Invalid plane values also must use the original corner comparisons. */
    for (int which = 0; which < 3; which++) {
        frustum3_t changed = frustum;
        changed.planes[0].a = which == 0 ? NAN : (which == 1 ? INFINITY : -INFINITY);
        T_EQ(Frustum_ContainsAABox(&changed, &specials[0]),
             renderer_test_frustum_aabox_corners(&changed, &specials[0]));
    }
}

TEST(renderer_model, affine_frustum_box_matches_corner_test_across_rotations_and_boundaries) {
    mat4_t camera;
    frustum3_t frustum;
    box3_t box = { .min = { -1.0f, -0.75f, -0.5f }, .max = { 1.0f, 0.75f, 0.5f } };
    Matrix4_identity(&camera);
    Frustum_Calculate(&camera, &frustum);

    /* Cover all sides of the frustum, reflected axes, nonuniform scales,
     * off-centre positions, non-orthogonal rotations, and large extents. */
    for (int k = 0; k < 420; k++) {
        mat4_t model;
        vec3_t angles = { (k * 17) % 360, (k * 37) % 360, (k * 53) % 360 };
        vec3_t scale = {
            (k & 1) ? -1.3f : 0.65f,
            (k & 2) ? 2.5f : 0.8f,
            (k & 4) ? 0.5f : 1.7f,
        };
        Matrix4_identity(&model);
        Matrix4_rotate(&model, &angles, ROTATE_XYZ);
        Matrix4_scale(&model, &scale);
        model.v[12] = ((k * 19) % 51 - 25) * 0.12f;
        model.v[13] = ((k * 23) % 47 - 23) * 0.14f;
        model.v[14] = ((k * 29) % 43 - 21) * 0.11f;
        T_EQ(Frustum_ContainsBox(&frustum, &box, &model),
             renderer_test_frustum_box_corners(&frustum, &box, &model));
    }
    for (int face = 0; face < 3; face++) {
        for (int sign = -1; sign <= 1; sign += 2) {
            for (int delta = -2; delta <= 2; delta++) {
                mat4_t model;
                Matrix4_identity(&model);
                model.v[12 + face] = sign * (1.0f + (face == 0 ? 1.0f : (face == 1 ? .75f : .5f))) +
                    delta * .000001f;
                T_EQ(Frustum_ContainsBox(&frustum, &box, &model),
                     renderer_test_frustum_box_corners(&frustum, &box, &model));
            }
        }
    }
    /* The projective path must keep the homogeneous-divide behaviour. */
    Matrix4_perspective(&camera, 60.0f, 1.4f, 0.1f, 80.0f);
    box.min.z = -6.0f; box.max.z = -4.0f;
    T_EQ(Frustum_ContainsBox(&frustum, &box, &camera),
         renderer_test_frustum_box_corners(&frustum, &box, &camera));
}

TEST(renderer_model, affine_frustum_box_preserves_inverted_bounds) {
    mat4_t matrix;
    frustum3_t frustum;
    Matrix4_identity(&matrix);
    Frustum_Calculate(&matrix, &frustum);
    /* An authored box can have reversed endpoints. The old corner test
     * visits both endpoints; the support-point shortcut requires ordering. */
    for (unsigned axes = 1; axes < 8; axes++) {
        box3_t box = { .min = {-2, -2, -2}, .max = {2, 2, 2} };
        if (axes & 1) { box.min.x = 2; box.max.x = -2; }
        if (axes & 2) { box.min.y = 2; box.max.y = -2; }
        if (axes & 4) { box.min.z = 2; box.max.z = -2; }
        T_EQ(renderer_test_frustum_box_corners(&frustum, &box, &matrix), 1);
        T_EQ(Frustum_ContainsBox(&frustum, &box, &matrix), 1);
    }
}

static char shader_src[16384];
static void reset_shader(void);
static rect_t backdrop_uv, backdrop_rect;
static bool backdrop_repeat;
static uint32_t backdrop_calls, backdrop_opaque_calls;
static size2_t backdrop_size = {256, 64};

TEST(renderer_model, mdx_transparent_layers_run_after_water_and_tinted_opaque_layers_move_too) {
    T_ASSERT(MDLX_RenderPhaseIncludesPass(RENDER_PHASE_SOLID, false, false));
    T_ASSERT(!MDLX_RenderPhaseIncludesPass(RENDER_PHASE_SOLID, true, false));
    T_ASSERT(!MDLX_RenderPhaseIncludesPass(RENDER_PHASE_SOLID, false, true));
    T_ASSERT(!MDLX_RenderPhaseIncludesPass(RENDER_PHASE_ALPHA, false, false));
    T_ASSERT(MDLX_RenderPhaseIncludesPass(RENDER_PHASE_ALPHA, true, false));
    T_ASSERT(MDLX_RenderPhaseIncludesPass(RENDER_PHASE_ALPHA, false, true));
    T_ASSERT(MDLX_RenderPhaseIncludesPass(RENDER_PHASE_LIGHTS, false, false));
}

/* Capture the real shader source submission without requiring a window in the unit suite. */
static void BZ_TestShaderSource(GLuint shader, GLsizei count, GLchar const *const *strings, GLint const *lengths) {
    size_t used = 0;
    (void)shader;
    FOR_LOOP(i, count) {
        size_t size = lengths && lengths[i] >= 0 ? (size_t)lengths[i] : strlen(strings[i]);
        T_ASSERT(used + size < sizeof(shader_src));
        memcpy(shader_src + used, strings[i], size); used += size;
    }
    shader_src[used] = 0;
}
/* Mock only GL submission/status calls; shader creation and cache logic stay production code. */
static struct {
    GLenum fail;
    GLint logsize;
    int creates, links, uses, logs, deleted, uploads, exitcode;
    bool noalloc;
    handle_t memory;
} shader_test;
static jmp_buf shader_exit;
static GLuint BZ_TestCreateShader(GLenum type) { shader_test.creates++; return type; }
static GLuint BZ_TestCreateProgram(void) { return GL_LINK_STATUS; }
static void BZ_TestCompileShader(GLuint obj) { (void)obj; }
static void BZ_TestAttachShader(GLuint obj, GLuint shader) { (void)obj; (void)shader; }
static void BZ_TestBindAttrib(GLuint obj, GLuint idx, GLchar const *name) { (void)obj; (void)idx; (void)name; }
static void BZ_TestLinkProgram(GLuint obj) { (void)obj; shader_test.links++; }
static void BZ_TestUseProgram(GLuint obj) { (void)obj; shader_test.uses++; }
static void BZ_TestDeleteShader(GLuint obj) { (void)obj; shader_test.deleted++; }
static GLint BZ_TestUniformLocation(GLuint obj, GLchar const *name) { (void)obj; (void)name; return 0; }
static struct { int calls, width, integer; GLsizei count; GLboolean transpose; float data[2048]; } upload;
static void capture_float(int width, GLsizei count, GLfloat const *val) {
    upload.calls++; upload.width = width; upload.count = count;
    memcpy(upload.data, val, width * count * sizeof(float));
}
static void BZ_TestUniform1i(GLint loc, GLint val) { (void)loc; upload.calls++; upload.integer = val; }
static void BZ_TestUniform1iv(GLint loc, GLsizei n, GLint const *v) { (void)n; BZ_TestUniform1i(loc, *v); }
static void BZ_TestUniform2iv(GLint loc, GLsizei n, GLint const *v) { (void)n; BZ_TestUniform1i(loc, v[1]); }
static void BZ_TestUniform1fv(GLint loc, GLsizei n, GLfloat const *v) { (void)loc; capture_float(1, n, v); }
static void BZ_TestUniform2fv(GLint loc, GLsizei n, GLfloat const *v) { (void)loc; capture_float(2, n, v); }
static void BZ_TestUniform3fv(GLint loc, GLsizei n, GLfloat const *v) { (void)loc; capture_float(3, n, v); }
static void BZ_TestUniform4fv(GLint loc, GLsizei n, GLfloat const *v) { (void)loc; capture_float(4, n, v); }
static void BZ_TestUniformMatrix3(GLint loc, GLsizei count, GLboolean transpose, GLfloat const *val) {
    (void)loc; capture_float(9, count, val); upload.transpose = transpose;
}
static void BZ_TestUniformMatrix4(GLint loc, GLsizei count, GLboolean transpose, GLfloat const *val) {
    (void)loc; capture_float(16, count, val); upload.transpose = transpose; shader_test.uploads++;
}
static int deleted_programs;
static void BZ_TestDeleteProgram(GLuint id) { (void)id; deleted_programs++; }
static void BZ_TestShaderStatus(GLuint obj, GLenum check, GLint *val) {
    *val = check == GL_INFO_LOG_LENGTH ? shader_test.logsize : obj != shader_test.fail;
}
static void BZ_TestShaderLog(GLuint obj, GLsizei size, GLsizei *length, GLchar *log) {
    (void)obj; (void)length; shader_test.logs++;
    snprintf(log, size, "mock driver rejection");
}
static void *BZ_TestShaderMalloc(size_t size) { return shader_test.noalloc && size == (size_t)shader_test.logsize ? NULL : malloc(size); }
static _Noreturn void BZ_TestShaderExit(int code) { shader_test.exitcode = code; longjmp(shader_exit, 1); }
#define glShaderSource BZ_TestShaderSource
#define glCreateShader BZ_TestCreateShader
#define glCreateProgram BZ_TestCreateProgram
#define glCompileShader BZ_TestCompileShader
#define glAttachShader BZ_TestAttachShader
#define glBindAttribLocation BZ_TestBindAttrib
#define glLinkProgram BZ_TestLinkProgram
#define glUseProgram BZ_TestUseProgram
#define glDeleteShader BZ_TestDeleteShader
#define glGetUniformLocation BZ_TestUniformLocation
#define glUniform1i BZ_TestUniform1i
#define glUniform1iv BZ_TestUniform1iv
#define glUniform2iv BZ_TestUniform2iv
#define glUniform1fv BZ_TestUniform1fv
#define glUniform2fv BZ_TestUniform2fv
#define glUniform3fv BZ_TestUniform3fv
#define glUniform4fv BZ_TestUniform4fv
#define glDeleteProgram BZ_TestDeleteProgram
#define glUniformMatrix3fv BZ_TestUniformMatrix3
#define glUniformMatrix4fv BZ_TestUniformMatrix4
#define glGetShaderiv BZ_TestShaderStatus
#define glGetProgramiv BZ_TestShaderStatus
#define glGetShaderInfoLog BZ_TestShaderLog
#define glGetProgramInfoLog BZ_TestShaderLog
#define malloc BZ_TestShaderMalloc
#define Sys_Exit BZ_TestShaderExit
#include "renderer/r_shader.c"
static void test_shader_source(GLuint stage, shader_desc_t const *desc, bool vertex, char const *defines) {
    gs_options_t options = R_ShaderOptions(defines);
    T_ASSERT(gs_source(stage, desc, vertex, &options));
}
#undef glShaderSource
#undef glCreateShader
#undef glCreateProgram
#undef glCompileShader
#undef glAttachShader
#undef glBindAttribLocation
#undef glLinkProgram
#undef glUseProgram
#undef glDeleteShader
#undef glGetUniformLocation
#undef glUniform1i
#undef glUniform1iv
#undef glUniform2iv
#undef glUniform1fv
#undef glUniform2fv
#undef glUniform3fv
#undef glUniform4fv
#undef glDeleteProgram
#undef glUniformMatrix3fv
#undef glUniformMatrix4fv
#undef glGetShaderiv
#undef glGetProgramiv
#undef glGetShaderInfoLog
#undef glGetProgramInfoLog
#undef malloc
#undef Sys_Exit

refImport_t ri;
void R_ClearEntityCameraParticleScenes(void) {}
struct render_globals tr;
static uint32_t load_count, release_count, register_count;
static bool fail_load, fail_scoped_load, touch_during_registration;
static PATHSTR last_model_load;
static uint32_t spawn_count;
static texture_t *texture_load_result;
static PATHSTR last_texture_load;
static GLenum upload_format, upload_internal;
static color32_t upload_pixel;
static uint32_t upload_count;
static void const *upload_data;
static struct { GLsizei width, height; GLint level; color32_t pixels[128]; } upload_mips[16];
static cstring_t test_version = "3.1", test_extension = "";
static uint32_t alloc_count, free_count, ext_count;
static int test_alloc_fail_after = -1;
static bool cache_minimap_textures;
static bool minimap_test_saw_streamed_override;
static uint32_t next_minimap_texture_id;
static handle_t minimap_test_base_archive, minimap_test_map_archive;
static uint8_t *minimap_test_map_data;
static bool minimap_test_read_map_skin;
static int test_minimap_fs_read(cstring_t path, void **buffer);
void R_TestProductionRegisterMap(cstring_t mapFileName);

static GLubyte const *test_glstring(GLenum name) { (void)name; return (GLubyte const *)test_version; }
static SDL_bool test_hasext(char const *name) { ext_count++; return !strcmp(name, test_extension) ? SDL_TRUE : SDL_FALSE; }

/* Capture the actual GL upload contract without requiring a display or a particular GL backend. */
static void test_teximage(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, void const *data) {
    (void)target; (void)border;
    if (upload_count < 16 && data && w * h <= 128) {
        upload_mips[upload_count].width = w; upload_mips[upload_count].height = h;
        upload_mips[upload_count].level = level;
        memcpy(upload_mips[upload_count].pixels, data, w * h * sizeof(color32_t));
    }
    T_EQ(type, GL_UNSIGNED_BYTE);
    upload_format = format; upload_internal = internal; upload_data = data; upload_count++;
    if (data) upload_pixel = *(color32_t const *)data;
}
static void test_gentex(GLsizei n, GLuint *ids) { while (n--) *ids++ = 99; }
static uint32_t texture_bind_calls, texture_active_calls;
static GLenum texture_last_unit, texture_last_target;
static GLuint texture_last_id;
static void test_activetex(GLenum texture) { texture_active_calls++; texture_last_unit = texture; }
static void test_bindtex(GLenum target, GLuint id) {
    texture_bind_calls++; texture_last_target = target; texture_last_id = id;
}
static void test_texparam(GLenum target, GLenum name, GLint value) { (void)target; (void)name; (void)value; }
static uint32_t texture_delete_count;
static void test_deletetex(GLsizei n, GLuint const *ids) { (void)ids; texture_delete_count += n; }
#undef glTexImage2D
#undef glGenTextures
#undef glBindTexture
#undef glActiveTexture
#undef glTexParameteri
#undef glDeleteTextures
#define glTexImage2D test_teximage
#define glGenTextures test_gentex
#define glBindTexture test_bindtex
#define glActiveTexture test_activetex
#define glTexParameteri test_texparam
#define glDeleteTextures test_deletetex
#undef glGetString
#define glGetString test_glstring
#define SDL_GL_ExtensionSupported test_hasext
#include "renderer/r_texture.c"
#include "renderer/r_blp1.c"
#include "renderer/r_blp2.c"
#include "renderer/r_pcx.c"
#include "renderer/r_dds.c"
#undef glActiveTexture

TEST(renderer_texture, binding_cache_keeps_units_separate_and_invalidates_deleted_ids) {
    uint32_t requests, skipped, binds, units;
    GLuint id = 12;
    R_SetTextureBindingCacheEnabled(true);
    R_InvalidateTextureBindingCache();
    R_GetTextureBindingCacheStats(NULL, NULL, NULL, NULL);
    texture_bind_calls = texture_active_calls = 0;
    R_ActiveTexture(GL_TEXTURE0);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    R_ActiveTexture(GL_TEXTURE1);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    R_ActiveTexture(GL_TEXTURE0);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    T_EQ(texture_last_unit, GL_TEXTURE0);
    T_EQ(texture_last_target, GL_TEXTURE_2D);
    T_EQ(texture_last_id, id);
    T_EQ(texture_bind_calls, 2u);

    R_DeleteGLTextures(1, &id);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    T_EQ(texture_bind_calls, 3u);
    R_SetTextureBindingCacheEnabled(false);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    T_EQ(texture_bind_calls, 5u);
    R_SetTextureBindingCacheEnabled(true);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    T_EQ(texture_bind_calls, 5u);
    R_InvalidateTextureBindingCache();
    R_ActiveTexture(GL_TEXTURE0);
    R_BindGLTexture(GL_TEXTURE_2D, id);
    T_EQ(texture_bind_calls, 6u);
    R_GetTextureBindingCacheStats(&requests, &skipped, &binds, &units);
    T_EQ(requests, 9u); T_EQ(skipped, 3u); T_EQ(binds, 6u);
    T_EQ(units, 4u); T_EQ(texture_active_calls, 4u);
    R_InvalidateTextureBindingCache();
}

static struct { uint32_t calls, first, count, instances, stats_count, stats_instances; } draw_test;
void R_StatsDraw(GLenum mode, uint32_t count, uint32_t instances) {
    (void)mode; draw_test.stats_count = count; draw_test.stats_instances = instances;
}
static void test_genva(GLsizei n, GLuint *ids) { while (n--) *ids++ = 7; }
static void test_bindva(GLuint id) { (void)id; }
static void test_bindbuf(GLenum target, GLuint id) { (void)target; (void)id; }
static void test_enableattr(GLuint index) { (void)index; }
static struct { bool active; vec2_t data[3]; GLsizei stride; uintptr_t offset; int uploads; } uv_upload;
static void test_attrptr(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, void const *ptr) {
    (void)index; (void)size; (void)type; (void)normalized; (void)stride; (void)ptr;
    if (uv_upload.active && index == attrib_texcoord) { uv_upload.stride = stride; uv_upload.offset = (uintptr_t)ptr; }
}
static void test_divisor(GLuint index, GLuint divisor) { (void)index; (void)divisor; }
static void test_drawarrays(GLenum mode, GLint first, GLsizei count) {
    (void)mode; draw_test.calls++; draw_test.first = first; draw_test.count = count; draw_test.instances = 1;
}
static void test_drawarrays_inst(GLenum mode, GLint first, GLsizei count, GLsizei instances) {
    (void)mode; draw_test.calls++; draw_test.first = first; draw_test.count = count; draw_test.instances = instances;
}
static struct { uint32_t calls, full_count, range_count, range_first[128], range_vertices[128]; } ground_draw_test;
/* The production MDX loader uploads and frees geometry; intercept only GL
 * calls so these headless tests also run on macOS without a current context. */
static void test_bufdata(GLenum target, GLsizeiptr size, void const *data, GLenum usage) {
    (void)target; (void)size; (void)data; (void)usage;
    if (uv_upload.active && target == GL_ARRAY_BUFFER && size == sizeof(uv_upload.data)) {
        memcpy(uv_upload.data, data, size); uv_upload.uploads++;
    }
}
static void test_delete_ids(GLsizei count, GLuint const *ids) { (void)count; (void)ids; }
#define glGenBuffers test_genva
#define glBufferData test_bufdata
#define glDeleteBuffers test_delete_ids
#define glDeleteVertexArrays test_delete_ids
#define glGenVertexArrays test_genva
#define glBindVertexArray test_bindva
#define glBindBuffer test_bindbuf
#define glEnableVertexAttribArray test_enableattr
#define glVertexAttribPointer test_attrptr
#define glVertexAttribDivisor test_divisor
#define glDrawArrays test_drawarrays
#define glDrawArraysInstanced test_drawarrays_inst
#include "renderer/r_buffer.c"
#include "games/warcraft-3/renderer/mdx/r_mdx_buffer.c"
#include "games/warcraft-3/renderer/mdx/r_mdx_load.c"
#undef cstring_t
#undef glGenBuffers
#undef glBufferData
#undef glDeleteBuffers
#undef glDeleteVertexArrays
#undef glGenVertexArrays
#undef glBindVertexArray
#undef glBindBuffer
#undef glEnableVertexAttribArray
#undef glVertexAttribPointer
#undef glVertexAttribDivisor
#undef glDrawArrays
#undef glDrawArraysInstanced

static handle_t test_alloc(long size) {
    alloc_count++;
    if (test_alloc_fail_after == 0) { test_alloc_fail_after = -1; return NULL; }
    if (test_alloc_fail_after > 0) test_alloc_fail_after--;
    return calloc(1, (size_t)size);
}
static void test_free(handle_t memory) { free_count++; free(memory); }
static void test_error(cstring_t format, ...) { (void)format; T_ASSERT(false); }
static void test_spawn(void *context) { (*(uint32_t *)context)++; }

texture_t *R_LoadTexture(cstring_t filename) {
    snprintf(last_texture_load, sizeof(last_texture_load), "%s", filename);
    if (cache_minimap_textures) {
        PATHSTR resolved;
        void *file = NULL;
        cstring_t path = filename;
        if (strstr(filename, "minimap_hero.blp")) minimap_test_saw_streamed_override = r_load_streamed;
        if (R_MapAssetCandidate(filename, resolved, sizeof(resolved)) && test_minimap_fs_read(resolved, &file) >= 0) {
            free(file); file = NULL; path = resolved;
        }
        texture_t *texture = R_FindLoadedTexture(path);
        if (texture) return texture;
        if (test_minimap_fs_read(path, &file) < 0)
            return tr.texture[TEX_PLACEHOLDER];
        free(file);
        texture = test_alloc(sizeof(*texture));
        texture->texid = ++next_minimap_texture_id;
        R_CacheLoadedTexture(path, texture);
        return texture;
    }
    return texture_load_result;
}

static mdxModel_t *cliff_model;
static bool use_production_model_loader;
extern model_t *R_TestProductionLoadModel(cstring_t filename);
extern void R_TestProductionReleaseModel(model_t *model);
void R_TestUseProductionModelLoader(bool enabled) { use_production_model_loader = enabled; }
cstring_t R_TestLastTextureLoad(void) { return last_texture_load; }
void R_TestSetTextureLoadResult(texture_t *texture) { texture_load_result = texture; }

model_t *R_LoadModel(cstring_t filename) {
    load_count++;
    snprintf(last_model_load, sizeof(last_model_load), "%s", filename ? filename : "");
    if (fail_load || (fail_scoped_load &&
        (strstr(last_model_load, ".w3m\\") || strstr(last_model_load, ".w3x\\")))) return NULL;
    if (use_production_model_loader && strstr(last_model_load, "TestUI\\Models\\quad_sprite.mdx"))
        return R_TestProductionLoadModel(filename);
    model_t *model = test_alloc(sizeof(model_t));
    if (cliff_model) { model->modeltype = ID_MDLX; model->mdx = cliff_model; }
    return model;
}

void R_ReleaseModel(model_t *model) {
    if (use_production_model_loader && model && model->modeltype == ID_MDLX && model->mdx) {
        R_TestProductionReleaseModel(model);
        return;
    }
    release_count++; test_free(model);
}

static bool test_mpq_read(handle_t archive, cstring_t path, void **buffer, uint32_t *size_out) {
    handle_t file = NULL;
    uint32_t size, read = 0;
    if (!archive || !SFileOpenFileEx(archive, path, 0, &file)) return false;
    size = SFileGetFileSize(file, NULL);
    *buffer = malloc((size_t)size + 1);
    if (!*buffer || !SFileReadFile(file, *buffer, size, &read, NULL) || read != size) {
        free(*buffer); *buffer = NULL; SFileCloseFile(file); return false;
    }
    ((uint8_t *)*buffer)[size] = 0;
    if (size_out) *size_out = size;
    SFileCloseFile(file);
    return true;
}

static int test_minimap_fs_read(cstring_t path, void **buffer) {
    cstring_t file_path = path;
    handle_t archive = minimap_test_base_archive;
    uint32_t size = 0;
    *buffer = NULL;
    if (!strncasecmp(path, "Maps\\MapOverlay.w3x\\", 20)) {
        file_path = path + 20;
        archive = minimap_test_map_archive;
        if (!strcasecmp(file_path, "war3mapSkin.txt")) minimap_test_read_map_skin = true;
    }
    if (!test_mpq_read(archive, file_path, buffer, &size)) return -1;
    return (int)size;
}

static void test_minimap_fs_free(void *buffer) { free(buffer); }
void R_WeatherRegisterMap(void) {}
void R_LightningRegisterMap(void) {}
void R_RegisterMap(cstring_t map) {
    if (map && (strstr(map, ".w3m") || strstr(map, ".w3x"))) R_SetMapAssetScope(map);
    else R_SetMapAssetScope(NULL);
    register_count++;
    if (touch_during_registration) R_LoadRegisteredModel("models/touched.mdx");
}

static void reset_registry(void) {
    R_ShutdownModels();
    ri.MemAlloc = test_alloc; ri.MemFree = test_free; ri.error = test_error;
    load_count = release_count = register_count = 0;
    fail_load = fail_scoped_load = touch_during_registration = false;
    last_model_load[0] = '\0';
}

static texture_t *reset_texture_registry(void) {
    R_ShutdownTextureCache();
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    r_load_streamed = false; r_stream_generation = 0; texture_delete_count = 0;
    return test_alloc(sizeof(texture_t));
}

static rImageCacheEntry_t *test_texture_entry(cstring_t name) {
    for (rImageCacheEntry_t *entry = r_image_cache; entry; entry = entry->next)
        if (!strcasecmp(entry->name, name)) return entry;
    return NULL;
}

/* A bone pose samples several tracks at the same two animation times.
 * Compare the actual bound matrices while asserting that each time resolves
 * its authored sequence only once, regardless of the number of tracks/nodes. */
TEST(renderer_model, mdx_bone_pose_resolves_each_sequence_once_per_bind) {
    uint8_t translation_storage[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(vec3_t))] = { 0 };
    uint8_t scale_storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = { 0 };
    mdxKeyTrack_t *translation = (mdxKeyTrack_t *)translation_storage;
    mdxKeyTrack_t *scale = (mdxKeyTrack_t *)scale_storage;
    mdxNode_t nodes[3] = { 0 };
    mdxSequence_t sequences[2] = { { .interval = { 100, 200 } }, { .interval = { 200, 300 } } };
    mdxModel_t model = { .sequences = sequences, .num_sequences = 2, .num_nodes = 3 };
    mat4_t transform;
    float const saved_lerp = tr.viewDef.lerpfrac;
    vec3_t const positions[2] = { {10, 0, 0}, {20, 0, 0} };
    vec3_t const unit_scale = { 1, 1, 1 };

    translation->keyframeCount = 2; translation->datatype = TDATA_FLOAT3;
    translation->linetype = TRACK_LINEAR; translation->globalSeqId = UINT32_MAX;
    FOR_LOOP(i, 2) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)translation->values + i * (sizeof(int) + sizeof(vec3_t)));
        key->time = 100 + 80 * i;
        memcpy(key->data, &positions[i], sizeof(positions[i]));
    }
    scale->keyframeCount = 1; scale->datatype = TDATA_FLOAT3;
    scale->linetype = TRACK_LINEAR; scale->globalSeqId = UINT32_MAX;
    ((mdxKeyFrame_t *)scale->values)->time = 100;
    memcpy(((mdxKeyFrame_t *)scale->values)->data, &unit_scale, sizeof(unit_scale));
    FOR_LOOP(i, 3) {
        nodes[i].node_id = i;
        nodes[i].parent_id = UINT32_MAX;
        nodes[i].translation = translation;
        nodes[i].scale = scale;
        model.nodes[i] = model.node_list[i] = &nodes[i];
    }
    Matrix4_identity(&transform);
    tr.viewDef.lerpfrac = 0.5f;

    MDLX_TestResetSequenceSearches();
    MDLX_BindBoneMatrices(&model, &transform, 160, 120);
    T_EQ(MDLX_TestSequenceSearches(), 2u); /* 3 nodes x 2 tracks x 2 times. */
    FOR_LOOP(i, 3) T_FEQ(node_matrices[i].v[12], 15.0f, 0.001f);

    MDLX_TestResetSequenceSearches();
    MDLX_BindBoneMatrices(&model, &transform, 140, 140);
    T_EQ(MDLX_TestSequenceSearches(), 1u); /* One pose time, six local tracks. */
    FOR_LOOP(i, 3) T_FEQ(node_matrices[i].v[12], 15.0f, 0.001f);

    /* No interval retains its identity across binds: changing the authored
     * sequence in place must be reflected immediately by the next bind. */
    sequences[0].interval[1] = 120;
    MDLX_TestResetSequenceSearches();
    MDLX_BindBoneMatrices(&model, &transform, 140, 140);
    T_EQ(MDLX_TestSequenceSearches(), 1u);
    FOR_LOOP(i, 3) T_FEQ(node_matrices[i].v[12], 0.0f, 0.001f);
    tr.viewDef.lerpfrac = saved_lerp;
}

/* Global-sequence-only nodes do not need a regular model-sequence search. */
TEST(renderer_model, mdx_bone_pose_global_tracks_skip_sequence_searches) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = { 0 };
    mdxKeyTrack_t *translation = (mdxKeyTrack_t *)storage;
    mdxGlobalSequence_t global = { .value = 1000 };
    mdxNode_t node = { .node_id = 0, .parent_id = UINT32_MAX };
    mdxModel_t model = { .globalSequences = &global, .num_globalSequences = 1,
                         .num_nodes = 1 };
    vec3_t const offset = { 7, 0, 0 };
    mat4_t transform;
    uint32_t const old_time = tr.viewDef.time;
    translation->keyframeCount = 1; translation->datatype = TDATA_FLOAT3;
    translation->linetype = TRACK_LINEAR; translation->globalSeqId = 0;
    ((mdxKeyFrame_t *)translation->values)->time = 0;
    memcpy(((mdxKeyFrame_t *)translation->values)->data, &offset, sizeof(offset));
    node.translation = translation;
    model.nodes[0] = model.node_list[0] = &node;
    Matrix4_identity(&transform);
    tr.viewDef.time = 400;
    MDLX_TestResetSequenceSearches();
    MDLX_BindBoneMatrices(&model, &transform, 120, 80);
    T_EQ(MDLX_TestSequenceSearches(), 0u);
    T_FEQ(node_matrices[0].v[12], 7.0f, 0.001f);
    tr.viewDef.time = old_time;
}

/* Global sequences ignore the local frame numbers. During a stable render
 * clock, querying them for oldframe and frame must give the same sample.
 * Check against the stateless evaluator and the real parent/child matrices,
 * not merely against a test-only query counter. */
TEST(renderer_model, mdx_blended_global_tracks_sample_once_and_preserve_hierarchy) {
    uint8_t positions[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(vec3_t))] = {0};
    uint8_t rotations[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(quaternion_t))] = {0};
    uint8_t scales[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(vec3_t))] = {0};
    uint8_t children[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(vec3_t))] = {0};
    mdxKeyTrack_t *pos = (mdxKeyTrack_t *)positions;
    mdxKeyTrack_t *rot = (mdxKeyTrack_t *)rotations;
    mdxKeyTrack_t *scl = (mdxKeyTrack_t *)scales;
    mdxKeyTrack_t *child_pos = (mdxKeyTrack_t *)children;
    mdxSequence_t seq = {.interval = {100, 400}};
    mdxGlobalSequence_t global = {.value = 500};
    mdxNode_t parent = {.node_id = 0, .parent_id = UINT32_MAX,
                        .translation = pos, .rotation = rot, .scale = scl};
    mdxNode_t child = {.node_id = 1, .parent_id = 0, .translation = child_pos};
    mdxNode_t helper = {.node_id = 2, .parent_id = 1};
    vec3_t pivots[3] = {{0}, {0}, {15, -5, 3}};
    mdxModel_t model = {.num_nodes = 3, .sequences = &seq, .num_sequences = 1,
                        .globalSequences = &global, .num_globalSequences = 1,
                        .pivots = pivots, .num_pivots = 3};
    mat4_t identity, expected_parent, child_matrix, expected_child;
    viewDef_t const old_view = tr.viewDef;
    uint32_t const clocks[] = {125, 625}; /* Second clock wraps the 501-tick global interval. */

    model.nodes[0] = model.node_list[0] = &parent;
    model.nodes[1] = model.node_list[1] = &child;
    model.nodes[2] = model.node_list[2] = &helper;
    pos->keyframeCount = rot->keyframeCount = scl->keyframeCount = child_pos->keyframeCount = 2;
    pos->datatype = scl->datatype = child_pos->datatype = TDATA_FLOAT3;
    rot->datatype = TDATA_FLOAT4;
    pos->linetype = rot->linetype = scl->linetype = child_pos->linetype = TRACK_LINEAR;
    pos->globalSeqId = rot->globalSeqId = scl->globalSeqId = 0;
    child_pos->globalSeqId = UINT32_MAX;
    {
        int const global_times[] = {0, 500};
        int const local_times[] = {100, 400};
        vec3_t const parent_values[] = {{3, 1, 0}, {23, -4, 6}};
        vec3_t const scale_values[] = {{1, 1, 1}, {1.3f, 0.9f, 1.2f}};
        vec3_t const child_values[] = {{-2, 0, 0}, {4, 2, 0}};
        quaternion_t rotation_values[] = {
            {0, 0, 0, 1},
            Quaternion_fromEuler(&(vec3_t){0, 0, 80}, ROTATE_XYZ),
        };
        /* Non-unit authored quaternion: slerp(q,q,t) must not be removed. */
        rotation_values[1].x *= 0.9f; rotation_values[1].y *= 0.9f;
        rotation_values[1].z *= 0.9f; rotation_values[1].w *= 0.9f;
        FOR_LOOP(i, 2) {
            mdxKeyFrame_t *kpos = (mdxKeyFrame_t *)((uint8_t *)pos->values + i * (4 + sizeof(vec3_t)));
            mdxKeyFrame_t *krot = (mdxKeyFrame_t *)((uint8_t *)rot->values + i * (4 + sizeof(quaternion_t)));
            mdxKeyFrame_t *kscl = (mdxKeyFrame_t *)((uint8_t *)scl->values + i * (4 + sizeof(vec3_t)));
            mdxKeyFrame_t *kchild = (mdxKeyFrame_t *)((uint8_t *)child_pos->values + i * (4 + sizeof(vec3_t)));
            kpos->time = krot->time = kscl->time = global_times[i];
            kchild->time = local_times[i];
            memcpy(kpos->data, &parent_values[i], sizeof(vec3_t));
            memcpy(krot->data, &rotation_values[i], sizeof(quaternion_t));
            memcpy(kscl->data, &scale_values[i], sizeof(vec3_t));
            memcpy(kchild->data, &child_values[i], sizeof(vec3_t));
        }
    }
    Matrix4_identity(&identity);
    tr.viewDef.lerpfrac = 0.35f;
    FOR_LOOP(i, 2) {
        vec3_t global_position = {0}, global_scale = {1, 1, 1};
        vec3_t local_old = {0}, local_new = {0}, local = {0};
        quaternion_t global_rotation = {0, 0, 0, 1};
        tr.viewDef.time = clocks[i];
        MDLX_GetModelKeytrackValue(&model, pos, 150, &global_position);
        MDLX_GetModelKeytrackValue(&model, rot, 250, &global_rotation);
        MDLX_GetModelKeytrackValue(&model, scl, 250, &global_scale);
        MDLX_GetModelKeytrackValue(&model, child_pos, 150, &local_old);
        MDLX_GetModelKeytrackValue(&model, child_pos, 250, &local_new);
        local = Vector3_lerp(&local_old, &local_new, tr.viewDef.lerpfrac);
        /* Reference the old two-sample blending arithmetic as well, not
         * merely the track value: repeated values can round differently. */
        global_position = Vector3_lerp(&global_position, &global_position, tr.viewDef.lerpfrac);
        global_rotation = Quaternion_slerp(&global_rotation, &global_rotation, tr.viewDef.lerpfrac);
        global_scale = Vector3_lerp(&global_scale, &global_scale, tr.viewDef.lerpfrac);
        Matrix4_from_rotation_translation_scale_origin(&expected_parent,
            &global_rotation, &global_position, &global_scale, &MAKE(vec3_t, 0, 0, 0));
        Matrix4_from_translation(&child_matrix, &local);
        Matrix4_multiply_affine(&expected_parent, &child_matrix, &expected_child);
        MDLX_TestResetPoseTrackSamples();
        MDLX_BindBoneMatrices(&model, &identity, 250, 150);
        T_EQ(MDLX_TestPoseTrackSamples(), 5u); /* 3 global once; local twice. */
        FOR_LOOP(j, 16) {
            T_FEQ(node_matrices[0].v[j], expected_parent.v[j], .0002f);
            T_FEQ(node_matrices[1].v[j], expected_child.v[j], .0002f);
            T_FEQ(node_matrices[2].v[j], expected_child.v[j], .0002f);
        }
    }
    /* An explicit entity clock stays stable even if a subview has time=0. */
    {
        mdxAnimationTimeScope_t scope;
        tr.viewDef.time = 750;
        MDLX_PushEntityAnimationTime(NULL, &scope);
        tr.viewDef.time = 0;
        MDLX_TestResetPoseTrackSamples();
        MDLX_BindBoneMatrices(&model, &identity, 250, 150);
        T_EQ(MDLX_TestPoseTrackSamples(), 5u);
        MDLX_PopEntityAnimationTime(&scope);
    }
    /* Outside that scope and with no fixed render timestamp, the fallback
     * SDL clock could advance between evaluations: retain both samples. */
    MDLX_TestResetPoseTrackSamples();
    MDLX_BindBoneMatrices(&model, &identity, 250, 150);
    T_EQ(MDLX_TestPoseTrackSamples(), 8u);
    /* No interpolation with identical old/current frames, regardless of clock. */
    MDLX_TestResetPoseTrackSamples();
    MDLX_BindBoneMatrices(&model, &identity, 250, 250);
    T_EQ(MDLX_TestPoseTrackSamples(), 4u);
    tr.viewDef = old_view;
}

TEST(renderer_model, mdx_keytrack_binary_lookup_preserves_sequence_semantics) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 5 * (sizeof(int) + sizeof(float))] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    int times[] = { 50, 150, 200, 300, 400 };
    float values[] = { 0.5f, 1.5f, 2.0f, 3.0f, 4.0f };
    mdxSequence_t seq = { .interval = { 100, 350 } };
    mdxModel_t model = { .sequences = &seq, .num_sequences = 1 };
    float value = 0;

    track->keyframeCount = 5; track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_LINEAR; track->globalSeqId = (uint32_t)-1;
    FOR_LOOP(i, 5) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * (sizeof(int) + sizeof(float)));
        key->time = times[i]; memcpy(key->data, &values[i], sizeof(values[i]));
    }
    MDLX_GetModelKeytrackValue(&model, track, 100, &value); T_FEQ(value, 1.5f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 250, &value); T_FEQ(value, 2.5f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 325, &value); T_FEQ(value, 2.625f, 0.001f);
}

/* Comparing each pose against the public stateless evaluator exercises the
 * same interpolation code while making reuse/search-count regressions visible. */
TEST(renderer_model, mdx_view_key_span_reuses_sequence_bounds_and_nearby_brackets) {
    int const times[9] = {50, 120, 180, 240, 300, 360, 440, 520, 620};
    mdxSequence_t sequences[2] = {{.interval = {100, 320}}, {.interval = {320, 560}}};
    mdxNode_t node = {.node_id = 0, .parent_id = UINT32_MAX};
    mdxModel_t model = {.sequences = sequences, .num_sequences = 2, .num_nodes = 1};
    mat4_t transform;
    float saved_lerp = tr.viewDef.lerpfrac;
    uint32_t const samples[] = {125, 133, 140, 185, 239, 300, 321, 375, 390, 495, 110};
    model.nodes[0] = model.node_list[0] = &node;
    /* Use FLOAT3 for a real node position; update the stride and authored
     * values to match the vector evaluator. */
    {
        uint8_t vector_storage[sizeof(mdxKeyTrack_t) + 9 * (sizeof(int) + sizeof(vec3_t))] = {0};
        mdxKeyTrack_t *position = (mdxKeyTrack_t *)vector_storage;
        position->keyframeCount = 9; position->datatype = TDATA_FLOAT3;
        position->linetype = TRACK_LINEAR; position->globalSeqId = UINT32_MAX;
        FOR_LOOP(i, 9) {
            mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)position->values + i * (4 + sizeof(vec3_t)));
            vec3_t const value = {(float)(i + 1), 0, 0};
            key->time = times[i]; memcpy(key->data, &value, sizeof(value));
        }
        node.translation = position;
        Matrix4_identity(&transform);
        tr.viewDef.lerpfrac = 0;
        MDLX_ViewPoseBegin();
        MDLX_TestResetKeyframeSearchStats();
        FOR_LOOP(i, sizeof(samples) / sizeof(samples[0])) {
            vec3_t expected = {0};
            uint32_t const time = samples[i];
            MDLX_GetModelKeytrackValue(&model, position, time, &expected);
            /* The public stateless evaluator's searches do not count toward
             * the pose-cache assertions. */
            MDLX_TestResetKeyframeSearchStats();
            MDLX_BindBoneMatrices(&model, &transform, time, time);
            T_FEQ(node_matrices[0].v[12], expected.x, .0001f);
            if (i == 0) T_ASSERT(MDLX_TestKeyframeBoundSearches() > 0);
            if (i == 1 || i == 2) {
                T_EQ(MDLX_TestKeyframeBoundSearches(), 0u);
                T_ASSERT(MDLX_TestKeyframeSpanHits() >= 1);
                T_ASSERT(MDLX_TestKeyframeBracketHits() >= 1);
            }
            if (i == 3) {
                T_EQ(MDLX_TestKeyframeBoundSearches(), 0u);
                T_ASSERT(MDLX_TestKeyframeBracketAdvances() > 0);
            }
        }
        MDLX_ViewPoseEnd();
        /* A fresh view must not reuse the previous sequence key indexes. */
        sequences[0].interval[0] = 170;
        sequences[0].interval[1] = 245;
        MDLX_ViewPoseBegin();
        MDLX_TestResetKeyframeSearchStats();
        MDLX_BindBoneMatrices(&model, &transform, 190, 190);
        T_ASSERT(MDLX_TestKeyframeBoundSearches() > 0);
        T_FEQ(node_matrices[0].v[12], 3.1666667f, .0002f);
        MDLX_ViewPoseEnd();
    }
    tr.viewDef.lerpfrac = saved_lerp;
}

TEST(renderer_model, mdx_local_pose_cache_reuses_only_identical_instance_samples) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(vec3_t))] = {0};
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxKeyFrame_t *key0 = (mdxKeyFrame_t *)track->values;
    mdxKeyFrame_t *key1 = (mdxKeyFrame_t *)((uint8_t *)track->values + sizeof(int) + sizeof(vec3_t));
    mdxSequence_t sequence = {.interval = {0, 100}};
    mdxNode_t node = {.node_id = 0, .parent_id = UINT32_MAX, .translation = track};
    mdxModel_t model = {.sequences = &sequence, .num_sequences = 1, .num_nodes = 1};
    renderEntity_t first = {.number = 501, .generation = 1};
    renderEntity_t second = {.number = 502, .generation = 1};
    mdxAnimationTimeScope_t scope;
    mat4_t identity;
    viewDef_t const old_view = tr.viewDef;

    track->keyframeCount = 2; track->datatype = TDATA_FLOAT3;
    track->linetype = TRACK_LINEAR; track->globalSeqId = UINT32_MAX;
    key0->time = 0; key1->time = 100;
    vec3_t const value0 = {0, 0, 0}, value1 = {10, 4, 2};
    memcpy(key0->data, &value0, sizeof(value0));
    memcpy(key1->data, &value1, sizeof(value1));
    model.nodes[0] = model.node_list[0] = &node;
    Matrix4_identity(&identity);
    tr.viewDef.time = 77;
    tr.viewDef.lerpfrac = 0.5f;

    MDLX_TestSetLocalPoseCache(true);
    MDLX_ViewPoseBegin();
    MDLX_TestResetLocalPoseCacheHits();
    MDLX_PushEntityAnimationTime(&first, &scope);
    MDLX_BindBoneMatrices(&model, &identity, 75, 25);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(node_matrices[0].v[12], 5.0f, .0001f);
    T_FEQ(node_matrices[0].v[13], 2.0f, .0001f);
    T_FEQ(node_matrices[0].v[14], 1.0f, .0001f);

    MDLX_PushEntityAnimationTime(&second, &scope);
    MDLX_BindBoneMatrices(&model, &identity, 75, 25);
    MDLX_PopEntityAnimationTime(&scope);
    T_EQ(MDLX_TestLocalPoseCacheHits(), 1u);
    T_FEQ(node_matrices[0].v[12], 5.0f, .0001f);
    T_FEQ(node_matrices[0].v[13], 2.0f, .0001f);
    T_FEQ(node_matrices[0].v[14], 1.0f, .0001f);

    MDLX_PushEntityAnimationTime(&second, &scope);
    MDLX_BindBoneMatrices(&model, &identity, 90, 90);
    MDLX_PopEntityAnimationTime(&scope);
    T_EQ(MDLX_TestLocalPoseCacheHits(), 1u);
    T_FEQ(node_matrices[0].v[12], 9.0f, .0001f);
    MDLX_ViewPoseEnd();
    MDLX_TestClearLocalPoseCacheOverride();
    tr.viewDef = old_view;
}

TEST(renderer_model, mdx_view_key_span_preserves_global_clock_wrap_and_duplicate_keys) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 7 * (sizeof(int) + sizeof(vec3_t))] = {0};
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    int const times[7] = {0, 100, 100, 250, 400, 500, 600};
    mdxGlobalSequence_t global = {.value = 500};
    mdxNode_t node = {.node_id = 0, .parent_id = UINT32_MAX, .translation = track};
    mdxModel_t model = {.globalSequences = &global, .num_globalSequences = 1, .num_nodes = 1};
    uint32_t const samples[] = {90, 100, 101, 110, 499, 500, 501, 602, 705, 80};
    mat4_t transform;
    uint32_t const old_time = tr.viewDef.time;
    float const old_lerp = tr.viewDef.lerpfrac;
    model.nodes[0] = model.node_list[0] = &node;
    track->keyframeCount = 7; track->datatype = TDATA_FLOAT3;
    track->linetype = TRACK_LINEAR; track->globalSeqId = 0;
    FOR_LOOP(i, 7) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * (4 + sizeof(vec3_t)));
        vec3_t const value = {(float)(i * 5), 0, 0};
        key->time = times[i]; memcpy(key->data, &value, sizeof(value));
    }
    Matrix4_identity(&transform);
    tr.viewDef.lerpfrac = 0;
    MDLX_ViewPoseBegin();
    FOR_LOOP(i, sizeof(samples) / sizeof(samples[0])) {
        mdxAnimationTimeScope_t scope;
        vec3_t expected = {0};
        tr.viewDef.time = samples[i];
        MDLX_PushEntityAnimationTime(NULL, &scope);
        MDLX_GetModelKeytrackValue(&model, track, 0, &expected);
        MDLX_BindBoneMatrices(&model, &transform, 0, 0);
        T_FEQ(node_matrices[0].v[12], expected.x, .0001f);
        MDLX_PopEntityAnimationTime(&scope);
    }
    MDLX_ViewPoseEnd();
    tr.viewDef.time = old_time;
    tr.viewDef.lerpfrac = old_lerp;
}

TEST(renderer_model, mdx_single_key_track_respects_sequence_ownership) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(float)] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxKeyFrame_t *key = (mdxKeyFrame_t *)track->values;
    mdxSequence_t seqs[2] = { { .interval = { 100, 200 } }, { .interval = { 200, 300 } } };
    mdxModel_t model = { .sequences = seqs, .num_sequences = 2 };
    float authored = 7.25f, value = -99.0f;

    track->keyframeCount = 1;
    track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_LINEAR;
    track->globalSeqId = UINT32_MAX;
    key->time = 125;
    memcpy(key->data, &authored, sizeof(authored));
    MDLX_GetModelKeytrackValue(&model, track, 100, &value);
    T_FEQ(value, authored, 0.001f);
    value = -99.0f;
    MDLX_GetModelKeytrackValue(&model, track, 199, &value);
    T_FEQ(value, authored, 0.001f);
    value = -99.0f;
    MDLX_GetModelKeytrackValue(&model, track, 250, &value);
    T_FEQ(value, -99.0f, 0.001f); /* Other sequence must not reuse the constant. */
    MDLX_GetModelKeytrackValue(&model, track, 300, &value);
    T_FEQ(value, -99.0f, 0.001f); /* No sequence owns the endpoint. */
    key->time = 200;
    MDLX_GetModelKeytrackValue(&model, track, 250, &value);
    T_FEQ(value, authored, 0.001f); /* Authored key now belongs to sequence 2. */
}

TEST(renderer_model, mdx_full_interval_track_preserves_clamp_pair_and_tail) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 3 * (sizeof(int) + sizeof(float))] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxSequence_t seq = { .interval = { 100, 400 } };
    mdxModel_t model = { .sequences = &seq, .num_sequences = 1 };
    int const times[3] = { 120, 200, 300 };
    float const authored[3] = { 1.0f, 3.0f, 5.0f };
    float value = -1.0f;

    track->keyframeCount = 3;
    track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_LINEAR;
    track->globalSeqId = UINT32_MAX;
    FOR_LOOP(i, 3) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * 8);
        key->time = times[i]; memcpy(key->data, &authored[i], sizeof(float));
    }
    MDLX_GetModelKeytrackValue(&model, track, 100, &value); T_FEQ(value, 1.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 120, &value); T_FEQ(value, 1.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 160, &value); T_FEQ(value, 2.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 200, &value); T_FEQ(value, 3.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 250, &value); T_FEQ(value, 4.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 350, &value); T_FEQ(value, 10.0f / 3.0f, 0.001f);
    value = -1.0f;
    MDLX_GetModelKeytrackValue(&model, track, 400, &value); T_FEQ(value, -1.0f, 0.001f);
}

TEST(renderer_model, mdx_partial_interval_search_excludes_neighbouring_keys) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 6 * (sizeof(int) + sizeof(float))] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxSequence_t seq = { .interval = { 100, 250 } };
    mdxModel_t model = { .sequences = &seq, .num_sequences = 1 };
    int const times[6] = { 50, 125, 175, 225, 300, 375 };
    float const authored[6] = { 100.0f, 2.0f, 3.0f, 4.0f, 200.0f, 300.0f };
    float value = 0;

    track->keyframeCount = 6;
    track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_LINEAR;
    track->globalSeqId = UINT32_MAX;
    FOR_LOOP(i, 6) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * 8);
        key->time = times[i]; memcpy(key->data, &authored[i], sizeof(float));
    }
    MDLX_GetModelKeytrackValue(&model, track, 105, &value); T_FEQ(value, 2.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 150, &value); T_FEQ(value, 2.5f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 200, &value); T_FEQ(value, 3.5f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 240, &value); T_FEQ(value, 3.4f, 0.001f);
    value = -1.0f;
    MDLX_GetModelKeytrackValue(&model, track, 250, &value); T_FEQ(value, -1.0f, 0.001f);
    /* A one-key sequence subsection still clamps exactly to that key. */
    seq.interval[0] = 170; seq.interval[1] = 200;
    MDLX_GetModelKeytrackValue(&model, track, 190, &value); T_FEQ(value, 3.0f, 0.001f);
}

TEST(renderer_model, mdx_two_key_no_interp_retains_step_semantics) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(float))] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxSequence_t seq = { .interval = { 100, 300 } };
    mdxModel_t model = { .sequences = &seq, .num_sequences = 1 };
    float const values[2] = { 2.0f, 9.0f };
    float value = 0.0f;
    track->keyframeCount = 2; track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_NO_INTERP; track->globalSeqId = UINT32_MAX;
    FOR_LOOP(i, 2) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * 8);
        key->time = 100 + i * 100; memcpy(key->data, &values[i], sizeof(float));
    }
    MDLX_GetModelKeytrackValue(&model, track, 199, &value); T_FEQ(value, 2.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 200, &value); T_FEQ(value, 9.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 250, &value); T_FEQ(value, 9.0f, 0.001f);
}

TEST(renderer_model, mdx_keytrack_lookup_uses_hermite_stride) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 3 * (sizeof(int) + 3 * sizeof(float))] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxSequence_t seq = { .interval = { 100, 350 } };
    mdxModel_t model = { .sequences = &seq, .num_sequences = 1 };
    float value = 0;

    track->keyframeCount = 3; track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_HERMITE; track->globalSeqId = (uint32_t)-1;
    FOR_LOOP(i, 3) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * 16);
        float authored = (float)(i + 1);
        key->time = 100 + i * 100;
        memcpy(key->data, &authored, sizeof(authored));
    }
    MDLX_GetModelKeytrackValue(&model, track, 100, &value); T_FEQ(value, 1.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 200, &value); T_FEQ(value, 2.0f, 0.001f);
    MDLX_GetModelKeytrackValue(&model, track, 300, &value); T_FEQ(value, 3.0f, 0.001f);
}

TEST(renderer_model, mdx_global_sequence_uses_first_key_when_duration_precedes_it) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(quaternion_t)] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxGlobalSequence_t global = { .value = 0 };
    mdxModel_t model = { .globalSequences = &global, .num_globalSequences = 1 };
    quaternion_t authored = { 0.25f, -0.5f, 0.75f, 1.0f };
    quaternion_t value = { 0, 0, 0, 1 };
    mdxKeyFrame_t *key = (mdxKeyFrame_t *)track->values;

    track->keyframeCount = 1;
    track->datatype = TDATA_FLOAT4;
    track->linetype = TRACK_NO_INTERP;
    track->globalSeqId = 0;
    key->time = 333;
    memcpy(key->data, &authored, sizeof(authored));

    tr.viewDef.time = 9000;
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    T_FEQ(value.x, authored.x, 0.001f);
    T_FEQ(value.y, authored.y, 0.001f);
    T_FEQ(value.z, authored.z, 0.001f);
    T_FEQ(value.w, authored.w, 0.001f);
}

TEST(renderer_model, mdx_global_sequence_holds_per_entity_and_resumes_without_jumping) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(float))] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxGlobalSequence_t global = { .value = 1000 };
    mdxModel_t model = { .globalSequences = &global, .num_globalSequences = 1 };
    renderEntity_t entity = { .number = MAX_GAME_ENTITIES - 1, .generation = 0x574333u };
    mdxKeyFrame_t *first = (mdxKeyFrame_t *)track->values;
    mdxKeyFrame_t *last = (mdxKeyFrame_t *)((uint8_t *)track->values + sizeof(int) + sizeof(float));
    uint32_t const old_time = tr.viewDef.time;
    float const values[2] = { 0.0f, 10.0f };
    float value = 0.0f;
    mdxAnimationTimeScope_t scope;

    track->keyframeCount = 2;
    track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_LINEAR;
    track->globalSeqId = 0;
    first->time = 0;
    last->time = 1000;
    memcpy(first->data, &values[0], sizeof(values[0]));
    memcpy(last->data, &values[1], sizeof(values[1]));

    tr.viewDef.time = 400;
    MDLX_PushEntityAnimationTime(&entity, &scope);
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(value, 4.0f, 0.001f);

    entity.flags |= RF_MDX_ANIMATION_PAUSED;
    tr.viewDef.time = 800;
    MDLX_PushEntityAnimationTime(&entity, &scope);
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(value, 8.0f, 0.001f);

    tr.viewDef.time = 900;
    MDLX_PushEntityAnimationTime(&entity, &scope);
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(value, 8.0f, 0.001f);

    entity.flags &= ~RF_MDX_ANIMATION_PAUSED;
    tr.viewDef.time = 1200;
    MDLX_PushEntityAnimationTime(&entity, &scope);
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(value, 8.0f, 0.001f); /* no phase jump on resume */

    tr.viewDef.time = 1300;
    MDLX_PushEntityAnimationTime(&entity, &scope);
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(value, 9.0f, 0.001f);
    tr.viewDef.time = old_time;
}

TEST(renderer_model, mdx_global_sequence_pause_transitions_can_be_observed_while_culled) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(float))] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxGlobalSequence_t global = { .value = 1000 };
    mdxModel_t model = { .globalSequences = &global, .num_globalSequences = 1 };
    renderEntity_t entity = { .number = MAX_GAME_ENTITIES - 2, .generation = 0x574334u };
    mdxKeyFrame_t *first = (mdxKeyFrame_t *)track->values;
    mdxKeyFrame_t *last = (mdxKeyFrame_t *)((uint8_t *)track->values + sizeof(int) + sizeof(float));
    mdxAnimationTimeScope_t scope;
    uint32_t const old_time = tr.viewDef.time;
    float values[2] = { 0.0f, 10.0f }, value = 0.0f;

    track->keyframeCount = 2;
    track->datatype = TDATA_FLOAT1;
    track->linetype = TRACK_LINEAR;
    track->globalSeqId = 0;
    first->time = 0; last->time = 1000;
    memcpy(first->data, &values[0], sizeof(values[0]));
    memcpy(last->data, &values[1], sizeof(values[1]));

    tr.viewDef.time = 100;
    MDLX_PushEntityAnimationTime(&entity, &scope);
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(value, 1.0f, 0.001f);
    entity.flags |= RF_MDX_ANIMATION_PAUSED;
    tr.viewDef.time = 300;
    MDLX_UpdateEntityAnimationPause(&entity); /* model is outside the frustum */
    entity.flags &= ~RF_MDX_ANIMATION_PAUSED;
    tr.viewDef.time = 700;
    MDLX_UpdateEntityAnimationPause(&entity); /* still culled */
    tr.viewDef.time = 900;
    MDLX_PushEntityAnimationTime(&entity, &scope);
    MDLX_GetModelKeytrackValue(&model, track, 0, &value);
    MDLX_PopEntityAnimationTime(&scope);
    T_FEQ(value, 5.0f, 0.001f); /* 400 ms held interval removed */
    tr.viewDef.time = old_time;
}

TEST(renderer_model, mdx_sequence_zero_clock_wraps_with_render_time) {
    uint32_t old_time = tr.viewDef.time;
    mdxSequence_t seq = { .interval = { 100, 1100 } };
    mdxModel_t mdx = { .sequences = &seq, .num_sequences = 1 };

    tr.viewDef.time = 250;
    T_NOT_NULL(R_FindSequenceAtTime(&mdx, tr.viewDef.time));
    T_EQ(100 + (tr.viewDef.time % (seq.interval[1] - seq.interval[0])), 350);

    tr.viewDef.time = 1250;
    T_NOT_NULL(R_FindSequenceAtTime(&mdx, 250));
    T_EQ(100 + (tr.viewDef.time % (seq.interval[1] - seq.interval[0])), 350);
    tr.viewDef.time = old_time;
}

TEST(renderer_model, dnc_first_light_follows_sequence_zero_phase) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(float))] = { 0 };
    mdxKeyTrack_t *intensity = (mdxKeyTrack_t *)storage;
    float values[] = { 0.2f, 0.8f };
    mdxSequence_t seq = { .interval = { 0, 1000 } };
    mdxLight_t light = {
        .type = MODELLIGHTTYPE_DIRECT,
        .Color = { 0.4f, 0.5f, 0.6f },
        .Intensity = 1.0f,
        .AmbColor = { 0.1f, 0.2f, 0.3f },
        .AmbIntensity = 0.25f,
    };
    mdxModel_t mdx = { .sequences = &seq, .num_sequences = 1, .lights = &light };
    model_t model = { .modeltype = ID_MDLX, .mdx = &mdx };
    rModelLight_t sampled = { 0 };

    intensity->keyframeCount = 2;
    intensity->datatype = TDATA_FLOAT1;
    intensity->linetype = TRACK_LINEAR;
    intensity->globalSeqId = (uint32_t)-1;
    FOR_LOOP(i, 2) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)intensity->values +
                                               i * (sizeof(int) + sizeof(float)));
        key->time = i ? 1000 : 0;
        memcpy(key->data, &values[i], sizeof(values[i]));
    }
    light.keytracks.Intensity = intensity;
    tr.viewDef.time = 1234;

    T_ASSERT(MDLX_SampleFirstLight(&model, 0.5f, &sampled));
    T_EQ(sampled.type, R_MODEL_LIGHT_DIRECT);
    T_FEQ(sampled.intensity, 0.5f, 0.001f);
    T_FEQ(sampled.color.x, 0.4f, 0.001f);
    T_FEQ(sampled.color.y, 0.5f, 0.001f);
    T_FEQ(sampled.color.z, 0.6f, 0.001f);
    T_FEQ(sampled.ambient_intensity, 0.25f, 0.001f);
}

/* Read actual GEOA payloads: the Orc sky's orange RGB and a non-stock cool-blue tint must keep their channels. */
TEST(renderer_model, static_geoset_colors_preserve_rgb_from_mdx) {
    uint8_t bytes[][24] = {
        { 0x00, 0x00, 0x80, 0x3f, 0x02, 0x00, 0x00, 0x00,
          0x01, 0xf8, 0x77, 0x3f, 0xea, 0xec, 0xec, 0x3e,
          0xe9, 0xf0, 0x70, 0x3d, 0x0a, 0x00, 0x00, 0x00 },
        { 0x00, 0x00, 0x80, 0x3f, 0x02, 0x00, 0x00, 0x00,
          0xcd, 0xcc, 0x4c, 0x3e, 0x33, 0x33, 0x33, 0x3f,
          0x66, 0x66, 0x66, 0x3f, 0x0c, 0x00, 0x00, 0x00 },
    };
    vec3_t expected[] = { { 0.968628f, 0.462745f, 0.0588235f }, { 0.2f, 0.7f, 0.9f } };

    FOR_LOOP(i, 2) {
        sizeBuf_t buffer = { .data = bytes[i], .cursize = sizeof(bytes[i]) };
        mdxGeosetAnim_t anim = { 0 };
        vec3_t rgb = { 0, 0, 0 };

        ReadGeosetAnim(&buffer, &anim);
        T_EQ(buffer.readcount, sizeof(bytes[i]));
        T_EQ(anim.flags, 2);
        T_EQ(anim.geosetId, i ? 12 : 10);
        T_NULL(anim.colors);
        MDLX_GetGeosetAnimationStaticColor(&anim, &rgb);
        T_FEQ(rgb.x, expected[i].x, 0.000001f);
        T_FEQ(rgb.y, expected[i].y, 0.000001f);
        T_FEQ(rgb.z, expected[i].z, 0.000001f);
    }
}

TEST(renderer_model, animated_mdx_color_tracks_convert_bgr_to_rgb) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = { 0 };
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxKeyFrame_t *key = (mdxKeyFrame_t *)track->values;
    vec3_t authored_bgr = { 0.85f, 0.40f, 0.10f };
    vec3_t rgb = { 0, 0, 0 };
    mdxSequence_t seq = { .interval = { 0, 1000 } };
    mdxModel_t model = { .sequences = &seq, .num_sequences = 1 };

    track->keyframeCount = 1;
    track->datatype = TDATA_FLOAT3;
    track->linetype = TRACK_NO_INTERP;
    track->globalSeqId = (uint32_t)-1;
    key->time = 0;
    memcpy(key->data, &authored_bgr, sizeof(authored_bgr));

    MDLX_GetAnimatedColorTrackValue(&model, track, 500, &rgb);
    T_FEQ(rgb.x, authored_bgr.z, 0.001f);
    T_FEQ(rgb.y, authored_bgr.y, 0.001f);
    T_FEQ(rgb.z, authored_bgr.x, 0.001f);
}

TEST(renderer_model, animated_mdx_light_colors_follow_warsmash_rgb_order) {
    uint8_t color_storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = { 0 };
    uint8_t ambient_storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = { 0 };
    mdxKeyTrack_t *color_track = (mdxKeyTrack_t *)color_storage;
    mdxKeyTrack_t *ambient_track = (mdxKeyTrack_t *)ambient_storage;
    mdxKeyFrame_t *color_key = (mdxKeyFrame_t *)color_track->values;
    mdxKeyFrame_t *ambient_key = (mdxKeyFrame_t *)ambient_track->values;
    vec3_t authored_bgr = { 0.799191f, 0.532794f, 0.313408f };
    mdxSequence_t seq = { .interval = { 0, 1000 } };
    mdxLight_t light = {
        .type = MODELLIGHTTYPE_DIRECT,
        .Color = { 1, 1, 1 },
        .Intensity = 1.0f,
        .AmbColor = { 1, 1, 1 },
        .AmbIntensity = 0.25f,
    };
    mdxModel_t mdx = { .sequences = &seq, .num_sequences = 1, .lights = &light };
    model_t model = { .modeltype = ID_MDLX, .mdx = &mdx };
    rModelLight_t sampled = { 0 };

    color_track->keyframeCount = ambient_track->keyframeCount = 1;
    color_track->datatype = ambient_track->datatype = TDATA_FLOAT3;
    color_track->linetype = ambient_track->linetype = TRACK_LINEAR;
    color_track->globalSeqId = ambient_track->globalSeqId = (uint32_t)-1;
    color_key->time = ambient_key->time = 0;
    memcpy(color_key->data, &authored_bgr, sizeof(authored_bgr));
    memcpy(ambient_key->data, &authored_bgr, sizeof(authored_bgr));
    light.keytracks.Color = color_track;
    light.keytracks.AmbColor = ambient_track;
    tr.viewDef.time = 4321;

    T_ASSERT(MDLX_SampleFirstLight(&model, 0.5f, &sampled));
    T_FEQ(sampled.color.x, authored_bgr.z, 0.001f);
    T_FEQ(sampled.color.y, authored_bgr.y, 0.001f);
    T_FEQ(sampled.color.z, authored_bgr.x, 0.001f);
    T_FEQ(sampled.ambient.x, authored_bgr.z, 0.001f);
    T_FEQ(sampled.ambient.y, authored_bgr.y, 0.001f);
    T_FEQ(sampled.ambient.z, authored_bgr.x, 0.001f);
}

/* Retail UI PRE2 has fractional sizes, distinct pivots, and Both (2) head/tail emission. */
TEST(renderer_model, mdx_ui_particles_preserve_pivot_sizes_and_both_quads) {
    mdxParticleEmitter_t emitter = { .node.node_id = 0, .LifeSpan = 1, .EmissionRate = 50,
        .Speed = 0.02f, .FrameFlags = 2, .TailLength = 0.3f, .Time = 0.5f,
        .Alpha = {255, 255, 0}, .ParticleScaling = {0.01f, 0.004f, 0.002f},
        .SegmentColor = {1,1,1, 1,1,0, 0,0,0}, .Rows = 1, .Columns = 1, .FilterMode = 1 };
    vec3_t pivot = {0.005f, 0.02f, 0.018f};
    mdxModel_t model = { .emitters = &emitter, .pivots = &pivot, .num_pivots = 1 };
    renderEntity_t entity = { .frame = 833, .oldframe = 833 };
    mat4_t matrix;
    viewDef_t saved = tr.viewDef;
    Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    tr.viewDef.deltaTime = 20; emit_count = 0;
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);
    T_EQ(emit_count, 2);
    T_FEQ(emitted[0].org.x, pivot.x, 0.00001f);
    T_FEQ(emitted[0].org.y, pivot.y, 0.00001f);
    T_FEQ(emitted[0].size[0] * emitted[0].size_value_scale, 0.01f, 0.0001f);
    T_FEQ(emitted[1].tail.z, 0.006f, 0.00001f);
    tr.viewDef = saved;
}

/* A gate's non-looping Open sequence must not indefinitely respawn PRE2
 * particles after it holds its final frame. Looping Stand effects still work. */
TEST(renderer_model, mdx_one_shot_emitter_stops_only_after_final_frame_is_held) {
    mdxParticleEmitter_t emitter = { .node.node_id = 0, .LifeSpan = 1,
        .EmissionRate = 50, .Speed = 1, .Alpha = {255, 255, 255},
        .ParticleScaling = {1, 1, 1}, .SegmentColor = {1,1,1, 1,1,1, 1,1,1},
        .Rows = 1, .Columns = 1 };
    mdxSequence_t sequences[2] = {
        { .name = "Open", .interval = {100, 500}, .flags = 1 },
        { .name = "Stand", .interval = {500, 900}, .flags = 0 },
    };
    mdxModel_t model = { .emitters = &emitter, .sequences = sequences, .num_sequences = 2 };
    renderEntity_t entity = { .frame = 499, .oldframe = 499 };
    viewDef_t saved = tr.viewDef;
    mat4_t matrix;

    Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    tr.viewDef.deltaTime = 20;
    emit_count = 0;
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);
    T_EQ(emit_count, 0); /* Open has ended */

    entity.oldframe = 450; /* transitional sample still permits its final burst */
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);
    T_EQ(emit_count, 1);

    entity.oldframe = entity.frame = 899; /* Stand is looping, despite a held sample */
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);
    T_EQ(emit_count, 2);
    tr.viewDef = saved;
}

TEST(renderer_model, squirt_cache_keeps_collisions_loops_and_entity_incarnations_separate) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(float)] = {0};
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxParticleEmitter_t emitter = {0};
    renderEntity_t first = { .number = 4, .generation = 1 };
    /* These entity numbers collide in the original 1,024-slot hash. */
    renderEntity_t second = { .number = 704, .generation = 1 };
    viewDef_t saved = tr.viewDef;
    float burst = 2.0f;

    track->keyframeCount = 1; track->datatype = TDATA_FLOAT1; track->linetype = TRACK_LINEAR;
    track->values[0].time = 50;
    memcpy(track->values[0].data, &burst, sizeof(burst));
    emitter.keytracks.EmissionRate = track;
    MDLX_ResetSquirtCache(); tr.viewDef.time = 100;
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 0), 0, 0.001f);
    T_FEQ(MDLX_TestSquirtCount(&second, &emitter, 0), 0, 0.001f);
    tr.viewDef.time++;
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 100), 2, 0.001f);
    T_FEQ(MDLX_TestSquirtCount(&second, &emitter, 100), 2, 0.001f);
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 100), 0, 0.001f);
    tr.viewDef.time += 2000;
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 100), 0, 0.001f);
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 0), 0, 0.001f);
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 100), 2, 0.001f);
    first.generation++;
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 100), 2, 0.001f);
    MDLX_ResetSquirtCache();
    T_FEQ(MDLX_TestSquirtCount(&first, &emitter, 100), 2, 0.001f);
    MDLX_ResetSquirtCache(); tr.viewDef = saved;
}

TEST(renderer_model, mdx_paused_worker_construction_does_not_spawn_particles) {
    mdxParticleEmitter_t emitter = { .node.node_id = 0, .LifeSpan = 1,
        .EmissionRate = 50, .Speed = 1, .Alpha = {255, 255, 255},
        .ParticleScaling = {1, 1, 1}, .SegmentColor = {1,1,1, 1,1,1, 1,1,1},
        .Rows = 1, .Columns = 1 };
    mdxSequence_t sequence = { .name = "Birth", .interval = {100, 2000}, .flags = 1 };
    mdxModel_t model = { .emitters = &emitter, .sequences = &sequence, .num_sequences = 1 };
    renderEntity_t entity = { .frame = 900, .oldframe = 900,
                               .flags = RF_BUILDING | RF_MDX_EMISSION_PAUSED };
    viewDef_t saved = tr.viewDef;
    mat4_t matrix;

    Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    tr.viewDef.deltaTime = 20;
    emit_count = 0;
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);
    T_EQ(emit_count, 0);

    entity.flags &= ~RF_MDX_EMISSION_PAUSED;
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);
    T_EQ(emit_count, 1); /* worker resumed: same Birth frame can emit again */
    entity.flags |= RF_MDX_EMISSION_PAUSED;
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);
    T_EQ(emit_count, 1);
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_particle_velocity_follows_emitter_node_rotation) {
    mdxParticleEmitter_t emitter = { .node.node_id = 0, .LifeSpan = 1, .EmissionRate = 628,
        .Speed = 10, .FrameFlags = BZ_MDX_PARTICLE_TAIL, .TailLength = 0.5f,
        .Latitude = 0, .Alpha = {255, 255, 255}, .ParticleScaling = {2, 2, 2},
        .SegmentColor = {1,1,1, 1,1,1, 1,1,1}, .Rows = 1, .Columns = 1 };
    mdxModel_t model = { .emitters = &emitter };
    renderEntity_t entity = { .frame = 0, .oldframe = 0 };
    mat4_t matrix;
    viewDef_t saved = tr.viewDef;

    Matrix4_identity(&matrix);
    Matrix4_identity(&node_matrices[0]);
    Matrix4_rotate(&node_matrices[0], &(vec3_t){180, 0, 0}, ROTATE_XYZ);
    tr.viewDef.deltaTime = 16;
    emit_count = 0;
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);

    T_EQ(emit_count, 10);
    T_FEQ(emitted[0].vel.z, -10.0f, 0.001f);
    T_FEQ(emitted[0].tail.z, -5.0f, 0.001f);
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_xyquad_axes_use_orientation_without_world_translation) {
    mdxParticleEmitter_t emitter = { .node.node_id = 0, .node.flags = MDLXNODE_XYQuad,
        .LifeSpan = 1, .EmissionRate = 100, .Speed = 1, .Latitude = 0,
        .Alpha = {255, 255, 255}, .ParticleScaling = {1, 1, 1},
        .SegmentColor = {1,1,1, 1,1,1, 1,1,1}, .Rows = 1, .Columns = 1 };
    mdxModel_t model = { .emitters = &emitter };
    renderEntity_t entity = { .frame = 0, .oldframe = 0 };
    mat4_t matrix;
    viewDef_t saved = tr.viewDef;

    Matrix4_identity(&matrix);
    matrix.v[12] = 17.0f; matrix.v[13] = -23.0f; matrix.v[14] = 31.0f;
    Matrix4_identity(&node_matrices[0]);
    Matrix4_rotate(&node_matrices[0], &(vec3_t){90, 0, 0}, ROTATE_XYZ);
    tr.viewDef.deltaTime = 10;
    emit_count = 0;
    MDLX_RenderParticleEmitters(&entity, &model, &matrix);

    T_EQ(emit_count, 1);
    T_FEQ(emitted[0].quad_right.x, 1.0f, 0.001f);
    T_FEQ(emitted[0].quad_right.y, 0.0f, 0.001f);
    T_FEQ(emitted[0].quad_right.z, 0.0f, 0.001f);
    T_FEQ(emitted[0].quad_up.x, 0.0f, 0.001f);
    T_FEQ(emitted[0].quad_up.y, 0.0f, 0.001f);
    T_FEQ(emitted[0].quad_up.z, 1.0f, 0.001f);
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_ribbon_trail_emits_connected_edges_and_expires) {
    trail_t trail = { 0 };
    vec3_t above = { 0, 10, 0 }, below = { 0, -10, 0 };
    color32_t white = { 255, 255, 255, 180 };
    trailVert_t verts[32];
    uint32_t nverts;

    T_EQ(R_TrailAdvance(&trail, above, below, white, 0.5f, 10.0f, 0.0f, 100, 100), 1);
    above.x = 5; below.x = 5;
    T_EQ(R_TrailAdvance(&trail, above, below, white, 0.5f, 10.0f, 0.0f, 200, 100), 2);
    nverts = R_TrailStripVerts(&trail, 0.5f, 1, 1, 0, verts, 32);
    T_EQ(nverts, 6);
    T_FEQ(verts[0].position.y, 10.0f, 0.001f);
    T_FEQ(verts[1].position.y, -10.0f, 0.001f);
    T_FEQ(verts[2].position.x, 5.0f, 0.001f);
    T_FEQ(verts[0].uv.x, 0.2f, 0.001f); /* age-based U: oldest edge age 0.1 of 0.5s lifespan */
    T_FEQ(verts[5].uv.x, 0.0f, 0.001f);
    T_EQ(R_TrailAdvance(&trail, above, below, white, 0.5f, 0.0f, 0.0f, 400, 600), 0);
}

TEST(renderer_model, mdx_ribbon_strip_u_survives_adding_an_edge) {
    trail_t trail = { .head = 2, .count = 2 };
    trailVert_t before[12], after[18];
    uint32_t nbefore, nafter;
    color32_t white = { 255, 255, 255, 255 };

    trail.edges[0] = (trailEdge_t){ .above = { 0, 10, 0 }, .below = { 0, -10, 0 }, .color = white, .age = 0.2f };
    trail.edges[1] = (trailEdge_t){ .above = { 5, 10, 0 }, .below = { 5, -10, 0 }, .color = white, .age = 0.1f };
    nbefore = R_TrailStripVerts(&trail, 0.5f, 1, 1, 0, before, 12);
    T_EQ(nbefore, 6);
    trail.edges[2] = (trailEdge_t){ .above = { 10, 10, 0 }, .below = { 10, -10, 0 }, .color = white, .age = 0.0f };
    trail.head = 3; trail.count = 3;
    nafter = R_TrailStripVerts(&trail, 0.5f, 1, 1, 0, after, 18);
    T_EQ(nafter, 12);
    FOR_LOOP(i, 6) { /* the old quad keeps its exact UVs; only the new quad is appended */
        T_FEQ(after[i].uv.x, before[i].uv.x, 0.000001f);
        T_FEQ(after[i].uv.y, before[i].uv.y, 0.000001f);
    }
    T_FEQ(after[6].position.x, 5.0f, 0.001f);
    T_FEQ(after[11].position.x, 10.0f, 0.001f);
}

TEST(renderer_model, mdx_ribbon_hitch_does_not_stack_coincident_edges) {
    trail_t trail = { 0 };
    vec3_t above = { 0, 10, 0 }, below = { 0, -10, 0 };
    color32_t white = { 255, 255, 255, 255 };
    float xmin, xmax;
    int e, alive;

    T_EQ(R_TrailAdvance(&trail, above, below, white, 30.0f, 20.0f, 0.0f, 1000, 50), 1);
    above.x = below.x = 100.0f;
    alive = R_TrailAdvance(&trail, above, below, white, 30.0f, 20.0f, 0.0f, 1050, 10000);
    T_ASSERT(alive <= 3); /* accumulator clamps at 2: at most 2 edges per call, the seed survives */
    xmin = xmax = trail.edges[0].above.x;
    for (e = 0; e < trail.count; e++) {
        int idx = (trail.head - trail.count + e + TRAIL_MAX_EDGES) % TRAIL_MAX_EDGES;
        xmin = MIN(xmin, trail.edges[idx].above.x);
        xmax = MAX(xmax, trail.edges[idx].above.x);
    }
    T_ASSERT(xmax - xmin > 50.0f);
}

TEST(renderer_model, mdx_ribbon_edges_match_spawn_time_positions) {
    trail_t trail = { 0 };
    vec3_t above = { 0, 10, 0 }, below = { 0, -10, 0 };
    color32_t white = { 255, 255, 255, 255 };
    int e;

    FOR_LOOP(i, 5) { /* linear motion, 1 edge per 100 ms at 10/s */
        above.x = below.x = (float)i * 2.0f;
        R_TrailAdvance(&trail, above, below, white, 10.0f, 10.0f, 0.0f, 1000 + i * 100, 100);
    }
    T_EQ(trail.count, 5);
    for (e = 0; e < 5; e++) {
        int idx = (trail.head - trail.count + e + TRAIL_MAX_EDGES) % TRAIL_MAX_EDGES;
        T_FEQ(trail.edges[idx].above.x, (float)e * 2.0f, 0.001f);
    }
}

TEST(renderer_model, mdx_ribbon_edge_colors_stay_historic) {
    trail_t trail = { 0 };
    vec3_t above = { 0, 10, 0 }, below = { 0, -10, 0 };
    color32_t red = { 255, 0, 0, 255 }, white = { 255, 255, 255, 255 };
    trailVert_t verts[12];

    R_TrailAdvance(&trail, above, below, red, 10.0f, 10.0f, 0.0f, 1000, 100);
    R_TrailAdvance(&trail, above, below, white, 10.0f, 10.0f, 0.0f, 1100, 100);
    T_EQ(R_TrailStripVerts(&trail, 10.0f, 1, 1, 0, verts, 12), 6);
    T_EQ(verts[0].color.r, 255); T_EQ(verts[0].color.g, 0); /* oldest edge keeps its red */
    T_EQ(verts[5].color.r, 255); T_EQ(verts[5].color.g, 255); /* newest edge is white */
}

TEST(renderer_model, mdx_ribbon_visibility_defaults_outside_death_keys) {
    uint8_t vis_store[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(float)] = { 0 };
    mdxKeyTrack_t *vis = (mdxKeyTrack_t *)vis_store;
    mdxKeyFrame_t *key = (mdxKeyFrame_t *)vis->values;
    mdxSequence_t seqs[2] = { { .interval = { 0, 1000 } }, { .interval = { 2000, 3000 } } };
    mdxRibbonEmitter_t ribbon = { .heightAbove = 20, .heightBelow = 20, .alpha = 0.7f,
        .color = { 1, 1, 1 }, .lifespan = 0.5f, .emissionRate = 20, .rows = 1, .columns = 1 };
    vec3_t pivot = { 0, 0, 0 };
    mdxModel_t model = { .ribbons = &ribbon, .pivots = &pivot, .num_pivots = 1,
        .sequences = seqs, .num_sequences = 2 };
    renderEntity_t entity = { .number = 7, .frame = 0 };
    mat4_t matrix;
    vertex_t verts[64];
    uint32_t nverts;
    float visibility = 1.0f;
    viewDef_t saved = tr.viewDef;

    vis->keyframeCount = 1; vis->datatype = TDATA_FLOAT1;
    vis->linetype = TRACK_NO_INTERP; vis->globalSeqId = (uint32_t)-1;
    key->time = 0; *(float *)key->data = 0.0f;
    ribbon.keytracks.Visibility = vis;
    ribbon.node.node_id = 0; ribbon.node.parent_id = (uint32_t)-1;
    model.nodes[0] = &ribbon.node; model.node_list[0] = &ribbon.node; model.num_nodes = 1;
    Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.viewDef.deltaTime = 100; tr.viewDef.time = 1;

    MDLX_GetModelKeytrackValue(&model, vis, 0, &visibility);
    T_FEQ(visibility, 0.0f, 0.001f);
    visibility = 1.0f;
    MDLX_GetModelKeytrackValue(&model, vis, 2500, &visibility);
    T_FEQ(visibility, 1.0f, 0.001f);

    nverts = MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    T_EQ(nverts, 0);
    entity.frame = 2500;
    tr.viewDef.time += tr.viewDef.deltaTime; /* next frame: the same timestamp must not advance twice */
    nverts = MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    T_EQ(nverts, 6);
    T_FEQ(verts[0].position.y, 20.0f, 0.001f);
    T_FEQ(verts[1].position.y, -20.0f, 0.001f);
    MDLX_ForgetRibbonModel(&model);
    if (model.ribbon_states) {
        test_free(model.ribbon_states->trails);
        test_free(model.ribbon_states);
        model.ribbon_states = NULL;
    }
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_ribbon_second_emit_same_frame_does_not_advance) {
    mdxRibbonEmitter_t ribbon = { .heightAbove = 20, .heightBelow = 20, .alpha = 1.0f,
        .color = { 1, 1, 1 }, .lifespan = 1.0f, .emissionRate = 20, .rows = 1, .columns = 1 };
    vec3_t pivot = { 0, 0, 0 };
    mdxModel_t model = { .ribbons = &ribbon, .pivots = &pivot, .num_pivots = 1 };
    renderEntity_t entity = { .number = 9, .frame = 0 };
    mat4_t matrix;
    vertex_t verts[64];
    viewDef_t saved = tr.viewDef;

    ribbon.node.node_id = 0;
    Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.viewDef.deltaTime = 50; tr.viewDef.time = 1000;
    T_EQ(MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64), 0);
    T_EQ(model.ribbon_states->trails[0].count, 1);
    T_EQ(MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64), 0);
    T_EQ(model.ribbon_states->trails[0].count, 1); /* shadow/lights redraw in the same frame emits nothing new */
    tr.viewDef.time = 1050;
    T_EQ(MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64), 6);
    T_EQ(model.ribbon_states->trails[0].count, 2);
    MDLX_ForgetRibbonModel(&model);
    if (model.ribbon_states) {
        test_free(model.ribbon_states->trails);
        test_free(model.ribbon_states);
        model.ribbon_states = NULL;
    }
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_ribbon_entity_reuse_after_gap_drops_old_edges) {
    mdxRibbonEmitter_t ribbon = { .heightAbove = 10, .heightBelow = 10, .alpha = 1.0f,
        .color = { 1, 1, 1 }, .lifespan = 1.0f, .emissionRate = 20, .rows = 1, .columns = 1 };
    vec3_t pivot = { 0, 0, 0 };
    mdxModel_t model = { .ribbons = &ribbon, .pivots = &pivot, .num_pivots = 1 };
    renderEntity_t entity = { .number = 11, .frame = 0 };
    mat4_t matrix;
    vertex_t verts[64];
    uint32_t nverts;
    viewDef_t saved = tr.viewDef;

    ribbon.node.node_id = 0;
    Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.viewDef.deltaTime = 50; tr.viewDef.time = 1000;
    MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    T_EQ(model.ribbon_states->trails[0].count, 1);
    Matrix4_translate(&matrix, &(vec3_t){ 10000.0f, 0.0f, 0.0f }); /* edict reused far away a second later */
    tr.viewDef.time = 2000;
    MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    T_EQ(model.ribbon_states->trails[0].count, 1);
    tr.viewDef.time = 2050;
    nverts = MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    T_EQ(nverts, 6);
    FOR_LOOP(i, nverts) /* no streak back to the old impact point */
        T_ASSERT(fabsf(verts[i].position.x - 10000.0f) < 1.0f);
    MDLX_ForgetRibbonModel(&model);
    if (model.ribbon_states) {
        test_free(model.ribbon_states->trails);
        test_free(model.ribbon_states);
        model.ribbon_states = NULL;
    }
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_detached_ribbon_waits_one_frame_then_fades_out) {
    mdxRibbonEmitter_t ribbon = { .heightAbove = 10, .heightBelow = 10,
        .color = { 1, 1, 1 }, .lifespan = 0.5f, .emissionRate = 20, .rows = 1, .columns = 1 };
    mdxModel_t model = { .ribbons = &ribbon };
    renderEntity_t entity = { .number = 31 };
    mat4_t matrix;
    vertex_t verts[64];
    viewDef_t saved = tr.viewDef;

    ribbon.node.node_id = 0; Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.viewDef = (viewDef_t){ .time = 1000, .deltaTime = 100 };
    MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    MDLX_TickDetachedRibbons(); /* the owner drew in this frame: no orphan yet */
    T_EQ(MDLX_DetachedRibbonCount(), (uint32_t)0);
    tr.viewDef.time = 1100;
    MDLX_TickDetachedRibbons();
    T_EQ(MDLX_DetachedRibbonCount(), (uint32_t)1);
    tr.viewDef.time = 1600;
    MDLX_TickDetachedRibbons();
    T_EQ(MDLX_DetachedRibbonCount(), (uint32_t)0);
    MDLX_ForgetRibbonModel(&model);
    if (model.ribbon_states) { test_free(model.ribbon_states->trails); test_free(model.ribbon_states); model.ribbon_states = NULL; }
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_detached_ribbon_reattach_cancels_orphan) {
    mdxRibbonEmitter_t ribbon = { .heightAbove = 10, .heightBelow = 10,
        .color = { 1, 1, 1 }, .lifespan = 1.0f, .emissionRate = 20, .rows = 1, .columns = 1 };
    mdxModel_t model = { .ribbons = &ribbon };
    renderEntity_t entity = { .number = 32 };
    mat4_t matrix;
    vertex_t verts[64];
    viewDef_t saved = tr.viewDef;

    ribbon.node.node_id = 0; Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.viewDef = (viewDef_t){ .time = 2000, .deltaTime = 100 };
    MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    tr.viewDef.time = 2100; MDLX_TickDetachedRibbons();
    T_EQ(MDLX_DetachedRibbonCount(), (uint32_t)1);
    tr.viewDef.time = 2200; MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    T_EQ(MDLX_DetachedRibbonCount(), (uint32_t)0);
    MDLX_ForgetRibbonModel(&model);
    if (model.ribbon_states) { test_free(model.ribbon_states->trails); test_free(model.ribbon_states); model.ribbon_states = NULL; }
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_detached_ribbon_reuse_drops_old_owner_state) {
    mdxRibbonEmitter_t ribbon = { .heightAbove = 10, .heightBelow = 10,
        .color = { 1, 1, 1 }, .lifespan = 1.0f, .emissionRate = 20, .rows = 1, .columns = 1 };
    mdxModel_t model = { .ribbons = &ribbon };
    renderEntity_t entity = { .number = 33 };
    mat4_t matrix;
    vertex_t verts[64];
    viewDef_t saved = tr.viewDef;

    ribbon.node.node_id = 0; Matrix4_identity(&matrix); Matrix4_identity(&node_matrices[0]);
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.viewDef = (viewDef_t){ .time = 3000, .deltaTime = 100 };
    MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    tr.viewDef.time = 3100; MDLX_TickDetachedRibbons();
    T_EQ(MDLX_DetachedRibbonCount(), (uint32_t)1);
    tr.viewDef.time = 4000; Matrix4_translate(&matrix, &(vec3_t){10000, 0, 0});
    MDLX_EmitRibbonVertices(&model, &entity, &matrix, &ribbon, verts, 64);
    T_EQ(MDLX_DetachedRibbonCount(), (uint32_t)0);
    T_ASSERT(model.ribbon_states->trails[0].count >= 1);
    FOR_LOOP(i, model.ribbon_states->trails[0].count) {
        int edge = (model.ribbon_states->trails[0].head - model.ribbon_states->trails[0].count + i + TRAIL_MAX_EDGES) % TRAIL_MAX_EDGES;
        T_FEQ(model.ribbon_states->trails[0].edges[edge].above.x, 10000.0f, 0.001f);
    }
    MDLX_ForgetRibbonModel(&model);
    if (model.ribbon_states) { test_free(model.ribbon_states->trails); test_free(model.ribbon_states); model.ribbon_states = NULL; }
    tr.viewDef = saved;
}

enum {
    TEST_MDX_ID_MDLX = MAKEFOURCC('M','D','L','X'),
    TEST_MDX_ID_VERS = MAKEFOURCC('V','E','R','S'),
    TEST_MDX_ID_GEOS = MAKEFOURCC('G','E','O','S'),
    TEST_MDX_ID_MTLS = MAKEFOURCC('M','T','L','S'),
    TEST_MDX_ID_MATS = MAKEFOURCC('M','A','T','S'),
    TEST_MDX_ID_SEQS = MAKEFOURCC('S','E','Q','S'),
    TEST_MDX_ID_PIVT = MAKEFOURCC('P','I','V','T'),
    TEST_MDX_ID_RIBB = MAKEFOURCC('R','I','B','B'),
    TEST_MDX_ID_KRVS = MAKEFOURCC('K','R','V','S'),
    TEST_MDX_ID_PREM = MAKEFOURCC('P','R','E','M'),
    TEST_MDX_ID_KPEV = MAKEFOURCC('K','P','E','V'),
};
static void mdx_put_u32(uint8_t **p, uint32_t v) { memcpy(*p, &v, 4); *p += 4; }
static void mdx_put_f32(uint8_t **p, float v) { memcpy(*p, &v, 4); *p += 4; }
static void mdx_put_fourcc(uint8_t **p, uint32_t tag) { mdx_put_u32(p, tag); }

TEST(renderer_model, mdx_loader_resolves_geoset_material_after_all_chunks) {
    uint8_t blob[256] = {0};
    uint8_t *p = blob, *block_size;
    mdxModel_t *model;

    mdx_put_fourcc(&p, TEST_MDX_ID_MDLX);
    mdx_put_fourcc(&p, TEST_MDX_ID_VERS); mdx_put_u32(&p, 4); mdx_put_u32(&p, 800);
    /* Put GEOS before MTLS to ensure material resolution happens after parsing. */
    mdx_put_fourcc(&p, TEST_MDX_ID_GEOS); block_size = p; mdx_put_u32(&p, 0);
    mdx_put_u32(&p, 48); /* one geoset record */
    mdx_put_fourcc(&p, TEST_MDX_ID_MATS);
    mdx_put_u32(&p, 0); /* matrix count */
    mdx_put_u32(&p, 1); /* material index */
    mdx_put_u32(&p, 0); /* matrix group */
    mdx_put_u32(&p, 1); /* selectable */
    FOR_LOOP(i, 7) mdx_put_f32(&p, 0.0f); /* default bounds */
    mdx_put_u32(&p, 0); /* per-sequence bounds count */
    { uint32_t size = (uint32_t)(p - block_size - sizeof(uint32_t)); memcpy(block_size, &size, sizeof(size)); }

    mdx_put_fourcc(&p, TEST_MDX_ID_MTLS); block_size = p; mdx_put_u32(&p, 0);
    FOR_LOOP(i, 2) {
        mdx_put_u32(&p, 8); /* material record size */
        mdx_put_u32(&p, i); /* priority */
        mdx_put_u32(&p, 0); /* flags */
    }
    { uint32_t size = (uint32_t)(p - block_size - sizeof(uint32_t)); memcpy(block_size, &size, sizeof(size)); }

    ri.MemAlloc = test_alloc; ri.MemFree = test_free; ri.error = test_error;
    model = R_LoadModelMDLX(blob, (uint32_t)(p - blob));
    T_NOT_NULL(model);
    T_NOT_NULL(model->materials);
    T_NOT_NULL(model->materials->next);
    T_EQ(model->geosets->materialID, 1);
    T_EQ(model->geosets->material, model->materials->next);
    MDLX_Release(model);
}

/* NewRoughCliffDoodadCave2 uses UV0 for replacement slot 11 and UV1 for its alpha-key cave overlay. */
TEST(renderer_model, mdx_cave_uv_channels_do_not_overwrite_the_cliff_coordinates) {
    uint8_t data[256], *p = data, *channel2 = NULL;
    mdx_put_fourcc(&p, MAKEFOURCC('V','R','T','X')); mdx_put_u32(&p, 3);
    FOR_LOOP(i, 9) mdx_put_f32(&p, 0);
    mdx_put_fourcc(&p, MAKEFOURCC('N','R','M','S')); mdx_put_u32(&p, 3);
    FOR_LOOP(i, 9) mdx_put_f32(&p, i % 3 == 2 ? 1 : 0);
    mdx_put_fourcc(&p, MAKEFOURCC('U','V','A','S'));
    uint8_t *uvdecl = p; mdx_put_u32(&p, 2);
    FOR_LOOP(set, 2) {
        if (set) channel2 = p;
        mdx_put_fourcc(&p, MAKEFOURCC('U','V','B','S')); mdx_put_u32(&p, 3);
        FOR_LOOP(i, 3) { mdx_put_f32(&p, set ? 0.7f : 0.1f); mdx_put_f32(&p, set ? 0.8f : 0.2f); }
    }
    reset_registry();
    mdxGeoset_t *geo = test_alloc(sizeof(*geo));
    sizeBuf_t block = { .data = data, .cursize = (uint32_t)(p - data) };
    ReadGeoset(&block, geo);
    T_EQ(geo->num_texcoordChannels, 2); T_EQ(geo->num_texcoord, 3);
    T_FEQ(geo->texcoord[0].x, 0.1f, 0.001f); T_FEQ(geo->texcoord[0].y, 0.2f, 0.001f);
    T_FEQ(geo->texcoord[3].x, 0.7f, 0.001f); T_FEQ(geo->texcoord[3].y, 0.8f, 0.001f);
    mdxModel_t model = { .geosets = geo };
    geo->num_triangles = 3; geo->triangles = test_alloc(3 * sizeof(*geo->triangles));
    geo->triangles[1] = 1; geo->triangles[2] = 2;
    uv_upload = (typeof(uv_upload)){ .active = true };
    MDX_BuildBuffers(&model);
    T_EQ(ARRAY_COUNT(geo->vaos), 2); T_EQ(uv_upload.uploads, 1);
    T_FEQ(uv_upload.data[0].x, 0.7f, 0.001f); T_EQ(uv_upload.stride, sizeof(vec2_t));
    T_EQ(uv_upload.offset, 0);
    geo->vaos[0] = 37; geo->vaos[1] = 41;
    T_EQ(MDX_GeosetArray(geo, 0), 37); T_EQ(MDX_GeosetArray(geo, 1), 41);
    T_EQ(MDX_GeosetArray(geo, -1), 37); T_EQ(MDX_GeosetArray(geo, 2), 0);
    T_EQ(MDX_GeosetArray(geo, -2), 0);
    uv_upload.active = false;
    MDLX_Release(&model);
    /* A missing declared channel is rejected before geometry upload, rather than filling it with UV0. */
    geo = test_alloc(sizeof(*geo));
    block = (sizeBuf_t){ .data = data, .cursize = (uint32_t)(channel2 - data) };
    ReadGeoset(&block, geo);
    T_EQ(geo->num_texcoordChannels, -1);
    MDLX_ReleaseModelGeoset(geo);
    /* The same shape with a single declared channel follows the ordinary packed-UV path. */
    uint32_t one = 1; memcpy(uvdecl, &one, sizeof(one));
    geo = test_alloc(sizeof(*geo)); block.readcount = 0;
    ReadGeoset(&block, geo);
    T_EQ(geo->num_texcoordChannels, 1); T_FEQ(geo->texcoord[0].x, 0.1f, 0.001f);
    model = (mdxModel_t){ .geosets = geo };
    MDX_BuildBuffers(&model);
    T_EQ(ARRAY_COUNT(geo->vaos), 1); T_EQ(model.buffers[BZ_MDX_UV_BUFFER], 0);
    MDLX_Release(&model);
}

TEST(renderer_model, mdx_ribb_loader_reads_emitter_tracks_and_nodes) {
    uint8_t blob[1024] = { 0 };
    uint8_t *p = blob;
    mdxModel_t *model;
    mdxRibbonEmitter_t *ribbon;
    uint32_t node_inc = 96, static_bytes = 52, krvs_bytes = 24, emitter_inc;

    emitter_inc = 4 + node_inc + static_bytes + krvs_bytes;
    mdx_put_fourcc(&p, TEST_MDX_ID_MDLX);
    mdx_put_fourcc(&p, TEST_MDX_ID_VERS); mdx_put_u32(&p, 4); mdx_put_u32(&p, 800);
    mdx_put_fourcc(&p, TEST_MDX_ID_SEQS); mdx_put_u32(&p, 132);
    memset(p, 0, 132); memcpy(p, "Stand", 5);
    ((uint32_t *)(p + 80))[0] = 2000; ((uint32_t *)(p + 80))[1] = 3000;
    p += 132;
    mdx_put_fourcc(&p, TEST_MDX_ID_PIVT); mdx_put_u32(&p, 12);
    mdx_put_f32(&p, 1.0f); mdx_put_f32(&p, 2.0f); mdx_put_f32(&p, 3.0f);
    mdx_put_fourcc(&p, TEST_MDX_ID_RIBB); mdx_put_u32(&p, emitter_inc);
    mdx_put_u32(&p, emitter_inc);
    mdx_put_u32(&p, node_inc);
    memset(p, 0, 80); memcpy(p, "BlizRibbon02", 12); p += 80;
    mdx_put_u32(&p, 0); mdx_put_u32(&p, 0xFFFFFFFF); mdx_put_u32(&p, MDLXNODE_RibbonEmitter);
    mdx_put_f32(&p, 20.0f); mdx_put_f32(&p, 20.0f); mdx_put_f32(&p, 0.7f);
    mdx_put_f32(&p, 1.0f); mdx_put_f32(&p, 1.0f); mdx_put_f32(&p, 1.0f);
    mdx_put_f32(&p, 0.5f);
    mdx_put_u32(&p, 0); mdx_put_u32(&p, 15); mdx_put_u32(&p, 1); mdx_put_u32(&p, 1); mdx_put_u32(&p, 0);
    mdx_put_f32(&p, 0.0f);
    mdx_put_fourcc(&p, TEST_MDX_ID_KRVS); mdx_put_u32(&p, 1); mdx_put_u32(&p, 0); mdx_put_u32(&p, 0xFFFFFFFF);
    mdx_put_u32(&p, 0); mdx_put_f32(&p, 0.0f);

    ri.MemAlloc = test_alloc; ri.MemFree = test_free; ri.error = test_error;
    model = R_LoadModelMDLX(blob, (uint32_t)(p - blob));
    T_NOT_NULL(model);
    ribbon = model->ribbons;
    T_NOT_NULL(ribbon);
    T_STREQ(ribbon->node.name, "BlizRibbon02");
    T_EQ(ribbon->node.flags, MDLXNODE_RibbonEmitter);
    T_FEQ(ribbon->heightAbove, 20.0f, 0.001f);
    T_FEQ(ribbon->alpha, 0.7f, 0.001f);
    T_EQ(ribbon->emissionRate, 15);
    T_NOT_NULL(ribbon->keytracks.Visibility);
    T_EQ(model->num_pivots, 1);
    T_EQ(model->nodes[0], &ribbon->node);
    MDLX_Release(model);
}

TEST(renderer_model, mdx_prem_loader_preserves_model_emitter_fields_and_tracks) {
    uint8_t blob[2048] = { 0 };
    uint8_t *p = blob;
    mdxModel_t *model;
    mdxParticleEmitter1_t *emitter;
    uint32_t node_inc = 96, static_bytes = 284, kpev_bytes = 24, emitter_inc;

    emitter_inc = 4 + node_inc + static_bytes + kpev_bytes;
    mdx_put_fourcc(&p, TEST_MDX_ID_MDLX);
    mdx_put_fourcc(&p, TEST_MDX_ID_VERS); mdx_put_u32(&p, 4); mdx_put_u32(&p, 800);
    mdx_put_fourcc(&p, TEST_MDX_ID_SEQS); mdx_put_u32(&p, 132);
    memset(p, 0, 132); memcpy(p, "Stand", 5);
    ((uint32_t *)(p + 80))[0] = 0; ((uint32_t *)(p + 80))[1] = 1000;
    p += 132;
    mdx_put_fourcc(&p, TEST_MDX_ID_PIVT); mdx_put_u32(&p, 12);
    mdx_put_f32(&p, 0.0f); mdx_put_f32(&p, 0.0f); mdx_put_f32(&p, 0.0f);
    mdx_put_fourcc(&p, TEST_MDX_ID_PREM); mdx_put_u32(&p, emitter_inc);
    mdx_put_u32(&p, emitter_inc);
    mdx_put_u32(&p, node_inc);
    memset(p, 0, 80); memcpy(p, "ModelEmitter", 12); p += 80;
    mdx_put_u32(&p, 0); mdx_put_u32(&p, 0xFFFFFFFF);
    mdx_put_u32(&p, MDLXNODE_ParticleEmitter | MDLXNODE_Unshaded_EmitterUsesMdl);
    mdx_put_f32(&p, 12.0f); mdx_put_f32(&p, 9.0f); mdx_put_f32(&p, 0.5f); mdx_put_f32(&p, 0.25f);
    memset(p, 0, 260); memcpy(p, "SharedModels\\Test.mdx", 21); p += 260;
    mdx_put_f32(&p, 2.5f); mdx_put_f32(&p, 175.0f);
    mdx_put_fourcc(&p, TEST_MDX_ID_KPEV); mdx_put_u32(&p, 1); mdx_put_u32(&p, 0); mdx_put_u32(&p, 0xFFFFFFFF);
    mdx_put_u32(&p, 0); mdx_put_f32(&p, 1.0f);

    ri.MemAlloc = test_alloc; ri.MemFree = test_free; ri.error = test_error;
    model = R_LoadModelMDLX(blob, (uint32_t)(p - blob));
    T_NOT_NULL(model);
    emitter = model->emitters1;
    T_NOT_NULL(emitter);
    T_STREQ(emitter->node.name, "ModelEmitter");
    T_ASSERT(emitter->node.flags & MDLXNODE_Unshaded_EmitterUsesMdl);
    T_FEQ(emitter->EmissionRate, 12.0f, 0.001f);
    T_FEQ(emitter->Gravity, 9.0f, 0.001f);
    T_FEQ(emitter->Longitude, 0.5f, 0.001f);
    T_FEQ(emitter->Latitude, 0.25f, 0.001f);
    T_STREQ(emitter->path, "SharedModels\\Test.mdx");
    T_FEQ(emitter->LifeSpan, 2.5f, 0.001f);
    T_FEQ(emitter->Speed, 175.0f, 0.001f);
    T_NOT_NULL(emitter->keytracks.Visibility);
    T_EQ(model->nodes[0], &emitter->node);
    MDLX_Release(model);
}

TEST(renderer_model, mdx_sound_event_keys_follow_sequence_and_global_sequence_time) {
    mdxSequence_t sequences[2] = {
        { .name = "Stand", .interval = {100, 200} },
        { .name = "Attack", .interval = {300, 400} },
    };
    mdxGlobalSequence_t global = { .value = 1000 };
    mdxModel_t model = { .sequences = sequences, .num_sequences = 2,
                         .globalSequences = &global, .num_globalSequences = 1 };
    mdxEvent_t event = { .globalSeqId = (uint32_t)-1 };

    T_ASSERT(MDLX_EventKeyCrossed(&model, &event, 150, 120, 160, 0, 0));
    T_ASSERT(!MDLX_EventKeyCrossed(&model, &event, 150, 160, 180, 0, 0));
    T_ASSERT(MDLX_EventKeyCrossed(&model, &event, 105, 190, 110, 0, 0));
    T_ASSERT(MDLX_EventKeyCrossed(&model, &event, 310, 150, 320, 0, 0));
    T_ASSERT(!MDLX_EventKeyCrossed(&model, &event, 180, 150, 320, 0, 0));

    event.globalSeqId = 0;
    T_ASSERT(MDLX_EventKeyCrossed(&model, &event, 100, 0, 0, 50, 150));
    T_ASSERT(MDLX_EventKeyCrossed(&model, &event, 25, 0, 0, 950, 1050));
    T_ASSERT(!MDLX_EventKeyCrossed(&model, &event, 500, 0, 0, 950, 1050));
    T_ASSERT(MDLX_EventKeyCrossed(&model, &event, 500, 0, 0, 50, 1050));
}

TEST(renderer_model, mdx_animation_duration_uses_authored_sequence_interval) {
    mdxSequence_t sequences[] = {
        { .name = "Birth", .interval = { 250, 1750 } },
    };
    mdxModel_t mdx = { .sequences = sequences, .num_sequences = 1 };
    model_t model = { .modeltype = ID_MDLX, .mdx = &mdx };
    uint32_t duration = 0;

    T_ASSERT(R_GetModelAnimationDuration(&model, "Birth", &duration));
    T_EQ(duration, 1500);
    T_ASSERT(!R_GetModelAnimationDuration(&model, "Stand", &duration));
    model.modeltype = ID_43DM;
    T_ASSERT(!R_GetModelAnimationDuration(&model, "Birth", &duration));
}

TEST(renderer_model, mdx_event_object_id_parses_spawn_rows) {
    mdxEvent_t event = { 0 };
    char id[32] = { 0 };

    snprintf(event.node.name, sizeof(event.node.name), "SPNxTestSpawn   ");
    T_ASSERT(MDLX_EventObjectId(&event, "SPN", id, sizeof(id)));
    T_STREQ(id, "TestSpawn");
    T_ASSERT(!MDLX_EventObjectId(&event, "SND", id, sizeof(id)));
}

/* MDX hierarchy inputs are affine, but projection matrices are not. The
 * fast path must preserve the full transform for nonuniform/negative scale,
 * pivot offsets, rotations and translations without relying on SIMD. */
TEST(renderer_model, mdx_affine_multiply_matches_general_for_trs) {
    FOR_LOOP(i, 5) {
        vec3_t const translation_a = { 3.0f * i, -7.0f + i, 9.0f - i };
        vec3_t const translation_b = { -5.0f + i, 0.25f * i, 11.0f };
        vec3_t const scale_a = { i == 3 ? -2.0f : 0.7f, 1.0f + i, 0.5f };
        vec3_t const scale_b = { 0.4f + i, i == 2 ? -1.6f : 1.2f, 1.25f };
        vec3_t const pivot_a = { 1.0f, 2.0f + i, -3.0f };
        vec3_t const pivot_b = { -2.0f, 1.0f, 4.0f + i };
        quaternion_t const rotation_a = Quaternion_fromEuler(
            &(vec3_t){ 11.0f * i, -29.0f, 47.0f }, ROTATE_XYZ);
        quaternion_t const rotation_b = Quaternion_fromEuler(
            &(vec3_t){ -17.0f, 6.0f * i, 24.0f }, ROTATE_ZYX);
        mat4_t left, right, general, affine;
        Matrix4_from_rotation_translation_scale_origin(&left, &rotation_a,
                                                      &translation_a, &scale_a, &pivot_a);
        Matrix4_from_rotation_translation_scale_origin(&right, &rotation_b,
                                                      &translation_b, &scale_b, &pivot_b);
        Matrix4_multiply(&left, &right, &general);
        Matrix4_multiply_affine(&left, &right, &affine);
        FOR_LOOP(j, 16) T_FEQ(affine.v[j], general.v[j], 0.0002f);
        T_FEQ(affine.v[3], 0.0f, 0.0f);
        T_FEQ(affine.v[7], 0.0f, 0.0f);
        T_FEQ(affine.v[11], 0.0f, 0.0f);
        T_FEQ(affine.v[15], 1.0f, 0.0f);
    }
}

/* An unanimated child is precisely its parent in the model-local pose. It
 * must still inherit movement, rotation and nonuniform (including mirrored)
 * scale. A tracked grandchild must compose with that inherited matrix, and
 * changing the child to animated must be visible on the next bind. */
TEST(renderer_model, mdx_affine_pose_inherits_unanimated_nodes) {
    uint8_t translations[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = {0};
    uint8_t rotations[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(quaternion_t)] = {0};
    uint8_t scales[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = {0};
    uint8_t child_translations[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = {0};
    mdxKeyTrack_t *shift_track = (mdxKeyTrack_t *)translations;
    mdxKeyTrack_t *rotate_track = (mdxKeyTrack_t *)rotations;
    mdxKeyTrack_t *scale_track = (mdxKeyTrack_t *)scales;
    mdxKeyTrack_t *child_track = (mdxKeyTrack_t *)child_translations;
    vec3_t const parent_shift = { 4.0f, 7.0f, -2.0f };
    vec3_t const child_shift = { -3.0f, 5.0f, 6.0f };
    vec3_t const parent_scale = { -1.5f, 0.75f, 2.0f };
    vec3_t const zero = { 0, 0, 0 };
    quaternion_t const parent_rotation = Quaternion_fromEuler(
        &(vec3_t){ 13.0f, 24.0f, -31.0f }, ROTATE_XYZ);
    mdxSequence_t sequence = { .interval = { 100, 200 } };
    mdxNode_t parent = { .node_id = 0, .parent_id = UINT32_MAX,
                         .translation = shift_track, .rotation = rotate_track, .scale = scale_track };
    mdxNode_t middle = { .node_id = 1, .parent_id = 0 };
    mdxNode_t grandchild = { .node_id = 2, .parent_id = 1, .translation = child_track };
    mdxModel_t model = { .num_sequences = 1, .sequences = &sequence };
    mat4_t world, parent_expected, local, expected, next;
    mdxKeyTrack_t *tracks[] = { shift_track, rotate_track, scale_track, child_track };
    FOR_LOOP(i, 4) {
        tracks[i]->keyframeCount = 1;
        tracks[i]->datatype = i == 1 ? TDATA_FLOAT4 : TDATA_FLOAT3;
        tracks[i]->linetype = TRACK_NO_INTERP;
        tracks[i]->globalSeqId = UINT32_MAX;
        ((mdxKeyFrame_t *)tracks[i]->values)->time = 100;
    }
    memcpy(((mdxKeyFrame_t *)shift_track->values)->data, &parent_shift, sizeof(parent_shift));
    memcpy(((mdxKeyFrame_t *)rotate_track->values)->data, &parent_rotation, sizeof(parent_rotation));
    memcpy(((mdxKeyFrame_t *)scale_track->values)->data, &parent_scale, sizeof(parent_scale));
    memcpy(((mdxKeyFrame_t *)child_track->values)->data, &child_shift, sizeof(child_shift));
    model.nodes[0] = model.node_list[0] = &parent;
    model.nodes[1] = model.node_list[1] = &middle;
    model.nodes[2] = model.node_list[2] = &grandchild;
    model.num_nodes = 3;
    Matrix4_identity(&world);
    MDLX_BindBoneMatrices(&model, &world, 125, 125);
    Matrix4_from_rotation_translation_scale_origin(&parent_expected, &parent_rotation,
                                                    &parent_shift, &parent_scale, &zero);
    Matrix4_from_translation(&local, &child_shift);
    Matrix4_multiply(&parent_expected, &local, &expected);
    FOR_LOOP(i, 16) {
        T_FEQ(node_matrices[0].v[i], parent_expected.v[i], 0.0002f);
        T_FEQ(node_matrices[1].v[i], parent_expected.v[i], 0.0002f);
        T_FEQ(node_matrices[2].v[i], expected.v[i], 0.0002f);
    }

    /* Same raw model, different parentage: an immediate rebinding cannot
     * accidentally use the earlier identity-local shortcut. */
    middle.translation = child_track;
    MDLX_BindBoneMatrices(&model, &world, 125, 125);
    Matrix4_multiply(&parent_expected, &local, &next);
    FOR_LOOP(i, 16) T_FEQ(node_matrices[1].v[i], next.v[i], 0.0002f);
}

TEST(renderer_model, mdx_parented_eye_and_pendant_billboards_face_camera_without_losing_animated_pivots) {
    uint8_t storage[sizeof(mdxKeyTrack_t) + 2 * (sizeof(int) + sizeof(quaternion_t))] = {0};
    mdxKeyTrack_t *track = (mdxKeyTrack_t *)storage;
    mdxSequence_t seq = { .interval = {100, 1001} };
    uint8_t scales[sizeof(mdxKeyTrack_t) + sizeof(int) + sizeof(vec3_t)] = {0};
    mdxKeyTrack_t *scale = (mdxKeyTrack_t *)scales;
    mdxNode_t parent = { .node_id = 0, .parent_id = UINT32_MAX, .rotation = track, .scale = scale };
    mdxNode_t eyes = { .node_id = 1, .parent_id = 0, .flags = MDLXNODE_Billboarded };
    mdxNode_t charm = { .node_id = 2, .parent_id = 0, .flags = MDLXNODE_Billboarded };
    vec3_t pivots[] = {{1, 2, 3}, {3, 5, 7}, {4, 1, 2}};
    mdxModel_t model = { .sequences = &seq, .num_sequences = 1, .pivots = pivots, .num_pivots = 3 };
    mat4_t entity, proj, view, world;
    viewDef_t saved = tr.viewDef;
    uint32_t stride = sizeof(int) + sizeof(quaternion_t);

    track->keyframeCount = 2; track->datatype = TDATA_FLOAT4;
    track->linetype = TRACK_LINEAR; track->globalSeqId = UINT32_MAX;
    FOR_LOOP(i, 2) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * stride);
        quaternion_t rot = Quaternion_fromEuler(&(vec3_t){i ? 31 : -19, i ? 12 : 7, i ? 41 : -23}, ROTATE_XYZ);
        key->time = i ? 900 : 100; memcpy(key->data, &rot, sizeof(rot));
    }
    model.nodes[0] = model.node_list[0] = &parent;
    model.nodes[1] = model.node_list[1] = &eyes;
    model.nodes[2] = model.node_list[2] = &charm; model.num_nodes = 3;
    Matrix4_identity(&entity); Matrix4_rotate(&entity, &(vec3_t){0, 0, 17}, ROTATE_XYZ);
    Matrix4_translate(&entity, &(vec3_t){3, 4, 5});
    Matrix4_perspective(&proj, 45, 1.7f, 1, 1000);
    scale->keyframeCount = 1; scale->datatype = TDATA_FLOAT3;
    scale->linetype = TRACK_NO_INTERP; scale->globalSeqId = UINT32_MAX;
    ((mdxKeyFrame_t *)scale->values)->time = 100;
    float factors[] = {1, 1.01f, 2.3f};
    FOR_LOOP(scl, 3) {
        vec3_t factor = {factors[scl], factors[scl], factors[scl]};
        memcpy(((mdxKeyFrame_t *)scale->values)->data, &factor, sizeof(factor));
        FOR_LOOP(cam, 2) {
            vec3_t dir = {-1, -0.2f, -0.3f}, up = cam ? (vec3_t){0, 1, 1} : (vec3_t){0, 0, 1};
            vec3_t front, right;
            Vector3_normalize(&dir); front = Vector3_unm(&dir);
            right = Vector3_cross(&up, &front); Vector3_normalize(&right);
            up = Vector3_cross(&front, &right); Vector3_normalize(&up);
            Matrix4_lookAt(&view, &(vec3_t){10, 20, 30}, &dir, &up);
            Matrix4_multiply(&proj, &view, &tr.viewDef.viewProjectionMatrix);
            FOR_LOOP(pose, 3) {
                uint32_t time = 100 + pose * 400;
                MDLX_BindBoneMatrices(&model, &entity, time, time);
                FOR_LOOP(child, 2) {
                    uint32_t id = child + 1;
                    vec3_t pivot = Matrix4_multiply_vector3(&node_matrices[0], &pivots[id]);
                    vec3_t expect = Matrix4_multiply_vector3(&entity, &pivot), actual;
                    Matrix4_multiply(&entity, &node_matrices[id], &world);
                    actual = Matrix4_multiply_vector3(&world, &pivots[id]);
                    T_FEQ(actual.x, expect.x, 0.001f); T_FEQ(actual.y, expect.y, 0.001f);
                    T_FEQ(actual.z, expect.z, 0.001f);
                    vec3_t normal = {world.v[0], world.v[1], world.v[2]};
                    vec3_t width = {world.v[4], world.v[5], world.v[6]};
                    vec3_t height = {world.v[8], world.v[9], world.v[10]};
                    T_FEQ(Vector3_len(&normal), factors[scl], 0.001f);
                    T_FEQ(Vector3_len(&width), factors[scl], 0.001f);
                    T_FEQ(Vector3_len(&height), factors[scl], 0.001f);
                    Vector3_normalize(&normal); Vector3_normalize(&width); Vector3_normalize(&height);
                    T_FEQ(Vector3_distance(&normal, &front), 0, 0.0001f);
                    T_FEQ(Vector3_distance(&width, &right), 0, 0.0001f);
                    T_FEQ(Vector3_distance(&height, &up), 0, 0.0001f);
                }
            }
        }
    }
    /* The unflagged sibling still follows parent animation rather than facing the camera. */
    eyes.flags = 0;
    MDLX_BindBoneMatrices(&model, &entity, 500, 500);
    FOR_LOOP(i, 16) T_FEQ(node_matrices[1].v[i], node_matrices[0].v[i], 0.001f);
    tr.viewDef = saved;
}

TEST(renderer_model, mdx_event_world_transform_uses_event_pivot) {
    mdxEvent_t event = { 0 };
    vec3_t pivots[] = { { 4.0f, 5.0f, 6.0f } };
    mdxModel_t model = { .events = &event, .pivots = pivots, .num_pivots = 1 };
    renderEntity_t entity = { .frame = 100, .oldframe = 90 };
    mat4_t parent, world;

    event.node.node_id = 0; event.node.parent_id = (uint32_t)-1;
    model.nodes[0] = &event.node; model.node_list[0] = &event.node; model.num_nodes = 1;
    Matrix4_identity(&parent);
    Matrix4_translate(&parent, &(vec3_t){ 10.0f, 20.0f, 30.0f });

    T_ASSERT(MDLX_EventWorldTransform(&model, &event, &entity, &parent, &world));
    T_FEQ(world.v[12], 14.0f, 0.001f);
    T_FEQ(world.v[13], 25.0f, 0.001f);
    T_FEQ(world.v[14], 36.0f, 0.001f);
}

TEST(renderer_model, mdx_particle_filter_modes_preserve_authored_blending) {
    T_EQ(MDLX_ParticleBlendMode(MDX_PRE2_FILTER_BLEND), BLEND_MODE_BLEND);
    T_EQ(MDLX_ParticleBlendMode(MDX_PRE2_FILTER_ADDITIVE), BLEND_MODE_ADD);
    T_EQ(MDLX_ParticleBlendMode(MDX_PRE2_FILTER_MODULATE), BLEND_MODE_MODULATE);
    T_EQ(MDLX_ParticleBlendMode(MDX_PRE2_FILTER_MODULATE_2X), BLEND_MODE_MODULATE_2X);
    T_EQ(MDLX_ParticleBlendMode(MDX_PRE2_FILTER_ALPHAKEY), BLEND_MODE_ALPHAKEY);
}

TEST(renderer_model, mdx_attachment_positions_follow_authored_pivot_and_model_transform) {
    mdxAttachment_t sprite = { 0 }, other = { 0 };
    mdxAttachmentPosition_t positions[2] = { 0 };
    vec3_t pivots[] = { { 4.0f, 5.0f, 6.0f }, { 1.0f, 2.0f, 3.0f } };
    mdxModel_t model = { .attachments = &sprite, .pivots = pivots, .num_pivots = 2 };
    mat4_t transform;
    uint32_t count;

    snprintf(sprite.node.name, sizeof(sprite.node.name), "Sprite First Ref");
    sprite.node.node_id = 0; sprite.node.parent_id = (uint32_t)-1; sprite.next = &other;
    snprintf(other.node.name, sizeof(other.node.name), "Origin Ref");
    other.node.node_id = 1; other.node.parent_id = (uint32_t)-1;
    model.nodes[0] = &sprite.node; model.nodes[1] = &other.node;
    model.node_list[0] = &sprite.node; model.node_list[1] = &other.node;
    model.num_nodes = 2;

    Matrix4_identity(&transform);
    Matrix4_translate(&transform, &(vec3_t){ 10.0f, 20.0f, 30.0f });
    count = MDLX_CollectAttachmentPositions(&model, &transform, 0, 0,
                                            "Sprite ", positions,
                                            sizeof(positions) / sizeof(*positions));

    T_EQ(count, 1);
    T_STREQ(positions[0].name, "Sprite First Ref");
    T_FEQ(positions[0].origin.x, 14.0f, 0.001f);
    T_FEQ(positions[0].origin.y, 25.0f, 0.001f);
    T_FEQ(positions[0].origin.z, 36.0f, 0.001f);
}


/* Cross-pass snapshots must restore a parent's exact matrices after another
 * model overwrites the shared scratch, without calling the keytrack evaluator. */
void MDLX_TestResetPoseLookupCandidates(void);
uint32_t MDLX_TestPoseLookupCandidates(void);

/* Scene-array slots, not entity numbers, identify poses. Sparse lookups must
 * examine only their exact indexed candidate, never the 96 cached entries. */
TEST(renderer_model, mdx_view_pose_direct_index_sparse_entities_and_repeated_stores) {
    static renderEntity_t entities[256];
    renderEntity_t copied;
    mdxNode_t node = { .node_id = 3, .parent_id = UINT32_MAX };
    mdxModel_t model = { .num_nodes = 1 };
    model_t wrapper = { .modeltype = ID_MDLX, .mdx = &model };
    mat4_t transform, result;
    mdxModel_t const *cached = NULL;
    viewDef_t const old_view = tr.viewDef;
    render_phase_t const old_phase = tr.render_phase;
    uint32_t const slots[] = { 1, 127, 255 };
    memset(entities, 0, sizeof(entities));
    model.nodes[3] = model.node_list[0] = &node;
    Matrix4_identity(&transform);
    tr.viewDef.entities = entities;
    tr.viewDef.num_entities = 256;
    tr.viewDef.time = 400;
    Matrix4_identity(&tr.viewDef.viewProjectionMatrix);
    tr.render_phase = RENDER_PHASE_SOLID;
    MDLX_ViewPoseBegin();
    FOR_LOOP(i, 3) {
        renderEntity_t *ent = &entities[slots[i]];
        ent->number = 99; /* Distinct slots may share a presentation number. */
        ent->model = &wrapper;
        MDLX_BindBoneMatrices(&model, &transform, 20, 10);
        MDLX_ViewPoseStore(ent, &model, &transform, 20, 10);
    }
    /* The newest store for an existing slot overrides the original entry. */
    transform.v[12] = 7;
    MDLX_BindBoneMatrices(&model, &transform, 20, 10);
    MDLX_ViewPoseStore(&entities[127], &model, &transform, 20, 10);
    tr.render_phase = RENDER_PHASE_ALPHA;
    MDLX_TestResetPoseLookupCandidates();
    FOR_LOOP(i, 3) {
        renderEntity_t *ent = &entities[slots[i]];
        T_ASSERT(MDLX_ViewPoseCachedDraw(ent, &cached, &result));
        T_EQ(cached, &model);
        T_FEQ(result.v[12], i == 1 ? 7 : 0, 0.001f);
    }
    T_EQ(MDLX_TestPoseLookupCandidates(), 3u);
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entities[64], &cached, &result));
    T_EQ(MDLX_TestPoseLookupCandidates(), 3u); /* Missing slot: zero probes. */
    copied = entities[1];
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&copied, &cached, &result));
    T_EQ(MDLX_TestPoseLookupCandidates(), 3u); /* Child/copy: never cached. */
    T_ASSERT(MDLX_ViewPoseRestore(&entities[127], &model, &transform, 20, 10));
    T_EQ(MDLX_TestPoseLookupCandidates(), 4u);
    MDLX_ViewPoseEnd();
    tr.viewDef = old_view;
    tr.render_phase = old_phase;
}

/* An index must not carry a pose into another view, and the fixed 96-entry
 * admission limit must still use the original recalculation fallback. */
TEST(renderer_model, mdx_view_pose_direct_index_resets_and_preserves_budgets) {
    static renderEntity_t entities[128];
    mdxNode_t node = { .node_id = 1, .parent_id = UINT32_MAX };
    mdxModel_t model = { .num_nodes = 1 };
    model_t wrapper = { .modeltype = ID_MDLX, .mdx = &model };
    mat4_t transform, result;
    mdxModel_t const *cached = NULL;
    viewDef_t const old_view = tr.viewDef;
    render_phase_t const old_phase = tr.render_phase;
    memset(entities, 0, sizeof(entities));
    model.nodes[1] = model.node_list[0] = &node;
    Matrix4_identity(&transform);
    tr.viewDef.entities = entities;
    tr.viewDef.num_entities = 128;
    tr.viewDef.time = 800;
    Matrix4_identity(&tr.viewDef.viewProjectionMatrix);
    tr.render_phase = RENDER_PHASE_SOLID;
    MDLX_ViewPoseBegin();
    FOR_LOOP(i, 97) {
        entities[i].model = &wrapper;
        MDLX_BindBoneMatrices(&model, &transform, 30, 20);
        MDLX_ViewPoseStore(&entities[i], &model, &transform, 30, 20);
    }
    tr.render_phase = RENDER_PHASE_ALPHA;
    T_ASSERT(MDLX_ViewPoseCachedDraw(&entities[95], &cached, &result));
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entities[96], &cached, &result));
    MDLX_ViewPoseEnd();
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entities[95], &cached, &result));
    MDLX_ViewPoseBegin();
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entities[95], &cached, &result));
    tr.render_phase = RENDER_PHASE_SOLID;
    MDLX_BindBoneMatrices(&model, &transform, 30, 20);
    MDLX_ViewPoseStore(&entities[96], &model, &transform, 30, 20);
    tr.render_phase = RENDER_PHASE_ALPHA;
    T_ASSERT(MDLX_ViewPoseCachedDraw(&entities[96], &cached, &result));
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entities[95], &cached, &result));
    MDLX_ViewPoseEnd();
    tr.viewDef = old_view;
    tr.render_phase = old_phase;
}

TEST(renderer_model, mdx_view_pose_reuses_bones_after_intervening_model) {
    mdxNode_t node = { .node_id = 7, .parent_id = UINT32_MAX };
    mdxNode_t other_node = { .node_id = 7, .parent_id = UINT32_MAX };
    mdxModel_t model = { .num_nodes = 1 }, other = { .num_nodes = 1 };
    model_t wrapper = { .modeltype = ID_MDLX, .mdx = &model };
    renderEntity_t entity = { .number = 42, .model = &wrapper, .frame = 100, .oldframe = 80 };
    mat4_t transform, alternate, saved;
    viewDef_t const old_view = tr.viewDef;
    render_phase_t const old_phase = tr.render_phase;
    uint64_t generation;
    mdxModel_t const *cached_model = NULL;

    model.nodes[7] = model.node_list[0] = &node;
    other.nodes[7] = other.node_list[0] = &other_node;
    Matrix4_identity(&transform);
    alternate = transform;
    alternate.v[12] = 25.0f;
    tr.viewDef.entities = &entity;
    tr.viewDef.num_entities = 1;
    tr.viewDef.time = 12345;
    Matrix4_identity(&tr.viewDef.viewProjectionMatrix);
    tr.render_phase = RENDER_PHASE_SOLID;
    MDLX_ViewPoseBegin();
    MDLX_BindBoneMatrices(&model, &transform, 100, 80);
    node_matrices[7].v[12] = 5.0f; /* Distinguishable authored pose for this snapshot test. */
    saved = node_matrices[7];
    MDLX_ViewPoseStore(&entity, &model, &transform, 100, 80);
    MDLX_BindBoneMatrices(&other, &alternate, 101, 101);
    T_NE(node_matrices[7].v[12], saved.v[12]);

    tr.render_phase = RENDER_PHASE_ALPHA;
    T_ASSERT(MDLX_ViewPoseCachedDraw(&entity, &cached_model, &alternate));
    T_ASSERT(cached_model == &model);
    T_FEQ(alternate.v[12], transform.v[12], 0.001f);
    generation = MDLX_BoundBonePoseGeneration();
    T_ASSERT(MDLX_ViewPoseRestore(&entity, &model, &transform, 100, 80));
    T_NE(MDLX_BoundBonePoseGeneration(), generation);
    T_FEQ(node_matrices[7].v[12], saved.v[12], 0.001f);
    T_ASSERT(!memcmp(&node_matrices[7], &saved, sizeof(saved)));
    /* Attachment reuse remains valid for the restored generation. */
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_BoundBonePoseGeneration(), generation);
    MDLX_ViewPoseEnd();
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entity, &cached_model, &alternate));
    tr.viewDef = old_view;
    tr.render_phase = old_phase;
}

TEST(renderer_model, mdx_view_pose_invalidates_mutation_camera_and_time) {
    mdxNode_t node = { .node_id = 2, .parent_id = UINT32_MAX };
    mdxModel_t model = { .num_nodes = 1 };
    model_t wrapper = { .modeltype = ID_MDLX, .mdx = &model };
    renderEntity_t entity = { .number = 3, .model = &wrapper, .frame = 100 };
    mat4_t transform;
    viewDef_t const old_view = tr.viewDef;
    render_phase_t const old_phase = tr.render_phase;
    mdxModel_t const *cached_model = NULL;
    model.nodes[2] = model.node_list[0] = &node;
    Matrix4_identity(&transform);
    tr.viewDef.entities = &entity;
    tr.viewDef.num_entities = 1;
    tr.viewDef.time = 555;
    tr.viewDef.lerpfrac = 0.5f;
    Matrix4_identity(&tr.viewDef.viewProjectionMatrix);
    tr.render_phase = RENDER_PHASE_SOLID;
    MDLX_ViewPoseBegin();
    MDLX_BindBoneMatrices(&model, &transform, 100, 100);
    MDLX_ViewPoseStore(&entity, &model, &transform, 100, 100);
    tr.render_phase = RENDER_PHASE_ALPHA;
    T_ASSERT(MDLX_ViewPoseCachedDraw(&entity, &cached_model, &transform));
    T_ASSERT(!MDLX_ViewPoseRestore(&entity, &model, &transform, 101, 100));
    transform.v[12] = 1.0f;
    T_ASSERT(!MDLX_ViewPoseRestore(&entity, &model, &transform, 100, 100));
    Matrix4_identity(&transform);
    entity.tint = COLOR32_WHITE;
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entity, &cached_model, &transform));
    entity.tint = (color32_t){ 0 };
    tr.viewDef.time++;
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entity, &cached_model, &transform));
    tr.viewDef.time--;
    tr.viewDef.viewProjectionMatrix.v[0] = 2.0f;
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entity, &cached_model, &transform));
    tr.viewDef.viewProjectionMatrix.v[0] = 1.0f;
    tr.viewDef.lerpfrac += 0.1f;
    T_ASSERT(!MDLX_ViewPoseCachedDraw(&entity, &cached_model, &transform));
    tr.viewDef.lerpfrac = 0.5f;
    T_ASSERT(MDLX_ViewPoseCachedDraw(&entity, &cached_model, &transform));
    MDLX_ViewPoseEnd();
    tr.viewDef = old_view;
    tr.render_phase = old_phase;
}

/* Shared MDX bones are scratch storage, not a persistent per-model cache.
 * Reuse is valid only when the draw that supplied the generation bound the
 * identical model, frames and transform, with no intervening child model. */
TEST(renderer_model, mdx_attachment_reuses_just_bound_pose) {
    mdxAttachment_t attachment = { 0 };
    vec3_t pivots[] = { { 2.0f, 3.0f, 4.0f } };
    mdxModel_t model = { .attachments = &attachment, .pivots = pivots, .num_pivots = 1 };
    mdxAttachmentPosition_t positions[1] = { 0 };
    mat4_t transform;
    uint64_t generation;

    attachment.node.node_id = 0;
    attachment.node.parent_id = (uint32_t)-1;
    snprintf(attachment.node.name, sizeof(attachment.node.name), "Sprite First Ref");
    model.nodes[0] = &attachment.node;
    model.node_list[0] = &attachment.node;
    model.num_nodes = 1;
    Matrix4_identity(&transform);
    Matrix4_translate(&transform, &(vec3_t){ 10.0f, 20.0f, 30.0f });

    MDLX_BindBoneMatrices(&model, &transform, 100, 90);
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&model, &transform, 100, 90,
         "Sprite ", positions, 1, generation), 1);
    T_EQ(MDLX_BoundBonePoseGeneration(), generation);
    T_FEQ(positions[0].origin.x, 12.0f, 0.001f);
    T_FEQ(positions[0].origin.y, 23.0f, 0.001f);
    T_FEQ(positions[0].origin.z, 34.0f, 0.001f);

    /* Explicitly untrusted requests retain the original full-bind contract. */
    T_EQ(MDLX_CollectAttachmentPositions(&model, &transform, 100, 90,
                                         NULL, positions, 1), 1);
    T_NE(MDLX_BoundBonePoseGeneration(), generation);
}

TEST(renderer_model, mdx_attachment_pose_reuse_invalidates_after_child_model) {
    mdxAttachment_t parent_attachment = { 0 }, child_attachment = { 0 };
    vec3_t pivots[] = { { 1.0f, 2.0f, 3.0f } };
    mdxModel_t parent = { .attachments = &parent_attachment, .pivots = pivots, .num_pivots = 1 };
    mdxModel_t child = { .attachments = &child_attachment, .pivots = pivots, .num_pivots = 1 };
    mdxAttachmentPosition_t positions[1] = { 0 };
    mat4_t transform, shifted;
    uint64_t generation, after_child;

    parent_attachment.node.node_id = 0;
    parent_attachment.node.parent_id = (uint32_t)-1;
    child_attachment.node.node_id = 0;
    child_attachment.node.parent_id = (uint32_t)-1;
    parent.nodes[0] = &parent_attachment.node;
    parent.node_list[0] = &parent_attachment.node;
    parent.num_nodes = 1;
    child.nodes[0] = &child_attachment.node;
    child.node_list[0] = &child_attachment.node;
    child.num_nodes = 1;
    Matrix4_identity(&transform);
    shifted = transform;
    Matrix4_translate(&shifted, &(vec3_t){ 40.0f, 0.0f, 0.0f });

    MDLX_BindBoneMatrices(&parent, &transform, 20, 10);
    generation = MDLX_BoundBonePoseGeneration();
    MDLX_BindBoneMatrices(&child, &shifted, 20, 10);
    after_child = MDLX_BoundBonePoseGeneration();
    T_NE(after_child, generation);
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&parent, &transform, 20, 10,
                                                 NULL, positions, 1, generation), 1);
    T_NE(MDLX_BoundBonePoseGeneration(), after_child);
    T_FEQ(positions[0].origin.x, 1.0f, 0.001f);

    /* A same-model draw with a different transform is also a fresh pose. */
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&parent, &shifted, 20, 10,
                                                 NULL, positions, 1, generation), 1);
    T_NE(MDLX_BoundBonePoseGeneration(), generation);
    T_FEQ(positions[0].origin.x, 41.0f, 0.001f);

    /* Interpolated frames must match, even when the model and transform do. */
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&parent, &shifted, 21, 10,
                                                 NULL, positions, 1, generation), 1);
    T_NE(MDLX_BoundBonePoseGeneration(), generation);
}

/* Reference-point attachments without a child MDX path are very common.
 * Even after a culled draw (no parent bind), model-child rendering should
 * not rebuild every bone merely to discard those reference entries. */
TEST(renderer_model, mdx_render_attachments_skip_reference_only_poses) {
    mdxAttachment_t origin = { 0 }, overhead = { 0 };
    mdxModel_t model = { .attachments = &origin };
    mdxAttachmentPosition_t positions[2] = { 0 };
    mat4_t transform;
    uint64_t const before = MDLX_BoundBonePoseGeneration();

    origin.node.node_id = 0;
    origin.node.parent_id = UINT32_MAX;
    snprintf(origin.node.name, sizeof(origin.node.name), "Origin Ref");
    origin.next = &overhead;
    overhead.node.node_id = 1;
    overhead.node.parent_id = UINT32_MAX;
    snprintf(overhead.node.name, sizeof(overhead.node.name), "Overhead Ref");
    model.nodes[0] = model.node_list[0] = &origin.node;
    model.nodes[1] = model.node_list[1] = &overhead.node;
    model.num_nodes = 2;
    Matrix4_identity(&transform);

    T_EQ(MDLX_CollectRenderAttachmentPositionsWithPose(&model, &transform,
        50, 40, positions, 2, 0), 0u);
    T_EQ(MDLX_BoundBonePoseGeneration(), before);
    /* The general attachment API remains authoritative for reference slots. */
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&model, &transform,
        50, 40, NULL, positions, 2, 0), 2u);
    T_NE(MDLX_BoundBonePoseGeneration(), before);
    T_STREQ(positions[0].name, "Origin Ref");
    T_STREQ(positions[1].name, "Overhead Ref");
}

/* A mixed model still collects *all* attachment records in their original
 * order, including empty paths that consumed one of the bounded 32 slots.
 * Reusing a just-bound parent pose remains valid, while clobbering the
 * shared scratch state or switching frames forces the normal recomputation. */
TEST(renderer_model, mdx_render_attachments_preserve_mixed_order_and_reuse) {
    mdxAttachment_t origin = { 0 }, child_ref = { 0 };
    mdxModel_t model = { .attachments = &origin }, other = { 0 };
    vec3_t pivots[] = { { 1, 2, 3 }, { 4, 5, 6 } };
    mdxAttachmentPosition_t positions[2] = { 0 };
    mat4_t transform;
    uint64_t generation;

    origin.node.node_id = 0;
    origin.node.parent_id = UINT32_MAX;
    origin.next = &child_ref;
    snprintf(origin.node.name, sizeof(origin.node.name), "Origin Ref");
    child_ref.node.node_id = 1;
    child_ref.node.parent_id = UINT32_MAX;
    snprintf(child_ref.node.name, sizeof(child_ref.node.name), "Weapon Ref");
    snprintf(child_ref.path, sizeof(child_ref.path), "Abilities\\Weapons\\Test.mdx");
    model.nodes[0] = model.node_list[0] = &origin.node;
    model.nodes[1] = model.node_list[1] = &child_ref.node;
    model.num_nodes = 2;
    model.pivots = pivots;
    model.num_pivots = 2;
    Matrix4_identity(&transform);
    Matrix4_translate(&transform, &(vec3_t){ 10, 20, 30 });

    MDLX_BindBoneMatrices(&model, &transform, 50, 40);
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_CollectRenderAttachmentPositionsWithPose(&model, &transform,
        50, 40, positions, 2, generation), 2u);
    T_EQ(MDLX_BoundBonePoseGeneration(), generation);
    T_STREQ(positions[0].name, "Origin Ref");
    T_STREQ(positions[1].path, "Abilities\\Weapons\\Test.mdx");
    T_FEQ(positions[1].origin.x, 14, 0.001f);
    T_FEQ(positions[1].origin.y, 25, 0.001f);
    T_FEQ(positions[1].origin.z, 36, 0.001f);
    T_EQ(MDLX_CollectRenderAttachmentPositionsWithPose(&model, &transform,
        50, 40, positions, 1, generation), 1u);
    T_EQ(MDLX_BoundBonePoseGeneration(), generation);
    T_STREQ(positions[0].name, "Origin Ref"); /* Preserve original cap. */

    MDLX_BindBoneMatrices(&other, &transform, 50, 40);
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_CollectRenderAttachmentPositionsWithPose(&model, &transform,
        50, 40, positions, 2, generation), 2u);
    T_NE(MDLX_BoundBonePoseGeneration(), generation);
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&model, &transform,
        50, 40, "Weapon ", positions, 2, generation), 1u);
    T_EQ(MDLX_BoundBonePoseGeneration(), generation);
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&model, &transform,
        51, 40, "Weapon ", positions, 2, generation), 1u);
    T_NE(MDLX_BoundBonePoseGeneration(), generation);
}

TEST(renderer_model, mdx_attachment_missing_prefix_skips_pose_binding) {
    mdxAttachment_t attachment = { 0 };
    mdxModel_t model = { .attachments = &attachment };
    mdxModel_t empty = { 0 };
    mdxAttachmentPosition_t positions[1] = { 0 };
    mat4_t transform;
    uint64_t generation;

    snprintf(attachment.node.name, sizeof(attachment.node.name), "Origin Ref");
    Matrix4_identity(&transform);
    generation = MDLX_BoundBonePoseGeneration();
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&empty, &transform, 0, 0,
                                                 NULL, positions, 1, 0), 0);
    T_EQ(MDLX_CollectAttachmentPositionsWithPose(&model, &transform, 0, 0,
                                                 "Sprite ", positions, 1, 0), 0);
    T_EQ(MDLX_BoundBonePoseGeneration(), generation);
}

TEST(renderer_model, mdx_geometry_packs_two_geosets_into_model_ranges) {
    vec3_t pos[] = {{1,2,3}, {4,5,6}, {7,8,9}}, normals[] = {{0,0,1}, {0,1,0}, {1,0,0}};
    vec2_t uv[] = {{0,0}, {1,0}, {0,1}};
    short first_idx[] = {0,1,0}, second_idx[] = {0};
    mdxGeoset_t second = {.vertices=pos+2,.normals=normals+2,.texcoord=uv+2,.triangles=second_idx,
        .num_vertices=1,.num_normals=1,.num_texcoord=1,.num_triangles=1};
    mdxGeoset_t first = {.vertices=pos,.normals=normals,.texcoord=uv,.triangles=first_idx,
        .num_vertices=2,.num_normals=2,.num_texcoord=2,.num_triangles=3,.next=&second};
    mdxModel_t model = {.geosets=&first}; vertex_t vertices[3]; uint16_t indices[4];
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    MDX_PackModelGeometry(&model, vertices, indices);
    T_FEQ(vertices[2].position.x, 7, 0.001f);
    T_EQ(vertices[0].color.r, 255); T_EQ(vertices[0].color.g, 255);
    T_EQ(vertices[0].color.b, 255); T_EQ(vertices[0].color.a, 255);
    T_EQ(indices[2], 0); T_EQ(indices[3], 0); T_EQ((int)first.indexofs, 0); T_EQ((int)second.indexofs, 6);
    ri.MemFree(first.matrixPalette); ri.MemFree(second.matrixPalette);
}

TEST(renderer_model, map_scope_precedes_base_model_and_clears_at_boundary) {
    model_t *first, *second;

    reset_registry();
    R_RegisterMapAssets("Maps\\Campaign\\Human02.w3m");
    first = R_LoadRegisteredModel("Units\\Human\\Footman\\Footman.mdx");
    second = R_LoadRegisteredModel("Units\\Human\\Footman\\Footman.mdx");
    T_ASSERT(first == second);
    T_EQ(load_count, 1);
    T_STREQ(last_model_load, "Maps\\Campaign\\Human02.w3m\\Units\\Human\\Footman\\Footman.mdx");
    R_ReleaseRegisteredModel(first);
    R_ReleaseRegisteredModel(second);
    R_RegisterMapAssets(NULL);
    T_EQ(register_count, 1);
    T_EQ(release_count, 1);

    first = R_LoadRegisteredModel("Units\\Human\\Footman\\Footman.mdx");
    T_STREQ(last_model_load, "Units\\Human\\Footman\\Footman.mdx");
    R_ReleaseRegisteredModel(first);
}

/* ScoreScreen.fdf references an MDX whose textures use stock path names.
 * Map imports must win for both the model and each parchment BLP; changing
 * maps must not continue looking inside the previous map's archive. */
TEST(renderer_model, score_screen_background_map_model_override_and_fallback) {
    static cstring_t const background =
        "UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\ScoreScreen-Background.mdx";
    model_t *model;

    reset_registry();
    R_RegisterMapAssets("Maps\\Custom\\ScoreOverride.w3x");
    model = R_LoadRegisteredModel(background);
    T_STREQ(last_model_load,
        "Maps\\Custom\\ScoreOverride.w3x\\UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\ScoreScreen-Background.mdx");
    R_ReleaseRegisteredModel(model);

    /* A map without a replacement must still load the original model. */
    R_RegisterMapAssets("Maps\\Custom\\StockScore.w3x");
    fail_scoped_load = true;
    model = R_LoadRegisteredModel(background);
    T_STREQ(last_model_load, background);
    R_ReleaseRegisteredModel(model);

    /* Leaving the match also drops the map-specific lookup prefix. */
    R_RegisterMapAssets(NULL);
    fail_scoped_load = false;
    model = R_LoadRegisteredModel(background);
    T_STREQ(last_model_load, background);
    R_ReleaseRegisteredModel(model);
}

TEST(renderer_model, score_screen_background_blp_paths_prefer_current_map) {
    static cstring_t const textures[] = {
        "UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\scorescreen-background-L1.blp",
        "UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\scorescreen-background-L2.blp",
        "UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\scorescreen-background-R1.blp",
        "UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\scorescreen-background-R2.blp",
        "UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\scorescreen-background-sort4.blp",
    };
    assetCandidates_t paths;

    R_SetMapAssetScope("Maps\\Custom\\ScoreOverride.w3x");
    FOR_LOOP(i, sizeof(textures) / sizeof(textures[0])) {
        char expected[MAX_PATHLEN];
        snprintf(expected, sizeof(expected), "Maps\\Custom\\ScoreOverride.w3x\\%s", textures[i]);
        R_AssetCandidates(textures[i], &paths);
        T_ASSERT(paths.scoped);
        T_ASSERT(paths.count >= 2);
        T_STREQ(paths.path[0], expected);
        T_STREQ(paths.path[paths.count - 1], textures[i]);
    }
    R_SetMapAssetScope("Maps\\Custom\\Another.w3x");
    R_AssetCandidates(textures[0], &paths);
    T_STREQ(paths.path[0],
        "Maps\\Custom\\Another.w3x\\UI\\Glues\\ScoreScreen\\ScoreScreen-Background\\scorescreen-background-L1.blp");
    R_SetMapAssetScope(NULL);
    R_AssetCandidates(textures[0], &paths);
    T_ASSERT(!paths.scoped);
    T_STREQ(paths.path[paths.count - 1], textures[0]);
}

TEST(renderer_model, map_scope_falls_back_when_import_is_absent) {
    model_t *model;

    reset_registry();
    R_RegisterMapAssets("Maps\\Campaign\\Human03.w3m");
    fail_scoped_load = true;
    model = R_LoadRegisteredModel("Units\\Human\\Peasant\\Peasant.mdx");
    T_EQ(load_count, 2);
    T_STREQ(last_model_load, "Units\\Human\\Peasant\\Peasant.mdx");
    R_ReleaseRegisteredModel(model);
}

TEST(renderer_model, filename_cache_hit_and_miss) {
    model_t *first, *second;
    reset_registry();
    first = R_LoadRegisteredModel("Models/Foo.mdx");
    second = R_LoadRegisteredModel("models/foo.mdx");
    T_ASSERT(first == second); T_EQ(load_count, 1); T_EQ(release_count, 0);
    R_ReleaseRegisteredModel(first); R_ReleaseRegisteredModel(second);
    R_RegisterMapAssets("next");
    T_EQ(register_count, 1); T_EQ(release_count, 1);
}

TEST(renderer_model, registration_keeps_touched_model_then_reclaims_it) {
    model_t *model;
    reset_registry();
    model = R_LoadRegisteredModel("models/touched.mdx"); R_ReleaseRegisteredModel(model);
    touch_during_registration = true; R_RegisterMapAssets("current");
    T_EQ(load_count, 1); T_EQ(release_count, 0);
    R_ReleaseRegisteredModel(model); touch_during_registration = false; R_RegisterMapAssets("next");
    T_EQ(release_count, 1);
}

TEST(renderer_model, missing_model_placeholder_is_cached) {
    model_t *first, *second;
    reset_registry(); fail_load = true;
    first = R_LoadRegisteredModel("models/missing.mdx"); second = R_LoadRegisteredModel("models/missing.mdx");
    T_ASSERT(first == second); T_EQ(load_count, 1);
    R_ReleaseRegisteredModel(first); R_ReleaseRegisteredModel(second); R_RegisterMapAssets("next");
    T_EQ(release_count, 1);
}

TEST(renderer_model, unknown_model_release_is_immediate) {
    model_t *model;
    reset_registry(); model = test_alloc(sizeof(*model));
    R_ReleaseRegisteredModel(model); T_EQ(release_count, 1);
}

TEST(renderer_texture, cached_registration_preserves_newer_texture_indices) {
    texture_t first = { .texid = 100 }, second = { .texid = 101 };
    texture_t *saved = texture_load_result;

    R_ShutdownTextureCache();
    texture_load_result = &first; T_EQ(R_RegisterTextureFile("first"), 100);
    texture_load_result = &second; T_EQ(R_RegisterTextureFile("second"), 101);
    T_ASSERT(R_FindTextureByID(100) == &first); T_ASSERT(R_FindTextureByID(101) == &second);
    texture_load_result = &first; T_EQ(R_RegisterTextureFile("first"), 100);
    T_ASSERT(R_FindTextureByID(100) == &first); T_ASSERT(R_FindTextureByID(101) == &second);
    R_ShutdownTextureCache();
    texture_load_result = saved;
}

TEST(renderer_texture, hashed_id_lookup_handles_collisions_missing_ids_and_duplicates) {
    texture_t first = { .texid = 15 }, second = { .texid = 15 + R_TEXTURE_ID_BUCKETS };
    texture_t third = { .texid = 15 + R_TEXTURE_ID_BUCKETS * 2 };
    texture_t duplicate = { .texid = 15 };
    texture_t *saved = texture_load_result;

    R_ShutdownTextureCache();
    T_EQ(R_TextureIdBucket(first.texid), R_TextureIdBucket(second.texid));
    T_EQ(R_TextureIdBucket(second.texid), R_TextureIdBucket(third.texid));
    texture_load_result = &first; T_EQ(R_RegisterTextureFile("first"), (int)first.texid);
    texture_load_result = &second; T_EQ(R_RegisterTextureFile("second"), (int)second.texid);
    texture_load_result = &third; T_EQ(R_RegisterTextureFile("third"), (int)third.texid);
    texture_load_result = &duplicate; T_EQ(R_RegisterTextureFile("duplicate"), (int)first.texid);
    T_ASSERT(R_FindTextureByID(first.texid) == &first);
    T_ASSERT(R_FindTextureByID(second.texid) == &second);
    T_ASSERT(R_FindTextureByID(third.texid) == &third);
    T_NULL(R_FindTextureByID(15 + R_TEXTURE_ID_BUCKETS * 3));
    T_NULL(R_FindTextureByID(0));
    R_ShutdownTextureCache();
    T_NULL(R_FindTextureByID(first.texid));
    T_NULL(R_FindTextureByID(second.texid));
    texture_load_result = saved;
}

TEST(renderer_texture, streamed_reclaim_unindexes_ids_before_reuse) {
    texture_t *old = reset_texture_registry();
    texture_t peer = { .texid = 15 };
    texture_t *fresh;
    texture_t *saved = texture_load_result;
    bool saved_minimap = cache_minimap_textures;
    cache_minimap_textures = false;
    /* Reclaim from a collision chain, retaining the other live entry. */
    texture_load_result = &peer;
    T_EQ(R_RegisterTextureFile("peer"), 15);
    old->texid = 15 + R_TEXTURE_ID_BUCKETS;
    r_load_streamed = true;
    R_CacheLoadedTexture("textures/old-streamed.blp", old);
    r_load_streamed = false;
    texture_load_result = old;
    T_EQ(R_RegisterTextureFile("old-streamed"), (int)old->texid);
    T_ASSERT(R_FindTextureByID(old->texid) == old);

    R_AdvanceTextureGeneration(); R_ReclaimStreamedTextures(0);
    T_NULL(R_FindTextureByID(15 + R_TEXTURE_ID_BUCKETS));
    T_ASSERT(R_FindTextureByID(peer.texid) == &peer);
    T_NULL(R_FindLoadedTexture("textures/old-streamed.blp"));
    T_EQ(texture_delete_count, 1);

    /* GL may hand the freed numeric ID back to a different allocation. */
    fresh = test_alloc(sizeof(*fresh)); fresh->texid = 15 + R_TEXTURE_ID_BUCKETS;
    texture_load_result = fresh;
    T_EQ(R_RegisterTextureFile("replacement"), (int)fresh->texid);
    T_ASSERT(R_FindTextureByID(fresh->texid) == fresh);
    R_ReleaseTexture(fresh);
    T_NULL(R_FindTextureByID(15 + R_TEXTURE_ID_BUCKETS));
    T_ASSERT(R_FindTextureByID(peer.texid) == &peer);
    T_EQ(texture_delete_count, 2);
    R_ShutdownTextureCache();
    cache_minimap_textures = saved_minimap;
    texture_load_result = saved;
}

TEST(renderer_texture, shutdown_clears_registered_cached_texture_ids) {
    texture_t *cached = reset_texture_registry();
    texture_t replacement = { .texid = 73 };
    texture_t *saved = texture_load_result;
    bool saved_minimap = cache_minimap_textures;
    cache_minimap_textures = false;
    cached->texid = 73;
    R_CacheLoadedTexture("textures/resident.blp", cached);
    texture_load_result = cached;
    T_EQ(R_RegisterTextureFile("resident"), 73);
    T_ASSERT(R_FindTextureByID(73) == cached);
    R_ShutdownTextureCache();
    T_NULL(R_FindTextureByID(73));
    T_EQ(texture_delete_count, 1);

    texture_load_result = &replacement;
    T_EQ(R_RegisterTextureFile("replacement"), 73);
    T_ASSERT(R_FindTextureByID(73) == &replacement);
    R_ShutdownTextureCache();
    T_NULL(R_FindTextureByID(73));
    cache_minimap_textures = saved_minimap;
    texture_load_result = saved;
}

TEST(renderer_texture, resident_registry_keeps_entries_beyond_configstring_limit) {
    static texture_t placeholder = { .texid = 77 };
    char path[64];

    ri.MemAlloc = test_alloc; ri.MemFree = test_free; tr.texture[TEX_PLACEHOLDER] = &placeholder;
    FOR_LOOP(i, MAX_IMAGES * 4 + 1) {
        snprintf(path, sizeof(path), "Textures/Registry/%u.blp", i);
        R_CacheLoadedTexture(path, &placeholder);
    }
    T_ASSERT(R_FindLoadedTexture("textures/registry/1024.BLP") == &placeholder);
}

/* Map registration reloads the MDX event tables; this fixture ships none, so every table reads as empty. */
static uint32_t test_no_slk(cstring_t filename, slkField_t const *schema, void **dest, uint32_t row_stride) {
    (void)filename; (void)schema; (void)row_stride;
    *dest = NULL;
    return 0;
}

TEST(renderer_texture, wc3_map_registration_reclaims_skin_override_and_keeps_stock) {
    static texture_t placeholder = { .texid = 1 };
    rImageCacheEntry_t *entry;
    uint32_t map_size = 0;
    void *map_data = NULL;

    R_ShutdownTextureCache(); reset_registry();
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    r_load_streamed = false; r_stream_generation = 0; texture_delete_count = 0;
    T_ASSERT(SFileOpenArchive("build/tests/tests.mpq", 0, 0, &minimap_test_base_archive));
    T_ASSERT(test_mpq_read(minimap_test_base_archive, "Maps\\MapOverlay.w3x", &map_data, &map_size));
    minimap_test_map_data = map_data;
    T_ASSERT(SFileOpenArchiveFromMemory(map_data, map_size, 0, &minimap_test_map_archive));
    ri.FS_ReadFile = test_minimap_fs_read; ri.FS_FreeFile = test_minimap_fs_free;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free; ri.LoadSlk = test_no_slk;
    tr.texture[TEX_PLACEHOLDER] = &placeholder;
    cache_minimap_textures = true; next_minimap_texture_id = 1;
    minimap_test_saw_streamed_override = false;
    minimap_test_read_map_skin = false;

    R_TestProductionRegisterMap("Maps\\MapOverlay.w3x");
    T_ASSERT(minimap_test_read_map_skin);
    T_ASSERT(minimap_test_saw_streamed_override);
    entry = test_texture_entry("Maps\\MapOverlay.w3x\\Textures\\minimap_hero.blp");
    T_NOT_NULL(entry); T_ASSERT(entry && entry->streamed && !entry->pinned);
    entry = test_texture_entry("TestUI\\Textures\\solid_white.blp");
    T_NOT_NULL(entry); T_ASSERT(entry && entry->pinned && !entry->streamed);

    R_TestProductionRegisterMap("Maps\\Next.w3x");
    T_NULL(test_texture_entry("Maps\\MapOverlay.w3x\\Textures\\minimap_hero.blp"));
    entry = test_texture_entry("TestUI\\Textures\\solid_white.blp");
    T_NOT_NULL(entry); T_ASSERT(entry && entry->pinned && !entry->streamed);
    T_EQ(texture_delete_count, 1);

    R_TestProductionRegisterMap(NULL);
    R_ShutdownTextureCache();
    cache_minimap_textures = false;
    SFileCloseArchive(minimap_test_map_archive); minimap_test_map_archive = NULL;
    SFileCloseArchive(minimap_test_base_archive); minimap_test_base_archive = NULL;
    free(minimap_test_map_data); minimap_test_map_data = NULL;
}

TEST(renderer_texture, persistent_then_streamed_remains_pinned) {
    texture_t *texture = reset_texture_registry();

    R_CacheLoadedTexture("textures/shared.blp", texture);
    T_ASSERT(r_image_cache->pinned); T_ASSERT(!r_image_cache->streamed);
    r_load_streamed = true; T_ASSERT(R_FindLoadedTexture("textures/shared.blp") == texture); r_load_streamed = false;
    R_AdvanceTextureGeneration(); R_ReclaimStreamedTextures(0);
    T_ASSERT(r_image_cache && r_image_cache->texture == texture); T_EQ(texture_delete_count, 0);
    R_ShutdownTextureCache();
}

TEST(renderer_texture, streamed_then_persistent_becomes_pinned) {
    texture_t *texture = reset_texture_registry();

    r_load_streamed = true; R_CacheLoadedTexture("textures/shared.blp", texture); r_load_streamed = false;
    T_ASSERT(r_image_cache->streamed); T_ASSERT(!r_image_cache->pinned);
    T_ASSERT(R_FindLoadedTexture("textures/shared.blp") == texture);
    T_ASSERT(r_image_cache->pinned); T_ASSERT(!r_image_cache->streamed);
    R_AdvanceTextureGeneration(); R_ReclaimStreamedTextures(0);
    T_ASSERT(r_image_cache && r_image_cache->texture == texture); T_EQ(texture_delete_count, 0);
    R_ShutdownTextureCache();
}

TEST(renderer_texture, stale_streamed_texture_is_reclaimed) {
    texture_t *texture = reset_texture_registry();

    r_load_streamed = true; R_CacheLoadedTexture("textures/streamed.blp", texture); r_load_streamed = false;
    R_AdvanceTextureGeneration(); R_ReclaimStreamedTextures(0);
    T_NULL(r_image_cache); T_EQ(texture_delete_count, 1);
}

TEST(renderer_texture, current_streamed_generation_is_retained) {
    texture_t *texture = reset_texture_registry();

    r_load_streamed = true; R_CacheLoadedTexture("textures/current.blp", texture); r_load_streamed = false;
    R_ReclaimStreamedTextures(0);
    T_ASSERT(r_image_cache && r_image_cache->texture == texture); T_EQ(texture_delete_count, 0);
    R_ShutdownTextureCache();
}

TEST(renderer_texture, persistent_alias_pins_streamed_owner) {
    texture_t *texture = reset_texture_registry();

    r_load_streamed = true; R_CacheLoadedTexture("textures/owner.blp", texture); r_load_streamed = false;
    R_CacheLoadedTexture("textures/alias.blp", texture);
    rImageCacheEntry_t *owner = R_TextureOwner(r_image_cache);
    T_ASSERT(owner->owns_texture); T_ASSERT(owner->pinned); T_ASSERT(!owner->streamed);
    R_AdvanceTextureGeneration(); R_ReclaimStreamedTextures(0);
    T_EQ(texture_delete_count, 0);
    R_ShutdownTextureCache();
}

TEST(renderer_texture, reclaim_removes_streamed_aliases_with_owner) {
    texture_t *texture = reset_texture_registry();

    r_load_streamed = true;
    R_CacheLoadedTexture("textures/owner.blp", texture);
    R_CacheLoadedTexture("textures/alias.blp", texture);
    r_load_streamed = false;
    R_AdvanceTextureGeneration(); R_ReclaimStreamedTextures(0);
    T_NULL(r_image_cache); T_NULL(R_FindLoadedTexture("textures/alias.blp")); T_EQ(texture_delete_count, 1);
}

TEST(renderer_model, clock_emission_needs_no_instance_accumulator) {
    spawn_count = 0;
    R_EmitParticlesAtTime(10.0f, 1050, 100, test_spawn, &spawn_count);
    T_EQ(spawn_count, 1);
}

TEST(renderer_model, clock_emission_ignores_zero_rate_and_delta) {
    spawn_count = 0;
    R_EmitParticlesAtTime(0.0f, 1050, 100, test_spawn, &spawn_count);
    R_EmitParticlesAtTime(10.0f, 1050, 0, test_spawn, &spawn_count);
    T_EQ(spawn_count, 0);
}

TEST(renderer_model, frame_emission_bounds_extreme_authored_rates) {
    uint32_t count = 0;
    float accum = 0.0f;

    R_EmitParticles(1000000000.0f, &accum, 100, test_spawn, &count);
    T_EQ(count, R_EMIT_PARTICLE_BUDGET);
    T_FEQ(accum, 0.0f, 0.001f);
}

TEST(renderer_model, frame_emission_keeps_finite_accumulator_at_float_max) {
    uint32_t count = 0;
    float accum = 0.5f;
    R_EmitParticles(FLT_MAX, &accum, 100, test_spawn, &count);
    T_EQ(count, R_EMIT_PARTICLE_BUDGET);
    T_ASSERT(isfinite(accum)); T_ASSERT(accum >= 0 && accum < 1);
}

TEST(renderer_model, frame_emission_rejects_nonfinite_rates) {
    uint32_t count = 0;
    float accum = 0.5f;

    R_EmitParticles(INFINITY, &accum, 100, test_spawn, &count);
    T_EQ(count, 0);
    T_FEQ(accum, 0.0f, 0.001f);
}

TEST(renderer_alpha, active_samples_require_a_real_multisample_buffer) {
    T_EQ(R_MsaaActiveSamples(0, 4), 0); T_EQ(R_MsaaActiveSamples(1, 1), 0);
    T_EQ(R_MsaaActiveSamples(1, 4), 4);
}

TEST(renderer_instances, upload_size_uses_wide_arithmetic) {
    T_EQ(R_InstanceBufferBytes(465524), (size_t)29793536);
}

TEST(renderer_instances, dynamic_capacity_reuses_and_grows_power_of_two) {
    T_EQ(R_InstanceBufferCapacity(0, 1), (uint32_t)16);
    T_EQ(R_InstanceBufferCapacity(16, 16), (uint32_t)16);
    T_EQ(R_InstanceBufferCapacity(16, 17), (uint32_t)32);
}

TEST(renderer_shader, environ_light_converts_to_model_lighting) {
    environLight_t env = {
        .dir = { 1, 0, 0 }, .color = { 0.4f, 0.5f, 0.6f }, .ambient = { 0.1f, 0.2f, 0.3f },
        .intensity = 0.8f, .ambient_intensity = 0.25f, .type = R_MODEL_LIGHT_DIRECT, .valid = true,
    };
    modelLighting_t lighting;
    environLight_t empty = {0};
    T_ASSERT(R_LightingFromEnviron(&env, &lighting));
    T_EQ(lighting.count, 1);
    T_EQ(lighting.lights[0].type, R_MODEL_LIGHT_DIRECT);
    T_FEQ(lighting.lights[0].dir.x, 1.0f, 0.001f);
    T_FEQ(lighting.lights[0].color.y, 0.5f, 0.001f);
    T_FEQ(lighting.lights[0].ambient_intensity, 0.25f, 0.001f);
    environLight_t rim = { .valid = true, .intensity = 0.375f, .type = R_MODEL_LIGHT_DIRECT };
    env.next = &rim;
    T_ASSERT(R_LightingFromEnviron(&env, &lighting));
    T_EQ(lighting.count, 2);
    T_FEQ(lighting.lights[1].intensity, 0.375f, 0.001f);
    T_FEQ(lighting.lights[1].ambient_intensity, 0, 0.001f);
    T_ASSERT(!R_LightingFromEnviron(&empty, &lighting));
    T_EQ(lighting.count, 0);
    T_EQ(UI_PLAYERSTAT_ENV_PHASE, 16);
    T_EQ(UI_PLAYERSTAT_CINEMATIC_PORTRAIT_COLOR, 17);
}

TEST(renderer_shader, directional_light_uses_array_schema) {
    mat4_t packed[BZ_MODEL_LIGHT_MAX];
    modelLighting_t state = {
        .ambient = { 1, 1, 1 }, .count = 1,
        .lights[0] = {
            .dir = { 1, 2, 3 }, .color = { 4, 5, 6 }, .ambient = { 7, 8, 9 },
            .intensity = 0.5f, .ambient_intensity = 0.5f, .type = R_MODEL_LIGHT_DIRECT,
        },
    };
    R_PackModelLighting(packed, &state);
    T_EQ(packed[0].v[3], 1.0f); T_EQ(packed[0].v[4], -1.0f); T_EQ(packed[0].v[6], -3.0f);
    T_EQ(packed[0].v[8], 4.0f); T_EQ(packed[0].v[11], 0.5f);
    T_EQ(packed[0].v[12], 4.5f); T_EQ(packed[0].v[14], 5.5f); T_EQ(packed[0].v[15], 1.0f);
}

TEST(renderer_shader, point_light_packs_authored_range) {
    mat4_t packed[BZ_MODEL_LIGHT_MAX];
    modelLighting_t state = { .count = 1, .lights[0] = {
        .type = R_MODEL_LIGHT_OMNI, .atten_start = 0.08f, .atten_end = 0.22f, .intensity = 4.5f,
    }};
    R_PackModelLighting(packed, &state);
    T_EQ(packed[0].v[4], 0.22f);
    T_EQ(packed[0].v[7], 0.08f);
    T_EQ(packed[0].v[11], 4.5f);
}

TEST(renderer_shader, lighting_state_packs_all_sources) {
    mat4_t packed[BZ_MODEL_LIGHT_MAX];
    modelLighting_t state = { .count = 3 };
    FOR_LOOP(i, state.count) {
        state.lights[i].type = R_MODEL_LIGHT_DIRECT;
        state.lights[i].color.x = (float)i + 1.0f;
        state.lights[i].intensity = 1.0f;
    }
    R_PackModelLighting(packed, &state);
    T_EQ(packed[0].v[8], 1.0f); T_EQ(packed[1].v[8], 2.0f); T_EQ(packed[2].v[8], 3.0f);
}

TEST(renderer_shader, grass_state_uses_one_matrix) {
    mat4_t packed;
    modelGrass_t grass = {
        .camera = { 1, 2 }, .fade = { 3, 4 }, .time = 5, .wind = { 6, 7, 8 },
        .phase = { 9, 10, 11, 12 }, .height = { 13, 14 }, .enabled = true,
    };
    R_PackModelGrass(&packed, &grass);
    FOR_LOOP(i, 14) T_EQ(packed.v[i], (float)i + 1.0f);
    T_EQ(packed.v[14], 1.0f); T_EQ(packed.v[15], 0.0f);
    grass.enabled = false; R_PackModelGrass(&packed, &grass); T_EQ(packed.v[14], 0.0f); T_EQ(packed.v[15], 0.0f);
}

TEST(renderer_bones, model_shader_preserves_high_palette_indices) {
    memset(&tr, 0, sizeof(tr));
    test_shader_source(1, &sd_model, true, NULL);
    T_NOT_NULL(strstr(shader_src, "uniform mat4 u_bones[128];"));
    T_EQ(sd_model.Uniforms[0].count, BZ_BONE_PALETTE_MAX);
    T_EQ(sd_model.Uniforms[0].count_offset, offsetof(modelState_t, boneCount));
    T_ASSERT(sd_model.Uniforms[0].counted);
    T_NULL(strstr(shader_src, "BZ_BONE_COUNT"));
    /* Slot 83 must stay 83: the old clamp redirected it to 63 with a 64-matrix palette. */
    T_NOT_NULL(strstr(shader_src, "int boneIdx = int(a_skin1[i]) + int(u_firstBoneLookupIndex);"));
    T_NULL(strstr(shader_src, "#define BZ_USE_INSTANCING"));
}

TEST(renderer_bones, instanced_shader_uses_the_same_palette_contract) {
    test_shader_source(1, &sd_model, true, "#define BZ_USE_INSTANCING 1\n");
    T_NOT_NULL(strstr(shader_src, "#define BZ_USE_INSTANCING 1\n"));
    T_NOT_NULL(strstr(shader_src, "uniform mat4 u_bones[128];"));
    T_NOT_NULL(strstr(shader_src, "int boneIdx = int(a_skin1[i]) + int(u_firstBoneLookupIndex);"));
}

TEST(renderer_shader, normal_model_defines_do_not_inherit_instancing) {
    T_NOT_NULL(strstr(R_ShaderDefines(true), "#define BZ_USE_INSTANCING 1\n"));
    T_NULL(strstr(R_ShaderDefines(false), "BZ_USE_INSTANCING"));
}

TEST(renderer_shader, model_fog_masks_unshaded_fragments) {
    char const *unshaded, *fog_sample;

    test_shader_source(1, &sd_model, false, NULL);
    unshaded = strstr(shader_src, "if (!u_unshaded)");
    fog_sample = strstr(shader_src, "float fog = get_fogofwar();");
    T_NOT_NULL(unshaded);
    T_NOT_NULL(fog_sample);
    if (!unshaded || !fog_sample) return;
    T_ASSERT(unshaded < fog_sample);
    T_NOT_NULL(strstr(shader_src, "if (fog <= 0.0) discard;"));
    T_NOT_NULL(strstr(shader_src, "col.rgb *= fog;"));
}

/* gs_load assigns sampler units in declaration order (texture, shadowmap, fogOfWar);
 * the world frame binds the fog texture on unit 2, so the model layout must keep that slot. */
TEST(renderer_shader, model_fog_sampler_uses_world_fog_texture_unit) {
    FOR_LOOP(instancing, 2) {
        modelProg_t shader = {0};

        reset_shader();
        R_LoadModelShader(&shader, instancing != 0);
        T_EQ(shader.state.fogOfWar, 2);
        R_DeleteShader(&shader.prog);
    }
}

/* GLSL 120 does not accept implicit integer-to-float conversion in these fog-raycast expressions. */
TEST(renderer_shader, fog_raycast_uses_float_literals_for_glsl120) {
    FILE *file = fopen("renderer/r_fogofwar.c", "rb");
    char line[256];
    bool up = false, z = false, invalid = false;

    T_NOT_NULL(file);
    while (file && fgets(line, sizeof(line), file)) {
        if (strstr(line, "vec3 up = vec3(0.0, 0.0, 1.0)")) up = true;
        if (strstr(line, "pos.z = 0.0")) z = true;
        if (strstr(line, "vec3 up = vec3(0, 0, 1)") || strstr(line, "pos.z = 0;")) invalid = true;
    }
    if (file) fclose(file);
    T_ASSERT(up); T_ASSERT(z); T_ASSERT(!invalid);
}

/* PRE2 supports non-additive filter modes; the shared particle pass must not collapse them to alpha blend. */
TEST(renderer_shader, world_particles_support_pre2_modulate_filter_modes) {
    FILE *file = fopen("renderer/r_particles.c", "rb");
    char line[256];
    bool modulate = false, modulate2x = false, alpha_key_state = false;

    T_NOT_NULL(file);
    while (file && fgets(line, sizeof(line), file)) {
        if (strstr(line, "case BLEND_MODE_MODULATE:")) modulate = true;
        if (strstr(line, "case BLEND_MODE_MODULATE_2X:")) modulate2x = true;
        if (strstr(line, "blend_mode == BLEND_MODE_ALPHAKEY")) alpha_key_state = true;
    }
    if (file) fclose(file);
    T_ASSERT(modulate); T_ASSERT(modulate2x); T_ASSERT(alpha_key_state);
}

/* WC3 waterfalls are PRE2-only MDX models, so their shared particle shader must consume the world FOW mask. */
TEST(renderer_shader, world_particles_sample_fog_of_war) {
    FILE *file = fopen("renderer/r_particles.c", "rb");
    char line[256];
    bool matrix = false, sampler = false, coord = false, shade = false, define = false;

    T_NOT_NULL(file);
    while (file && fgets(line, sizeof(line), file)) {
        if (strstr(line, "UNIFORM(textureMatrix,")) matrix = true;
        if (strstr(line, "UNIFORM(fogOfWar,")) sampler = true;
        if (strstr(line, "v_texcoord2 = (u_textureMatrix * vec4(pos, 1.0)).xy")) coord = true;
        if (strstr(line, "col.rgb *= texture(u_fogOfWar, v_texcoord2).r")) shade = true;
        if (strstr(line, "#define USE_FOGOFWAR 1\\n")) define = true;
    }
    if (file) fclose(file);
    T_ASSERT(matrix); T_ASSERT(sampler); T_ASSERT(coord); T_ASSERT(shade); T_ASSERT(define);
}

static handle_t shader_alloc(long size) { return shader_test.memory = test_alloc(size); }

/* Each case starts with empty caches and independent driver counters. */
static void reset_shader(void) {
    ri.MemAlloc = shader_alloc; ri.MemFree = test_free;
    R_ShutdownModelShader();
    memset(&shader_test, 0, sizeof(shader_test));
    shader_test.logsize = 64;
}

TEST(renderer_shader, default_world_shader_accepts_environment_lights) {
    memset(shader_src, 0, sizeof(shader_src));
    test_shader_source(1, &sd_default, true, NULL);
    T_ASSERT(strstr(shader_src, "uniform int u_lightCount;") != NULL);
    T_ASSERT(strstr(shader_src, "uniform mat4 u_lights[8];") != NULL);
    T_ASSERT(strstr(shader_src, "environment_lighting") != NULL);

    memset(shader_src, 0, sizeof(shader_src));
    test_shader_source(1, &sd_default, false, NULL);
    T_ASSERT(strstr(shader_src, "if (u_lightCount > 0)") != NULL);
    T_ASSERT(strstr(shader_src, "clamp(v_lighting, vec3(0.0), vec3(1.0))") != NULL);
    T_ASSERT(strstr(shader_src, "mix(0.35, 1.0") != NULL);
}

/* Exercise the shadow descriptor's actual upload ABI and cache across fog enable/disable transitions. */
TEST(renderer_shader, shadow_fog_uploads_colour_range_and_disable) {
    spriteProg_t shader = {0};
    reset_shader(); R_LoadShader(&sd_shadow_splat, NULL, &shader); R_ApplyShader(&shader);
    memset(&upload, 0, sizeof(upload));
    shader.state.fogEnable = true;
    R_ApplyShader(&shader); T_EQ(upload.calls, 1); T_EQ(upload.integer, 1);
    shader.state.fogColor = (vec3_t){0.2f, 0.3f, 0.4f};
    R_ApplyShader(&shader); T_EQ(upload.calls, 2); T_EQ(upload.width, 3);
    T_FEQ(upload.data[0], 0.2f, 0.0001f); T_FEQ(upload.data[2], 0.4f, 0.0001f);
    shader.state.fogParams = (vec2_t){800, 3500};
    R_ApplyShader(&shader); T_EQ(upload.calls, 3); T_EQ(upload.width, 2);
    T_EQ(upload.data[0], 800); T_EQ(upload.data[1], 3500);
    R_ApplyShader(&shader); T_EQ(upload.calls, 3);
    shader.state.fogEnable = false;
    R_ApplyShader(&shader); T_EQ(upload.calls, 4); T_EQ(upload.integer, 0);
    R_DeleteShader(&shader.prog);
}

TEST(renderer_shader, model_cache_checks_compile_and_link_once) {
    reset_shader();
    modelProg_t *shader = R_ModelShader();
    T_NOT_NULL(shader); T_ASSERT(R_ModelShader() == shader);
    T_EQ(shader_test.creates, 2); T_EQ(shader_test.links, 1); T_EQ(shader_test.deleted, 2);
    T_EQ(shader_test.exitcode, 0); T_EQ(shader_test.logs, 0);
    R_ShutdownModelShader();
}

TEST(renderer_shader, instanced_cache_initializes_full_identity_palette_once) {
    reset_shader();
    modelProg_t *shader = R_ModelShaderInstanced();
    T_NOT_NULL(shader); T_ASSERT(R_ModelShaderInstanced() == shader);
    T_EQ(shader_test.creates, 2); T_EQ(shader_test.links, 1); T_EQ(shader_test.uploads, 0);
    FOR_LOOP(i, BZ_BONE_PALETTE_MAX) FOR_LOOP(j, 16) T_EQ(shader->state.bones[i].v[j], j % 5 == 0 ? 1.0f : 0.0f);
    T_EQ(shader_test.deleted, 2); T_EQ(shader_test.exitcode, 0);
    R_ShutdownModelShader();
}

/* A rejected stage must terminate before binding or caching an invalid/unskinned program. */
TEST(renderer_shader, failed_compile_or_link_never_returns_a_model_fallback) {
    static const GLenum stages[] = { GL_VERTEX_SHADER, GL_FRAGMENT_SHADER, GL_LINK_STATUS };
    FOR_LOOP(i, sizeof(stages) / sizeof(stages[0])) {
        reset_shader(); shader_test.fail = stages[i];
        if (!setjmp(shader_exit)) {
            R_ModelShader(); T_ASSERT(false);
        }
        T_EQ(shader_test.exitcode, EXIT_FAILURE); T_EQ(shader_test.uses, 0);
        T_EQ(shader_test.links, stages[i] == GL_LINK_STATUS ? 1 : 0);
        T_EQ(shader_test.logs, 1); T_ASSERT(!model_shader_loaded);
        free(shader_test.memory);
    }
}

TEST(renderer_shader, instanced_link_failure_is_fatal_without_palette_upload) {
    reset_shader(); shader_test.fail = GL_LINK_STATUS;
    if (!setjmp(shader_exit)) {
        R_ModelShaderInstanced(); T_ASSERT(false);
    }
    T_EQ(shader_test.exitcode, EXIT_FAILURE); T_EQ(shader_test.uses, 0); T_EQ(shader_test.uploads, 0);
    T_ASSERT(!instanced_shader_loaded); free(shader_test.memory);
}

TEST(renderer_shader, failures_remain_fatal_without_a_driver_log_buffer) {
    FOR_LOOP(i, 2) {
        reset_shader(); shader_test.fail = GL_LINK_STATUS;
        shader_test.logsize = i ? 64 : 0; shader_test.noalloc = i;
        if (!setjmp(shader_exit)) {
            R_ModelShader(); T_ASSERT(false);
        }
        T_EQ(shader_test.exitcode, EXIT_FAILURE); T_EQ(shader_test.logs, 0); T_EQ(shader_test.uses, 0);
        free(shader_test.memory);
    }
}

TEST(renderer_texture, red_blue_swap_preserves_other_channels) {
    uint8_t rgba[] = { 1, 2, 3, 4, 5, 6, 7, 8 }, rgb[] = { 9, 10, 11 };
    R_SwapRedBlue(rgba, 2, 4); R_SwapRedBlue(rgb, 1, 3);
    T_EQ(rgba[0], (uint8_t)3); T_EQ(rgba[1], (uint8_t)2); T_EQ(rgba[2], (uint8_t)1); T_EQ(rgba[3], (uint8_t)4);
    T_EQ(rgba[4], (uint8_t)7); T_EQ(rgba[7], (uint8_t)8);
    T_EQ(rgb[0], (uint8_t)11); T_EQ(rgb[1], (uint8_t)10); T_EQ(rgb[2], (uint8_t)9);
}

TEST(renderer_texture, rgba_upload_preserves_red_blue_and_alpha) {
    texture_t tex = { .texid = 99 };
    color32_t pixel = { 241, 37, 9, 123 };
    upload_count = 0;
    R_LoadTextureMipLevel(&tex, &(texMip_t){ &pixel, 0, 1, 0, PIXEL_RGBA }); T_EQ(upload_count, 0);
    R_LoadTextureMipLevel(&tex, &(texMip_t){ &pixel, 1, 1, 0, PIXEL_RGBA });
    T_EQ(upload_count, 1); T_EQ(upload_format, GL_RGBA);
    T_ASSERT(tex.has_first_pixel); T_ASSERT(!memcmp(&tex.first_pixel, &pixel, sizeof(pixel)));
    color32_t other = {9, 7, 5, 3};
    R_LoadTextureMipLevel(&tex, &(texMip_t){ &other, 1, 1, 1, PIXEL_BGRA });
    T_ASSERT(!memcmp(&tex.first_pixel, &pixel, sizeof(pixel)));
    R_LoadTextureMipLevel(&tex, &(texMip_t){ &pixel, 1, 1, 0, PIXEL_RGBA });
    T_EQ(upload_pixel.r, 241); T_EQ(upload_pixel.g, 37); T_EQ(upload_pixel.b, 9); T_EQ(upload_pixel.a, 123);
}

/* Emulate the advertised API, not the host OS; check byte order, ownership and the EXT/APPLE format pairs. */
TEST(renderer_texture, source_format_and_context_select_upload_without_redundant_copies) {
    static const struct { cstring_t version, extension; GLenum internal; } cases[] = {
        { "3.1", "", GL_RGBA },
        { "OpenGL ES 3.0", "GL_EXT_texture_format_BGRA8888", BZ_GL_BGRA },
        { "OpenGL ES 3.0", "GL_APPLE_texture_format_BGRA8888", GL_RGBA },
        { "OpenGL ES 3.0", "", 0 },
    };
    texture_t tex = { .texid = 99 };
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        test_version = cases[i].version; test_extension = cases[i].extension;
        R_InitTextureFormats();
        T_EQ(r_bgra_internal, cases[i].internal);
        uint32_t queries = ext_count;
        FOR_LOOP(src, 2) {
            color32_t pixel = src == PIXEL_BGRA ? (color32_t){9, 37, 241, 123} : (color32_t){241, 37, 9, 123};
            color32_t saved = pixel;
            bool convert = src == PIXEL_BGRA && !cases[i].internal;
            alloc_count = free_count = 0;
            R_LoadTextureMipLevel(&tex, &(texMip_t){ &pixel, 1, 1, 0, src });
            T_ASSERT(tex.has_first_pixel); T_EQ(tex.first_pixel.r, 241); T_EQ(tex.first_pixel.g, 37);
            T_EQ(tex.first_pixel.b, 9); T_EQ(tex.first_pixel.a, 123);
            T_EQ(upload_format, src == PIXEL_BGRA && !convert ? BZ_GL_BGRA : GL_RGBA);
            T_EQ(upload_internal, src == PIXEL_BGRA && !convert ? cases[i].internal : GL_RGBA);
            T_EQ(upload_pixel.r, src == PIXEL_BGRA && !convert ? 9 : 241);
            T_EQ(upload_pixel.b, src == PIXEL_BGRA && !convert ? 241 : 9);
            T_EQ(upload_pixel.g, 37); T_EQ(upload_pixel.a, 123);
            T_EQ(alloc_count, convert ? 1 : 0); T_EQ(free_count, alloc_count);
            T_ASSERT(!memcmp(&pixel, &saved, sizeof(pixel)));
            if (!convert) T_ASSERT(upload_data == &pixel);
            T_EQ(ext_count, queries);
        }
        alloc_count = 0;
        R_LoadTextureMipLevel(&tex, &(texMip_t){ NULL, 1, 1, 0, PIXEL_BGRA });
        T_NULL(upload_data); T_EQ(alloc_count, 0); T_ASSERT(!tex.has_first_pixel);
    }
}

TEST(renderer_texture, blp1_palette_upload_is_rgba) {
    struct { struct tBLP1Header hdr; color32_t pal[256]; uint8_t index; } file = {0};
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    r_bgra_internal = 0;
    file.hdr.magic = ID_BLP1; file.hdr.type = 1; file.hdr.width = file.hdr.height = 1;
    file.hdr.offsets[0] = offsetof(__typeof__(file), index); file.hdr.lengths[0] = 1;
    file.pal[0] = (color32_t){9, 37, 241, 0};
    test_free(R_LoadTextureBLP1(&file, sizeof(file)));
    T_EQ(upload_format, GL_RGBA);
    T_EQ(upload_pixel.r, 241); T_EQ(upload_pixel.g, 37); T_EQ(upload_pixel.b, 9); T_EQ(upload_pixel.a, 255);
}

/* Issue 684: inspect the actual decoder-to-GL handoff, including every edge
 * and mip. Transparent source borders and nonzero borders must both survive. */
TEST(renderer_texture, blp1_preserves_shadow_borders_and_all_mip_texels) {
    struct { struct tBLP1Header hdr; color32_t pal[256]; uint8_t data[340]; } file = {0};
    static uint32_t const sizes[][2] = { {9, 9}, {16, 8} };
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(shape, 2) FOR_LOOP(border, 2) FOR_LOOP(format, 2) {
        uint32_t offset = 0, levels = shape ? 4 : 1;
        memset(&file, 0, sizeof(file));
        file.hdr = (struct tBLP1Header){ .magic = ID_BLP1, .type = 1, .alphaBits = 8,
            .width = sizes[shape][0], .height = sizes[shape][1], .hasMipmaps = shape };
        file.pal[0] = (color32_t){ 9, 37, 241, 0 };
        FOR_LOOP(level, levels) {
            uint32_t w = file.hdr.width >> level, h = file.hdr.height >> level, count = w * h;
            file.hdr.offsets[level] = offsetof(__typeof__(file), data) + offset;
            file.hdr.lengths[level] = count * 2;
            FOR_LOOP(y, h) FOR_LOOP(x, w) {
                bool edge = !x || !y || x == w - 1 || y == h - 1;
                file.data[offset + count + y * w + x] = edge && !border ? 0 : 17 + (x + y * w + level * 13) % 239;
            }
            offset += count * 2;
        }
        upload_count = 0; r_bgra_internal = format ? GL_RGBA : 0;
        texture_t *texture = R_LoadTextureBLP1Named(&file, sizeof(file),
            "ReplaceableTextures\\Shadows\\BuildingShadowSmall.blp");
        T_EQ(texture->width, file.hdr.width); T_EQ(texture->height, file.hdr.height);
        T_EQ(upload_count, levels);
        FOR_LOOP(level, levels) {
            uint32_t w = file.hdr.width >> level, h = file.hdr.height >> level;
            uint8_t const *alpha = (uint8_t const *)&file + file.hdr.offsets[level] + w * h;
            T_EQ(upload_mips[level].width, w); T_EQ(upload_mips[level].height, h);
            T_EQ(upload_mips[level].level, level);
            FOR_LOOP(i, w * h) {
                T_EQ(upload_mips[level].pixels[i].a, alpha[i]);
                T_EQ(upload_mips[level].pixels[i].r, format ? 9 : 241);
            }
        }
        test_free(texture);
    }
}

TEST(renderer_texture, blp1_jpeg_zero_alpha_bits_preserves_authored_alpha_band) {
    /* A 1x1 four-band baseline JPEG whose blocks are all DC 0, so every band decodes to 128. */
    static uint8_t const jpeg[] = {
        0xFF, 0xD8, 0xFF, 0xDB, 0x00, 0x43, 0x00,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
        0xFF, 0xC4, 0x00, 0x14, 0x00, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00,
        0xFF, 0xC4, 0x00, 0x14, 0x10, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x00,
        0xFF, 0xC0, 0x00, 0x14, 8, 0, 1, 0, 1, 4, 1, 0x11, 0, 2, 0x11, 0, 3, 0x11, 0, 4, 0x11, 0,
        0xFF, 0xDA, 0x00, 0x0E, 4, 1, 0, 2, 0, 3, 0, 4, 0, 0, 0x3F, 0,
        0x00, 0xFF, 0xD9,
    };
    struct { struct tBLP1Header hdr; uint32_t header_size; uint8_t data[sizeof(jpeg)]; } file = {0};
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    r_bgra_internal = 0;
    file.hdr.magic = ID_BLP1; file.hdr.type = 0; file.hdr.width = file.hdr.height = 1;
    file.hdr.offsets[0] = offsetof(__typeof__(file), data); file.hdr.lengths[0] = sizeof(jpeg);
    memcpy(file.data, jpeg, sizeof(jpeg));
    file.hdr.alphaBits = 8; /* A declared alpha band is authored data, as in Goldmine.blp. */
    test_free(R_LoadTextureBLP1(&file, sizeof(file)));
    T_EQ(upload_pixel.a, 128);
    file.hdr.alphaBits = 0; /* Some JPEG BLPs carry a meaningful fourth band despite this header value. */
    test_free(R_LoadTextureBLP1(&file, sizeof(file)));
    T_EQ(upload_pixel.r, 128); T_EQ(upload_pixel.a, 128);
    test_free(R_LoadTextureBLP1Named(&file, sizeof(file), "Textures\\Base.blp"));
    T_EQ(upload_pixel.r, 128); T_EQ(upload_pixel.a, 255);
}

TEST(renderer_texture, blp2_raw_palette_and_dxt_upload_are_rgba) {
    struct { struct tBLP2Header hdr; uint8_t data[16]; } file = {0};
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    r_bgra_internal = 0;
    file.hdr.magic = ID_BLP2; file.hdr.type = 1; file.hdr.width = file.hdr.height = 1;
    file.hdr.offsets[0] = offsetof(__typeof__(file), data); file.hdr.lengths[0] = 4;
    file.hdr.encoding = 3; file.hdr.alphaDepth = 8;
    memcpy(file.data, (uint8_t[]){9, 37, 241, 123}, 4);
    test_free(R_LoadTextureBLP2(&file, sizeof(file)));
    T_EQ(upload_format, GL_RGBA);
    T_EQ(upload_pixel.r, 241); T_EQ(upload_pixel.b, 9); T_EQ(upload_pixel.a, 123);
    file.hdr.encoding = 1; file.hdr.alphaDepth = 0;
    file.hdr.palette[0] = (color32_t){9, 37, 241, 0}; file.data[0] = 0;
    test_free(R_LoadTextureBLP2(&file, sizeof(file)));
    T_EQ(upload_pixel.r, 241); T_EQ(upload_pixel.b, 9); T_EQ(upload_pixel.a, 255);
    file.hdr.encoding = 2; file.hdr.width = file.hdr.height = 4; file.hdr.lengths[0] = 8;
    memcpy(file.data, (uint8_t[]){0, 248, 31, 0, 0, 0, 0, 0}, 8);
    test_free(R_LoadTextureBLP2(&file, sizeof(file)));
    T_EQ(upload_pixel.r, 255); T_EQ(upload_pixel.g, 0); T_EQ(upload_pixel.b, 0); T_EQ(upload_pixel.a, 255);
}

TEST(renderer_texture, pcx_palette_upload_is_rgba) {
    uint8_t file[128 + 1 + 769] = {0};
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    file[0] = 10; file[2] = 1; file[3] = 8; file[65] = 1; file[66] = 1;
    file[129] = 12; file[130] = 241; file[131] = 37; file[132] = 9;
    test_free(R_LoadTexturePCX(file, sizeof(file)));
    T_EQ(upload_format, GL_RGBA);
    T_EQ(upload_pixel.r, 241); T_EQ(upload_pixel.g, 37); T_EQ(upload_pixel.b, 9); T_EQ(upload_pixel.a, 255);
}

TEST(renderer_texture, dds_channel_masks_use_the_common_upload_capabilities) {
    /* DDS header: 124 bytes after magic, 32-bit RGB+alpha, one 1x1 mip. */
    uint32_t file[33] = { [0] = MAKEFOURCC('D','D','S',' '), [1] = 124, [3] = 1, [4] = 1, [7] = 1,
        [19] = 32, [20] = 0x41, [22] = 32, [24] = 0xff00, [26] = 0xff000000 };
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(bgra, 2) {
        file[23] = bgra ? 0xff0000 : 0xff; file[25] = bgra ? 0xff : 0xff0000;
        color32_t pixel = bgra ? (color32_t){9, 37, 241, 123} : (color32_t){241, 37, 9, 123};
        memcpy(file + 32, &pixel, sizeof(pixel));
        FOR_LOOP(support, 2) {
            r_bgra_internal = support ? GL_RGBA : 0;
            test_free(R_LoadTextureDDS(file, sizeof(file)));
            T_EQ(upload_format, bgra && support ? BZ_GL_BGRA : GL_RGBA);
            T_EQ(upload_pixel.r, bgra && support ? 9 : 241);
            T_EQ(upload_pixel.b, bgra && support ? 241 : 9);
            T_EQ(upload_pixel.a, 123);
        }
    }
}

TEST(renderer_stats, triangles_include_instanced_amplification) {
    T_EQ(R_PrimitiveTriangles(GL_TRIANGLES, 12, 100), (uint64_t)400);
    T_EQ(R_PrimitiveTriangles(GL_LINES, 12, 100), (uint64_t)0);
}

/* File lookup probes the exact reference first and only substitutes the supported BLP representation. */
static cstring_t texture_file;
static uint32_t texture_reads;
static int test_texture_read(cstring_t name, void **buffer) {
    texture_reads++;
    *buffer = !strcmp(name, texture_file) ? (void *)&texture_reads : NULL;
    return *buffer ? sizeof(texture_reads) : -1;
}

TEST(renderer_texture, authored_extensions_resolve_without_losing_real_files) {
    static const struct { cstring_t name, file; uint32_t reads; bool found; } cases[] = {
        { "White_mask.tga", "White_mask.blp", 2, true },
        { "Cliff0.TGA", "Cliff0.blp", 2, true },
        { "Cliff0.tga", "Cliff0.tga", 1, true },
        { "Tree", "Tree.blp", 2, true },
        { "Tree.blp", "Tree.blp", 1, true },
        { "Missing.tga", "", 2, false },
        { "Missing.blp", "", 1, false },
        { "Missing.dds", "", 1, false },
        { "Missing.pcx", "", 1, false },
        { "Missing", "", 2, false },
    };
    int (*read_file)(cstring_t, void **) = ri.FS_ReadFile;
    ri.FS_ReadFile = test_texture_read;
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        PATHSTR path; void *buffer = NULL;
        texture_file = cases[i].file; texture_reads = 0;
        T_EQ(R_ReadTextureFile(cases[i].name, path, &buffer) >= 0, cases[i].found);
        T_EQ(texture_reads, cases[i].reads);
        if (cases[i].found) { T_NOT_NULL(buffer); T_STREQ(path, cases[i].file); }
        else T_NULL(buffer);
    }
    ri.FS_ReadFile = read_file;
}

TEST(renderer_terrain, cliff_ramps_require_adjacent_corners_one_level_apart) {
    static const uint8_t edge[][2] = { {0,1}, {1,3}, {3,2}, {2,0} };
    war3mapVertex_t tile[4] = {0};
    T_ASSERT(!R_IsCliffRamp(tile));
    FOR_LOOP(i, 4) {
        memset(tile, 0, sizeof(tile));
        tile[edge[i][0]].ramp = tile[edge[i][1]].ramp = 1;
        tile[edge[i][0]].level = tile[edge[i][1]].level = 1;
        T_ASSERT(!R_IsCliffRamp(tile)); /* Human01 HABH had two high corners, not a ramp slope. */
        tile[edge[i][0]].level = 0;
        T_ASSERT(R_IsCliffRamp(tile));
        tile[edge[i][1]].level = 2;
        T_ASSERT(!R_IsCliffRamp(tile)); /* Native transitions contain LH/HX, never LX. */
        tile[edge[i][0]].level = 1;
        T_ASSERT(R_IsCliffRamp(tile));
        tile[edge[i][0]].level = 2; tile[edge[i][1]].level = 1;
        T_ASSERT(R_IsCliffRamp(tile));
    }
    memset(tile, 0, sizeof(tile));
    tile[0].ramp = 1; tile[0].level = 1;
    T_ASSERT(!R_IsCliffRamp(tile));
    tile[3].ramp = 1;
    T_ASSERT(!R_IsCliffRamp(tile)); /* Diagonals are not transition edges. */
    tile[1].ramp = 1;
    T_ASSERT(!R_IsCliffRamp(tile));
    tile[2].ramp = 1;
    T_ASSERT(!R_IsCliffRamp(tile));
}

TEST(renderer_terrain, cliff_texture_skips_non_cliff_corners) {
    static const struct { uint8_t cliff[4]; uint32_t want; } cases[] = {
        { .cliff = {1,15,15,15}, .want = 1 }, /* Human02Interlude (10,29), AACA. */
        { .cliff = {1,1,1,15}, .want = 1 }, /* Human02Interlude (65,35), ABBA. */
        { .cliff = {0,1,0,1}, .want = 1 }, /* SW wins over other authored indices. */
        { .cliff = {0,1,0,15}, .want = 0 }, /* Then SE; zero is a valid texture. */
        { .cliff = {0,1,15,15}, .want = 1 }, /* Then NW. */
        { .cliff = {1,15,15,15}, .want = 1 }, /* Then NE. */
        { .cliff = {15,15,15,15}, .want = 0 }, /* No nearby explicit type: retail's error default. */
    };
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        war3mapVertex_t verts[4] = {0};
        war3map_t map = { .width = 2, .height = 2, .vertices = verts };
        FOR_LOOP(j, 4) verts[3-j].cliff = cases[i].cliff[j];
        T_EQ(R_CliffTexture(&map, 0, 0), cases[i].want);
    }
}

TEST(renderer_terrain, cliff_texture_searches_retail_neighbourhood) {
    war3mapVertex_t verts[49];
    war3map_t map = { .width = 7, .height = 7, .vertices = verts };
    FOR_LOOP(i, 49) verts[i] = (war3mapVertex_t){ .cliff = 15 };
    /* X-major, not nearest-distance or row-major; include the full radius of two. */
    verts[1+5*7].cliff = 2; verts[2+1*7].cliff = 1;
    T_EQ(R_CliffTexture(&map, 3, 3), 2);
    verts[1+5*7].cliff = 15;
    T_EQ(R_CliffTexture(&map, 3, 3), 1);
    verts[2+1*7].cliff = 15; verts[0+3*7].cliff = 2;
    T_EQ(R_CliffTexture(&map, 3, 3), 0); /* Outside the search radius. */
    verts[2+2*7].cliff = 1;
    T_EQ(R_CliffTexture(&map, 0, 0), 1); /* Lower map edge: no unsigned underflow. */
    verts[4+4*7].cliff = 2;
    T_EQ(R_CliffTexture(&map, 5, 5), 2); /* Upper map edge: no out-of-bounds read. */
    verts[5+5*7].cliff = 1;
    T_EQ(R_CliffTexture(&map, 5, 5), 1); /* Own corners take priority over neighbours. */
}

TEST(renderer_terrain, undead04_waygate_cliff_type_from_native_corners) {
    /* W3E byte 6 at x=91..95, y=52..56. Cell (93,54) has four 15s, but (92,56) names CLgr. */
    static const uint8_t packed[25] = {
        0xf6, 0xf6, 0xf6, 0xf6, 0xf6,
        0xf6, 0xf6, 0x06, 0xf6, 0x06,
        0xf4, 0xf6, 0xf6, 0xf6, 0xf6,
        0xf4, 0xf4, 0xf4, 0xf4, 0xf6,
        0xf4, 0x04, 0xf4, 0xf4, 0xf4,
    };
    war3mapVertex_t verts[25];
    war3map_t map = { .width = 5, .height = 5, .vertices = verts };
    FOR_LOOP(i, 25) verts[i] = (war3mapVertex_t){ .cliff = packed[i] >> 4, .level = packed[i] & 15 };
    T_EQ(R_CliffTexture(&map, 2, 2), 0);
    verts[1+4*5].cliff = 1;
    T_EQ(R_CliffTexture(&map, 2, 2), 1); /* Selection follows the data, not grass or ground index. */
    T_EQ(verts[2+2*5].cliff, 15); /* Resolution must not rewrite authored corner indices. */
}

/* Exercise the terrain/cliff bakers with real height normals, mocking asset lookup and draw submission. */
void R_DrawBuffer(buffer_t const *buffer, uint32_t count) {
    (void)buffer;
    ground_draw_test.calls++;
    ground_draw_test.full_count += count;
}
static void test_ground_draw_range(buffer_t const *buffer, drawRange_t const *draw) {
    (void)buffer;
    T_ASSERT(ground_draw_test.range_count < 128);
    ground_draw_test.calls++;
    ground_draw_test.range_first[ground_draw_test.range_count] = draw->first;
    ground_draw_test.range_vertices[ground_draw_test.range_count] = draw->count;
    ground_draw_test.range_count++;
}
line3_t R_LineForScreenPoint(viewDef_t const *view, float x, float y) { return (line3_t){0}; }
texture_t const *R_BlightTexture(void) { return texture_load_result; }
w3TerrainArt_t const *R_TerrainArt(uint32_t id) { (void)id; return NULL; }
void R_BuildCameraHeightMap(cameraHeightBuild_t const *build) { (void)build; }
void R_FreeCameraHeightMap(cameraHeightMap_t *map) { (void)map; }
void R_ShutdownFogOfWar(void) {}
void R_InitFogOfWar(uint32_t width, uint32_t height) { (void)width; (void)height; }
maplayer_t *R_BuildMapSegmentWater(war3map_t const *map, uint32_t sx, uint32_t sy) {
    (void)map; (void)sx; (void)sy; return NULL;
}
static struct { uint32_t enables, disables, offsets; float factor, units; } splat_bias;
static void test_splat_enable(GLenum cap) { if (cap == GL_POLYGON_OFFSET_FILL) splat_bias.enables++; }
static void test_splat_disable(GLenum cap) { if (cap == GL_POLYGON_OFFSET_FILL) splat_bias.disables++; }
static void test_splat_polygon_offset(GLfloat factor, GLfloat units) {
    splat_bias.offsets++; splat_bias.factor = factor; splat_bias.units = units;
}
/* Capture real splat batching and draw order without a GL context. The
 * ground renderer is included as production C below; only GPU calls are
 * intercepted, including shader/texture binding. */
#define SPLAT_TEST_DRAW_MAX 12
#define SPLAT_TEST_VERTEX_CAPTURE 128
typedef struct {
    texture_t const *texture;
    uint32_t count;
    vertex_t vertices[SPLAT_TEST_VERTEX_CAPTURE];
} splatTestDraw_t;
static struct {
    uint32_t uploads, draws, binds, shader_sets, depth_restores;
    texture_t const *texture;
    splatTestDraw_t results[SPLAT_TEST_DRAW_MAX];
} splat_submit;
static void test_splat_bind_texture(texture_t const *texture, uint32_t unit) {
    (void)unit;
    splat_submit.texture = texture;
    splat_submit.binds++;
}
static void test_splat_wrap_texture(texture_t const *texture, bool s, bool t) {
    (void)texture; (void)s; (void)t;
}
static void test_splat_apply_shader(void *shader) {
    (void)shader;
    splat_submit.shader_sets++;
}
static void test_splat_bind_buffer(GLenum target, GLuint handle) { (void)target; (void)handle; }
static void test_splat_bind_vao(GLuint handle) { (void)handle; }
static void test_splat_blend_func(GLenum src, GLenum dst) { (void)src; (void)dst; }
static void test_splat_depth_mask(GLboolean enabled) {
    if (enabled) splat_submit.depth_restores++;
}
static void test_splat_buffer_data(GLenum target, GLsizeiptr size, void const *data, GLenum usage) {
    uint32_t count;
    (void)target; (void)usage;
    T_ASSERT(size >= 0 && size % sizeof(vertex_t) == 0);
    count = (uint32_t)(size / sizeof(vertex_t));
    T_ASSERT(splat_submit.draws < SPLAT_TEST_DRAW_MAX);
    splatTestDraw_t *draw = &splat_submit.results[splat_submit.draws];
    draw->count = count;
    draw->texture = splat_submit.texture;
    if (count <= SPLAT_TEST_VERTEX_CAPTURE)
        memcpy(draw->vertices, data, size);
    splat_submit.uploads++;
}
static void test_splat_draw_arrays(GLenum mode, GLint first, GLsizei count) {
    T_EQ(mode, GL_TRIANGLES); T_EQ(first, 0);
    T_ASSERT(splat_submit.draws < SPLAT_TEST_DRAW_MAX);
    T_EQ(splat_submit.results[splat_submit.draws].count, (uint32_t)count);
    splat_submit.draws++;
}
#define glEnable test_splat_enable
#define glDisable test_splat_disable
#define glPolygonOffset test_splat_polygon_offset
#define glBufferData test_splat_buffer_data
#define glDrawArrays test_splat_draw_arrays
#define glBindVertexArray test_splat_bind_vao
#define glBindBuffer test_splat_bind_buffer
#define glDepthMask test_splat_depth_mask
#define glBlendFunc test_splat_blend_func
#define R_BindTexture test_splat_bind_texture
#define R_SetTextureWrap test_splat_wrap_texture
#undef R_ApplyShader
#define R_ApplyShader test_splat_apply_shader
void R_TestProductionRenderRectSplatUV(rectSplatParams_t const *params);
static struct { uint32_t calls, first, count; float z; } ground_update;
static buffer_t *test_ground_buffer(vertex_t const *vertices, uint32_t count) {
    (void)vertices; (void)count;
    return test_alloc(sizeof(buffer_t));
}
static void test_ground_update(buffer_t const *buffer, uint32_t first, vertex_t const *vertices, uint32_t count) {
    (void)buffer;
    ground_update.calls++; ground_update.first = first; ground_update.count = count;
    ground_update.z = vertices[0].position.z;
}
#define R_RenderRectSplatUV R_TestProductionRenderRectSplatUV
#define R_RenderFlatRectSplat R_TestProductionRenderFlatRectSplat
#define R_RenderSplat R_TestProductionRenderSplat
#define R_UpdateVertexArrayObject test_ground_update
#define R_MakeVertexArrayObject test_ground_buffer
#include "games/warcraft-3/renderer/w3m/r_war3map_utils.c"
#define WC3_TERRAIN_NORMAL_TESTS
#define WC3_SPLAT_GEOMETRY_CACHE_TESTS
#define R_DrawBufferRange test_ground_draw_range
#include "games/warcraft-3/renderer/w3m/r_war3map_ground.c"
#undef WC3_SPLAT_GEOMETRY_CACHE_TESTS
#undef WC3_TERRAIN_NORMAL_TESTS
#undef R_UpdateVertexArrayObject
#undef R_MakeVertexArrayObject
#undef R_DrawBufferRange
#undef glEnable
#undef glDisable
#undef glPolygonOffset
#undef glBufferData
#undef glDrawArrays
#undef glBindVertexArray
#undef glBindBuffer
#undef glDepthMask
#undef glBlendFunc
#undef R_BindTexture
#undef R_SetTextureWrap
#undef R_ApplyShader
#define R_ApplyShader(P) R_UploadShader(&(P)->prog, &(P)->state)
#undef R_RenderRectSplatUV
#undef R_RenderFlatRectSplat
#undef R_RenderSplat
#define _W3M_ClearMap R_TestClearMap
#define _W3M_RegisterMap R_TestUnusedRegisterMap
#include "games/warcraft-3/renderer/w3m/r_war3map.c"
#undef _W3M_ClearMap
#undef _W3M_RegisterMap
void _W3M_RegisterMap(char const *map) { (void)map; }

/* Load binary W3E through the production parser, including its computed midpoint pass. */
static war3map_t *test_ramp_map(cstring_t path) {
    handle_t archive, nested;
    void *data = NULL;
    uint32_t size = 0;
    war3map_t *map;
    T_ASSERT(SFileOpenArchive("build/tests/tests.mpq", 0, 0, &archive));
    T_ASSERT(test_mpq_read(archive, path, &data, &size));
    T_ASSERT(SFileOpenArchiveFromMemory(data, size, 0, &nested));
    map = FileReadWar3Map(nested);
    SFileCloseArchive(nested); SFileCloseArchive(archive); free(data);
    return map;
}

TEST(renderer_terrain, nightelfx04_restored_ground_has_no_raised_high_ramp_corner) {
    texture_t tex = { .width = 256, .height = 256 };
    static const struct { int cellx, highx, highy, lowx, lowy; float highz; } cases[] = {
        {2, 2,3, 1,3, 772}, /* Original (55,43), raw height 8723, level 7. */
        {8, 9,2, 9,1, 673}, /* Original (61,34), raw height 8324, level 7. */
    };
    reset_registry(); ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    war3map_t *map = test_ramp_map("Maps/FrozenThrone/Campaign/NightElfX04.w3x");
    tr.world = map;
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        T_EQ(GetWar3MapVertex(map, cases[i].highx, cases[i].highy)->cliffVariation, 0);
        T_EQ(GetWar3MapVertex(map, cases[i].lowx, cases[i].lowy)->cliffVariation, 1);
        T_FEQ(R_GetVertexPosition(map, cases[i].highx, cases[i].highy, true).z, cases[i].highz, 0.001f);
        ground_current_vertex = ground_vertex_buffer;
        R_MakeTile(map, cases[i].cellx, 2, 0, &tex);
        T_EQ(ground_current_vertex - ground_vertex_buffer, 6);
        T_ASSERT(R_TileAcceptsSplat(map, cases[i].cellx, 2));
    }
    ground_current_vertex = NULL; tr.world = NULL; R_FreeWar3Map(map);
}

/* Historical midpoint markers reproduce #615 ground ownership independently of the corrected #642 loader.
 * NightElfX04 (55,42)'s neighbouring LHBA mesh extends west, not east. */
TEST(renderer_terrain, nightelfx04_uncovered_ramp_corner_keeps_ground_and_splats) {
    war3mapVertex_t verts[16] = {0};
    war3map_t map = { .width = 4, .height = 4, .vertices = verts };
    texture_t tex = { .width = 256, .height = 256 };
    static const uint16_t heights[] = { 8377,8439,8428,8391, 8479,8559,8568,8527,
                                       8582,8723,8653,8605, 8683,8719,8670,8598 };
    static const uint8_t levels[] = { 6,7,7,7, 6,7,7,7, 6,7,7,7, 6,6,6,6 };
    static const uint8_t mids[] = { 0,0,0,0, 0,0,0,0, 1,1,0,0, 0,1,1,1 };
    FOR_LOOP(i, 16) verts[i] = (war3mapVertex_t){ .accurate_height = heights[i], .level = levels[i],
                                                .ramp = i >= 8, .cliffVariation = mids[i] };
    ground_current_vertex = ground_vertex_buffer;
    R_MakeTile(&map, 1, 1, 0, &tex);
    T_EQ(ground_current_vertex - ground_vertex_buffer, 6);
    T_ASSERT(R_TileAcceptsSplat(&map, 1, 1));
    /* The other reported hole, (60,34), touches a BALH transition extending east into (62,34). */
    static const uint16_t height2[] = { 8410,8406,8380,8315, 8385,8366,8324,8249,
                                       8356,8330,8281,8214, 8319,8289,8249,8200 };
    static const uint8_t level2[] = { 6,6,6,6, 7,7,7,6, 7,7,7,6, 7,7,7,6 };
    static const uint8_t mid2[] = { 1,1,1,0, 0,0,1,1, 0,0,0,0, 0,0,0,0 };
    FOR_LOOP(i, 16) verts[i] = (war3mapVertex_t){ .accurate_height = height2[i], .level = level2[i],
                                                .ramp = i < 8, .cliffVariation = mid2[i] };
    ground_current_vertex = ground_vertex_buffer;
    R_MakeTile(&map, 1, 1, 0, &tex);
    T_EQ(ground_current_vertex - ground_vertex_buffer, 6);
    T_ASSERT(R_TileAcceptsSplat(&map, 1, 1));
    /* The actual low cell west of the transition must still belong to its mesh. */
    FOR_LOOP(i, 16) verts[i] = (war3mapVertex_t){ .accurate_height = 8196, .level = 7 };
    verts[0+2*4].ramp = verts[1+2*4].ramp = verts[2+2*4].ramp = 1;
    verts[1+2*4].cliffVariation = 1;
    verts[2+1*4].level = verts[2+2*4].level = 8;
    ground_current_vertex = ground_vertex_buffer;
    R_MakeTile(&map, 0, 1, 0, &tex);
    T_EQ(ground_current_vertex - ground_vertex_buffer, 0);
    T_ASSERT(!R_TileAcceptsSplat(&map, 0, 1));
    ground_current_vertex = NULL;
}

TEST(renderer_terrain, null_segment_layer_does_not_drop_existing_layers) {
    maplayer_t first = {0};
    mapsegment_t segment = { .layers = &first };
    R_AddMapSegmentLayer(&segment, NULL);
    T_ASSERT(segment.layers == &first);
    R_AddMapSegmentLayer(&segment, &(maplayer_t){0});
    T_ASSERT(segment.layers != &first);
    T_ASSERT(segment.layers->next == &first);
}

/* The ground stays one whole-map buffer per layer; a changed segment overwrites exactly its own slice. */
TEST(renderer_terrain, ground_batch_rebakes_one_segment_slice_in_place) {
    enum { W = GROUND_SEGMENT_SIZE + 1, H = GROUND_SEGMENT_SIZE + 1,
           SLICE = GROUND_SEGMENT_SIZE * GROUND_SEGMENT_SIZE * 6 };
    static war3mapVertex_t verts[W * H];
    war3map_t map = { .width = W, .height = H, .vertices = verts };
    texture_t texture = { .width = 256, .height = 256 };
    maplayer_t *layer;
    float flat_z;

    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    memset(verts, 0, sizeof(verts));
    R_ResetGroundTextures();
    g_groundTextures[0] = &texture;
    layer = R_BuildGroundLayerGlobal(&map, 0);
    T_NOT_NULL(layer);
    T_EQ(layer->num_vertices, SLICE);
    T_EQ(g_groundBatches[0].first[0], 0);
    T_EQ(g_groundBatches[0].first[1], SLICE);

    memset(&ground_update, 0, sizeof(ground_update));
    R_UpdateGroundSegment(&map, 0, 0);
    flat_z = ground_update.z;
    T_EQ(ground_update.calls, 1);
    T_EQ(ground_update.first, 0u);
    T_EQ(ground_update.count, SLICE);

    /* Moving a corner height (what a deformation does) changes the baked height but not the slice size. */
    verts[0].accurate_height += 2000;
    R_UpdateGroundSegment(&map, 0, 0);
    T_EQ(ground_update.calls, 2);
    T_EQ(ground_update.count, SLICE);
    T_ASSERT(ground_update.z > flat_z + 1.0f);

    R_ReleaseVertexArrayObject((buffer_t *)layer->buffer);
    test_free(layer);
    R_ResetGroundTextures();
}

TEST(renderer_terrain, ground_visibility_culling_preserves_partial_edge_chunks) {
    enum { W = GROUND_SEGMENT_SIZE + 5, H = GROUND_SEGMENT_SIZE + 3 };
    static war3mapVertex_t verts[W * H];
    uint32_t grounds[] = {0};
    war3map_t map = { .width = W, .height = H, .center = { -10.0f * TILE_SIZE, -8.0f * TILE_SIZE },
                      .grounds = grounds, .num_grounds = 1, .vertices = verts };
    texture_t texture = { .width = 256, .height = 256 };
    viewDef_t saved_view = tr.viewDef;
    maplayer_t *layer;
    mat4_t clip;
    uint32_t total_vertices;

    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    memset(verts, 0, sizeof(verts));
    FOR_LOOP(i, W * H) verts[i].accurate_height = 8192;
    R_ResetGroundTextures();
    g_groundTextures[0] = &texture;
    layer = R_BuildGroundLayerGlobal(&map, 0);
    T_NOT_NULL(layer);
    T_EQ(g_groundBatches[0].columns, 2u);
    T_EQ(g_groundBatches[0].rows, 2u);
    /* Full 8x8 chunk, 4x8 right edge, 8x2 bottom edge, and 4x2 corner. */
    T_EQ(layer->num_vertices, (8u * 8u + 4u * 8u + 8u * 2u + 4u * 2u) * 6u);
    total_vertices = layer->num_vertices;

    /* Retain each partial edge chunk in turn while rejecting its full-sized
     * neighbor on the same row/column. */
    box3_t const right_bounds = g_groundSegmentBounds[1];
    box3_t const bottom_bounds = g_groundSegmentBounds[2];
    float const right_mid_x = (right_bounds.min.x + right_bounds.max.x) * 0.5f;
    float const all_mid_y = (g_groundSegmentBounds[0].min.y + g_groundSegmentBounds[2].max.y) * 0.5f;
    float const bottom_mid_y = (bottom_bounds.min.y + bottom_bounds.max.y) * 0.5f;
    float const all_mid_x = (g_groundSegmentBounds[0].min.x + g_groundSegmentBounds[1].max.x) * 0.5f;
    Matrix4_identity(&clip);
    clip.v[0] = 2.0f / ((right_bounds.max.x - right_bounds.min.x) * 0.9f);
    clip.v[5] = 2.0f / ((g_groundSegmentBounds[2].max.y - g_groundSegmentBounds[0].min.y) * 1.2f);
    clip.v[12] = -clip.v[0] * right_mid_x;
    clip.v[13] = -clip.v[5] * all_mid_y;
    clip.v[14] = 256.0f;
    Frustum_Calculate(&clip, &tr.viewDef.frustum);
    memset(&ground_draw_test, 0, sizeof(ground_draw_test));
    R_PrepareGroundVisibility(true);
    R_DrawGroundLayer(layer);
    T_EQ(ground_draw_test.full_count, 0u);
    T_EQ(ground_draw_test.range_count, 2u);
    T_EQ(ground_draw_test.range_first[0], g_groundBatches[0].first[1]);
    T_EQ(ground_draw_test.range_vertices[0], g_groundBatches[0].first[2] - g_groundBatches[0].first[1]);
    T_EQ(ground_draw_test.range_first[1], g_groundBatches[0].first[3]);
    T_EQ(ground_draw_test.range_vertices[1], g_groundBatches[0].first[4] - g_groundBatches[0].first[3]);

    Matrix4_identity(&clip);
    clip.v[0] = 2.0f / ((g_groundSegmentBounds[1].max.x - g_groundSegmentBounds[0].min.x) * 1.2f);
    clip.v[5] = 2.0f / ((bottom_bounds.max.y - bottom_bounds.min.y) * 0.9f);
    clip.v[12] = -clip.v[0] * all_mid_x;
    clip.v[13] = -clip.v[5] * bottom_mid_y;
    clip.v[14] = 256.0f;
    Frustum_Calculate(&clip, &tr.viewDef.frustum);
    memset(&ground_draw_test, 0, sizeof(ground_draw_test));
    R_PrepareGroundVisibility(true);
    R_DrawGroundLayer(layer);
    T_EQ(ground_draw_test.full_count, 0u);
    T_EQ(ground_draw_test.range_count, 1u);
    T_EQ(ground_draw_test.range_first[0], g_groundBatches[0].first[2]);
    T_EQ(ground_draw_test.range_vertices[0], g_groundBatches[0].first[4] - g_groundBatches[0].first[2]);

    /* Disable culling: every baked range, including both partial edges, is drawn. */
    memset(&ground_draw_test, 0, sizeof(ground_draw_test));
    R_PrepareGroundVisibility(false);
    R_DrawGroundLayer(layer);
    T_EQ(ground_draw_test.full_count, 0u);
    T_EQ(ground_draw_test.range_count, 2u); /* One contiguous run per row. */
    T_EQ(ground_draw_test.range_first[0], 0u);
    T_EQ(ground_draw_test.range_vertices[0], g_groundBatches[0].first[2]);
    T_EQ(ground_draw_test.range_first[1], g_groundBatches[0].first[2]);
    T_EQ(ground_draw_test.range_vertices[1], total_vertices - g_groundBatches[0].first[2]);

    /* A failed optional culling allocation must still update every terrain row. */
    SAFE_DELETE(g_groundSegmentBounds, ri.MemFree);
    SAFE_DELETE(g_groundSegmentVisible, ri.MemFree);
    g_groundSegmentColumns = g_groundSegmentRows = 0;
    memset(&ground_update, 0, sizeof(ground_update));
    R_UpdateGroundSegment(&map, 0, 0);
    T_EQ(ground_update.calls, 4);
    T_EQ(ground_update.first, g_groundBatches[0].first[3]);
    T_EQ(ground_update.count, (4u * 2u) * 6u);

    R_ReleaseVertexArrayObject((buffer_t *)layer->buffer);
    test_free(layer);
    R_ResetGroundTextures();
    tr.viewDef = saved_view;
}

TEST(renderer_terrain, terrain_normal_cache_hits_and_invalidates_between_bakes) {
    war3mapVertex_t verts[25] = {0};
    war3map_t map = { .width = 5, .height = 5, .vertices = verts };
    war3map_t const *saved_world = tr.world;
    vec3_t first, repeated, updated;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 25) verts[i].accurate_height = 8192;
    tr.world = &map;
    terrain_normal_cache_hits = terrain_normal_cache_misses = 0;
    R_BeginTerrainNormalCache(&map);
    first = R_GetVertexNormal(&map, 2, 2);
    repeated = R_GetVertexNormal(&map, 2, 2);
    T_FEQ(first.x, repeated.x, 0.0f);
    T_FEQ(first.y, repeated.y, 0.0f);
    T_FEQ(first.z, repeated.z, 0.0f);
    T_EQ(terrain_normal_cache_misses, 1);
    T_EQ(terrain_normal_cache_hits, 1);

    R_EndTerrainNormalCache();
    verts[1 + 2 * 5].accurate_height += 1024;
    R_BeginTerrainNormalCache(&map);
    updated = R_GetVertexNormal(&map, 2, 2);
    T_ASSERT(first.x != updated.x || first.y != updated.y || first.z != updated.z);
    T_EQ(terrain_normal_cache_misses, 2);
    T_EQ(terrain_normal_cache_hits, 1);
    R_EndTerrainNormalCache();
    R_ResetTerrainNormalCache();
    tr.world = saved_world;
}

TEST(renderer_terrain, deformation_updates_and_expires_height_offsets) {
    war3map_t map = { .width = SEGMENT_SIZE + 1, .height = SEGMENT_SIZE + 1 };
    war3map_t const *saved_world = tr.world;
    viewDef_t saved_view = tr.viewDef;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.world = &map;
    R_W3SetMapTerrainOffsets(&map);
    tr.viewDef.time = 100;
    terrainDeform_t deform = { .id = 77, .type = TERRAIN_DEFORM_CRATER,
        .crater = { .origin = { 16 * TILE_SIZE, 16 * TILE_SIZE }, .radius = 96, .depth = 30 }, .duration_ms = 1000 };
    R_W3StartTerrainDeformation(&deform);
    tr.viewDef.time = 600;
    R_W3UpdateTerrainDeformations();
    float const center = R_W3TerrainOffsetAtPoint(16 * TILE_SIZE, 16 * TILE_SIZE);
    float const right = R_W3TerrainOffsetAtPoint(17 * TILE_SIZE, 16 * TILE_SIZE);
    T_ASSERT(center < -20.0f);
    T_FEQ(R_W3TerrainOffsetAtPoint(16.5f * TILE_SIZE, 16 * TILE_SIZE), LerpNumber(center, right, 0.5f), 0.001f);
    tr.viewDef.time = 1200;
    R_W3UpdateTerrainDeformations();
    T_FEQ(R_W3TerrainOffsetAtPoint(16 * TILE_SIZE, 16 * TILE_SIZE), 0.0f, 0.001f);
    R_W3ClearTerrainDeformations();
    tr.world = saved_world; tr.viewDef = saved_view;
}

/* Blight is baked on terrain heights, so a deformation rebuild must force a rebake. */
TEST(renderer_terrain, deformation_rebuild_rebakes_blight_layer) {
    static war3mapVertex_t verts[(SEGMENT_SIZE + 1) * (SEGMENT_SIZE + 1)];
    war3map_t map = { .width = SEGMENT_SIZE + 1, .height = SEGMENT_SIZE + 1, .vertices = verts };
    war3map_t const *saved_world = tr.world;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    memset(verts, 0, sizeof(verts));
    tr.world = &map;
    R_W3SetMapTerrainOffsets(&map);
    R_LoadMapSegments(&map);
    T_NOT_NULL(g_mapSegments);

    blight_layer_generation = 7;
    R_W3EmitChangedTerrain();
    T_EQ(blight_layer_generation, 7);
    w3_terrain_dirty_segments[0] = 1;
    R_W3EmitChangedTerrain();
    T_EQ(blight_layer_generation, ~0u);
    T_EQ(w3_terrain_dirty_segments[0], 0);

    R_FreeMapSegments();
    R_W3ClearTerrainDeformations();
    tr.world = saved_world;
}

TEST(renderer_shader, wc3_shadow_dimensions_fog_and_shutdown_follow_renderer_lifetime) {
    viewDef_t saved_view = tr.viewDef;
    texture_t texture = { .width = 9, .height = 5 };
    reset_shader();
    tr.viewDef.fogEnable = true; tr.viewDef.rdflags = 0;
    tr.viewDef.fogColor = (vec3_t){0.2f,0.3f,0.4f};
    tr.viewDef.fogStart = 100; tr.viewDef.fogEnd = 800;
    splat_shader_t *shader = R_W3ShadowShader(&texture);
    GLuint program = w3_shadow_shader.prog.progid;
    T_ASSERT(program != 0); T_ASSERT(shader == R_SPLAT_SHADER(&w3_shadow_shader));
    T_EQ(w3_shadow_shader.state.textureSize.x, 9); T_EQ(w3_shadow_shader.state.textureSize.y, 5);
    T_ASSERT(w3_shadow_shader.state.base.fogEnable); T_EQ(w3_shadow_shader.state.base.fogParams.x, 100); T_EQ(w3_shadow_shader.state.base.fogParams.y, 800);
    T_FEQ(w3_shadow_shader.state.base.fogColor.z, 0.4f, 0.0001f);
    texture.width = 64; texture.height = 32; tr.viewDef.rdflags = RDF_NOWORLDMODEL;
    T_ASSERT(R_W3ShadowShader(&texture) == shader); T_EQ(w3_shadow_shader.prog.progid, program);
    T_EQ(w3_shadow_shader.state.textureSize.x, 64); T_EQ(w3_shadow_shader.state.textureSize.y, 32);
    T_ASSERT(!w3_shadow_shader.state.base.fogEnable);
    int deleted = deleted_programs;
    R_W3ShutdownShadowShader(); T_EQ(deleted_programs, deleted + 1); T_EQ(w3_shadow_shader.prog.progid, 0);
    R_W3ShutdownShadowShader(); T_EQ(deleted_programs, deleted + 1);
    R_W3ShadowShader(&texture); T_ASSERT(w3_shadow_shader.prog.progid != 0);
    R_W3ShutdownShadowShader(); T_EQ(deleted_programs, deleted + 2);
    tr.viewDef = saved_view;
}

TEST(renderer_terrain, shadow_crosses_ground_cliff_boundary_on_actual_receiver_mesh) {
    war3mapVertex_t corners[6] = {0};
    war3map_t map = { .width = 3, .height = 2, .vertices = corners };
    war3map_t const *old_world = tr.world;
    mapsegment_t *old_segments = g_mapSegments;
    vec3_t receivers[] = {
        {64,0,0}, {192,0,0}, {192,128,0}, {64,0,0}, {192,128,0}, {64,128,0},
        {192,0,128}, {256,0,128}, {256,128,128}, {192,0,128}, {256,128,128}, {192,128,128},
        {192,0,0}, {192,128,0}, {192,128,128}, {192,0,0}, {192,128,128}, {192,0,128},
    };
    maplayer_t layer = { .type = MAPLAYERTYPE_CLIFF, .splat_vertices = receivers,
        .splat_bounds = { .min = {64,0,0}, .max = {256,128,128} } };
    ARRAY_COUNT(layer.splat_vertices) = sizeof(receivers) / sizeof(*receivers);
    mapsegment_t segment = { .layers = &layer };
    buffer_t temp = { .vao = 11, .vbo = 12 }, *old_buffer = tr.buffer[RBUF_TEMP1];
    splat_shader_t shader = {0}; texture_t texture = { .width = 9, .height = 9 };
    vec2_t mins = {64,16}, maxs = {240,112};
    FOR_LOOP(i, 6) corners[i] = (war3mapVertex_t){ .accurate_height = 8192, .level = i % 3 == 2 ? 3 : 2 };
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.world = &map; g_mapSegments = &segment; tr.buffer[RBUF_TEMP1] = &temp;
    T_ASSERT(R_TileAcceptsSplat(&map, 0, 0)); T_ASSERT(!R_TileAcceptsSplat(&map, 1, 0));
    R_InvalidateSplatGeometryCache();
    FOR_LOOP(pass, 3) {
        float right = 0, area = 0; bool high = false, wall = false;
        memset(&splat_submit, 0, sizeof(splat_submit));
        R_BeginSplatBatch(&shader);
        R_AddRectSplat(&mins, &maxs, &texture, (color32_t){0,0,0,128});
        R_EndSplatBatch();
        T_EQ(splat_submit.draws, 1);
        T_ASSERT(splat_submit.results[0].count <= SPLAT_TEST_VERTEX_CAPTURE);
        FOR_LOOP(i, splat_submit.results[0].count) {
            vertex_t const *v = splat_submit.results[0].vertices + i;
            right = MAX(right, v->position.x);
            high |= v->position.x > 192 && v->position.z == 128;
            wall |= v->position.x == 192 && v->position.z > 0 && v->position.z < 128;
            T_FEQ(v->texcoord.x, (v->position.x - mins.x) / (maxs.x - mins.x), 0.0001f);
            T_FEQ(v->texcoord.y, 1 - (v->position.y - mins.y) / (maxs.y - mins.y), 0.0001f);
            T_EQ(v->color.a, 128);
            if (v->position.x < 192) T_FEQ(v->position.z, 0, 0.0001f);
            if (v->position.x > 192) T_FEQ(v->position.z, 128, 0.0001f);
        }
        for (uint32_t i = 0; i + 2 < splat_submit.results[0].count; i += 3) {
            vertex_t const *v = splat_submit.results[0].vertices + i;
            area += fabsf((v[1].position.x-v[0].position.x)*(v[2].position.y-v[0].position.y) -
                (v[1].position.y-v[0].position.y)*(v[2].position.x-v[0].position.x)) * 0.5f;
        }
        /* The cliff mesh spills into an ordinary cell; never shadow it twice. */
        T_FEQ(area, (maxs.x-mins.x)*(maxs.y-mins.y), 0.01f);
        T_FEQ(right, maxs.x, 0.0001f); T_ASSERT(high); T_ASSERT(wall);
    }
    R_InvalidateSplatGeometryCache(); ground_current_vertex = NULL;
    tr.world = old_world; g_mapSegments = old_segments; tr.buffer[RBUF_TEMP1] = old_buffer;
}

TEST(renderer_terrain, contained_cliff_triangle_emits_original_vertices_and_uvs) {
    vec3_t receivers[] = {{80,24,7}, {176,32,19}, {120,104,31}};
    maplayer_t layer = { .type = MAPLAYERTYPE_CLIFF, .splat_vertices = receivers };
    ARRAY_COUNT(layer.splat_vertices) = 3;
    mapsegment_t segment = { .layers = &layer };
    war3mapVertex_t corners[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = corners };
    war3map_t const *old_world = tr.world;
    mapsegment_t *old_segments = g_mapSegments;
    vec2_t const mins = {64,16}, maxs = {192,112}, uv0 = {0.125f,0.25f}, uv1 = {0.75f,0.875f};
    color32_t const tint = {31,63,95,127};
    splatTileParams_t const params = { .mins = &mins, .uv_mins = &uv0, .uv_maxs = &uv1,
        .width = maxs.x - mins.x, .height = maxs.y - mins.y, .color = tint };
    tr.world = &map; g_mapSegments = &segment;
    ground_current_vertex = ground_vertex_buffer;
    R_EmitSplatTriangle(&params, receivers, &mins, &maxs, SPLAT_CLIP_ALL);
    T_EQ(ground_current_vertex - ground_vertex_buffer, 3);
    FOR_LOOP(i, 3) {
        vertex_t const *v = &ground_vertex_buffer[i];
        T_FEQ(v->position.x, receivers[i].x, 0.0f);
        T_FEQ(v->position.y, receivers[i].y, 0.0f);
        T_FEQ(v->position.z, receivers[i].z, 0.0f);
        T_FEQ(v->texcoord.x, LerpNumber(uv0.x, uv1.x, (receivers[i].x-mins.x)/params.width), 0.0f);
        T_FEQ(v->texcoord.y, LerpNumber(uv0.y, uv1.y, 1-(receivers[i].y-mins.y)/params.height), 0.0f);
        T_EQ(v->color.r, tint.r); T_EQ(v->color.g, tint.g); T_EQ(v->color.b, tint.b); T_EQ(v->color.a, tint.a);
        T_FEQ(v->normal.x, 0, 0.0f); T_FEQ(v->normal.y, 0, 0.0f); T_FEQ(v->normal.z, 1, 0.0f);
    }
    ground_current_vertex = NULL; tr.world = old_world; g_mapSegments = old_segments;
}

TEST(renderer_terrain, cliff_receiver_overflow_keeps_uncached_triangles_and_flushes_batches) {
    enum { span = 36, count = span * span * 6 };
    vec3_t receivers[count];
    war3mapVertex_t corners[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = corners };
    war3map_t const *old_world = tr.world;
    mapsegment_t *old_segments = g_mapSegments;
    maplayer_t layer = { .type = MAPLAYERTYPE_CLIFF, .splat_vertices = receivers,
        .splat_bounds = { .min = {0,0,17}, .max = {128,128,17} } };
    ARRAY_COUNT(layer.splat_vertices) = count;
    mapsegment_t segment = { .layers = &layer };
    buffer_t temp = { .vao = 11, .vbo = 12 }, *old_buffer = tr.buffer[RBUF_TEMP1];
    splat_shader_t shader = {0}; texture_t texture = { .width = 9, .height = 9 };
    vec2_t mins = {0,0}, maxs = {128,128}, uv0 = {0,0}, uv1 = {1,1};
    FOR_LOOP(i, 4) corners[i] = (war3mapVertex_t){ .accurate_height = 8192, .level = i & 1 ? 3 : 2 };
    FOR_LOOP(y, span) FOR_LOOP(x, span) {
        float a = 128.0f*x/span, b = 128.0f*(x+1)/span, c = 128.0f*y/span, d = 128.0f*(y+1)/span;
        vec3_t quad[] = {{a,c,17},{b,c,17},{b,d,17},{a,c,17},{b,d,17},{a,d,17}};
        memcpy(receivers + (x+y*span)*6, quad, sizeof(quad));
    }
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.world = &map; g_mapSegments = &segment; tr.buffer[RBUF_TEMP1] = &temp;
    R_InvalidateSplatGeometryCache();
    splat_cache_hits = splat_cache_bakes = 0;
    FOR_LOOP(pass, 3) {
        memset(&splat_submit, 0, sizeof(splat_submit));
        R_BeginSplatBatch(&shader); R_AddRectSplat(&mins, &maxs, &texture, COLOR32_WHITE); R_EndSplatBatch();
        T_EQ(splat_submit.draws, 2);
        T_EQ(splat_submit.results[0].count + splat_submit.results[1].count, count);
    }
    rectSplatParams_t rect = { .mins = &mins, .maxs = &maxs, .uv_mins = &uv0, .uv_maxs = &uv1 };
    T_ASSERT(R_SplatCacheLookup(&rect)->unavailable); T_EQ(splat_cache_bakes, 0); T_EQ(splat_cache_hits, 0);
    R_InvalidateSplatGeometryCache(); ground_current_vertex = NULL;
    tr.world = old_world; g_mapSegments = old_segments; tr.buffer[RBUF_TEMP1] = old_buffer;
}

TEST(renderer_terrain, shadow_rect_submission_keeps_full_uv_border_on_cache_hit) {
    war3mapVertex_t corners[15] = {0};
    war3map_t map = { .width = 5, .height = 3, .vertices = corners };
    war3map_t const *old_world = tr.world;
    buffer_t temp = { .vao = 11, .vbo = 12 }, *old_buffer = tr.buffer[RBUF_TEMP1];
    splat_shader_t shader = {0};
    texture_t texture = { .width = 9, .height = 5 };
    vec2_t mins = { 10, 12 }, maxs = { 298, 172 };
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 15) corners[i].accurate_height = 8192;
    tr.world = &map; tr.buffer[RBUF_TEMP1] = &temp;
    R_InvalidateSplatGeometryCache();
    splat_cache_hits = splat_cache_bakes = 0;
    FOR_LOOP(pass, 3) {
        uint32_t edges = 0;
        memset(&splat_submit, 0, sizeof(splat_submit));
        R_BeginSplatBatch(&shader);
        R_AddRectSplat(&mins, &maxs, &texture, (color32_t){0, 0, 0, 128});
        R_EndSplatBatch();
        T_EQ(splat_submit.draws, 1);
        FOR_LOOP(i, splat_submit.results[0].count) {
            vertex_t const *v = splat_submit.results[0].vertices + i;
            T_FEQ(v->texcoord.x, (v->position.x - mins.x) / (maxs.x - mins.x), 0.0001f);
            T_FEQ(v->texcoord.y, 1 - (v->position.y - mins.y) / (maxs.y - mins.y), 0.0001f);
            T_EQ(v->color.a, 128);
            edges |= (v->texcoord.x == 0) | ((v->texcoord.x == 1) << 1) |
                ((v->texcoord.y == 0) << 2) | ((v->texcoord.y == 1) << 3);
        }
        T_EQ(edges, 15);
    }
    T_EQ(splat_cache_bakes, 1); T_EQ(splat_cache_hits, 2);
    R_InvalidateSplatGeometryCache(); ground_current_vertex = NULL;
    tr.world = old_world; tr.buffer[RBUF_TEMP1] = old_buffer;
}

TEST(renderer_terrain, consecutive_splats_batch_without_changing_atlas_color_or_texture_order) {
    war3mapVertex_t corners[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = corners };
    war3map_t const *old_world = tr.world;
    buffer_t temp_buffer = { .vao = 11, .vbo = 12 };
    buffer_t *old_buffer = tr.buffer[RBUF_TEMP1];
    splat_shader_t shader1 = {0}, shader2 = {0};
    texture_t texture1 = { .width = 32, .height = 32 };
    texture_t texture2 = { .width = 32, .height = 32 };
    vec2_t const mins = { 10, 12 }, maxs = { 92, 104 };
    vec2_t const uv0 = { 0, 0 }, uv1 = { 1, 1 };
    vec2_t const atlas0 = { 0.25f, 0.125f }, atlas1 = { 0.75f, 0.625f };
    color32_t const blue = { 20, 40, 220, 160 };
    rectSplatParams_t rect = { .mins = &mins, .maxs = &maxs, .uv_mins = &uv0,
        .uv_maxs = &uv1, .texture = &texture1, .shader = &shader1, .color = COLOR32_WHITE };
    vertex_t reference[SPLAT_CACHE_MAX_VERTICES];
    uint32_t vertices_per_splat;
    FOR_LOOP(i, 4) corners[i].accurate_height = 8192;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.world = &map; tr.buffer[RBUF_TEMP1] = &temp_buffer;
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&rect);
    vertices_per_splat = (uint32_t)(ground_current_vertex - ground_vertex_buffer);
    T_ASSERT(vertices_per_splat > 0 && 3 * vertices_per_splat <= SPLAT_TEST_VERTEX_CAPTURE);
    memcpy(reference, ground_vertex_buffer, vertices_per_splat * sizeof(vertex_t));
    R_InvalidateSplatGeometryCache();
    memset(&splat_submit, 0, sizeof(splat_submit));
    R_BeginSplatBatch(&shader1);
    R_AddRectSplatUV(&rect);
    rect.uv_mins = &atlas0; rect.uv_maxs = &atlas1; rect.color = blue;
    R_AddRectSplatUV(&rect); /* same shader + texture despite different atlas frame and tint */
    rect.texture = &texture2;
    R_AddRectSplatUV(&rect); /* texture change must flush prior draw */
    rect.texture = &texture1; rect.shader = &shader2;
    R_AddRectSplatUV(&rect); /* shader change must flush prior draw */
    R_EndSplatBatch();

    T_EQ(splat_submit.draws, 3);
    T_EQ(splat_submit.uploads, 3);
    T_EQ(splat_submit.shader_sets, 3);
    T_EQ(splat_submit.binds, 3);
    T_EQ(splat_submit.depth_restores, 1);
    T_EQ(splat_submit.results[0].count, vertices_per_splat * 2);
    T_EQ(splat_submit.results[1].count, vertices_per_splat);
    T_EQ(splat_submit.results[2].count, vertices_per_splat);
    T_ASSERT(splat_submit.results[0].texture == &texture1);
    T_ASSERT(splat_submit.results[1].texture == &texture2);
    T_ASSERT(splat_submit.results[2].texture == &texture1);
    FOR_LOOP(i, vertices_per_splat) {
        vertex_t const *plain = &splat_submit.results[0].vertices[i];
        vertex_t const *animated = &splat_submit.results[0].vertices[vertices_per_splat + i];
        T_FEQ(plain->position.z, reference[i].position.z, 0.0001f);
        T_FEQ(plain->texcoord.x, reference[i].texcoord.x, 0.0001f);
        T_FEQ(animated->texcoord.x, LerpNumber(atlas0.x, atlas1.x, reference[i].texcoord.x), 0.0001f);
        T_FEQ(animated->texcoord.y, LerpNumber(atlas0.y, atlas1.y, reference[i].texcoord.y), 0.0001f);
        T_EQ(animated->color.a, blue.a); T_EQ(animated->color.b, blue.b);
    }
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = NULL;
    tr.world = old_world; tr.buffer[RBUF_TEMP1] = old_buffer;
}

TEST(renderer_terrain, splat_batch_empty_pass_does_not_change_gl_state) {
    splat_shader_t shader = {0};
    memset(&splat_submit, 0, sizeof(splat_submit));
    R_BeginSplatBatch(&shader);
    R_EndSplatBatch();
    T_EQ(splat_submit.draws, 0);
    T_EQ(splat_submit.uploads, 0);
    T_EQ(splat_submit.depth_restores, 0);
}

TEST(renderer_terrain, splat_draw_biases_coplanar_terrain_geometry) {
    memset(&splat_bias, 0, sizeof(splat_bias));
    R_SetSplatDepthBias(true);
    T_EQ(splat_bias.enables, 1); T_EQ(splat_bias.offsets, 1);
    T_FEQ(splat_bias.factor, -1.0f, 0.0f); T_FEQ(splat_bias.units, -1.0f, 0.0f);
    R_SetSplatDepthBias(false);
    T_EQ(splat_bias.disables, 1); T_EQ(splat_bias.offsets, 2);
    T_FEQ(splat_bias.factor, 0.0f, 0.0f); T_FEQ(splat_bias.units, 0.0f, 0.0f);
}

/* Oracle for moving splats: the old rectangle walk sampled all four
 * corners of every accepted tile. Keep the production tile emitter, clips,
 * UV mapping and tile order rather than substituting a simplified grid. */
static uint32_t R_TestUncachedSplatReference(rectSplatParams_t const *params) {
    vec2_t const *mins = params->mins, *maxs = params->maxs;
    int const x0 = MAX(0, (int)floor((mins->x - tr.world->center.x) / TILE_SIZE));
    int const y0 = MAX(0, (int)floor((mins->y - tr.world->center.y) / TILE_SIZE));
    int const x1 = MIN((int)tr.world->width - 1, (int)ceil((maxs->x - tr.world->center.x) / TILE_SIZE));
    int const y1 = MIN((int)tr.world->height - 1, (int)ceil((maxs->y - tr.world->center.y) / TILE_SIZE));
    ground_current_vertex = ground_vertex_buffer;
    for (int x = x0; x < x1; x++) for (int y = y0; y < y1; y++) {
        if (!R_TileAcceptsSplat(tr.world, (uint32_t)x, (uint32_t)y)) continue;
        R_MakeSplatTile(&MAKE(splatTileParams_t, .map = tr.world,
            .x = (uint32_t)x, .y = (uint32_t)y, .mins = mins,
            .uv_mins = params->uv_mins, .uv_maxs = params->uv_maxs,
            .width = maxs->x - mins->x, .height = maxs->y - mins->y,
            .color = params->color));
    }
    return (uint32_t)(ground_current_vertex - ground_vertex_buffer);
}

TEST(renderer_terrain, moving_splat_corners_preserve_original_clipped_vertices) {
    war3mapVertex_t vertices[25] = {0};
    war3map_t map = { .width = 5, .height = 5, .vertices = vertices };
    war3map_t const *old_world = tr.world;
    vec2_t const uv0 = { 0.125f, 0.25f }, uv1 = { 0.75f, 0.875f };
    color32_t const tint = { 41, 82, 123, 164 };
    struct { vec2_t mins, maxs; } const rects[] = {
        { { 10, 20 }, { 240, 250 } },   /* 2x2, four clipped edges */
        { { 140, 8 }, { 360, 255 } },   /* shifted moving rectangle */
        { { 20, 130 }, { 100, 475 } }, /* 1x3 vertical */
        { { 130, 20 }, { 470, 105 } }, /* 3x1 horizontal */
        { { -20, -10 }, { 210, 200 } }, /* clipped at map boundary */
        { { 34, 30 }, { 485, 478 } },  /* 4x4, height variation */
        { { 8, 6 }, { 105, 110 } },    /* single-tile fallback */
    };
    vertex_t reference[SPLAT_CACHE_MAX_VERTICES];
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 25) {
        vertices[i].accurate_height = 8192 + (i * 113);
        /* Keep all tiles ground-owned while varying the per-corner height. */
    }
    tr.world = &map;
    FOR_LOOP(i, sizeof(rects) / sizeof(rects[0])) {
        rectSplatParams_t const params = {
            .mins = &rects[i].mins, .maxs = &rects[i].maxs,
            .uv_mins = &uv0, .uv_maxs = &uv1, .color = tint,
        };
        R_InvalidateSplatGeometryCache(); /* every rectangle is a first observation */
        uint32_t const expected = R_TestUncachedSplatReference(&params);
        T_ASSERT(expected > 0 && expected <= SPLAT_CACHE_MAX_VERTICES);
        memcpy(reference, ground_vertex_buffer, expected * sizeof(vertex_t));
        ground_current_vertex = ground_vertex_buffer;
        splat_corner_reuses = splat_cache_bakes = 0;
        R_GenerateSplatTiles(&params);
        uint32_t const actual = (uint32_t)(ground_current_vertex - ground_vertex_buffer);
        T_EQ(actual, expected);
        T_EQ(splat_cache_bakes, 0);
        T_ASSERT((i == 6) ? (splat_corner_reuses == 0) : (splat_corner_reuses > 0));
        FOR_LOOP(j, MIN(actual, expected)) {
            vertex_t const *a = &reference[j], *b = &ground_vertex_buffer[j];
            T_FEQ(a->position.x, b->position.x, 0.0f);
            T_FEQ(a->position.y, b->position.y, 0.0f);
            T_FEQ(a->position.z, b->position.z, 0.0f);
            T_FEQ(a->texcoord.x, b->texcoord.x, 0.0f);
            T_FEQ(a->texcoord.y, b->texcoord.y, 0.0f);
            T_EQ(a->color.r, b->color.r);
            T_EQ(a->color.g, b->color.g);
            T_EQ(a->color.b, b->color.b);
            T_EQ(a->color.a, b->color.a);
            T_FEQ(a->normal.z, b->normal.z, 0.0f);
            T_ASSERT(!memcmp(a->skin, b->skin, sizeof(a->skin)));
            T_ASSERT(!memcmp(a->boneWeight, b->boneWeight, sizeof(a->boneWeight)));
        }
    }
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = NULL;
    tr.world = old_world;
}

static void renderer_moving_splat_clip_benchmark(bool force_all_edges) {
    enum { side = 32, rects = 256 };
    static war3mapVertex_t vertices[side * side];
    war3map_t map = { .width = side, .height = side, .vertices = vertices };
    war3map_t const *old_world = tr.world;
    mapsegment_t *old_segments = g_mapSegments;
    vec2_t const uv0 = { 0.01f, 0.02f }, uv1 = { 0.99f, 0.98f };

    ri.MemAlloc = test_alloc;
    ri.MemFree = test_free;
    test_splat_force_all_clip_edges = force_all_edges;
    R_InvalidateSplatGeometryCache();
    R_ResetCliffSplatIndex();
    FOR_LOOP(i, side * side)
        vertices[i].accurate_height = (uint16_t)(8192 + (i * 29) % 4096);
    tr.world = &map;
    g_mapSegments = NULL;
    T_ASSERT(R_EnsureCliffSplatIndex(&map)); /* Keep map-index construction outside the timed batches. */
    FOR_LOOP(i, rects) {
        float const x = 2 * TILE_SIZE + (i * 37u) % (12 * TILE_SIZE);
        float const y = 2 * TILE_SIZE + (i * 61u) % (12 * TILE_SIZE);
        vec2_t const mins = { x + 17.0f, y + 29.0f };
        vec2_t const maxs = { mins.x + 2.25f * TILE_SIZE, mins.y + 2.25f * TILE_SIZE };
        rectSplatParams_t const params = {
            .mins = &mins, .maxs = &maxs, .uv_mins = &uv0, .uv_maxs = &uv1,
            .color = COLOR32_WHITE,
        };
        ground_current_vertex = ground_vertex_buffer;
        R_GenerateSplatTiles(&params);
    }
    ground_current_vertex = NULL;
    R_InvalidateSplatGeometryCache();
    R_ResetCliffSplatIndex();
    tr.world = old_world;
    g_mapSegments = old_segments;
}

TEST(renderer_perf, moving_splat_edge_clip_masks) {
    T_BENCH("moving splats (all four clip edges)", 3,
            renderer_moving_splat_clip_benchmark(true));
    T_BENCH("moving splats (cell edge mask)", 3,
            renderer_moving_splat_clip_benchmark(false));
}

TEST(renderer_terrain, oversized_moving_splat_uses_original_corner_path) {
    war3mapVertex_t vertices[64] = {0};
    war3map_t map = { .width = 8, .height = 8, .vertices = vertices };
    war3map_t const *old_world = tr.world;
    vec2_t const mins = { 0, 0 }, maxs = { 7 * TILE_SIZE, 7 * TILE_SIZE };
    vec2_t const uv0 = { 0, 0 }, uv1 = { 1, 1 };
    rectSplatParams_t const params = { .mins = &mins, .maxs = &maxs,
        .uv_mins = &uv0, .uv_maxs = &uv1, .color = COLOR32_WHITE };
    vertex_t reference[SPLAT_CACHE_MAX_VERTICES];
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 64) vertices[i].accurate_height = 8192 + i * 23;
    tr.world = &map;
    R_InvalidateSplatGeometryCache();
    uint32_t const expected = R_TestUncachedSplatReference(&params);
    T_ASSERT(expected > 0 && expected <= SPLAT_CACHE_MAX_VERTICES);
    memcpy(reference, ground_vertex_buffer, expected * sizeof(vertex_t));
    ground_current_vertex = ground_vertex_buffer;
    splat_corner_reuses = splat_cache_bakes = 0;
    R_GenerateSplatTiles(&params);
    uint32_t const actual = (uint32_t)(ground_current_vertex - ground_vertex_buffer);
    T_EQ(actual, expected);
    T_EQ(splat_corner_reuses, 0);
    T_EQ(splat_cache_bakes, 0);
    FOR_LOOP(j, MIN(actual, expected)) {
        T_FEQ(ground_vertex_buffer[j].position.z, reference[j].position.z, 0.0f);
        T_FEQ(ground_vertex_buffer[j].texcoord.x, reference[j].texcoord.x, 0.0f);
        T_FEQ(ground_vertex_buffer[j].texcoord.y, reference[j].texcoord.y, 0.0f);
    }
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = NULL;
    tr.world = old_world;
}

TEST(renderer_terrain, splat_cache_replays_clipped_geometry_with_live_color_and_atlas) {
    war3mapVertex_t vertices[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = vertices };
    war3map_t const *old_world = tr.world;
    vec2_t mins = { 24, 20 }, maxs = { 108, 112 };
    vec2_t uv0 = { 0, 0 }, uv1 = { 1, 1 };
    vec2_t atlas0 = { 0.25f, 0.125f }, atlas1 = { 0.75f, 0.625f };
    color32_t const colored = { 72, 80, 90, 160 };
    vertex_t reference[SPLAT_CACHE_MAX_VERTICES];
    uint32_t count;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 4) vertices[i].accurate_height = 8192;
    tr.world = &map;
    R_InvalidateSplatGeometryCache();
    splat_cache_hits = splat_cache_bakes = 0;
    ground_current_vertex = ground_vertex_buffer;
    rectSplatParams_t neutral = { .mins = &mins, .maxs = &maxs,
        .uv_mins = &uv0, .uv_maxs = &uv1, .color = COLOR32_WHITE };
    R_GenerateSplatTiles(&neutral); /* one-off rect: use original geometry generation */
    count = (uint32_t)(ground_current_vertex - ground_vertex_buffer);
    T_ASSERT(count > 0 && count <= SPLAT_CACHE_MAX_VERTICES);
    memcpy(reference, ground_vertex_buffer, count * sizeof(vertex_t));
    T_EQ(splat_cache_bakes, 0);
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&neutral); /* second sighting: bake once */
    T_EQ(splat_cache_bakes, 1);
    T_EQ((uint32_t)(ground_current_vertex - ground_vertex_buffer), count);
    ground_current_vertex = ground_vertex_buffer;
    rectSplatParams_t changed = neutral;
    changed.uv_mins = &atlas0; changed.uv_maxs = &atlas1; changed.color = colored;
    R_GenerateSplatTiles(&changed); /* reuse positions while updating tint and UV */
    T_EQ(splat_cache_bakes, 1);
    T_ASSERT(splat_cache_hits >= 2);
    T_EQ((uint32_t)(ground_current_vertex - ground_vertex_buffer), count);
    FOR_LOOP(i, count) {
        vertex_t const *v = ground_vertex_buffer + i;
        T_FEQ(v->position.x, reference[i].position.x, 0.0001f);
        T_FEQ(v->position.y, reference[i].position.y, 0.0001f);
        T_FEQ(v->position.z, reference[i].position.z, 0.0001f);
        T_FEQ(v->texcoord.x, LerpNumber(atlas0.x, atlas1.x, reference[i].texcoord.x), 0.0001f);
        T_FEQ(v->texcoord.y, LerpNumber(atlas0.y, atlas1.y, reference[i].texcoord.y), 0.0001f);
        T_EQ(v->color.r, colored.r); T_EQ(v->color.a, colored.a);
    }
    /* Terrain heights are part of the baked vertices, never the cache key. */
    vertices[1].accurate_height += 2048;
    R_W3ResetTerrainDeformations(); /* production terrain-reset invalidation */
    T_EQ(splat_cache_bytes, 0);
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&neutral);
    T_EQ(splat_cache_bakes, 1);
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&neutral);
    T_EQ(splat_cache_bakes, 2);
    bool any_height_changed = false;
    FOR_LOOP(i, count)
        any_height_changed |= ground_vertex_buffer[i].position.z != reference[i].position.z;
    T_ASSERT(any_height_changed);
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = NULL;
    tr.world = old_world;
}

/* Multiple stationary shadows can share a geometry hash bucket. The
 * four-way cache should retain all four, then evict the least-recently-used
 * one without touching a recently drawn shadow. */
TEST(renderer_terrain, splat_cache_keeps_colliding_stationary_shadows_and_evicts_lru) {
    war3mapVertex_t vertices[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = vertices };
    war3map_t const *old_world = tr.world;
    vec2_t mins[5], maxs[5];
    vec2_t const uv0 = {0, 0}, uv1 = {1, 1};
    uint32_t found = 0;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 4) vertices[i].accurate_height = 8192;
    tr.world = &map;
    R_InvalidateSplatGeometryCache();
    splat_cache_hits = splat_cache_bakes = 0;

    /* Find five distinct rects in the same set without relying on a
     * particular hash result or assuming identical entity numbers. */
    uint32_t target_hash = UINT32_MAX;
    for (uint32_t i = 0; i < 4096 && found < 5; i++) {
        vec2_t const lo = {24.0f + i * (1.0f / 1024.0f), 20.0f};
        vec2_t const hi = {108.0f + i * (1.0f / 1024.0f), 112.0f};
        uint32_t const hash = R_SplatCacheHash(&lo, &hi);
        if (target_hash == UINT32_MAX) target_hash = hash;
        if (hash != target_hash) continue;
        mins[found] = lo; maxs[found] = hi;
        found++;
    }
    T_EQ(found, 5);
    for (uint32_t i = 0; i < 4; i++) {
        rectSplatParams_t const rect = { .mins = &mins[i], .maxs = &maxs[i],
            .uv_mins = &uv0, .uv_maxs = &uv1, .color = COLOR32_WHITE };
        ground_current_vertex = ground_vertex_buffer;
        R_GenerateSplatTiles(&rect);
        T_EQ(splat_cache_bakes, i); /* first observation */
        ground_current_vertex = ground_vertex_buffer;
        R_GenerateSplatTiles(&rect);
        T_EQ(splat_cache_bakes, i + 1);
    }
    T_ASSERT(splat_cache_bytes > 0);
    uint32_t const baked = splat_cache_bakes;
    /* Refresh entry 0 so entry 1 is the oldest resident entry. */
    rectSplatParams_t rect0 = { .mins = &mins[0], .maxs = &maxs[0],
        .uv_mins = &uv0, .uv_maxs = &uv1, .color = COLOR32_WHITE };
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&rect0);
    T_EQ(splat_cache_bakes, baked);
    T_ASSERT(splat_cache_hits > 0);
    rectSplatParams_t rect4 = rect0;
    rect4.mins = &mins[4]; rect4.maxs = &maxs[4];
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&rect4); /* eviction on first sighting */
    T_EQ(splat_cache_bakes, baked);
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&rect4);
    T_EQ(splat_cache_bakes, baked + 1);
    uint32_t const hits = splat_cache_hits;
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&rect0);
    T_EQ(splat_cache_bakes, baked + 1);
    T_EQ(splat_cache_hits, hits + 1);
    rectSplatParams_t rect1 = rect0;
    rect1.mins = &mins[1]; rect1.maxs = &maxs[1];
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&rect1); /* first re-observation after eviction */
    T_EQ(splat_cache_bakes, baked + 1);
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&rect1);
    T_EQ(splat_cache_bakes, baked + 2);
    R_InvalidateSplatGeometryCache();
    T_EQ(splat_cache_bytes, 0);
    ground_current_vertex = NULL;
    tr.world = old_world;
}

TEST(renderer_terrain, splat_cache_skips_transient_rectangles_and_resets_on_map_change) {
    war3mapVertex_t vertices[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = vertices };
    war3map_t const *old_world = tr.world;
    vec2_t mins = { 24, 20 }, maxs = { 108, 112 };
    vec2_t uv0 = {0, 0}, uv1 = {1, 1};
    rectSplatParams_t params = { .mins = &mins, .maxs = &maxs,
        .uv_mins = &uv0, .uv_maxs = &uv1, .color = COLOR32_WHITE };
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 4) vertices[i].accurate_height = 8192;
    tr.world = &map;
    R_InvalidateSplatGeometryCache();
    splat_cache_bakes = 0;
    FOR_LOOP(i, 16) {
        mins.x += 1.0f;
        maxs.x += 1.0f;
        ground_current_vertex = ground_vertex_buffer;
        R_GenerateSplatTiles(&params);
    }
    T_EQ(splat_cache_bakes, 0);
    T_EQ(splat_cache_bytes, 0);
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&params);
    T_EQ(splat_cache_bakes, 1);
    T_ASSERT(splat_cache_bytes != 0);
    R_ResetGroundTextures(); /* map removal resets renderer-owned geometry */
    T_EQ(splat_cache_bytes, 0);
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&params);
    T_EQ(splat_cache_bakes, 1);
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = NULL;
    tr.world = old_world;
}

TEST(renderer_terrain, splat_cache_allocation_failure_preserves_original_geometry) {
    war3mapVertex_t vertices[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = vertices };
    war3map_t const *old_world = tr.world;
    vec2_t mins = { 24, 20 }, maxs = { 108, 112 }, uv0 = {0, 0}, uv1 = {1, 1};
    rectSplatParams_t params = { .mins = &mins, .maxs = &maxs,
        .uv_mins = &uv0, .uv_maxs = &uv1, .color = COLOR32_WHITE };
    vertex_t reference[SPLAT_CACHE_MAX_VERTICES];
    uint32_t count;
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    FOR_LOOP(i, 4) vertices[i].accurate_height = 8192;
    tr.world = &map;
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&params);
    count = (uint32_t)(ground_current_vertex - ground_vertex_buffer);
    T_ASSERT(count > 0 && count <= SPLAT_CACHE_MAX_VERTICES);
    memcpy(reference, ground_vertex_buffer, count * sizeof(vertex_t));
    test_alloc_fail_after = 0;
    ground_current_vertex = ground_vertex_buffer;
    R_GenerateSplatTiles(&params); /* second sighting cannot allocate; falls back */
    T_EQ((uint32_t)(ground_current_vertex - ground_vertex_buffer), count);
    FOR_LOOP(i, count) {
        T_FEQ(ground_vertex_buffer[i].position.z, reference[i].position.z, 0.0001f);
        T_FEQ(ground_vertex_buffer[i].texcoord.x, reference[i].texcoord.x, 0.0001f);
    }
    T_EQ(splat_cache_bytes, 0);
    R_InvalidateSplatGeometryCache();
    ground_current_vertex = NULL;
    tr.world = old_world;
}

/* Keep the original tile generator as a regression oracle. The optimized
 * path must produce the same vertex count, triangle order, Z, UV, tint and
 * skinning defaults for fully contained and partially clipped tiles. */
struct referenceSplatClip { uint32_t count, axis; float edge; bool above; };
static uint32_t R_ReferenceClipSplatPoly(vec3_t const *src, vec3_t *dst, struct referenceSplatClip clip) {
    vec3_t const *prev = &src[clip.count - 1];
    float pv = clip.axis ? prev->y : prev->x;
    bool pin = clip.above ? pv >= clip.edge : pv <= clip.edge;
    uint32_t out = 0;
    FOR_LOOP(i, clip.count) {
        vec3_t const *cur = &src[i];
        float cv = clip.axis ? cur->y : cur->x;
        bool cin = clip.above ? cv >= clip.edge : cv <= clip.edge;
        if (pin != cin && pv != clip.edge && cv != clip.edge) {
            float t = (clip.edge - pv) / (cv - pv);
            dst[out++] = clip.axis
                ? (vec3_t){ prev->x + (cur->x - prev->x) * t, clip.edge, prev->z + (cur->z - prev->z) * t }
                : (vec3_t){ clip.edge, prev->y + (cur->y - prev->y) * t, prev->z + (cur->z - prev->z) * t };
        }
        if (cin) dst[out++] = *cur;
        prev = cur; pv = cv; pin = cin;
    }
    return out;
}
static void R_ReferenceMakeSplatTile(splatTileParams_t const *params) {
    vertex_t geom[6];
    struct referenceSplatClip clips[4];
    uint32_t num_clips = 0;
    war3map_t const *map = params->map;
    vec2_t const *mins = params->mins;
    vec2_t const *uv_mins = params->uv_mins;
    vec2_t const *uv_maxs = params->uv_maxs;
    float const width = params->width, height = params->height;

    R_BuildSplatQuad(map, params->x, params->y, mins, width, height, params->color, geom);
    FOR_LOOP(i, 6) {
        geom[i].texcoord.x = LerpNumber(uv_mins->x, uv_maxs->x, geom[i].texcoord.x);
        geom[i].texcoord.y = LerpNumber(uv_mins->y, uv_maxs->y, geom[i].texcoord.y);
    }
    if (geom[0].position.x >= mins->x && geom[1].position.x <= mins->x + width &&
        geom[0].position.y >= mins->y && geom[2].position.y <= mins->y + height) {
        memcpy(ground_current_vertex, geom, sizeof(geom));
        ground_current_vertex += 6;
        return;
    }
    /* Full tile quads stretched edge texels outside the splat when the lit shader drew building footprints. */
    if (geom[0].position.x < mins->x) clips[num_clips++] = (struct referenceSplatClip){ 0, 0, mins->x, true };
    if (geom[1].position.x > mins->x + width) clips[num_clips++] = (struct referenceSplatClip){ 0, 0, mins->x + width, false };
    if (geom[0].position.y < mins->y) clips[num_clips++] = (struct referenceSplatClip){ 0, 1, mins->y, true };
    if (geom[2].position.y > mins->y + height) clips[num_clips++] = (struct referenceSplatClip){ 0, 1, mins->y + height, false };
    FOR_LOOP(tri, 2) {
        vec3_t a[8], b[8];
        vec3_t *poly = a, *scratch = b;
        uint32_t n = 3;
        FOR_LOOP(i, 3) a[i] = geom[tri * 3 + i].position;
        FOR_LOOP(edge, num_clips) {
            struct referenceSplatClip clip = clips[edge];
            vec3_t *swap;
            clip.count = n;
            n = R_ReferenceClipSplatPoly(poly, scratch, clip);
            if (!n) break;
            swap = poly; poly = scratch; scratch = swap;
        }
        for (uint32_t i = 1; i + 1 < n; i++) {
            vec3_t p[] = { poly[0], poly[i], poly[i + 1] };
            FOR_LOOP(j, 3) {
                vertex_t v = geom[0];
                v.position = p[j];
                {
                    float const u = (p[j].x - mins->x) / width;
                    float const vcoord = 1.0f - (p[j].y - mins->y) / height;
                    v.texcoord = (vec2_t){
                        LerpNumber(uv_mins->x, uv_maxs->x, u),
                        LerpNumber(uv_mins->y, uv_maxs->y, vcoord),
                    };
                }
                *ground_current_vertex++ = v;
            }
        }
    }
}


TEST(renderer_terrain, splat_tile_deferred_uv_matches_original_across_clipping) {
    war3mapVertex_t corners[9] = {0};
    war3map_t map = { .width = 3, .height = 3, .vertices = corners,
                      .center = {-64.0f, 80.0f} };
    war3map_t const *old_world = tr.world;
    vertex_t *old_ground_vertex = ground_current_vertex;
    vec2_t const uv_min = {0.125f, 0.375f}, uv_max = {0.75f, 0.9375f};
    color32_t const tint = {43, 120, 202, 175};
    /* Tile 1,1 is x=[64,192], y=[208,336]. Each rectangle intersects it. */
    struct { vec2_t mins, maxs; } const cases[] = {
        { {-160,-120}, {480,520} },  /* complete tile */
        { {80,188}, {380,520} },    /* left edge */
        { {-160,188}, {156,520} },  /* right edge */
        { {-160,240}, {480,520} },  /* bottom edge */
        { {-160,188}, {480,303} },  /* top edge */
        { {81,239}, {160,300} },    /* four-edge clip */
        { {64,208}, {192,336} },    /* exact tile boundaries */
        { {64,208}, {131,336} },    /* exact left/bottom boundaries */
    };
    vertex_t original[SPLAT_TILE_MAX_VERTICES];
    FOR_LOOP(i, 9) {
        corners[i].accurate_height = 8192 + i * 133;
        corners[i].level = i % 3;
    }
    tr.world = NULL; /* Synthetic fixture: no global terrain deformation. */
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        vec2_t const *mins = &cases[i].mins, *maxs = &cases[i].maxs;
        splatTileParams_t const params = {
            .map = &map, .x = 1, .y = 1, .mins = mins,
            .uv_mins = &uv_min, .uv_maxs = &uv_max,
            .width = maxs->x - mins->x, .height = maxs->y - mins->y, .color = tint
        };
        uint32_t expected, actual;
        ground_current_vertex = ground_vertex_buffer;
        R_ReferenceMakeSplatTile(&params);
        expected = (uint32_t)(ground_current_vertex - ground_vertex_buffer);
        T_ASSERT(expected > 0 && expected <= SPLAT_TILE_MAX_VERTICES);
        memcpy(original, ground_vertex_buffer, expected * sizeof(vertex_t));
        ground_current_vertex = ground_vertex_buffer;
        R_MakeSplatTile(&params);
        actual = (uint32_t)(ground_current_vertex - ground_vertex_buffer);
        T_EQ(actual, expected);
        FOR_LOOP(j, MIN(expected, actual)) {
            vertex_t const *a = original + j, *b = ground_vertex_buffer + j;
            T_FEQ(a->position.x, b->position.x, 0.0001f);
            T_FEQ(a->position.y, b->position.y, 0.0001f);
            T_FEQ(a->position.z, b->position.z, 0.0001f);
            T_FEQ(a->texcoord.x, b->texcoord.x, 0.0001f);
            T_FEQ(a->texcoord.y, b->texcoord.y, 0.0001f);
            T_FEQ(a->normal.z, b->normal.z, 0.0f);
            T_EQ(a->color.r, b->color.r);
            T_EQ(a->color.g, b->color.g);
            T_EQ(a->color.b, b->color.b);
            T_EQ(a->color.a, b->color.a);
            T_ASSERT(!memcmp(a->skin, b->skin, sizeof(a->skin)));
            T_ASSERT(!memcmp(a->boneWeight, b->boneWeight, sizeof(a->boneWeight)));
        }
    }
    ground_current_vertex = old_ground_vertex;
    tr.world = old_world;
}

TEST(renderer_terrain, splat_rect_stops_at_partial_tile_edge) {
    war3mapVertex_t verts[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = verts };
    struct { vec2_t mins, maxs; } rects[] = {
        { { 32, 24 }, { 96, 104 } },
        { { 32, -1000 }, { 1000, 1000 } },
        { { -1000, -1000 }, { 96, 1000 } },
        { { -1000, 24 }, { 1000, 1000 } },
        { { -1000, -1000 }, { 1000, 104 } },
    };
    vec2_t uv_mins = { 0, 0 }, uv_maxs = { 1, 1 };
    FOR_LOOP(i, 4) verts[i].accurate_height = 8192;
    FOR_LOOP(i, 5) {
        vec2_t *mins = &rects[i].mins, *maxs = &rects[i].maxs;
        ground_current_vertex = ground_vertex_buffer;
        R_MakeSplatTile(&MAKE(splatTileParams_t, .map = &map, .mins = mins,
            .uv_mins = &uv_mins, .uv_maxs = &uv_maxs, .width = maxs->x - mins->x,
            .height = maxs->y - mins->y, .color = COLOR32_WHITE));
        T_ASSERT(ground_current_vertex > ground_vertex_buffer);
        if (i) T_EQ(ground_current_vertex - ground_vertex_buffer, 9);
        for (vertex_t *v = ground_vertex_buffer; v < ground_current_vertex; v++) {
            T_ASSERT(v->position.x >= mins->x && v->position.x <= maxs->x);
            T_ASSERT(v->position.y >= mins->y && v->position.y <= maxs->y);
            T_ASSERT(v->texcoord.x >= 0 && v->texcoord.x <= 1);
            T_ASSERT(v->texcoord.y >= 0 && v->texcoord.y <= 1);
        }
    }
    ground_current_vertex = NULL;
}

TEST(renderer_terrain, clipped_splat_follows_both_terrain_triangles) {
    war3mapVertex_t verts[4] = {0};
    war3map_t map = { .width = 2, .height = 2, .vertices = verts };
    vec2_t mins = { 24, 20 }, maxs = { 108, 112 };
    vec2_t uv_mins = { 0, 0 }, uv_maxs = { 1, 1 };
    FOR_LOOP(i, 4) verts[i].accurate_height = 8192;
    verts[1].level = 1; verts[2].level = 2;
    vec3_t p0 = R_GetVertexPosition(&map, 0, 0, true), p1 = R_GetVertexPosition(&map, 1, 0, true);
    vec3_t p2 = R_GetVertexPosition(&map, 1, 1, true), p3 = R_GetVertexPosition(&map, 0, 1, true);
    ground_current_vertex = ground_vertex_buffer;
    R_MakeSplatTile(&MAKE(splatTileParams_t, .map = &map, .mins = &mins,
        .uv_mins = &uv_mins, .uv_maxs = &uv_maxs, .width = maxs.x - mins.x,
        .height = maxs.y - mins.y, .color = COLOR32_WHITE));
    T_ASSERT(ground_current_vertex > ground_vertex_buffer);
    T_ASSERT(ground_current_vertex - ground_vertex_buffer <= SPLAT_TILE_MAX_VERTICES);
    for (vertex_t *v = ground_vertex_buffer; v < ground_current_vertex; v++) {
        float u = v->position.x / TILE_SIZE, t = v->position.y / TILE_SIZE;
        float z = u >= t ? p0.z + (u-t)*(p1.z-p0.z) + t*(p2.z-p0.z)
                         : p0.z + u*(p2.z-p0.z) + (t-u)*(p3.z-p0.z);
        T_FEQ(v->position.z, z, 0.001f);
    }
    ground_current_vertex = NULL;
}

w3CliffType_t const *R_CliffType(uint32_t id) {
    /* Undead04's authored order is shared by the ROC and TFT CliffTypes.slk rows. */
    static w3CliffType_t const rows[] = {
        { .id = MAKEFOURCC('C','L','g','r'), .groundTile = MAKEFOURCC('L','g','r','s'),
          .texDir = "ReplaceableTextures\\Cliff", .texFile = "Cliff1", .cliffModelDir = "Cliffs", .rampModelDir = "CliffTrans" },
        { .id = MAKEFOURCC('C','V','d','i'), .groundTile = MAKEFOURCC('V','d','r','t'),
          .texDir = "ReplaceableTextures\\Cliff", .texFile = "Cliff0", .cliffModelDir = "Cliffs", .rampModelDir = "CliffTrans" },
        /* TFT Outland abyss cliff: the only row with both a low (groundTile) and high (upperTile) tile. */
        { .id = MAKEFOURCC('C','O','r','d'), .groundTile = MAKEFOURCC('O','a','b','y'), .upperTile = MAKEFOURCC('O','s','m','b'),
          .texDir = "ReplaceableTextures\\Cliff", .texFile = "Cliff1", .cliffModelDir = "Cliffs", .rampModelDir = "CliffTrans" },
    };
    FOR_LOOP(i, 3)
        if (rows[i].id == id) return &rows[i];
    T_ASSERT(false); return NULL;
}
static wc3WaterStyle_t test_shore_style;
static model_t test_shore_model;
static uint32_t test_shore_loads, test_shore_draws, test_shore_last_frame;
static wc3WaterStyle_t const *test_shore_water_style(void) { return &test_shore_style; }
static model_t *test_shore_load_model(cstring_t path) { (void)path; test_shore_loads++; return &test_shore_model; }
static void test_shore_render_model(renderEntity_t const *entity) {
    test_shore_draws++; test_shore_last_frame = entity->frame;
}
#define R_WaterStyle test_shore_water_style
#define R_LoadRegisteredModel test_shore_load_model
#define R_RenderModel test_shore_render_model
#include "games/warcraft-3/renderer/w3m/r_war3map_shore.c"
#undef R_WaterStyle
#undef R_LoadRegisteredModel
#undef R_RenderModel

static void test_tile_uv_cell(uint32_t width, uint32_t height, uint32_t tile, uint8_t variation,
                              float u0, float v0, float u1, float v1) {
    texture_t texture = { .width = width, .height = height };
    war3mapVertex_t vertex = { .groundVariation = variation };
    vertex_t geom[6] = {0};
    SetTileUV(&vertex, tile, geom, &texture);
    FOR_LOOP(i, 6) {
        T_ASSERT(geom[i].texcoord.x > u0 && geom[i].texcoord.x < u1);
        T_ASSERT(geom[i].texcoord.y > v0 && geom[i].texcoord.y < v1);
    }
}

TEST(renderer_terrain, tile_atlas_cells_follow_texture_shape_not_pixel_size) {
    /* HumanX04's Outland_Abyss.blp is a 64x64 4x4 atlas; a 64-pixel cell wrapped the whole atlas per tile. */
    test_tile_uv_cell(64, 64, 5, 0, 0.25f, 0.25f, 0.5f, 0.5f);
    test_tile_uv_cell(256, 256, 5, 0, 0.25f, 0.25f, 0.5f, 0.5f);
    test_tile_uv_cell(64, 64, 15, 7, 0.75f, 0.75f, 1.0f, 1.0f); /* Square atlases have no variation half. */
    /* Extended atlases keep the 16 full-tile variations on the right half at any resolution. */
    test_tile_uv_cell(512, 256, 15, 3, 0.875f, 0.0f, 1.0f, 0.25f);
    test_tile_uv_cell(128, 64, 15, 3, 0.875f, 0.0f, 1.0f, 0.25f);
    test_tile_uv_cell(128, 64, 6, 0, 0.25f, 0.25f, 0.375f, 0.5f);
}

TEST(renderer_terrain, water_depth_color_follows_water_slk_bands) {
    wc3WaterStyle_t const outland = {
        .shallow_min = {0, 0, 0, 255}, .shallow_max = {0, 0, 0, 255},
        .deep_min = {0, 0, 0, 255}, .deep_max = {0, 0, 0, 255},
    };
    wc3WaterStyle_t const custom = {
        .shallow_min = {1, 2, 3, 4}, .shallow_max = {101, 102, 103, 104},
        .deep_min = {201, 202, 203, 204}, .deep_max = {251, 252, 253, 254},
    };
    color32_t c;
    FOR_LOOP(i, 4) {
        c = R_WaterDepthColor(&outland, i * 0.3f); /* The Abyss is opaque black at every depth. */
        T_EQ(c.r, 0); T_EQ(c.g, 0); T_EQ(c.b, 0); T_EQ(c.a, 255);
    }
    c = R_WaterDepthColor(&custom, -1.0f); T_EQ(c.r, 1); T_EQ(c.a, 4);
    c = R_WaterDepthColor(&custom, 10.f / 128); T_EQ(c.g, 2); T_EQ(c.a, 4);
    c = R_WaterDepthColor(&custom, 37.f / 128); T_EQ(c.r, 51); T_EQ(c.a, 54);
    c = R_WaterDepthColor(&custom, 64.f / 128); T_EQ(c.b, 103); T_EQ(c.a, 104);
    c = R_WaterDepthColor(&custom, 68.f / 128); T_EQ(c.r, 226); T_EQ(c.a, 229);
    c = R_WaterDepthColor(&custom, 2.0f); T_EQ(c.g, 252); T_EQ(c.a, 254);
}
TEST(renderer_terrain, water_tiles_continue_through_the_map_edge_margin) {
    /* Human03's left and bottom seas carry the W3E edge bit on every vertex (issue #659). */
    war3mapVertex_t tile[4] = {0};
    T_ASSERT(!IsTileWater(tile));
    tile[2].mapedge = 1;
    T_ASSERT(!IsTileWater(tile)); /* The edge bit alone is not water. */
    tile[0].water = 1;
    T_ASSERT(IsTileWater(tile));
    tile[2].mapedge = 0;
    T_ASSERT(IsTileWater(tile));
}

TEST(renderer_terrain, water_fades_to_nothing_only_at_dry_corners) {
    wc3WaterStyle_t const custom = {
        .shallow_min = {1, 2, 3, 4}, .shallow_max = {101, 102, 103, 104},
        .deep_min = {201, 202, 203, 204}, .deep_max = {251, 252, 253, 254},
    };
    war3mapVertex_t wet = { .water = 1 }, dry = {0};
    color32_t c = R_WaterCornerColor(&custom, &wet, -1.0f);
    T_EQ(c.a, 4); /* A wet corner above the surface keeps the authored Smin alpha. */
    c = R_WaterCornerColor(&custom, &wet, 2.0f);
    T_EQ(c.r, 251); T_EQ(c.a, 254);
    c = R_WaterCornerColor(&custom, &dry, -1.0f); /* The region's outer edge: no seam. */
    T_EQ(c.r, 1); T_EQ(c.a, 0);
    c = R_WaterCornerColor(&custom, &dry, 2.0f); /* A submerged dry corner still cuts off softly. */
    T_EQ(c.r, 251); T_EQ(c.a, 0);
}

static void test_shore_placement(float a, float b, float c, float d, w3ShoreKind_t kind, float angle) {
    float const depth[4] = { a, b, c, d };
    w3ShoreKind_t got_kind;
    float got_angle;
    T_ASSERT(R_W3ShoreWavePlacement(depth, &got_kind, &got_angle));
    T_EQ(got_kind, kind);
    T_FEQ(got_angle, angle, 0.0001f);
}

TEST(renderer_terrain, shore_wave_model_and_rotation_follow_deep_corners) {
    float const deep = 26.f / 128, shallow = 25.f / 128; /* The threshold is exclusive. */
    float const none[4] = { shallow, shallow, shallow, shallow }, all[4] = { deep, deep, deep, deep };
    float const diagonal[4] = { deep, shallow, deep, shallow };
    w3ShoreKind_t kind;
    float angle;

    T_ASSERT(!R_W3ShoreWavePlacement(none, &kind, &angle));
    T_ASSERT(!R_W3ShoreWavePlacement(all, &kind, &angle));
    T_ASSERT(!R_W3ShoreWavePlacement(diagonal, &kind, &angle));
    test_shore_placement(deep, deep, shallow, shallow, W3_SHORE_LINE, -M_PI / 2);
    test_shore_placement(shallow, deep, deep, shallow, W3_SHORE_LINE, 0);
    test_shore_placement(shallow, shallow, deep, deep, W3_SHORE_LINE, M_PI / 2);
    test_shore_placement(deep, shallow, shallow, deep, W3_SHORE_LINE, M_PI);
    test_shore_placement(deep, shallow, shallow, shallow, W3_SHORE_INSIDE_CORNER, -3 * M_PI / 2);
    test_shore_placement(shallow, shallow, shallow, deep, W3_SHORE_INSIDE_CORNER, 0);
    test_shore_placement(shallow, deep, deep, deep, W3_SHORE_OUTSIDE_CORNER, M_PI / 2);
    test_shore_placement(deep, deep, deep, shallow, W3_SHORE_OUTSIDE_CORNER, 2 * M_PI);
}

TEST(renderer_terrain, map_info_flags_are_read_past_the_authored_strings) {
    uint8_t info[12 + 9 + 56 + 4] = {0};
    uint32_t const expected = 0x1d61;
    uint32_t flags = 0;
    size_t const strings = 12 + 9; /* Name "abcde"; empty author, description and recommended players. */
    memcpy(info + 12, "abcde", 5);
    memcpy(info + strings + 56, &expected, sizeof(expected));
    T_ASSERT(R_W3ParseMapInfoFlags(info, sizeof(info), &flags));
    T_EQ(flags, expected);
    flags = 7;
    T_ASSERT(!R_W3ParseMapInfoFlags(info, sizeof(info) - 1, &flags)); /* Truncated flags. */
    T_ASSERT(!R_W3ParseMapInfoFlags(info, 8, &flags)); /* Truncated before the strings. */
    memset(info + 12, 'x', sizeof(info) - 12);
    T_ASSERT(!R_W3ParseMapInfoFlags(info, sizeof(info), &flags)); /* Unterminated string. */
    T_EQ(flags, 7);
}

TEST(renderer_terrain, shore_waves_cycle_stands_so_the_emitter_pulse_is_reached) {
    /* Stock Shoreline0.mdx: "Stand 2" hides its emitter; only "Stand 3" pulses it visible at 15367. */
    mdxSequence_t sequences[2] = { { .interval = { 3633, 5933 } }, { .interval = { 14600, 18367 } } };
    mdxModel_t model = { .sequences = sequences, .num_sequences = 2 };
    T_EQ(R_W3ShoreWaveFrame(&model, 0), 3633);
    T_EQ(R_W3ShoreWaveFrame(&model, 2299), 5932);
    T_EQ(R_W3ShoreWaveFrame(&model, 2300), 14600);
    T_EQ(R_W3ShoreWaveFrame(&model, 2300 + 767), 15367);
    T_EQ(R_W3ShoreWaveFrame(&model, 2300 + 3767), 3633); /* Wraps to the first stand. */
    sequences[0].interval[1] = sequences[0].interval[0];
    sequences[1].interval[1] = sequences[1].interval[0];
    T_EQ(R_W3ShoreWaveFrame(&model, 500), 3633); /* Zero-length sequences hold a pose. */
}

TEST(renderer_terrain, shore_waves_follow_map_flags_and_draw_only_in_the_solid_pass) {
    /* One straight shore tile: the west column is too shallow, the east one a full tile deep. */
    war3mapVertex_t vertices[6] = {0};
    war3map_t map = { .vertices = vertices, .width = 3, .height = 2, .center = { 1000, 2000 } };
    mdxSequence_t sequence = { .interval = { 100, 200 } };
    mdxModel_t mdx = { .sequences = &sequence, .num_sequences = 1 };
    refImport_t const saved = ri;
    war3map_t const *saved_world = tr.world;
    FOR_LOOP(i, 6) {
        uint32_t const x = i % 3;
        vertices[i].water = 1;
        vertices[i].level = 2;
        vertices[i].waterlevel = 0x2000;
        vertices[i].accurate_height = x == 0 ? 0x2000 : 0x2000 - TILE_SIZE * 4;
    }
    vertices[4].mapedge = 1; /* The margin still shows waves. */
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    tr.world = &map;
    test_shore_model = (model_t){ .modeltype = ID_MDLX, .mdx = &mdx };
    snprintf(test_shore_style.shore_models[W3_SHORE_LINE], sizeof(PATHSTR), "line.mdx");

    R_W3BuildShoreWaves(&map, 0);
    T_EQ(R_W3ShoreWaveCount(), 0);
    R_W3BuildShoreWaves(&map, W3I_WAVES_ON_CLIFF_SHORES);
    T_EQ(R_W3ShoreWaveCount(), 0); /* A rolling shore needs its own flag. */
    test_shore_loads = 0;
    R_W3BuildShoreWaves(&map, W3I_WAVES_ON_ROLLING_SHORES);
    T_EQ(R_W3ShoreWaveCount(), 1);
    T_EQ(test_shore_loads, 1);
    T_FEQ(shore_waves[0].origin.x, 1064.0f, 0.001f);
    T_FEQ(shore_waves[0].origin.y, 2064.0f, 0.001f);
    T_FEQ(shore_waves[0].origin.z, 1.0f, 0.001f);
    T_FEQ(shore_waves[0].angle, 0.0f, 0.001f);

    tr.viewDef.time = 50;
    memset(&tr.viewDef.frustum, 0, sizeof(tr.viewDef.frustum));
    test_shore_draws = 0;
    tr.render_phase = RENDER_PHASE_ALPHA;
    R_W3DrawShoreWaves();
    T_EQ(test_shore_draws, 0); /* Emitters do not enqueue in the alpha pass. */
    tr.render_phase = RENDER_PHASE_SOLID;
    R_W3DrawShoreWaves();
    T_EQ(test_shore_draws, 1);
    T_ASSERT(test_shore_last_frame >= 100 && test_shore_last_frame < 200);

    test_shore_model.mdx = NULL; /* A missing asset loads as an empty model: nothing to place. */
    R_W3BuildShoreWaves(&map, W3I_WAVES_ON_ROLLING_SHORES);
    T_EQ(R_W3ShoreWaveCount(), 0);
    R_W3ClearShoreWaves();
    T_EQ(R_W3ShoreWaveCount(), 0);
    memset(&test_shore_style, 0, sizeof(test_shore_style));
    tr.world = saved_world;
    ri = saved;
}

/* The cliff material test needs the real bake/finalize lifecycle, but no OpenGL context. */
static uint32_t cliff_buffer_upload_count;
static buffer_t *test_cliff_buffer(vertex_t const *vertices, uint32_t count) {
    cliff_buffer_upload_count++;
    return test_alloc(sizeof(buffer_t));
}
#define R_MakeVertexArrayObject test_cliff_buffer
#define WC3_CLIFF_TESTS
#include "games/warcraft-3/renderer/w3m/r_war3map_cliffs.c"
#undef WC3_CLIFF_TESTS
#undef R_MakeVertexArrayObject

TEST(renderer_terrain, cliff_cache_distinguishes_model_directories) {
    cliffData_t city = { .cliffModelDir = "CityCliffs", .rampModelDir = "CityCliffTrans" };
    cliffData_t dirt = { .cliffModelDir = "Cliffs", .rampModelDir = "CliffTrans" };
    reset_registry(); R_SetMapAssetScope(NULL);
    model_t const *a = R_LoadCliffModel(&city, "AABB", false);
    model_t const *b = R_LoadCliffModel(&dirt, "AABB", false);
    T_ASSERT(a != b); T_EQ(load_count, 2);
    T_STREQ(last_model_load, "Doodads\\Terrain\\Cliffs\\CliffsAABB0.mdx");
    T_ASSERT(R_LoadCliffModel(&city, "AABB", false) == a); T_EQ(load_count, 2);
    a = R_LoadCliffModel(&city, "BALH", true);
    b = R_LoadCliffModel(&dirt, "BALH", true);
    T_ASSERT(a != b); T_EQ(load_count, 4);
    T_STREQ(last_model_load, "Doodads\\Terrain\\CliffTrans\\CliffTransBALH0.mdx");
    T_ASSERT(R_LoadCliffModel(&city, "BALH", true) == a); T_EQ(load_count, 4);
    R_ResetCliffCache(); T_EQ(release_count, 4);
}

TEST(renderer_terrain, cliff_baker_samples_each_indexed_vertex_once_per_piece) {
    war3mapVertex_t verts[25] = {0};
    war3map_t map = { .width = 5, .height = 5, .vertices = verts };
    vec3_t pos[] = {{-128,0,128}, {-128,256,0}, {0,256,0}};
    vec3_t norm[] = {{1,0,0}, {1,0,0}, {1,0,0}};
    vec2_t uv[] = {{0.1f,0.2f}, {0.3f,0.4f}, {0.5f,0.6f}};
    short tris[] = {0,1,2,2,1,0};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 6,
        .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo,
        .bounds.box = { .min = {-128,0,0}, .max = {0,256,128} } };
    cliffData_t data = { .cliff = 1, .rampModelDir = "CityCliffTrans", .cliffModelDir = "CityCliffs" };
    float first_height;

    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    reset_registry(); R_SetMapAssetScope(NULL);
    FOR_LOOP(i, 25) verts[i] = (war3mapVertex_t){ .level = 5, .cliff = 1, .accurate_height = 8192 };
    verts[6].level = verts[11].level = 6;
    tr.world = &map; cliff_model = &mdx;
    cliff_vertex_sample_count = cliff_vertex_cache_hit_count = 0;
    cliff_bake.num_vertices = 0;
    R_MakeCliff(&map, 1, 1, &data);
    T_EQ(cliff_bake.num_vertices, 6);
    T_EQ(cliff_vertex_sample_count, 3);
    T_EQ(cliff_vertex_cache_hit_count, 3);
    first_height = cliff_bake.vertices[0].position.z;
    FOR_LOOP(i, 3) {
        vertex_t const *a = &cliff_bake.vertices[i];
        vertex_t const *b = &cliff_bake.vertices[5-i];
        T_FEQ(a->position.x, b->position.x, 0.0f);
        T_FEQ(a->position.y, b->position.y, 0.0f);
        T_FEQ(a->position.z, b->position.z, 0.0f);
        T_FEQ(a->normal.x, b->normal.x, 0.0f);
        T_FEQ(a->normal.y, b->normal.y, 0.0f);
        T_FEQ(a->normal.z, b->normal.z, 0.0f);
        T_FEQ(a->texcoord.x, b->texcoord.x, 0.0f);
        T_FEQ(a->texcoord.y, b->texcoord.y, 0.0f);
    }

    /* A later piece must sample the updated terrain instead of reusing the prior piece's values. */
    FOR_LOOP(i, 25) verts[i].accurate_height += 128;
    cliff_bake.num_vertices = 0;
    R_MakeCliff(&map, 1, 1, &data);
    T_EQ(cliff_bake.num_vertices, 6);
    T_EQ(cliff_vertex_sample_count, 6);
    T_EQ(cliff_vertex_cache_hit_count, 6);
    T_ASSERT(cliff_bake.vertices[0].position.z != first_height);

    cliff_model = NULL; tr.world = NULL;
    R_ResetCliffCache(); R_FinishCliffs();
}

TEST(renderer_terrain, cliff_baker_rejects_out_of_range_triangle_indices) {
    war3mapVertex_t verts[25] = {0};
    war3map_t map = { .width = 5, .height = 5, .vertices = verts };
    vec3_t pos[] = {{-128,0,128}, {-128,256,0}, {0,256,0}};
    vec3_t norm[] = {{1,0,0}, {1,0,0}, {1,0,0}};
    vec2_t uv[] = {{0.1f,0.2f}, {0.3f,0.4f}, {0.5f,0.6f}};
    short tris[] = {0,1,-1};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3,
        .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo };
    cliffData_t data = { .cliff = 1, .rampModelDir = "CityCliffTrans", .cliffModelDir = "CityCliffs" };
    cliffData_t other = { .cliff = 1, .rampModelDir = "CliffTrans", .cliffModelDir = "Cliffs" };
    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    reset_registry(); R_SetMapAssetScope(NULL);
    FOR_LOOP(i, 25) verts[i] = (war3mapVertex_t){ .level = 5, .cliff = 1, .accurate_height = 8192 };
    verts[6].level = verts[11].level = 6;
    tr.world = &map; cliff_model = &mdx;
    cliff_bake.num_vertices = 0;
    cliff_model_warning_count = 0;
    R_MakeCliff(&map, 1, 1, &data);
    T_EQ(cliff_bake.num_vertices, 0);
    T_EQ(cliff_model_warning_count, 1);
    R_MakeCliff(&map, 1, 1, &data);
    T_EQ(cliff_model_warning_count, 1);
    R_MakeCliff(&map, 1, 1, &other);
    T_EQ(cliff_model_warning_count, 2);
    T_EQ(cliff_bake.num_vertices, 0);
    cliff_model = NULL; tr.world = NULL;
    R_ResetCliffCache(); R_FinishCliffs();
}

TEST(renderer_terrain, cliff_allocation_failures_leave_caches_and_weld_recoverable) {
    war3mapVertex_t verts[25] = {0};
    war3map_t map = { .width = 5, .height = 5, .vertices = verts };
    vec3_t pos[] = {{-128,0,128}, {-128,256,0}, {0,256,0}};
    vec3_t norm[] = {{1,0,0}, {1,0,0}, {1,0,0}};
    vec2_t uv[] = {{0.1f,0.2f}, {0.3f,0.4f}, {0.5f,0.6f}};
    short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3,
        .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo };
    cliffData_t data = { .cliff = 1, .rampModelDir = "CityCliffTrans", .cliffModelDir = "CityCliffs" };
    rCliffBakeList_t list = {0};
    vertex_t weld_vertices[2] = {0};
    uint32_t weld_groups[] = {1, 2};
    int (*read_file)(cstring_t, void **) = ri.FS_ReadFile;
    texture_t *saved_texture = texture_load_result;
    texture_t texture = {0};

    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    reset_registry(); R_SetMapAssetScope(NULL);
    tr.world = &map; cliff_model = &mdx;
    cliff_vertex_sample_capacity = cliff_vertex_generation = 0;
    SAFE_DELETE(cliff_vertex_samples, ri.MemFree);
    SAFE_DELETE(cliff_vertex_sample_generation, ri.MemFree);
    test_alloc_fail_after = 0;
    T_ASSERT(!R_GrowCliffVertexSamples(3));
    T_ASSERT(R_GrowCliffVertexSamples(3));
    R_ResetCliffCache();

    test_alloc_fail_after = 0;
    T_NULL(R_CliffBakeVertex(&list));
    T_EQ(list.num_vertices, 0);
    T_EQ(list.capacity, 0);
    T_NOT_NULL(R_CliffBakeVertex(&list));
    T_EQ(list.num_vertices, 1);
    ri.MemFree(list.vertices); ri.MemFree(list.groups);

    weld_vertices[0].normal = (vec3_t){1,0,0};
    weld_vertices[1].normal = (vec3_t){1,0,0};
    list = (rCliffBakeList_t){ .vertices = weld_vertices, .groups = weld_groups, .num_vertices = 2 };
    test_alloc_fail_after = 0;
    R_CliffWeldNormals(&list, 0.01f);
    T_FEQ(weld_vertices[0].normal.x, 1, 0.0f);
    R_CliffWeldNormals(&list, 0.01f);
    T_FEQ(weld_vertices[1].normal.x, 1, 0.0f);

    data.cliffModelDir = "CityCliffs";
    test_alloc_fail_after = 0;
    T_NULL(R_LoadCliffModel(&data, "AABB", false));
    T_ASSERT(cliff_warn_model_cache_alloc);
    T_NOT_NULL(R_LoadCliffModel(&data, "AABB", false));

    ri.FS_ReadFile = test_texture_read;
    texture_file = "";
    texture_load_result = &texture;
    data.texDir = "ReplaceableTextures\\Cliff";
    data.texFile = "Cliff";
    test_alloc_fail_after = 0;
    T_ASSERT(R_LoadCliffTexture(1, 'L', &data) == &texture);
    T_ASSERT(cliff_warn_texture_cache_alloc);
    T_ASSERT(R_LoadCliffTexture(1, 'L', &data) == &texture);

    bool saved_fail_load = fail_load;
    R_ResetCliffCache();
    cliff_model_warning_count = 0;
    fail_load = true;
    T_NULL(R_LoadCliffModel(&data, "AABB", false));
    T_NULL(R_LoadCliffModel(&data, "AABB", false));
    T_EQ(cliff_model_warning_count, 1);
    fail_load = saved_fail_load;
    ri.FS_ReadFile = read_file;
    texture_load_result = saved_texture;
    cliff_model = NULL; tr.world = NULL;
    R_ResetCliffCache();
}

TEST(renderer_terrain, cliff_segment_allocation_failures_recover_without_stale_uploads) {
    enum { span = SEGMENT_SIZE + 1 };
    war3mapVertex_t verts[span * span];
    uint32_t cliffs[] = { MAKEFOURCC('C','L','g','r') };
    war3map_t map = { .tileset = 'L', .width = span, .height = span,
        .vertices = verts, .cliffs = cliffs, .num_cliffs = 1 };
    vec3_t pos[] = {{-128,0,120}, {-128,64,120}, {-128,128,120}};
    vec3_t norm[] = {{0,0,1}, {0,0,1}, {0,0,1}};
    vec2_t uv[3] = {0}; short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3,
        .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo,
        .bounds.box = { .min = {-128,0,0}, .max = {0,128,128} } };
    texture_t texture = {0}; texture_t *saved_texture = texture_load_result;
    int (*read_file)(cstring_t, void **) = ri.FS_ReadFile;
    maplayer_t *layer;

    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    reset_registry(); R_SetMapAssetScope(NULL);
    FOR_LOOP(y, span) FOR_LOOP(x, span)
        verts[x + y * span] = (war3mapVertex_t){ .level = y >= 2 ? 5 : 4, .cliff = 0, .accurate_height = 8192 };
    tr.world = &map; cliff_model = &mdx; cliff_buffer_upload_count = 0;
    ri.FS_ReadFile = test_texture_read; texture_file = ""; texture_load_result = &texture;

    test_alloc_fail_after = 0; /* Segment layer descriptor. */
    T_NULL(R_BuildMapSegmentCliffs(&map, 0, 0, 0));
    T_ASSERT(cliff_warn_layer_alloc);
    layer = R_BuildMapSegmentCliffs(&map, 0, 0, 0);
    T_NOT_NULL(layer);
    R_FinishCliffs();
    T_EQ(cliff_buffer_upload_count, 1);
    T_NOT_NULL(layer->splat_vertices); T_EQ(ARRAY_COUNT(layer->splat_vertices), layer->num_vertices);
    FOR_EACH_ARRAY(vec3_t, p, layer->splat_vertices) {
        T_ASSERT(p->x >= layer->splat_bounds.min.x && p->x <= layer->splat_bounds.max.x);
        T_ASSERT(p->y >= layer->splat_bounds.min.y && p->y <= layer->splat_bounds.max.y);
        T_ASSERT(p->z >= layer->splat_bounds.min.z && p->z <= layer->splat_bounds.max.z);
    }
    uint32_t frees = free_count;
    R_FreeMapLayers(&layer);
    T_NULL(layer); T_EQ(free_count - frees, 3);

    /* Warm model/sample/texture caches above. The next four allocations are layer, bake
     * vertices, bake groups, then pending-layer node; fail only the last one. */
    test_alloc_fail_after = 3;
    T_NULL(R_BuildMapSegmentCliffs(&map, 0, 0, 0));
    T_ASSERT(cliff_warn_pending_alloc);
    R_FinishCliffs();
    T_EQ(cliff_buffer_upload_count, 1);

    layer = R_BuildMapSegmentCliffs(&map, 0, 0, 0);
    T_NOT_NULL(layer);
    R_FinishCliffs();
    T_EQ(cliff_buffer_upload_count, 2);
    R_FreeMapLayers(&layer);

    layer = R_BuildMapSegmentCliffs(&map, 0, 0, 0);
    T_NOT_NULL(layer);
    test_alloc_fail_after = 2; /* Weld keys and normals succeed; retained receiver allocation fails. */
    R_FinishCliffs();
    T_NULL(layer->splat_vertices); T_EQ(ARRAY_COUNT(layer->splat_vertices), 0);
    T_NOT_NULL(layer->buffer); R_FreeMapLayers(&layer);
    ri.FS_ReadFile = read_file; texture_load_result = saved_texture;
    cliff_model = NULL; tr.world = NULL; R_ResetCliffCache();
}

TEST(renderer_terrain, cliff_weld_context_does_not_upload_discarded_layers) {
    enum { span = SEGMENT_SIZE + 1 };
    war3mapVertex_t verts[span * span];
    uint32_t cliffs[] = { MAKEFOURCC('C','L','g','r') };
    war3map_t map = { .width = span, .height = span, .vertices = verts,
        .cliffs = cliffs, .num_cliffs = 1 };
    vec3_t pos[] = {{-128,0,120}, {-128,64,120}, {-128,128,120}};
    vec3_t norm[] = {{0,0,1}, {0,0,1}, {0,0,1}};
    vec2_t uv[3] = {0}; short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3,
        .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo,
        .bounds.box = { .min = {-128,0,0}, .max = {0,128,128} } };

    ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    reset_registry(); R_SetMapAssetScope(NULL);
    FOR_LOOP(y, span) FOR_LOOP(x, span)
        verts[x + y * span] = (war3mapVertex_t){ .level = y >= 2 ? 5 : 4, .cliff = 0, .accurate_height = 8192 };
    tr.world = &map; cliff_model = &mdx; cliff_buffer_upload_count = 0;
    R_BakeMapSegmentCliffsForWeld(&map, 0, 0, 0);
    T_ASSERT(cliff_bake.num_vertices > 0);
    R_FinishCliffs();
    T_EQ(cliff_buffer_upload_count, 0);
    T_EQ(cliff_bake.num_vertices, 0);

    cliff_model = NULL; tr.world = NULL; R_ResetCliffCache();
}

TEST(renderer_terrain, human03_high_ramp_endpoint_joins_ground_without_a_false_midpoint) {
    texture_t tex = { .width = 256, .height = 256 };
    /* The LHBA model's native high and middle endpoints, rotated by the production baker. */
    vec3_t pos[] = {{-128,256,128}, {-128,128,64}, {0,256,128}};
    vec3_t norm[] = {{0,0,1}, {0,0,1}, {0,0,1}};
    vec2_t uv[3] = {0}; short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3, .vertices = pos,
        .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo, .bounds.box = { .min = {-128,0,0}, .max = {0,256,128} } };
    cliffData_t cliff = { .cliff = 0, .rampModelDir = "CliffTrans", .cliffModelDir = "Cliffs" };
    reset_registry(); ri.MemAlloc = test_alloc; ri.MemFree = test_free;
    war3map_t *map = test_ramp_map("Maps/Campaign/Human03.w3m");
    tr.world = map; cliff_model = &mdx;
    /* The transposed crop exercises the north/south classification independently. */
    T_EQ(GetWar3MapVertex(map, 9, 2)->cliffVariation, 1);
    T_EQ(GetWar3MapVertex(map, 9, 3)->cliffVariation, 0);
    T_FEQ(R_GetVertexPosition(map, 9, 3, true).z, 147, 0.001f);
    T_EQ(GetWar3MapVertex(map, 2, 3)->cliffVariation, 1); /* Low corner at the true midpoint. */
    T_EQ(GetWar3MapVertex(map, 3, 3)->cliffVariation, 0); /* High corner remains on its plateau. */
    ground_current_vertex = ground_vertex_buffer;
    R_MakeTile(map, 3, 2, 0, &tex);
    T_EQ(ground_current_vertex - ground_vertex_buffer, 6);
    cliff_bake.num_vertices = 0;
    R_MakeCliff(map, 2, 2, &cliff);
    T_STREQ(last_model_load, "Doodads\\Terrain\\CliffTrans\\CliffTransLHBA0.mdx");
    T_EQ(cliff_bake.num_vertices, 3);
    T_FEQ(cliff_bake.vertices[0].position.z, 147, 0.001f);
    T_FEQ(R_GetVertexPosition(map, 3, 3, true).z, cliff_bake.vertices[0].position.z, 0.001f);
    T_FEQ(R_GetVertexPosition(map, 2, 3, true).z, cliff_bake.vertices[1].position.z, 0.001f);
    T_FEQ(ground_vertex_buffer[5].position.z, cliff_bake.vertices[0].position.z, 0.001f);
    T_ASSERT(!R_TileHasGround(map, 1, 2)); /* The genuine low ramp cell remains mesh-owned. */
    ground_current_vertex = NULL; cliff_model = NULL; tr.world = NULL;
    R_ResetCliffCache(); R_FinishCliffs(); R_FreeWar3Map(map);
}

TEST(renderer_terrain, cliff_baker_preserves_native_axes_uvs_and_ground_coverage) {
    /* Human02Interlude (36,36), translated to (1,1) in a small synthetic grid; no retail files required. */
    war3mapVertex_t verts[25] = {0};
    uint32_t grounds[5] = {0};
    war3map_t map = { .width = 5, .height = 5, .vertices = verts, .grounds = grounds, .num_grounds = 5 };
    vec3_t pos[] = {{-128,0,128}, {-128,256,0}, {0,256,0}}, norm[] = {{1,0,0}, {1,0,0}, {1,0,0}};
    vec2_t uv[] = {{0.1f,0.2f}, {0.3f,0.4f}, {0.5f,0.6f}};
    short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3, .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo, .bounds.box = { .min = {-128,0,0}, .max = {0,256,128} } };
    cliffData_t data = { .cliff = 1, .groundTile = MAKEFOURCC('X','s','q','d'), .rampModelDir = "CityCliffTrans", .cliffModelDir = "CityCliffs" };
    reset_registry(); R_SetMapAssetScope(NULL);
    map.grounds[4] = data.groundTile;
    tr.world = &map; cliff_model = &mdx;
    FOR_LOOP(pass, 2) {
        FOR_LOOP(i, 25) verts[i] = (war3mapVertex_t){ .level = 5, .cliff = 1, .accurate_height = 8192 };
        verts[6].level = verts[11].level = 6;
        verts[6].ramp = verts[7].ramp = !pass;
        mdx.bounds.box.max.y = pass ? 128 : 256;
        pos[1].y = pos[2].y = mdx.bounds.box.max.y;
        cliff_bake.num_vertices = 0;
        R_MakeCliff(&map, 1, 1, &data);
        T_STREQ(last_model_load, pass ? "Doodads\\Terrain\\CityCliffs\\CityCliffsBAAB0.mdx" : "Doodads\\Terrain\\CityCliffTrans\\CityCliffTransBALH0.mdx");
        T_EQ(cliff_bake.num_vertices, 3);
        FOR_LOOP(y, 5) FOR_LOOP(x, 5)
            T_EQ(verts[x+y*5].ground, x >= 1 && x <= (pass ? 2 : 3) && y >= 1 && y <= 2 ? 4 : 0);
        FOR_LOOP(i, 3) {
            vertex_t const *v = &cliff_bake.vertices[i];
            T_FEQ(v->position.x, 128 + pos[i].y, 0.001f);
            T_FEQ(v->position.y, 128 - pos[i].x, 0.001f);
            T_FEQ(v->position.z, 384 + pos[i].z, 0.001f);
            T_FEQ(v->normal.x, 0, 0.001f); T_FEQ(v->normal.y, -1, 0.001f); T_FEQ(v->normal.z, 0, 0.001f);
            T_FEQ(v->texcoord.x, uv[i].x, 0.001f); T_FEQ(v->texcoord.y, uv[i].y, 0.001f);
        }
    }
    cliff_model = NULL; tr.world = NULL; R_ResetCliffCache(); R_FinishCliffs();
}

TEST(renderer_terrain, cliff_welding_ignores_triangle_multiplicity_and_stacked_faces) {
    vertex_t vertices[] = {
        { .position = {128,256,384}, .normal = {1,0,0} },
        { .position = {128,256,384}, .normal = {1,0,0} },
        { .position = {128,256,384}, .normal = {0.6f,0.8f,0} },
        { .position = {128,256,385}, .normal = {0,1,0} },
        { .position = {128,256,384}, .normal = {-1,0,0} },
        { .position = {128,256,384} },
    };
    uint32_t groups[] = { 1,1,2,3,4,5 };
    rCliffBakeList_t list = { .vertices = vertices, .groups = groups, .num_vertices = 6 };
    reset_registry(); R_CliffWeldNormals(&list, 0.01f);
    T_FEQ(vertices[0].normal.x, vertices[2].normal.x, 0.0001f);
    T_FEQ(vertices[0].normal.y, vertices[2].normal.y, 0.0001f);
    T_FEQ(vertices[3].normal.y, 1, 0.0001f); T_FEQ(vertices[4].normal.x, -1, 0.0001f);
    T_FEQ(Vector3_len(&vertices[5].normal), 0, 0.0001f);
}

TEST(renderer_terrain, undead04_implicit_cliff_and_ground_join) {
    war3mapVertex_t verts[25];
    uint32_t grounds[] = { MAKEFOURCC('V','d','r','t') };
    war3map_t map = { .width = 5, .height = 5, .vertices = verts, .grounds = grounds, .num_grounds = 1 };
    /* AABB native mesh: north edge is high; exterior lip is slightly below the terrain. */
    vec3_t pos[] = {{-128,0,120}, {-128,64,120}, {-128,128,120}};
    vec3_t norm[] = {{0,0,1}, {0,0,1}, {0,0,1}};
    vec2_t uv[3] = {0}; short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3, .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo, .bounds.box = { .min = {-128,0,0}, .max = {0,128,128} } };
    cliffData_t data = { .cliff = 1, .groundTile = grounds[0], .rampModelDir = "CliffTrans", .cliffModelDir = "Cliffs" };
    reset_registry(); R_SetMapAssetScope(NULL); tr.world = &map; cliff_model = &mdx;
    FOR_LOOP(y, 5) FOR_LOOP(x, 5)
        verts[x+y*5] = (war3mapVertex_t){ .level = y >= 2 ? 5 : 4, .cliff = 15, .accurate_height = 8192 + x*16 };
    verts[1].cliff = 1; /* Authored neighbour outside the cell's four corners. */
    cliff_bake.num_vertices = 0;
    R_MakeCliff(&map, 1, 1, &data);
    T_EQ(cliff_bake.num_vertices, 3);
    FOR_LOOP(i, 3) {
        T_FEQ(cliff_bake.vertices[i].position.z, 384 + 4 + i*2, 0.001f);
        T_FEQ(cliff_bake.vertices[i].normal.x, R_GetVertexNormal(&map, 1, 2).x, 0.001f);
    }
    cliff_model = NULL; tr.world = NULL; R_ResetCliffCache(); R_FinishCliffs();
}

TEST(renderer_terrain, undead04_cliff_material_inherits_nearby_authored_slot) {
    enum { span = SEGMENT_SIZE + 1 };
    war3mapVertex_t verts[span * span];
    uint32_t grounds[] = { MAKEFOURCC('V','d','r','t'), MAKEFOURCC('V','d','r','r'), MAKEFOURCC('V','c','b','p'),
        MAKEFOURCC('L','g','r','s'), MAKEFOURCC('L','g','r','d'), MAKEFOURCC('Y','b','t','l'), MAKEFOURCC('Y','r','t','l') };
    uint32_t cliffs[] = { MAKEFOURCC('C','L','g','r'), MAKEFOURCC('C','V','d','i') };
    war3map_t map = { .tileset = 'L', .custom = 1, .width = span, .height = span, .vertices = verts,
        .grounds = grounds, .num_grounds = 7, .cliffs = cliffs, .num_cliffs = 2 };
    vec3_t pos[] = {{-128,0,120}, {-128,64,120}, {-128,128,120}}, norm[] = {{0,0,1}, {0,0,1}, {0,0,1}};
    vec2_t uv[3] = {0}; short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3, .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo, .bounds.box = { .min = {-128,0,0}, .max = {0,128,128} } };
    texture_t texture = {0}; texture_t *saved = texture_load_result;
    int (*read_file)(cstring_t, void **) = ri.FS_ReadFile;
    reset_registry(); R_SetMapAssetScope(NULL); tr.world = &map; cliff_model = &mdx;
    ri.FS_ReadFile = test_texture_read; texture_file = ""; texture_load_result = &texture;
    FOR_LOOP(slot, 2) {
        /* All-15 river cells inherit a nearby explicit cliff, not a fixed second palette slot.
         * Undead04 (93,54) finds CLgr at (92,56); also exercise a neighbour naming dirt. */
        FOR_LOOP(y, span) FOR_LOOP(x, span)
            verts[x+y*span] = (war3mapVertex_t){ .level = y >= 2 ? 5 : 4, .cliff = y ? 15 : slot,
                .ground = 4, .accurate_height = 8192 };
        T_NULL(R_BuildMapSegmentCliffs(&map, 0, 0, 1-slot));
        maplayer_t *layer = R_BuildMapSegmentCliffs(&map, 0, 0, slot);
        T_NOT_NULL(layer); T_EQ(layer->num_vertices, SEGMENT_SIZE*3); T_ASSERT(layer->texture == &texture);
        T_STREQ(last_texture_load, slot ? "ReplaceableTextures\\Cliff\\Cliff0.blp" : "ReplaceableTextures\\Cliff\\Cliff1.blp");
        FOR_LOOP(y, span) FOR_LOOP(x, span)
            T_EQ(verts[x+y*span].ground, y == 1 || y == 2 ? (slot ? 0 : 3) : 4);
        R_FinishCliffs(); R_FreeMapLayers(&layer);
        R_ResetCliffCache();
    }
    ri.FS_ReadFile = read_file; texture_load_result = saved; cliff_model = NULL; tr.world = NULL;
}

TEST(renderer_terrain, abyss_cliff_paints_low_corners_with_ground_and_high_corners_with_upper_tile) {
    enum { span = SEGMENT_SIZE + 1 };
    war3mapVertex_t verts[span * span];
    /* HumanX04 palette order: Odrt, ..., Osmb (2), ..., Oaby (7). */
    uint32_t grounds[] = { MAKEFOURCC('O','d','r','t'), MAKEFOURCC('O','d','t','r'), MAKEFOURCC('O','s','m','b'),
        MAKEFOURCC('O','f','s','t'), MAKEFOURCC('O','l','g','b'), MAKEFOURCC('O','r','o','k'), MAKEFOURCC('O','f','s','l'),
        MAKEFOURCC('O','a','b','y') };
    uint32_t cliffs[] = { MAKEFOURCC('C','O','r','d') };
    war3map_t map = { .tileset = 'O', .custom = 1, .width = span, .height = span, .vertices = verts,
        .grounds = grounds, .num_grounds = 8, .cliffs = cliffs, .num_cliffs = 1 };
    vec3_t pos[] = {{-128,0,120}, {-128,64,120}, {-128,128,120}}, norm[] = {{0,0,1}, {0,0,1}, {0,0,1}};
    vec2_t uv[3] = {0}; short tris[] = {0,1,2};
    mdxGeoset_t geo = { .num_vertices = 3, .num_triangles = 3, .vertices = pos, .normals = norm, .texcoord = uv, .triangles = tris };
    mdxModel_t mdx = { .geosets = &geo, .bounds.box = { .min = {-128,0,0}, .max = {0,128,128} } };
    texture_t texture = {0}; texture_t *saved = texture_load_result;
    int (*read_file)(cstring_t, void **) = ri.FS_ReadFile;
    reset_registry(); R_SetMapAssetScope(NULL); tr.world = &map; cliff_model = &mdx;
    ri.FS_ReadFile = test_texture_read; texture_file = ""; texture_load_result = &texture;
    FOR_LOOP(pass, 2) {
        /* Pass 1 drops Osmb from the palette: high corners must keep their authored ground, never the abyss. */
        grounds[2] = pass ? MAKEFOURCC('O','d','t','x') : MAKEFOURCC('O','s','m','b');
        /* A two-level abyss cliff between row 1 (level 0) and row 2 (level 2), authored Odrt everywhere. */
        FOR_LOOP(y, span) FOR_LOOP(x, span)
            verts[x+y*span] = (war3mapVertex_t){ .level = y >= 2 ? 2 : 0, .cliff = 0, .ground = 0, .accurate_height = 8192 };
        maplayer_t *layer = R_BuildMapSegmentCliffs(&map, 0, 0, 0);
        T_NOT_NULL(layer);
        FOR_LOOP(y, span) FOR_LOOP(x, span)
            T_EQ(verts[x+y*span].ground, y == 1 ? 7 : y == 2 ? (pass ? 0 : 2) : 0);
        R_FinishCliffs(); R_FreeMapLayers(&layer);
        R_ResetCliffCache();
    }
    ri.FS_ReadFile = read_file; texture_load_result = saved; cliff_model = NULL; tr.world = NULL;
}

TEST(renderer_terrain, blight_preserves_cliff_corners) {
    war3mapVertex_t verts[25]; uint8_t cells[256];
    war3map_t map = { .width = 5, .height = 5, .vertices = verts };
    reset_registry(); tr.world = &map; memset(cells, 1, sizeof(cells));
    FOR_LOOP(y, 5) FOR_LOOP(x, 5)
        verts[x+y*5] = (war3mapVertex_t){ .level = x < 2 ? 4 : 5, .accurate_height = 8192 };
    viewDef_t view = { .terrain_mask = { .cells = cells, .width = 16, .height = 16, .cell_size = 32, .generation = 1 } };
    T_ASSERT(R_BlightTileCacheUpdate(&view));
    FOR_LOOP(y, 5) {
        T_EQ(blight_tiles.corners[1+y*5], 0); T_EQ(blight_tiles.corners[2+y*5], 0);
        T_EQ(blight_tiles.corners[3+y*5], 1);
    }
    /* A later network generation must preserve the boundary too. */
    view.terrain_mask.generation++; T_ASSERT(R_BlightTileCacheUpdate(&view));
    T_EQ(blight_tiles.corners[2+2*5], 0);
    R_ResetBlightCache(); tr.world = NULL;
}

TEST(renderer_terrain, ramp_footprints_cover_the_low_neighbour) {
    /* Levels use GetTileVertices' NE,NW,SE,SW order. Bounds are native MDX tile-space bounds. */
    static const struct { uint8_t level[4]; bool eastwest; vec2_t low; } cases[] = {
        { .level = {5,5,5,6}, .eastwest = true, .low = {1,0} }, /* (36,33) AALH -> (37,33). */
        { .level = {5,6,5,5}, .eastwest = true, .low = {1,0} }, /* (36,34) HLAA -> (37,34). */
        { .level = {5,6,5,6}, .eastwest = true, .low = {1,0} }, /* BALH/HLAB: rows 36,37,41,42. */
        { .level = {6,5,6,5}, .eastwest = true, .low = {-1,0} }, /* East-high, west-low. */
        { .level = {6,5,5,5}, .eastwest = true, .low = {-1,0} }, /* East-high tapered edge. */
        { .level = {5,5,6,6}, .low = {0,1} }, /* South-high, north-low. */
        { .level = {6,6,5,5}, .low = {0,-1} }, /* North-high, south-low. */
    };
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        war3mapVertex_t tile[4] = {0};
        box3_t box = { .min = {-TILE_SIZE,0,0}, .max = {0,TILE_SIZE,TILE_SIZE} };
        if (cases[i].eastwest) box.max.y *= 2;
        else box.min.x *= 2;
        FOR_LOOP(j, 4) tile[j].level = cases[i].level[j];
        vec2_t shift = R_CliffRampOffset(tile, &box);
        vec3_t a = Matrix4_multiply_vector3(&r_cliff_axes, &box.min);
        vec3_t b = Matrix4_multiply_vector3(&r_cliff_axes, &box.max);
        /* The mesh must cover this cliff cell plus exactly the low-side cell skipped by R_MakeTile. */
        T_FEQ((MIN(a.x, b.x) + shift.x) / TILE_SIZE, MIN(0, cases[i].low.x), 0.001f);
        T_FEQ((MAX(a.x, b.x) + shift.x) / TILE_SIZE, MAX(0, cases[i].low.x) + 1, 0.001f);
        T_FEQ((MIN(a.y, b.y) + shift.y) / TILE_SIZE, MIN(0, cases[i].low.y), 0.001f);
        T_FEQ((MAX(a.y, b.y) + shift.y) / TILE_SIZE, MAX(0, cases[i].low.y) + 1, 0.001f);
    }
}

/* The shadow and non-shadow builds share lighting; only the key's direct contribution is occluded.
   The descriptor always emits the receiver wiring and gates it behind GLSL `#ifdef USE_SHADOWMAPS`,
   so the raw source carries the same body in both builds. */
TEST(renderer_shader, shadow_receiver_contract) {
    test_shader_source(1, &sd_model, true, NULL);
    T_NOT_NULL(strstr(shader_src, "return lighting;")); /* clamp moved out of vertex_lighting */
#ifdef BZ_GLSL_120
    /* GLSL 120 uses varying for both stages; the old test incorrectly required 140+ in/out syntax. */
    T_NOT_NULL(strstr(shader_src, "varying vec3 v_shadowlight;"));
#else
    T_NOT_NULL(strstr(shader_src, "out vec3 v_shadowlight;"));
#endif
    T_NOT_NULL(strstr(shader_src, "v_shadowlight = vec3(0.0);"));
    T_NOT_NULL(strstr(shader_src, "contribution - u_lights[i][3].rgb * u_lights[i][3].a"));

    test_shader_source(1, &sd_model, false, NULL);
    T_NOT_NULL(strstr(shader_src, "light = min(light, vec3(1.0));")); /* clamp applied after occlusion */
#ifdef BZ_GLSL_120
    T_NOT_NULL(strstr(shader_src, "varying vec3 v_shadowlight;"));
#else
    T_NOT_NULL(strstr(shader_src, "in vec3 v_shadowlight;"));
#endif
    T_NOT_NULL(strstr(shader_src, "light -= v_shadowlight * (1.0 - shadow_visibility(u_shadowmap, v_shadow));"));
    T_NOT_NULL(strstr(shader_src, "textureSize(depths, 0)"));
}

/* -----------------------------------------------------------------------
 * shader_desc: UNIFORM/ATTRIB/SHARED macro expansion, R_BuildShaderDeclarations,
 * and R_LoadShaderDescInto for each supported GLSL dialect.
 * ----------------------------------------------------------------------- */

typedef struct sdTestState_s {
    mat4_t mvp;
    int texture;
    vec4_t color;
} sdTestState_t;


typedef struct sdTestProg_s { shaderProg_t prog; sdTestState_t state; } sdTestProg_t;



#define SHADER_TYPE sdTestState_t
static const shader_desc_t sd_test = {
    .Name = "test",
    .Uniforms = {
        UNIFORM(mvp,     UT_FLOAT_MAT4, PRECISION_HIGH),
        UNIFORM(texture, UT_SAMPLER_2D, PRECISION_LOW),
        UNIFORM(color,   UT_FLOAT_VEC4, PRECISION_LOW),
    },
    .Attributes = {
        ATTRIB(position, attrib_position, UT_FLOAT_VEC3),
        ATTRIB(texcoord, attrib_texcoord, UT_FLOAT_VEC2),
    },
    .Shared = {
        SHARED(texcoord, UT_FLOAT_VEC2),
    },
    .VertexBody =
        "vec4 vert() {\n"
        "  v_texcoord = a_texcoord;\n"
        "  return u_mvp * vec4(a_position, 1.0);\n"
        "}\n",
    .FragmentBody =
        "vec4 frag() {\n"
        "  return texture(u_texture, v_texcoord) * u_color;\n"
        "}\n",
};
#undef SHADER_TYPE

typedef struct { mat4_t fixed[2], counted[3]; uint32_t count; } sdArrayTestState_t;
#define SHADER_TYPE sdArrayTestState_t
static const shader_desc_t sd_array_test = { .Uniforms = {
    UNIFORM(fixed,   UT_FLOAT_MAT4, PRECISION_HIGH, 2),
    UNIFORM(counted, UT_FLOAT_MAT4, PRECISION_HIGH, 3, count),
} };
#undef SHADER_TYPE

/* UNIFORM(field) stores offsetof(SHADER_TYPE, field); attrib/shared names get a_/v_ prefix. */
TEST(renderer_shader_desc, macro_expansion_records_offsets_and_prefixed_names) {
    T_EQ(sd_test.Uniforms[0].offset, offsetof(sdTestState_t, mvp));
    T_EQ(sd_test.Uniforms[1].offset, offsetof(sdTestState_t, texture));
    T_EQ(sd_test.Uniforms[2].offset, offsetof(sdTestState_t, color));
    T_STREQ(sd_test.Uniforms[0].name, "u_mvp");
    T_STREQ(sd_test.Uniforms[1].name, "u_texture");
    T_STREQ(sd_test.Uniforms[2].name, "u_color");
    T_EQ(sd_array_test.Uniforms[0].count, 2u); T_ASSERT(!sd_array_test.Uniforms[0].counted);
    T_EQ(sd_array_test.Uniforms[1].count, 3u);
    T_EQ(sd_array_test.Uniforms[1].count_offset, offsetof(sdArrayTestState_t, count));
    T_ASSERT(sd_array_test.Uniforms[1].counted);
    T_STREQ(sd_test.Attributes[0].name, "a_position");
    T_STREQ(sd_test.Attributes[1].name, "a_texcoord");
    T_STREQ(sd_test.Shared[0].name, "v_texcoord");
    T_EQ(sd_test.Attributes[0].attrib, attrib_position);
    T_EQ(sd_test.Attributes[1].attrib, attrib_texcoord);
    T_NULL(sd_test.Uniforms[3].name);
    T_NULL(sd_test.Attributes[2].name);
    T_NULL(sd_test.Shared[1].name);
}

/* GLSL 120: attribute/varying keywords, no o_color declaration in FS. */
TEST(renderer_shader_desc, declarations_120_vertex_uses_attribute_and_varying) {
    char buf[1024];
    R_BuildShaderDeclarations(buf, sizeof(buf), &sd_test, true, GLSL_DIALECT_120);
    T_NOT_NULL(strstr(buf, "uniform mat4 u_mvp;\n"));
    T_NOT_NULL(strstr(buf, "uniform sampler2D u_texture;\n"));
    T_NOT_NULL(strstr(buf, "attribute vec3 a_position;\n"));
    T_NOT_NULL(strstr(buf, "attribute vec2 a_texcoord;\n"));
    T_NOT_NULL(strstr(buf, "varying vec2 v_texcoord;\n"));
    T_NULL(strstr(buf, " in "));
    T_NULL(strstr(buf, " out "));
    T_NULL(strstr(buf, "#define texture"));
}

TEST(renderer_shader_desc, declarations_120_fragment_aliases_texture) {
    char buf[1024];
    R_BuildShaderDeclarations(buf, sizeof(buf), &sd_test, false, GLSL_DIALECT_120);
    T_NOT_NULL(strstr(buf, "varying vec2 v_texcoord;\n"));
    T_NOT_NULL(strstr(buf, "#define texture texture2D\n"));
    T_NULL(strstr(buf, "out vec4 o_color"));
    T_NULL(strstr(buf, " in "));
}

/* GLSL 140: in/out keywords, o_color declared in FS. */
TEST(renderer_shader_desc, declarations_140_vertex_uses_in_out) {
    char buf[1024];
    R_BuildShaderDeclarations(buf, sizeof(buf), &sd_test, true, GLSL_DIALECT_140);
    T_NOT_NULL(strstr(buf, "uniform mat4 u_mvp;\n"));
    T_NOT_NULL(strstr(buf, "in vec3 a_position;\n"));
    T_NOT_NULL(strstr(buf, "in vec2 a_texcoord;\n"));
    T_NOT_NULL(strstr(buf, "out vec2 v_texcoord;\n"));
    T_NULL(strstr(buf, "attribute "));
    T_NULL(strstr(buf, "varying "));
}

TEST(renderer_shader_desc, declarations_140_fragment_declares_o_color) {
    char buf[1024];
    R_BuildShaderDeclarations(buf, sizeof(buf), &sd_test, false, GLSL_DIALECT_140);
    T_NOT_NULL(strstr(buf, "in vec2 v_texcoord;\n"));
    T_NOT_NULL(strstr(buf, "out vec4 o_color;\n"));
    T_NULL(strstr(buf, "attribute "));
    T_NULL(strstr(buf, "varying "));
    T_NULL(strstr(buf, "#define texture"));
}

/* GLSL 150 uses the same declaration keywords as 140; only the version line differs. */
TEST(renderer_shader_desc, declarations_150_identical_to_140) {
    char buf140[1024], buf150[1024];
    R_BuildShaderDeclarations(buf140, sizeof(buf140), &sd_test, true,  GLSL_DIALECT_140);
    R_BuildShaderDeclarations(buf150, sizeof(buf150), &sd_test, true,  GLSL_DIALECT_150);
    T_STREQ(buf140, buf150);
    R_BuildShaderDeclarations(buf140, sizeof(buf140), &sd_test, false, GLSL_DIALECT_140);
    R_BuildShaderDeclarations(buf150, sizeof(buf150), &sd_test, false, GLSL_DIALECT_150);
    T_STREQ(buf140, buf150);
}

/* GLES3 uses the same declaration keywords as 140; the precision prologue is in the version string. */
TEST(renderer_shader_desc, declarations_es3_identical_to_140) {
    char buf140[1024], bufES3[1024];
    R_BuildShaderDeclarations(buf140, sizeof(buf140), &sd_test, true, GLSL_DIALECT_140);
    R_BuildShaderDeclarations(bufES3, sizeof(bufES3), &sd_test, true, GLSL_DIALECT_ES3);
    T_STREQ(buf140, bufES3);
    R_BuildShaderDeclarations(buf140, sizeof(buf140), &sd_test, false, GLSL_DIALECT_140);
    R_BuildShaderDeclarations(bufES3, sizeof(bufES3), &sd_test, false, GLSL_DIALECT_ES3);
    T_STREQ(buf140, bufES3);
}

/* main() is generated: bodies define vert()/frag(), never gl_Position/o_color. */
TEST(renderer_shader_desc, main_vertex_assigns_gl_position) {
    char buf[128];
    FOR_LOOP(i, 4) {
        R_BuildShaderMain(buf, sizeof(buf), true, (glsl_dialect_t)i);
        T_STREQ(buf, "void main() { gl_Position = vert(); }\n");
    }
}

TEST(renderer_shader_desc, main_fragment_120_assigns_gl_fragcolor) {
    char buf[128];
    R_BuildShaderMain(buf, sizeof(buf), false, GLSL_DIALECT_120);
    T_STREQ(buf, "void main() { gl_FragColor = frag(); }\n");
}

TEST(renderer_shader_desc, main_fragment_140_assigns_o_color) {
    char buf[128];
    R_BuildShaderMain(buf, sizeof(buf), false, GLSL_DIALECT_140);
    T_STREQ(buf, "void main() { o_color = frag(); }\n");
    R_BuildShaderMain(buf, sizeof(buf), false, GLSL_DIALECT_150);
    T_STREQ(buf, "void main() { o_color = frag(); }\n");
    R_BuildShaderMain(buf, sizeof(buf), false, GLSL_DIALECT_ES3);
    T_STREQ(buf, "void main() { o_color = frag(); }\n");
}

/* Locations stay private to the program and loading preserves caller-owned non-sampler values. */
TEST(renderer_shader_desc, load_writes_locations_and_initializes_samplers) {
    sdTestProg_t shader = { .state.color = { 1, 2, 3, 4 } };
    reset_shader();
    R_LoadShader(&sd_test, NULL, &shader);
    T_EQ(shader.prog.progid, (GLuint)GL_LINK_STATUS);
    FOR_LOOP(i, 3) T_EQ(shader.prog.locs[i], 0);
    T_EQ(shader.state.texture, 0); T_EQ(shader.state.color.w, 4);
    T_EQ(shader_test.creates, 2); T_EQ(shader_test.links, 1); T_EQ(shader_test.deleted, 2);
    T_NOT_NULL(shader.prog.cache);
    R_DeleteShader(&shader.prog);
}

/* The program cache preserves complete typed state while unchanged draw fields issue no driver uploads.
   The first submission uploads every active field; subsequent submissions compare exact stored values. */
TEST(renderer_shader_desc, apply_uploads_only_changed_uniforms) {
    sdTestProg_t shader = { .state.color = { 1, 2, 3, 4 }, .state.mvp = { .v = { 1 } } };
    reset_shader(); R_LoadShader(&sd_test, NULL, &shader); memset(&upload, 0, sizeof(upload));
    int uses = shader_test.uses;
    R_ApplyShader(&shader); T_EQ(upload.calls, 3); T_EQ(shader_test.uses, uses + 1);
    R_ApplyShader(&shader); T_EQ(upload.calls, 3);
    shader.state.color.x = 5; R_ApplyShader(&shader); T_EQ(upload.calls, 4);
    shader.state.mvp.v[0] = 2; R_ApplyShader(&shader); T_EQ(upload.calls, 5);
    R_DeleteShader(&shader.prog);
}

/* Fixed-capacity GLSL arrays upload only the active CPU prefix named by their count field. */
TEST(renderer_shader_desc, counted_array_uses_runtime_upload_count) {
    typedef struct { mat4_t values[4]; uint32_t count; } testCountState_t;
    testCountState_t state = { .count = 2 };
    shader_desc_t desc = { .Name = "counted", .Uniforms = {{
        .name = "values", .type = UT_FLOAT_MAT4, .count = 4, .count_offset = offsetof(testCountState_t, count), .counted = true,
    }} };
    shaderProg_t prog = { .progid = 1, .desc = &desc, .locs = { 0 }, .state_size = sizeof(state) };
    memset(&upload, 0, sizeof(upload)); R_UploadShader(&prog, &state);
    T_EQ(upload.calls, 1); T_EQ(upload.count, 2);
}

/* The descriptor chooses upload shape; arrays stay blocks and bools are not read as GLint storage. */
TEST(renderer_shader_desc, upload_dispatches_values_arrays_and_inactive_inputs) {
    union { float f[32]; int i[32]; bool b; } state = { 0 };
    shader_desc_t desc = { .Name = "upload" };
    float scratch[64];
    shaderProg_t prog = { .progid = 1, .desc = &desc, .state_size = sizeof(state), .scratch = scratch };
    static const int widths[] = { 1, 2, 3, 4, 4, 0, 0, 0, 9, 9, 16, 0, 0, 0 };
    FOR_LOOP(type, UT_COUNT) {
        desc.Uniforms[0] = (shaderUniform_t){ .name = "value", .type = type };
        memset(&upload, 0, sizeof(upload));
        if (widths[type]) {
            FOR_LOOP(i, 32) state.f[i] = i + 1;
            desc.Uniforms[0].count = 2;
        } else if (type == UT_BOOL) state.b = true;
        else state.i[0] = state.i[1] = 7;
        R_UploadShader(&prog, &state);
        T_EQ(upload.calls, 1);
        if (widths[type]) {
            T_EQ(upload.width, widths[type]); T_EQ(upload.count, 2);
            T_EQ(upload.data[widths[type] * 2 - 1], widths[type] * 2);
        } else T_EQ(upload.integer, type == UT_BOOL ? 1 : 7);
    }
    desc.Uniforms[0] = (shaderUniform_t){ .name = "bool", .type = UT_BOOL };
    state.b = false; R_UploadShader(&prog, &state); T_EQ(upload.integer, 0);
    desc.Uniforms[0].type = UT_FLOAT_MAT3_TRANSPOSE;
    R_UploadShader(&prog, &state); T_EQ(upload.transpose, GL_FALSE);
    int calls = upload.calls; prog.locs[0] = -1;
    R_UploadShader(&prog, &state); T_EQ(upload.calls, calls);
}

TEST(renderer_shader_desc, sampler_order_and_program_release) {
    struct { shaderProg_t prog; int state[3]; } shader = { 0 };
    /* A linked descriptor requires shader bodies even when the test only inspects sampler setup. */
    shader_desc_t desc = { .Name = "samplers", .VertexBody = sd_test.VertexBody, .FragmentBody = sd_test.FragmentBody };
    reset_shader();
    FOR_LOOP(i, 3) desc.Uniforms[i] = (shaderUniform_t){ .offset = i * sizeof(int), .name = "sampler", .type = UT_SAMPLER_2D };
    R_LoadShader(&desc, NULL, &shader);
    FOR_LOOP(i, 3) T_EQ(shader.state[i], i);
    int deleted = deleted_programs;
    R_DeleteShader(&shader.prog); T_EQ(deleted_programs, deleted + 1);
    T_EQ(shader.prog.progid, 0); T_NULL(shader.prog.desc);
    R_DeleteShader(&shader.prog); T_EQ(deleted_programs, deleted + 1);
}

/* Packed array batches preserve their non-zero first vertex and skip empty ranges. */
TEST(renderer_buffer, array_range_uses_first_and_count) {
    buffer_t buffer = { .vao = 3, .vbo = 4 };
    drawRange_t draw = { .first = 17, .count = 12 };
    memset(&draw_test, 0, sizeof(draw_test));
    R_DrawBufferRange(&buffer, &draw);
    T_EQ(draw_test.calls, 1); T_EQ(draw_test.first, 17); T_EQ(draw_test.count, 12); T_EQ(draw_test.instances, 1);
    T_EQ(draw_test.stats_count, 12); T_EQ(draw_test.stats_instances, 1);
    draw.count = 0; R_DrawBufferRange(&buffer, &draw); T_EQ(draw_test.calls, 1);
}

/* Instanced packed batches use the same range and reject an empty instance stream. */
TEST(renderer_buffer, instanced_array_range_uses_first_count_and_instances) {
    buffer_t buffer = { .vbo = 4 };
    instanceBuffer_t instances = { .vbo = 5, .count = 9 };
    drawRange_t draw = { .first = 23, .count = 18 };
    memset(&draw_test, 0, sizeof(draw_test));
    R_DrawBufferRangeInstanced(&buffer, &draw, &instances);
    T_EQ(draw_test.calls, 1); T_EQ(draw_test.first, 23); T_EQ(draw_test.count, 18); T_EQ(draw_test.instances, 9);
    T_EQ(draw_test.stats_count, 18); T_EQ(draw_test.stats_instances, 9);
    instances.count = 0; R_DrawBufferRangeInstanced(&buffer, &draw, &instances); T_EQ(draw_test.calls, 1);
}

/* Capture backdrop UV generation before GPU submission, including mirrored repeat. */
static size2_t test_backdrop_size(texture_t const *tex) { (void)tex; return backdrop_size; }
static vertex_t *test_backdrop_quad(vertex_t *buf, rect_t const *rect, rect_t const *uv, color32_t color, float z) {
    (void)color; (void)z; backdrop_uv = *uv; backdrop_rect = *rect; return buf + 6;
}
static void test_backdrop_batch(texture_t const *tex, SHADERTYPE shader, BLEND_MODE blend, float glow, float radialShade, bool hasclip, rect_t const *clip, vertex_t const *verts, uint32_t count, bool repeat) {
    (void)tex; (void)shader; (void)blend; (void)glow; (void)radialShade; (void)hasclip; (void)clip; (void)verts;
    T_EQ(count, 6); backdrop_repeat = repeat; backdrop_calls++;
}
static void test_backdrop_batch_ex(drawImageBatchParams_t const *params) {
    T_NOT_NULL(params); T_EQ(params->vertexCount, 6);
    backdrop_repeat = params->repeat; params->opaque ? backdrop_opaque_calls++ : backdrop_calls++;
}
#define R_GetTextureSize test_backdrop_size
#define R_AddQuad test_backdrop_quad
#define R_DrawImageBatch test_backdrop_batch
#define R_DrawImageBatchEx test_backdrop_batch_ex
#include "renderer/r_backdrop.c"
#undef R_GetTextureSize
#undef R_AddQuad
#undef R_DrawImageBatch
#undef R_DrawImageBatchEx

/* Q2 Draw_Pic never drops alpha: WoW-style backdrops (only DRAW_TILE) and translucent tints must blend. */
TEST(renderer_backdrop, default_and_translucent_backgrounds_blend) {
    drawBackdrop_t draw = { .screen = {0, 0, .2f, .1f}, .bg.texture = (texture_t const *)1, .bg.color = COLOR32_WHITE };
    backdrop_calls = backdrop_opaque_calls = 0;
    R_DrawBackdrop(&draw);
    draw.flags = DRAW_TILE;
    R_DrawBackdrop(&draw);
    draw.flags = 0; draw.bg.color.a = 128;
    R_DrawBackdrop(&draw);
    T_EQ(backdrop_calls, 3); T_EQ(backdrop_opaque_calls, 0);
    /* A translucent tint keeps blending even when the FDF frame lacks BackdropBlendAll. */
    draw.flags = DRAW_BG_OPAQUE;
    R_DrawBackdrop(&draw);
    T_EQ(backdrop_calls, 4); T_EQ(backdrop_opaque_calls, 0);
}

/* WC3 FDF backdrops without BackdropBlendAll ignore texture alpha; DRAW_BG_OPAQUE is the only opt-in. */
TEST(renderer_backdrop, fdf_opaque_flag_selects_opaque_background_path) {
    drawBackdrop_t draw = { .screen = {0, 0, .2f, .1f}, .bg.texture = (texture_t const *)1, .bg.color = COLOR32_WHITE, .flags = DRAW_BG_OPAQUE | DRAW_TILE };
    backdrop_calls = backdrop_opaque_calls = 0;
    R_DrawBackdrop(&draw);
    T_EQ(backdrop_calls, 0); T_EQ(backdrop_opaque_calls, 1);
}

TEST(renderer_backdrop, mirrored_background_is_independent_of_tiling) {
    drawBackdrop_t draw = { .screen = {0, 0, .512f, .032f}, .bg.texture = (texture_t const *)1 };
    const struct { uint32_t flags; float x, w; bool repeat; } cases[] = {
        {0, 0, 1, false},
        {DRAW_MIRRORED, 1, -1, false},
        {DRAW_TILE, 0, 2, true},
        {DRAW_TILE | DRAW_MIRRORED, 2, -2, true},
    };
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        draw.flags = cases[i].flags;
        R_DrawBackdrop(&draw);
        T_FEQ(backdrop_uv.x, cases[i].x, 0.00001f);
        T_FEQ(backdrop_uv.w, cases[i].w, 0.00001f);
        T_EQ(backdrop_repeat, cases[i].repeat);
    }
}

/* Authored tile spans include the insets: a button interior displays one complete icon, not a cropped corner. */
TEST(renderer_backdrop, authored_tile_size_keeps_inset_icons_centered) {
    size2_t saved = backdrop_size;
    drawBackdrop_t draw = {
        .screen = {.1f, .2f, .032f, .032f}, .bg.texture = (texture_t const *)1,
        .backgroundSize = .032f, .insets = {.007f, .007f, .007f, .007f}, .flags = DRAW_TILE,
    };
    /* The stock 32px icon and a higher-resolution variant must produce identical UVs. */
    FOR_LOOP(i, 2) {
        backdrop_size = (size2_t){32 << i, 32 << i};
        R_DrawBackdrop(&draw);
        T_FEQ(backdrop_uv.w, 1, .00001f); T_FEQ(backdrop_uv.h, 1, .00001f);
        T_FEQ(backdrop_rect.x + backdrop_rect.w / 2, .116f, .00001f);
        T_FEQ(backdrop_rect.y + backdrop_rect.h / 2, .216f, .00001f);
        T_ASSERT(!backdrop_repeat);
    }
    /* Non-stock dimensions and unequal insets exercise the authored span rather than pixel-size guesses. */
    draw.backgroundSize = .05f;
    draw.insets = (typeof(draw.insets)){.002f, .004f, .006f, .008f};
    draw.screen.w = .09f; draw.screen.h = .03f;
    R_DrawBackdrop(&draw);
    T_FEQ(backdrop_uv.w, 2, .00001f); T_FEQ(backdrop_uv.h, .5f, .00001f);
    T_ASSERT(backdrop_repeat);
    draw.flags |= DRAW_MIRRORED;
    R_DrawBackdrop(&draw);
    T_FEQ(backdrop_uv.x, 2, .00001f); T_FEQ(backdrop_uv.w, -2, .00001f);
    T_FEQ(backdrop_uv.h, .5f, .00001f); T_ASSERT(backdrop_repeat);
    draw.flags = 0;
    R_DrawBackdrop(&draw);
    T_FEQ(backdrop_uv.w, 1, .00001f); T_FEQ(backdrop_uv.h, 1, .00001f);
    T_ASSERT(!backdrop_repeat);
    draw.flags = DRAW_TILE;
    draw.backgroundSize = .001f;
    backdrop_calls = 0;
    R_DrawBackdrop(&draw);
    T_EQ(backdrop_calls, 0);
    backdrop_size = saved;
}

TEST(renderer_shader, commandbutton_supports_generic_radial_shade) {
    T_NOT_NULL(strstr(sd_commandbutton.FragmentBody, "u_radialShade"));
    T_NOT_NULL(strstr(sd_commandbutton.FragmentBody, "atan(radial.x, -radial.y)"));
}

/* The campaign sun is an authored YZ quad on a root billboard bone. */
TEST(renderer_model, mdx_billboard_faces_actual_camera_and_preserves_pivot) {
    mdxNode_t node = { .node_id = 0, .parent_id = UINT32_MAX, .flags = MDLXNODE_Billboarded };
    vec3_t pivot = {13, 29, 41};
    mdxModel_t model = { .num_nodes = 1, .node_list = {&node}, .num_pivots = 1, .pivots = &pivot };
    mat4_t transform, view, proj;
    viewDef_t saved = tr.viewDef;
    vec3_t eyes[] = {{400, 700, 200}, {-600, 100, 350}, {200, -500, 80}};
    model.nodes[0] = &node;
    Matrix4_perspective(&proj, 43, 1.4f, 1, 5000);
    FOR_LOOP(i, 3) {
        vec3_t dir = Vector3_unm(&eyes[i]), up = {0, 0, 1};
        up = Vector3_rotateAroundAxis(&up, &dir, i * .27f);
        Matrix4_lookAt(&view, &eyes[i], &dir, &up);
        Matrix4_multiply(&proj, &view, &tr.viewDef.viewProjectionMatrix);
        Matrix4_identity(&transform);
        Matrix4_rotate(&transform, &(vec3_t){0, 0, i * 37.0f}, ROTATE_XYZ);
        float scale = 1 + i * .5f;
        Matrix4_scale(&transform, &(vec3_t){scale, scale, scale});
        MDLX_BindBoneMatrices(&model, &transform, 0, 0);
        mat4_t world;
        Matrix4_multiply(&transform, &node_matrices[0], &world);
        vec3_t normal = {world.v[0], world.v[1], world.v[2]};
        Vector3_normalize(&normal);
        vec3_t expected = eyes[i];
        Vector3_normalize(&expected);
        T_FEQ(Vector3_dot(&normal, &expected), 1, .0001f);
        vec3_t right = {world.v[4], world.v[5], world.v[6]}, camright = {view.v[0], view.v[4], view.v[8]};
        vec3_t top = {world.v[8], world.v[9], world.v[10]}, camup = {view.v[1], view.v[5], view.v[9]};
        Vector3_normalize(&right); Vector3_normalize(&top);
        T_FEQ(Vector3_dot(&right, &camright), 1, .0001f);
        T_FEQ(Vector3_dot(&top, &camup), 1, .0001f);
        vec3_t actual = Matrix4_multiply_vector3(&world, &pivot);
        vec3_t before = Matrix4_multiply_vector3(&transform, &pivot);
        T_FEQ(actual.x, before.x, .001f);
        T_FEQ(actual.y, before.y, .001f);
        T_FEQ(actual.z, before.z, .001f);
    }
    tr.viewDef = saved;
}

enum { mdx_perf_bench_nodes = 48, mdx_perf_bench_keys = 64,
       mdx_perf_bench_views = 48, mdx_perf_bench_binds_per_view = 64 };

typedef struct {
    mdxModel_t model;
    mdxNode_t nodes[mdx_perf_bench_nodes];
    mdxSequence_t sequence;
    void *track_storage[mdx_perf_bench_nodes * 2];
} mdxPoseBenchmark_t;

static mdxKeyTrack_t *mdx_benchmark_track(MODELKEYTRACKDATATYPE type, size_t value_size,
                                           uint32_t node, uint32_t track_index) {
    size_t const stride = sizeof(int32_t) + value_size;
    size_t const bytes = sizeof(mdxKeyTrack_t) + mdx_perf_bench_keys * stride;
    mdxKeyTrack_t *track = calloc(1, bytes);
    if (!track) return NULL;
    track->keyframeCount = mdx_perf_bench_keys;
    track->datatype = type;
    track->linetype = TRACK_LINEAR;
    track->globalSeqId = UINT32_MAX;
    FOR_LOOP(i, mdx_perf_bench_keys) {
        mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + i * stride);
        key->time = i * 32;
        if (type == TDATA_FLOAT3) {
            vec3_t const value = {
                (float)(node % 7) * 0.1f + i * 0.025f,
                (float)(node % 5) * 0.07f + i * 0.01f,
                (float)(track_index) * 0.03f,
            };
            memcpy(key->data, &value, sizeof(value));
        } else {
            float const angle = (i * 0.025f) + node * 0.01f;
            quaternion_t const value = { 0, 0, sinf(angle * 0.5f), cosf(angle * 0.5f) };
            memcpy(key->data, &value, sizeof(value));
        }
    }
    return track;
}

static bool mdx_pose_benchmark_init(mdxPoseBenchmark_t *bench) {
    memset(bench, 0, sizeof(*bench));
    bench->sequence.interval[0] = 0;
    bench->sequence.interval[1] = (mdx_perf_bench_keys - 1) * 32;
    bench->model.sequences = &bench->sequence;
    bench->model.num_sequences = 1;
    bench->model.num_nodes = 0;
    FOR_LOOP(i, mdx_perf_bench_nodes) {
        mdxNode_t *node = bench->nodes + i;
        node->node_id = i;
        node->parent_id = i ? (i - 1) / 2 : UINT32_MAX;
        node->translation = mdx_benchmark_track(TDATA_FLOAT3, sizeof(vec3_t), i, 0);
        bench->track_storage[i * 2] = node->translation;
        node->rotation = mdx_benchmark_track(TDATA_FLOAT4, sizeof(quaternion_t), i, 1);
        bench->track_storage[i * 2 + 1] = node->rotation;
        if (!node->translation || !node->rotation) return false;
        bench->model.nodes[i] = bench->model.node_list[i] = node;
        bench->model.num_nodes++;
    }
    return true;
}

static void mdx_pose_benchmark_destroy(mdxPoseBenchmark_t *bench) {
    FOR_LOOP(i, mdx_perf_bench_nodes * 2) free(bench->track_storage[i]);
}

static void mdx_pose_benchmark_views(mdxPoseBenchmark_t const *bench, bool interpolate,
                                    bool advance_across_keys) {
    mat4_t const identity = { .v = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1} };
    FOR_LOOP(view, mdx_perf_bench_views) {
        MDLX_ViewPoseBegin();
        FOR_LOOP(bind, mdx_perf_bench_binds_per_view) {
            uint32_t const frame = advance_across_keys
                ? (bind * 24) % ((mdx_perf_bench_keys - 1) * 32)
                : 700 + (bind % 4);
            MDLX_BindBoneMatrices(&bench->model, &identity, frame,
                                  interpolate ? frame - 1 : frame);
        }
        MDLX_ViewPoseEnd();
    }
}

TEST(renderer_perf, synthetic_mdx_pose_binding_workload) {
    mdxPoseBenchmark_t bench;
    bool const initialized = mdx_pose_benchmark_init(&bench);
    T_ASSERT(initialized);
    if (!initialized) {
        mdx_pose_benchmark_destroy(&bench);
        return;
    }

    /* One warmup exercises allocations/caches before the measured batches. */
    mdx_pose_benchmark_views(&bench, true, false);
    MDLX_TestResetKeyframeSearchStats();
    MDLX_TestResetPoseTrackSamples();
    T_BENCH("synthetic MDX pose (same frame, 48 nodes, 96 tracks, 64 keys)", 3,
            mdx_pose_benchmark_views(&bench, false, false));
    fprintf(stdout, "[BENCH DETAIL] MDX mode=same-frame binds=%u nodes_per_bind=%u track_samples=%u keyframe_bound_searches=%u forward_advances=%u span_hits=%u bracket_hits=%u views_per_batch=%u binds_per_view=%u\n",
            3u * mdx_perf_bench_views * mdx_perf_bench_binds_per_view,
            mdx_perf_bench_nodes, MDLX_TestPoseTrackSamples(),
            MDLX_TestKeyframeBoundSearches(), MDLX_TestKeyframeBracketAdvances(), MDLX_TestKeyframeSpanHits(),
            MDLX_TestKeyframeBracketHits(), mdx_perf_bench_views,
            mdx_perf_bench_binds_per_view);
    MDLX_TestResetKeyframeSearchStats();
    MDLX_TestResetPoseTrackSamples();
    T_BENCH("synthetic MDX pose (interpolated, 48 nodes, 96 tracks, 64 keys)", 3,
            mdx_pose_benchmark_views(&bench, true, false));
    fprintf(stdout, "[BENCH DETAIL] MDX mode=interpolated binds=%u nodes_per_bind=%u track_samples=%u keyframe_bound_searches=%u forward_advances=%u span_hits=%u bracket_hits=%u views_per_batch=%u binds_per_view=%u\n",
            3u * mdx_perf_bench_views * mdx_perf_bench_binds_per_view,
            mdx_perf_bench_nodes, MDLX_TestPoseTrackSamples(),
            MDLX_TestKeyframeBoundSearches(), MDLX_TestKeyframeBracketAdvances(), MDLX_TestKeyframeSpanHits(),
            MDLX_TestKeyframeBracketHits(), mdx_perf_bench_views,
            mdx_perf_bench_binds_per_view);
    MDLX_TestResetKeyframeSearchStats();
    MDLX_TestResetPoseTrackSamples();
    T_BENCH("synthetic MDX pose (advancing keys, 48 nodes, 96 tracks, 64 keys)", 3,
            mdx_pose_benchmark_views(&bench, false, true));
    fprintf(stdout, "[BENCH DETAIL] MDX mode=advancing-keys binds=%u nodes_per_bind=%u track_samples=%u keyframe_bound_searches=%u forward_advances=%u span_hits=%u bracket_hits=%u views_per_batch=%u binds_per_view=%u\n",
            3u * mdx_perf_bench_views * mdx_perf_bench_binds_per_view,
            mdx_perf_bench_nodes, MDLX_TestPoseTrackSamples(),
            MDLX_TestKeyframeBoundSearches(), MDLX_TestKeyframeBracketAdvances(), MDLX_TestKeyframeSpanHits(),
            MDLX_TestKeyframeBracketHits(), mdx_perf_bench_views,
            mdx_perf_bench_binds_per_view);
    mdx_pose_benchmark_destroy(&bench);
}

enum { mdx_capture_bench_max_nodes = 214, mdx_capture_bench_max_tracks = 287,
       mdx_capture_bench_keys_max = 64, mdx_capture_bench_views = 24,
       mdx_capture_bench_binds_per_view = 24 };

typedef struct {
    mdxModel_t model;
    mdxNode_t nodes[mdx_capture_bench_max_nodes];
    mdxSequence_t sequence;
    void *tracks[mdx_capture_bench_max_tracks];
    uint32_t track_count;
} mdxCapturedPoseBenchmark_t;

typedef struct {
    uint32_t nodes;
    uint32_t track_samples;
    uint32_t sampled_keys;
    char const *name;
} mdxCapturedPoseProfile_t;

/* Build linear animated tracks whose sample/key counts match the heavy model
 * profiles from the runtime capture. Hierarchy is synthetic because the
 * live diagnostic records node count, not authored parent topology. */
static bool mdx_captured_pose_benchmark_init(mdxCapturedPoseBenchmark_t *bench,
                                              mdxCapturedPoseProfile_t const *profile,
                                              bool deep_hierarchy) {
    uint32_t const track_count = profile->track_samples / 2;
    uint32_t const keys_per_track = profile->sampled_keys / 2;
    uint32_t const remainder = keys_per_track % track_count;
    uint32_t base_keys = keys_per_track / track_count;

    memset(bench, 0, sizeof(*bench));
    if (!profile->nodes || profile->nodes > mdx_capture_bench_max_nodes ||
        !track_count || track_count > mdx_capture_bench_max_tracks ||
        profile->track_samples % 2 || profile->sampled_keys % 2 ||
        base_keys > mdx_capture_bench_keys_max ||
        (remainder && base_keys + 1 > mdx_capture_bench_keys_max)) return false;
    bench->sequence.interval[0] = 0;
    bench->sequence.interval[1] = mdx_capture_bench_keys_max * 64;
    bench->model.sequences = &bench->sequence;
    bench->model.num_sequences = 1;
    bench->model.num_nodes = profile->nodes;
    bench->track_count = track_count;

    FOR_LOOP(i, profile->nodes) {
        mdxNode_t *node = bench->nodes + i;
        node->node_id = i;
        node->parent_id = i ? (deep_hierarchy ? i - 1 : (i - 1) / 2) : UINT32_MAX;
        bench->model.nodes[i] = node;
        bench->model.node_list[i] = node;
    }
    FOR_LOOP(i, track_count) {
        uint32_t const node_index = i < profile->nodes ? i : i - profile->nodes;
        uint32_t const channel = i < profile->nodes ? 0 : 1;
        uint32_t const key_count = base_keys + (i < remainder ? 1 : 0);
        MODELKEYTRACKDATATYPE const type = channel == 1 ? TDATA_FLOAT4 : TDATA_FLOAT3;
        size_t const value_size = channel == 1 ? sizeof(quaternion_t) : sizeof(vec3_t);
        size_t const stride = sizeof(int32_t) + value_size;
        size_t const bytes = sizeof(mdxKeyTrack_t) + key_count * stride;
        mdxKeyTrack_t *track = calloc(1, bytes);
        if (!track) return false;
        track->keyframeCount = key_count;
        track->datatype = type;
        track->linetype = TRACK_LINEAR;
        track->globalSeqId = UINT32_MAX;
        FOR_LOOP(key_index, key_count) {
            mdxKeyFrame_t *key = (mdxKeyFrame_t *)((uint8_t *)track->values + key_index * stride);
            key->time = key_index * 64;
            if (type == TDATA_FLOAT4) {
                float const angle = key_index * .025f + node_index * .01f;
                quaternion_t const value = {0, 0, sinf(angle * .5f), cosf(angle * .5f)};
                memcpy(key->data, &value, sizeof(value));
            } else {
                vec3_t const value = {node_index * .01f, key_index * .02f, channel * .1f};
                memcpy(key->data, &value, sizeof(value));
            }
        }
        bench->tracks[i] = track;
        mdxNode_t *node = bench->nodes + node_index;
        if (channel == 0) node->translation = track;
        else if (channel == 1) node->rotation = track;
        else node->scale = track;
    }
    return true;
}

static void mdx_captured_pose_benchmark_destroy(mdxCapturedPoseBenchmark_t *bench) {
    FOR_LOOP(i, bench->track_count) free(bench->tracks[i]);
}

static void mdx_captured_pose_benchmark_run(mdxCapturedPoseBenchmark_t const *bench) {
    mat4_t const identity = { .v = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1} };
    FOR_LOOP(view, mdx_capture_bench_views) {
        MDLX_ViewPoseBegin();
        FOR_LOOP(bind, mdx_capture_bench_binds_per_view) {
            uint32_t const frame = 512 + (bind * 100) % (mdx_capture_bench_keys_max * 64 - 612);
            MDLX_BindBoneMatrices(&bench->model, &identity, frame, frame - 100);
        }
        MDLX_ViewPoseEnd();
    }
}

TEST(renderer_perf, synthetic_mdx_pose_capture_profiles) {
    static mdxCapturedPoseProfile_t const profiles[] = {
        {129, 196, 7484, "129 nodes 196 samples 7484 keys"},
        {171, 396, 8362, "171 nodes 396 samples 8362 keys"},
        {213, 574, 16046, "213 nodes 574 samples 16046 keys"},
        {214, 488, 9448, "214 nodes 488 samples 9448 keys"},
    };
    FOR_LOOP(profile_index, 4) {
        mdxCapturedPoseBenchmark_t bench;
        bool const initialized = mdx_captured_pose_benchmark_init(&bench, profiles + profile_index,
                                                                  (profile_index & 1) != 0);
        T_ASSERT(initialized);
        if (!initialized) {
            mdx_captured_pose_benchmark_destroy(&bench);
            continue;
        }
        mdx_captured_pose_benchmark_run(&bench);
        MDLX_TestResetKeyframeSearchStats();
        MDLX_TestResetPoseTrackSamples();
        T_BENCH(profiles[profile_index].name, 3, mdx_captured_pose_benchmark_run(&bench));
        T_EQ(MDLX_TestPoseTrackSamples(), 3u * mdx_capture_bench_views *
             mdx_capture_bench_binds_per_view * profiles[profile_index].track_samples);
        fprintf(stdout, "[BENCH DETAIL] MDX mode=captured-profile profile=%s binds=%u nodes=%u expected_track_samples_per_bind=%u expected_sampled_keys_per_bind=%u measured_track_samples=%u keyframe_bound_searches=%u forward_advances=%u span_hits=%u bracket_hits=%u hierarchy=%s\n",
                profiles[profile_index].name,
                3u * mdx_capture_bench_views * mdx_capture_bench_binds_per_view,
                profiles[profile_index].nodes, profiles[profile_index].track_samples,
                profiles[profile_index].sampled_keys, MDLX_TestPoseTrackSamples(),
                MDLX_TestKeyframeBoundSearches(), MDLX_TestKeyframeBracketAdvances(),
                MDLX_TestKeyframeSpanHits(), MDLX_TestKeyframeBracketHits(),
                (profile_index & 1) ? "deep" : "balanced");
        mdx_captured_pose_benchmark_destroy(&bench);
    }
}

enum { mdx_capture_scene_models = 8, mdx_capture_scene_instances = 4,
       mdx_capture_scene_views = 24 };

static void mdx_captured_pose_scene_run(mdxCapturedPoseBenchmark_t models[mdx_capture_scene_models]) {
    mat4_t const identity = { .v = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1} };
    FOR_LOOP(view, mdx_capture_scene_views) {
        MDLX_ViewPoseBegin();
        FOR_LOOP(model_index, mdx_capture_scene_models) {
            FOR_LOOP(instance, mdx_capture_scene_instances) {
                uint32_t const frame = 900 + (view * 17 + instance * 3 + model_index) % 250;
                MDLX_BindBoneMatrices(&models[model_index].model, &identity, frame, frame - 1);
            }
        }
        MDLX_ViewPoseEnd();
    }
}

TEST(renderer_perf, synthetic_mdx_pose_capture_scene_cache) {
    static mdxCapturedPoseProfile_t const profiles[] = {
        {129, 196, 7484, "129 node profile"},
        {171, 396, 8362, "171 node profile"},
        {213, 574, 16046, "213 node profile"},
        {214, 488, 9448, "214 node profile"},
    };
    mdxCapturedPoseBenchmark_t models[mdx_capture_scene_models];
    uint32_t initialized = 0;
    FOR_LOOP(i, mdx_capture_scene_models) {
        if (!mdx_captured_pose_benchmark_init(models + i, profiles + (i % 4), false)) break;
        initialized++;
    }
    T_EQ(initialized, mdx_capture_scene_models);
    if (initialized != mdx_capture_scene_models) {
        FOR_LOOP(i, initialized) mdx_captured_pose_benchmark_destroy(models + i);
        return;
    }
    mdx_captured_pose_scene_run(models);
    MDLX_TestResetKeyframeSearchStats();
    MDLX_TestResetPoseTrackSamples();
    T_BENCH("captured MDX scene (8 models, 4 instances, 768 binds)", 3,
            mdx_captured_pose_scene_run(models));
    fprintf(stdout, "[BENCH DETAIL] MDX mode=captured-scene binds=%u models=%u instances_per_model=%u keyframe_bound_searches=%u forward_advances=%u span_hits=%u bracket_hits=%u\n",
            3u * mdx_capture_scene_views * mdx_capture_scene_models * mdx_capture_scene_instances,
            mdx_capture_scene_models, mdx_capture_scene_instances,
            MDLX_TestKeyframeBoundSearches(), MDLX_TestKeyframeBracketAdvances(),
            MDLX_TestKeyframeSpanHits(), MDLX_TestKeyframeBracketHits());
    FOR_LOOP(i, initialized) mdx_captured_pose_benchmark_destroy(models + i);
}
