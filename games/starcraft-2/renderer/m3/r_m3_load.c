#include "renderer/r_local.h"
#include "renderer/r_shader.h"
#include "renderer/r_emit.h"
#include "games/starcraft-2/common/sc2_map.h"
#include "r_m3.h"

#define M3_MAX_NODES 128

#define M3_FOR_EACH(TYPE, VAR, LIST) \
for (m3##TYPE##_t const *VAR = LIST; VAR && VAR < LIST + LIST##Num; VAR++)

#define M3_READ(buffer_t, VAR, VERSION) \
if ((buffer_t)->ent.version > VERSION || VERSION == 0) M3_Read(buffer_t, &VAR, sizeof(VAR));

#define READ_REFERENCE(TARGET, REF, TYPE) { \
    m3Reader_t reader##__LINE__ = M3_MakeSizeBuf(currentmodel, REF); \
    TARGET##Num = reader##__LINE__.valid ? MIN(REF.nEntries, reader##__LINE__.length / sizeof(m3##TYPE##_t)) : 0; \
    TARGET = TARGET##Num ? ri.MemAlloc(sizeof(m3##TYPE##_t) * (TARGET##Num + 1)) : NULL; \
    if (TARGET) memset(TARGET, 0, sizeof(m3##TYPE##_t) * (TARGET##Num + 1)); \
    FOR_LOOP(n, TARGET##Num) { \
        M3_Read##TYPE(currentmodel, &reader##__LINE__, &TARGET[n]); \
    } \
}

#define M3_REFR(buffer_t, TARGET, TYPE, VERSION) \
if ((buffer_t)->ent.version > VERSION) { \
    Reference ref; \
    M3_Read(buffer_t, &ref, sizeof(ref)); \
    READ_REFERENCE(TARGET, ref, TYPE); \
}

#define M3_READER(TYPE) \
void M3_Read##TYPE(m3Model_t *model, m3Reader_t *sb, m3##TYPE##_t *data)

#define M3_SEQUENCE_DATA(TYPE) \
M3_READER(TYPE##SequenceData) { \
    M3_REFR(sb, data->keys, Uint32, 0); \
    M3_READ(sb, data->flags, 0); \
    M3_READ(sb, data->biggestKey, 0); \
    M3_REFR(sb, data->values, TYPE, 0); \
}

static mat4_t bonemats[BZ_BONE_PALETTE_MAX];
static mat4_t tmp[M3_MAX_NODES];

typedef struct {
    m3ParticleV12_t const *emitter;
    texture_t const *texture;
    mat4_t transform;
    float gain;
} m3PointSource_t;

m3Model_t *currentmodel;

static struct {
    modelProg_t *shader;
    m3SequenceTimeline_t const *timeline;
    uint32_t time;
    uint32_t uDiffuseMap;
    uint32_t indexofs;
} m3 = { 0 };

typedef struct {
    struct ReferenceEntry ent;
    uint32_t readcount;
    uint32_t length;
    bool valid;
    void *data;
} m3Reader_t;

void
R_EvalKeyframeValue(void const *left,
                    void const *right,
                    float t,
                    MODELKEYTRACKDATATYPE datatype,
                    MODELKEYTRACKTYPE linetype,
                    handle_t out);

/* M3 diffuse uses the same shadow-casting authored key as SC2 terrain. */
static void M3_SetLighting(modelProg_t *shader, renderEntity_t const *entity) {
    sc2Map_t const *map = SC2_MapCurrent();
    sc2MapLighting_t const *src = map ? &map->lighting : NULL;
    /* Layout-camera chrome is a separate scene: the map's colorized ambient made the HUD nearly black. */
    bool const lit = src && src->enabled && !(tr.viewDef.rdflags & RDF_NOWORLDMODEL);
    bool const portrait = entity && (entity->flags & RF_PORTRAIT_LIGHTING);
    /* Portrait/HUD chrome: bright neutral ambient so chrome is visible regardless of map lighting.
       Mirrors WC3's RF_PORTRAIT_LIGHTING path: 0.58 ambient (no directional) / 0.22 (with lights). */
    vec3_t ambient = lit ? sc2_light_ambient(src)
                          : (portrait ? (vec3_t){ 0.58f, 0.58f, 0.58f }
                                      : sc2_light_ambient(NULL));
    modelLighting_t state = { .ambient = ambient, .count = SC2_DIFFUSE_LIGHTS };
    /* Fill/back are not extra unshadowed Lambert suns; they otherwise illuminate key-backfacing surfaces. */
    FOR_LOOP(i, SC2_DIFFUSE_LIGHTS) {
        sc2DirectionalLight_t const *light = lit ? &src->directional[i] : NULL;
        bool const enabled = light && light->enabled;
        if (enabled) {
            state.lights[i] = (rModelLight_t){
                .dir       = Vector3_unm(&light->direction),
                .color     = light->color,
                .intensity = light->color_multiplier,
                .type      = R_MODEL_LIGHT_DIRECT,
            };
        } else if (!lit && i == 0) {
            state.lights[i] = (rModelLight_t){
                .dir       = { 0.577f, 0.577f, 0.577f },
                .color     = { 1.0f, 0.90f, 0.80f },
                /* Portrait chrome: key at 0.62 matching WC3's portrait directional intensity. */
                .intensity = portrait ? 0.62f : 1.0f,
                .type      = R_MODEL_LIGHT_DIRECT,
            };
            if (portrait) state.ambient = (vec3_t){ 0.22f, 0.22f, 0.22f };
        } else {
            state.lights[i] = (rModelLight_t){
                .dir  = { 0.0f, 0.0f, 1.0f },
                .type = R_MODEL_LIGHT_DIRECT,
            };
        }
    }
    R_SetModelLighting(shader, &state);
}

void M3_Read(m3Reader_t *buffer, void *dest, uint32_t bytes) {
    if (!dest || bytes == 0) return;
    if (!buffer || !buffer->valid || !buffer->data ||
        buffer->readcount > buffer->length ||
        bytes > buffer->length - buffer->readcount) {
        memset(dest, 0, bytes);
        if (buffer) buffer->valid = false;
        return;
    }
    memcpy(dest, (uint8_t *)buffer->data + buffer->readcount, bytes);
    buffer->readcount += bytes;
}

m3Reader_t M3_MakeSizeBuf(m3Model_t const *model, Reference ref) {
    if (!model || !model->buffer || !model->refs || !model->head || !ref.nEntries ||
        ref.ref >= model->head->nRefs ||
        model->refs[ref.ref].offset >= model->size) {
        return (m3Reader_t){ 0 };
    }
    return (m3Reader_t) {
        .data = (uint8_t *)model->buffer + model->refs[ref.ref].offset,
        .readcount = 0,
        .length = model->size - model->refs[ref.ref].offset,
        .valid = true,
        .ent = model->refs[ref.ref],
    };
}

enum {
    kMaterialStandard = 1,
    kMaterialDisplacement,
    kMaterialComposite,
    kMaterialTerrain,
    kMaterialVolume,
    kMaterialUnknown1,
    kMaterialCreep,
    kMaterialVolumeNoise,
    kMaterialSplatTerrainBake,
    kMaterialUnknown2,
    kMaterialLensFlare,
};

M3_READER(Int16) { M3_Read(sb, data, sizeof(m3Int16_t)); }
M3_READER(Uint16) { M3_Read(sb, data, sizeof(m3Uint16_t)); }
M3_READER(Int32) { M3_Read(sb, data, sizeof(m3Int32_t)); }
M3_READER(Uint32) { M3_Read(sb, data, sizeof(m3Uint32_t)); }
M3_READER(Float32) { M3_Read(sb, data, sizeof(m3Float32_t)); }
M3_READER(Vector2) { M3_Read(sb, data, sizeof(m3Vector2_t)); }
M3_READER(Vector3) { M3_Read(sb, data, sizeof(m3Vector3_t)); }
M3_READER(Vector4) { M3_Read(sb, data, sizeof(m3Vector4_t)); }
M3_READER(Matrix4) { M3_Read(sb, data, sizeof(m3Matrix4_t)); }
M3_READER(Face) { M3_Read(sb, data, sizeof(m3Face_t)); }
M3_READER(Pixel) { M3_Read(sb, data, sizeof(m3Pixel_t)); }

M3_READER(Char) {
    M3_Read(sb, data, sizeof(m3Char_t));
    if (*data == '/')
        *data = '\\';
}

static uint32_t M3_VertexUVCount(uint32_t flags) {
    uint32_t count;

    if (flags & 0x100000) return 4;
    if (flags & 0x80000) count = 3;
    else if (flags & 0x40000) count = 2;
    else count = 1;

    if (flags & 0x40000000)
        count++;
    return MIN(count, 4);
}

static uint32_t M3_VertexDiskSize(uint32_t flags) {
    return 28 + M3_VertexUVCount(flags) * sizeof(int16_t) * 2 + ((flags & 0x200) ? sizeof(color32_t) : 0);
}

M3_READER(Vertex) {
    uint32_t uv_count = M3_VertexUVCount(model->vertexFlags);
    M3_READ(sb, data->pos, 0);
    M3_READ(sb, data->boneWeight, 0);
    M3_READ(sb, data->boneIndex, 0);
    M3_READ(sb, data->normal, 0);
    data->color = COLOR32_WHITE;
    if (model->vertexFlags & 0x200)
        M3_READ(sb, data->color, 0);
    FOR_LOOP(i, uv_count)
        M3_READ(sb, data->uv[i], 0);
    M3_READ(sb, data->tangent, 0);
}

static void M3_ReadVertexReference(m3Model_t *model, m3Reader_t *sb) {
    Reference ref;
    m3Reader_t reader;
    uint32_t stride = M3_VertexDiskSize(model->vertexFlags);
    uint32_t count;

    M3_Read(sb, &ref, sizeof(ref));
    reader = M3_MakeSizeBuf(model, ref);
    count = reader.valid && stride ? MIN(ref.nEntries / stride, reader.length / stride) : 0;
    model->verticesNum = count;
    model->vertices = count ? ri.MemAlloc(sizeof(m3Vertex_t) * (count + 1)) : NULL;
    if (model->vertices) memset(model->vertices, 0, sizeof(m3Vertex_t) * (count + 1));
    FOR_LOOP(n, count)
        M3_ReadVertex(model, &reader, &model->vertices[n]);
}

/* Decode only the camera requested by a UI sprite; unrelated M3 camera versions stay opaque. */
bool M3_GetCamera(m3Model_t const *model, uint32_t index, m3Camera_t *camera) {
    Reference ref;
    struct ReferenceEntry const *entry;
    uint32_t end, stride;
    uint8_t const *data;
    if (!model || !camera || !model->head || !model->refs) return false;
    ref = model->cameras;
    if (!ref.nEntries || index >= ref.nEntries || ref.ref >= model->head->nRefs) return false;
    entry = &model->refs[ref.ref];
    if (memcmp(entry->id, "_MAC", 4) || entry->version != 3 || entry->nEntries != ref.nEntries ||
        entry->offset >= model->size) return false;
    end = model->size;
    FOR_LOOP(i, model->head->nRefs) {
        uint32_t offset = model->refs[i].offset;
        if (offset > entry->offset && offset < end) end = offset;
    }
    if (end <= entry->offset || ref.nEntries > (end - entry->offset) / sizeof(m3Camera_t)) return false;
    if ((end - entry->offset) % ref.nEntries) return false;
    stride = (end - entry->offset) / ref.nEntries;
    if (stride < sizeof(m3Camera_t)) return false;
    data = (uint8_t const *)model->buffer + entry->offset;
    return M3_ParseCameraRecord(data + (size_t)index * stride, stride, entry->version, camera) &&
           camera->bone_index < model->bonesNum;
}

M3_READER(MaterialReference) {
    M3_READ(sb, data->materialType, 0);
    M3_READ(sb, data->materialIndex, 0);
}

M3_READER(CompositeMaterialSection) {
    M3_READ(sb, data->materialReferenceIndex, 0);
    M3_READ(sb, data->alphaFactor, 0);
}

M3_READER(CompositeMaterial) {
    M3_REFR(sb, data->name, Char, 0);
    M3_READ(sb, data->unknown, 0);
    M3_REFR(sb, data->sections, CompositeMaterialSection, 0);
}

M3_READER(Layer) {
    M3_READ(sb, data->unknown0, 0);
    M3_REFR(sb, data->imagePath, Char, 0);
    M3_READ(sb, data->color, 0);
    M3_READ(sb, data->flags, 0);
    M3_READ(sb, data->uvSource1, 0);
    M3_READ(sb, data->colorChannelSetting, 0);
    M3_READ(sb, data->brightMult, 0);
    M3_READ(sb, data->midtoneOffset, 0);
    M3_READ(sb, data->unknown1, 0);
    M3_READ(sb, data->noise, 23);
    M3_READ(sb, data->rttChannel, 0);
    M3_READ(sb, data->video, 0);
    M3_READ(sb, data->flipBook, 0);
    M3_READ(sb, data->uv, 0);
    M3_READ(sb, data->brightness, 0);
    M3_READ(sb, data->triPlanarOffset, 23);
    M3_READ(sb, data->triPlanarScale, 23);
    M3_READ(sb, data->unknown4, 0);
    M3_READ(sb, data->fresnel, 0);
    M3_READ(sb, data->fresnel2, 24);
    
    if (data->imagePath && *data->imagePath) {
        data->texture = R_LoadTexture(data->imagePath);
    }
}

M3_READER(Material) {
    M3_REFR(sb, data->name, Char, 0);
    M3_READ(sb, data->additionalFlags, 0);
    M3_READ(sb, data->flags, 0);
    M3_READ(sb, data->blendMode, 0);
    M3_READ(sb, data->priority, 0);
    M3_READ(sb, data->usedRTTChannels, 0);
    M3_READ(sb, data->specularity, 0);
    M3_READ(sb, data->depthBlendFalloff, 0);
    M3_READ(sb, data->cutoutThreshold, 0);
    M3_READ(sb, data->specMult, 0);
    M3_READ(sb, data->emisMult, 0);
    M3_REFR(sb, data->diffuseLayer, Layer, 0);
    M3_REFR(sb, data->decalLayer, Layer, 0);
    M3_REFR(sb, data->specularLayer, Layer, 0);
    M3_REFR(sb, data->glossLayer, Layer, 15);
    M3_REFR(sb, data->emissiveLayer, Layer, 0);
    M3_REFR(sb, data->emissive2Layer, Layer, 0);
    M3_REFR(sb, data->evioLayer, Layer, 0);
    M3_REFR(sb, data->evioMaskLayer, Layer, 0);
    M3_REFR(sb, data->alphaMaskLayer, Layer, 0);
    M3_REFR(sb, data->alphaMask2Layer, Layer, 0);
    M3_REFR(sb, data->normalLayer, Layer, 0);
    M3_REFR(sb, data->heightLayer, Layer, 0);
    M3_REFR(sb, data->lightMapLayer, Layer, 0);
    M3_REFR(sb, data->ambientOcclusionLayer, Layer, 0);
    M3_READ(sb, data->unknown4, 18);
    M3_READ(sb, data->unknown8, 0);
    M3_READ(sb, data->layerBlendType, 0);
    M3_READ(sb, data->emisBlendType, 0);
    M3_READ(sb, data->emisMode, 0);
    M3_READ(sb, data->specType, 0);
    M3_READ(sb, data->unknown9, 0);
    M3_READ(sb, data->unknown10, 0);
    M3_READ(sb, data->unknown11, 18);
}

M3_READER(Region) {
    M3_READ(sb, data->unknown0, 0);
    M3_READ(sb, data->unknown1, 0);
    M3_READ(sb, data->firstVertexIndex, 0);
    M3_READ(sb, data->verticesCount, 0);
    M3_READ(sb, data->firstTriangleIndex, 0);
    M3_READ(sb, data->triangleIndicesCount, 0);
    M3_READ(sb, data->bonesCount, 0);
    M3_READ(sb, data->firstBoneLookupIndex, 0);
    M3_READ(sb, data->boneLookupIndicesCount, 0);
    M3_READ(sb, data->unknown2, 0);
    M3_READ(sb, data->boneWeightPairsCount, 0);
    M3_READ(sb, data->unknown3, 0);
    M3_READ(sb, data->rootBoneIndex, 0);
    M3_READ(sb, data->unknown4, 3);
    M3_READ(sb, data->unknown5, 4);
}

M3_READER(Batch) {
    M3_READ(sb, data->unknown0, 0);
    M3_READ(sb, data->regionIndex, 0);
    M3_READ(sb, data->unknown1, 0);
    M3_READ(sb, data->materialReferenceIndex, 0);
    M3_READ(sb, data->unknown2, 0);
}

M3_READER(Divisions) {
    M3_REFR(sb, data->faces, Face, 0);
    M3_REFR(sb, data->regions, Region, 0);
    M3_REFR(sb, data->batches, Batch, 0);
    M3_READ(sb, data->MSEC, 0);
}

M3_READER(Sequence) {
    M3_READ(sb, data->unknown, 0);
    M3_REFR(sb, data->name, Char, 0);
    M3_READ(sb, data->interval, 0);
    M3_READ(sb, data->movementSpeed, 0);
    M3_READ(sb, data->flags, 0);
    M3_READ(sb, data->frequency, 0);
    M3_READ(sb, data->unk, 0);
    if (sb->ent.version < 2)
        M3_READ(sb, data->unk2, 0);
    M3_READ(sb, data->boundingSphere, 0);
    M3_READ(sb, data->d5, 0);
//    printf("  %s\n", data->name);
}

M3_READER(SequenceTimeline) {
    M3_REFR(sb, data->name, Char, 0);
    M3_READ(sb, data->runsConcurrent, 0);
    M3_READ(sb, data->priority, 0);
    M3_READ(sb, data->stsIndex, 0);
    M3_READ(sb, data->stsIndexCopy, 0);
    M3_REFR(sb, data->animIds, Uint32, 0);
    M3_REFR(sb, data->animRefs, Uint32, 0);
    M3_READ(sb, data->d3, 0);
    FOR_LOOP(i, 13) {
        M3_READ(sb, data->sd[i], 0);
    }
}

M3_READER(SequenceValidator) {
    M3_REFR(sb, data->animIds, Uint32, 0);
    M3_READ(sb, data->unk, 0);
}

M3_READER(SequenceGetter) {
    M3_REFR(sb, data->name, Char, 0);
    M3_REFR(sb, data->stcID, Uint32, 0);
}

M3_READER(Bone) {
    M3_READ(sb, data->unknown0, 0);
    M3_REFR(sb, data->name, Char, 0);
    M3_READ(sb, data->flags, 0);
    M3_READ(sb, data->parent, 0);
    M3_READ(sb, data->unknown1, 0);
    M3_READ(sb, data->position, 0);
    M3_READ(sb, data->rotation, 0);
    M3_READ(sb, data->scale, 0);
    M3_READ(sb, data->visibility, 0);
}

/* Converts M3 vertex data (int16_t UV ÷ 2048, ubyte normal ×2−1) to the unified
   float layout expected by the shared model shader. Uploads a VERTEX array so
   M3 uses the same VAO layout as MDX/M2. */
static int32_t M3_BatchPriority(m3Model_t const *model, m3Batch_t const *batch) {
    if (batch->materialReferenceIndex >= model->materialReferencesNum) return 0;
    m3MaterialReference_t const *ref = model->materialReferences + batch->materialReferenceIndex;
    if (ref->materialType != kMaterialStandard || ref->materialIndex >= model->materialStandardNum) return 0;
    return model->materialStandard[ref->materialIndex].priority;
}

/* Within a priority, preserve the order of the authored draw calls. */
static void M3_SortBatches(m3Model_t const *model, m3Divisions_t const *div) {
    for (uint32_t i = 1; i < div->batchesNum; ++i) {
        m3Batch_t batch = div->batches[i];
        int32_t priority = M3_BatchPriority(model, &batch);
        uint32_t j = i;
        while (j && M3_BatchPriority(model, div->batches + j - 1) > priority) {
            div->batches[j] = div->batches[j - 1];
            --j;
        }
        div->batches[j] = batch;
    }
}

void M3_MakeBuffer(m3Model_t *model) {
    /* Append the extra UV planes in their original signed fixed-point format.
     * The ordinary vertex layout stays usable by generated geometry. */
    unsigned uv_count = M3_VertexUVCount(model->vertexFlags);
    size_t bytes = model->verticesNum * (sizeof(vertex_t) + (uv_count - 1) * sizeof(int16_t[2]));
    vertex_t *verts = bytes ? ri.MemAlloc(bytes) : NULL;
    int16_t *extra = verts ? (int16_t *)(verts + model->verticesNum) : NULL;
    uint32_t elems = 0;

    FOR_LOOP(i, model->verticesNum) {
        m3Vertex_t const *src = &model->vertices[i];
        vertex_t *dst = &verts[i];
        dst->position = src->pos;
        dst->texcoord = (vec2_t){ src->uv[0][0] / 2048.0f, src->uv[0][1] / 2048.0f };
        for (unsigned j = 1; j < uv_count; ++j)
            memcpy(extra + 2 * ((j - 1) * model->verticesNum + i), src->uv[j], sizeof(src->uv[j]));
        dst->normal = (vec3_t){
            src->normal[0] / 127.5f - 1.0f,
            src->normal[1] / 127.5f - 1.0f,
            src->normal[2] / 127.5f - 1.0f,
        };
        dst->color = src->color;
        memcpy(dst->skin, src->boneIndex, 4);
        memcpy(dst->boneWeight, src->boneWeight, 4);
    }

    M3_FOR_EACH(Divisions, div, model->divisions) {
        M3_SortBatches(model, div);
        elems += div->facesNum;
    }
    uint16_t *indices = elems ? ri.MemAlloc(elems * sizeof(*indices)) : NULL;
    m3_pack_division_faces(model->divisions, model->divisionsNum, indices);
    model->renbuf = R_MakeVertexArrayObject(NULL, 0);
    R_Call(glBufferData, GL_ARRAY_BUFFER, bytes, verts, GL_STATIC_DRAW);
    R_Call(glBindVertexArray, model->renbuf->vao);
    R_Call(glGenBuffers, 1, &model->renbuf->ibo);
    R_Call(glBindBuffer, GL_ELEMENT_ARRAY_BUFFER, model->renbuf->ibo);
    R_Call(glBufferData, GL_ELEMENT_ARRAY_BUFFER, elems * sizeof(*indices), indices, GL_STATIC_DRAW);
    ri.MemFree(indices);
    ri.MemFree(verts);
}

void M3_InitMODL(m3Model_t *model, m3Reader_t sb) {
    M3_REFR(&sb, model->modelName, Char, 0);
    M3_READ(&sb, model->flags, 0);
    M3_REFR(&sb, model->sequences, Sequence, 0);
    M3_REFR(&sb, model->stc, SequenceTimeline, 0);
    M3_REFR(&sb, model->stg, SequenceGetter, 0);
    M3_READ(&sb, model->unknown0, 0);
    M3_REFR(&sb, model->sts, SequenceValidator, 0);
    M3_REFR(&sb, model->bones, Bone, 0);
    M3_READ(&sb, model->numberOfBonesToCheckForSkin, 0);
    M3_READ(&sb, model->vertexFlags, 0);
    M3_ReadVertexReference(model, &sb);
    M3_REFR(&sb, model->divisions, Divisions, 0);
    M3_REFR(&sb, model->boneLookup, Uint16, 0);
    M3_READ(&sb, model->boundings, 0);
    M3_READ(&sb, model->unknown4, 0);
    M3_READ(&sb, model->attachmentPoints, 0);
    M3_READ(&sb, model->attachmentPointAddons, 0);
    M3_READ(&sb, model->lights, 0);
    M3_READ(&sb, model->shbxData, 0);
    M3_READ(&sb, model->cameras, 0);
    M3_READ(&sb, model->unknown21, 0);
    // Materials
    M3_REFR(&sb, model->materialReferences, MaterialReference, 0);
    M3_REFR(&sb, model->materialStandard, Material, 0);
    M3_READ(&sb, model->materialDisplacement, 0);
    M3_REFR(&sb, model->materialComposite, CompositeMaterial, 0);
    M3_READ(&sb, model->materialTerrain, 0);
    M3_READ(&sb, model->materialVolume, 0);
    M3_READ(&sb, model->materialUnknown1, 0);
    M3_READ(&sb, model->materialCreep, 0);
    M3_READ(&sb, model->materialVolumeNoise, 24);
    M3_READ(&sb, model->materialSplatTerrainBake, 25);
    M3_READ(&sb, model->materialUnknown2, 27);
    M3_READ(&sb, model->materialLensFlare, 28);
    // Particles
    M3_READ(&sb, model->particleEmitters, 0);
    M3_READ(&sb, model->particleEmitterCopies, 0);
    M3_READ(&sb, model->ribbonEmitters, 0);
    M3_READ(&sb, model->projections, 0);
    M3_READ(&sb, model->forces, 0);
    M3_READ(&sb, model->warps, 0);
    M3_READ(&sb, model->unknown22, 0);
    M3_READ(&sb, model->rigidBodies, 0);
    M3_READ(&sb, model->unknown23, 0);
    M3_READ(&sb, model->physicsJoints, 0);
    M3_READ(&sb, model->clothBehavior, 27)
    M3_READ(&sb, model->unknown24, 0);
    M3_READ(&sb, model->ikjtData, 0);
    M3_READ(&sb, model->unknown25, 0);
    M3_READ(&sb, model->unknown26, 24);
    M3_READ(&sb, model->partsOfTurrentBehaviors, 0);
    M3_READ(&sb, model->turrentBehaviors, 0);
    M3_REFR(&sb, model->absoluteInverseBoneRestPositions, Matrix4, 0);
    M3_READ(&sb, model->tightHitTest, 0);
    M3_READ(&sb, model->fuzzyHitTestObjects, 0);
    M3_READ(&sb, model->attachmentVolumes, 0);
    M3_READ(&sb, model->attachmentVolumesAddon0, 0);
    M3_READ(&sb, model->attachmentVolumesAddon1, 0);
    M3_READ(&sb, model->billboardBehaviors, 0);
    M3_READ(&sb, model->tmdData, 0);
    M3_READ(&sb, model->unknown27, 0);
    M3_READ(&sb, model->unknown28, 0);

    M3_MakeBuffer(model);
}

m3Uint32_t M3_FindAnimRef(m3SequenceTimeline_t const *timeline, m3Uint32_t animID) {
    if (!timeline)
        return 0;
    M3_FOR_EACH(Uint32, it, timeline->animIds) {
        if (animID == *it) {
            return timeline->animRefs[it - timeline->animIds];
        }
    }
    return 0;
}

uint32_t M3_FindKeyAtTime(m3Uint32_t const *keys, uint32_t numkeys, uint32_t time, float *t) {
    if (numkeys == 0 || *keys > time)
        return 0;
    FOR_LOOP(b, numkeys) {
        if (keys[b] > time) {
            uint32_t a = b - 1;
            *t = (float)(time - keys[a]) / (float)(keys[b] - keys[a]);
            return b;
        }
    }
    *t = 1;
    return numkeys - 1;
}

#define M3_GET_POINTER(model_t, REF, TYPE) ((m3##TYPE##_t const *)M3_MakeSizeBuf(model_t, REF).data)

#define M3_EVAL(TYPE) R_EvalKeyframeValue(values+key-1, values+key, t, TYPE, TRACK_LINEAR, &output)
#define M3_GET_ANIM_VALUE(ANIMREF, EVAL) \
M3_Get##ANIMREF##AnimValue(m3Model_t const *model, \
                           m3SequenceTimeline_t const *timeline, \
                           m3##ANIMREF##AnimRef_t const *animref, \
                           uint32_t time) { \
    if (!model || !timeline || !animref) return animref ? animref->initValue : (m3##ANIMREF##_t){ 0 }; \
    m3Uint32_t const anim = M3_FindAnimRef(timeline, animref->animId); \
    if (anim == 0) return animref->initValue; \
    uint32_t const sdref = anim >> 16; \
    uint32_t const sdindex = anim & 0xffff; \
    if (sdref >= 13 || sdindex >= timeline->sd[sdref].nEntries) return animref->initValue; \
    m3SequenceData_t const *sdbase = M3_GET_POINTER(model, timeline->sd[sdref], SequenceData); \
    if (!sdbase) return animref->initValue; \
    m3SequenceData_t const *sd = sdbase + sdindex; \
    m3##ANIMREF##_t output = animref->initValue; \
    m3Float32_t t = 0.f; \
    m3Uint32_t const *keys = M3_GET_POINTER(model, sd->keys, Uint32); \
    if (!keys) return animref->initValue; \
    uint32_t key = M3_FindKeyAtTime(keys, sd->keys.nEntries, time, &t); \
    if (key > 0) { \
        m3##ANIMREF##_t const *values = M3_GET_POINTER(model, sd->values, ANIMREF); \
        if (!values || key >= sd->values.nEntries) return animref->initValue; \
        EVAL; \
        return output; \
    } else { \
        return animref->initValue; \
    } \
}

uint32_t M3_GET_ANIM_VALUE(Uint32, M3_EVAL(TDATA_INT1));
float M3_GET_ANIM_VALUE(Float32, M3_EVAL(TDATA_FLOAT1));
static vec2_t M3_GET_ANIM_VALUE(Vector2, output = Vector2_lerp(values + key - 1, values + key, t));
vec3_t M3_GET_ANIM_VALUE(Vector3, M3_EVAL(TDATA_FLOAT3));
vec4_t M3_GET_ANIM_VALUE(Vector4, M3_EVAL(TDATA_FLOAT4));
#undef M3_EVAL
#undef M3_GET_ANIM_VALUE

static bool M3_MaterialIsBlended(m3Material_t const *material) {
    return material && material->blendMode != 0;
}

static bool M3_MaterialHasAlphaMask(m3Material_t const *material) {
    return material &&
        material->alphaMaskLayer &&
        material->alphaMaskLayer->texture;
}

static float M3_MaterialAlphaCutoff(m3Material_t const *material) {
    if (!material) {
        return 1.0f;
    }
    if (material->cutoutThreshold > 0) {
        return (float)material->cutoutThreshold / 255.0f;
    }
    if (!M3_MaterialIsBlended(material) && M3_MaterialHasAlphaMask(material)) {
        return 0.5f;
    }
    return -1.0f;
}

static vec4_t M3_LayerColor(m3Model_t const *model, m3Layer_t const *layer, float gain, float alpha) {
    color32_t color = layer->color.initValue;
    if (!color.r && !color.g && !color.b && !color.a)
        color = COLOR32_WHITE;
    float brightness = layer->brightMult.animFlags
        ? M3_GetFloat32AnimValue(model, m3.timeline, &layer->brightMult, m3.time)
        : layer->brightMult.initValue;
    float scale = gain * brightness * layer->brightness.initValue / 255.0f;
    return (vec4_t){ color.r * scale, color.g * scale, color.b * scale, color.a / 255.0f * alpha };
}

static mat3_t M3_LayerUV(m3Model_t const *model, m3Layer_t const *layer, unsigned attrib) {
    unsigned index = M3_MeshUVIndex(layer->uvSource1);
    vec2_t scale = layer->uv.Tiling.initValue;
    if (index && model->verticesNum && index < M3_VertexUVCount(model->vertexFlags)) {
        uintptr_t start = model->verticesNum * (sizeof(vertex_t) + (index - 1) * sizeof(int16_t[2]));
        if (attrib) { R_Call(glVertexAttribPointer, attrib, 2, GL_SHORT, GL_FALSE, 0, (void *)start); }
        scale.x /= 2048;
        scale.y /= 2048;
    } else if (attrib) {
        R_Call(glVertexAttribPointer, attrib, 2, GL_FLOAT, GL_FALSE, sizeof(vertex_t), (void *)offsetof(vertex_t, texcoord));
    }
    vec2_t offset = layer->uv.Offset.animFlags
        ? M3_GetVector2AnimValue(model, m3.timeline, &layer->uv.Offset, m3.time)
        : layer->uv.Offset.initValue;
    return M3_LayerUVMatrix(scale, layer->uv.Angle.initValue.z, offset);
}

static vec3_t M3_LayerFresnel(m3Layer_t const *layer) {
    float base = layer->fresnel.Min, range = layer->fresnel.MaxOffset;
    switch (layer->fresnel.Type) {
        case 1: return (vec3_t){ layer->fresnel.Exponent, base, range };
        case 2: return (vec3_t){ layer->fresnel.Exponent, base + range, -range };
        default: return (vec3_t){0};
    }
}

static void M3_SetOpacityMap(m3Model_t const *model, m3Layer_t const *layer) {
    /* LAYR channel modes RGB, RGBA, alpha, red, green, blue.
     * The mask has its own UV animation, even if it shares a DDS with diffuse. */
    static uint8_t const channels[] = {1, 4, 4, 1, 2, 3};
    modelState_t *state = &m3.shader->state;
    state->opacityParams = (vec4_t){0};
    if (!layer || !layer->texture || layer->colorChannelSetting >= sizeof(channels)) return;
    texture_t const *texture = layer->texture;
    float gain = M3_GetFloat32AnimValue(model, m3.timeline, &layer->brightMult, m3.time);
    state->opacityParams = (vec4_t){
        channels[layer->colorChannelSetting], layer->flags & 0x10 ? -gain : gain,
        layer->flags & 4 ? 0 : 0.5f / texture->width,
        layer->flags & 8 ? 0 : 0.5f / texture->height,
    };
    state->opacityUV = M3_LayerUV(model, layer, attrib_maskUV);
    R_BindTexture(texture, state->opacityMap);
}

/* The specular layer shares the diffuse vertex stream, with its own
 * tiling and animation. Only the cutscene key supplies specular light. */
static void M3_SetSpecular(m3Model_t const *model, m3Material_t const *material, m3Layer_t const *diffuse) {
    static uint8_t const channels[] = {0, 0, 4, 1, 2, 3};
    modelState_t *state = &m3.shader->state;
    environLight_t const *key = &tr.viewDef.entityLight;
    m3Layer_t const *layer = material->specularLayer;
    state->specularPower = 0;
    if (state->unshaded || tr.render_phase == RENDER_PHASE_LIGHTS || !key->valid ||
        (!key->specular.x && !key->specular.y && !key->specular.z) ||
        !layer || !layer->texture || layer->colorChannelSetting >= sizeof(channels) ||
        layer->uvSource1 != diffuse->uvSource1 || material->specularity <= 0 || !material->specMult) return;
    vec4_t tint = M3_LayerColor(model, layer, material->specMult, 1);
    state->specularPower = material->specularity;
    state->specularColor = (vec4_t){ key->specular.x * tint.x, key->specular.y * tint.y,
                                    key->specular.z * tint.z, channels[layer->colorChannelSetting] };
    state->specularUV = M3_LayerUV(model, layer, 0);
    R_BindTexture(layer->texture, state->specularMap);
    R_ActiveTexture(GL_TEXTURE0);
}

static bool M3_SetMaterialBlendMode(m3Material_t const *material) {
    /* M3 stores alpha cutout separately from blend mode. Its first
     * transparent mode is 1, so it cannot be cast to the engine enum. */
    static const struct { GLenum src, dst; } modes[] = {
        { GL_ONE, GL_ZERO }, { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA },
        { GL_ONE, GL_ONE }, { GL_SRC_ALPHA, GL_ONE },
        { GL_DST_COLOR, GL_ZERO }, { GL_DST_COLOR, GL_SRC_COLOR },
    };
    uint32_t mode = material ? material->blendMode : 0;
    R_SetAlphaKeyState(false);
    if (mode >= sizeof(modes) / sizeof(*modes)) return false;
    if (mode && tr.render_phase == RENDER_PHASE_LIGHTS) return false;
    if (mode) { R_Call(glEnable, GL_BLEND); }
    else { R_Call(glDisable, GL_BLEND); }
    R_Call(glBlendFunc, modes[mode].src, modes[mode].dst);
    R_Call(glDepthMask, mode ? GL_FALSE : GL_TRUE);
    return true;
}

m3Model_t *R_LoadModelM3(void *data, uint32_t size) {
    m3Model_t *model = ri.MemAlloc(sizeof(m3Model_t));
    if (!model)
        return NULL;
    memset(model, 0, sizeof(*model));
    model->turret_bone = -1;
    if (!data || size < sizeof(struct m3Header)) {
        return model;
    }
    model->buffer = malloc(size);
    if (!model->buffer) {
        return model;
    }
    model->size = size;
    memcpy(model->buffer, data, size);
    model->head = model->buffer;
    if (*(uint32_t const *)model->head->id != ID_43DM ||
        model->head->ofsRefs >= model->size ||
        model->head->nRefs > (model->size - model->head->ofsRefs) / sizeof(struct ReferenceEntry) ||
        model->head->MODL.ref >= model->head->nRefs) {
        fprintf(stderr, "R_LoadModelM3: invalid header\n");
        return model;
    }
    model->refs = (struct ReferenceEntry *)((uint8_t *)model->buffer + model->head->ofsRefs);
    model->type = model->refs[model->head->MODL.ref].version;
    currentmodel = model;
    M3_InitMODL(model, M3_MakeSizeBuf(model, model->head->MODL));
    model->turret_bone = M3_FindTurretBone(model);
    return model;
}

/* Additive emissive/glow layer, drawn inline right after the material's diffuse
   layer.  Mirrors Quake 3's glow stage (GLS_SRCBLEND_ONE|GLS_DSTBLEND_ONE): the
   diffuse stage already wrote depth, so this only reads it — no separate scene
   pass and no second bone-palette rebuild. */
static void M3_DrawEmissiveLayer(m3Model_t const *model, m3Region_t const *region, m3Material_t const *material, float alpha) {
    m3Layer_t const *emissive = material->emissiveLayer;
    if (!emissive || !emissive->texture)
        return;
    vec4_t tint = M3_LayerColor(model, emissive, material->emisMult * alpha, 1);
    if (!tint.x && !tint.y && !tint.z) return;
    bool prev_unshaded = m3.shader->state.unshaded;
    R_Call(glEnable, GL_BLEND);
    R_Call(glBlendFunc, M3_MaterialHasAlphaMask(material) || material->blendMode == 3 ? GL_SRC_ALPHA : GL_ONE, GL_ONE);
    R_Call(glDepthMask, GL_FALSE);
    m3.shader->state.unshaded = 1;
    m3.shader->state.alphaKey = 0;
    m3.shader->state.specularPower = 0;
    m3.shader->state.fresnel = M3_LayerFresnel(emissive);
    m3.shader->state.geosetColor = tint;
    m3.shader->state.uvMatrix = M3_LayerUV(model, emissive, attrib_texcoord);
    m3.shader->state.firstBoneLookupIndex = (float)region->firstBoneLookupIndex;
    R_ActiveTexture(GL_TEXTURE0);
    R_BindGLTexture(GL_TEXTURE_2D, emissive->texture->texid);
#ifndef __linux__
    R_StatsDraw(GL_TRIANGLES, region->triangleIndicesCount, 1);
    R_ApplyShader(m3.shader);
    R_Call(glDrawElementsBaseVertex, GL_TRIANGLES, region->triangleIndicesCount, GL_UNSIGNED_SHORT,
           (handle_t)(uintptr_t)(m3.indexofs + sizeof(uint16_t) * region->firstTriangleIndex), region->firstVertexIndex);
#endif
    m3.shader->state.unshaded = prev_unshaded;
    m3.shader->state.fresnel = (vec3_t){0};
}

static void M3_DrawRegionMaterial(m3Model_t const *model, m3Region_t const *region, m3Material_t const *material, float alpha) {
#ifndef __linux__
    uint32_t const num_indices = region->triangleIndicesCount;
    uint32_t const first_vertex = region->firstVertexIndex;
    handle_t const indices = (handle_t)(uintptr_t)(m3.indexofs + sizeof(uint16_t) * region->firstTriangleIndex);
#endif

    if (!M3_SetMaterialBlendMode(material)) {
        return;
    }
    /* Two-sided surfaces are explicitly marked in MAT_. A translucent
     * sphere otherwise accumulates its far side a second time. */
    if (material->flags & 0x08) { R_Call(glDisable, GL_CULL_FACE); }
    else { R_Call(glEnable, GL_CULL_FACE); }
    bool unshaded = m3.shader->state.unshaded;
    if (material->flags & 0x10) m3.shader->state.unshaded = true;
    M3_SetOpacityMap(model, material->alphaMaskLayer);
    {
        float cutoff = M3_MaterialAlphaCutoff(material);
        bool alpha_key = cutoff >= 0.0f;
        m3.shader->state.alphaKey = alpha_key;
        m3.shader->state.alphaCutoff = cutoff >= 0.0f ? cutoff : 0.5f;
        if (alpha_key && !M3_MaterialIsBlended(material)) R_SetAlphaKeyState(true);
    }
    m3.shader->state.firstBoneLookupIndex = (float)region->firstBoneLookupIndex;
    R_ActiveTexture(GL_TEXTURE0);
    M3_FOR_EACH(Layer, layer, material->diffuseLayer) {
        if (!layer->texture && !(layer->flags & 0x400)) continue;
        vec4_t tint = M3_LayerColor(model, layer, 1, alpha);
        if (material->blendMode == 2 && !tint.x && !tint.y && !tint.z) continue;
        M3_SetSpecular(model, material, layer);
        m3.shader->state.fresnel = M3_LayerFresnel(layer);
        m3.shader->state.geosetColor = tint;
        m3.shader->state.uvMatrix = M3_LayerUV(model, layer, attrib_texcoord);
        R_BindGLTexture(GL_TEXTURE_2D, layer->texture ? layer->texture->texid : tr.texture[TEX_WHITE]->texid);
#ifndef __linux__
        R_StatsDraw(GL_TRIANGLES, num_indices, 1);
        R_ApplyShader(m3.shader);
        R_Call(glDrawElementsBaseVertex, GL_TRIANGLES, num_indices, GL_UNSIGNED_SHORT, indices, first_vertex);
#endif
    }
    /* Shadow-map pass only fills depth; glow belongs to the lit color pass. */
    if (tr.render_phase != RENDER_PHASE_LIGHTS)
        M3_DrawEmissiveLayer(model, region, material, alpha);
    m3.shader->state.unshaded = unshaded;
}

static void M3_DrawRegionMaterialReference(m3Model_t const *model,
                                           m3Region_t const *region,
                                           m3MaterialReference_t const *mref,
                                           float alpha,
                                           bool blendedPass,
                                           uint32_t depth) {
    if (!model || !region || !mref || depth > 4)
        return;
    switch (mref->materialType) {
        case kMaterialStandard:
            if (mref->materialIndex < model->materialStandardNum) {
                m3Material_t const *material = model->materialStandard+mref->materialIndex;
                if (M3_MaterialIsBlended(material) == blendedPass)
                    M3_DrawRegionMaterial(model, region, material, alpha);
            }
            break;
        case kMaterialComposite:
            if (mref->materialIndex >= model->materialCompositeNum)
                break;
            m3CompositeMaterial_t const *composite = model->materialComposite+mref->materialIndex;
            M3_FOR_EACH(CompositeMaterialSection, section, composite->sections) {
                if (section->materialReferenceIndex >= model->materialReferencesNum)
                    continue;
                M3_DrawRegionMaterialReference(model,
                                               region,
                                               model->materialReferences+section->materialReferenceIndex,
                                               alpha * section->alphaFactor.initValue,
                                               blendedPass,
                                               depth + 1);
            }
            break;
    }
}

void M3_DrawDivisions(m3Model_t const *model, m3Divisions_t const *divisions, bool blendedPass) {
    if (!model || !model->renbuf || !model->renbuf->ibo || !divisions)
        return;
    m3.indexofs = divisions->indexofs;
    M3_FOR_EACH(Batch, batch, divisions->batches) {
        if (batch->regionIndex >= divisions->regionsNum ||
            batch->materialReferenceIndex >= model->materialReferencesNum)
            continue;
        M3_DrawRegionMaterialReference(model,
                                       divisions->regions+batch->regionIndex,
                                       model->materialReferences+batch->materialReferenceIndex,
                                       1.0f,
                                       blendedPass,
                                       0);
    }
}

void M3_MakeBoneMatrix(vec3_t const *p, vec4_t const *r, vec3_t const *s, mat4_t const *par, mat4_t *m) {
    mat4_t matrix;
    Matrix4_identity(&matrix);
    Matrix4_translate(&matrix, p);
    Matrix4_rotate4(&matrix, r);
    Matrix4_scale(&matrix, s);
    Matrix4_multiply(par, &matrix, m);
}

/* Sample the camera's parent chain on the same timeline as its model.
 * The animation readers use the rest value for an unkeyed channel. */
bool M3_GetCameraTransformAtTime(m3Model_t const *model, m3Camera_t const *camera,
                                 uint32_t time, mat4_t *transform) {
    uint16_t chain[M3_MAX_NODES];
    uint32_t count = 0, localtime = 0;
    m3SequenceTimeline_t const *timeline;
    int32_t index;
    if (!model || !camera || !transform || !model->bones ||
        camera->bone_index >= model->bonesNum || model->bonesNum > M3_MAX_NODES) return false;
    timeline = M3_FindAnimationAtTime(model, time, &localtime);
    index = (int32_t)camera->bone_index;
    for (;;) {
        m3Bone_t const *bone;
        if (index < 0 || (uint32_t)index >= model->bonesNum || count >= M3_MAX_NODES) return false;
        FOR_LOOP(i, count) if (chain[i] == (uint16_t)index) return false;
        chain[count++] = (uint16_t)index;
        bone = &model->bones[index];
        if (bone->parent == -1) break;
        if (bone->parent < 0 || (uint32_t)bone->parent >= model->bonesNum) return false;
        index = bone->parent;
    }
    Matrix4_identity(transform);
    while (count) {
        m3Bone_t const *bone = &model->bones[chain[--count]];
        vec3_t position = M3_GetVector3AnimValue(model, timeline, &bone->position, localtime);
        vec4_t rotation = M3_GetVector4AnimValue(model, timeline, &bone->rotation, localtime);
        vec3_t scale = M3_GetVector3AnimValue(model, timeline, &bone->scale, localtime);
        mat4_t parent = *transform;
        FOR_LOOP(i, 3) if (!isfinite(((float const *)&position)[i]) || !isfinite(((float const *)&scale)[i])) return false;
        FOR_LOOP(i, 4) if (!isfinite(((float const *)&rotation)[i])) return false;
        M3_MakeBoneMatrix(&position, &rotation, &scale, &parent, transform);
    }
    return true;
}

//m3Sequence_t const *
//M3_FindSequenceByName(m3Model_t const *model,
//                      cstring_t name)
//{
//    M3_FOR_EACH(Sequence, seq, model->sequences) {
//        if (!strcmp(seq->name, name)) {
//            return seq;
//        }
//    }
//    return NULL;
//}

m3SequenceTimeline_t const *M3_FindSequenceTimeline(m3Model_t const *model,
                        m3Sequence_t const *seq)
{
    M3_FOR_EACH(SequenceTimeline, stc, model->stc) {
        if (stc->stsIndex == seq - model->sequences) {
            return stc;
        }
    }
    return NULL;
}

m3SequenceTimeline_t const *M3_FindAnimationAtTime(m3Model_t const *model,
                       uint32_t time,
                       uint32_t *localtime)
{
    M3_FOR_EACH(Sequence, seq, model->sequences) {
        if (time < seq->interval[1]) {
            *localtime = time;
            return M3_FindSequenceTimeline(model, seq);
        } else {
            time -= seq->interval[1];
        }
    }
    return NULL;
}

static void M3_SpawnBillboard(void *context) {
    m3PointSource_t const *src = context;
    m3ParticleV12_t const *emitter = src->emitter;
    cparticle_t *particle = R_SpawnParticle();
    if (!particle) return;
    float const *m = src->transform.v;
    vec3_t sizes = M3_ParticleSizes(emitter, &src->transform);
    particle->texture = src->texture;
    particle->org = (vec3_t){m[12], m[13], m[14]};
    particle->vel = Vector3_scale(&(vec3_t){m[8], m[9], m[10]}, emitter->speed.initValue);
    particle->accel = (vec3_t){0};
    particle->time = 0;
    particle->lifespan = emitter->lifetime.initValue;
    particle->midtime = (uint8_t)(255 * MIN(1, MAX(0, emitter->size_mid)));
    R_EncodeParticleSize(particle, (float[]){sizes.x, sizes.y, sizes.z});
    particle->columns = particle->rows = 1;
    particle->blend_mode = BLEND_MODE_ADD;
    FOR_LOOP(i, 3) {
        /* M3 stores BGRA. Only emitters with the vertex-alpha bit fade. */
        color32_t c = emitter->colors[i].initValue;
        uint8_t alpha = (emitter->flags & 0x200000) ? c.a : 255;
        particle->color[i] = (color32_t){c.b, c.g, c.r, (uint8_t)MIN(255, alpha * src->gain)};
    }
}

/* Point billboards in a model-camera scene share the renderer's isolated
 * particle list. The emitting joint uses the current pose, before inverse bind. */
static void M3_EmitBillboards(m3Model_t const *model, mat4_t const *transform) {
    uint32_t delta = MIN(tr.viewDef.deltaTime, m3.time);
    if (!delta || !model->particleEmitters.nEntries) return;
    m3Reader_t block = M3_MakeSizeBuf(model, model->particleEmitters);
    m3ParticleV12_t const *records = M3_ParticleRecords(block.data, block.length, block.ent.version, model->particleEmitters.nEntries);
    if (!records) return;
    FOR_LOOP(i, model->particleEmitters.nEntries) {
        m3ParticleV12_t const *e = &records[i];
        if (e->area_type || e->particle_type || e->bone >= model->bonesNum ||
            e->material >= model->materialReferencesNum || !(e->lifetime.initValue > 0)) continue;
        m3MaterialReference_t const *ref = &model->materialReferences[e->material];
        if (ref->materialType != kMaterialStandard || ref->materialIndex >= model->materialStandardNum) continue;
        m3Material_t const *mat = &model->materialStandard[ref->materialIndex];
        if (mat->blendMode != 2) continue;
        float rate = M3_GetFloat32AnimValue(model, m3.timeline, &e->rate, m3.time);
        if (!(rate > 0) || !isfinite(rate)) continue;
        bool emissive = mat->emissiveLayer && mat->emissiveLayer->texture;
        m3Layer_t const *layer = emissive ? mat->emissiveLayer : mat->diffuseLayer;
        if (!layer || !layer->texture) continue;
        float gain = M3_GetFloat32AnimValue(model, m3.timeline, &layer->brightMult, m3.time);
        if (emissive) gain *= mat->emisMult;
        if (!(gain > 0)) continue;
        m3PointSource_t src = { .emitter = e, .texture = layer->texture, .gain = gain };
        Matrix4_multiply_affine(transform, tmp + e->bone, &src.transform);
        rate = MIN(rate, e->max_particles / e->lifetime.initValue);
        /* Derive the fractional start from the model clock. The shared
         * emitter caps elapsed time and bounds work for high rates. */
        float phase = (float)fmod((double)(m3.time - delta) * rate / 1000.0, 1.0);
        R_EmitParticles(rate, &phase, delta, M3_SpawnBillboard, &src);
    }
}

/* Keep the model's opaque-only point lights out of the translucent passes.
 * Evaluate only the records that fit alongside the scene's directional lights. */
static void M3_AddPointLights(m3Model_t const *model, mat4_t const *transform, modelLighting_t *scene) {
    if (!model->lights.nEntries) return;
    m3Reader_t block = M3_MakeSizeBuf(model, model->lights);
    m3LightV7_t const *lights = block.data;
    if (!block.valid || block.ent.version != 7 || model->lights.nEntries > block.length / sizeof(*lights)) return;
    FOR_LOOP(i, model->lights.nEntries) {
        m3LightV7_t const *light = lights + i;
        if (scene->count == BZ_MODEL_LIGHT_MAX) break;
        if (light->type != 1 || !(light->flags & 8) || light->bone >= model->bonesNum) continue;
        float gain = M3_GetFloat32AnimValue(model, m3.timeline, &light->intensity, m3.time);
        if (!(gain > 0)) continue;
        mat4_t joint;
        Matrix4_multiply_affine(transform, tmp + light->bone, &joint);
        float scale = Vector3_len(&(vec3_t){joint.v[0], joint.v[1], joint.v[2]});
        float start = M3_GetFloat32AnimValue(model, m3.timeline, &light->near_attenuation, m3.time) * scale;
        float end = M3_GetFloat32AnimValue(model, m3.timeline, &light->far_attenuation, m3.time) * scale;
        if (!(end > start) || start < 0) continue;
        scene->lights[scene->count++] = (rModelLight_t){
            .type = R_MODEL_LIGHT_OMNI, .pos = {joint.v[12], joint.v[13], joint.v[14]},
            .color = M3_GetVector3AnimValue(model, m3.timeline, &light->color, m3.time),
            .intensity = gain, .atten_start = start, .atten_end = end,
        };
    }
}

void M3_RenderModel(renderEntity_t const *entity, m3Model_t const *model, mat4_t const *transform) {
    mat4_t identity;
    if (!entity || !model || !model->renbuf || !model->bones || model->bonesNum > M3_MAX_NODES || !model->absoluteInverseBoneRestPositions)
        return;
    Matrix4_identity(&identity);
    
    struct {
        m3SequenceTimeline_t const *stc;
        uint32_t time;
    } a = {0}, b = {0};
    
    a.stc = M3_FindAnimationAtTime(model, entity->oldframe, &a.time);
    b.stc = M3_FindAnimationAtTime(model, entity->frame, &b.time);
    m3.timeline = b.stc;
    m3.time = b.time;

    M3_FOR_EACH(Bone, bone, model->bones) {
        mat4_t const *parent = bone->parent >= 0 && bone->parent < (int16_t)model->bonesNum ? tmp+bone->parent : &identity;
        vec3_t a_p = M3_GetVector3AnimValue(model, a.stc, &bone->position, a.time);
        vec4_t a_r = M3_GetVector4AnimValue(model, a.stc, &bone->rotation, a.time);
        vec3_t a_s = M3_GetVector3AnimValue(model, a.stc, &bone->scale, a.time);
        vec3_t b_p = M3_GetVector3AnimValue(model, b.stc, &bone->position, b.time);
        vec4_t b_r = M3_GetVector4AnimValue(model, b.stc, &bone->rotation, b.time);
        vec3_t b_s = M3_GetVector3AnimValue(model, b.stc, &bone->scale, b.time);
        vec3_t p = Vector3_lerp(&a_p, &b_p, tr.viewDef.lerpfrac);
        quaternion_t r = Quaternion_slerp((quaternion_t const *)&a_r, (quaternion_t const *)&b_r, tr.viewDef.lerpfrac);
        vec3_t s = Vector3_lerp(&a_s, &b_s, tr.viewDef.lerpfrac);
//        float v = M3_GetUint32AnimValue(model, a.stc, &bone->visibility, a.time);
        M3_MakeBoneMatrix(&p, (vec4_t const *)&r, &s, parent, tmp+(bone-model->bones));
        if (entity->hover_value && model->turret_bone >= 0 && (int32_t)(bone - model->bones) == model->turret_bone) {
            float ta = SC2_UnpackTurretAngle(entity->hover_value);
            float delta = ta - entity->angle;
            M3_RotateTurret(tmp+(bone-model->bones),delta);
        }
    }

    if ((tr.viewDef.rdflags & (RDF_ISOLATED_PARTICLES | RDF_NOPARTICLES)) == RDF_ISOLATED_PARTICLES &&
        tr.render_phase == RENDER_PHASE_SOLID)
        M3_EmitBillboards(model, transform);

    /* Build a full 128-entry bone palette indexed by boneLookup[i].
       Vertex boneIndex values are boneLookup-relative so we pre-multiply
       the inverse rest pose here, making every vertex index an absolute
       palette slot. This removes the need for uFirstBoneLookupIndex. */
    memset(bonemats, 0, sizeof(bonemats));
    FOR_LOOP(j, BZ_BONE_PALETTE_MAX) {
        mat4_t ident; Matrix4_identity(&ident); bonemats[j] = ident;
    }
    M3_FOR_EACH(Uint16, boneLookup, model->boneLookup) {
        m3Uint16_t boneIndex = *boneLookup;
        uint32_t paletteIndex = (uint32_t)(boneLookup - model->boneLookup);
        if (boneIndex >= model->bonesNum || boneIndex >= model->absoluteInverseBoneRestPositionsNum ||
            paletteIndex >= BZ_BONE_PALETTE_MAX) {
            continue;
        }
        Matrix4_multiply(tmp + boneIndex, model->absoluteInverseBoneRestPositions + boneIndex,
                         bonemats + paletteIndex);
    }

    mat4_t mScaledMatrix;
    mat3_t mNormalMatrix;

    memcpy(&mScaledMatrix, transform, sizeof(mat4_t));
    Matrix3_normal(&mNormalMatrix, &mScaledMatrix);

    R_Call(glDisable, GL_BLEND);
    R_Call(glEnable, GL_DEPTH_TEST);
    R_Call(glDepthMask, GL_TRUE);

#ifdef USE_SHADOWMAPS
    if (tr.render_phase == RENDER_PHASE_LIGHTS) {
        m3.shader->state.viewProjection = tr.viewDef.lightMatrix;
    } else {
        m3.shader->state.viewProjection = tr.viewDef.viewProjectionMatrix;
    }
#else
    m3.shader->state.viewProjection = tr.viewDef.viewProjectionMatrix;
#endif
    m3.shader->state.lightMatrix = tr.viewDef.lightMatrix;
    m3.shader->state.textureMatrix = tr.viewDef.textureMatrix;
    m3.shader->state.model = mScaledMatrix;
    m3.shader->state.normalMatrix = mNormalMatrix;
    m3.shader->state.eye = tr.viewDef.camerastate[0].eye;
    memcpy(&m3.shader->state.bones, bonemats->v, (MIN(model->boneLookupNum, BZ_BONE_PALETTE_MAX)) * sizeof(mat4_t));
    m3.shader->state.boneCount = MAX(1, MIN(model->boneLookupNum, BZ_BONE_PALETTE_MAX));
    modelLighting_t scene;
    uint32_t base_lights;
    if ((tr.viewDef.rdflags & RDF_NOWORLDMODEL) && R_LightingFromEnviron(&tr.viewDef.entityLight, &scene)) {
        base_lights = scene.count;
        M3_AddPointLights(model, transform, &scene);
        R_SetModelLighting(m3.shader, &scene);
    } else {
        M3_SetLighting(m3.shader, entity);
        base_lights = m3.shader->state.lightCount;
    }
    /* Each texture pass supplies its own UV transform and tint. */
    m3.shader->state.geosetColor = (vec4_t){ 1.0f, 1.0f, 1.0f, 1.0f };
    m3.shader->state.layerAlpha = 1.0f;
    m3.shader->state.alphaKey = 0;
    m3.shader->state.alphaCutoff = 0.5f;
    /* Portrait/HUD chrome renders at full texture brightness; lighting is cosmetic there. */
    m3.shader->state.unshaded = (entity->flags & RF_PORTRAIT_LIGHTING) && !tr.viewDef.entityLight.valid;
    m3.shader->state.fogEnable = 0;
    m3.shader->state.firstBoneLookupIndex = 0.0f;
    R_Call(glBindVertexArray, model->renbuf->vao);
    R_Call(glBindBuffer, GL_ARRAY_BUFFER, model->renbuf->vbo);
    
    R_Call(glEnableVertexAttribArray, attrib_maskUV);
    R_Call(glVertexAttribPointer, attrib_maskUV, 2, GL_FLOAT, GL_FALSE, sizeof(vertex_t), (void *)offsetof(vertex_t, texcoord));
    R_BindTexture(tr.texture[TEX_WHITE], m3.shader->state.specularMap);
    R_BindTexture(tr.texture[TEX_WHITE], m3.shader->state.opacityMap);
    R_BindTexture(tr.texture[TEX_WHITE], 0);
    /* Terrain owns units 0..4; restore the model's shadow binding and avoid depth-target feedback. */
    R_ActiveTexture(GL_TEXTURE1);
    R_BindGLTexture(GL_TEXTURE_2D, tr.render_phase == RENDER_PHASE_LIGHTS || (tr.viewDef.rdflags & RDF_NOWORLDMODEL) ? tr.texture[TEX_WHITE]->texid : tr.rt[RT_DEPTHMAP]->texture);
    
    R_Call(glDisable, GL_CULL_FACE);
    
    M3_FOR_EACH(Divisions, div, model->divisions) {
        M3_DrawDivisions(model, div, false);
    }
    m3.shader->state.lightCount = base_lights;
    M3_FOR_EACH(Divisions, div, model->divisions) {
        M3_DrawDivisions(model, div, true);
    }
    
    R_Call(glDisableVertexAttribArray, attrib_maskUV);
    R_ActiveTexture(GL_TEXTURE0);
    R_Call(glDisable, GL_CULL_FACE);
    R_SetAlphaKeyState(false);
    R_Call(glDepthMask, GL_TRUE);
    R_Call(glEnable, GL_BLEND);
}

/* Draw generated geometry through an M3 model's first authored material. */
void M3_RenderBuffer(renderEntity_t const *entity, m3Model_t const *model, buffer_t const *buffer, uint32_t vertices, uint32_t indices) {
    m3Model_t view;
    m3Divisions_t div = {0};
    m3Region_t region = {.verticesCount=vertices,.triangleIndicesCount=indices,.bonesCount=1,.boneLookupIndicesCount=1};
    m3Batch_t batch = {0};
    mat4_t identity;

    if (!model || !buffer || !indices || !model->divisions || !model->divisionsNum ||
        !model->divisions[0].batches || !model->divisions[0].batchesNum) return;
    view = *model; batch.materialReferenceIndex = model->divisions[0].batches[0].materialReferenceIndex;
    div.regions = &region; div.regionsNum = 1;
    div.batches = &batch; div.batchesNum = 1;
    view.verticesNum = 0; /* The supplied buffer has only the ordinary UV stream. */
    view.renbuf = (buffer_t *)buffer; view.divisions = &div; view.divisionsNum = 1;
    Matrix4_identity(&identity); M3_RenderModel(entity, &view, &identity);
}

void M3_Init(void) {
    m3.shader = R_ModelShader();
    /* uTexture (unit 0) is wired up by R_InitShader; diffuse texture binds to unit 0. */
}

void M3_Shutdown(void) {
    /* m3.shader is the shared model shader, released by the renderer. */
}
