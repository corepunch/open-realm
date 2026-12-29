/*
 * hud.c — SC2 sc2BaseFrame_t → uiFrame_t serialization bridge.
 *
 * SC2 anchor model → uiFramePoint_t:
 *   SC2_SIDE_LEFT/RIGHT → x axis, SC2_SIDE_TOP/BOTTOM → y axis.
 *   SC2_POS_MIN/MID/MAX → FPP_MIN/FPP_MID/FPP_MAX targetPos.
 *   offset is stored in int16 scaled by UI_FRAMEPOINT_SCALE.
 *
 * Frame numbers are assigned sequentially as frames are written
 * (matching the WC3 pattern in hud.c / UI_ResetFrameWriteList).
 * parent_index == (uint32_t)-1 means the frame is a root (parent = 0).
 */

/* Pull in the SC2 layout parser (single-header library). */
#include "games/starcraft-2/common/stb_sc2layout.h"
#include "common/ui_constants.h"

#include "hud.h"
#include "client/menu.h"
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>

static void sc2_hud_apply_dynamic_state(uiFrame_t *out, sc2BaseFrame_t const *frame);

/* sc2_layout_import — host services for menu_layout.c when compiled into the game module.
 * Game_ReadFile signature (handle_t, uint32_t *) differs from sc2_layout_import.FS_ReadFile
 * (int, void**), so we wrap it. */
sc2LayoutImport_t sc2_layout_import;

static int sc2_hud_read_file(cstring_t filename, void **buf) {
    uint32_t size = 0;
    *buf = Game_ReadFile(filename, &size);
    return *buf ? (int)size : -1;
}

static void sc2_hud_free_file(void *buf) { gi.MemFree(buf); }

/* ------------------------------------------------------------------ */
/* GameData/Assets.txt catalog: merged from every archive copy, lowest
 * priority first so higher-priority overrides win.  Format:
 *   UI/LogicalName=Assets\Textures\file.dds   (one entry per line)
 * This is the SC2 equivalent of WC3's war3skins.txt.  Multiple archives
 * each have their own Assets.txt (Core.SC2Mod, Liberty.SC2Mod, …);
 * Game_ReadFile returns only the highest-priority copy, so we use
 * gi.ReadFileAll to collect and merge all copies. */

#define SC2_ASSETS_MAX 4096
static struct { char key[80]; char val[128]; } *assets_catalog;
static int assets_catalog_count;
static char missing_ui_keys[512][80];
static int missing_ui_key_count;

static bool sc2_hud_missing_ui_seen(cstring_t key) {
    for (int i = 0; i < missing_ui_key_count; i++)
        if (!strcasecmp(missing_ui_keys[i], key)) return true;
    if (missing_ui_key_count < (int)(sizeof(missing_ui_keys) / sizeof(*missing_ui_keys))) {
        strncpy(missing_ui_keys[missing_ui_key_count], key, sizeof(missing_ui_keys[0]) - 1);
        missing_ui_keys[missing_ui_key_count][sizeof(missing_ui_keys[0]) - 1] = '\0';
        missing_ui_key_count++;
    }
    return false;
}

/* Parse one Assets.txt buffer into assets_catalog.  Called by ReadFileAll
 * callback lowest-priority first; later archives overwrite earlier entries
 * for the same key, so Liberty beats Core where they conflict. */
static void sc2_hud_parse_assets_txt(handle_t buf, uint32_t len, void *ud) {
    (void)ud;
    if (!buf || !len) return;
    if (!assets_catalog) {
        assets_catalog = malloc(SC2_ASSETS_MAX * sizeof(*assets_catalog));
        if (!assets_catalog) return;
    }

    int before = assets_catalog_count;
    char const *p = (char const *)buf;
    char const *end = p + len;
    while (p < end) {
        char const *nl = memchr(p, '\n', (size_t)(end - p));
        size_t llen = nl ? (size_t)(nl - p) : (size_t)(end - p);
        while (llen > 0 && (p[llen - 1] == '\r' || p[llen - 1] == '\n')) llen--;

        char const *eq = memchr(p, '=', llen);
        if (eq) {
            size_t klen = (size_t)(eq - p);
            size_t vlen = llen - klen - 1;
            if (klen >= 3 && p[0] == 'U' && p[1] == 'I' && p[2] == '/' &&
                klen < sizeof(assets_catalog[0].key) &&
                vlen < sizeof(assets_catalog[0].val)) {
                /* Update existing entry if key already present (override). */
                int found = -1;
                for (int i = 0; i < assets_catalog_count; i++) {
                    if (!strncasecmp(assets_catalog[i].key, p, klen) &&
                        assets_catalog[i].key[klen] == '\0') {
                        found = i; break;
                    }
                }
                int slot = (found >= 0) ? found :
                           (assets_catalog_count < SC2_ASSETS_MAX ? assets_catalog_count++ : -1);
                if (slot >= 0) {
                    memcpy(assets_catalog[slot].key, p, klen);
                    assets_catalog[slot].key[klen] = '\0';
                    memcpy(assets_catalog[slot].val, eq + 1, vlen);
                    assets_catalog[slot].val[vlen] = '\0';
                    for (char *s = assets_catalog[slot].val; *s; s++)
                        if (*s == '\\') *s = '/';
                }
            }
        }
        p = nl ? nl + 1 : end;
    }
    fprintf(stderr, "SC2_HUD: merged Assets.txt — total %d UI/ entries (+%d new)\n",
            assets_catalog_count, assets_catalog_count - before);
}

/* ------------------------------------------------------------------ */
/* SC2 layout resources are CTexture catalog keys sourced from
 * GameData/Assets.txt in the SC2 mod archives (the SC2 equivalent of
 * war3skins.txt).  paths[] covers Core.SC2Mod entries; assets_catalog
 * covers Liberty.SC2Mod entries loaded at runtime. */
static int sc2_hud_image_index(cstring_t resource) {
    while (*resource == '@') resource++;
    for (int i = 0; i < assets_catalog_count; i++) {
        if (!strcasecmp(resource, assets_catalog[i].key))
            return GI_ImageIndex(&gi, assets_catalog[i].val);
    }
    if (!strncasecmp(resource, "UI/", 3)) {
        if (!sc2_hud_missing_ui_seen(resource))
            fprintf(stderr, "SC2_HUD: unresolved UI resource '%s'\n", resource);
        return 0;
    }
    return GI_ImageIndex(&gi, resource);
}

/* Resolve a UI model resource key (e.g. @@UI/ConsoleModelInfopanel) to its
 * .m3 path via assets_catalog, then register it as a model and return its index. */
static int sc2_hud_model_index(cstring_t resource) {
    while (*resource == '@') resource++;
    for (int i = 0; i < assets_catalog_count; i++) {
        if (!strcasecmp(resource, assets_catalog[i].key))
            return GI_ModelIndex(&gi, assets_catalog[i].val);
    }
    if (!strncasecmp(resource, "UI/", 3)) {
        if (!sc2_hud_missing_ui_seen(resource))
            fprintf(stderr, "SC2_HUD: unresolved model resource '%s'\n", resource);
        return 0;
    }
    return GI_ModelIndex(&gi, resource);
}

static int sc2_hud_font_index(cstring_t path, uint32_t size) {
    return GI_FontIndex(&gi, path, size);
}


void SC2_HUD_InitLayoutHost(void) {
    memset(&sc2_layout_import, 0, sizeof(sc2_layout_import));
    sc2_layout_import.FS_ReadFile = sc2_hud_read_file;
    sc2_layout_import.FS_FreeFile = sc2_hud_free_file;
    sc2_layout_import.ImageIndex = sc2_hud_image_index;
    sc2_layout_import.ModelIndex = sc2_hud_model_index;
    sc2_layout_import.FontIndex = sc2_hud_font_index;
    Game_ReadLayers("GameData/Assets.txt", sc2_hud_parse_assets_txt, NULL);
}

/* ------------------------------------------------------------------ */
/* Portrait model — set before WriteConsolePanel to show a unit in the portrait. */

