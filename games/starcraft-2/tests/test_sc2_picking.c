#include "renderer/r_game.h"
#include "games/starcraft-2/renderer/m3/r_m3.h"
#include "shared/test.h"
#include "games/starcraft-2/common/sc2_coords.h"

/* A loose component-map directory is discoverable, but must never be read as a file. */
TEST(sc2_control, loose_component_map_directory_is_not_read_as_a_file) {
    cstring_t const path = "Maps/TerranTest.SC2Components";
    uint32_t size = UINT32_MAX;
    if (FS_FileExists(path)) {
        T_NULL(FS_ReadLooseFile(path, &size, 0));
        T_EQ(size, 0u);
    }
    char diskPath[MAX_PATHLEN];
    if (FS_ResolveLoosePath("Maps/TerranTest.SC2Components/MapInfo", diskPath, sizeof(diskPath))) {
        handle_t const data = FS_ReadLooseFile("Maps/TerranTest.SC2Components/MapInfo", &size, 0);
        T_NOT_NULL(data);
        T_ASSERT(size > 0);
        MemFree(data);
    }
}

/* The ray must follow model rotation/scale and return world-space distance for nearest-hit sorting. */
TEST(sc2_control, m3_picking) {
    m3Model_t m3 = { .boundings = { .min = {-1, -0.5f, 0}, .max = {1, 0.5f, 2} } };
    model_t model = { .modeltype = ID_43DM, .m3 = &m3 };
    renderEntity_t ent = { .model = &model, .origin = {10, 20, 8}, .scale = 2, .angle = 0 };
    line3_t ray = {{10, 21.5f, 20}, {10, 21.5f, 0}};
    float dist;
    box3_t box;
    T_ASSERT(R_GetEntityBounds(&ent, &box)); T_FEQ(box.max.z, 2, 0.001f);
    T_ASSERT(R_TraceModel(&ent, &ray, &dist)); T_FEQ(dist, 8, 0.001f);
    ray.a.x = ray.b.x = 11.5f;
    T_ASSERT(!R_TraceModel(&ent, &ray, &dist));
    ent.model = NULL;
    T_ASSERT(!R_GetEntityBounds(&ent, &box)); T_ASSERT(!R_TraceModel(&ent, &ray, &dist));
}

/* Exercise the SC2 executable's wire schema, including the radius consumed by its renderer. */
TEST(sc2_control, fractional_snapshot_geometry) {
    entityState_t from = {0}, to = { .number = 1, .model = 1, .origin = {35.275f, 23.625f, 8.125f},
        .radius = 0.375f, .renderfx = RF_SELECTED }, out = {0};
    FOR_LOOP(i, 2) {
        uint8_t buf[256];
        sizeBuf_t msg = { .data = buf, .maxsize = sizeof(buf) };
        uint32_t bits = 0;
        MSG_WriteDeltaEntity(&msg, &from, &to, true);
        int num = MSG_ReadEntityBits(&msg, &bits);
        MSG_ReadDeltaEntity(&msg, &out, num, bits);
        T_FEQ(out.origin.x, to.origin.x, 0.00001f);
        T_FEQ(out.origin.y, to.origin.y, 0.00001f);
        T_FEQ(out.origin.z, to.origin.z, 0.00001f);
        renderEntity_t ent = { .radius = out.radius };
        T_FEQ(R_SelectionRadius(&ent), 0.375f, 0.00001f);
        T_ASSERT(out.renderfx & RF_SELECTED);
        from = to; to.origin.x += 0.125f;
    }
}

/* HUD chrome and portraits are framed in native M3 axes. The world basis is a yaw. */
TEST(sc2_control, layout_models_keep_native_axes) {
    model_t model = { .modeltype = ID_43DM };
    renderEntity_t ent = { .model = &model, .scale = 1, .flags = RF_PORTRAIT_LIGHTING };
    mat4_t matrix;
    R_GetEntityMatrix(&ent, &matrix);
    vec3_t right = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, 1, 0, 0));
    vec3_t front = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, 0, -1, 0));
    vec3_t up = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, 0, 0, 1));
    T_FEQ(right.x, 1, 0.0001f); T_FEQ(right.y, 0, 0.0001f); T_FEQ(right.z, 0, 0.0001f);
    T_FEQ(front.x, 0, 0.0001f); T_FEQ(front.y, -1, 0.0001f); T_FEQ(front.z, 0, 0.0001f);
    T_FEQ(up.x, 0, 0.0001f); T_FEQ(up.y, 0, 0.0001f); T_FEQ(up.z, 1, 0.0001f);
}

