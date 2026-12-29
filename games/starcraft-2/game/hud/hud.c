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
    if (frame->ui_flags & SC2_UIFLAG_HIDDEN) {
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
#define SC2_DIALOG_PLAYER_MAX 32
#define SC2_MAX_DIALOG_CONTROLS 256
typedef struct {
    bool set;
    uint8_t anchor;
    int32_t offset_x, offset_y;
} sc2DialogPosition_t;
typedef struct {
    uint32_t frame_number;
    sc2DialogPosition_t position[SC2_DIALOG_PLAYER_MAX];
} sc2DialogControl_t;
static sc2DialogControl_t dialog_controls[SC2_MAX_DIALOG_CONTROLS];
static uint32_t dialog_control_n;
static int32_t dialog_last_created;
static uint32_t hud_active_player = UINT32_MAX;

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
    memset(dialog_controls, 0, sizeof(dialog_controls));
    dialog_control_n = 0;
    dialog_last_created = 0;
}

void SC2_HUD_SetActivePlayer(uint32_t player) { hud_active_player = player; }

static void sc2_hud_invalidate_player(uint32_t player) {
    for (uint32_t i = 0; i < globals.max_clients; i++) {
        edict_t *client = &sc2_edicts[i];
        if (client->client && client->client->ps.number == player)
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
            if (control) *control = dialog_last_created;
            return true;
        }
    }
    if (dialog_control_n >= SC2_MAX_DIALOG_CONTROLS) return false;
    dialog_controls[dialog_control_n].frame_number = frame->number;
    dialog_last_created = (int32_t)++dialog_control_n;
    if (control) *control = dialog_last_created;
    for (uint32_t i = 0; i < globals.max_clients; i++)
        if (sc2_edicts[i].client) sc2_edicts[i].client->hud_hash = 0;
    return true;
}

int32_t SC2_HUD_DialogControlLastCreated(void) { return dialog_last_created; }

bool SC2_HUD_DialogControlSetPosition(int32_t control, uint32_t player,
                                      int32_t anchor, int32_t offset_x, int32_t offset_y) {
    if (control <= 0 || player >= SC2_DIALOG_PLAYER_MAX || anchor < 0 || anchor > 8)
        return false;
    float const x = (float)offset_x * UI_FRAMEPOINT_SCALE;
    float const y = -(float)offset_y * UI_FRAMEPOINT_SCALE;
    if (!isfinite(x) || !isfinite(y) || x < INT16_MIN || x > INT16_MAX ||
        y < INT16_MIN || y > INT16_MAX) return false;
    uint32_t index = (uint32_t)(control - 1);
    if (index >= dialog_control_n) return false;
    dialog_controls[index].position[player] = (sc2DialogPosition_t){
        .set = true, .anchor = (uint8_t)anchor,
        .offset_x = offset_x, .offset_y = offset_y,
    };
    sc2_hud_invalidate_player(player);
    return true;
}

static void sc2_hud_apply_dialog_position(uiFrame_t *out, sc2BaseFrame_t const *frame) {
    if (hud_active_player >= SC2_DIALOG_PLAYER_MAX) return;
    sc2DialogPosition_t const *position = NULL;
    for (uint32_t i = 0; i < dialog_control_n; i++)
        if (dialog_controls[i].frame_number == frame->number) {
            position = &dialog_controls[i].position[hud_active_player];
            break;
        }
    if (!position) return;
    if (!position->set) return;
    uint8_t const x = position->anchor % 3;
    uint8_t const y = position->anchor / 3;
    memset(out->points.x, 0, sizeof(out->points.x));
    memset(out->points.y, 0, sizeof(out->points.y));
    out->points.x[x] = (uiFramePoint_t){ .used = 1, .targetPos = (uiFramePointPos_t)x,
        .relativeTo = UI_PARENT, .offset = (int16_t)((float)position->offset_x * UI_FRAMEPOINT_SCALE) };
    out->points.y[y] = (uiFramePoint_t){ .used = 1, .targetPos = (uiFramePointPos_t)y,
        .relativeTo = UI_PARENT, .offset = (int16_t)(-(float)position->offset_y * UI_FRAMEPOINT_SCALE) };
}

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