static RESOURCE portrait_model;
void SC2_HUD_SetPortraitModel(RESOURCE model) { portrait_model = model; }
static void sc2_hud_apply_dialog_position(uiFrame_t *out, sc2BaseFrame_t const *frame);
#define SC2_DIALOG_PLAYER_MAX 32
#define SC2_MAX_DIALOG_CONTROLS 256
typedef struct sc2DialogText_s {
    uint32_t player;
    bool tooltip;
    char *value;
    struct sc2DialogText_s *next;
} sc2DialogText_t;
typedef struct { bool set; uint8_t anchor, relative_anchor; uint32_t relative_frame; int32_t offset_x, offset_y; } sc2DialogPosition_t;
typedef struct {
    uint32_t frame_number;
    sc2DialogPosition_t position[SC2_DIALOG_PLAYER_MAX];
    bool visible_set[SC2_DIALOG_PLAYER_MAX], visible[SC2_DIALOG_PLAYER_MAX];
    int32_t anchor, relative_anchor, relative_dialog, offset_x, offset_y, render_priority;
    bool fullscreen;
    bool enabled_set[SC2_DIALOG_PLAYER_MAX], enabled[SC2_DIALOG_PLAYER_MAX];
    bool width_set[SC2_DIALOG_PLAYER_MAX], height_set[SC2_DIALOG_PLAYER_MAX];
    bool color_set[SC2_DIALOG_PLAYER_MAX];
    int32_t width[SC2_DIALOG_PLAYER_MAX], height[SC2_DIALOG_PLAYER_MAX];
    color32_t color[SC2_DIALOG_PLAYER_MAX];
    sc2DialogText_t *texts;
} sc2DialogControl_t;
static sc2DialogControl_t dialog_controls[SC2_MAX_DIALOG_CONTROLS];
static uint16_t dialog_control_by_frame[SC2_MAX_FRAMES];
static uint32_t dialog_control_n;
static int32_t dialog_last_created;
static uint32_t hud_active_player = UINT32_MAX;
static char const *sc2_dialog_text_get(sc2DialogText_t const *list,uint32_t player,bool tooltip) {
    for(;list;list=list->next)if(list->player==player&&list->tooltip==tooltip)return list->value;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Frame numbering — flat wire[] map, (uint32_t)-1 = unassigned */

#define SC2_MAX_FRAMES_WRITE SC2_MAX_FRAMES
static uint32_t frame_to_wire[SC2_MAX_FRAMES_WRITE];
static uint32_t num_frames_written;
static bool frame_written[SC2_MAX_FRAMES_WRITE];

static void reset_frame_write(void) {
    for (int i = 0; i < SC2_MAX_FRAMES_WRITE; i++)
        frame_to_wire[i] = (uint32_t)-1;
    num_frames_written = 0;
    memset(frame_written,0,sizeof(frame_written));
}

static uint32_t get_wire(uint32_t index) {
    return (index < SC2_MAX_FRAMES_WRITE && frame_to_wire[index] != (uint32_t)-1)
           ? frame_to_wire[index] : 0;
}

static uint32_t assign_number(uint32_t index) {
    if (index < SC2_MAX_FRAMES_WRITE && frame_to_wire[index] == (uint32_t)-1)
        {
            if (num_frames_written>=254) { fprintf(stderr,"SC2 HUD: network frame limit exceeded at layout frame %u\n",index); return 0; }
            frame_to_wire[index] = ++num_frames_written;
        }
    return get_wire(index);
}

/* ------------------------------------------------------------------ */
/* Anchor → uiFramePoint_t conversion */

static void copy_points(uiFrame_t *out, sc2BaseFrame_t const *frame) {
    for (int i = 0; i < FPP_COUNT; i++) {
        /* X axis */
        sc2BaseFramePoint_t const *px = &frame->points.x[i];
        if (px->used) {
            out->points.x[i].used      = 1;
            out->points.x[i].targetPos = px->targetPos;
            out->points.x[i].relativeTo = (uint8_t)((px->relative_index != (uint32_t)-1)
                                          ? get_wire(px->relative_index)
                                          : UI_PARENT);
            out->points.x[i].offset = (int16_t)(px->offset * UI_FRAMEPOINT_SCALE);
        }
        /* Y axis */
        sc2BaseFramePoint_t const *py = &frame->points.y[i];
        if (py->used) {
            out->points.y[i].used      = 1;
            out->points.y[i].targetPos = py->targetPos;
            out->points.y[i].relativeTo = (uint8_t)((py->relative_index != (uint32_t)-1)
                                          ? get_wire(py->relative_index)
                                          : UI_PARENT);
            out->points.y[i].offset = (int16_t)(py->offset * UI_FRAMEPOINT_SCALE);
        }
    }
}

/* ------------------------------------------------------------------ */

bool SC2_HUD_BuildFrameForWrite(sc2BaseFrame_t const *frame, uiFrame_t *out) {
    if (!frame || !out) return false;

    memset(out, 0, sizeof(*out));
    out->number = assign_number(frame->number);
    if (!out->number) { fprintf(stderr,"SC2 HUD: cannot encode frame %s\n",frame->name); return false; }
    out->parent = (frame->parent_index != (uint32_t)-1)
                  ? get_wire(frame->parent_index)
                  : 0;
    out->color       = frame->color;
    out->color.a     = (uint8_t)(out->color.a * frame->alpha);
    out->size.width  = frame->size.width;
    out->size.height = frame->size.height;
    /* SC2_FRAMETYPE_PORTRAIT = unit portrait viewer: use the selected unit model.
     * SC2_FRAMETYPE_MODEL    = console chrome: use the .m3 resolved from Assets.txt. */
    out->tex.index   = (frame->sc2_type == SC2_FRAMETYPE_PORTRAIT && portrait_model)
                       ? (uint16_t)portrait_model : (uint16_t)frame->image;
    rect_t uv=frame->texcoord;
    if (!uv.w && !uv.h) uv=(rect_t){0,0,1,1};
    out->tex.coord[0]=(uint8_t)(uv.x*255);
    out->tex.coord[1]=(uint8_t)((uv.x+uv.w)*255);
    out->tex.coord[2]=(uint8_t)(uv.y*255);
    out->tex.coord[3]=(uint8_t)((uv.y+uv.h)*255);
    out->flags.type  = frame->type;
    out->stat        = frame->stat;
    out->text        = frame->text;
    out->onclick=frame->onclick; out->tooltip=frame->tooltip; out->hotkey=frame->hotkey;
    if (frame->type==FT_TEXT && !out->stat && !out->text) out->text="";
    if (frame->type == FT_TEXT) {
        out->buffer.size = sizeof(frame->label);
        out->buffer.data = (handle_t)&frame->label;
    }
    copy_points(out, frame);
    sc2_hud_apply_dialog_position(out, frame);
    sc2_hud_apply_dynamic_state(out, frame);
    bool dialog_hidden=false;
    if (hud_active_player < SC2_DIALOG_PLAYER_MAX && frame->number < SC2_MAX_FRAMES) {
        uint16_t const index = dialog_control_by_frame[frame->number];
        if (index) {
        sc2DialogControl_t const *c=&dialog_controls[index - 1];
        uint32_t p=hud_active_player;
        if(c->width_set[p])out->size.width=(float)CLAMP(c->width[p],0,UINT16_MAX);
        if(c->height_set[p])out->size.height=(float)CLAMP(c->height[p],0,UINT16_MAX);
        if(c->color_set[p])out->color=c->color[p];
        cstring_t text=sc2_dialog_text_get(c->texts,p,false);
        cstring_t tooltip=sc2_dialog_text_get(c->texts,p,true);
        if(text)out->text=text;
        if(tooltip)out->tooltip=tooltip;
        if(c->visible_set[p]&&!c->visible[p])dialog_hidden=true;
        }
    }
    if ((frame->ui_flags & SC2_UIFLAG_HIDDEN) || dialog_hidden) {
        out->flags.type=FT_FRAME; out->color.a=0; out->tex.index=0;
        out->text=out->onclick=out->tooltip=NULL; out->hotkey=0; out->buffer.size=0;
        return true;
    }
    if (frame->type==FT_COMMANDBUTTON) {
        static uiCommandButton_t state;
        out->buffer.data=&state; out->buffer.size=sizeof(state); out->stat=UINT8_MAX;
    }
    if (frame->sc2_type == SC2_FRAMETYPE_MODEL) {
        if (frame->model_flags != BZ_SC2_MODEL_FIELDS) {
            fprintf(stderr, "SC2_HUD: incomplete model/camera payload for %s (fields=%x)\n", frame->name, frame->model_flags);
            return false;
        }
        /* The center model's steady sequences omit its placement track; Birth ends at the assembled console pose. */
        out->text = "Birth";
        out->buffer.data = (handle_t)&frame->model;
        out->buffer.size = sizeof(frame->model);
    }
    return true;
}

void SC2_HUD_WriteFrame(sc2BaseFrame_t const *frame) {
    uiFrame_t tmp;
    if (!frame || frame->number>=SC2_MAX_FRAMES_WRITE || frame_written[frame->number]) return;
    if (!SC2_HUD_BuildFrameForWrite(frame, &tmp)) return;
    frame_written[frame->number]=true;
    gi.Write(PF_UIFRAME, &tmp);
}

void SC2_HUD_WriteFrameWithChildren(sc2BaseFrame_t const *frames, uint32_t count,
                                    sc2BaseFrame_t const *frame) {
    if (!frame) return;
    SC2_HUD_WriteFrame(frame);
    if (frame->ui_flags & SC2_UIFLAG_HIDDEN) return;
    for (uint32_t i = 0; i < count; i++) {
        if (frames[i].parent_index == frame->number)
            SC2_HUD_WriteFrameWithChildren(frames, count, &frames[i]);
    }
}

/* Walk the parent chain of 'frame' to the root and write each ancestor
 * once (root first), so every parent has a smaller wire number than its
 * children.  Already-assigned frames are silently skipped by assign_number. */
void SC2_HUD_WriteAncestors(sc2BaseFrame_t const *frames, uint32_t count,
                             sc2BaseFrame_t const *frame) {
    if (!frame || frame->parent_index == (uint32_t)-1) return;
    sc2BaseFrame_t const *parent = &frames[frame->parent_index];
    SC2_HUD_WriteAncestors(frames, count, parent);
    SC2_HUD_WriteFrame(parent);
}

void SC2_HUD_ReserveAncestors(sc2BaseFrame_t const *frames, sc2BaseFrame_t const *frame) {
    if (!frame || frame->parent_index==UINT32_MAX) return;
    sc2BaseFrame_t const *parent=&frames[frame->parent_index];
    SC2_HUD_ReserveAncestors(frames,parent); assign_number(parent->number);
}
void SC2_HUD_ReserveTree(sc2BaseFrame_t const *frames, uint32_t count, sc2BaseFrame_t const *frame) {
    if (!frame) return;
    assign_number(frame->number);
    if (frame->ui_flags & SC2_UIFLAG_HIDDEN) return;
    FOR_LOOP(i,count) if (frames[i].parent_index==frame->number) SC2_HUD_ReserveTree(frames,count,&frames[i]);
}

/* ------------------------------------------------------------------ */
/* Shared layout load — one SC2_LayoutBuildGameUI() for all panels */

static bool layout_loaded;
static bool layout_ok;
#define SC2_MAX_DIALOGS 64
#define SC2_DYNAMIC_CONTROL_HANDLE_BASE SC2_MAX_DIALOG_CONTROLS
static bool sc2_dialog_text_set(sc2DialogText_t **list,uint32_t player,bool tooltip,cstring_t value) {
    for(sc2DialogText_t *item=*list;item;item=item->next)if(item->player==player&&item->tooltip==tooltip) {
        char *copy=strdup(value);if(!copy)return false;free(item->value);item->value=copy;return true;
    }
    sc2DialogText_t *item=calloc(1,sizeof(*item));if(!item)return false;
    item->value=strdup(value);if(!item->value){free(item);return false;}
    item->player=player;item->tooltip=tooltip;item->next=*list;*list=item;return true;
}
static void sc2_dialog_text_free(sc2DialogText_t *list) {
    while(list){sc2DialogText_t *next=list->next;free(list->value);free(list);list=next;}
}
typedef struct {
    bool live, ever_used, visible[SC2_DIALOG_PLAYER_MAX];
    bool image_visible;
    char *title;
    int32_t handle;
    int32_t frame_number;
    int32_t anchor, relative_anchor, relative_dialog, offset_x, offset_y;
} sc2Dialog_t;
typedef struct {
    bool live, ever_used;
    int32_t handle;
    int32_t dialog;
    sc2BaseFrame_t frame;
    sc2DialogText_t *texts;
    struct sc2DynamicPlayerState_s *players;
} sc2DynamicDialogControl_t;
typedef struct sc2DynamicPlayerState_s {
    uint32_t player;
    bool visible, position_set, color_set, value_set, enabled_set, enabled;
    int32_t width, height, anchor, relative_anchor, offset_x, offset_y;
    uint32_t relative_frame;
    float value, min_value, max_value, transparency_from, transparency_to;
    uint32_t transparency_start, transparency_duration;
    bool min_value_set, max_value_set, transparency_fading, transparency_set;
    uint32_t image;
    color32_t color;
    struct sc2DynamicPlayerState_s *next;
} sc2DynamicPlayerState_t;
static sc2Dialog_t dialogs[SC2_MAX_DIALOGS];
static sc2BaseFrame_t dialog_frames[SC2_MAX_DIALOGS];
static sc2DynamicDialogControl_t dynamic_dialog_controls[SC2_MAX_DIALOG_CONTROLS];
static int32_t dialog_n, dialog_last, dialog_control_last;
static int32_t dialog_handle_next, dialog_control_handle_next;
static uint32_t dynamic_frame_base;
static uint16_t dialog_fades[SC2_DIALOG_PLAYER_MAX];
static void sc2_hud_invalidate_player(uint32_t player);
static void sc2_dialog_clear_references(uint32_t target);

static int32_t sc2_dialog_slot(int32_t handle) {
    for (int32_t i=0;i<SC2_MAX_DIALOGS;i++) if (dialogs[i].live && dialogs[i].handle==handle) return i;
    return -1;
}
static int32_t sc2_dynamic_control_slot(int32_t handle) {
    for (int32_t i=0;i<SC2_MAX_DIALOG_CONTROLS;i++)
        if (dynamic_dialog_controls[i].live && dynamic_dialog_controls[i].handle==handle) return i;
    return -1;
}
static sc2DynamicPlayerState_t *sc2_dynamic_player_state(sc2DynamicDialogControl_t *control,uint32_t player,bool create) {
    for(sc2DynamicPlayerState_t *state=control->players;state;state=state->next)if(state->player==player)return state;
    if(!create)return NULL;
    sc2DynamicPlayerState_t *state=calloc(1,sizeof(*state));if(!state)return NULL;
    state->player=player;state->visible=true;state->width=100;state->height=24;
    state->next=control->players;control->players=state;return state;
}

static sc2BaseFrame_t *sc2_hud_find_path_from(sc2BaseFrame_t *frames, uint32_t count,
                                               uint32_t parent, char **parts,
                                               uint32_t part_index, uint32_t part_count) {
    for (uint32_t i = 0; i < count; i++) {
        if (frames[i].parent_index != parent || !frames[i].name ||
            strcasecmp(frames[i].name, parts[part_index])) continue;
        if (part_index + 1 == part_count) return &frames[i];
        sc2BaseFrame_t *match = sc2_hud_find_path_from(frames, count, frames[i].number,
                                                        parts, part_index + 1, part_count);
        if (match) return match;
    }
    return NULL;
}

void SC2_HUD_DialogControlsReset(void) {
    for (uint32_t i = 0; i < SC2_MAX_DIALOGS; i++) free(dialogs[i].title);
    for (uint32_t i=0;i<SC2_MAX_DIALOG_CONTROLS;i++) {
        sc2_dialog_text_free(dialog_controls[i].texts);
        sc2_dialog_text_free(dynamic_dialog_controls[i].texts);
        sc2DynamicPlayerState_t *state = dynamic_dialog_controls[i].players;
        while (state) {
            sc2DynamicPlayerState_t *next = state->next;
            free(state);
            state = next;
        }
    }
    memset(dialogs, 0, sizeof(dialogs));
    memset(dialog_frames, 0, sizeof(dialog_frames));
    memset(dynamic_dialog_controls, 0, sizeof(dynamic_dialog_controls));
    dialog_n = dialog_last = dialog_control_last = 0;
    dialog_handle_next = dialog_control_handle_next = 0;
    dynamic_frame_base = 0;
    memset(dialog_fades, 0, sizeof(dialog_fades));
    memset(dialog_controls, 0, sizeof(dialog_controls));
    memset(dialog_control_by_frame, 0, sizeof(dialog_control_by_frame));
    dialog_control_n = 0;
    dialog_last_created = 0;
}

int32_t SC2_HUD_DialogLastCreated(void) { return dialog_last; }
bool SC2_HUD_DialogSetImage(int32_t dialog,cstring_t image) {
    if(dialog==0)return true;
    int32_t slot=sc2_dialog_slot(dialog);
    if(slot<0||!image||!*image)return false;
    RESOURCE resource=sc2_hud_image_index(image);
    if(!resource)return false;
    dialog_frames[slot].type=FT_TEXTURE;
    dialog_frames[slot].sc2_type=SC2_FRAMETYPE_IMAGE;
    dialog_frames[slot].image=(uint32_t)resource;
    dialogs[slot].image_visible=true;
    sc2_hud_invalidate_player(UINT32_MAX);
    return true;
}
bool SC2_HUD_DialogSetImageVisible(int32_t dialog,bool visible) {
    if(dialog==0)return true;
    int32_t slot=sc2_dialog_slot(dialog);
    if(slot<0)return false;
    dialogs[slot].image_visible=visible;
    sc2_hud_invalidate_player(UINT32_MAX);
    return true;
}

int32_t SC2_HUD_DialogCreate(int32_t width, int32_t height, int32_t anchor,
                             int32_t x, int32_t y, bool modal) {
    (void)modal;
    if (width < 0 || height < 0 || anchor < 0 || anchor > 8) return 0;
    uint32_t layout_count = 0;
    sc2BaseFrame_t *frames = SC2_HUD_EnsureLayout(&layout_count);
    if (!frames || !layout_count) return 0;
    if (dynamic_frame_base==0) dynamic_frame_base=layout_count;
    if (dynamic_frame_base + SC2_MAX_DIALOGS + SC2_MAX_DIALOG_CONTROLS > SC2_MAX_FRAMES) return 0;
    int32_t slot=-1;
    for(int32_t i=0;i<SC2_MAX_DIALOGS;i++) if(!dialogs[i].live){slot=i;break;}
    if(slot<0 || dialog_handle_next==INT32_MAX) return 0;
    uint32_t parent = 0;
    sc2BaseFrame_t *root = SC2_LayoutFindFrameByType(SC2_FRAMETYPE_GAME_UI);
    if (root) parent = root->number;
    int32_t id = ++dialog_handle_next;
    sc2BaseFrame_t frame = {0};
    frame.number = dynamic_frame_base + (uint32_t)slot;
    frame.type = FT_FRAME; frame.sc2_type = SC2_FRAMETYPE_FRAME;
    frame.name = "GalaxyDialog"; frame.parent_index = parent;
    frame.size.width = (float)width; frame.size.height = (float)height;
    frame.color = (color32_t){255,255,255,255}; frame.alpha = 1.0f;
    uint32_t ax = (uint32_t)anchor % 3, ay = (uint32_t)anchor / 3;
    frame.points.x[ax] = (sc2BaseFramePoint_t){ .used=true, .targetPos=(uiFramePointPos_t)ax, .relative_index=parent, .offset=(float)x };
    frame.points.y[ay] = (sc2BaseFramePoint_t){ .used=true, .targetPos=(uiFramePointPos_t)ay, .relative_index=parent, .offset=-(float)y };
    dialog_frames[slot] = frame;
    dialogs[slot] = (sc2Dialog_t){ .live=true, .ever_used=true, .handle=id, .frame_number=(int32_t)frame.number,
        .anchor=anchor, .relative_anchor=anchor, .offset_x=x, .offset_y=y };
    for (uint32_t p=0; p<SC2_DIALOG_PLAYER_MAX; p++) dialogs[slot].visible[p]=true;
    dialog_n++;
    dialog_last = id;
    sc2_hud_invalidate_player(UINT32_MAX);
    return id;
}

int32_t SC2_HUD_DialogControlCreate(int32_t dialog, int32_t type) {
    int32_t dialog_slot=sc2_dialog_slot(dialog);
    if (dialog_slot<0 || (type!=1 && type!=2 && type!=3 && type!=12)) return 0;
    uint32_t i;
    for (i=0; i<SC2_MAX_DIALOG_CONTROLS; i++) if (!dynamic_dialog_controls[i].live) break;
    if (i == SC2_MAX_DIALOG_CONTROLS || dialog_control_handle_next>=INT32_MAX-SC2_DYNAMIC_CONTROL_HANDLE_BASE) return 0;
    sc2DynamicDialogControl_t *c=&dynamic_dialog_controls[i];
    memset(c,0,sizeof(*c)); c->live=true; c->ever_used=true; c->dialog=dialog; c->handle=SC2_DYNAMIC_CONTROL_HANDLE_BASE+(++dialog_control_handle_next);
    c->frame.number=dynamic_frame_base+SC2_MAX_DIALOGS+i;
    c->frame.parent_index=(uint32_t)dialogs[dialog_slot].frame_number;
    c->frame.name="GalaxyDialogControl"; c->frame.alpha=1.0f;
    c->frame.color=(color32_t){255,255,255,255}; c->frame.size.width=100; c->frame.size.height=24;
    c->frame.type=type == 1 ? FT_TEXT : type == 2 ? FT_TEXTURE : FT_FRAME;
    c->frame.sc2_type=type == 1 ? SC2_FRAMETYPE_LABEL : type == 2 ? SC2_FRAMETYPE_IMAGE : SC2_FRAMETYPE_FRAME;
    dialog_control_last = c->handle;
    sc2_hud_invalidate_player(UINT32_MAX);
    return c->handle;
}

bool SC2_HUD_DialogDestroy(int32_t dialog) {
    if(dialog==0)return true;
    int32_t slot=sc2_dialog_slot(dialog);
    if(slot<0)return false;
    sc2_dialog_clear_references((uint32_t)dialogs[slot].frame_number);
    dialogs[slot].live=false;
    free(dialogs[slot].title);dialogs[slot].title=NULL;
    for (uint32_t i=0;i<SC2_MAX_DIALOG_CONTROLS;i++)
        if (dynamic_dialog_controls[i].live && dynamic_dialog_controls[i].dialog==dialog)
            SC2_HUD_DialogControlDestroy(dynamic_dialog_controls[i].handle);
    sc2_hud_invalidate_player(UINT32_MAX); return true;
}
bool SC2_HUD_DialogDestroyAll(void) {
    bool ok=true;
    for(int32_t i=0;i<SC2_MAX_DIALOGS;i++)if(dialogs[i].live&&!SC2_HUD_DialogDestroy(dialogs[i].handle))ok=false;
    return ok;
}
bool SC2_HUD_DialogSetTitle(int32_t dialog,cstring_t title) {
    int32_t slot=sc2_dialog_slot(dialog);
    if(slot<0||!title)return false;
    char *copy=strdup(title);if(!copy)return false;
    free(dialogs[slot].title);dialogs[slot].title=copy;
    sc2_hud_invalidate_player(UINT32_MAX);return true;
}
bool SC2_HUD_DialogGetOffset(int32_t dialog,bool y_axis,int32_t *offset) {
    int32_t slot=sc2_dialog_slot(dialog);if(slot<0||!offset)return false;
    *offset=y_axis?dialogs[slot].offset_y:dialogs[slot].offset_x;return true;
}
bool SC2_HUD_DialogControlDestroy(int32_t control) {
    if(control==0)return true;
    int32_t i=sc2_dynamic_control_slot(control);
    if (i<0) return false;
    sc2_dialog_clear_references(dynamic_dialog_controls[i].frame.number);
    sc2DynamicDialogControl_t *c=&dynamic_dialog_controls[i];
    sc2_dialog_text_free(c->texts);c->texts=NULL;
    while(c->players){
        sc2DynamicPlayerState_t *next=c->players->next;
        if(c->players->transparency_fading&&dialog_fades[c->players->player])dialog_fades[c->players->player]--;
        free(c->players);c->players=next;
    }
    c->live=false; sc2_hud_invalidate_player(UINT32_MAX); return true;
}
bool SC2_HUD_DialogSetVisible(int32_t dialog,uint32_t player,bool visible) {
    if(dialog==0)return player<SC2_DIALOG_PLAYER_MAX;
    int32_t slot=sc2_dialog_slot(dialog);
    if(slot<0||player>=SC2_DIALOG_PLAYER_MAX)return false;
    dialogs[slot].visible[player]=visible; sc2_hud_invalidate_player(player); return true;
}
bool SC2_HUD_DialogControlSetVisible(int32_t control,uint32_t player,bool visible) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX;
    int32_t i=sc2_dynamic_control_slot(control);
    if(player>=SC2_DIALOG_PLAYER_MAX)return false;
    if(i<0) {
        int32_t index=control-1;
        if(index<0||index>=dialog_control_n)return false;
        dialog_controls[index].visible_set[player]=true;
        dialog_controls[index].visible[player]=visible;
        sc2_hud_invalidate_player(player);return true;
    }
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[i],player,true);
    if(!state)return false;state->visible=visible;sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlSetSize(int32_t control,uint32_t player,int32_t width,int32_t height) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX&&width>=0&&height>=0;
    int32_t i=sc2_dynamic_control_slot(control);
    if(player>=SC2_DIALOG_PLAYER_MAX||width<0||height<0)return false;
    if(i<0) {
        int32_t index=control-1;
        if(index<0||index>=dialog_control_n)return false;
        dialog_controls[index].width_set[player]=dialog_controls[index].height_set[player]=true;
        dialog_controls[index].width[player]=width;dialog_controls[index].height[player]=height;
        sc2_hud_invalidate_player(player);return true;
    }
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[i],player,true);
    if(!state)return false;state->width=width;state->height=height;sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlSetWidth(int32_t control,uint32_t player,int32_t width) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX&&width>=0;
    int32_t i=sc2_dynamic_control_slot(control);
    if(player>=SC2_DIALOG_PLAYER_MAX||width<0)return false;
    if(i<0) { int32_t index=control-1; if(index<0||index>=dialog_control_n)return false; dialog_controls[index].width_set[player]=true;dialog_controls[index].width[player]=width;sc2_hud_invalidate_player(player);return true; }
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[i],player,true);
    if(!state)return false;state->width=width;sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlSetHeight(int32_t control,uint32_t player,int32_t height) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX&&height>=0;
    int32_t i=sc2_dynamic_control_slot(control);
    if(player>=SC2_DIALOG_PLAYER_MAX||height<0)return false;
    if(i<0) { int32_t index=control-1; if(index<0||index>=dialog_control_n)return false; dialog_controls[index].height_set[player]=true;dialog_controls[index].height[player]=height;sc2_hud_invalidate_player(player);return true; }
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[i],player,true);
    if(!state)return false;state->height=height;sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlSetText(int32_t control,uint32_t player,cstring_t text) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX&&text!=NULL;
    int32_t i=sc2_dynamic_control_slot(control);
    if(player>=SC2_DIALOG_PLAYER_MAX||!text)return false;
    if(i<0) {
        int32_t index=control-1;if(index<0||index>=dialog_control_n)return false;
        if(!sc2_dialog_text_set(&dialog_controls[index].texts,player,false,text))return false;
        sc2_hud_invalidate_player(player);return true;
    }
    if(!sc2_dialog_text_set(&dynamic_dialog_controls[i].texts,player,false,text))return false;
    sc2_hud_invalidate_player(player); return true;
}
bool SC2_HUD_DialogControlSetTooltip(int32_t control,uint32_t player,cstring_t text) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX&&text!=NULL;
    int32_t i=sc2_dynamic_control_slot(control);
    if(player>=SC2_DIALOG_PLAYER_MAX||!text)return false;
    if(i<0) {
        int32_t index=control-1;if(index<0||index>=dialog_control_n)return false;
        if(!sc2_dialog_text_set(&dialog_controls[index].texts,player,true,text))return false;
        sc2_hud_invalidate_player(player);return true;
    }
    if(!sc2_dialog_text_set(&dynamic_dialog_controls[i].texts,player,true,text))return false;
    sc2_hud_invalidate_player(player); return true;
}
bool SC2_HUD_DialogControlSetImage(int32_t control,uint32_t player,cstring_t image) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX&&image!=NULL;
    int32_t i=sc2_dynamic_control_slot(control);
    if(i<0||player>=SC2_DIALOG_PLAYER_MAX||!image||!*image)return false;
    int resource=sc2_hud_image_index(image);
    if(!resource)return false;
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[i],player,true);
    if(!state)return false;state->image=(uint32_t)resource;
    sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlSetColor(int32_t control,uint32_t player,uint32_t rgba) {
    if(player>=SC2_DIALOG_PLAYER_MAX)return false;
    if(control==0)return true;
    color32_t color={(uint8_t)(rgba>>16),(uint8_t)(rgba>>8),(uint8_t)rgba,(uint8_t)(rgba>>24)};
    int32_t i=sc2_dynamic_control_slot(control);
    if(i<0){int32_t index=control-1;if(index<0||index>=dialog_control_n)return false;dialog_controls[index].color_set[player]=true;dialog_controls[index].color[player]=color;}
    else {sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[i],player,true);if(!state)return false;state->color_set=true;state->color=color;}
    sc2_hud_invalidate_player(player);return true;
}
static void sc2_dialog_anchor(sc2BaseFrame_t *frame,int32_t anchor,int32_t x,int32_t y,uint32_t parent) {
    memset(frame->points.x,0,sizeof(frame->points.x)); memset(frame->points.y,0,sizeof(frame->points.y));
    uint32_t ax=(uint32_t)anchor%3, ay=(uint32_t)anchor/3;
    frame->points.x[ax]=(sc2BaseFramePoint_t){.used=true,.targetPos=(uiFramePointPos_t)ax,.relative_index=parent,.offset=(float)x};
    frame->points.y[ay]=(sc2BaseFramePoint_t){.used=true,.targetPos=(uiFramePointPos_t)ay,.relative_index=parent,.offset=-(float)y};
}
static void sc2_dialog_anchor_relative(sc2BaseFrame_t *frame, int32_t anchor, int32_t relative_anchor,
                                       int32_t x, int32_t y, uint32_t relative) {
    memset(frame->points.x, 0, sizeof(frame->points.x));
    memset(frame->points.y, 0, sizeof(frame->points.y));
    uint32_t const ax = (uint32_t)anchor % 3, ay = (uint32_t)anchor / 3;
    uint32_t const rx = (uint32_t)relative_anchor % 3, ry = (uint32_t)relative_anchor / 3;
    frame->points.x[ax] = (sc2BaseFramePoint_t){
        .used = true, .targetPos = (uiFramePointPos_t)rx, .relative_index = relative, .offset = (float)x };
    frame->points.y[ay] = (sc2BaseFramePoint_t){
        .used = true, .targetPos = (uiFramePointPos_t)ry, .relative_index = relative, .offset = -(float)y };
}
static void sc2_dialog_clear_references(uint32_t target) {
    for (uint32_t i = 0; i < SC2_MAX_DIALOGS; i++) {
        if (!dialogs[i].live) continue;
        sc2BaseFrame_t *frame = &dialog_frames[i];
        bool refers = false;
        for (uint32_t k = 0; k < FPP_COUNT; k++) {
            if ((frame->points.x[k].used && frame->points.x[k].relative_index == target) ||
                (frame->points.y[k].used && frame->points.y[k].relative_index == target)) refers = true;
        }
        if (refers) {
            sc2_dialog_anchor(frame, dialogs[i].anchor, dialogs[i].offset_x, dialogs[i].offset_y, frame->parent_index);
            dialogs[i].relative_dialog = 0;
            dialogs[i].relative_anchor = dialogs[i].anchor;
        }
    }
    for (uint32_t i = 0; i < SC2_MAX_DIALOG_CONTROLS; i++) {
        sc2DynamicDialogControl_t *control = &dynamic_dialog_controls[i];
        for (sc2DynamicPlayerState_t *state = control->players; state; state = state->next) {
            if (state->position_set && state->relative_frame == target) {
                state->relative_frame = control->frame.parent_index;
                state->relative_anchor = state->anchor;
            }
        }
    }
    for (uint32_t i = 0; i < dialog_control_n; i++) {
        for (uint32_t player = 0; player < SC2_DIALOG_PLAYER_MAX; player++) {
            sc2DialogPosition_t *position = &dialog_controls[i].position[player];
            if (position->set && position->relative_frame == target) {
                position->relative_frame = UINT32_MAX;
                position->relative_anchor = position->anchor;
            }
        }
    }
}
static bool sc2_dialog_position_valid(int32_t anchor,int32_t x,int32_t y) {
    float scaled_x=(float)x*UI_FRAMEPOINT_SCALE,scaled_y=-(float)y*UI_FRAMEPOINT_SCALE;
    return anchor>=0&&anchor<=8&&isfinite(scaled_x)&&isfinite(scaled_y)&&
        scaled_x>=INT16_MIN&&scaled_x<=INT16_MAX&&scaled_y>=INT16_MIN&&scaled_y<=INT16_MAX;
}
bool SC2_HUD_DialogSetPosition(int32_t dialog,int32_t anchor,int32_t x,int32_t y) {
    if (dialog == 0) return sc2_dialog_position_valid(anchor, x, y);
    int32_t const slot = sc2_dialog_slot(dialog);
    if (slot < 0 || !sc2_dialog_position_valid(anchor, x, y)) return false;
    sc2_dialog_anchor(&dialog_frames[slot], anchor, x, y, dialog_frames[slot].parent_index);
    dialogs[slot].anchor = anchor;
    dialogs[slot].relative_anchor = anchor;
    dialogs[slot].relative_dialog = 0;
    dialogs[slot].offset_x = x;
    dialogs[slot].offset_y = y;
    sc2_hud_invalidate_player(UINT32_MAX);
    return true;
}
static bool sc2_dialog_relative_target(int32_t relative,uint32_t *frame) {
    if (!frame || relative < 0) return false;
    if (relative == 0) { *frame = UINT32_MAX; return true; }
    int32_t const slot = sc2_dialog_slot(relative);
    if (slot >= 0) { *frame = (uint32_t)dialogs[slot].frame_number; return true; }
    int32_t const control = sc2_dynamic_control_slot(relative);
    if (control >= 0) { *frame = dynamic_dialog_controls[control].frame.number; return true; }
    int32_t const index = relative - 1;
    if (index >= 0 && (uint32_t)index < dialog_control_n) {
        *frame = dialog_controls[index].frame_number;
        return true;
    }
    return false;
}
static bool sc2_dialog_relative_valid(uint32_t source, uint32_t target, int32_t anchor,
                                      int32_t relative_anchor, int32_t x, int32_t y) {
    if (anchor < 0 || anchor > 8 || relative_anchor < 0 || relative_anchor > 8 ||
        !sc2_dialog_position_valid(anchor, x, y)) return false;
    if (target == UINT32_MAX) return true;
    if (target == source) return false;
    /* A proposed edge is rejected when following existing single-parent anchors reaches its source. */
    for (uint32_t n = 0; n < SC2_MAX_FRAMES; n++) {
        if (target == source) return false;
        if (target >= dynamic_frame_base && target < dynamic_frame_base + SC2_MAX_DIALOGS) {
            sc2BaseFrame_t const *frame = &dialog_frames[target - dynamic_frame_base];
            uint32_t next = UINT32_MAX;
            for (uint32_t k = 0; k < FPP_COUNT; k++) {
                if (frame->points.x[k].used && frame->points.x[k].relative_index != frame->parent_index) {
                    next = frame->points.x[k].relative_index;
                    break;
                }
            }
            if (next == UINT32_MAX) {
                for (uint32_t k = 0; k < FPP_COUNT; k++) {
                    if (frame->points.y[k].used && frame->points.y[k].relative_index != frame->parent_index) {
                        next = frame->points.y[k].relative_index;
                        break;
                    }
                }
            }
            if (next == UINT32_MAX) break;
            target = next;
            continue;
        }
        if (target >= dynamic_frame_base + SC2_MAX_DIALOGS &&
            target < dynamic_frame_base + SC2_MAX_DIALOGS + SC2_MAX_DIALOG_CONTROLS) {
            sc2DynamicDialogControl_t const *control =
                &dynamic_dialog_controls[target - dynamic_frame_base - SC2_MAX_DIALOGS];
            sc2DynamicPlayerState_t const *state = control->players;
            if (!state || !state->position_set) break;
            target = state->relative_frame;
            continue;
        }
        uint16_t const index = target < SC2_MAX_FRAMES ? dialog_control_by_frame[target] : 0;
        if (!index) break;
        sc2DialogPosition_t const *position = &dialog_controls[index - 1].position[0];
        if (!position->set || position->relative_frame == UINT32_MAX) break;
        target = position->relative_frame;
    }
    return true;
}
bool SC2_HUD_DialogSetPositionRelative(int32_t dialog, int32_t anchor, int32_t relative,
                                       int32_t relative_anchor, int32_t x, int32_t y) {
    int32_t const slot = sc2_dialog_slot(dialog);
    uint32_t target;
    if (slot < 0 || !sc2_dialog_relative_target(relative, &target) ||
        !sc2_dialog_relative_valid((uint32_t)dialogs[slot].frame_number, target, anchor, relative_anchor, x, y))
        return false;
    sc2_dialog_anchor_relative(&dialog_frames[slot], anchor, relative_anchor, x, y, target);
    dialogs[slot].anchor = anchor;
    dialogs[slot].relative_anchor = relative_anchor;
    dialogs[slot].relative_dialog = relative;
    dialogs[slot].offset_x = x;
    dialogs[slot].offset_y = y;
    sc2_hud_invalidate_player(UINT32_MAX);
    return true;
}
bool SC2_HUD_DialogSetSize(int32_t dialog,int32_t width,int32_t height) {
    if(width<0||height<0)return false;
    if(dialog==0)return true;
    int32_t slot=sc2_dialog_slot(dialog);if(slot<0)return false;
    dialog_frames[slot].size.width=(float)width;dialog_frames[slot].size.height=(float)height;
    sc2_hud_invalidate_player(UINT32_MAX);return true;
}
bool SC2_HUD_DialogSetTransparency(int32_t dialog,float transparency) {
    if(!isfinite(transparency)||transparency<0.0f||transparency>100.0f)return false;
    if(dialog==0)return true;
    int32_t slot=sc2_dialog_slot(dialog);if(slot<0)return false;
    dialog_frames[slot].alpha=1.0f-transparency/100.0f;sc2_hud_invalidate_player(UINT32_MAX);return true;
}
bool SC2_HUD_DialogGetSize(int32_t dialog,int32_t *width,int32_t *height) {
    int32_t slot=sc2_dialog_slot(dialog);if(slot<0||!width||!height)return false;
    *width=(int32_t)dialog_frames[slot].size.width;*height=(int32_t)dialog_frames[slot].size.height;return true;
}
bool SC2_HUD_DialogIsVisible(int32_t dialog,uint32_t player,bool *visible) {
    int32_t slot=sc2_dialog_slot(dialog);if(slot<0||player>=SC2_DIALOG_PLAYER_MAX||!visible)return false;
    *visible=dialogs[slot].visible[player];return true;
}
bool SC2_HUD_DialogControlGetDialog(int32_t control,int32_t *dialog) {
    int32_t slot=sc2_dynamic_control_slot(control);if(slot<0||!dialog)return false;
    *dialog=dynamic_dialog_controls[slot].dialog;return true;
}
bool SC2_HUD_DialogControlGetSize(int32_t control,uint32_t player,int32_t *width,int32_t *height) {
    if(player>=SC2_DIALOG_PLAYER_MAX||!width||!height)return false;
    int32_t slot=sc2_dynamic_control_slot(control);
    if(slot>=0){sc2DynamicPlayerState_t *s=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,false);
        *width=s?s->width:(int32_t)dynamic_dialog_controls[slot].frame.size.width;
        *height=s?s->height:(int32_t)dynamic_dialog_controls[slot].frame.size.height;return true;}
    int32_t index=control-1;if(index<0||index>=dialog_control_n)return false;
    sc2DialogControl_t *c=&dialog_controls[index];
    *width=c->width_set[player]?c->width[player]:0;*height=c->height_set[player]?c->height[player]:0;return true;
}
bool SC2_HUD_DialogControlIsVisible(int32_t control,uint32_t player,bool *visible) {
    if(player>=SC2_DIALOG_PLAYER_MAX||!visible)return false;
    int32_t slot=sc2_dynamic_control_slot(control);
    if(slot>=0){sc2DynamicPlayerState_t *s=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,false);*visible=!s||s->visible;return true;}
    int32_t index=control-1;if(index<0||index>=dialog_control_n)return false;
    *visible=!dialog_controls[index].visible_set[player]||dialog_controls[index].visible[player];return true;
}
bool SC2_HUD_DialogControlSetValue(int32_t control,uint32_t player,float value) {
    if(player>=SC2_DIALOG_PLAYER_MAX||!isfinite(value))return false;
    int32_t slot=sc2_dynamic_control_slot(control);if(slot<0)return false;
    sc2DynamicPlayerState_t *s=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,true);if(!s)return false;
    s->value=value;s->value_set=true;sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlSetFixed(int32_t control,uint32_t player,int32_t property,float value) {
    if(player>=SC2_DIALOG_PLAYER_MAX||!isfinite(value)||property<8||property>10)return false;
    int32_t slot=sc2_dynamic_control_slot(control);if(slot<0)return false;
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,true);
    if(!state)return false;
    if(property==8){state->min_value=value;state->min_value_set=true;}
    else if(property==9){state->max_value=value;state->max_value_set=true;}
    else {state->value=value;state->value_set=true;}
    sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlGetFixed(int32_t control,uint32_t player,int32_t property,float *value) {
    if(player>=SC2_DIALOG_PLAYER_MAX||!value||property<8||property>10)return false;
    int32_t slot=sc2_dynamic_control_slot(control);if(slot<0)return false;
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,false);
    *value=0.0f;
    if(state&&property==8&&state->min_value_set)*value=state->min_value;
    else if(state&&property==9&&state->max_value_set)*value=state->max_value;
    else if(state&&property==10&&state->value_set)*value=state->value;
    return true;
}
bool SC2_HUD_DialogControlFadeTransparency(int32_t control,uint32_t player,float duration,float target) {
    if(player>=SC2_DIALOG_PLAYER_MAX||!isfinite(duration)||duration<0.0f||duration>4294967.0f||
       !isfinite(target)||target<0.0f||target>100.0f)return false;
    int32_t slot=sc2_dynamic_control_slot(control);if(slot<0)return false;
    sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,true);
    if(!state)return false;
    uint32_t now=gi.GetTime();
    bool was_fading=state->transparency_fading;
    float current=state->transparency_set?state->transparency_to:0.0f;
    if(state->transparency_fading&&state->transparency_duration) {
        float progress=(float)(uint32_t)(now-state->transparency_start)/(float)state->transparency_duration;
        if(progress<1.0f)current=state->transparency_from+(state->transparency_to-state->transparency_from)*progress;
        else { state->transparency_fading=false;was_fading=false;dialog_fades[player]--; }
    }
    state->transparency_from=current;state->transparency_to=target;
    state->transparency_start=now;state->transparency_duration=(uint32_t)lrintf(duration*1000.0f);
    state->transparency_fading=state->transparency_duration>0;state->transparency_set=true;
    if(state->transparency_fading&&!was_fading)dialog_fades[player]++;
    if(!state->transparency_fading&&was_fading)dialog_fades[player]--;
    if(!state->transparency_fading)state->transparency_from=target;
    sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlSetEnabled(int32_t control,uint32_t player,bool enabled) {
    if(player>=SC2_DIALOG_PLAYER_MAX)return false;
    int32_t slot=sc2_dynamic_control_slot(control);
    if(slot>=0){sc2DynamicPlayerState_t *s=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,true);if(!s)return false;s->enabled=enabled;s->enabled_set=true;}
    else {int32_t index=control-1;if(index<0||index>=dialog_control_n)return false;dialog_controls[index].enabled[player]=enabled;dialog_controls[index].enabled_set[player]=true;}
    sc2_hud_invalidate_player(player);return true;
}
bool SC2_HUD_DialogControlIsEnabled(int32_t control,uint32_t player,bool *enabled) {
    if(player>=SC2_DIALOG_PLAYER_MAX||!enabled)return false;
    int32_t slot=sc2_dynamic_control_slot(control);
    if(slot>=0){sc2DynamicPlayerState_t *s=sc2_dynamic_player_state(&dynamic_dialog_controls[slot],player,false);*enabled=!s||!s->enabled_set||s->enabled;return true;}
    int32_t index=control-1;if(index<0||index>=dialog_control_n)return false;
    *enabled=!dialog_controls[index].enabled_set[player]||dialog_controls[index].enabled[player];return true;
}
void SC2_HUD_SetActivePlayer(uint32_t player) { hud_active_player = player; }
bool SC2_HUD_DialogFadeActive(uint32_t player) { return player<SC2_DIALOG_PLAYER_MAX&&dialog_fades[player]>0; }

