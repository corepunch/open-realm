#include "r_local.h"
#include "r_blp.h"
#include "r_game.h"
#include "r_shader.h"
#include "stb/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

#include <SDL2/SDL.h>
#ifdef __EMSCRIPTEN__
#include <emscripten/html5.h>
#endif
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(__APPLE__) && !TARGET_OS_IPHONE && !TARGET_IPHONE_SIMULATOR
/* Forward-declare the Objective-C runtime calls we need without pulling in
 * <objc/objc.h>. macOS only: on iOS there is no NSApplication, and SDL owns
 * the UIApplication lifecycle. */
extern void *objc_getClass(char const *name);
extern void *sel_registerName(char const *str);
extern void *objc_msgSend(void *, void *, ...);
#endif
#if !defined(__APPLE__) && !defined(__EMSCRIPTEN__)
#include <SDL2/SDL_opengl.h>
#endif

refImport_t ri;
struct render_globals tr;

SDL_Window *window;
SDL_GLContext context;
#ifdef __EMSCRIPTEN__
/* Browser GL lives in the main-thread canvas; calls are proxied from the
 * engine pthread rather than routed through SDL/EGL context ownership. */
static EMSCRIPTEN_WEBGL_CONTEXT_HANDLE web_gl_context;
#endif

static bool renderer_shutdown = false;
static bool drawable_dirty;

#ifdef __EMSCRIPTEN__
/* The fullscreen button changes CSS on the DOM thread, not SDL's logical
 * window or the worker-owned OffscreenCanvas backing store. A synthetic
 * window.resize alone cannot reliably update either value in SDL2. Keep the
 * game canvas authoritative for browser-only dimensions, sampled at bounded
 * intervals so resolving UI geometry never requires a main-thread proxy on
 * every frame. Native SDL ownership and resolution handling are unchanged. */
#define WEB_CANVAS_POLL_MS 100
#define WEB_CANVAS_MAX_DIM 16384
static uint32_t web_canvas_poll_time;
static bool web_canvas_polled;

static void R_WebSyncCanvasSize(void) {
    double css_width = 0, css_height = 0;
    int logical_width, logical_height, current_width, current_height;
    int pixel_width, pixel_height, actual_width = 0, actual_height = 0;
    double ratio;
    uint32_t now = SDL_GetTicks();

    if (!window || (web_canvas_polled && (uint32_t)(now - web_canvas_poll_time) < WEB_CANVAS_POLL_MS))
        return;
    web_canvas_polled = true;
    web_canvas_poll_time = now;
    /* The DOM element remains available on the main browser thread even
     * though WebGL rendering was transferred to the engine pthread. */
    if (emscripten_get_element_css_size("#canvas", &css_width, &css_height) != EMSCRIPTEN_RESULT_SUCCESS)
        return;
    if (!(css_width >= 1.0 && css_width <= WEB_CANVAS_MAX_DIM &&
          css_height >= 1.0 && css_height <= WEB_CANVAS_MAX_DIM))
        return;
    logical_width = (int)(css_width + 0.5);
    logical_height = (int)(css_height + 0.5);
    SDL_GetWindowSize(window, &current_width, &current_height);
    if (current_width != logical_width || current_height != logical_height) {
        SDL_SetWindowSize(window, logical_width, logical_height);
        drawable_dirty = true;
    }
    /* Canvas backing pixels are separate from the CSS display box. Apply
     * the correction on the context-owning pthread through Emscripten, NOT
     * HTMLCanvasElement.width/height on the browser main thread. */
    ratio = emscripten_get_device_pixel_ratio();
    if (!(ratio >= 0.5 && ratio <= 4.0)) ratio = 1.0;
    if (css_width * ratio > WEB_CANVAS_MAX_DIM || css_height * ratio > WEB_CANVAS_MAX_DIM)
        ratio = 1.0;
    pixel_width = (int)(css_width * ratio + 0.5);
    pixel_height = (int)(css_height * ratio + 0.5);
    if (emscripten_get_canvas_element_size("#canvas", &actual_width, &actual_height) == EMSCRIPTEN_RESULT_SUCCESS &&
        (actual_width != pixel_width || actual_height != pixel_height)) {
        if (emscripten_set_canvas_element_size("#canvas", pixel_width, pixel_height) == EMSCRIPTEN_RESULT_SUCCESS)
            drawable_dirty = true;
    }
}
#endif

/* SDL's drawable framebuffer. On desktop GL this is id 0; on iOS SDL renders
 * into its own FBO (SDL_uikitopenglview viewFramebuffer, non-zero) and
 * presents whichever renderbuffer is bound, so drawing to 0 draws nowhere.
 * Captured once the context is current (SDL leaves its FBO bound after
 * creation; updateFrame reallocates storage on the same ids across resizes).
 * Every "back to the drawable" site must use R_BindDefaultFramebuffer. */
static GLuint r_default_framebuffer;
void R_BindDefaultFramebuffer(void) { R_Call(glBindFramebuffer, GL_FRAMEBUFFER, r_default_framebuffer); }

#include "r_render_scale.h"
static struct {
    GLuint framebuffer, color, depth, drawable;
    size2_t size, native;
} r_scale;

void R_ShutdownRenderScale(void) {
    if (r_scale.framebuffer) glDeleteFramebuffers(1, &r_scale.framebuffer);
    if (r_scale.color) glDeleteRenderbuffers(1, &r_scale.color);
    if (r_scale.depth) glDeleteRenderbuffers(1, &r_scale.depth);
    memset(&r_scale, 0, sizeof(r_scale));
}

bool R_BeginScaledView(viewDef_t const *view) {
    int percent = atoi(ri.CvarString("r_render_scale", "100"));
    size2_t size = R_RenderScaleSize(tr.drawableSize, percent);
#if defined(__APPLE__) && TARGET_OS_IOS && TARGET_OS_SIMULATOR
    /* Optional Retina UI with the world at SDL point resolution. Explicit
     * percentage scaling, MSAA, and non-Retina drawables keep their behavior. */
    bool points = false;
    if (percent == 100 && !tr.msaa_samples && atoi(ri.CvarString("r_sim_world_points", "0"))) {
        if (view->rdflags & RDF_NOWORLDMODEL) return false;
        size2_t logical = R_GetWindowSize();
        if (logical.width && logical.height &&
            logical.width < tr.drawableSize.width && logical.height < tr.drawableSize.height &&
            (uint64_t)logical.width * tr.drawableSize.height ==
            (uint64_t)logical.height * tr.drawableSize.width) {
            size = logical;
            points = true;
        }
    }
#endif
    /* Small UI portraits stay sharp. Multisampled drawables require a separate resolve. */
    if (tr.msaa_samples || size.width == tr.drawableSize.width) {
        R_ShutdownRenderScale();
        return false;
    }
    if (view->viewport.w < 0.5f || view->viewport.h < 0.5f) return false;
    if (r_scale.size.width != size.width || r_scale.size.height != size.height) {
        R_ShutdownRenderScale();
        /* SDL UIKit presents the bound renderbuffer; restoring only the FBO
         * leaves our depth buffer bound instead of the drawable's color. */
        GLint previous_renderbuffer = 0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &previous_renderbuffer);
        glGenFramebuffers(1, &r_scale.framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, r_scale.framebuffer);
        glGenRenderbuffers(1, &r_scale.color);
        glBindRenderbuffer(GL_RENDERBUFFER, r_scale.color);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, size.width, size.height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, r_scale.color);
        glGenRenderbuffers(1, &r_scale.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, r_scale.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, size.width, size.height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, r_scale.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, (GLuint)previous_renderbuffer);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            R_BindDefaultFramebuffer();
            R_ShutdownRenderScale();
            fprintf(stderr, "Render scale: target unavailable; using native resolution\n");
            return false;
        }
        r_scale.size = size;
#if defined(__APPLE__) && TARGET_OS_IOS && TARGET_OS_SIMULATOR
        if (points) {
            fprintf(stderr, "Render scale: logical points, 3D %ux%u, UI %ux%u\n",
                    size.width, size.height, tr.drawableSize.width, tr.drawableSize.height);
        } else
