#include "test.h"
#include "games/world-of-warcraft/game/g_emote.h"

void Wow_TestInitializeGame(void);

TEST(wow_emote, resolves_name_and_numeric_id_from_dbc) {
    wowEmote_t emote;
    Wow_TestInitializeGame();
    T_ASSERT(Wow_ResolveEmote("WAVE", &emote));
    T_STREQ(emote.animation, "Animation67");
    T_ASSERT(!emote.looping);
    T_ASSERT(Wow_ResolveEmote("200", &emote));
    T_STREQ(emote.animation, "Animation69");
    T_ASSERT(emote.looping);
    Wow_FreeEmotes();
}

TEST(wow_emote, rejects_unsupported_specproc_and_missing_keys) {
    wowEmote_t emote;
    Wow_TestInitializeGame();
    T_ASSERT(!Wow_ResolveEmote("sit", &emote));
    T_ASSERT(Wow_ResolveEmote("absent", &emote));
    T_STREQ(emote.animation, "Animation89");
    T_ASSERT(!Wow_ResolveEmote("999", &emote));
    T_ASSERT(!Wow_ResolveEmote("+200", &emote));
    T_ASSERT(!Wow_ResolveEmote(" 200", &emote));
    T_ASSERT(!Wow_ResolveEmote("200x", &emote));
    T_ASSERT(!Wow_ResolveEmote("4294967496", &emote));
    T_ASSERT(!Wow_ResolveEmote("unknown", &emote));
    Wow_FreeEmotes();
}
