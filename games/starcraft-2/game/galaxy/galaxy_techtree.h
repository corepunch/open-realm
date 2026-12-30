/* galaxy_techtree.h — tech tree, victory panel, loop, and preload natives */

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
static uint32_t sc2_TechTreeRestrictionsEnabled(jass_t *j) { return jass_pushboolean(j,SC2_TechTreeRestrictionsEnabled((uint32_t)sc2_player_index(j,1))); }
static uint32_t sc2_TechTreeUnitAllow(jass_t *j) {
    int32_t p=sc2_player_index(j,1); cstring_t id=jass_checkstring(j,2);
    if (!id || !sc2_galaxy_unit_type_exists || !sc2_galaxy_unit_type_exists(id)) {
        jass_rterror(j,"TechTreeUnitAllow requires a catalog unit type");
        return jass_pushnull(j);
    }
    if (!SC2_TechTreeSetUnitAllowed((uint32_t)p,id,jass_checkboolean(j,3))) jass_rterror(j,"Invalid TechTree unit permission");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeUnitIsAllowed(jass_t *j) { return jass_pushboolean(j,SC2_TechTreeUnitAllowed((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_TechTreeUnitCount(jass_t *j) { return jass_pushinteger(j,(int32_t)SC2_TechTreeUnitCount((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2),jass_checkinteger(j,3))); }
static uint32_t sc2_TechTreeUnitProducesUnitCount(jass_t *j) {
    cstring_t id=jass_checkstring(j,1); uint32_t count=0;
    for (uint32_t a=0;a<SC2_TechTreeActionCount(id);a++) {
        sc2TechAction_t const *action=SC2_TechTreeAction(id,a);
        if (!action) continue;
        for (uint32_t o=0;o<action->output_count;o++) {
            sc2TechOutput_t const *out=SC2_TechTreeActionOutput(action,o); bool seen=false;
            if (!out) continue;
            for (uint32_t pa=0;pa<=a && !seen;pa++) {
                sc2TechAction_t const *prev=SC2_TechTreeAction(id,pa); uint32_t end=pa==a?o:prev?prev->output_count:0;
                for (uint32_t po=0;prev && po<end;po++) { sc2TechOutput_t const *p=SC2_TechTreeActionOutput(prev,po); if (p && !strcmp(p->unit_id,out->unit_id)) { seen=true; break; } }
            }
            count+=!seen;
        }
    }
    return jass_pushinteger(j,(int32_t)count);
}
static uint32_t sc2_TechTreeUnitProducesUnit(jass_t *j) {
    cstring_t id=jass_checkstring(j,1); uint32_t wanted=(uint32_t)jass_checkinteger(j,2), seen=0;
    for (uint32_t a=0;a<SC2_TechTreeActionCount(id);a++) {
        sc2TechAction_t const *action=SC2_TechTreeAction(id,a); if (!action) continue;
        for (uint32_t o=0;o<action->output_count;o++) {
            sc2TechOutput_t const *out=SC2_TechTreeActionOutput(action,o); bool duplicate=false;
            if (!out) continue;
            for (uint32_t pa=0;pa<=a && !duplicate;pa++) {
                sc2TechAction_t const *prev=SC2_TechTreeAction(id,pa); uint32_t end=pa==a?o:prev?prev->output_count:0;
                for (uint32_t po=0;prev && po<end;po++) { sc2TechOutput_t const *p=SC2_TechTreeActionOutput(prev,po); if (p && !strcmp(p->unit_id,out->unit_id)) { duplicate=true; break; } }
            }
            if (!duplicate && seen++==wanted) return jass_pushstring(j,out->unit_id);
        }
    }
    return jass_pushstring(j,"");
}
static uint32_t sc2_TechTreeUnitProducedAbilCmdCount(jass_t *j) {
    cstring_t id=jass_checkstring(j,1);
    return jass_pushinteger(j,sc2_galaxy_tech_reverse_count ? (int32_t)sc2_galaxy_tech_reverse_count(false,id) : 0);
}
static uint32_t sc2_TechTreeUnitProducedAbilCmd(jass_t *j) {
    cstring_t id=jass_checkstring(j,1); int32_t n=jass_checkinteger(j,2),cmd=0; char ability[64];
    if (n<0 || !sc2_galaxy_tech_reverse_command || !sc2_galaxy_tech_reverse_command(false,id,(uint32_t)n,ability,sizeof(ability),&cmd)) return jass_pushnullhandle(j,"abilcmd");
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_abilcmd_id(ability,cmd),"abilcmd");
}
static uint32_t sc2_TechTreeUnitProducesUpgradeCount(jass_t *j) {
    cstring_t id=jass_checkstring(j,1); uint32_t count=0;
    for (uint32_t a=0;a<SC2_TechTreeActionCount(id);a++) {
        sc2TechAction_t const *action=SC2_TechTreeAction(id,a); bool duplicate=false;
        if (!action || !(action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) || !action->upgrade_id[0]) continue;
        for (uint32_t p=0;p<a;p++) { sc2TechAction_t const *prev=SC2_TechTreeAction(id,p);
            if (prev && (prev->value_mask&SC2_TECH_VALUE_UPGRADE_ID) && !strcmp(prev->upgrade_id,action->upgrade_id)) { duplicate=true; break; } }
        count+=!duplicate;
    }
    return jass_pushinteger(j,(int32_t)count);
}
static uint32_t sc2_TechTreeUnitProducesUpgrade(jass_t *j) {
    cstring_t id=jass_checkstring(j,1); uint32_t wanted=(uint32_t)jass_checkinteger(j,2), seen=0;
    for (uint32_t a=0;a<SC2_TechTreeActionCount(id);a++) {
        sc2TechAction_t const *action=SC2_TechTreeAction(id,a); bool duplicate=false;
        if (!action || !(action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) || !action->upgrade_id[0]) continue;
        for (uint32_t p=0;p<a;p++) { sc2TechAction_t const *prev=SC2_TechTreeAction(id,p);
            if (prev && (prev->value_mask&SC2_TECH_VALUE_UPGRADE_ID) && !strcmp(prev->upgrade_id,action->upgrade_id)) { duplicate=true; break; } }
        if (!duplicate && seen++==wanted) return jass_pushstring(j,action->upgrade_id);
    }
    return jass_pushstring(j,"");
}
static uint32_t sc2_TechTreeUpgradeProducedAbilCmdCount(jass_t *j) {
    cstring_t id=jass_checkstring(j,1);
    return jass_pushinteger(j,sc2_galaxy_tech_reverse_count ? (int32_t)sc2_galaxy_tech_reverse_count(true,id) : 0);
}
static uint32_t sc2_TechTreeUpgradeProducedAbilCmd(jass_t *j) {
    cstring_t id=jass_checkstring(j,1); int32_t n=jass_checkinteger(j,2),cmd=0; char ability[64];
    if (n<0 || !sc2_galaxy_tech_reverse_command || !sc2_galaxy_tech_reverse_command(true,id,(uint32_t)n,ability,sizeof(ability),&cmd)) return jass_pushnullhandle(j,"abilcmd");
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_abilcmd_id(ability,cmd),"abilcmd");
}
static uint32_t sc2_TechTreeUnitHelp(jass_t *j) {
    cstring_t id=jass_checkstring(j,2);
    if (!id || !sc2_galaxy_unit_type_exists || !sc2_galaxy_unit_type_exists(id) ||
        !SC2_TechTreeSetUnitHelp((uint32_t)sc2_player_index(j,1),id,jass_checkboolean(j,3)))
        jass_rterror(j,"Invalid TechTree help unit");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeUnitHelpDefault(jass_t *j) {
    if (!SC2_TechTreeSetUnitHelpDefault((uint32_t)sc2_player_index(j,1),jass_checkboolean(j,2))) jass_rterror(j,"Invalid TechTree help player");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeUpgradeAllow(jass_t *j) {
    if (!SC2_TechTreeSetUpgradeAllowed((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2),jass_checkboolean(j,3))) jass_rterror(j,"Invalid TechTree upgrade permission");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeUpgradeIsAllowed(jass_t *j) { return jass_pushboolean(j,SC2_TechTreeUpgradeAllowed((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_TechTreeBehaviorAllow(jass_t *j) {
    if (!SC2_TechTreeSetBehaviorAllowed((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2),jass_checkboolean(j,3))) jass_rterror(j,"Invalid TechTree behavior permission");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeBehaviorIsAllowed(jass_t *j) { return jass_pushboolean(j,SC2_TechTreeBehaviorAllowed((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_TechTreeBehaviorCount(jass_t *j) {
    uint32_t count=0;
    if (!SC2_TechTreeBehaviorCount((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2),
        jass_checkinteger(j,3),&count)) {
        jass_rterror(j,"TechTreeBehaviorCount query is unavailable or invalid");
        return jass_pushinteger(j,0);
    }
    return jass_pushinteger(j,(int32_t)count);
}
static uint32_t sc2_TechTreeRequirementsEnable(jass_t *j) {
    if (!SC2_TechTreeSetRequirementsEnabled((uint32_t)sc2_player_index(j,1),jass_checkboolean(j,2))) jass_rterror(j,"Invalid TechTree requirement player");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeRequirementsEnabled(jass_t *j) { return jass_pushboolean(j,SC2_TechTreeRequirementsEnabled((uint32_t)sc2_player_index(j,1))); }
static uint32_t sc2_TechTreeSpecificRequirementEnable(jass_t *j) {
    if (!SC2_TechTreeSetSpecificRequirementEnabled((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2),jass_checkboolean(j,3))) jass_rterror(j,"Invalid specific TechTree requirement");
    return jass_pushnull(j);
}
static uint32_t sc2_TechTreeSpecificRequirementEnabled(jass_t *j) { return jass_pushboolean(j,SC2_TechTreeSpecificRequirementEnabled((uint32_t)sc2_player_index(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_TechTreeUpgradeCount(jass_t *j) {
    int32_t const player=sc2_player_index(j,1);
    cstring_t const upgrade_id=jass_checkstring(j,2);
    int32_t const count_type=jass_checkinteger(j,3);
    return jass_pushinteger(j,(int32_t)SC2_TechTreeUpgradeCount((uint32_t)player,upgrade_id,count_type));
}
