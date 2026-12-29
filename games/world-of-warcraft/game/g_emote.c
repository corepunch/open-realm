#include "g_emote.h"
#include "g_wow_local.h"
#include <ctype.h>
#include <errno.h>
#include <strings.h>
#include <stdlib.h>

/* Text emote names are aliases for action IDs. Their own row IDs and the
 * descriptions in Emotes.dbc are not player commands. */
typedef struct { cstring_t command; uint32_t emote_id; } wowEmoteText_t;
typedef struct { uint32_t animation_id, spec_proc; } wowEmoteAction_t;
static stbDbcField_t const emote_text_fields[] = {
    {1, offsetof(wowEmoteText_t, command), STB_DBC_STR},
    {2, offsetof(wowEmoteText_t, emote_id), STB_DBC_U32}
};
static stbDbcField_t const emote_fields[] = {
    {2, offsetof(wowEmoteAction_t, animation_id), STB_DBC_U32},
    {4, offsetof(wowEmoteAction_t, spec_proc), STB_DBC_U32}
};
static stbDbcCache_t emotes, emote_text;

/* Direct numeric requests do not need the text table. */
static uint32_t Wow_EmoteId(cstring_t key) {
    if (isdigit((unsigned char)*key)) {
        char *end;
        errno = 0;
        unsigned long id = strtoul(key, &end, 10);
        return !*end && !errno && id <= UINT32_MAX ? (uint32_t)id : 0;
    }
    if (!Stb_DbcCacheLoad(&emote_text, "DBFilesClient\\EmotesText.dbc", &g_dbc_io) ||
        emote_text.fields < 3 || emote_text.record_size < 12 ||
        !Stb_DbcCacheDecode(&emote_text, emote_text_fields, 2, sizeof(wowEmoteText_t), &g_dbc_io)) {
        fprintf(stderr, "WoW: missing or invalid EmotesText.dbc\n");
        return 0;
    }
    FOR_LOOP(i, emote_text.records) {
        wowEmoteText_t const *row = STB_DBC_ROW(emote_text, wowEmoteText_t, i);
        if (row->command && !strcasecmp(row->command, key)) return row->emote_id;
    }
    return 0;
}

/* SpecProc 0 plays once, 2 continuously. A stand-state request (1) would
 * change character posture and cannot be treated as a looping gesture. */
bool Wow_ResolveEmote(cstring_t key, wowEmote_t *out) {
    uint32_t id = key && *key ? Wow_EmoteId(key) : 0;
    if (!id) return false;
    if (!Stb_DbcCacheLoad(&emotes, "DBFilesClient\\Emotes.dbc", &g_dbc_io) ||
        emotes.fields < 5 || emotes.record_size < 20 ||
        !Stb_DbcCacheDecode(&emotes, emote_fields, 2, sizeof(wowEmoteAction_t), &g_dbc_io)) {
        fprintf(stderr, "WoW: missing or invalid Emotes.dbc\n");
        return false;
    }
    int row = Stb_DbcCacheFindID(&emotes, id, &g_dbc_io);
    if (row < 0) return false;
    wowEmoteAction_t const *action = STB_DBC_ROW(emotes, wowEmoteAction_t, row);
    if (action->animation_id > UINT16_MAX || (action->spec_proc != 0 && action->spec_proc != 2)) return false;
    G_M2AnimationName((uint16_t)action->animation_id, out->animation, sizeof(out->animation));
    out->looping = action->spec_proc == 2;
    return true;
}

void Wow_FreeEmotes(void) {
    Stb_DbcCacheFree(&emotes, &g_dbc_io);
    Stb_DbcCacheFree(&emote_text, &g_dbc_io);
}