static void sc2_hud_invalidate_player(uint32_t player) {
    for (uint32_t i = 0; i < globals.max_clients; i++) {
        edict_t *client = &sc2_edicts[i];
        if (client->client && (player == UINT32_MAX || client->client->ps.number == player))
            client->client->hud_hash = 0;
    }
}

bool SC2_HUD_DialogControlHookup(int32_t type, cstring_t path, int32_t *control) {
    if (type != 12 || !path || !*path) return false; /* c_triggerControlTypePanel */
    uint32_t count = 0;
    sc2BaseFrame_t *frames = SC2_HUD_EnsureLayout(&count);
    if (!frames || !count || count > SC2_MAX_FRAMES) return false;
    char copy[512];
    size_t length = strlen(path);
    if (length >= sizeof(copy) || path[0] == '/' || path[length - 1] == '/' || strstr(path, "//")) return false;
    memcpy(copy, path, length + 1);
    char *parts[64];
    uint32_t part_count = 0;
    char *part = copy;
    while (part) {
        if (part_count == sizeof(parts) / sizeof(*parts)) return false;
        parts[part_count++] = part;
        char *separator = strchr(part, '/');
        if (separator) { *separator = '\0'; part = separator + 1; }
        else part = NULL;
    }
    sc2BaseFrame_t *frame = NULL;
    for (uint32_t i = 0; i < count && !frame; i++) {
        if (!frames[i].name || strcasecmp(frames[i].name, parts[0])) continue;
        frame = part_count == 1 ? &frames[i] :
            sc2_hud_find_path_from(frames, count, frames[i].number, parts, 1, part_count);
    }
    if (!frame || frame->type != FT_FRAME || frame->number >= SC2_MAX_FRAMES ||
        frame->number >= INT32_MAX) return false;
    for (uint32_t i = 0; i < dialog_control_n; i++) {
        if (dialog_controls[i].frame_number == frame->number) {
            dialog_last_created = (int32_t)i + 1;
            dialog_control_last = dialog_last_created;
            if (control) *control = dialog_last_created;
            return true;
        }
    }
    if (dialog_control_n >= SC2_MAX_DIALOG_CONTROLS) return false;
    dialog_controls[dialog_control_n].frame_number = frame->number;
    dialog_control_by_frame[frame->number] = (uint16_t)(dialog_control_n + 1);
    dialog_last_created = (int32_t)++dialog_control_n;
    dialog_control_last = dialog_last_created;
    if (control) *control = dialog_last_created;
    for (uint32_t i = 0; i < globals.max_clients; i++)
        if (sc2_edicts[i].client) sc2_edicts[i].client->hud_hash = 0;
    return true;
}

