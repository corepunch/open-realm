/*
 * hud.h — SC2 server-authored HUD: sc2BaseFrame_t → uiFrame_t bridge.
 *
 * Mirrors the WC3 hud_local.h pattern.  The server reads parsed .SC2Layout
 * data (sc2BaseFrame_t arrays from menu_layout.h), overlays dynamic state
 * (stat bindings, text, visibility), converts to uiFrame_t, and sends via
 * svc_layout.  The client (cl_unit_layout.c) renders generically.
 *
 * Pipeline:
 *   SC2_LayoutBuildGameUI() → sc2BaseFrame_t[] → SC2_HUD_WriteLayout()
 *   → uiFrame_t per frame → gi.Write(PF_UIFRAME) → gi.unicast(ent)
 */
#ifndef SC2_HUD_H
#define SC2_HUD_H

#include "../g_sc2_local.h"
#include "text_tag_style.h"
#include "games/starcraft-2/menu/menu_layout.h"

/* Build sc2BaseFrame_t → uiFrame_t and queue via gi.Write(PF_UIFRAME).
 * Returns false if frame is NULL or the uiFrame_t buffer overflows. */
bool SC2_HUD_BuildFrameForWrite(sc2BaseFrame_t const *frame, uiFrame_t *out);

/* Write one frame (calls SC2_HUD_BuildFrameForWrite + gi.Write). */
void SC2_HUD_WriteFrame(sc2BaseFrame_t const *frame);

/* Write the parent chain of 'frame' up to the root, root first, skipping
 * already-assigned frames.  Ensures all ancestor wire numbers exist before
 * children reference them. */
void SC2_HUD_WriteAncestors(sc2BaseFrame_t const *frames, uint32_t count,
                             sc2BaseFrame_t const *frame);

/* Write frame tree rooted at 'frame' recursively (depth-first, skip hidden). */
void SC2_HUD_WriteFrameWithChildren(sc2BaseFrame_t const *frames, uint32_t count,
                                    sc2BaseFrame_t const *frame);

/* Open a layout layer message (svc_layout + layer byte). */
void SC2_HUD_WriteStart(uint32_t layer);

/* Close the message and unicast to ent. */
void SC2_HUD_WriteEnd(edict_t *ent);

/* Write a complete layout layer: start → tree → end. */
void SC2_HUD_WriteLayout(edict_t *ent, sc2BaseFrame_t const *frames, uint32_t count,
                         sc2BaseFrame_t const *root, uint32_t layer);

/* Wire gi file I/O into the layout parser — call once from SC2_Init. */
void SC2_HUD_InitLayoutHost(void);

/* Load the game UI layout exactly once (idempotent after first call).
 * Returns the flat frame array and sets *count.  Both return NULL/0 if
 * loading failed.  All panel modules must call this instead of invoking
 * SC2_LayoutBuildGameUI() directly — there is one shared sc2_layout
 * global, so each independent call would wipe the previous load. */
sc2BaseFrame_t *SC2_HUD_EnsureLayout(uint32_t *count);

/* Per-frame HUD writers called from G_RunFrame */
void SC2_HUD_WriteResourcePanel(edict_t *ent);
void SC2_HUD_WriteConsolePanel(edict_t *ent);
void SC2_HUD_PrepareCommandPanel(sc2BaseFrame_t *frames, uint32_t count, sc2BaseFrame_t *root, edict_t *client, edict_t const *unit);

/* Set the model index used by FT_PORTRAIT frames on the next console write.
 * Call before SC2_HUD_WriteConsolePanel when a unit is selected. */
void SC2_HUD_SetPortraitModel(RESOURCE model);
/* Galaxy UI command gates, indexed by Galaxy player number. */
enum { SC2_HUD_COMMAND_OPTION_COUNT = 9, SC2_HUD_HOTKEY_COUNT = 324 };
void SC2_HUD_SetCommandAllowed(uint32_t player, int32_t option, bool allowed);
bool SC2_HUD_CommandAllowed(uint32_t player, int32_t option);
void SC2_HUD_SetHotkeyAllowed(uint32_t player, int32_t hotkey, bool allowed);
bool SC2_HUD_HotkeyAllowed(uint32_t player, int32_t hotkey);
void SC2_HUD_SetDragSelectEnabled(uint32_t player, bool enabled);
bool SC2_HUD_DragSelectEnabled(uint32_t player);
void SC2_HUD_ResetCommandGates(void);

