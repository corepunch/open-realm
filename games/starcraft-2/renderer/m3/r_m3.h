#ifndef __r_m3_h__
#define __r_m3_h__

#include "common/shared.h"

#define M3_ENTRIES(TYPE, NAME)\
uint32_t NAME##Num; \
m3##TYPE##_t *NAME;

typedef uint16_t m3Face_t;
typedef char m3Char_t;
typedef float m3Float32_t;
typedef mat4_t m3Matrix4_t;
typedef int32_t m3Int32_t;
typedef uint32_t m3Uint32_t;
typedef int16_t m3Int16_t;
typedef uint16_t m3Uint16_t;
typedef vec2_t m3Vector2_t;
typedef vec3_t m3Vector3_t;
typedef vec4_t m3Vector4_t;
typedef color32_t m3Pixel_t;

typedef struct {
    uint16_t interpolationType;
    uint16_t animFlags;
    uint32_t animId;
} m3AnimRef_t;

#define M3_DECL_ANIMREF(name, type) \
typedef struct { \
    uint16_t interpolationType; \
    uint16_t animFlags; \
    uint32_t animId; \
    type initValue; \
    type nullValue; \
    uint32_t unknown; \
} m3##name##AnimRef_t;

M3_DECL_ANIMREF(Pixel, color32_t);
M3_DECL_ANIMREF(Uint16, uint16_t);
M3_DECL_ANIMREF(Uint32, uint32_t);
M3_DECL_ANIMREF(Float32, float);
M3_DECL_ANIMREF(Vector2, vec2_t);
M3_DECL_ANIMREF(Vector3, vec3_t);
M3_DECL_ANIMREF(Vector4, vec4_t);

/* LITE v7. Omni lights are attached to a joint in the animated pose. */
typedef struct {
    uint16_t type, bone;
    uint32_t flags, lod, shadow_lod;
    m3Vector3AnimRef_t color;
    m3Float32AnimRef_t intensity;
    m3Vector3AnimRef_t specular_color;
    m3Float32AnimRef_t specular_intensity, far_attenuation;
    float unknown;
    m3Float32AnimRef_t near_attenuation, hot_spot, falloff;
} m3LightV7_t;

_Static_assert(sizeof(m3LightV7_t) == 212 && offsetof(m3LightV7_t, intensity) == 52 &&
               offsetof(m3LightV7_t, near_attenuation) == 152, "M3 LITE v7 layout");

/* PAR_ v12 is kept in the model buffer. Offsets belong to the disk record,
 * including the fields used only by non-billboard and model emitters. */
typedef struct {
    uint32_t bone, material;
    m3Float32AnimRef_t speed;
    uint8_t speed_variation[104];
    m3Float32AnimRef_t lifetime;
    uint8_t lifetime_variation[40];
    float size_mid, color_mid, alpha_mid, rotation_mid;
    m3Vector3AnimRef_t sizes, rotations;
    m3PixelAnimRef_t colors[3];
    uint8_t forces[52];
    uint32_t max_particles;
    m3Float32AnimRef_t rate;
    uint32_t area_type;
    m3Vector3AnimRef_t area_size;
    uint8_t area_and_variation[296];
    uint32_t particle_type;
    float aspect;
    uint8_t other[428];
    uint32_t flags;
    uint8_t trailing[124];
} m3ParticleV12_t;

_Static_assert(sizeof(m3ParticleV12_t) == 1316 && offsetof(m3ParticleV12_t, rate) == 396 &&
               offsetof(m3ParticleV12_t, particle_type) == 752 && offsetof(m3ParticleV12_t, flags) == 1188,
               "M3 PAR_ v12 layout");

static inline m3ParticleV12_t const *M3_ParticleRecords(void const *data, size_t length, uint32_t version, uint32_t count) {
    return version == 12 && count && count <= length / sizeof(m3ParticleV12_t) ? data : NULL;
}