#endif
        {
            fprintf(stderr, "Render scale: %d%%, 3D %ux%u, UI %ux%u\n", percent,
                    size.width, size.height, tr.drawableSize.width, tr.drawableSize.height);
        }
    }
    r_scale.native = tr.drawableSize;
    r_scale.drawable = r_default_framebuffer;
    glDisable(GL_SCISSOR_TEST);
    GLbitfield clear_mask = GL_DEPTH_BUFFER_BIT;
#if defined(__APPLE__) && TARGET_OS_IOS && TARGET_OS_SIMULATOR
    /* The world normally comes first, immediately after R_BeginFrame's
     * clear. Reuse its clear color instead of downsampling a blank Retina
     * drawable. Retain prior layers for composited views. */
    if (points && R_GetFrameDrawCalls() == 0) {
        clear_mask |= GL_COLOR_BUFFER_BIT;
    } else
#endif
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, r_scale.drawable);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r_scale.framebuffer);
        /* Preserve any earlier background layers behind transparent model scenes. */
        glBlitFramebuffer(0, 0, r_scale.native.width, r_scale.native.height,
                          0, 0, size.width, size.height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    r_default_framebuffer = r_scale.framebuffer;
    R_BindDefaultFramebuffer();
    tr.drawableSize = size;
    glDepthMask(GL_TRUE);
    glClear(clear_mask);
    return true;
}