sc2BaseFrame_t *SC2_HUD_Find(sc2BaseFrame_t *root, cstring_t name);
void SC2_HUD_ResetMap(void);
void SC2_HUD_LoadStrings(void);
void SC2_HUD_FreeStrings(void);
cstring_t SC2_HUD_Localized(cstring_t key);
void SC2_HUD_Update(edict_t *client);
bool SC2_HUD_DisplayMessage(uint32_t player, int32_t area, cstring_t text);
void SC2_HUD_ClearMessages(uint32_t player, int32_t area);
void SC2_HUD_WriteMessages(edict_t *client);
bool SC2_HUD_EmitTextTag(int32_t id, uint32_t generation, bool remove, uint32_t visible_clients,
                         vec3_t origin, int32_t attached_entity, float height_offset,
                         cstring_t text, uint32_t rgba, int32_t font_size,
                         uint32_t lifetime_ms, uint32_t fade_start_ms,
                         float velocity_x, float velocity_y, bool permanent);
bool SC2_HUD_EmitTextTagStyle(int32_t id, uint32_t generation,
                              sc2TextTagStyleData_t const *style);
void SC2_HUD_PrepareMinimap(edict_t const *client, sc2BaseFrame_t *root);
void SC2_HUD_PrepareUnitPanel(edict_t const *unit, uint32_t selected_count);
void SC2_HUD_ReserveTree(sc2BaseFrame_t const *frames, uint32_t count, sc2BaseFrame_t const *root);
void SC2_HUD_ReserveAncestors(sc2BaseFrame_t const *frames, sc2BaseFrame_t const *frame);
/* Galaxy standard controls resolve against the active GameUI layout and are
 * serialized only for players whose HUD snapshot includes the control. */
bool SC2_HUD_DialogControlHookup(int32_t type, cstring_t path, int32_t *control);
int32_t SC2_HUD_DialogControlLastCreated(void);
bool SC2_HUD_DialogControlSetPosition(int32_t control, uint32_t player,
                                      int32_t anchor, int32_t offset_x, int32_t offset_y);