int32_t SC2_HUD_DialogControlLastCreated(void) { return dialog_control_last ? dialog_control_last : dialog_last_created; }

bool SC2_HUD_DialogControlSetPosition(int32_t control, uint32_t player,
                                      int32_t anchor, int32_t offset_x, int32_t offset_y) {
    if(control==0)return player<SC2_DIALOG_PLAYER_MAX&&sc2_dialog_position_valid(anchor,offset_x,offset_y);
    int32_t dynamic_index=sc2_dynamic_control_slot(control);
    if (dynamic_index >= 0) {
        if (player >= SC2_DIALOG_PLAYER_MAX || !sc2_dialog_position_valid(anchor,offset_x,offset_y)) return false;
        sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(&dynamic_dialog_controls[dynamic_index],player,true);
        if(!state)return false;state->position_set=true;state->anchor=anchor;state->relative_anchor=anchor;
        state->relative_frame=dynamic_dialog_controls[dynamic_index].frame.parent_index;state->offset_x=offset_x;state->offset_y=offset_y;
        sc2_hud_invalidate_player(player); return true;
    }
    if (control <= 0 || player >= SC2_DIALOG_PLAYER_MAX || anchor < 0 || anchor > 8)
        return false;
    float const x = (float)offset_x * UI_FRAMEPOINT_SCALE;
    float const y = -(float)offset_y * UI_FRAMEPOINT_SCALE;
    if (!isfinite(x) || !isfinite(y) || x < INT16_MIN || x > INT16_MAX ||
        y < INT16_MIN || y > INT16_MAX) return false;
    uint32_t index = (uint32_t)(control - 1);
    if (index >= dialog_control_n) return false;
    dialog_controls[index].position[player] = (sc2DialogPosition_t){
        .set = true, .anchor = (uint8_t)anchor, .relative_anchor = (uint8_t)anchor,
        .relative_frame = UINT32_MAX,
        .offset_x = offset_x, .offset_y = offset_y,
    };
    sc2_hud_invalidate_player(player);
    return true;
}
bool SC2_HUD_DialogControlSetPositionRelative(int32_t control,uint32_t player,int32_t anchor,int32_t relative,
                                               int32_t relative_anchor,int32_t x,int32_t y) {
    if (player >= SC2_DIALOG_PLAYER_MAX) return false;
    uint32_t target;
    if (!sc2_dialog_relative_target(relative, &target)) return false;
    int32_t const dynamic_index = sc2_dynamic_control_slot(control);
    uint32_t source;
    if (dynamic_index >= 0) source = dynamic_dialog_controls[dynamic_index].frame.number;
    else {
        if (control <= 0 || (uint32_t)(control - 1) >= dialog_control_n) return false;
        source = dialog_controls[control - 1].frame_number;
    }
    if (!sc2_dialog_relative_valid(source, target, anchor, relative_anchor, x, y)) return false;
    uint32_t const actual = target;
    if (dynamic_index >= 0) {
        sc2DynamicPlayerState_t *state = sc2_dynamic_player_state(&dynamic_dialog_controls[dynamic_index], player, true);
        if (!state) return false;
        state->position_set = true;
        state->anchor = anchor;
        state->relative_anchor = relative_anchor;
        state->relative_frame = actual;
        state->offset_x = x;
        state->offset_y = y;
    } else {
        dialog_controls[control - 1].position[player] = (sc2DialogPosition_t){
            .set = true, .anchor = (uint8_t)anchor, .relative_anchor = (uint8_t)relative_anchor,
            .relative_frame = actual, .offset_x = x, .offset_y = y };
    }
    sc2_hud_invalidate_player(player);
    return true;
}