/* A glue scene must use its camera bone and reject malformed camera records. */
TEST(sc2_control, menu_scene_uses_embedded_camera) {
    m3Camera_t camera = { .bone_index = 1, .fov.initValue = 0.8f,
        .near_clip.initValue = 0.1f, .far_clip.initValue = 50.0f };
    struct m3Header head = { .nRefs = 1 };
    struct ReferenceEntry entry = { .id = "_MAC", .nEntries = 1, .version = 3 };
    m3Bone_t bones[2] = { { .parent = -1 }, { .parent = 0 } };
    FOR_LOOP(i, 2) {
        bones[i].scale.initValue = (vec3_t){1, 1, 1};
        bones[i].rotation.initValue.w = 1;
    }
    bones[0].position.initValue = (vec3_t){4, 2, 0};
    bones[1].position.initValue = (vec3_t){0, 0, 5};
    m3Model_t m3 = { .head = &head, .refs = &entry, .buffer = &camera, .size = sizeof(camera),
        .bones = bones, .bonesNum = 2, .cameras.nEntries = 1 };
    model_t model = { .modeltype = ID_43DM, .m3 = &m3 };
    renderEntity_t entity = { .model = &model, .scale = 1, .flags = RF_PORTRAIT_LIGHTING };
    viewDef_t view = { .rdflags = RDF_USE_ENTITY_CAMERA | RDF_UI_SPRITE };
    T_ASSERT(R_ExtractEntityCamera(&entity, 1.5f, &view));
    vec3_t center = Matrix4_multiply_vector3(&view.viewProjectionMatrix, &MAKE(vec3_t, 4, 2, 0));
    T_FEQ(center.x, 0, 0.001f);
    T_FEQ(center.y, 0, 0.001f);
    bones[0].parent = 1;
    T_ASSERT(!R_ExtractEntityCamera(&entity, 1.5f, &view));
    bones[0].parent = -1;
    camera.near_clip.initValue = 100;
    T_ASSERT(!R_ExtractEntityCamera(&entity, 1.5f, &view));
    camera.near_clip.initValue = 0.1f;
    entry.offset = 1;
    T_ASSERT(!R_ExtractEntityCamera(&entity, 1.5f, &view));
}

/* M3's native -Y front must follow the snapshot's +X-based gameplay heading. */
TEST(sc2_control, model_front_follows_heading) {
    model_t model = { .modeltype = ID_43DM };
    FOR_LOOP(i, 4) {
        renderEntity_t ent = { .model = &model, .origin = {3, 5, 7}, .scale = 2, .angle = i * M_PI / 2 };
        mat4_t matrix;
        R_GetEntityMatrix(&ent, &matrix);
        vec3_t front = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, 0, -1, 0));
        vec3_t up = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, 0, 0, 1));
        T_FEQ(front.x, ent.origin.x + 2 * cosf(ent.angle), 0.0001f);
        T_FEQ(front.y, ent.origin.y + 2 * sinf(ent.angle), 0.0001f);
        T_FEQ(front.z, ent.origin.z, 0.0001f);
        T_FEQ(up.z, ent.origin.z + 2, 0.0001f);
    }
}

/* Native placed-object rotations, including asymmetric bridges, retain their old world geometry. */
TEST(sc2_control, authored_placement_and_camera_preserved) {
    m3Model_t m3 = { .boundings = { .min = {-2, -0.5f, 0}, .max = {1, 0.5f, 3}, .radius = 2 } };
    model_t model = { .modeltype = ID_43DM, .m3 = &m3 };
    FOR_LOOP(i, 12) {
        float raw = i * 0.37f;
        renderEntity_t ent = { .model = &model, .origin = {3, 5, 7}, .scale = 1.5f,
            .angle = SC2_PlacementHeading(raw) };
        mat4_t matrix, old;
        Matrix4_identity(&old); Matrix4_translate(&old, &ent.origin);
        Matrix4_rotate(&old, &MAKE(vec3_t, 0, 0, RAD2DEG(raw)), ROTATE_XYZ);
        Matrix4_scale(&old, &MAKE(vec3_t, 1.5f, 1.5f, 1.5f));
        R_GetEntityMatrix(&ent, &matrix);
        FOR_LOOP(k, 16) T_FEQ(matrix.v[k], old.v[k], 0.0001f);
        viewDef_t camera = {0};
        T_ASSERT(R_ExtractEntityCamera(&ent, 1.5f, &camera));
        vec3_t center = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, -0.5f, 0, 1.5f));
        vec3_t ndc = Matrix4_multiply_vector3(&camera.viewProjectionMatrix, &center);
        T_FEQ(ndc.x, 0, 0.001f); T_FEQ(ndc.y, 0, 0.001f);
    }
}

