static bool test_sync_frame_visible[32];

bool SC2_HUD_SyncFrameTypeSupported(int32_t type) { return type == 3; }
bool SC2_HUD_SetSyncFrameVisible(uint32_t player, int32_t type, bool visible) {
    if (player >= 32 || type != 3) return false;
    test_sync_frame_visible[player] = visible;
    return true;
}
bool SC2_HUD_GetSyncFrameVisible(uint32_t player, int32_t type, bool *visible) {
    if (player >= 32 || type != 3 || !visible) return false;
    *visible = test_sync_frame_visible[player];
    return true;
}
bool SC2_HUD_DialogControlAddItem(int32_t c,uint32_t p,cstring_t s){(void)c;(void)p;(void)s;return false;}
bool SC2_HUD_DialogControlRemoveItem(int32_t c,uint32_t p,int32_t i){(void)c;(void)p;(void)i;return false;}
bool SC2_HUD_DialogControlRemoveAllItems(int32_t c,uint32_t p){(void)c;(void)p;return false;}
bool SC2_HUD_DialogControlSelectItem(int32_t c,uint32_t p,int32_t i){(void)c;(void)p;(void)i;return false;}
bool SC2_HUD_DialogControlClearSelectedItem(int32_t c,uint32_t p){(void)c;(void)p;return false;}
bool SC2_HUD_DialogControlGetItemState(int32_t c,uint32_t p,int32_t *n,int32_t *s){(void)c;(void)p;(void)n;(void)s;return false;}
bool SC2_HUD_DialogControlDestroyAll(int32_t d){(void)d;return false;}
bool SC2_HUD_DialogControlGetType(int32_t c,int32_t *t){(void)c;(void)t;return false;}
bool SC2_HUD_DialogControlGetText(int32_t c,uint32_t p,bool tooltip,cstring_t *v){(void)c;(void)p;(void)tooltip;(void)v;return false;}
bool SC2_HUD_DialogControlGetString(int32_t c,uint32_t p,int32_t property,cstring_t *v){(void)c;(void)p;(void)property;(void)v;return false;}
bool SC2_HUD_DialogControlGetColor(int32_t c,uint32_t p,uint32_t *v){(void)c;(void)p;(void)v;return false;}
bool SC2_HUD_SetChallengeMode(uint32_t p,bool e){(void)p;(void)e;return false;}
bool SC2_HUD_SetChallengeScoreText(uint32_t p,cstring_t id,cstring_t text){(void)p;(void)id;(void)text;return false;}

TEST(galaxy, sync_frame_visibility_natives_use_player_groups) {
    gal_state_t s = gal_new();
    galaxy_reset();
    memset(test_sync_frame_visible, 1, sizeof(test_sync_frame_visible));
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .natives = gal_assert_natives, .galaxy_natives = galaxy_get_natives()));
    T_ASSERT(gal_run(&s,
        "void main() {"
        "UISetFrameVisible(PlayerGroupSingle(2), 3, false);"
        "if (UIFrameVisible(2, 3) || !UIFrameVisible(1, 3)) { TestFail(\"per player frame visibility\"); }"
        "UISetFrameVisible(PlayerGroupAll(), 3, true);"
        "if (!UIFrameVisible(2, 3)) { TestFail(\"group frame visibility\"); }"
        "}"));
    gal_destroy(&s);
}