static inline vec3_t M3_ParticleSizes(m3ParticleV12_t const *emitter, mat4_t const *transform) {
    vec3_t axis = { transform->v[0], transform->v[1], transform->v[2] };
    return Vector3_scale(&emitter->sizes.initValue, Vector3_len(&axis));
}

/* LAYR uses non-contiguous source IDs for the four mesh UV sets. */
static inline unsigned M3_MeshUVIndex(uint32_t source) {
    switch (source) {
        case 1: return 1;
        case 9: return 2;
        case 10: return 3;
        default: return 0;
    }
}

/* The authoring tool stores a signed rotation in radians. UVs are transformed
 * about the texture origin before the translation and sampler wrap. */
static inline mat3_t M3_LayerUVMatrix(vec2_t scale, float angle, vec2_t offset) {
    float c = angle ? cosf(angle) : 1, s = angle ? sinf(angle) : 0;
    return (mat3_t){ .v = { scale.x * c, scale.x * s, 0, -scale.y * s, scale.y * c, 0, offset.x, offset.y, 1 } };
}

typedef struct {
    vec3_t min;
    vec3_t max;
    float radius;
} BoundingSphere;

typedef struct {
    uint32_t shape;
    uint16_t bone;
    uint16_t unknown0;
    mat4_t matrix;
    uint32_t unknown[6];
    vec3_t size;
} BoundingShape;

typedef struct {
    uint32_t nEntries;
    uint32_t ref;
    uint32_t flags;
} Reference;

struct ReferenceEntry {
    char id[4];
    uint32_t offset;
    uint32_t nEntries;
    uint32_t version;
};

struct m3Header
{
    char id[4];
    uint32_t ofsRefs;
    uint32_t nRefs;
    Reference MODL;
};

typedef struct {
    Reference keys;
    uint32_t flags;
    uint32_t biggestKey;
    Reference values;
} m3SequenceData_t;

typedef struct {
    int32_t unknown0; // Keybone?
    M3_ENTRIES(Char, name);
    uint32_t flags;
    int16_t parent;
    int16_t unknown1;
    m3Vector3AnimRef_t position;
    m3Vector4AnimRef_t rotation;
    m3Vector3AnimRef_t scale;
    m3Uint32AnimRef_t visibility;
} m3Bone_t;

typedef struct m3Vertex_s {
    vec3_t pos;
    uint8_t boneWeight[4];
    uint8_t boneIndex[4];
    uint8_t normal[4];
    color32_t color;
    int16_t uv[4][2];
    uint8_t tangent[4];
} m3Vertex_t;

struct m3MaterialMap
{
    uint32_t d1;
    uint32_t d2; // Index into MAT-table?
};

struct m3Material
{
    Reference name;
    int ukn1[8];
    float x, y;  //always 1.0f
    Reference layers[13];
    int ukn2[15];
};

struct m3Layer
{
    int unk;
    Reference name;
    float unk2[85];
};

struct m3Division {
    Reference faces; // U16
    Reference regions; // REGN - Region
    Reference BAT;
    Reference MSEC;
};

typedef struct {
    uint32_t unknown0;
    uint32_t unknown1;
    uint32_t firstVertexIndex;
    uint32_t verticesCount;
    uint32_t firstTriangleIndex;
    uint32_t triangleIndicesCount;
    uint16_t bonesCount;
    uint16_t firstBoneLookupIndex;
    uint16_t boneLookupIndicesCount;
    uint16_t unknown2;
    uint8_t boneWeightPairsCount;
    uint8_t unknown3;
    uint16_t rootBoneIndex;
    uint32_t unknown4;
    uint32_t unknown5[2];
} m3Region_t;

typedef struct m3Camera_s {
    /* CAM_ version 3 disk record; later fields are not needed for camera extraction. */
    /*0x00*/ uint32_t bone_index;
    /*0x04*/ Reference name;
    /*0x10*/ m3Float32AnimRef_t fov;
    /*0x24*/ uint32_t flags;
    /*0x28*/ m3Float32AnimRef_t far_clip;
    /*0x3C*/ m3Float32AnimRef_t near_clip;
} m3Camera_t;