void SC2_HUD_DialogControlsReset(void);
void SC2_HUD_SetActivePlayer(uint32_t player);
bool SC2_HUD_DialogFadeActive(uint32_t player);
void SC2_HUD_WriteDialogControls(edict_t *ent, sc2BaseFrame_t const *frames, uint32_t count);
void SC2_HUD_ReserveDialogControls(sc2BaseFrame_t const *frames, uint32_t count);
int32_t SC2_HUD_DialogCreate(int32_t width, int32_t height, int32_t anchor, int32_t x, int32_t y, bool modal);
int32_t SC2_HUD_DialogControlCreate(int32_t dialog, int32_t type);
int32_t SC2_HUD_DialogControlCreateInPanel(int32_t panel, int32_t type);
int32_t SC2_HUD_DialogControlCreateFromTemplate(int32_t dialog, int32_t type, cstring_t template_path);
int32_t SC2_HUD_DialogControlCreateInPanelFromTemplate(int32_t panel, int32_t type, cstring_t template_path);
bool SC2_HUD_DialogControlHookupInPanel(int32_t panel, int32_t type, cstring_t path, int32_t *control);
bool SC2_HUD_DialogDestroy(int32_t dialog);
bool SC2_HUD_DialogControlDestroy(int32_t control);
bool SC2_HUD_DialogControlDestroyAll(int32_t dialog);
bool SC2_HUD_DialogControlGetType(int32_t control, int32_t *type);
bool SC2_HUD_DialogSetVisible(int32_t dialog, uint32_t player, bool visible);
bool SC2_HUD_DialogSetImage(int32_t dialog, cstring_t image);
bool SC2_HUD_DialogSetImageVisible(int32_t dialog, bool visible);
bool SC2_HUD_DialogControlSetVisible(int32_t control, uint32_t player, bool visible);
bool SC2_HUD_DialogControlSetSize(int32_t control, uint32_t player, int32_t width, int32_t height);
bool SC2_HUD_DialogControlAddItem(int32_t control, uint32_t player, cstring_t text);
bool SC2_HUD_DialogControlRemoveItem(int32_t control, uint32_t player, int32_t index);
bool SC2_HUD_DialogControlRemoveAllItems(int32_t control, uint32_t player);
bool SC2_HUD_DialogControlSelectItem(int32_t control, uint32_t player, int32_t index);
bool SC2_HUD_DialogControlClearSelectedItem(int32_t control, uint32_t player);
bool SC2_HUD_DialogControlGetItemState(int32_t control, uint32_t player, int32_t *count, int32_t *selected);
bool SC2_HUD_DialogControlSetWidth(int32_t control, uint32_t player, int32_t width);
bool SC2_HUD_DialogControlSetHeight(int32_t control, uint32_t player, int32_t height);
bool SC2_HUD_DialogControlSetText(int32_t control, uint32_t player, cstring_t text);
bool SC2_HUD_DialogControlSetTooltip(int32_t control, uint32_t player, cstring_t text);
bool SC2_HUD_DialogControlGetText(int32_t control, uint32_t player, bool tooltip, cstring_t *text);
bool SC2_HUD_DialogControlSetImage(int32_t control, uint32_t player, cstring_t image);
bool SC2_HUD_DialogControlGetString(int32_t control, uint32_t player, int32_t property, cstring_t *value);
bool SC2_HUD_DialogControlSetColor(int32_t control, uint32_t player, uint32_t rgba);
bool SC2_HUD_DialogControlGetColor(int32_t control, uint32_t player, uint32_t *rgba);
bool SC2_HUD_SetChallengeMode(uint32_t player, bool enabled);
bool SC2_HUD_SetChallengeScoreText(uint32_t player, cstring_t challenge, cstring_t text);
void SC2_HUD_WriteChallengeUI(edict_t *ent, sc2BaseFrame_t const *frames, uint32_t count);
bool SC2_HUD_DialogSetPosition(int32_t dialog, int32_t anchor, int32_t x, int32_t y);
bool SC2_HUD_DialogSetPositionRelative(int32_t dialog, int32_t anchor, int32_t relative, int32_t relative_anchor, int32_t x, int32_t y);
bool SC2_HUD_DialogSetSize(int32_t dialog, int32_t width, int32_t height);
bool SC2_HUD_DialogSetTransparency(int32_t dialog, float transparency);
bool SC2_HUD_DialogIsVisible(int32_t dialog, uint32_t player, bool *visible);
bool SC2_HUD_DialogControlGetDialog(int32_t control, int32_t *dialog);
bool SC2_HUD_DialogControlGetSize(int32_t control, uint32_t player, int32_t *width, int32_t *height);
bool SC2_HUD_DialogControlIsVisible(int32_t control, uint32_t player, bool *visible);
bool SC2_HUD_DialogControlSetValue(int32_t control, uint32_t player, float value);
bool SC2_HUD_DialogControlSetFixed(int32_t control, uint32_t player, int32_t property, float value);
bool SC2_HUD_DialogControlGetFixed(int32_t control, uint32_t player, int32_t property, float *value);
bool SC2_HUD_DialogControlFadeTransparency(int32_t control, uint32_t player, float duration, float target);
bool SC2_HUD_DialogControlSetEnabled(int32_t control, uint32_t player, bool enabled);
bool SC2_HUD_DialogControlIsEnabled(int32_t control, uint32_t player, bool *enabled);
bool SC2_HUD_DialogGetSize(int32_t dialog, int32_t *width, int32_t *height);
bool SC2_HUD_DialogControlSetPosition(int32_t control, uint32_t player, int32_t anchor, int32_t x, int32_t y);
bool SC2_HUD_DialogControlSetPositionRelative(int32_t control, uint32_t player, int32_t anchor, int32_t relative, int32_t relative_anchor, int32_t x, int32_t y);
bool SC2_HUD_DialogDestroyAll(void);
bool SC2_HUD_DialogSetTitle(int32_t dialog, cstring_t title);
bool SC2_HUD_DialogGetOffset(int32_t dialog, bool y_axis, int32_t *offset);
int32_t SC2_HUD_DialogLastCreated(void);
#endif /* SC2_HUD_H */
