/*
 * menu_local.h — SC2 menu library internal types and declarations.
 *
 * External code should only include client/menu.h, never this file.
 */
#ifndef sc2_menu_local_h
#define sc2_menu_local_h

#include <stdio.h>
#include "client/menu.h"
#include "../common/stb_sc2layout.h"

typedef struct sc2Screen_s sc2Screen_t;

extern menuImport_t mi;

/* menu_main.c */
uint32_t SC2_MenuTime(void);
void SC2_MenuTransitionToAction(void (*action)(void));
bool SC2_MenuIsTransitioning(void);
void SC2_QueueCommand(cstring_t command);
sc2Screen_t *SC2_GetCurrentScreen(void);

/* menu_render.c */
void SC2_InitLayoutHost(void);
bool SC2_MenuBuildLayout(void);
void SC2_MenuShutdownLayout(void);
sc2BaseFrame_t *SC2_MenuFindFrame(cstring_t name);
sc2BaseFrame_t *SC2_MenuFindChild(sc2BaseFrame_t *parent, cstring_t name);
void SC2_DrawFrames(sc2BaseFrame_t *root);
void SC2_DrawFrame(sc2BaseFrame_t *frame);
void SC2_InvalidateLayout(void);
rect_t SC2_GetSceneRect(void);
bool SC2_FrameContainsPoint(sc2BaseFrame_t const *frame, float x, float y);
sc2BaseFrame_t *SC2_HitTest(float x, float y);
void SC2_SetFrameText(sc2BaseFrame_t *frame, cstring_t text);
void SC2_SetFrameOnClick(sc2BaseFrame_t *frame, cstring_t command);
void SC2_SetFrameHidden(sc2BaseFrame_t *frame, bool hidden);

#endif