_Static_assert(sizeof(m3Camera_t) == 80, "M3 CAM_ v3 camera prefix layout");
_Static_assert(offsetof(m3Camera_t, fov) == 16 && offsetof(m3Camera_t, flags) == 36 &&
               offsetof(m3Camera_t, far_clip) == 40 && offsetof(m3Camera_t, near_clip) == 60,
               "M3 CAM_ v3 camera field offsets");

static inline bool M3_ParseCameraRecord(void const *bytes, size_t size, uint32_t version, m3Camera_t *out) {
    if (!bytes || !out || version != 3 || size < sizeof(*out)) return false;
    memcpy(out, bytes, sizeof(*out));
    return true;
}

struct m3Event
{
    /*0x00*/ Reference name;
    /*0x08*/ int16_t unk1[4];
    /*0x10*/ float matrix[4][4];
    /*0x50*/ int32_t unk2[4];
};

struct m3Attachment
{
    /*0x00*/ int32_t unk;
    /*0x04*/ Reference name;
    /*0x0C*/ int32_t bone;
};

struct m3Physics
{
    float m[4][4];
    float f1;
    float f2;
    Reference refs[5];
    float f3;
};

typedef struct {
    uint32_t unknown[2];
    M3_ENTRIES(Char, name);
    uint32_t interval[2];
    float movementSpeed;
    uint32_t flags;
    uint32_t frequency;
    int32_t unk[3];
    int32_t unk2;
    BoundingSphere boundingSphere;
    int32_t d5[3];
} m3Sequence_t;

typedef struct {
    M3_ENTRIES(Char, name);
    uint16_t runsConcurrent;
    uint16_t priority;
    uint16_t stsIndex;
    uint16_t stsIndexCopy;
    M3_ENTRIES(Uint32, animIds);
    M3_ENTRIES(Uint32, animRefs);
    uint32_t d3;
    Reference sd[13];
} m3SequenceTimeline_t;

typedef struct {
    M3_ENTRIES(Uint32, animIds);
    int32_t unk[4];
} m3SequenceValidator_t;

typedef struct {
    M3_ENTRIES(Char, name);
    M3_ENTRIES(Uint32, stcID);
} m3SequenceGetter_t;

struct m3Bounds
{
    /*0x00*/ vec3_t extents1[2];
    /*0x18*/ float radius1;
    /*0x1C*/ vec3_t extents2[2];
    /*0x34*/ float radius2;
};


typedef struct {
    uint32_t materialType;
    uint32_t materialIndex;
} m3MaterialReference_t;

typedef struct {
    uint32_t materialReferenceIndex;
    m3Float32AnimRef_t alphaFactor;
} m3CompositeMaterialSection_t;

typedef struct {
    M3_ENTRIES(Char, name);
    uint32_t unknown;
    M3_ENTRIES(CompositeMaterialSection, sections);
} m3CompositeMaterial_t;

typedef struct {
    uint32_t unknown0;
    uint16_t regionIndex;
    uint32_t unknown1;
    uint16_t materialReferenceIndex;
    uint16_t unknown2;
} m3Batch_t;

typedef struct {
    M3_ENTRIES(Face, faces);
    M3_ENTRIES(Region, regions);
    M3_ENTRIES(Batch, batches);
    Reference MSEC;
    uint32_t indexofs;
} m3Divisions_t;

/* Concatenate file-shaped division faces and retain each division's byte range in the model EBO. */
static uint32_t m3_pack_division_faces(m3Divisions_t *divisions, uint32_t count, uint16_t *indices) {
    uint32_t offset = 0;
    FOR_LOOP(i, count) {
        if (divisions[i].facesNum)
            memcpy(indices + offset, divisions[i].faces, divisions[i].facesNum * sizeof(*indices));
        divisions[i].indexofs = offset * sizeof(*indices); offset += divisions[i].facesNum;
    }
    return offset;
}