void R_EndScaledView(viewDef_t const *view) {
    rect_t clip = view->scissor;
    if (!clip.w && !clip.h) clip = (rect_t){0, 0, 1, 1};
    float left = MAX(view->viewport.x, clip.x), bottom = MAX(view->viewport.y, clip.y);
    float right = MIN(view->viewport.x + view->viewport.w, clip.x + clip.w);
    float top = MIN(view->viewport.y + view->viewport.h, clip.y + clip.h);
    tr.drawableSize = r_scale.native;
    r_default_framebuffer = r_scale.drawable;
    R_SetupScissor(&(rect_t){left, bottom, MAX(0, right - left), MAX(0, top - bottom)});
    glBindFramebuffer(GL_READ_FRAMEBUFFER, r_scale.framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r_default_framebuffer);
    glBlitFramebuffer(0, 0, r_scale.size.width, r_scale.size.height,
                      0, 0, tr.drawableSize.width, tr.drawableSize.height, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    R_BindDefaultFramebuffer();
    R_RevertSettings();
}

/* Capture the physical GL drawable; SDL window dimensions are logical points on Retina. */
static void R_Screenshot(void) {
    GLint viewport[4];
    uint32_t width, height;
    int slot;
    char path[512];
    uint8_t *pixels;

    R_Call(glGetIntegerv, GL_VIEWPORT, viewport);
    width = viewport[2] > 0 ? (uint32_t)viewport[2] : 0;
    height = viewport[3] > 0 ? (uint32_t)viewport[3] : 0;
    if (!width || !height) return;
#ifndef _WIN32
    mkdir("screenshots", 0777);
#else
    _mkdir("screenshots");
#endif
    for (slot = 0; slot <= 9999; slot++) {
        snprintf(path, sizeof(path), "screenshots/shot%04d.jpg", slot);
        FILE *file = fopen(path, "rb");
        if (!file) break;
        fclose(file);
    }
    if (slot > 9999) { fprintf(stderr, "Screenshot: no free slot (max 10000)\n"); return; }
    pixels = ri.MemAlloc((long)((size_t)width * height * 3));
    if (!pixels) { fprintf(stderr, "Screenshot: alloc failed\n"); return; }
    {
        uint8_t *rgba = ri.MemAlloc((long)((size_t)width * height * 4));
        if (!rgba) { ri.MemFree(pixels); return; }
        R_Call(glReadPixels, 0, 0, (GLsizei)width, (GLsizei)height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        /* Strip alpha: RGBA → RGB */
        for (uint32_t i = 0; i < width * height; i++) {
            pixels[i*3+0] = rgba[i*4+0];
            pixels[i*3+1] = rgba[i*4+1];
            pixels[i*3+2] = rgba[i*4+2];
        }
        ri.MemFree(rgba);
    }
    stbi_flip_vertically_on_write(1);
    if (stbi_write_jpg(path, (int)width, (int)height, 3, pixels, 90))
        fprintf(stderr, "Wrote %s (%ux%u drawable pixels)\n", path, width, height);
    else
        fprintf(stderr, "Screenshot: write failed for %s\n", path);
    ri.MemFree(pixels);
}

texture_t *R_LoadTextureBLP2(handle_t data, uint32_t filesize);
texture_t *R_LoadTextureDDS(handle_t data, uint32_t filesize);

bool R_IsTexturePCX(handle_t data, uint32_t filesize);
texture_t *R_LoadTexturePCX(handle_t data, uint32_t filesize);

static bool R_PathHasExtension(cstring_t path, cstring_t extension) {
    size_t pathLen;
    size_t extLen;

    if (!path || !extension) {
        return false;
    }
    pathLen = strlen(path);
    extLen = strlen(extension);
    if (pathLen < extLen) {
        return false;
    }
    for (size_t i = 0; i < extLen; i++) {
        char a = path[pathLen - extLen + i];
        char b = extension[i];

        if (a >= 'A' && a <= 'Z') {
            a = (char)(a + 0x20);
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b + 0x20);
        }
        if (a != b) {
            return false;
        }
    }
    return true;
}

static texture_t *R_LoadTextureSTB(handle_t data, uint32_t filesize) {
    int width;
    int height;
    uint8_t *image;
    texture_t *texture;

    if (!data || filesize > INT32_MAX) {
        return NULL;
    }
    image = stbi_load_from_memory((stbi_uc const *)data, (int)filesize, &width, &height, NULL, STBI_rgb_alpha);
    if (!image || width <= 0 || height <= 0) {
        return NULL;
    }

    /* STB already returns RGBA; the old BGRA copy made colors depend on the uploader's OS branch. */
    texture = R_AllocateTexture((uint32_t)width, (uint32_t)height);
    R_LoadTextureMipLevel(texture, &(texMip_t){ image, (uint32_t)width, (uint32_t)height, 0, PIXEL_RGBA });
    stbi_image_free(image);
    return texture;
}

void R_Viewport(rect_t const *viewport) {
    glViewport(viewport->x * tr.drawableSize.width / 800,
               viewport->y * tr.drawableSize.height / 600,
               viewport->w * tr.drawableSize.width / 800,
               viewport->h * tr.drawableSize.height / 600);
}

static texture_t *R_MakePlaceholderTexture(void) {
    enum { SIZE = 16 };
    color32_t pixels[SIZE * SIZE];
    texture_t *texture = R_AllocateTexture(SIZE, SIZE);

    FOR_LOOP(y, SIZE) FOR_LOOP(x, SIZE) {
        bool const checker = ((x ^ y) & 1) != 0;
        pixels[y * SIZE + x] = checker ? MAKE(color32_t, 255, 0, 255, 255)
                                        : MAKE(color32_t, 0, 0, 0, 255);
    }
    R_LoadTextureMipLevel(texture, &(texMip_t){ pixels, SIZE, SIZE, 0, PIXEL_RGBA });
    return texture;
}

texture_t *R_AllocateSinglePixelTexture(int color) {
    texture_t *texture = R_AllocateTexture(1, 1);
    R_LoadTextureMipLevel(texture, &(texMip_t){ &color, 1, 1, 0, PIXEL_RGBA });
    return texture;
}

static float R_SmoothStep(float edge0, float edge1, float x) {
    float t = (x - edge0) / (edge1 - edge0);
    t = MAX(0.0f, MIN(1.0f, t));
    return t * t * (3.0f - 2.0f * t);
}

texture_t *R_MakeLoadingIndicatorTexture(void) {
    enum { TEXTURE_SIZE = 128 };
    /* Keep the procedural pixel buffer off the limited WASM pthread stack. */
    color32_t *pixels = ri.MemAlloc(sizeof(*pixels) * TEXTURE_SIZE * TEXTURE_SIZE);
    texture_t *texture = R_AllocateTexture(TEXTURE_SIZE, TEXTURE_SIZE);

    FOR_LOOP(y, TEXTURE_SIZE) {
        FOR_LOOP(x, TEXTURE_SIZE) {
            float const fx = 1.0f - ((float)x + 0.5f) / (float)TEXTURE_SIZE * 2.0f;
            float const fy = ((float)y + 0.5f) / (float)TEXTURE_SIZE * 2.0f - 1.0f;
            float const distance = sqrtf(fx * fx + fy * fy);
            float angle = atan2f(fy, fx) / (float)(M_PI * 2.0);
            float const outer = 0.92f;
            float const inner = outer * 0.68f;
            float const edge = 0.035f;
            float const ring = R_SmoothStep(inner - edge, inner, distance) *
                               (1.0f - R_SmoothStep(outer, outer + edge, distance));
            uint8_t alpha;

            if (angle < 0.0f) {
                angle += 1.0f;
            }
            alpha = (uint8_t)(255.0f * ring * angle);
            pixels[y * TEXTURE_SIZE + x] = MAKE(color32_t, 255, 255, 255, alpha);
        }
    }
    R_LoadTextureMipLevel(texture, &(texMip_t){ pixels, TEXTURE_SIZE, TEXTURE_SIZE, 0, PIXEL_RGBA });
    ri.MemFree(pixels);
    return texture;
}

/* WoW archives do not contain Warcraft III's selection-circle assets. */
texture_t *R_MakeSelectionCircleTexture(void) {
    enum { TEXTURE_SIZE = 128 };
    /* Keep the procedural pixel buffer off the limited WASM pthread stack. */
    color32_t *pixels = ri.MemAlloc(sizeof(*pixels) * TEXTURE_SIZE * TEXTURE_SIZE);
    texture_t *texture = R_AllocateTexture(TEXTURE_SIZE, TEXTURE_SIZE);

    FOR_LOOP(y, TEXTURE_SIZE) FOR_LOOP(x, TEXTURE_SIZE) {
        float fx = ((float)x + 0.5f) / TEXTURE_SIZE * 2.0f - 1.0f;
        float fy = ((float)y + 0.5f) / TEXTURE_SIZE * 2.0f - 1.0f;
        float distance = sqrtf(fx * fx + fy * fy);
        float outer = 0.92f, inner = 0.78f, edge = 0.035f;
        float ring = R_SmoothStep(inner - edge, inner, distance) *
                     (1.0f - R_SmoothStep(outer, outer + edge, distance));
        pixels[y * TEXTURE_SIZE + x] = MAKE(color32_t, 255, 255, 255, (uint8_t)(ring * 255.0f));
    }
    R_LoadTextureMipLevel(texture, &(texMip_t){ pixels, TEXTURE_SIZE, TEXTURE_SIZE, 0, PIXEL_RGBA });
    ri.MemFree(pixels);
    return texture;
}

static texture_t *R_MakeBlobShadowTexture(void) {
    enum { TEXTURE_SIZE = 64 };
    /* Keep the procedural pixel buffer off the limited WASM pthread stack. */
    color32_t *pixels = ri.MemAlloc(sizeof(*pixels) * TEXTURE_SIZE * TEXTURE_SIZE);
    texture_t *texture = R_AllocateTexture(TEXTURE_SIZE, TEXTURE_SIZE);

    FOR_LOOP(y, TEXTURE_SIZE) {
        FOR_LOOP(x, TEXTURE_SIZE) {
            float const fx = ((float)x + 0.5f) / (float)TEXTURE_SIZE * 2.0f - 1.0f;
            float const fy = ((float)y + 0.5f) / (float)TEXTURE_SIZE * 2.0f - 1.0f;
            float const distance = sqrtf(fx * fx + fy * fy);
            float const alpha = 1.0f - R_SmoothStep(0.25f, 1.0f, distance);

            pixels[y * TEXTURE_SIZE + x] = MAKE(color32_t, 255, 255, 255, (uint8_t)(alpha * 255.0f));
        }
    }

    R_LoadTextureMipLevel(texture, &(texMip_t){ pixels, TEXTURE_SIZE, TEXTURE_SIZE, 0, PIXEL_RGBA });
    ri.MemFree(pixels);
    return texture;
}

static texture_t *R_LoadTexturePath(cstring_t textureFilename, bool *found) {
    texture_t *texture = R_FindLoadedTexture(textureFilename);
    void *buffer = NULL;
    PATHSTR load_path;
    int fileSize;

    if (texture) {
        if (found) *found = true;
        return texture;
    }
    fileSize = R_ReadTextureFile(textureFilename, load_path, &buffer);
    if (fileSize < 0 || !buffer) {
        if (found) *found = false;
        return NULL;
    }
    if (found) *found = true;
    switch (*(uint32_t *)buffer) {
        case ID_BLP1:
            texture = R_LoadTextureBLP1Named(buffer, fileSize, textureFilename);
            break;
        case ID_BLP2:
            texture = R_LoadTextureBLP2(buffer, fileSize);
            break;
        case ID_DDS:
            texture = R_LoadTextureDDS(buffer, fileSize);
            break;
        default:
            if (R_IsTexturePCX(buffer, fileSize) || R_PathHasExtension(load_path, ".pcx")) {
                texture = R_LoadTexturePCX(buffer, fileSize);
            } else if (R_PathHasExtension(load_path, ".tga")) {
                texture = R_LoadTextureSTB(buffer, fileSize);
            }
            if (!texture) {
                fprintf(stderr, "Unknown texture format %.4s in file %s\n", (string_t)buffer, load_path);
            }
            break;
    }
    ri.FS_FreeFile(buffer);
    if (!texture) texture = tr.texture[TEX_PLACEHOLDER];
    R_CacheLoadedTexture(textureFilename, texture);
    return texture;
}

texture_t *R_LoadTexture(cstring_t textureFilename) {
    assetCandidates_t candidates;
    texture_t *texture;
    bool found = false;

    if (!textureFilename || !*textureFilename) return tr.texture[TEX_PLACEHOLDER];
    R_AssetCandidates(textureFilename, &candidates);
    FOR_LOOP(i, candidates.count) {
        texture = R_LoadTexturePath(candidates.path[i], &found);
        if (!found) continue;
        /* Later lookups of a map-scoped name must not search the archives again. */
        if (i && candidates.scoped) R_CacheLoadedTexture(candidates.path[0], texture);
        return texture;
    }
    /* Missing registrations are resident too: repeated draw paths must not search every MPQ again. */
    fprintf(stderr, "R_LoadTexture: not found: %s\n", textureFilename);
    R_CacheLoadedTexture(textureFilename, tr.texture[TEX_PLACEHOLDER]);
    if (candidates.scoped) R_CacheLoadedTexture(candidates.path[0], tr.texture[TEX_PLACEHOLDER]);
    return tr.texture[TEX_PLACEHOLDER];
}

rendertarget_t *R_AllocateRenderTexture(GLsizei width,
                        GLsizei height,
                        GLenum format,
                        GLenum type,
                        GLenum attachment)
{
    rendertarget_t *rt = ri.MemAlloc(sizeof(rendertarget_t));
    R_Call(glGenFramebuffers, 1, &rt->buffer);
    R_Call(glGenTextures, 1, &rt->texture);
    R_Call(glBindFramebuffer, GL_FRAMEBUFFER, rt->buffer);
    R_BindGLTexture(GL_TEXTURE_2D, rt->texture);
    R_Call(glTexParameteri, GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    R_Call(glTexParameteri, GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    R_Call(glTexImage2D, GL_TEXTURE_2D, 0, format, width, height, 0, format, type, NULL);
    R_Call(glFramebufferTexture2D, GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D, rt->texture, 0);
    if (attachment == GL_COLOR_ATTACHMENT0) {
        glClear(GL_COLOR_BUFFER_BIT);
    }
    R_BindDefaultFramebuffer();
    return rt;
}

void R_ReleaseRenderTexture(rendertarget_t *rt) {
    if (!rt) {
        return;
    }
    if (rt->buffer) {
        glDeleteFramebuffers(1, &rt->buffer);
        rt->buffer = 0;
    }
    if (rt->texture) {
        R_DeleteGLTextures(1, &rt->texture);
        rt->texture = 0;
    }
    ri.MemFree(rt);
}

void R_SetupGL(bool drawLight) {
    size2_t const window = R_GetWindowSize();
    
    mat4_t model_matrix;
    mat3_t normal_matrix;
    mat4_t ui_matrix;

    Matrix4_identity(&model_matrix);
    R_SetupTextureMatrix();
    Matrix4_ortho(&ui_matrix, 0.0f, window.width, window.height, 0.0f, 0.0f, 100.0f);

    Matrix3_normal(&normal_matrix, &model_matrix);

    R_Call(glEnable, GL_CULL_FACE);
    R_Call(glCullFace, GL_BACK);
    
    GLfloat const *viewProjectionMatrix =
#ifdef USE_SHADOWMAPS
        drawLight ? tr.viewDef.lightMatrix.v :
#endif
        tr.viewDef.viewProjectionMatrix.v;

    memcpy(&tr.shader_default.state.viewProjection, viewProjectionMatrix, (1) * sizeof(mat4_t));
    tr.shader_default.state.textureMatrix = tr.viewDef.textureMatrix;
    tr.shader_default.state.model = model_matrix;
    tr.shader_default.state.lightMatrix = tr.viewDef.lightMatrix;
    tr.shader_default.state.normalMatrix = normal_matrix;
    tr.shader_default.state.baseColor = (vec4_t){ 1.0f, 1.0f, 1.0f, 1.0f };

    tr.shader_ui.state.viewProjection = ui_matrix;
    tr.shader_ui.state.model = model_matrix;
    
    R_Call(glEnable, GL_DEPTH_TEST);
    R_Call(glDepthMask, GL_TRUE);
    R_Call(glDepthFunc, GL_LEQUAL);

#ifdef USE_SHADOWMAPS
    if (drawLight) {
        R_Call(glViewport, 0, 0, SHADOW_TEXSIZE, SHADOW_TEXSIZE);
        R_Call(glScissor, 0, 0, SHADOW_TEXSIZE, SHADOW_TEXSIZE);
        R_Call(glBindFramebuffer, GL_FRAMEBUFFER, tr.rt[RT_DEPTHMAP]->buffer);
        R_Call(glDepthMask, GL_TRUE);
        R_Call(glClear, GL_DEPTH_BUFFER_BIT);
    } else {
        R_BindDefaultFramebuffer();
        R_ActiveTexture(GL_TEXTURE1);
        R_BindGLTexture(GL_TEXTURE_2D, tr.rt[RT_DEPTHMAP]->texture);
    }
#else
    (void)drawLight;
    R_BindDefaultFramebuffer();
#endif
}

static cstring_t R_GLString(GLenum name) {
    GLubyte const *value = glGetString(name);
    return value ? (cstring_t)value : "unknown";
}

static void R_PrintGLExtensions(void) {
    GLint num_extensions = 0;

    glGetIntegerv(GL_NUM_EXTENSIONS, &num_extensions);
    fprintf(stderr, "GL_EXTENSIONS:");
    FOR_LOOP(i, num_extensions) {
        GLubyte const *extension = glGetStringi(GL_EXTENSIONS, i);
        if (extension) {
            fprintf(stderr, " %s", extension);
        }
    }
    fprintf(stderr, "\n\n");
}

static void R_PrintDisplayModes(void) {
    int num_modes = SDL_GetNumDisplayModes(0);

    fprintf(stderr, "SDL display modes:\n");
    if (num_modes <= 0) {
        fprintf(stderr, " - none reported\n");
        return;
    }

    FOR_LOOP(i, num_modes) {
        SDL_DisplayMode mode;
        if (SDL_GetDisplayMode(0, i, &mode) != 0) {
            continue;
        }
        fprintf(stderr,
                " - Mode %2d: %dx%d@%d\n",
                i,
                mode.w,
                mode.h,
                mode.refresh_rate);
    }
}

static int r_swapinterval = -999;

static bool R_VideoHidden(void) {
    return R_CvarEnabled("vid_hidden", "0");
}

static bool R_VideoNative(void) {
    return R_CvarEnabled("vid_native", "0") && !R_VideoHidden();
}

static bool R_VideoFullscreen(void) {
    return R_CvarEnabled("vid_fullscreen", "0") && !R_VideoHidden();
}

static bool R_GetDesktopMode(SDL_DisplayMode *mode) {
    if (!mode) {
        return false;
    }
    memset(mode, 0, sizeof(*mode));
    if (SDL_GetDesktopDisplayMode(0, mode) != 0 || mode->w <= 0 || mode->h <= 0) {
        fprintf(stderr, "Video: could not query desktop mode: %s\n", SDL_GetError());
        return false;
    }
    return true;
}

static void R_ResolveInitialWindowSize(uint32_t *width, uint32_t *height) {
    SDL_DisplayMode desktop;

    if (!width || !height || !R_VideoNative()) {
        return;
    }
    if (!R_GetDesktopMode(&desktop)) {
        fprintf(stderr,
                "Video: native mode unavailable; using vid_mode fallback %ux%u\n",
                (unsigned)*width,
                (unsigned)*height);
        return;
    }
    *width = (uint32_t)desktop.w;
    *height = (uint32_t)desktop.h;
    fprintf(stderr,
            "Video: native desktop mode %ux%u@%d\n",
            (unsigned)*width,
            (unsigned)*height,
            desktop.refresh_rate);
}

static bool R_SetExclusiveDisplayMode(uint32_t width, uint32_t height) {
    SDL_DisplayMode target = { 0 };
    SDL_DisplayMode closest;
    int display_index;

    if (!window) {
        return false;
    }
    display_index = SDL_GetWindowDisplayIndex(window);
    if (display_index < 0) {
        fprintf(stderr, "Video: could not determine window display: %s\n", SDL_GetError());
        return false;
    }
    target.w = (int)width;
    target.h = (int)height;
    memset(&closest, 0, sizeof(closest));
    if (!SDL_GetClosestDisplayMode(display_index, &target, &closest) ||
        closest.w != (int)width || closest.h != (int)height) {
        fprintf(stderr,
                "Video: no exact fullscreen mode for %ux%u; keeping windowed mode\n",
                (unsigned)width,
                (unsigned)height);
        return false;
    }
    if (SDL_SetWindowDisplayMode(window, &closest) != 0) {
        fprintf(stderr,
                "Video: could not set fullscreen display mode %ux%u: %s\n",
                (unsigned)width,
                (unsigned)height,
                SDL_GetError());
        return false;
    }
    return true;
}

/* Fullscreen transitions are not guaranteed to leave the SDL drawable at its
 * final size before renderer initialization continues.  An affected X11 run
 * reported a work-area-sized drawable at startup while the requested desktop
 * mode was larger.  Client/UI code queries the SDL window size live, while
 * renderer draw/scissor math uses this cached drawable size, so tolerate any
 * later SDL drawable correction when the client receives a relevant SDL
 * window/display event. */
static bool R_RefreshDrawableSize(cstring_t reason) {
    int drawable_width = 0, drawable_height = 0;
    int window_width = 0, window_height = 0;
    uint32_t old_width, old_height;

    if (!window) return false;
#ifdef __EMSCRIPTEN__
    /* SDL's cached drawable can retain the old fullscreen dimensions after
     * HTML fullscreen. The worker canvas element is the render target. */
    if (emscripten_get_canvas_element_size("#canvas", &drawable_width, &drawable_height) != EMSCRIPTEN_RESULT_SUCCESS)
        return false;
#else
    SDL_GL_GetDrawableSize(window, &drawable_width, &drawable_height);
#endif
    if (drawable_width <= 0 || drawable_height <= 0) return false;
    if (tr.drawableSize.width == (uint32_t)drawable_width &&
        tr.drawableSize.height == (uint32_t)drawable_height) {
        return false;
    }

    old_width = tr.drawableSize.width;
    old_height = tr.drawableSize.height;
    tr.drawableSize.width = (uint32_t)drawable_width;
    tr.drawableSize.height = (uint32_t)drawable_height;

    /* The GL context is current whenever this is called after initialization.
     * Reset the full viewport immediately; later world/UI passes may narrow it
     * as usual. */
    if (old_width && old_height) {
        R_Call(glViewport, 0, 0, drawable_width, drawable_height);
        /* Scissor state survives frame boundaries.  If the drawable grows,
         * leaving the previous full-frame scissor in place would clip the
         * newly exposed strip and can also limit the next glClear(). */
        R_Call(glScissor, 0, 0, drawable_width, drawable_height);
    }

    if (old_width && old_height) {
        SDL_GetWindowSize(window, &window_width, &window_height);
        fprintf(stderr,
                "Video: drawable size changed (%s) window=%dx%d drawable=%ux%u -> %dx%d\n",
                reason ? reason : "unknown",
                window_width, window_height,
                (unsigned)old_width, (unsigned)old_height,
                drawable_width, drawable_height);
    }
    return true;
}

static void R_ApplyVideoMode(uint32_t width, uint32_t height) {
    bool native = R_VideoNative();
    bool fullscreen = R_VideoFullscreen();
    Uint32 fullscreen_flag = 0;
    int actual_width = 0;
    int actual_height = 0;

    if (!window || width == 0 || height == 0) {
        return;
    }

    /* Return to windowed mode before changing size/display mode. This keeps
     * runtime vid_apply transitions deterministic across SDL backends. */
    if (SDL_SetWindowFullscreen(window, 0) != 0) {
        fprintf(stderr, "Video: could not leave fullscreen mode: %s\n", SDL_GetError());
    }
    SDL_SetWindowDisplayMode(window, NULL);

    if (native) {
        SDL_DisplayMode desktop;
        if (R_GetDesktopMode(&desktop)) {
            width = (uint32_t)desktop.w;
            height = (uint32_t)desktop.h;
        }
    }

    SDL_SetWindowSize(window, (int)width, (int)height);
    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);

    if (fullscreen) {
        if (native) {
            fullscreen_flag = SDL_WINDOW_FULLSCREEN_DESKTOP;
        } else if (R_SetExclusiveDisplayMode(width, height)) {
            fullscreen_flag = SDL_WINDOW_FULLSCREEN;
        }
        if (fullscreen_flag && SDL_SetWindowFullscreen(window, fullscreen_flag) != 0) {
            fprintf(stderr,
                    "Video: fullscreen request failed for %ux%u: %s; keeping windowed mode\n",
                    (unsigned)width,
                    (unsigned)height,
                    SDL_GetError());
            fullscreen_flag = 0;
            SDL_SetWindowDisplayMode(window, NULL);
        }
    }

    SDL_GetWindowSize(window, &actual_width, &actual_height);
    fprintf(stderr,
            "Video mode applied: %s%s %dx%d\n",
            native ? "native " : "",
            fullscreen_flag ? "fullscreen" : "windowed",
            actual_width,
            actual_height);
}

/* Apply console changes without repeating the expensive Cocoa/Metal swap-interval call every frame. */
static void R_UpdateSwapInterval(void) {
    int requested = atoi(ri.CvarString ? ri.CvarString("r_vsync", "0") : "0");
    requested = MAX(0, MIN(1, requested));
    if (requested == r_swapinterval) return;
    r_swapinterval = requested;
#ifdef __EMSCRIPTEN__
    /* Browser frame scheduling begins after renderer initialization. */
    return;
#else
    if (SDL_GL_SetSwapInterval(requested) != 0)
        fprintf(stderr, "OpenGL: r_vsync %d unavailable: %s\n", requested, SDL_GetError());
    else
        fprintf(stderr, "OpenGL: vsync=%d\n", SDL_GL_GetSwapInterval());
#endif
}

void R_InitRenderer(uint32_t width, uint32_t height) {
    renderer_shutdown = false;
    R_ResetShaderBinding(true);
    r_swapinterval = -999;
    bool gl_current = false;
    int requested_msaa = BZ_MSAA_SAMPLES;
    SDL_version sdl_version;

#if defined(__APPLE__) && !TARGET_OS_IPHONE && !TARGET_IPHONE_SIMULATOR
    /* On macOS, SDL_Init(SDL_INIT_VIDEO) calls [NSApp finishLaunching] which
     * activates the process regardless of window visibility.  Set the policy
     * to Prohibited first so the app never appears in the Dock or takes focus.
     * NSApplicationActivationPolicyProhibited = 2. */
    if (atoi(ri.CvarString("vid_hidden", "0"))) {
        void *ns_app = ((void *(*)(void *, void *))objc_msgSend)(
            objc_getClass("NSApplication"),
            sel_registerName("sharedApplication"));
        ((int(*)(void *, void *, long))objc_msgSend)(
            ns_app,
            sel_registerName("setActivationPolicy:"),
            2L /* NSApplicationActivationPolicyProhibited */);
    }
#endif
#if defined(__APPLE__) && TARGET_OS_IOS && defined(SDL_HINT_IOS_HIDE_HOME_INDICATOR)
    /* HUD health and inventory extend under the home indicator. Use the
     * system's idle auto-hide on the local touch profile only; respect
     * an explicit SDL setting and never intercept OS navigation. */
    if (atoi(ri.CvarString("cl_touch_orders", "0")))
        SDL_SetHintWithPriority(SDL_HINT_IOS_HIDE_HOME_INDICATOR, "1", SDL_HINT_DEFAULT);
#endif
    SDL_Init(SDL_INIT_VIDEO);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_ACCELERATED_VISUAL, 1);
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
#ifdef SC2
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
#endif
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
#ifdef BZ_GL_ES3
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, requested_msaa ? 1 : 0);
    SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, requested_msaa);
