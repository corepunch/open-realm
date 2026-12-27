#ifndef tr_public_h
#define tr_public_h

/*
 * Public renderer API.
 *
 * This follows Quake 3's tr_public.h shape: callers see the renderer
 * import/export tables and the data structs those tables exchange. The
 * concrete R_* helpers stay in renderer/r_local.h unless they are module
 * entry points.
 */

#include "../common/common.h"
#include "../common/weather.h"

KNOWN_AS(modelInfo_s, modelInfo_t);

#define MODELINFO_MAX_TEXTURES 256
#define MAX_RENDER_DECALS 32
#define MAX_RENDER_SPLAT_RECTS 1024

/* Shader types for different rendering paths */
typedef enum {
    SHADER_DEFAULT,
    SHADER_UI,
    SHADER_SPLAT,
    SHADER_SHADOWSPLAT,
    SHADER_COMMANDBUTTON,
    SHADER_MINIMAP,
    SHADER_MINIMAP_FOG,
    SHADER_UNLIT,
    SHADER_COUNT,
} SHADERTYPE;

/* Shared flags for draw structs */
enum {
    DRAW_CLIP      = 1 << 0,
    DRAW_WORD_WRAP = 1 << 1,
    DRAW_TILE      = 1 << 2,
    DRAW_MIRRORED  = 1 << 3,
    DRAW_EDGE_2X2  = 1 << 4, /* edge texture uses WoW 2×2 quadrant UV layout */
    DRAW_BG_OPAQUE = 1 << 5, /* FDF backdrop without BackdropBlendAll ignores texture alpha */
    DRAW_TEXT_FIXED_COLOR = 1 << 6, /* consume inline color codes without changing glyph RGBA */
    DRAW_TEXT_SCALE_GLYPHS = 1 << 7, /* apply lineHeight to glyphs and the whole line box, not spacing alone */
};

/* Text drawing parameters */
typedef struct drawText_s {
    font_t const *font;
    cstring_t text;
    rect_t rect;
    color32_t color;
    float textWidth;
    float lineHeight;
    uint8_t flags;
    uiFontJustificationH_t halign;
    uiFontJustificationV_t valign;
    texture_t const * *icons;
    rect_t clip;
    color32_t glow_color; /* zero alpha disables the text halo */
} drawText_t;

/* Image drawing parameters */
typedef struct drawImage_s {
    texture_t const *texture;
    SHADERTYPE shader;
    BLEND_MODE alphamode;
    rect_t screen;
    rect_t uv;
    color32_t color;
    float angle;
    float uActiveGlow;
    float uRadialShade; /* generic clockwise remaining-fraction shade, 0 disables it */
    uint8_t flags;
    rect_t clip;
} drawImage_t;

/* Backdrop drawing parameters (9-slice border + tiled background) */
typedef struct drawBackdrop_s {
    rect_t screen;
    struct { texture_t const *texture; color32_t color; } bg, edge;
    float backgroundSize; /* Nominal square tile span including insets; zero uses texture dimensions. */
    struct { int16_t flags; float size; } corner;
    struct { float right, top, bottom, left; } insets;
    uint8_t flags;
} drawBackdrop_t;

/* Standard pointer typedefs */




/* Decoded full-screen cinematic frame. The renderer owns the persistent upload texture. */
typedef struct drawCinematicFrame_s {
    uint32_t width;
    uint32_t height;
    void const *pixels;
    rect_t screen;
} drawCinematicFrame_t;

#include "common/stb_slk.h"

typedef struct {
    // Quake 3-style file API: renderer is archive-agnostic
    int (*FS_ReadFile)(cstring_t name, void **buf);  // Returns file size, allocates buf
    void (*FS_FreeFile)(void *buf);
    // mmap-backed read for loose files; free with FS_MunmapFile (falls back to heap for MPQ/Windows)
    void *(*FS_MmapFile)(cstring_t name, uint32_t *out_size);
    void (*FS_MunmapFile)(void *ptr);
    bool (*FileExtract)(cstring_t toExtract, cstring_t extracted);
    
    handle_t (*MemAlloc)(long size);
    void (*MemFree)(handle_t);
    uint32_t (*LoadSlk)(cstring_t filename, slkField_t const *schema, void **dest, uint32_t row_stride);
    cstring_t (*CvarString)(cstring_t name, cstring_t fallback);
    void (*PlaySoundAt)(cstring_t path, vec3_t const *origin, float volume); /* NULL origin: non-positional UI sound */
    void (*error)(cstring_t fmt, ...);
} refImport_t;

