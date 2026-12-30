/* The menu owns local bindings. The parser owns frame storage and the renderer owns GPU resources. */
#include "menu_local.h"
#include "menu_catalog.h"
#include "menu_style.h"
#include "menu_border.h"
#include "menu_background.h"
#include "common/tinyxml.h"

typedef struct {
    font_t const *font;
    color32_t normal, highlight, disabled;
    color32_t glow;
    uiFontJustificationH_t horizontal;
    uiFontJustificationV_t vertical;
    sc2BaseFrame_t *hit, *hover;
    unsigned list_bg, selection;
    float edges[2][2];
    uint8_t solved, solving;
    bool hidden;
} sc2MenuRuntime_t;

typedef struct {
    cstring_t ref;
    texture_t const *texture;
    size2_t size;
    bool loaded;
} sc2MenuImage_t;

static struct { ARRAY(sc2BaseFrame_t, frames); } layout;
static sc2MenuRuntime_t *runtime;
static rect_t scene;
static bool dirty;
static model_t const *background;
static uint32_t background_start, background_length, background_time, background_epoch;
static uint32_t background_previous, background_delta, background_generation;
static bool background_started;
static environLight_t background_light[3];
static texture_t const *minimap;
/* One entry per distinct atlas, including hover states. Slot zero is untextured. */
static sc2MenuImage_t images[64];
static unsigned num_images;
sc2LayoutImport_t sc2_layout_import;

static int SC2_MenuImageIndex(cstring_t ref) {
    for (unsigned i = 1; i <= num_images; ++i)
        if (!strcasecmp(images[i].ref, ref)) return i;
    if (num_images + 1 >= sizeof(images) / sizeof(*images)) {
        fprintf(stderr, "SC2_Menu: image limit reached loading '%s'\n", ref);
        return 0;
    }
    SC2_CatalogRequest(ref, true);
    images[++num_images].ref = ref;
    return num_images;
}

static sc2MenuImage_t *SC2_Image(unsigned index) {
    sc2MenuImage_t *img = &images[index];
    if (!img->loaded) {
        img->loaded = true;
        cstring_t path = SC2_CatalogValue(img->ref, true);
        if (!path) {
            fprintf(stderr, "SC2_Menu: missing asset reference '%s'\n", img->ref);
            return img;
        }
        img->texture = mi.GetRenderer()->LoadTexture(path);
        img->size = mi.GetRenderer()->GetTextureSize(img->texture);
    }
    return img;
}

void SC2_InitLayoutHost(void) {
    sc2_layout_import = (sc2LayoutImport_t){
        .FS_ReadFile = mi.FS_ReadFile, .FS_FreeFile = mi.FS_FreeFile, .ImageIndex = SC2_MenuImageIndex,
        .active_texture_layer = 1,
    };
}

void SC2_MenuShutdownLayout(void) {
    if (runtime) mi.MemFree(runtime);
    runtime = NULL;
    background = NULL;
    background_started = false;
    memset(background_light, 0, sizeof(background_light));
    background_delta = 0;
    background_generation++;
    background_time = background_start = background_length = 0;
    minimap = NULL;
    layout.frames = NULL;
    ARRAY_COUNT(layout.frames) = num_images = 0;
    memset(images, 0, sizeof(images));
    scene = (rect_t){0};
    SC2_FreeCatalog();
    SC2_FreeStyles();
    SC2_LayoutShutdown();
    SC2_InitLayoutHost();
}

static sc2BaseFrame_t *SC2_Parent(sc2BaseFrame_t const *frame) {
    return frame->parent_index < ARRAY_COUNT(layout.frames) ? &layout.frames[frame->parent_index] : NULL;
}