static void sc2_hud_apply_dialog_position(uiFrame_t *out, sc2BaseFrame_t const *frame) {
    if (hud_active_player >= SC2_DIALOG_PLAYER_MAX || frame->number >= SC2_MAX_FRAMES) return;
    uint16_t const index = dialog_control_by_frame[frame->number];
    if (!index) return;
    sc2DialogPosition_t const *position = &dialog_controls[index - 1].position[hud_active_player];
    if (!position->set) return;
    uint8_t const x = position->anchor % 3;
    uint8_t const y = position->anchor / 3;
    memset(out->points.x, 0, sizeof(out->points.x));
    memset(out->points.y, 0, sizeof(out->points.y));
    uint8_t const relative = position->relative_frame == UINT32_MAX ? UI_PARENT : (uint8_t)get_wire(position->relative_frame);
    out->points.x[x] = (uiFramePoint_t){ .used = 1,
        .targetPos = (uiFramePointPos_t)(position->relative_anchor % 3), .relativeTo = relative,
        .offset = (int16_t)((float)position->offset_x * UI_FRAMEPOINT_SCALE) };
    out->points.y[y] = (uiFramePoint_t){ .used = 1,
        .targetPos = (uiFramePointPos_t)(position->relative_anchor / 3), .relativeTo = relative,
        .offset = (int16_t)(-(float)position->offset_y * UI_FRAMEPOINT_SCALE) };
}