typedef struct {
    vec3_t target;
    vec3_t angles;
} viewLight_t;

typedef struct {
    vec3_t origin;
    vec3_t eye;       /* derived rendered eye; camerastate[0] is refreshed from the final orbit view */
    vec3_t viewangles;
    vec3_t viewoffset; /* server-authored transient look-at offset; interpolated like origin */
    vec3_t eyeoffset;  /* server-authored transient eye offset */
    float distance;
    float fov;      /* vertical field of view in degrees */
    float znear;
    float zfar;
} viewCamera_t;

typedef struct {
    vec3_t origin;
    model_t const *model;
    struct { model_t const *model; orientation_t angles; } attachment; /* local pose after the parent socket */
    texture_t const *skin;
    uint32_t skin_slot; /* Zero preserves the model-wide override; otherwise one replaceable ID. */
    texture_t const *splat;
    cstring_t name;                      /* server-authored world label (NULL = none) */
    uint32_t number;
    uint32_t attachment_entity; /* parent snapshot entity for a named attachment */
    cstring_t attachment_name;  /* packed server-authored attachment socket name */
    uint32_t generation; /* client-local entity incarnation; not serialized */
    uintptr_t instance_id; /* Stable identity for retained renderer presentation state. */
    uint32_t owner;                     /* authoritative entity owner/player slot when the game assigns one */
    uint32_t team;
#ifdef WOW
    uint32_t display_id;
    uint32_t appearance;
    uint32_t equipment;
    model_t const *overhead_model;
    vec3_t rotation;   /* Authored placement Euler degrees; game adapter decodes to yaw/pitch/roll. */
#endif
    uint32_t frame;
    uint32_t oldframe;
    uint32_t camera_index; /* dedicated model-cinematic scene; zero for ordinary portraits */
    uint32_t flags;
    uint8_t health;        /* compressed 0..255 snapshot health ratio */
    uint16_t effect_flags;
    model_t const *effect_model;
    float angle;        /* Canonical actor heading in radians, independent of height anchoring. */
    uint32_t hover_value; /* Game-specific passthrough; SC2 uses 1-65535 = packed turret angle, 0 = none. */
    float scale;
    float radius;
    float splatsize;
    float ground_offset; /* current altitude above an authored ground/support surface */
    float ground_snapshot_z; /* authoritative current snapshot Z, before client interpolation */
    bool ground_snapshot_valid;
#ifndef USE_SHADOWMAPS
    texture_t const *shadow;
    rect_t shadow_rect;
#endif
    color32_t tint;  /* optional per-instance model RGBA */
    bool tint_valid; /* distinguishes explicit alpha 0 from an unset tint */
    color32_t indicator; /* optional transient entity ground-ring RGBA; alpha 0 = none */
    texture_t const *game_image; /* optional game-authored overlay, independent of the model skin */
    float glow; /* optional transient white model emission strength, 0..1 */
} renderEntity_t;

typedef struct {
    vec2_t origin;
    texture_t const *texture;
    color32_t color;
    float radius;
} renderDecal_t;

/* Terrain-conforming solid-colour rectangles. The renderer batches these with
 * its built-in white texture, so callers can submit many placement/pathing
 * cells without allocating textures or issuing one draw per cell. */
typedef struct {
    vec2_t mins;
    vec2_t maxs;
    color32_t color;
} renderSplatRect_t;