static bool SC2_BindStyle(sc2BaseFrame_t *frame) {
    static uiFontJustificationH_t const horizontal[] = { FONT_JUSTIFYLEFT, FONT_JUSTIFYCENTER, FONT_JUSTIFYRIGHT };
    static uiFontJustificationV_t const vertical[] = { FONT_JUSTIFYTOP, FONT_JUSTIFYMIDDLE, FONT_JUSTIFYBOTTOM };
    sc2MenuRuntime_t *r = &runtime[frame->number];
    sc2MenuStyle_t style;
    cstring_t name = frame->style;
    while (*name == '@') name++;
    if (!SC2_GetStyle(name, &style) || !*style.font || !style.height) {
        fprintf(stderr, "SC2_Menu: invalid style '%s' on '%s'\n", frame->style, frame->name);
        return false;
    }
    r->font = mi.GetRenderer()->LoadFont(style.font, style.height);
    if (!r->font) {
        fprintf(stderr, "SC2_Menu: failed to load font '%s'\n", style.font);
        return false;
    }
    r->normal = style.color;
    r->highlight = style.highlight;
    r->disabled = style.disabled;
    r->glow = style.glow ? style.glow_color : (color32_t){ 0, 0, 0, 0 };
    r->horizontal = horizontal[style.hjustify];
    r->vertical = vertical[style.vjustify];
    return true;
}

/* The glue model is a catalog ID. Later data layers can replace its file. */
static void SC2_ReadBackgroundModel(handle_t data, uint32_t size, void *path) {
    xmlDoc *doc = xmlParseMemory(data, size);
    xmlNode *root = doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node = root ? root->children : NULL; node; node = node->next) {
        if (strcasecmp((cstring_t)node->name, "CModel")) continue;
        cstring_t id = (cstring_t)xmlGetProp(node, BAD_CAST "id");
        if (!id || strcasecmp(id, "MainMenuSpace")) continue;
        for (xmlNode *child = node->children; child; child = child->next) {
            if (strcasecmp((cstring_t)child->name, "Model")) continue;
            cstring_t value = (cstring_t)xmlGetProp(child, BAD_CAST "value");
            if (value) snprintf(path, MAX_PATHLEN, "%s", value);
        }
    }
    xmlFreeDoc(doc);
}

/* FileListBox names its images by template path, outside its own child list. */
static unsigned SC2_ListImage(cstring_t ref) {
    if (!ref) return 0;
    cstring_t slash = strrchr(ref, '/');
    sc2Frame_t *image = SC2_LayoutFindTemplate(slash ? slash + 1 : ref);
    if (!image || !image->num_textures || !(image->textures[0].flags & SC2_TEX_HAS_TEXTURE)) {
        fprintf(stderr, "SC2_Menu: missing list image '%s'\n", ref);
        return 0;
    }
    return SC2_MenuImageIndex(image->textures[0].resource);
}

/* The disconnected screen has no save progress. The game supplies its introductory artwork
 * at runtime in the otherwise textureless CampaignProgressImage slot. */
bool SC2_MenuBuildLayout(void) {
    return SC2_LayoutBuildMainMenu() && SC2_MenuBindLayout(false);
}

