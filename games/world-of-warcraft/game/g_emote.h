#ifndef G_EMOTE_H
#define G_EMOTE_H

#include "common/shared.h"

/* Resolved request, copied out of the DBC cache before looking up the model. */
typedef struct {
    char animation[32];
    bool looping;
} wowEmote_t;

bool Wow_ResolveEmote(cstring_t key, wowEmote_t *out);
void Wow_FreeEmotes(void);

#endif
