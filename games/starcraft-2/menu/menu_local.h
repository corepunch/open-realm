#ifndef sc2_menu_local_h
#define sc2_menu_local_h

#include <stdio.h>
#include "client/menu.h"
#include "../common/stb_sc2layout.h"

typedef struct sc2Screen_s sc2Screen_t;
extern menuImport_t mi;

void SC2_QueueCommand(cstring_t command);
sc2Screen_t *SC2_GetCurrentScreen(void);
void SC2_MenuFocus(sc2BaseFrame_t *frame);
sc2BaseFrame_t *SC2_MenuFocused(void);
void SC2_MenuActivate(sc2BaseFrame_t *frame);

void SC2_InitLayoutHost(void);
bool SC2_MenuBuildLayout(void);
bool SC2_MenuBindLayout(bool retail);
void SC2_MenuShutdownLayout(void);
void SC2_MenuTime(uint32_t time);
void SC2_DrawFrames(void);
void SC2_SetMapPreview(cstring_t map);
void SC2_DrawListRow(sc2BaseFrame_t *list, cstring_t name, rect_t rect, bool selected);
rect_t SC2_GetSceneRect(void);
sc2BaseFrame_t *SC2_HitTest(float x, float y);
void SC2_SetFrameText(sc2BaseFrame_t *frame, cstring_t text);
void SC2_SetFrameHidden(sc2BaseFrame_t *frame, bool hidden);
#endif
