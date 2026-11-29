#ifndef COMMON_SESSION_H
#define COMMON_SESSION_H

#include "shared.h"

/* Private process handoff, not commands or network messages. Game code
 * requests behavior; only the engine executes it outside game callbacks. */
typedef enum {
    SESSION_NONE,
    SESSION_MAP,
    SESSION_LEVEL,
    SESSION_MENU,
    SESSION_LOAD,
    SESSION_SCRIPT_LOAD,
    SESSION_MOVIE,
    SESSION_MODEL_CINEMATIC,
    SESSION_SAVE_NAMED, /* synchronous; never changes the world inline */
    SESSION_SAVE_SIDECAR,
} sessionAction_t;

typedef struct {
    sessionAction_t type;
    PATHSTR arg;
} sessionRequest_t;

/* A map-load yield services the host without advancing either simulation. */
typedef void (*mapLoadYield_t)(void);

#endif