#include "hud_dialog_dynamic.h"

void SC2_HUD_ReserveDialogControls(sc2BaseFrame_t const *frames, uint32_t count) {
    if (!frames) return;
    if (count > SC2_MAX_FRAMES) count = SC2_MAX_FRAMES;
    for (uint32_t i = 0; i < dialog_control_n; i++) {
        uint32_t frame = dialog_controls[i].frame_number;
        if (frame < count) {
            SC2_HUD_ReserveAncestors(frames, &frames[frame]);
            SC2_HUD_ReserveTree(frames, count, &frames[frame]);
        }
    }
    for(uint32_t i=0;i<SC2_MAX_DIALOGS;i++)if(dialogs[i].live) {
        if(dialog_frames[i].parent_index<count) SC2_HUD_ReserveAncestors(frames,&frames[dialog_frames[i].parent_index]);
        assign_number(dialog_frames[i].number);
    }
    for(uint32_t i=0;i<SC2_MAX_DIALOG_CONTROLS;i++)if(dynamic_dialog_controls[i].live)
        assign_number(dynamic_dialog_controls[i].frame.number);
}

void SC2_HUD_WriteDialogControls(edict_t *ent, sc2BaseFrame_t const *frames, uint32_t count) {
    if (!ent || !ent->client || !frames) return;
    if (count > SC2_MAX_FRAMES) count = SC2_MAX_FRAMES;
    for (uint32_t i = 0; i < dialog_control_n; i++) {
        uint32_t frame = dialog_controls[i].frame_number;
        if (frame < count) {
            SC2_HUD_WriteAncestors(frames, count, &frames[frame]);
            SC2_HUD_WriteFrameWithChildren(frames, count, &frames[frame]);
        }
    }
    if (hud_active_player >= SC2_DIALOG_PLAYER_MAX) return;
    for (uint32_t d=0; d<SC2_MAX_DIALOGS; d++) {
        if (!dialogs[d].ever_used) continue;
        sc2BaseFrame_t root=dialog_frames[d];
        if(dialogs[d].title){root.type=FT_TEXT;root.sc2_type=SC2_FRAMETYPE_LABEL;root.text=dialogs[d].title;}
        if (!dialogs[d].live || !dialogs[d].visible[hud_active_player]) root.ui_flags |= SC2_UIFLAG_HIDDEN;
        if (!dialogs[d].image_visible && !dialogs[d].title) { root.type=FT_FRAME; root.image=0; }
        if (root.parent_index < count) SC2_HUD_WriteAncestors(frames,count,&frames[root.parent_index]);
        SC2_HUD_WriteFrame(&root);
        for (uint32_t i=0;i<SC2_MAX_DIALOG_CONTROLS;i++) {
            sc2DynamicDialogControl_t *c=&dynamic_dialog_controls[i];
            if (!c->ever_used || c->dialog != dialogs[d].handle) continue;
            sc2BaseFrame_t child=c->frame;
            sc2DynamicPlayerState_t *state=sc2_dynamic_player_state(c,hud_active_player,false);
            if(state&&state->position_set)sc2_dialog_anchor_relative(&child,state->anchor,state->relative_anchor,
                state->offset_x,state->offset_y,state->relative_frame);
            if(state){child.size.width=(float)state->width;child.size.height=(float)state->height;}
            child.text=sc2_dialog_text_get(c->texts,hud_active_player,false);
            child.tooltip=sc2_dialog_text_get(c->texts,hud_active_player,true);
            if(state&&state->color_set)child.color=state->color;
            if(state&&state->image) { child.type=FT_TEXTURE;child.sc2_type=SC2_FRAMETYPE_IMAGE;child.image=state->image; }
            if(state&&state->transparency_set)
                child.alpha=1.0f-sc2_hud_dialog_transparency(state,gi.GetTime())/100.0f;
            if (!c->live || !dialogs[d].live || !dialogs[d].visible[hud_active_player] || (state&&!state->visible)) child.ui_flags |= SC2_UIFLAG_HIDDEN;
            SC2_HUD_WriteFrame(&child);
        }
    }
    for(uint32_t i=0;i<SC2_MAX_DIALOG_CONTROLS;i++) {
        sc2DynamicDialogControl_t const *c=&dynamic_dialog_controls[i];
        if(!c->ever_used||c->live)continue;
        sc2BaseFrame_t hidden=c->frame;
        hidden.ui_flags|=SC2_UIFLAG_HIDDEN;
        SC2_HUD_WriteFrame(&hidden);
    }
}