typedef struct {
    uint32_t unknown0;
    M3_ENTRIES(Char, imagePath);
    m3PixelAnimRef_t color;
    uint32_t flags;
    uint32_t uvSource1;
    uint32_t colorChannelSetting;
    m3Float32AnimRef_t brightMult;
    m3Float32AnimRef_t midtoneOffset;
    uint32_t unknown1;
    struct {
        float Amp;
        float Freq;
    } noise;
    uint32_t rttChannel;
    struct {
        uint32_t FrameRate;
        uint32_t StartFrame;
        uint32_t EndFrame;
        uint32_t Mode;
        uint32_t SyncTiming;
        m3Uint32AnimRef_t Play;
        m3Uint32AnimRef_t Restart;
    } video;
    struct {
        uint32_t Rows;
        uint32_t Columns;
        m3Uint16AnimRef_t Frame;
    } flipBook;
    struct {
        m3Vector2AnimRef_t Offset;
        m3Vector3AnimRef_t Angle;
        m3Vector2AnimRef_t Tiling;
        m3Uint32AnimRef_t unknown2;
        m3Float32AnimRef_t unknown3;
    } uv;
    m3Float32AnimRef_t brightness;
    m3Vector3AnimRef_t triPlanarOffset;
    m3Vector3AnimRef_t triPlanarScale;
    uint32_t unknown4;
    struct {
        uint32_t Type;
        float Exponent;
        float Min;
        float MaxOffset;
        float unknown5;
    } fresnel;
    struct {
        uint8_t unknown6[8];
        float InvertedMaskX;
        float InvertedMaskY;
        float InvertedMaskZ;
        float RotationYaw;
        float RotationPitch;
        uint32_t unknown7;
    } fresnel2;
    texture_t const *texture;
} m3Layer_t;

typedef struct {
    M3_ENTRIES(Char, name);
    uint32_t additionalFlags;
    uint32_t flags;
    uint32_t blendMode;
    int32_t priority;
    uint32_t usedRTTChannels;
    float specularity;
    float depthBlendFalloff;
    uint32_t cutoutThreshold;
    float specMult;
    float emisMult;
    M3_ENTRIES(Layer, diffuseLayer);
    M3_ENTRIES(Layer, decalLayer);
    M3_ENTRIES(Layer, specularLayer);
    M3_ENTRIES(Layer, glossLayer);
    M3_ENTRIES(Layer, emissiveLayer);
    M3_ENTRIES(Layer, emissive2Layer);
    M3_ENTRIES(Layer, evioLayer);
    M3_ENTRIES(Layer, evioMaskLayer);
    M3_ENTRIES(Layer, alphaMaskLayer);
    M3_ENTRIES(Layer, alphaMask2Layer);
    M3_ENTRIES(Layer, normalLayer);
    M3_ENTRIES(Layer, heightLayer);
    M3_ENTRIES(Layer, lightMapLayer);
    M3_ENTRIES(Layer, ambientOcclusionLayer);
    Reference unknown4[4];
    uint32_t unknown8;
    uint32_t layerBlendType;
    uint32_t emisBlendType;
    uint32_t emisMode;
    uint32_t specType;
    m3Float32AnimRef_t unknown9;
    m3Uint32AnimRef_t unknown10;
    uint8_t unknown11[12];
} m3Material_t;

