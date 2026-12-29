#include "test.h"
#include "game/g_social.h"

#include <stdio.h>
#include <string.h>

TEST(wow_social, contact_records_are_bounded_and_validated) {
    wowContacts_t contacts = {0};
    T_ASSERT(Wow_ContactsValid(&contacts));
    contacts.count = WOW_SOCIAL_MAX_CONTACTS + 1;
    T_ASSERT(!Wow_ContactsValid(&contacts));
    contacts.count = 1;
    contacts.entries[0].ignored = 2;
    T_ASSERT(!Wow_ContactsValid(&contacts));
    contacts.entries[0].ignored = 0;
    strcpy(contacts.entries[0].name, "Aster");
    T_ASSERT(Wow_ContactsValid(&contacts));
    strcpy(contacts.entries[0].note, "guild mate");
    T_ASSERT(Wow_ContactsValid(&contacts));
    contacts.entries[0].name[0] = '\n';
    T_ASSERT(!Wow_ContactsValid(&contacts));
    memset(contacts.entries[0].name, 'X', sizeof(contacts.entries[0].name));
    T_ASSERT(!Wow_ContactsValid(&contacts));
}

TEST(wow_social, contact_names_are_unique_without_case) {
    wowContacts_t contacts = {0};
    contacts.count = 2;
    strcpy(contacts.entries[0].name, "Aster");
    strcpy(contacts.entries[1].name, "aster");
    T_ASSERT(!Wow_ContactsValid(&contacts));
}

TEST(wow_social, accepts_the_roster_limit_and_rejects_bad_fields) {
    wowContacts_t contacts = {0};
    uint32_t i;
    contacts.count = WOW_SOCIAL_MAX_CONTACTS;
    for (i = 0; i < contacts.count; ++i) {
        snprintf(contacts.entries[i].name, sizeof(contacts.entries[i].name), "Friend%u", (unsigned)i);
        contacts.entries[i].ignored = (uint8_t)(i & 1u);
    }
    T_ASSERT(Wow_ContactsValid(&contacts));
    contacts.entries[3].note[0] = '\n';
    T_ASSERT(!Wow_ContactsValid(&contacts));
    contacts.entries[3].note[0] = '\0';
    contacts.entries[3].ignored = 2;
    T_ASSERT(!Wow_ContactsValid(&contacts));
}
