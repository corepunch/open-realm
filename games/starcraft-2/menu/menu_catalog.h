#ifndef sc2_menu_catalog_h
#define sc2_menu_catalog_h

#include "client/menu.h"

/* Request catalog tokens before loading the archive layers; only requested keys are retained. */
void SC2_CatalogRequest(cstring_t ref, bool asset);
bool SC2_ReadCatalog(void);
cstring_t SC2_CatalogValue(cstring_t ref, bool asset);
void SC2_FreeCatalog(void);

#endif