typedef struct {
    viewCamera_t camerastate[2];
    vec3_t target; /* Rendered camera focus shared by projection, drag-panning, and shadows. */
    rect_t viewport;
    rect_t scissor;
    uint32_t time;
    uint32_t deltaTime;
    float lerpfrac;
    uint32_t num_entities;
    renderEntity_t *entities;
    uint32_t num_decals;
    renderDecal_t *decals;
    uint32_t num_splat_rects;
    renderSplatRect_t *splat_rects;
    uint32_t num_weather_effects;
    wc3WeatherEffect_t const *weather_effects;
    uint32_t num_lightning_effects;
    lightningEffect_t const *lightning_effects;
    mat4_t viewProjectionMatrix;
    mat4_t lightMatrix;
    mat4_t textureMatrix;
    model_t const *terrainLightModel; /* optional sampling source; game renderer evaluates into terrainLight */
    model_t const *entityLightModel;  /* optional sampling source; game renderer evaluates into entityLight */
    model_t const *skyModel;          /* optional camera-relative unlit world model */
    float environmentPhase;     /* normalized 0..1 clock used to sample environment light models */
    environLight_t terrainLight;  /* evaluated world/terrain light; valid=0 keeps the renderer fallback */
    environLight_t entityLight;   /* evaluated entity light; valid=0 reuses terrainLight or the fallback */
    uint32_t player;
    uint16_t game_variant;      /* opaque game-owned local presentation variant */
    uint32_t rdflags;
    uint32_t hover_entity;     /* entity under mouse cursor (0 = none) */
    /* Optional local world-space cursor area. The game renderer decides
     * whether and how world objects react; zero radius disables it. */
    vec2_t cursor_area_origin;
    float cursor_area_radius;
    uint32_t fow_width, fow_height, fow_generation;
    uint8_t const *fow_data;
    terrainMask_t terrain_mask;
    frustum3_t frustum;
    /* Generic linear scene-distance fog. Game renderers decide which world
     * surfaces consume it; producers that carry richer style/density state
     * reduce that state to this start/end/color contract until the renderer
     * exposes additional equations. */
    bool fogEnable;
    float fogStart;
    float fogEnd;
    vec3_t fogColor;
    /* Generic runtime tint consumed by renderers that draw water surfaces. */
    vec4_t waterBaseColor;
    /* Optional overlay drawn after the scene, inside the viewport and below
     * 2D UI. Alpha 0 disables it; a NULL texture draws the tint untextured. */
    texture_t const *blendTexture;
    color32_t blendColor;
    BLEND_MODE blendMode;
    rect_t blendUV;
    TEXMAP_FLAGS blendWrap;
} viewDef_t;

struct modelInfo_s {
    uint32_t sequenceCount; /* MDX model-cinematic playback metadata */
    uint32_t cameraCount;
    uint32_t textureCount;
    cstring_t texturePaths[MODELINFO_MAX_TEXTURES];
    rect_t textureUVRect;
    bool hasTextureUVRect;
};

typedef struct {
    model_t const *model;
    cstring_t anim;
    float x, y;
    texture_t const *skin; /* Optional model replacement texture. */
    uint32_t skin_slot;
    uint32_t start_time; /* Animation epoch; zero keeps the shared scene clock. */
    void const *id, *scope; /* Stable UI owner and layout identities; separate instances sharing one model. */
} drawSprite_t;

typedef struct {
    model_t const *model; /* Server-selected asset; NULL uses the menu default. */
    texture_t const *skin;
    uint16_t interaction; /* Opaque game-owned interaction state, resolved by its renderer. */
    bool hostile; /* Recipient-relative hostility of the hovered entity. */
    bool owned; /* Hovered entity belongs to the local player. */
    bool game; /* Active world presentation requires a server-selected model. */
    vec2_t origin, scroll; /* UI hotspot; scroll components are -1/0/1, positive Y up. */
    color32_t tint;
    uint32_t time; /* Presentation milliseconds; continues while simulation is paused. */
    bool hover; /* A live, selectable world target is under the pointer. */
} drawCursor_t;

