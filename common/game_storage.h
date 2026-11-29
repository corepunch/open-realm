#ifndef GAME_STORAGE_H
#define GAME_STORAGE_H

#include "shared.h"

/* The underlying search order and write roots are host-owned. Game code
 * selects a typed storage capability, not an arbitrary host pathname. */
typedef enum {
    GAME_ASSET_READ,
    GAME_ASSET_READ_MAP,
    GAME_ASSET_PROBE,
    GAME_ASSET_LAYERS,
} gameAssetMode_t;

typedef void (*gameAssetLayer_t)(handle_t bytes, uint32_t size, void *context);
typedef struct {
    handle_t bytes; /* READ/READ_MAP transfer ownership to the caller. */
    uint32_t size;
    gameAssetLayer_t visit; /* LAYERS borrows the buffer during each visit. */
    void *context;
} gameAssetIO_t;

typedef enum {
    GAME_STORAGE_USER,
    GAME_STORAGE_SAVE,
    GAME_STORAGE_SCRIPT_SAVE,
    GAME_STORAGE_SCRIPT_CACHE,
} gameStorageKind_t;

typedef enum {
    GAME_STORAGE_READ,
    GAME_STORAGE_WRITE,
    GAME_STORAGE_PROBE,
} gameStorageAccess_t;

typedef enum {
    GAME_STORAGE_COPY,
    GAME_STORAGE_RENAME,
    GAME_STORAGE_REMOVE,
} gameStorageEdit_t;

typedef enum {
    GAME_CATALOG_MAPS,
    GAME_CATALOG_SAVES,
} gameCatalogKind_t;

typedef void (*gameCatalogVisit_t)(cstring_t name, void *context);

#endif