static void sc2_hud_hide_optional_panels(void) {
    static cstring_t hide_names[] = {
        "PausePanel", "ConversationPanel", "TalkerPanel",
        "ResourceRequestAlertPanel", "HeroPanel", "InventoryPanel",
        "CreditsPanel", "TipAlertMovingFrame", "TipAlertPanel",
        "RevealPanel", "AlliancePanel", "TeamResourcePanel",
        "LeaderPanel", "ChatBar", "SystemAlertPanel",
        /* TODO: show CommandTooltip only on command-button hover; hide for now. */
        "CommandTooltip", "MinimapPanelTooltip",
        /* InfopanelModel, MinimapModel, CommandPanelModel are now rendered
         * via FT_PORTRAIT + R_ExtractEntityCamera. */
        NULL,
    };

    for (int i = 0; hide_names[i]; i++) {
        sc2BaseFrame_t *f = SC2_LayoutFindFrameByName(hide_names[i]);
        if (f) f->ui_flags |= SC2_UIFLAG_HIDDEN;
    }
}

sc2BaseFrame_t *SC2_HUD_EnsureLayout(uint32_t *count) {
    if (!layout_loaded) {
        layout_loaded = true;
        SC2_HUD_LoadStrings();
        layout_ok = SC2_LayoutBuildGameUI();
        if (layout_ok)
            sc2_hud_hide_optional_panels();
    }
    if (layout_ok) return SC2_LayoutGetFrames(count);
    /* Layout data is authoritative: returning no frames keeps parse/load failures visible. */
    if (count) *count = 0;
    return NULL;
}