#if defined(__ANDROID__) || (defined(__APPLE__) && (TARGET_OS_IPHONE || TARGET_IPHONE_SIMULATOR))
    /* EGL-style drivers build the drawable from these attributes; the window
     * system provides no implicit depth buffer as desktop GL does, while the
     * renderer clears and depth-tests unconditionally. */
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
#endif

    fprintf(stderr, "Video initialization.\n");
    SDL_GetVersion(&sdl_version);
    fprintf(stderr,
            "SDL version is: %d.%d.%d\n",
            sdl_version.major,
            sdl_version.minor,
            sdl_version.patch);
    fprintf(stderr, "SDL video driver is \"%s\".\n", SDL_GetCurrentVideoDriver());
    /* The full SDL mode list is diagnostic output, previously printed on every startup. */
    if (atoi(ri.CvarString("vid_modes", "0"))) R_PrintDisplayModes();
    R_ResolveInitialWindowSize(&width, &height);
    fprintf(stderr, "Video initialized.\n\n");
    
    fprintf(stderr, "Refresher initialization.\n");
    Uint32 win_vis = R_VideoHidden() ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN;
#if !defined(__APPLE__) || !TARGET_OS_SIMULATOR
    win_vis |= SDL_WINDOW_ALLOW_HIGHDPI;
