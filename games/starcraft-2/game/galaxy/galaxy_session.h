/* Session facts that are backed by the running game state. */
#ifndef SC2_GALAXY_SESSION_H
#define SC2_GALAXY_SESSION_H

static sc2GalaxySessionContext_t sc2_galaxy_session;
static void sc2_galaxy_session_reset(void) { memset(&sc2_galaxy_session,0,sizeof(sc2_galaxy_session)); }
void galaxy_set_session_context(sc2GalaxySessionContext_t const *context) {
    sc2_galaxy_session = context ? *context : (sc2GalaxySessionContext_t){0};
}
static uint32_t sc2_GameTestConfigType(jass_t *j) { return jass_pushinteger(j,sc2_galaxy_session.test_config_type); }
static uint32_t sc2_GameIsTestMap(jass_t *j) {
    bool auto_test = jass_checkboolean(j,1);
    return jass_pushboolean(j,sc2_galaxy_session.test_map && (!auto_test || sc2_galaxy_session.test_map_auto));
}
static uint32_t sc2_GameIsExaminable(jass_t *j) { return jass_pushboolean(j,sc2_galaxy_session.examinable); }
static uint32_t sc2_GameIsOnline(jass_t *j) { return jass_pushboolean(j,sc2_galaxy_session.online); }
static uint32_t sc2_GameIsTransitionMap(jass_t *j) { return jass_pushboolean(j,sc2_galaxy_session.transition_map); }
static uint32_t sc2_GameMapIsBlizzard(jass_t *j) { return jass_pushboolean(j,sc2_galaxy_session.blizzard_map); }
static uint32_t sc2_GameDataIsFullyDownloaded(jass_t *j) {
    int player=sc2_player_index(j,1);
    return jass_pushboolean(j,(sc2_galaxy_session.data_fully_downloaded_players & (UINT32_C(1)<<player)) != 0);
}

static uint32_t sc2_PlayerStatus(jass_t *j) {
    int player = sc2_player_index(j, 1);
    return jass_pushinteger(j, sc2_players[player].active ? 1 : 0);
}

static uint32_t sc2_PlayerSetColorIndex(jass_t *j) {
    int player = sc2_player_index(j, 1);
    int32_t index = jass_checkinteger(j, 2);
    bool change_units = jass_checkboolean(j, 3);
    if (index < 0 || index >= 31) {
        jass_rterror(j, "PlayerSetColorIndex: color index outside [0,30]");
        return 0;
    }
    if (change_units && (!sc2_galaxy_unit_owner || !sc2_galaxy_unit_team_color)) {
        jass_rterror(j, "PlayerSetColorIndex: unit color callbacks unavailable");
        return 0;
    }
    sc2_players[player].color_index = index;
    if (change_units) {
        for (uint32_t i = 0; i < sc2_gunit_n; i++)
            if (sc2_gunits[i] && sc2_galaxy_unit_owner(sc2_gunits[i]) == player)
                sc2_galaxy_unit_team_color(sc2_gunits[i], index);
    }
    return 0;
}

static uint32_t sc2_PlayerGetColorIndex(jass_t *j) {
    int player = sc2_player_index(j, 1);
    bool in_default = jass_checkboolean(j, 2);
    if (in_default) {
        jass_rterror(j, "PlayerGetColorIndex: default lobby color is unavailable");
        return 0;
    }
    int index = sc2_players[player].color_index;
    if (index < 0) {
        jass_rterror(j, "PlayerGetColorIndex: player color is unavailable");
        return 0;
    }
    return jass_pushinteger(j, index);
}

#endif