/* ------------------------------------------------------------------ */

void SC2_HUD_ResetMap(void) {
    SC2_HUD_DialogControlsReset();
    hud_active_player = UINT32_MAX;
    SC2_HUD_FreeStrings();
    layout_loaded=layout_ok=false;
    portrait_model=0;
    SC2_LayoutShutdown();
}

void SC2_HUD_WriteStart(uint32_t layer) {
    reset_frame_write();
    gi.Write(PF_BYTE, &(int32_t){ svc_layout });
    gi.Write(PF_BYTE, &(int32_t){ layer });
}

void SC2_HUD_WriteEnd(edict_t *ent) {
    gi.Write(PF_LONG,  &(int32_t){ 0 });  /* bits=0  — frame terminator */
    gi.Write(PF_SHORT, &(int32_t){ 0 });  /* number=0 */
    if (ent) gi.unicast(ent);
}

void SC2_HUD_WriteLayout(edict_t *ent, sc2BaseFrame_t const *frames, uint32_t count,
                         sc2BaseFrame_t const *root, uint32_t layer) {
    SC2_HUD_WriteStart(layer);
    SC2_HUD_ReserveTree(frames,count,root);
    SC2_HUD_WriteFrameWithChildren(frames, count, root);
    SC2_HUD_WriteEnd(ent);
}
