#ifndef sc2_menu_style_h
#define sc2_menu_style_h

#include "client/menu.h"

typedef struct {
    char font[256];
    int height;
    color32_t color, highlight, disabled;
    bool glow;
    color32_t glow_color;
    int hjustify, vjustify; /* 0=left/top, 1=center/middle, 2=right/bottom */
} sc2MenuStyle_t;

bool SC2_ReadStyles(void);
bool SC2_GetStyle(cstring_t name, sc2MenuStyle_t *out);
void SC2_FreeStyles(void);

#endif