#else
    /* Software GLES in Simulator: use points rather than 3x Retina pixels. */
    if (atoi(ri.CvarString("r_sim_retina", "0"))) win_vis |= SDL_WINDOW_ALLOW_HIGHDPI;
#endif
    window = SDL_CreateWindow("", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, SDL_WINDOW_OPENGL | win_vis | SDL_WINDOW_RESIZABLE);
#ifdef __EMSCRIPTEN__
    /* WasmFS OPFS uses a worker. SDL owns window/input but not GL creation:
     * use the canvas transferred to this worker, with no synchronous GL proxy
     * to the browser thread (which can recursively lock during GL setup). */
    web_gl_context = 0;
    if (window) {
        EmscriptenWebGLContextAttributes attributes;
        emscripten_webgl_init_context_attributes(&attributes);
        attributes.majorVersion = 2;
        attributes.minorVersion = 0;
        /* Nothing reads destination alpha from the drawable, but the page composites it: opaque layers keep
         * their texture alpha, and Base.blp's zero-alpha mips showed the canvas background as black (#660). */
        attributes.alpha = EM_FALSE;
        attributes.depth = EM_TRUE;
        attributes.stencil = EM_FALSE;
        attributes.antialias = requested_msaa > 0;
        attributes.explicitSwapControl = EM_TRUE;
        attributes.proxyContextToMainThread = EMSCRIPTEN_WEBGL_CONTEXT_PROXY_DISALLOW;
        web_gl_context = emscripten_webgl_create_context("#canvas", &attributes);
    }
    if (web_gl_context > 0 &&
        emscripten_webgl_make_context_current(web_gl_context) == EMSCRIPTEN_RESULT_SUCCESS) {
        gl_current = true;
        r_swapinterval = 0;
        GLint drawable_binding = 0;
        R_Call(glGetIntegerv, GL_FRAMEBUFFER_BINDING, &drawable_binding);
        r_default_framebuffer = (GLuint)drawable_binding;
    } else {
        fprintf(stderr, "OpenRealm browser: WebGL 2 context creation failed (%d)\n", (int)web_gl_context);
    }
