/*
 * ui_layout.h — Server-authored layout system header.
 *
 * This header provides only what the layout draw system needs:
 * layout frames (uiFrame_t const *), renderer, player state, and constants.
 * It does NOT include FDF types (FRAMEDEF, uiFrameDef_s, etc.).
 */
#ifndef ui_layout_h
#define ui_layout_h

#include "common/shared.h"
#include "client/client.h"
#include "client/menu.h"
#include "client/model_matrix.h"

/* Layout frame draw function pointer */
typedef void (*layoutDrawFunc_t)(uiFrame_t const *frame, rect_t const *screen);

typedef struct {
    menuMouseEvent_t event;
    int x, y;
    int32_t param;
    bool shift_held;
} layoutMouseEvent_t;

/* Layout system functions (implemented in cl_unit_layout.c) */
void SCR_SetLayoutLayer(uint32_t layer, handle_t data);
void SCR_ClearLayoutLayer(uint32_t layer);
void SCR_ReleaseLayoutCameraEvents(uint32_t layer);
void SCR_ReleaseWindowCameraEvents(uintptr_t window_namespace);
void SCR_SetLayoutRoot(rect_t const *root);
rect_t SCR_LayoutSceneRect(void);
float SCR_UICanvasWidth(void);
vec2_t SCR_ScreenToUI(int x, int y);
bool SCR_LayoutFrameHasClickCommand(uiFrame_t const *frame);
void SCR_LayoutSendFrameCommand(uiFrame_t const *frame);
void SCR_LayoutSetPointer(handle_t layout, uint32_t number, bool down);
void SCR_LayoutPrepare(handle_t layout, rect_t const *root);
void SCR_WindowPrepare(handle_t layout, rect_t const *root);
void SCR_WindowSetCameraNamespace(uintptr_t window_namespace);
bool SCR_WindowLayoutIsCurrent(handle_t layout);
void SCR_LayoutDrawOverlay(handle_t layout);
bool SCR_LayoutHitTest(int x, int y);
bool SCR_LayoutFrameRowsVisible(uiFrame_t const *frame);
/* X in UI canvas units; returns nearest editable text byte offset. */
uint32_t SCR_LayoutEditCaretAt(uiFrame_t const *edit_frame, cstring_t value, float x);
bool SCR_LayoutModalActive(void);
void SCR_LayoutClampSelectionRect(rect_t *rect);
void SCR_DrawLayout(void);
void SCR_DrawLoadingLayout(void);
bool SCR_LayoutMouseEvent(layoutMouseEvent_t const *event);
bool SCR_LayoutScrollTextAreaAt(handle_t layout, vec2_t const *point, int wheel_y);
float SCR_LayoutTextAreaMaxScroll(uiFrame_t const *frame);
bool SCR_LayoutKeyEvent(int key, bool shift_held);

/* Gamepad presentation reuses server-authored command frames and modal hit targets. */
void SCR_GamepadBeginUIFrame(void);
void SCR_ShowLocalNotification(cstring_t text);
void SCR_GamepadRadialOpen(void);
void SCR_GamepadRadialSetAxis(float x, float y);
void SCR_GamepadRadialNextPage(void);
void SCR_GamepadRadialRelease(void);
bool SCR_GamepadRadialSecondaryClick(void);
void SCR_GamepadRadialCancel(void);
bool SCR_GamepadRadialActive(void);
bool SCR_GamepadRadialHasOrderedItems(void);
bool SCR_GamepadNavigate(int direction, vec2_t from, vec2_t *to);
void SCR_GamepadSelectionCircle(vec2_t center, float radius, bool visible);
uint32_t SCR_GamepadFocusedSubgroup(uint32_t *entities, uint32_t capacity);
bool SCR_GamepadStatusPanelCursor(vec2_t *position);
bool SCR_GamepadStatusPanelMove(int direction, vec2_t *position);
bool SCR_GamepadBuildQueueCursor(vec2_t *position);
bool SCR_GamepadBuildQueueMove(int direction, vec2_t *position);


#endif /* ui_layout_h */