bool SC2_MenuBindLayout(bool retail) {
    layout.frames = SC2_LayoutGetFrames(&ARRAY_COUNT(layout.frames));
    runtime = mi.MemAlloc(sizeof(*runtime) * ARRAY_COUNT(layout.frames));
    if (!runtime) return false;
    memset(runtime, 0, sizeof(*runtime) * ARRAY_COUNT(layout.frames));
    if (!SC2_ReadStyles()) {
        fprintf(stderr, "SC2_Menu: cannot load UI/FontStyles.SC2Style\n");
        return false;
    }
    FOR_EACH_ARRAY(sc2BaseFrame_t, f, layout.frames) {
        if (f->required_defines) f->ui_flags |= SC2_UIFLAG_HIDDEN;
        if (f->sc2_type == SC2_FRAMETYPE_BUTTON) {
            runtime[f->number].hit = SC2_LayoutFindChildFrame(f, "HitTestFrame");
            runtime[f->number].hover = SC2_LayoutFindChildFrame(f, "HoverImage");
            sc2BaseFrame_t *label = SC2_LayoutFindChildFrame(f, "Label");
            if (label) {
                if (!label->style) label->style = f->style;
                if (!label->text) label->text = f->text;
            }
        }
        if (f->item_height) {
            runtime[f->number].list_bg = SC2_ListImage(f->background_image);
            runtime[f->number].selection = SC2_ListImage(f->selected_image);
        }
        if (f->type == FT_TEXT) SC2_CatalogRequest(f->text, false);
        if ((f->type == FT_TEXT || f->item_height) && f->style && !SC2_BindStyle(f)) return false;
    }
    sc2BaseFrame_t *intro = SC2_LayoutFindFrameByName("CampaignProgressImage");
    if (intro && !intro->image)
        intro->image = SC2_MenuImageIndex("Assets/Textures/ui_bnet_singleplayer_intro_bg.dds");
    SC2_FreeStyles();
    if (!SC2_ReadCatalog()) {
        fprintf(stderr, "SC2_Menu: missing GameData/Assets.txt or LocalizedData/GameStrings.txt\n");
        return false;
    }
    FOR_EACH_ARRAY(sc2BaseFrame_t, f, layout.frames) {
        if (f->type != FT_TEXT || !f->text) continue;
        cstring_t text = SC2_CatalogValue(f->text, false);
        if (!text) fprintf(stderr, "SC2_Menu: missing text '%s' on '%s'\n", f->text, f->name);
        f->text = text;
    }
    char path[MAX_PATHLEN] = {0};
    if (retail) {
        if (!SC2_RetailBackgroundPath(path, sizeof(path), background_light)) return false;
    } else mi.FS_ReadFileAll("GameData/ModelData.xml", SC2_ReadBackgroundModel, path);
    if (*path) background = mi.GetRenderer()->LoadModel(path);
    else fprintf(stderr, "SC2_Menu: missing MainMenuSpace in GameData/ModelData.xml\n");
    refExport_t *renderer = mi.GetRenderer();
    if (retail && background && renderer->GetModelAnimationDuration && renderer->SetEntityAnimFrame) {
        renderEntity_t pose = {0};
        uint32_t length;
        if (renderer->GetModelAnimationDuration(background, "Stand", &length) && length &&
            renderer->SetEntityAnimFrame(background, "Stand", &pose) && pose.frame >= length - 1) {
            background_start = pose.frame - (length - 1);
            background_length = length;
        } else fprintf(stderr, "SC2_Menu: missing Stand sequence in %s\n", path);
    }
    dirty = true;
    return true;
}

static drawText_t SC2_Label(sc2BaseFrame_t const *frame, cstring_t value, rect_t rect) {
    sc2MenuRuntime_t const *r = &runtime[frame->number];
    sc2BaseFrame_t *parent = SC2_Parent(frame);
    unsigned flags = parent ? parent->ui_flags : 0;
    color32_t color = flags & SC2_UIFLAG_DISABLED ? r->disabled : flags & SC2_UIFLAG_HOVERED ? r->highlight : r->normal;
    return (drawText_t){ .font = r->font, .text = value, .rect = rect, .color = color, .glow_color = r->glow,
        .halign = r->horizontal, .valign = r->vertical, .textWidth = rect.w,
        .flags = DRAW_TEXT_FIXED_COLOR | (rect.w > 0 ? DRAW_WORD_WRAP : 0) };
}

/* A parent may stretch to its label while that label is pinned to the
 * parent's near edge. Resolve only the requested edge, independently per axis. */
static float SC2_MenuEdge(sc2BaseFrame_t *frame, bool x, bool far);

static float SC2_ResolveAnchor(sc2BaseFramePoint_t const *p, bool x) {
    float offset = x ? p->offset : -p->offset;
    float start = x ? scene.x : scene.y, size = x ? scene.w : scene.h;
    if (p->relative_index < ARRAY_COUNT(layout.frames)) {
        sc2BaseFrame_t *rel = &layout.frames[p->relative_index];
        if (p->targetPos != FPP_MID) return SC2_MenuEdge(rel, x, p->targetPos == FPP_MAX) + offset;
        return (SC2_MenuEdge(rel, x, false) + SC2_MenuEdge(rel, x, true)) * 0.5f + offset;
    }
    if (p->targetPos == FPP_MID) start += size * 0.5f;
    if (p->targetPos == FPP_MAX) start += size;
    return start + offset;
}

