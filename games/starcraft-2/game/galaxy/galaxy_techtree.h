/* galaxy_techtree.h — tech tree, victory panel, loop, and preload natives */

/* IntLoopBegin(tag, start, end): tag is a small integer slot (0-based, compiler-assigned).
 * IntLoopStep returns the new current so the script can assign it to its loop variable. */
#define SC2_MAX_INT_LOOPS 32
typedef struct { int32_t cur, end; bool active; } SC2IntLoop;
static SC2IntLoop sc2_int_loops[SC2_MAX_INT_LOOPS];

static bool sc2_techtree_abilcmd(jass_t *j,int arg,cstring_t *ability,int32_t *command) {
    int32_t const handle=sc2_ev_abil(j,arg);
    if (handle<=0 || handle>=sc2_gabilcmd_n) {
        if (!jass_rterror_pending(j)) jass_rterror(j,"Invalid abilcmd handle for TechTree operation");
        return false;
    }
    *ability=sc2_gabilcmds[handle].ability;
    *command=sc2_gabilcmds[handle].cmd_idx;
    return true;
}

static uint32_t sc2_IntLoopBegin(jass_t *j) {
    int32_t tag   = jass_checkinteger(j, 1);
    int32_t start = jass_checkinteger(j, 2);
    int32_t end   = jass_checkinteger(j, 3);
    if (tag >= 0 && tag < SC2_MAX_INT_LOOPS)
        sc2_int_loops[tag] = (SC2IntLoop){ start, end, true };
    return jass_pushnull(j);
}
static uint32_t sc2_IntLoopDone(jass_t *j) {
    int32_t tag = jass_checkinteger(j, 1);
    if (tag >= 0 && tag < SC2_MAX_INT_LOOPS && sc2_int_loops[tag].active)
        return jass_pushboolean(j, sc2_int_loops[tag].cur > sc2_int_loops[tag].end);
    return jass_pushboolean(j, true);
}
static uint32_t sc2_IntLoopStep(jass_t *j) {
    int32_t tag = jass_checkinteger(j, 1);
    if (tag >= 0 && tag < SC2_MAX_INT_LOOPS && sc2_int_loops[tag].active)
        return jass_pushinteger(j, ++sc2_int_loops[tag].cur);
    return jass_pushinteger(j, 0);
}
static uint32_t sc2_IntLoopEnd(jass_t *j) {
    int32_t tag = jass_checkinteger(j, 1);
    if (tag >= 0 && tag < SC2_MAX_INT_LOOPS) sc2_int_loops[tag].active = false;
    return jass_pushnull(j);
}

static uint32_t sc2_TechTreeUpgradeAddLevel(jass_t *j) {
    int32_t const player=sc2_player_index(j,1);
    cstring_t const upgrade_id=jass_checkstring(j,2);
    int32_t const levels=jass_checkinteger(j,3);
    if (!upgrade_id || !SC2_TechTreeUpgradeGrantLevels((uint32_t)player,upgrade_id,levels)) {
        char message[192];
        snprintf(message,sizeof(message),"Unable to add TechTree upgrade '%s' levels %d for player %d",
                 upgrade_id ? upgrade_id : "<null>",levels,player);
        jass_rterror(j,message);
    }
    return jass_pushnull(j);
}
static uint32_t sc2_VictoryPanelAddAchievement(jass_t *j)       { (void)j; return jass_pushnull(j); }
static uint32_t sc2_VictoryPanelAddCustomStatisticLine(jass_t *j){ (void)j; return jass_pushnull(j); }
static uint32_t sc2_VictoryPanelAddTrackedStatistic(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadAsset(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadImage(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadModel(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadMovie(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadObject(jass_t *j) { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadScene(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadScript(jass_t *j) { (void)j; return jass_pushnull(j); }
static uint32_t sc2_PreloadSound(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_TechTreeAbilityAllow(jass_t *j) {
    int32_t const player=sc2_player_index(j,1);
    cstring_t ability=NULL; int32_t command=0;
    if (sc2_techtree_abilcmd(j,2,&ability,&command) &&
        !SC2_TechTreeSetAbilityAllowed((uint32_t)player,ability,command,jass_checkboolean(j,3)))
        jass_rterror(j,"Unable to update TechTree abilcmd permission");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeAbilityIsAllowed(jass_t *j) {
    int32_t const player=sc2_player_index(j,1);
    cstring_t ability=NULL; int32_t command=0;
    bool allowed=sc2_techtree_abilcmd(j,2,&ability,&command) &&
        SC2_TechTreeAbilityIsAllowed((uint32_t)player,ability,command);
    return jass_pushboolean(j,allowed);
}
static uint32_t sc2_TechTreeRestrictionsEnable(jass_t *j) {
    int32_t const player=sc2_player_index(j,1);
    if (!SC2_TechTreeSetRestrictionsEnabled((uint32_t)player,jass_checkboolean(j,2)))
        jass_rterror(j,"Unable to update TechTree restriction state");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeUnitHelp(jass_t *j)              { (void)j; return jass_pushnull(j); }
static uint32_t sc2_TechTreeUnitHelpDefault(jass_t *j)       { (void)j; return jass_pushnull(j); }
static uint32_t sc2_TechTreeUpgradeCount(jass_t *j) {
    int32_t const player=sc2_player_index(j,1);
    cstring_t const upgrade_id=jass_checkstring(j,2);
    int32_t const count_type=jass_checkinteger(j,3);
    return jass_pushinteger(j,(int32_t)SC2_TechTreeUpgradeCount((uint32_t)player,upgrade_id,count_type));
}