/* Include the snapshot codec: a non-periodic angle grid introduced a 0.299-degree placement bias. */
TEST(sc2_control, snapshot_preserves_authored_placement) {
    float angles[] = { 0, M_PI / 2, M_PI, 3 * M_PI / 2, -M_PI / 2, 2 * M_PI,
        0.8427f, 0.7963f, -0.8427f }; /* TRaynor01's two bridge placements. */
    model_t model = { .modeltype = ID_43DM };
    FOR_LOOP(i, sizeof(angles) / sizeof(angles[0])) {
        entityState_t zero = {0}, states[2] = {0};
        FOR_LOOP(j, 2) {
            entityState_t source = { .number = 1, .model = 1, .scale = 1.5f, .origin = {3, 5, 7},
                .angle = j ? SC2_PlacementHeading(angles[i]) : angles[i] };
            uint8_t bytes[256]; sizeBuf_t msg = { .data = bytes, .maxsize = sizeof(bytes) };
            uint32_t bits;
            MSG_WriteDeltaEntity(&msg, &zero, &source, true);
            int number = MSG_ReadEntityBits(&msg, &bits);
            MSG_ReadDeltaEntity(&msg, &states[j], number, bits);
        }
        renderEntity_t ent = { .model = &model, .origin = states[1].origin,
            .scale = states[1].scale, .angle = states[1].angle };
        mat4_t expected, actual;
        Matrix4_identity(&expected); Matrix4_translate(&expected, &states[0].origin);
        Matrix4_rotate(&expected, &MAKE(vec3_t, 0, 0, RAD2DEG(states[0].angle)), ROTATE_XYZ);
        Matrix4_scale(&expected, &MAKE(vec3_t, ent.scale, ent.scale, ent.scale));
        R_GetEntityMatrix(&ent, &actual);
        FOR_LOOP(k, 16) T_FEQ(actual.v[k], expected.v[k], 0.0001f);
    }
}

/* Use the live snapshot codec and client yaw interpolation before the common renderer boundary. */
extern float LerpRotation(float a, float b, float t);
TEST(sc2_control, snapshot_interpolation_preserves_facing) {
    model_t model = { .modeltype = ID_43DM };
    entityState_t zero = {0}, states[2] = {0};
    FOR_LOOP(i, 2) {
        entityState_t source = { .number = 1, .model = 1, .scale = 1,
            .angle = (float)DEG2RAD(i ? 10 : 350), .origin = { 3 + i, 5, 7 } };
        uint8_t bytes[512]; sizeBuf_t msg = { .data = bytes, .maxsize = sizeof(bytes) };
        uint32_t bits;
        MSG_WriteDeltaEntity(&msg, &zero, &source, true);
        int number = MSG_ReadEntityBits(&msg, &bits);
        MSG_ReadDeltaEntity(&msg, &states[i], number, bits);
    }
    renderEntity_t ent = { .model = &model, .scale = 1,
        .origin = Vector3_lerp(&states[0].origin, &states[1].origin, 0.5f),
        .angle = LerpRotation(states[0].angle, states[1].angle, 0.5f) };
    mat4_t matrix; R_GetEntityMatrix(&ent, &matrix);
    vec3_t front = Matrix4_multiply_vector3(&matrix, &MAKE(vec3_t, 0, -1, 0));
    T_FEQ(front.x, 4.5f, 0.01f); T_FEQ(front.y, 5, 0.01f); T_FEQ(front.z, 7, 0.0001f);
}