static float SC2_NaturalExtent(sc2BaseFrame_t *f, bool x) {
    if (f->min_aspect && scene.w < scene.h * f->min_aspect) return 0;
    float extent = x ? f->size.width : f->size.height;
    if (extent) return extent;
    if (f->image) {
        size2_t size = SC2_Image(f->image)->size;
        return x ? size.width * fabsf(f->texcoord.w) : size.height * fabsf(f->texcoord.h);
    }
    if (f->type == FT_TEXT && runtime[f->number].font && f->text && *f->text) {
        float width = x ? 0 : SC2_MenuEdge(f, true, true) - SC2_MenuEdge(f, true, false);
        drawText_t text = SC2_Label(f, f->text, (rect_t){ .w = width });
        vec2_t size = mi.GetRenderer()->GetTextSize(&text);
        return x ? size.x : size.y;
    }
    return 0;
}

static float SC2_MenuEdge(sc2BaseFrame_t *f, bool x, bool far) {
    sc2MenuRuntime_t *r = &runtime[f->number];
    unsigned bit = 1u << (x * 2 + far);
    if (r->solved & bit) return r->edges[x][far];
    if (r->solving & bit) {
        fprintf(stderr, "SC2_Menu: cyclic anchor on '%s'\n", f->name);
        return 0;
    }
    r->solving |= bit;
    sc2BaseFramePoint_t const *pts = x ? f->points.x : f->points.y;
    sc2BaseFramePoint_t const *edge = &pts[far ? FPP_MAX : FPP_MIN];
    sc2BaseFramePoint_t const *opposite = &pts[far ? FPP_MIN : FPP_MAX];
    float result;
    if (pts[FPP_MID].used)
        result = SC2_ResolveAnchor(&pts[FPP_MID], x) + (far ? 0.5f : -0.5f) * SC2_NaturalExtent(f, x);
    else if (edge->used && edge->relative_index != f->number)
        result = SC2_ResolveAnchor(edge, x);
    else if (opposite->used && opposite->relative_index != f->number)
        result = SC2_ResolveAnchor(opposite, x) + (far ? 1 : -1) * SC2_NaturalExtent(f, x);
    else result = far ? SC2_NaturalExtent(f, x) : 0;
    r->edges[x][far] = result;
    r->solved |= bit;
    r->solving &= ~bit;
    return result;
}

static void SC2_SolveRect(sc2BaseFrame_t *f) {
    float x = SC2_MenuEdge(f, true, false), y = SC2_MenuEdge(f, false, false);
    f->screen_rect = (rect_t){ x, y, SC2_MenuEdge(f, true, true) - x, SC2_MenuEdge(f, false, true) - y };
}

rect_t SC2_GetSceneRect(void) {
    rect_t next = mi.GetRenderer()->GetUISceneRect();
    if (dirty || memcmp(&next, &scene, sizeof(scene))) {
        scene = next;
        dirty = false;
        FOR_EACH_ARRAY(sc2BaseFrame_t, f, layout.frames) {
            sc2MenuRuntime_t *r = &runtime[f->number];
            r->solved = false;
            r->hidden = (f->ui_flags & SC2_UIFLAG_HIDDEN) || (SC2_Parent(f) && runtime[f->parent_index].hidden);
        }
        FOR_EACH_ARRAY(sc2BaseFrame_t, f, layout.frames)
            if (!runtime[f->number].hidden) SC2_SolveRect(f);
    }
    return scene;
}

sc2BaseFrame_t *SC2_HitTest(float x, float y) {
    for (uint32_t i = ARRAY_COUNT(layout.frames); i; i--) {
        sc2BaseFrame_t *f = &layout.frames[i - 1];
        if ((!f->onclick && !f->on_event) || (f->ui_flags & SC2_UIFLAG_DISABLED) || runtime[f->number].hidden) continue;
        sc2BaseFrame_t *hit = runtime[f->number].hit;
        rect_t r = hit ? hit->screen_rect : f->screen_rect;
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return f;
    }
    return NULL;
}