#else
    context = window ? SDL_GL_CreateContext(window) : NULL;
    if (!context && requested_msaa) {
        fprintf(stderr, "OpenGL: %dx MSAA context unavailable (%s); retrying without MSAA\n", requested_msaa, SDL_GetError());
        if (window) SDL_DestroyWindow(window);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
        SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
        window = SDL_CreateWindow("", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, SDL_WINDOW_OPENGL | win_vis | SDL_WINDOW_RESIZABLE);
        context = window ? SDL_GL_CreateContext(window) : NULL;
    }
    if (context && SDL_GL_MakeCurrent(window, context) == 0) {
        GLint drawable_binding = 0;
        gl_current = true;
        R_UpdateSwapInterval();
        /* Capture SDL's drawable FBO while it is still bound (creation leaves
         * it bound; see r_default_framebuffer). Desktop queries back 0. */
        R_Call(glGetIntegerv, GL_FRAMEBUFFER_BINDING, &drawable_binding);
        r_default_framebuffer = (GLuint)drawable_binding;
    } else {
        fprintf(stderr, "ref_gl::R_Init() - could not make GL context current: %s\n", SDL_GetError());
    }
#endif /* __EMSCRIPTEN__ */

    R_ApplyVideoMode(width, height);
    R_RefreshDrawableSize("initial");
    fprintf(stderr, "Refresh: OpenWarcraft3 OpenGL Refresher\n");
    fprintf(stderr, "Client: OpenWarcraft3\n\n");
    fprintf(stderr, "Drawable size: %dx%d\n\n", tr.drawableSize.width, tr.drawableSize.height);
    if (gl_current) {
        GLint sample_buffers = 0, samples = 0;
        int sdl_buffers = 0, sdl_samples = 0;
        SDL_GL_GetAttribute(SDL_GL_MULTISAMPLEBUFFERS, &sdl_buffers);
        SDL_GL_GetAttribute(SDL_GL_MULTISAMPLESAMPLES, &sdl_samples);
        R_Call(glGetIntegerv, GL_SAMPLE_BUFFERS, &sample_buffers);
        R_Call(glGetIntegerv, GL_SAMPLES, &samples);
        tr.msaa_samples = R_MsaaActiveSamples(sample_buffers, samples);
        fprintf(stderr, "OpenGL setting:\n");
        fprintf(stderr, "GL_VENDOR: %s\n", R_GLString(GL_VENDOR));
        fprintf(stderr, "GL_RENDERER: %s\n", R_GLString(GL_RENDERER));
        fprintf(stderr, "GL_VERSION: %s\n", R_GLString(GL_VERSION));
        fprintf(stderr, "GL_SHADING_LANGUAGE_VERSION: %s\n", R_GLString(GL_SHADING_LANGUAGE_VERSION));
        fprintf(stderr, "MSAA: requested=%dx SDL=%d/%d GL=%d/%d active=%dx alpha-key=%s\n",
                requested_msaa, sdl_buffers, sdl_samples, sample_buffers, samples, tr.msaa_samples,
#ifdef BZ_USE_MSAA
                tr.msaa_samples ? "alpha-to-coverage" : "blended fallback");
#else
                "hard discard");
#endif
        fprintf(stderr, "Bone palette: %u matrices fixed; shader compile/link validates support\n", BZ_BONE_PALETTE_MAX);
        R_PrintGLExtensions();
        R_InitTextureFormats();
    }
    
//    m3 = R_LoadModel("Assets\\Units\\Terran\\SpecialOpsDropship\\SpecialOpsDropship.m3");
//    R_LoadModel("Assets\\Units\\Terran\\MarineTychus\\MarineTychus.m3");
//    R_LoadModel("Assets\\Units\\Zerg\\Queen\\Queen.m3");
    
    R_LoadAssets();

    R_LoadBuiltinShaders();
    fprintf(stderr, "Loading shaders succeeded.\n");

    tr.buffer[RBUF_TEMP1] = R_MakeVertexArrayObject(NULL, 0);
    tr.texture[TEX_WHITE] = R_AllocateSinglePixelTexture(0xffffffff);
    tr.texture[TEX_BLACK] = R_AllocateSinglePixelTexture(0xff000000);
    tr.texture[TEX_PLACEHOLDER] = R_MakePlaceholderTexture();
    tr.texture[TEX_BLOB_SHADOW] = R_MakeBlobShadowTexture();
    tr.texture[TEX_LOADING_INDICATOR] = R_MakeLoadingIndicatorTexture();
    tr.texture[TEX_FONT] = R_MakeSysFontTexture();
#ifdef USE_SHADOWMAPS
    tr.rt[RT_DEPTHMAP] = R_AllocateRenderTexture(SHADOW_TEXSIZE, SHADOW_TEXSIZE, GL_DEPTH_COMPONENT, GL_FLOAT, GL_DEPTH_ATTACHMENT);
#endif
    R_Call(glDisable, GL_DEPTH_TEST);
    R_Call(glClearColor, 0.0, 0.0, 0.0, 1.0);
    R_Call(glViewport, 0, 0, tr.drawableSize.width, tr.drawableSize.height);
    R_InitParticles();
    R_Init();
    fprintf(stderr, "Refresher initialized.\n\n");
}

