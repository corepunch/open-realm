#include "g_social.h"

#include "g_wow_local.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <strings.h>

static bool Wow_SocialNameValid(char const *name) {
    size_t i;
    size_t length;
    if (name == NULL) return false;
    length = strnlen(name, WOW_SOCIAL_NAME_MAX);
    if (length == 0 || length >= WOW_SOCIAL_NAME_MAX) return false;
    for (i = 0; i < length; ++i) {
        unsigned char ch = (unsigned char)name[i];
        if (!isalnum(ch) && ch != '_' && ch != '-' && ch != '\'') return false;
    }
    return true;
}

static bool Wow_SocialTextValid(char const *text) {
    size_t i;
    if (text == NULL || strnlen(text, WOW_SOCIAL_NOTE_MAX) >= WOW_SOCIAL_NOTE_MAX) return false;
    for (i = 0; text[i] != '\0'; ++i) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < 32 || ch == 127) return false;
    }
    return true;
}

static int Wow_SocialFind(wowContacts_t const *contacts, char const *name) {
    uint32_t i;
    for (i = 0; i < contacts->count; ++i) {
        if (strcasecmp(contacts->entries[i].name, name) == 0) return (int)i;
    }
    return -1;
}

bool Wow_ContactsValid(wowContacts_t const *contacts) {
    uint32_t i;
    uint32_t j;
    if (contacts == NULL || contacts->count > WOW_SOCIAL_MAX_CONTACTS) return false;
    for (i = 0; i < contacts->count; ++i) {
        wowContact_t const *contact = &contacts->entries[i];
        if (memchr(contact->name, '\0', sizeof(contact->name)) == NULL ||
            memchr(contact->note, '\0', sizeof(contact->note)) == NULL) return false;
        if (!Wow_SocialNameValid(contact->name) || !Wow_SocialTextValid(contact->note) ||
            contact->ignored > 1) return false;
        for (j = 0; j < i; ++j) {
            if (strcasecmp(contact->name, contacts->entries[j].name) == 0) return false;
        }
    }
    for (; i < WOW_SOCIAL_MAX_CONTACTS; ++i) {
        if (contacts->entries[i].name[0] != '\0' || contacts->entries[i].note[0] != '\0' ||
            contacts->entries[i].ignored != 0) return false;
    }
    return true;
}

static bool Wow_SocialParseInt(char const *text, int32_t *value) {
    char *end;
    long parsed;
    if (!text || !isdigit((unsigned char)text[0])) return false;
    errno = 0;
    parsed = strtol(text, &end, 10);
    if (errno != 0 || *end != '\0' || parsed < INT_MIN || parsed > INT_MAX) return false;
    *value = (int32_t)parsed;
    return true;
}

static void Wow_SocialUsage(edict_t *ent) {
    Wow_CommandPrintf(ent, "Usage: social list|add friend|ignore <name> [note]|remove <name>|");
    Wow_CommandPrintf(ent, "       note <name> <text>|status afk|dnd|back [message]|roll [min max]");
}

static void Wow_SocialList(edict_t *ent, wowSocial_t *social) {
    uint32_t i;
    Wow_CommandPrintf(ent, "Contacts (%u/%u):", (unsigned)social->contacts.count, (unsigned)WOW_SOCIAL_MAX_CONTACTS);
    for (i = 0; i < social->contacts.count; ++i) {
        wowContact_t const *contact = &social->contacts.entries[i];
        Wow_CommandPrintf(ent, "  %s %s%s%s", contact->ignored ? "Ignore" : "Friend", contact->name,
                          contact->note[0] ? " — " : "", contact->note);
    }
    Wow_CommandPrintf(ent, "Status: %s%s%s", social->status == WOW_SOCIAL_AFK ? "AFK" :
                      social->status == WOW_SOCIAL_DND ? "DND" : "Available",
                      social->status_message[0] ? ": " : "", social->status_message);
}