void SC2_SetFrameText(sc2BaseFrame_t *frame, cstring_t text) {
    if (frame->sc2_type == SC2_FRAMETYPE_BUTTON) frame = SC2_LayoutFindChildFrame(frame, "Label");
    if (frame) frame->text = text;
    dirty = true;
}

void SC2_SetFrameHidden(sc2BaseFrame_t *frame, bool hidden) {
    if (!frame) return;
    if (hidden) frame->ui_flags |= SC2_UIFLAG_HIDDEN;
    else frame->ui_flags &= ~SC2_UIFLAG_HIDDEN;
    dirty = true;
}

/* EndCap states consist of a split pair of ends followed by a stretchable center strip. */
static void SC2_DrawEndCap(drawImage_t image, float width) {
    rect_t rect = image.screen;
    float cap = MIN(rect.w, width) * 0.5f;
    image.uv.h *= 0.5f;
    image.uv.w *= 0.5f;
    image.screen.w = cap;
    mi.GetRenderer()->DrawImageEx(&image);
    image.screen.x = rect.x + rect.w - cap;
    image.uv.x += image.uv.w;
    mi.GetRenderer()->DrawImageEx(&image);
    if (rect.w <= 2 * cap) return;
    image.screen.x = rect.x + cap;
    image.screen.w = rect.w - 2 * cap;
    image.uv.x -= image.uv.w;
    image.uv.w *= 2;
    image.uv.y += image.uv.h;
    mi.GetRenderer()->DrawImageEx(&image);
}

static void SC2_DrawTexture(sc2BaseFrame_t *frame) {
    sc2BaseFrame_t *button = SC2_Parent(frame);
    unsigned flags = button ? button->ui_flags : 0;
    if (button && button->sc2_type == SC2_FRAMETYPE_BUTTON) {
        if (!strcasecmp(frame->name, "SelectedImage") && !(flags & SC2_UIFLAG_CHECKED)) return;
        if (!strcasecmp(frame->name, "HoverImage") && !(flags & SC2_UIFLAG_HOVERED)) return;
        if (!strcasecmp(frame->name, "NormalImage") && (flags & SC2_UIFLAG_HOVERED) &&
            runtime[button->number].hover) return;
    }
    color32_t color = frame->color;
    float alpha = frame->alpha;
    if (button && button->sc2_type == SC2_FRAMETYPE_BUTTON) {
        if (!strcmp(frame->name, "HomeIconHover") || !strcmp(frame->name, "HoverFrameImage"))
            alpha = (flags & SC2_UIFLAG_HOVERED) != 0;
        if (!strcmp(frame->name, "SelectedFrameImage") || !strcmp(frame->name, "SelectedGlowImage") ||
            !strcmp(frame->name, "UnderlineImage")) alpha = (flags & SC2_UIFLAG_CHECKED) != 0;
    }
    if (!alpha) return;
    color.a = (uint8_t)(color.a * alpha);
    if (flags & SC2_UIFLAG_DISABLED) color.a /= 2;
    if (!frame->image) {
        if (color.r != 255 || color.g != 255 || color.b != 255)
            mi.GetRenderer()->DrawFill(&frame->screen_rect, color);
        return;
    }
    sc2MenuImage_t *atlas = SC2_Image(frame->image);
    if (!atlas->texture) return;
    drawImage_t image = { .texture = atlas->texture, .screen = frame->screen_rect, .uv = frame->texcoord,
        .color = color, .shader = SHADER_UI, .alphamode = BLEND_MODE_BLEND };
    if ((flags & SC2_UIFLAG_PRESSED) && image.uv.h <= 0.5f) image.uv.y += image.uv.h;
    if (frame->end_cap) SC2_DrawEndCap(image, atlas->size.width);
    else if (frame->nine_slice) SC2_DrawNineSlice(image, atlas->size);
    else if (frame->horizontal_border || frame->border) SC2_DrawBorder(image, atlas->size, frame->horizontal_border);
    else mi.GetRenderer()->DrawImageEx(&image);
}

