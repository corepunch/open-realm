void SC2_HUD_ResetCommandGates(void);
static bool test_galaxy_cheats_enabled;
static bool test_galaxy_cheat_query(void) { return test_galaxy_cheats_enabled; }
void SC2_HUD_SetCommandAllowed(uint32_t player, int32_t option, bool allowed);
bool SC2_HUD_CommandAllowed(uint32_t player, int32_t option);
void SC2_HUD_SetHotkeyAllowed(uint32_t player, int32_t hotkey, bool allowed);
bool SC2_HUD_HotkeyAllowed(uint32_t player, int32_t hotkey);
void SC2_HUD_SetDragSelectEnabled(uint32_t player, bool enabled);
bool SC2_HUD_DragSelectEnabled(uint32_t player);

TEST(galaxy, ui_command_gates_are_player_scoped_and_reset) {
    SC2_HUD_ResetCommandGates();
    T_ASSERT(SC2_HUD_CommandAllowed(0,0));
    T_ASSERT(SC2_HUD_DragSelectEnabled(0));
    SC2_HUD_SetCommandAllowed(0,0,false);
    SC2_HUD_SetCommandAllowed(1,1,false);
    SC2_HUD_SetHotkeyAllowed(0,78,false);
    SC2_HUD_SetHotkeyAllowed(0,323,false);
    SC2_HUD_SetDragSelectEnabled(0,false);
    T_ASSERT(!SC2_HUD_CommandAllowed(0,0));
    T_ASSERT(SC2_HUD_CommandAllowed(1,0));
    T_ASSERT(!SC2_HUD_CommandAllowed(1,1));
    T_ASSERT(!SC2_HUD_HotkeyAllowed(0,78));
    T_ASSERT(!SC2_HUD_HotkeyAllowed(0,323));
    T_ASSERT(SC2_HUD_HotkeyAllowed(1,78));
    T_ASSERT(!SC2_HUD_DragSelectEnabled(0));
    T_ASSERT(SC2_HUD_DragSelectEnabled(1));
    SC2_HUD_ResetCommandGates();
    T_ASSERT(SC2_HUD_CommandAllowed(0,0));
    T_ASSERT(SC2_HUD_HotkeyAllowed(0,78));
    T_ASSERT(SC2_HUD_HotkeyAllowed(0,323));
    T_ASSERT(SC2_HUD_DragSelectEnabled(0));
}

TEST(galaxy, cheat_permission_natives_preserve_script_state) {
    galaxy_reset();
    test_galaxy_cheats_enabled = false;
    galaxy_set_server_cheat_query(test_galaxy_cheat_query);
    jass_sethost(&MAKE(jassHost_t, .MemAlloc = gal_alloc, .MemFree = gal_free,
        .natives = gal_assert_natives, .galaxy_natives = galaxy_get_natives()));
    gal_state_t s = { .j = jass_newstate(), .errmsg = { 0 } };
    T_ASSERT(gal_run(&s,
        "native void GameCheatAllow(int cheat, bool allow);\n"
        "native bool GameCheatIsAllowed(int cheat);\n"
        "native bool GameCheatsEnabled(int category);\n"
        "native playergroup PlayerGroupEmpty();\n"
        "native void PlayerGroupAdd(playergroup group, int player);\n"
        "native void UISetCommandAllowed(playergroup players, int option, bool allowed);\n"
        "native void UISetHotkeyAllowed(playergroup players, int hotkey, bool allowed);\n"
        "native void UISetDragSelectEnabled(playergroup players, bool enabled);\n"
        "bool gv_before; bool gv_allowed; bool gv_denied; bool gv_other; bool gv_any; bool gv_dev; bool gv_public;\n"
        "void main() {\n"
        "  gv_before = GameCheatIsAllowed(20);\n"
        "  GameCheatAllow(20, true);\n"
        "  gv_allowed = GameCheatIsAllowed(20);\n"
        "  gv_other = GameCheatIsAllowed(21);\n"
        "  GameCheatAllow(20, false);\n"
        "  gv_denied = GameCheatIsAllowed(20);\n"
        "  gv_any = GameCheatIsAllowed(-1);\n"
        "  gv_dev = GameCheatsEnabled(1);\n"
        "  gv_public = GameCheatsEnabled(0);\n"
        "  playergroup pg = PlayerGroupEmpty();\n"
        "  PlayerGroupAdd(pg, 3);\n"
        "  UISetCommandAllowed(pg, 4, false);\n"
        "  UISetHotkeyAllowed(pg, 323, false);\n"
        "  UISetDragSelectEnabled(pg, false);\n"
        "}"));
    bool values[7] = { false };
    uint32_t found_mask = 0;
    char const *keys[] = { "gv_before", "gv_allowed", "gv_denied", "gv_other", "gv_any", "gv_dev", "gv_public" };
    size_t keys_count = sizeof(keys) / sizeof(keys[0]);
    for (jassdict_t *global = s.j->globals; global; global = global->next)
        for (size_t i = 0; i < keys_count; i++)
            if (!strcmp(global->key, keys[i]) && global->value.value) {
                values[i] = *(bool *)global->value.value;
                found_mask |= 1u << i;
            }
    T_EQ(found_mask, (1u << keys_count) - 1u);
    T_ASSERT(!values[0] && values[1] && !values[2] && !values[3] && !values[4]);
    T_ASSERT(!values[5] && !values[6]);
    T_ASSERT(!SC2_HUD_CommandAllowed(3, 4));
    T_ASSERT(!SC2_HUD_HotkeyAllowed(3, 323));
    T_ASSERT(!SC2_HUD_DragSelectEnabled(3));
    test_galaxy_cheats_enabled = true;
    T_ASSERT(gal_run(&s, "void main() { gv_dev = GameCheatsEnabled(1); }"));
    bool dev_enabled = false;
    for (jassdict_t *global = s.j->globals; global; global = global->next)
        if (!strcmp(global->key, "gv_dev") && global->value.value)
            dev_enabled = *(bool *)global->value.value;
    T_ASSERT(dev_enabled);
    T_ASSERT(!gal_run(&s, "void main() { GameCheatAllow(25, true); }"));
    T_ASSERT(strstr(s.errmsg, "invalid cheat") != NULL);
    T_ASSERT(!gal_run(&s, "void main() { gv_dev = GameCheatsEnabled(2); }"));
    T_ASSERT(strstr(s.errmsg, "invalid category") != NULL);
    galaxy_reset();
    T_ASSERT(gal_run(&s, "void main() { gv_before = GameCheatIsAllowed(20); gv_dev = GameCheatsEnabled(1); }"));
    bool reset_disallowed = false, server_enabled = false;
    for (jassdict_t *global = s.j->globals; global; global = global->next) {
        if (!strcmp(global->key, "gv_before") && global->value.value)
            reset_disallowed = !*(bool *)global->value.value;
        if (!strcmp(global->key, "gv_dev") && global->value.value)
            server_enabled = *(bool *)global->value.value;
    }
    T_ASSERT(reset_disallowed && server_enabled);
    gal_destroy(&s);
}