typedef struct {
    void (*Init)(uint32_t width, uint32_t height);
    void (*Shutdown)(void);
    void (*RegisterMap)(cstring_t mapFileName);
    void (*SetAssetScope)(cstring_t scope);
    void (*RenderFrame)(viewDef_t const *viewdef);
    texture_t * (*LoadTexture)(cstring_t fileName);
    /* NULL releases the renderer-owned cinematic texture. */
    void (*DrawCinematicFrame)(drawCinematicFrame_t const *frame);
    model_t * (*LoadModel)(cstring_t filename);
    font_t * (*LoadFont)(cstring_t filename, uint32_t size);
    size2_t (*GetWindowSize)(void);
    rect_t (*GetUISceneRect)(void);
    /* The client canvas owns the scene (docs/architecture/ui-canvas.md); the renderer only projects it. */
    void (*SetUIScene)(rect_t const *scene);
    uint32_t (*GetDrawCalls)(void);
    void (*SetWindowSize)(uint32_t width, uint32_t height);
    void (*WindowChanged)(void);
    size2_t (*GetTextureSize)(texture_t const *texture);
    void (*ReleaseTexture)(texture_t *texture);
    void (*ReleaseModel)(model_t *model);
    void (*BeginFrame)(void);
    void (*EndFrame)(void);
    void (*Screenshot)(void);
    void (*DrawChar)(int x, int y, int c);
    void (*DrawString)(int x, int y, cstring_t text);
    void (*DrawCharScaled)(float x, float y, int c, float scale);
    void (*DrawFill)(rect_t const *rect, color32_t color);
    void (*DrawSelectionRect)(rect_t const *rect, color32_t color);
    void (*DrawSelectionCircle)(vec2_t center, float radius, color32_t color);
    void (*DrawRadialSpokes)(vec2_t center, float radius, color32_t color);
    void (*DrawRadialSector)(vec2_t center, float radius, int sector, color32_t color);
    void (*DrawPic)(texture_t const *texture, float x, float y);
    void (*DrawImage)(texture_t const *texture, rect_t const *screen, rect_t const *uv, color32_t color);
    void (*DrawImageEx)(drawImage_t const *drawImage);
    void (*DrawBackdrop)(drawBackdrop_t const *drawBackdrop);
    void (*DrawMinimap)(rect_t const *screen, cstring_t map);
    void (*DrawLoadingIndicator)(rect_t const *rect, uint32_t time, color32_t color);
    void (*DrawSprite)(drawSprite_t const *sprite);
    bool (*DrawCursor)(drawCursor_t const *cursor);
    bool (*SetEntityAnimFrame)(model_t const *model, cstring_t anim, renderEntity_t *entity);
    /* Authored named-sequence duration in milliseconds, when exposed by the model format. */
    bool (*GetModelAnimationDuration)(model_t const *model, cstring_t anim, uint32_t *duration);
    void (*DrawText)(drawText_t const *drawText);
    vec2_t (*GetTextSize)(drawText_t const *drawText);
    bool (*GetModelInfo)(model_t *model, modelInfo_t *info);
    bool (*GetEntityOverheadPosition)(renderEntity_t const *entity, vec3_t *out);
    bool (*GetEntityAttachmentPosition)(renderEntity_t const *entity, cstring_t prefix, vec3_t *out);
    void (*ReleaseEntityCameraEvents)(uintptr_t instance_id);

    void (*DrawBoundingBox)(box3_t const *box, mat4_t const *modelMatrix, mat4_t const *vpMatrix, color32_t color);
    float (*GetHeightAtPoint)(float x, float y);
    void (*StartTerrainDeformation)(terrainDeform_t const *deformation);
    void (*StopTerrainDeformation)(uint32_t id, uint32_t fade_ms);
    void (*StopAllTerrainDeformations)(void);
    float (*GetCameraHeightAtPoint)(float x, float y);
    bool (*CameraUsesTerrainHeight)(void);
    bool (*TraceEntity)(viewDef_t const *viewdef, float x, float y, uint32_t *number);
    bool (*TraceLocation)(viewDef_t const *viewdef, float x, float y, vec3_t *point);
    bool (*TraceCameraPlane)(viewDef_t const *viewdef, float x, float y, vec3_t *point);
    bool (*TraceMinimap)(float x, float y, vec2_t *outWorld);
    bool (*WorldToMinimap)(vec2_t const *world, vec2_t *outScreen);
    uint32_t (*EntitiesInRect)(viewDef_t const *viewdef, rect_t const *rect, uint32_t max, uint32_t *array);

} refExport_t;




refExport_t R_GetAPI(refImport_t imp);

#endif