/* Alpha-key shader variants discard without MSAA and convert alpha to sample coverage with it. */
void R_SetAlphaKeyState(bool enabled) {
    if (!enabled) {
        R_Call(glDisable, GL_SAMPLE_ALPHA_TO_COVERAGE);
        return;
    }
#ifdef BZ_USE_MSAA
#ifdef USE_SHADOWMAPS
    if (tr.render_phase == RENDER_PHASE_LIGHTS) {
        /* TODO: Single-sample shadow targets need multisample depth coverage before alpha-key shadows can use ATOC. */
        R_Call(glDisable, GL_SAMPLE_ALPHA_TO_COVERAGE);
        R_Call(glEnable, GL_BLEND);
        R_Call(glBlendFunc, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        R_Call(glDepthMask, GL_FALSE);
        return;
    }
#endif
    if (tr.msaa_samples) {
        R_Call(glDisable, GL_BLEND);
        R_Call(glEnable, GL_SAMPLE_ALPHA_TO_COVERAGE);
        R_Call(glDepthMask, GL_TRUE);
        R_Call(glBlendFunc, GL_ONE, GL_ZERO);
    } else {
        R_Call(glDisable, GL_SAMPLE_ALPHA_TO_COVERAGE);
        R_Call(glEnable, GL_BLEND);
        R_Call(glBlendFunc, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        R_Call(glDepthMask, GL_FALSE);
    }
#else
    R_Call(glDisable, GL_SAMPLE_ALPHA_TO_COVERAGE);
    R_Call(glDisable, GL_BLEND);
    R_Call(glBlendFunc, GL_ONE, GL_ZERO);
    R_Call(glDepthMask, GL_TRUE);
#endif
}

void R_ShutdownRenderer(void) {
    if (renderer_shutdown) {
        return;
    }
    renderer_shutdown = true;
    R_ProfileShutdown();
    R_ClearEntityCameraParticleScenes();
    R_ShutdownRenderScale();
    R_ShutdownModels();
    R_Shutdown();
    R_ShutdownModelShader();
    R_ShutdownBuiltinShaders();
    R_ShutdownFonts();
    
    R_ShutdownFogOfWar();
    R_ShutdownParticles();
    R_DrawCinematicFrame(NULL);
    SAFE_DELETE(tr.minimap, R_ReleaseTexture);
    R_ShutdownTextureCache();
    R_ShutdownDrawBufferInstanced();
    R_ResetShaderBinding(true);
    
#ifdef __EMSCRIPTEN__
    if (web_gl_context > 0) {
        emscripten_webgl_make_context_current(0);
        emscripten_webgl_destroy_context(web_gl_context);
        web_gl_context = 0;
    }
#else
    SDL_GL_DeleteContext(context);
#endif
    SDL_DestroyWindow(window);
    SDL_Quit();
}

void R_SetupViewport(rect_t const *r) {
    R_Call(glViewport,
           r->x * tr.drawableSize.width,
           r->y * tr.drawableSize.height,
           r->w * tr.drawableSize.width,
           r->h * tr.drawableSize.height);
}

void R_SetupScissor(rect_t const *r) {
    R_Call(glEnable, GL_SCISSOR_TEST);
    R_Call(glScissor,
           r->x * tr.drawableSize.width,
           r->y * tr.drawableSize.height,
           r->w * tr.drawableSize.width,
           r->h * tr.drawableSize.height);
}

void R_RevertSettings(void) {
    R_SetupViewport(&(rect_t){0,0,1,1});
    R_SetupScissor(&(rect_t){0,0,1,1});
}

void R_DrawSky(void) {
    renderEntity_t sky;
    uint32_t rdflags;

    if (!tr.viewDef.skyModel || (tr.viewDef.rdflags & RDF_NOWORLDMODEL)) return;
    sky = (renderEntity_t){
        .origin = tr.viewDef.camerastate[0].eye,
        .model = tr.viewDef.skyModel,
        .flags = RF_NO_LIGHTING | RF_NO_FOGOFWAR | RF_NO_SHADOW,
        .scale = 1.0f,
    };
    /* Warsmash keeps the sky on MDX sequence 0 and advances it with render time.
     * Games without an indexed sequence selector simply leave the zero pose. */
    R_SetEntityAnimFrame(sky.model, "#0", &sky);
    rdflags = tr.viewDef.rdflags;
    tr.viewDef.rdflags |= RDF_NOFRUSTUMCULL;
    R_Call(glDepthMask, GL_FALSE);
    R_Call(glDisable, GL_DEPTH_TEST);
    R_RenderModel(&sky);
    R_Call(glEnable, GL_DEPTH_TEST);
    R_Call(glDepthMask, GL_TRUE);
    tr.viewDef.rdflags = rdflags;
}

#ifdef USE_SHADOWMAPS
void R_RenderShadowMap(void) {
    tr.render_phase = RENDER_PHASE_LIGHTS;
    R_SetupGL(true);
    /* Bias depth writes away from receivers; the old unbiased pass made each terrain triangle shadow itself. */
    R_Call(glEnable, GL_POLYGON_OFFSET_FILL);
    R_Call(glPolygonOffset, 2.0f, 4.0f);
    R_BindTexture(tr.texture[TEX_SHADOWMAP], 1);
    R_DrawWorld();
    R_DrawTerrainShadows();
    R_DrawEntities();
    R_Call(glDisable, GL_POLYGON_OFFSET_FILL);
    R_Call(glPolygonOffset, 0.0f, 0.0f);
}
#endif

void R_RenderView(void) {
    tr.render_phase = RENDER_PHASE_SOLID;
    R_SetupViewport(&tr.viewDef.viewport);
    R_SetupScissor(&tr.viewDef.scissor);
    R_SetupGL(false);
    if (tr.viewDef.rdflags & RDF_NOWORLDMODEL) {
        R_Call(glClear, GL_DEPTH_BUFFER_BIT);
    }
    R_ProfileStage(RP_WORLD);
    R_DrawSky();
    R_DrawWorld();
    R_DrawDecals();
    R_DrawSplatRects();
    R_ProfileStage(RP_ENTITIES);
    R_DrawEntities();
    tr.render_phase = RENDER_PHASE_ALPHA;
    R_ProfileStage(RP_ALPHA);
    R_DrawAlphaSurfaces();
    /* Water and walkable destructable surfaces must not cover rings drawn at
     * their support height. Flush those selection/hover/indicator overlays
     * after the terrain alpha pass. */
    R_DrawSupportedEntityOverlays();
    if (!(tr.viewDef.rdflags & RDF_NOPARTICLES)) {
        R_ProfileStage(RP_PARTICLES);
        R_DrawParticles();
    }
    R_ProfileStage(RP_WORLD);
    R_DrawViewBlend();
    tr.render_phase = RENDER_PHASE_SOLID;
    R_RevertSettings();
    R_SetupScissor(&(rect_t){0, 0, 1, 1});

//    extern texture_t const *dds;
//    R_DrawPic(dds, 0, 0);
}

void R_DrawBuffer(buffer_t const *buffer, uint32_t num_vertices) {
    R_Call(glBindVertexArray, buffer->vao);
    R_Call(glBindBuffer, GL_ARRAY_BUFFER, buffer->vbo);
    R_StatsDraw(GL_TRIANGLES, num_vertices, 1);
    R_Call(glDrawArrays, GL_TRIANGLES, 0, num_vertices);
}

/* Model-owned element buffers retain per-section ranges as byte offsets. */
void R_DrawIndexedBuffer16(buffer_t const *buffer, drawElements_t const *draw) {
    R_Call(glBindVertexArray, buffer->vao);
    R_StatsDraw(GL_TRIANGLES, draw->count, 1);
    R_Call(glDrawElements, GL_TRIANGLES, draw->count, GL_UNSIGNED_SHORT, (void *)(uintptr_t)draw->offset);
}

void R_DrawIndexedBuffer32(buffer_t const *buffer, drawElements_t const *draw) {
    R_Call(glBindVertexArray, buffer->vao);
    R_StatsDraw(GL_TRIANGLES, draw->count, 1);
    R_Call(glDrawElements, GL_TRIANGLES, draw->count, GL_UNSIGNED_INT, (void *)(uintptr_t)draw->offset);
}

/* Static procedural batches need only gl_InstanceID; their shared VAO has no per-instance stream. */
void R_DrawBufferCopies(buffer_t const *buffer, uint32_t num_vertices, uint32_t num_instances) {
    R_Call(glBindVertexArray, buffer->vao);
    R_Call(glBindBuffer, GL_ARRAY_BUFFER, buffer->vbo);
    R_StatsDraw(GL_TRIANGLES, num_vertices, num_instances);
    R_Call(glDrawArraysInstanced, GL_TRIANGLES, 0, num_vertices, num_instances);
}

void R_DrawIndexedBuffer(buffer_t const *buffer, uint32_t num_indices) {
    R_Call(glBindVertexArray, buffer->vao);
    R_Call(glBindBuffer, GL_ARRAY_BUFFER, buffer->vbo);
    R_Call(glBindBuffer, GL_ELEMENT_ARRAY_BUFFER, buffer->ibo);
    R_StatsDraw(GL_TRIANGLES, num_indices, 1);
    R_Call(glDrawElements, GL_TRIANGLES, num_indices, GL_UNSIGNED_INT, NULL);
}

typedef struct {
    uint64_t draws, vertices, triangles, instances;
    uint64_t program_requests, program_binds;
} renderStats_t;

static renderStats_t r_frame_stats, r_stats_accum;
static uint32_t r_stats_frames, r_stats_start;

uint32_t R_GetFrameDrawCalls(void) { return (uint32_t)r_frame_stats.draws; }

/* Count submitted work at the renderer boundary, including instanced amplification. */
void R_StatsDraw(GLenum mode, uint32_t count, uint32_t instances) {
    r_frame_stats.draws++;
    r_frame_stats.vertices += (uint64_t)count * instances;
    r_frame_stats.triangles += R_PrimitiveTriangles(mode, count, instances);
    r_frame_stats.instances += instances;
}

/* Emit one averaged line per second so profiling logs remain readable. */
static void R_FinishFrameStats(void) {
    uint32_t now = SDL_GetTicks(), elapsed;
    uint32_t texture_requests, texture_skipped, texture_binds, texture_units;
    shaderBindStats_t programs = R_GetShaderBindStats();

    r_stats_accum.draws += r_frame_stats.draws; r_stats_accum.vertices += r_frame_stats.vertices;
    r_stats_accum.triangles += r_frame_stats.triangles; r_stats_accum.instances += r_frame_stats.instances;
    r_stats_accum.program_requests += programs.requests; r_stats_accum.program_binds += programs.binds;
    r_stats_frames++;
    if (!r_stats_start) r_stats_start = now;
    elapsed = now - r_stats_start;
    if (elapsed < 1000) return;
    R_GetTextureBindingCacheStats(&texture_requests, &texture_skipped, &texture_binds, &texture_units);
    if (R_CvarEnabled("r_stats", "0")) {
        fprintf(stderr, "[R_STATS] fps=%.1f draws=%.1f vertices=%.0f triangles=%.0f instances=%.0f frames=%u elapsed_ms=%u program_requests=%.1f program_binds=%.1f\n",
                r_stats_frames * 1000.0 / elapsed, (double)r_stats_accum.draws / r_stats_frames,
                (double)r_stats_accum.vertices / r_stats_frames, (double)r_stats_accum.triangles / r_stats_frames,
                (double)r_stats_accum.instances / r_stats_frames, r_stats_frames, elapsed,
                (double)r_stats_accum.program_requests / r_stats_frames, (double)r_stats_accum.program_binds / r_stats_frames);
        fprintf(stderr, "[R_TEXCACHE] requests=%u skipped=%u binds=%u active_calls=%u\n",
                texture_requests, texture_skipped, texture_binds, texture_units);
    }
    memset(&r_stats_accum, 0, sizeof(r_stats_accum)); r_stats_frames = 0; r_stats_start = now;
}

void R_BeginFrame(void) {
#ifdef __EMSCRIPTEN__
    R_WebSyncCanvasSize();
#endif
    R_SetTextureBindingCacheEnabled(R_CvarEnabled("r_texture_bind_cache", "1"));
    R_InvalidateTextureBindingCache();
    R_ResetShaderBinding(R_CvarEnabled("r_program_cache", "1"));
    R_ProfileBeginFrame();
    if (drawable_dirty) {
        drawable_dirty = false;
        R_RefreshDrawableSize("window-event");
    }
    memset(&r_frame_stats, 0, sizeof(r_frame_stats));
    R_Call(glDisable, GL_SAMPLE_ALPHA_TO_COVERAGE);
    R_Call(glEnable, GL_DEPTH_TEST);
    R_Call(glDepthMask, GL_TRUE);
    R_Call(glDepthFunc, GL_LEQUAL);
    R_Call(glEnable, GL_CULL_FACE);
    R_Call(glCullFace, GL_BACK);
    R_Call(glColorMask, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    R_Call(glClear, GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
#ifdef SC2
    R_Call(glColorMask, GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
#endif
}

void R_EndFrame(void) {
#ifdef SC2
    R_Call(glColorMask, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
#endif
    R_FinishFrameStats();
    R_UpdateSwapInterval();
    R_ProfileStage(RP_SWAP);
#ifdef __EMSCRIPTEN__
    /* Present the worker-owned OffscreenCanvas context's completed frame. */
    if (web_gl_context > 0) emscripten_webgl_commit_frame();
#else
    /* The main loop owns com_maxfps pacing; the old extra sleep penalized every uncapped or VSync frame too. */
    SDL_GL_SwapWindow(window);
#endif
    R_ProfileEndFrame();
}

size2_t R_GetWindowSize(void) {
    int width, height;
#ifdef __EMSCRIPTEN__
    R_WebSyncCanvasSize();
#endif
    SDL_GetWindowSize(window, &width, &height);
    return (size2_t) {
        .width = width,
        .height = height,
    };
}

/* Coalesce SDL resize/move/display events and query the final drawable once at
 * the next frame boundary, after the client has finished pumping events. */
static void R_WindowChanged(void) { drawable_dirty = true; }

void R_SetWindowSize(uint32_t width, uint32_t height) {
    if (!window || width == 0 || height == 0) {
        return;
    }
    R_ApplyVideoMode(width, height);
    R_RefreshDrawableSize("vid_apply");
    R_Call(glViewport, 0, 0, tr.drawableSize.width, tr.drawableSize.height);
    R_Call(glScissor, 0, 0, tr.drawableSize.width, tr.drawableSize.height);
    fprintf(stderr,
            "Drawable size after vid_apply: %ux%u\n",
            (unsigned)tr.drawableSize.width,
            (unsigned)tr.drawableSize.height);
}

size2_t R_GetTextureSize(texture_t const *texture) {
    if (!texture) {
        return (size2_t) { 0, 0 };
    } else {
        return (size2_t) {
            .width = texture->width,
            .height = texture->height,
        };
    }
}



/* Keep model-format bounds inside the renderer while clients place game-owned world UI. */
bool R_GetEntityOverheadPosition(renderEntity_t const *entity, vec3_t *out) {
    return R_EntityOverheadPosition(entity, out);
}

/* Keep attachment-name/model-format knowledge in the selected game renderer.
 * Shared client presentation can request an authored attachment by prefix. */
bool R_GetEntityAttachmentPosition(renderEntity_t const *entity, cstring_t prefix, vec3_t *out) {
    return R_EntityAttachmentPosition(entity, prefix, out);
}

/* Cursor presentation is game-owned; the client only supplies UI coordinates. */


refExport_t R_GetAPI(refImport_t imp) {
    ri = imp;
    return (refExport_t) {
        .Init = R_InitRenderer,
        .RegisterMap = R_RegisterMapAssets,
        .SetAssetScope = R_SetMapAssetScope,
        .LoadTexture = R_LoadTexture,
        .DrawCinematicFrame = R_DrawCinematicFrame,
        .LoadModel = R_LoadRegisteredModel,
        .LoadFont = R_LoadFont,
        .ReleaseTexture = R_ReleaseTexture,
        .ReleaseModel = R_ReleaseRegisteredModel,
        .RenderFrame = R_RenderFrame,
        .Shutdown = R_ShutdownRenderer,
        .BeginFrame = R_BeginFrame,
        .EndFrame = R_EndFrame,
        .Screenshot = R_Screenshot,
        .DrawPic = R_DrawPic,
        .DrawImage = R_DrawImage,
        .DrawImageEx = R_DrawImageEx,
        .DrawBackdrop = R_DrawBackdrop,
        .DrawMinimap = R_DrawMinimapScene,
        .DrawLoadingIndicator = R_DrawLoadingIndicator,
        .DrawSelectionRect = R_DrawSelectionRect,
        .DrawSelectionCircle = R_DrawSelectionCircle,
        .DrawRadialSpokes = R_DrawRadialSpokes,
        .DrawRadialSector = R_DrawRadialSector,
        .DrawChar = R_DrawChar,
        .DrawString = R_DrawString,
        .DrawCharScaled = R_DrawCharScaled,
        .DrawFill = R_DrawFill,
        .GetWindowSize = R_GetWindowSize,
        .GetUISceneRect = R_UISceneRect,
        .SetUIScene = R_SetUIScene,
        .GetDrawCalls = R_GetFrameDrawCalls,
        .SetWindowSize = R_SetWindowSize,
        .WindowChanged = R_WindowChanged,
        .GetTextureSize = R_GetTextureSize,
        .DrawSprite = R_DrawSprite,
        .DrawCursor = R_DrawCursor,
        .SetEntityAnimFrame = R_SetEntityAnimFrame,
        .GetModelAnimationDuration = R_GetModelAnimationDuration,
        .DrawText = R_DrawText,
        .GetTextSize = R_GetTextSize,
        .GetModelInfo = R_GetModelInfo,
        .GetEntityOverheadPosition = R_GetEntityOverheadPosition,
        .GetEntityAttachmentPosition = R_GetEntityAttachmentPosition,
        .ReleaseEntityCameraEvents = R_ReleaseEntityCameraEvents,
        .DrawBoundingBox = R_DrawBoundingBox,
        .GetHeightAtPoint = R_GetHeightAtPoint,
        .StartTerrainDeformation = R_StartTerrainDeformation,
        .StopTerrainDeformation = R_StopTerrainDeformation,
        .StopAllTerrainDeformations = R_StopAllTerrainDeformations,
        .GetCameraHeightAtPoint = R_GetCameraHeightAtPoint,
        .CameraUsesTerrainHeight = R_CameraUsesTerrainHeight,
        .TraceEntity = R_TraceEntity,
        .TraceLocation = R_TraceLocation,
        .TraceCameraPlane = R_TraceCameraPlane,
        .TraceMinimap = R_TraceMinimap,
        .WorldToMinimap = R_WorldToMinimap,
        .EntitiesInRect = R_EntitiesInRect,
    };
}
