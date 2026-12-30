#ifndef sc2_menu_retail_custom_h
#define sc2_menu_retail_custom_h

#include <stdbool.h>

void SC2_RetailCustomShow(bool active);
void SC2_RetailCustomShutdown(void);
bool SC2_RetailCustomScroll(int delta);
bool SC2_RetailCustomKey(int key);

#endif
