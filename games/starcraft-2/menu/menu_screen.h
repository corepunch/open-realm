/*
 * menu_screen.h — SC2 screen controller interface.
 *
 * Each UI screen (main menu, options, etc.) is a self-contained module
 * with lifecycle callbacks and input handlers, mirroring the WC3 pattern.
 */
#ifndef sc2_menu_screen_h
#define sc2_menu_screen_h

#include "menu_local.h"

struct sc2Screen_s {
    cstring_t name;
    bool (*load)(void);
    void (*init)(void);
    void (*shutdown)(void);
    void (*refresh)(int msec);
    void (*draw)(void);
    void (*key_event)(int key, bool down);
    bool (*scroll)(float x, float y, int delta);
};

extern sc2Screen_t sc2MainMenuScreen, sc2RetailScreen;

/* Offline glue navigation. */
typedef enum {
    SC2_MENU_MAIN, SC2_MENU_CAMPAIGN, SC2_MENU_CUSTOM, SC2_MENU_OPTIONS, SC2_MENU_QUIT, SC2_MENU_SYSTEM,
} sc2MenuPage_t;

void SC2_MainMenuShow(sc2MenuPage_t page);
void SC2_RetailShow(sc2MenuPage_t page);
void SC2_RetailShowReplays(void);

#endif