static uint32_t Wow_SocialRandom(uint32_t minimum, uint32_t maximum) {
    uint32_t range = maximum - minimum + 1;
    uint32_t span = (uint32_t)RAND_MAX + 1u;
    uint32_t limit = span - span % range, draw;
    do draw = (uint32_t)rand(); while (draw >= limit);
    return minimum + draw % range;
}

bool Wow_SocialCommand(edict_t *ent, uint32_t argc, char const *argv[]) {
    wowClient_t *client;
    wowSocial_t *social;
    uint32_t i;
    if (ent == NULL || !ent->inuse || ent->client == NULL || ent->s.number >= MAX_CLIENTS) {
        if (ent != NULL) Wow_CommandPrintf(ent, "Social commands require an active player.");
        return true;
    }
    client = (wowClient_t *)ent->client;
    social = &client->social;
    if (!argc || !argv || !argv[0] || strcasecmp(argv[0], "social")) return false;
    for (i = 1; i < argc; ++i) {
        if (argv[i] == NULL) {
            Wow_CommandPrintf(ent, "Social command contains a missing argument.");
            return true;
        }
    }
    if (argc < 2) {
        Wow_SocialUsage(ent);
        return true;
    }
    if (strcmp(argv[1], "list") == 0 && argc == 2) {
        Wow_SocialList(ent, social);
        return true;
    }
    if (strcmp(argv[1], "add") == 0) {
        bool ignored;
        wowContact_t contact = {0};
        if (argc < 4 || argc > 5 || (strcmp(argv[2], "friend") != 0 && strcmp(argv[2], "ignore") != 0)) {
            Wow_CommandPrintf(ent, "Usage: social add friend|ignore <name> [note]");
            return true;
        }
        ignored = strcmp(argv[2], "ignore") == 0;
        if (!Wow_SocialNameValid(argv[3]) || (argc == 5 && !Wow_SocialTextValid(argv[4]))) {
            Wow_CommandPrintf(ent, "Name or note is invalid or too long.");
            return true;
        }
        if (strcasecmp(argv[3], client->name) == 0) {
            Wow_CommandPrintf(ent, "You cannot add your own character.");
            return true;
        }
        if (Wow_SocialFind(&social->contacts, argv[3]) >= 0) {
            Wow_CommandPrintf(ent, "That character is already in your contacts.");
            return true;
        }
        if (social->contacts.count >= WOW_SOCIAL_MAX_CONTACTS) {
            Wow_CommandPrintf(ent, "Contact list is full (%u).", (unsigned)WOW_SOCIAL_MAX_CONTACTS);
            return true;
        }
        strlcpy(contact.name, argv[3], sizeof(contact.name));
        if (argc == 5) strlcpy(contact.note, argv[4], sizeof(contact.note));
        contact.ignored = ignored ? 1 : 0;
        social->contacts.entries[social->contacts.count++] = contact;
        Wow_CommandPrintf(ent, "%s %s", ignored ? "Ignoring" : "Added friend", contact.name);
        if (client->social_open) UI_WriteWowHud(ent);
        return true;
    }
    if (strcmp(argv[1], "remove") == 0 && argc == 3) {
        if (!Wow_SocialNameValid(argv[2])) {
            Wow_CommandPrintf(ent, "Name is invalid or too long.");
            return true;
        }
        int index = Wow_SocialFind(&social->contacts, argv[2]);
        if (index < 0) {
            Wow_CommandPrintf(ent, "Contact not found: %s", argv[2]);
            return true;
        }
        memmove(&social->contacts.entries[index], &social->contacts.entries[index + 1],
                (social->contacts.count - (uint32_t)index - 1) * sizeof(social->contacts.entries[0]));
        --social->contacts.count;
        memset(&social->contacts.entries[social->contacts.count], 0, sizeof(social->contacts.entries[0]));
        Wow_CommandPrintf(ent, "Removed %s from contacts.", argv[2]);
        if (client->social_open) UI_WriteWowHud(ent);
        return true;
    }
    if (strcmp(argv[1], "note") == 0 && argc == 4) {
        if (!Wow_SocialNameValid(argv[2])) {
            Wow_CommandPrintf(ent, "Name is invalid or too long.");
            return true;
        }
        int index = Wow_SocialFind(&social->contacts, argv[2]);
        if (index < 0 || social->contacts.entries[index].ignored) {
            Wow_CommandPrintf(ent, "Friend not found: %s", argv[2]);
            return true;
        }
        if (!Wow_SocialTextValid(argv[3])) {
            Wow_CommandPrintf(ent, "Note is invalid or too long (maximum %u characters).",
                              (unsigned)WOW_SOCIAL_NOTE_MAX - 1);
            return true;
        }
        if (strcmp(social->contacts.entries[index].note, argv[3]) == 0) {
            Wow_CommandPrintf(ent, "Note for %s is unchanged.", social->contacts.entries[index].name);
            return true;
        }
        strlcpy(social->contacts.entries[index].note, argv[3], sizeof(social->contacts.entries[index].note));
        Wow_CommandPrintf(ent, "Updated note for %s.", social->contacts.entries[index].name);
        if (client->social_open) UI_WriteWowHud(ent);
        return true;
    }
    if (strcmp(argv[1], "status") == 0) {
        uint8_t status;
        if (argc < 3 || argc > 4) {
            Wow_CommandPrintf(ent, "Usage: social status afk|dnd|back [message]");
            return true;
        }
        if (strcmp(argv[2], "back") == 0) status = WOW_SOCIAL_AVAILABLE;
        else if (strcmp(argv[2], "afk") == 0) status = WOW_SOCIAL_AFK;
        else if (strcmp(argv[2], "dnd") == 0) status = WOW_SOCIAL_DND;
        else {
            Wow_CommandPrintf(ent, "Status must be afk, dnd, or back.");
            return true;
        }
        if (status == WOW_SOCIAL_AVAILABLE && argc == 4) {
            Wow_CommandPrintf(ent, "Usage: social status back");
            return true;
        }
        if (argc == 4 && !Wow_SocialTextValid(argv[3])) {
            Wow_CommandPrintf(ent, "Status message is invalid or too long.");
            return true;
        }
        if (social->status != status || strcmp(social->status_message, argc == 4 ? argv[3] : "")) {
            social->status = status;
            social->status_message[0] = '\0';
            if (status != WOW_SOCIAL_AVAILABLE && argc == 4) {
                strlcpy(social->status_message, argv[3], sizeof(social->status_message));
            }
            Wow_CommandPrintf(ent, "Status: %s%s%s", status == WOW_SOCIAL_AFK ? "AFK" :
                              status == WOW_SOCIAL_DND ? "DND" : "Available",
                              social->status_message[0] ? ": " : "", social->status_message);
            if (client->social_open) UI_WriteWowHud(ent);
        } else {
            Wow_CommandPrintf(ent, "Status is unchanged.");
        }
        return true;
    }
    if (strcmp(argv[1], "roll") == 0 && (argc == 2 || argc == 4)) {
        int32_t minimum = 1;
        int32_t maximum = 100;
        if (argc == 4 && (!Wow_SocialParseInt(argv[2], &minimum) || !Wow_SocialParseInt(argv[3], &maximum) ||
                          minimum < 1 || maximum > 10000 || minimum > maximum)) {
            Wow_CommandPrintf(ent, "Roll bounds must satisfy 1 <= min <= max <= 10000.");
            return true;
        }
        Wow_CommandPrintf(ent, "%s rolls %u (%u-%u)", client->name,
                          (unsigned)Wow_SocialRandom((uint32_t)minimum, (uint32_t)maximum),
                          (unsigned)minimum, (unsigned)maximum);
        return true;
    }
    Wow_SocialUsage(ent);
    return true;
}
