#ifndef sc2_menu_background_h
#define sc2_menu_background_h

#include "client/menu.h"
#include "common/shared.h"

/* Resolve the retail Planets model and optional Key/Fill/Back lights (three slots). */
bool SC2_RetailBackgroundPath(char *path, size_t capacity, environLight_t *light);

#endif