typedef struct m3Model_s {
    struct m3Header* head;
    struct ReferenceEntry* refs;
    struct render_buffer *renbuf;
    handle_t buffer;
    uint32_t size;
    uint32_t type;
    int32_t turret_bone; /* index into bones[], -1 = no independent turret */
    
    
    M3_ENTRIES(Char, modelName);
    uint32_t flags;
    M3_ENTRIES(Sequence, sequences);
    M3_ENTRIES(SequenceTimeline, stc);
    M3_ENTRIES(SequenceGetter, stg);
    float unknown0[4];
    M3_ENTRIES(SequenceValidator, sts);
    M3_ENTRIES(Bone, bones);
    uint32_t numberOfBonesToCheckForSkin;
    uint32_t vertexFlags;
    M3_ENTRIES(Vertex, vertices);
    M3_ENTRIES(Divisions, divisions);
    M3_ENTRIES(Uint16, boneLookup);
    BoundingSphere boundings;
    uint32_t unknown4[16];
    Reference attachmentPoints;
    Reference attachmentPointAddons;
    Reference lights;
    Reference shbxData;
    Reference cameras;
    Reference unknown21;
    M3_ENTRIES(MaterialReference, materialReferences);
    M3_ENTRIES(Material, materialStandard);
    Reference materialDisplacement;
    M3_ENTRIES(CompositeMaterial, materialComposite);
    Reference materialTerrain;
    Reference materialVolume;
    Reference materialUnknown1;
    Reference materialCreep;
    Reference materialVolumeNoise;
    Reference materialSplatTerrainBake;
    Reference materialUnknown2;
    Reference materialLensFlare;
    Reference particleEmitters;
    Reference particleEmitterCopies;
    Reference ribbonEmitters;
    Reference projections;
    Reference forces;
    Reference warps;
    Reference unknown22;
    Reference rigidBodies;
    Reference unknown23;
    Reference physicsJoints;
    Reference clothBehavior;
    Reference unknown24;
    Reference ikjtData;
    Reference unknown25;
    Reference unknown26;
    Reference partsOfTurrentBehaviors;
    Reference turrentBehaviors;
    M3_ENTRIES(Matrix4, absoluteInverseBoneRestPositions);
    BoundingShape tightHitTest;
    Reference fuzzyHitTestObjects;
    Reference attachmentVolumes;
    Reference attachmentVolumesAddon0;
    Reference attachmentVolumesAddon1;
    Reference billboardBehaviors;
    Reference tmdData;
    uint32_t unknown27;
    Reference unknown28;
} m3Model_t;

/* Stock M3 rigs expose the yaw pivot as Ref_TurretZ. Prefer it over child bones. */
static inline int32_t M3_FindTurretBone(m3Model_t const *model) {
    for (uint32_t i=0;i<model->bonesNum;i++) {
        m3Bone_t const *bone=&model->bones[i];
        if (bone->nameNum>=12 && !memcmp(bone->name,"Ref_TurretZ\0",12)) return (int32_t)i;
    }
    return -1;
}
static inline void M3_RotateTurret(mat4_t *bone, float delta) {
    float c=cosf(delta),s=sinf(delta);
    mat4_t rotation={.v={c,s,0,0, -s,c,0,0, 0,0,1,0, 0,0,0,1}},out;
    Matrix4_multiply(&rotation,bone,&out);
    /* Rotate the orientation about this joint, not its position about the model origin. */
    out.v[12]=bone->v[12]; out.v[13]=bone->v[13]; out.v[14]=bone->v[14];
    *bone=out;
}

m3Model_t *R_LoadModelM3(void *buffer, uint32_t size);
bool M3_GetCamera(m3Model_t const *model, uint32_t index, m3Camera_t *camera);
bool M3_GetCameraTransformAtTime(m3Model_t const *model, m3Camera_t const *camera,
                                 uint32_t time, mat4_t *transform);
m3SequenceTimeline_t const *M3_FindAnimationAtTime(m3Model_t const *model, uint32_t time, uint32_t *localtime);
vec3_t M3_GetVector3AnimValue(m3Model_t const *model, m3SequenceTimeline_t const *timeline,
                              m3Vector3AnimRef_t const *animref, uint32_t time);
vec4_t M3_GetVector4AnimValue(m3Model_t const *model, m3SequenceTimeline_t const *timeline,
                              m3Vector4AnimRef_t const *animref, uint32_t time);

#endif // M3HEADER_H_
