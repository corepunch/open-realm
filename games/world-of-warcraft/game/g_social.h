#ifndef G_SOCIAL_H
#define G_SOCIAL_H

#include <stdbool.h>
#include <stdint.h>

#define WOW_SOCIAL_MAX_CONTACTS 12u
#define WOW_SOCIAL_NAME_MAX 32u
#define WOW_SOCIAL_NOTE_MAX 64u

typedef enum {
    WOW_SOCIAL_AVAILABLE = 0,
    WOW_SOCIAL_AFK = 1,
    WOW_SOCIAL_DND = 2
} wowSocialStatus_t;

typedef struct {
    char name[WOW_SOCIAL_NAME_MAX];
    char note[WOW_SOCIAL_NOTE_MAX];
    uint8_t ignored;
} wowContact_t;

typedef struct {
    uint32_t count;
    wowContact_t entries[WOW_SOCIAL_MAX_CONTACTS];
} wowContacts_t;

typedef struct {
    wowContacts_t contacts;
    uint8_t status;
    char status_message[WOW_SOCIAL_NOTE_MAX];
} wowSocial_t;

struct edict_s;
bool Wow_ContactsValid(wowContacts_t const *contacts);
bool Wow_SocialCommand(struct edict_s *ent, uint32_t argc, char const *argv[]);

#endif