static void SC2_DrawListImage(unsigned index, rect_t rect) {
    if (!index) return;
    sc2MenuImage_t *atlas = SC2_Image(index);
    drawImage_t image = { .texture = atlas->texture, .screen = rect, .uv = {0, 0, 1, 1},
        .color = {255, 255, 255, 255}, .shader = SHADER_UI, .alphamode = BLEND_MODE_BLEND };
    SC2_DrawBorder(image, atlas->size, false);
}

void SC2_DrawListRow(sc2BaseFrame_t *list, cstring_t name, rect_t rect, bool selected) {
    drawText_t text = SC2_Label(list, name, rect);
    if (!text.font) return;
    text.flags = DRAW_TEXT_FIXED_COLOR | DRAW_CLIP;
    text.clip = rect;
    if (selected) {
        SC2_DrawListImage(runtime[list->number].selection, rect);
        text.color = runtime[list->number].highlight;
    }
    mi.GetRenderer()->DrawText(&text);
}

/* Let the renderer read the camera embedded in the game's scene model. */
void SC2_MenuTime(uint32_t time) {
    if (!background_length) return;
    if (!background_started) {
        background_epoch = background_previous = time;
        background_started = true;
    }
    background_delta = time - background_previous;
    background_previous = time;
    background_time = (time - background_epoch) % background_length;
}

static void SC2_DrawBackground(rect_t r) {
    if (!background) return;
    renderEntity_t entity = { .model = background, .scale = 1,
        .instance_id = (uintptr_t)&background, .generation = background_generation,
        .frame = background_start + background_time, .oldframe = background_start + background_time,
        .flags = RF_NO_SHADOW | RF_NO_FOGOFWAR | RF_PORTRAIT_LIGHTING };
    rect_t viewport = { (r.x - scene.x) / scene.w, 1 - (r.y + r.h - scene.y) / scene.h, r.w / scene.w, r.h / scene.h };
    viewDef_t view = { .time = background_time, .viewport = viewport, .scissor = viewport, .num_entities = 1, .entities = &entity,
        .entityLight = background_light[0], .deltaTime = background_delta,
        .rdflags = RDF_NOWORLDMODEL | RDF_NOFRUSTUMCULL | RDF_NOFOG | RDF_USE_ENTITY_CAMERA | RDF_UI_SPRITE |
            (background_length ? RDF_ISOLATED_PARTICLES : RDF_NOPARTICLES) };
    mi.GetRenderer()->RenderFrame(&view);
}

/* Maps can omit a preview. Do not register a placeholder for an absent optional image. */
void SC2_SetMapPreview(cstring_t map) {
    char path[MAX_PATHLEN];
    minimap = NULL;
    if (!map || snprintf(path, sizeof(path), "%s/Minimap.tga", map) >= (int)sizeof(path)) return;
    if (mi.FS_FileExists(path)) minimap = mi.GetRenderer()->LoadTexture(path);
}

void SC2_DrawFrames(void) {
    SC2_GetSceneRect();
    FOR_EACH_ARRAY(sc2BaseFrame_t, f, layout.frames) {
        if (runtime[f->number].hidden || f->screen_rect.w <= 0 || f->screen_rect.h <= 0) continue;
        if (f->sc2_type == SC2_FRAMETYPE_MODEL || !strcmp(f->name, "BackgroundCutsceneTemplate")) SC2_DrawBackground(f->screen_rect);
        else if (f->type == FT_MINIMAP && minimap) {
            drawImage_t image = { .texture = minimap, .screen = f->screen_rect, .uv = {0, 0, 1, 1},
                .color = f->color, .shader = SHADER_UI, .alphamode = BLEND_MODE_BLEND };
            mi.GetRenderer()->DrawImageEx(&image);
        } else if (f->item_height) SC2_DrawListImage(runtime[f->number].list_bg, f->screen_rect);
        else if (f->type == FT_TEXTURE) SC2_DrawTexture(f);
        else if (f->type == FT_TEXT && f->text && *f->text && runtime[f->number].font) {
            drawText_t text = SC2_Label(f, f->text, f->screen_rect);
            mi.GetRenderer()->DrawText(&text);
        }
    }
}
