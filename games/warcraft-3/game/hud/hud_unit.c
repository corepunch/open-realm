/*
 * hud_unit.c — Server-side unit HUD data helpers.
 */

#include "hud_local.h"
#include "hud_utils.h"

typedef struct {
    edict_t *ent;
    uint32_t code;
    uint32_t level;
    gameCommandButton_t *button;
} commandCooldownParams_t;

/* Focused diagnostics for the worker repair command card.  This is opt-in
 * because command buttons are rebuilt frequently while a unit is selected. */
static bool G_RepairCommandDebugEnabled(void) {
    return gi.CvarString && atoi(gi.CvarString("wc3_repair_command_debug", "0")) != 0;
}

static bool G_IsRepairCommandDebugUnit(edict_t const *ent) {
    cstring_t id;
    if (!ent) return false;
    id = GetClassName(ent->class_id);
    return id && (!strcmp(id, "hpea") || !strcmp(id, "opeo") ||
                  !strcmp(id, "ewsp") || !strcmp(id, "uaco"));
}

static bool G_IsRepairDiagnosticRawcode(cstring_t rawcode);

static void G_RepairCommandTrace(edict_t const *ent, cstring_t rawcode, cstring_t stage,
                                 ability_t const *ability, bool eligible, bool emitted) {
    if (!G_RepairCommandDebugEnabled() || !G_IsRepairCommandDebugUnit(ent)) return;
    fprintf(stderr,
            "WC3_REPAIR_BUTTON unit=%ld id=%.4s rawcode=%.4s stage=%s handler=%s flags=0x%x eligible=%d emitted=%d\n",
            (long)(ent - g_edicts), GetClassName(ent->class_id), rawcode ? rawcode : "----",
            stage ? stage : "?", ability && ability->classname ? ability->classname : "<unresolved>",
            ability ? ability->flags : 0, eligible ? 1 : 0, emitted ? 1 : 0);
}

static void G_RepairAbilityDataTrace(edict_t const *ent, cstring_t rawcode) {
    AbilityData_t const *data;
    if (!G_RepairCommandDebugEnabled() || !G_IsRepairCommandDebugUnit(ent) || !G_IsRepairDiagnosticRawcode(rawcode)) return;
    data = G_AbilityDataName(rawcode);
    fprintf(stderr,
            "WC3_REPAIR_BUTTON unit=%ld id=%.4s rawcode=%.4s ability_data=id=%.4s code=%.4s uberAlias=%.4s resolved=%s\n",
            (long)(ent - g_edicts), GetClassName(ent->class_id), rawcode,
            data && data->id ? GetClassName(data->id) : "----",
            data && data->code ? GetClassName(data->code) : "----",
            data && data->uberAlias ? GetClassName(data->uberAlias) : "----",
            FindAbilityForCommand(rawcode) && FindAbilityForCommand(rawcode)->classname ?
                FindAbilityForCommand(rawcode)->classname : "<unresolved>");
}

static bool G_IsRepairDiagnosticRawcode(cstring_t rawcode) {
    return rawcode && strlen(rawcode) == 4 &&
           (!strcmp(rawcode, "Ahrp") || !strcmp(rawcode, "Arep") ||
            !strcmp(rawcode, "Aren") || !strcmp(rawcode, "Auns"));
}

static void G_SetCommandCooldown(commandCooldownParams_t const *params) {
    abilityCooldownWindow_t window;
    if (!params || !params->button) return;
    params->button->cooldown = S_SpellCooldownFraction(params->ent, params->code, params->level);
    if (!S_SpellCooldownWindow(params->ent, params->code, &window)) {
        params->button->cooldown_start_time = 0;
        params->button->cooldown_end_time = 0;
    } else {
        params->button->cooldown_start_time = window.start_time;
        params->button->cooldown_end_time = window.end_time;
    }
}

static cstring_t G_ResearchField(cstring_t field, bool research) {
    static char buffer[64];

    if (!research) {
        return field;
    }
    snprintf(buffer, sizeof(buffer), "Research%s", field);
    return buffer;
}

cstring_t GetBuildCommand(unitRace_t race) {
    switch (race) {
        case RACE_HUMAN: return STR_CmdBuildHuman;
        case RACE_ORC: return STR_CmdBuildOrc;
        case RACE_UNDEAD: return STR_CmdBuildUndead;
        case RACE_NIGHTELF: return STR_CmdBuildNightElf;
        default: return STR_CmdBuild;
    }
}

static cstring_t G_CommandArtCode(edict_t *ent, cstring_t code) {
    if (!strcmp(code, STR_CmdBuild)) {
        return GetBuildCommand(WC3_RaceFromString(ent->data.UnitData->race));
    }
    /* Ability rawcode is AChv, but retail AbilityFunc data uses [AChV].
     * INI section lookup is case-sensitive, so use the authored spelling for
     * presentation fields such as Art and Buttonpos. */
    if (!strcmp(code, "AChv")) return "AChV";
    return code;
}

static cstring_t G_RallyCommandArt(edict_t const *ent) {
    unitRace_t race = ent && ent->data.UnitData ?
        WC3_RaceFromString(ent->data.UnitData->race) : RACE_UNKNOWN;

    /* Pocket Factory units are authored as creeps, but are owned by the
     * player's race. Use that race for their command-card Rally icon. */
    if (race != RACE_HUMAN && race != RACE_ORC && race != RACE_NIGHTELF && race != RACE_UNDEAD) {
        gameClient_t const *owner = ent ? G_GetPlayerClientByNumber(ent->s.player) : NULL;
        if (owner) {
            switch (owner->ps.race) {
                case kPlayerRaceHuman: race = RACE_HUMAN; break;
                case kPlayerRaceOrc: race = RACE_ORC; break;
                case kPlayerRaceNightElf: race = RACE_NIGHTELF; break;
                case kPlayerRaceUndead: race = RACE_UNDEAD; break;
                default: break;
            }
        }
    }

    switch (race) {
        case RACE_ORC: return "ReplaceableTextures\\CommandButtons\\BTNOrcRallyPoint.blp";
        case RACE_NIGHTELF: return "ReplaceableTextures\\CommandButtons\\BTNRallyPointNightElf.blp";
        case RACE_UNDEAD: return "ReplaceableTextures\\CommandButtons\\BTNRallyPointUndead.blp";
        default: return "ReplaceableTextures\\CommandButtons\\BTNRallyPoint.blp";
    }
}

static cstring_t G_RemoveQuotes(cstring_t text) {
    static char buffers[4][1024];
    static uint32_t cursor;
    string_t out = buffers[cursor++ & 3];
    size_t len;

    out[0] = '\0';
    if (!text) {
        return out;
    }
    len = strlen(text);
    if (len >= 2 && text[0] == '"' && text[len - 1] == '"') {
        len = MIN(len - 2, sizeof(buffers[0]) - 1);
        memcpy(out, text + 1, len);
        out[len] = '\0';
    } else {
        strlcpy(out, text, sizeof(buffers[0]));
    }
    return out;
}

static cstring_t G_AbilityString(cstring_t classname, cstring_t field) {
    cstring_t value = G_AbilityDataText(classname, field);
    return value ? value : G_UnitDataText(classname, field);
}

static cstring_t G_ProcessTooltipString(cstring_t input) {
    static char buffers[4][1024];
    static uint32_t cursor;
    string_t out = buffers[cursor++ & 3];

    out[0] = '\0';
    if (!input) {
        return out;
    }
    for (cstring_t p = input; *p && strlen(out) < sizeof(buffers[0]) - 1; p++) {
        if (*p == '<') {
            char classname[16];
            char field[16];
            char format[16] = "";
            cstring_t replacement;
            int matched = sscanf(p, "<%15[^,],%15[^,>],%15[^>]>", classname, field, format);

            if (matched == 2 && (replacement = G_AbilityString(classname, field))) {
                strncat(out, replacement, sizeof(buffers[0]) - strlen(out) - 1);
                p += strlen(classname) + strlen(field) + 2;
                continue;
            }
            if (matched == 3 && !strcmp(format, "%") &&
                (replacement = G_AbilityString(classname, field))) {
                char *end;
                double const value = strtod(replacement, &end);
                if (end != replacement && !*end) {
                    char percent[32];
                    snprintf(percent, sizeof(percent), "%.0f", value * 100.0);
                    strncat(out, percent, sizeof(buffers[0]) - strlen(out) - 1);
                    p += strlen(classname) + strlen(field) + strlen(format) + 3;
                    continue;
                }
            }
        }
        strncat(out, p, 1);
    }
    return out;
}

static cstring_t G_StringForLevel(cstring_t text, uint32_t level) {
    if (!text || level == 0) {
        return text;
    }
    PARSE_LIST(text, perlevel, parse_segment) {
        if (level > 1) {
            level--;
        } else {
            return perlevel;
        }
    }
    return text;
}

static cstring_t G_FormatTooltipLevel(cstring_t input, uint32_t level) {
    static char buffers[4][1024];
    static uint32_t cursor;
    string_t out = buffers[cursor++ & 3];
    string_t const out_end = out + sizeof(buffers[0]) - 1;

    if (!input) {
        out[0] = '\0';
        return out;
    }
    while (*input && out < out_end) {
        if (level && input[0] == '%' && input[1] == 'd') {
            char number[16];
            size_t count;

            snprintf(number, sizeof(number), "%u", (unsigned)level);
            count = MIN(strlen(number), (size_t)(out_end - out));
            memcpy(out, number, count);
            out += count;
            input += 2;
            continue;
        }
        *out++ = *input++;
    }
    *out = '\0';
    return buffers[(cursor - 1) & 3];
}

static cstring_t G_CleanTooltipString(cstring_t text, uint32_t level) {
    return G_RemoveQuotes(G_FormatTooltipLevel(
        G_ProcessTooltipString(G_StringForLevel(text, level)), level));
}

static cstring_t G_RallyArtForPlayerRace(playerRace_t race) {
    switch (race) {
        case kPlayerRaceOrc: return "ReplaceableTextures\\CommandButtons\\BTNOrcRallyPoint.blp";
        case kPlayerRaceNightElf: return "ReplaceableTextures\\CommandButtons\\BTNRallyPointNightElf.blp";
        case kPlayerRaceUndead: return "ReplaceableTextures\\CommandButtons\\BTNRallyPointUndead.blp";
        default: return "ReplaceableTextures\\CommandButtons\\BTNRallyPoint.blp";
    }
}

cstring_t G_UIArtPath(cstring_t art) {
    if (!art || !*art) {
        return art;
    }
    /* CommonAbilityFunc authors Rally art as one comma-separated path for
     * all races. A few secondary HUD surfaces consume Art without building
     * a command button, so normalize that authored list here as well. */
    if (strchr(art, ',') && strstr(art, "BTNRallyPoint")) {
        playerRace_t const race = ui_current_client ? ui_current_client->ps.race : kPlayerRaceNone;
        cstring_t const selected = G_RallyArtForPlayerRace(race);
        art = selected;
    }
    return Theme_String(art, art);
}

cstring_t G_CommandButtonValue(cstring_t normal, cstring_t alternate, bool toggle_on) {
    /* Un* fields are optional in retail ability data. Keep the normal authored
     * value while showing the active glow when no alternate value is supplied. */
    return toggle_on && alternate && *alternate ? alternate : normal;
}

bool G_CommandButtonToggleOn(edict_t *ent, abilityitem_t const *item, bool research, int toggle_state) {
    abilityCall_t call;
    if (research || !ent || !item || !item->ability) return false;
    if (toggle_state >= 0) return toggle_state != 0;
    call = MAKE(abilityCall_t, .item = item);
    return S_AbilityMessage(ent, A_TOGGLE_ON, &call);
}

static bool G_BuildCommandButtonState(edict_t *ent, cstring_t code, bool research, uint32_t level, int toggle_state, gameCommandButton_t *button) {
    char command_code[256];
    char item_art_code[5];
    char art_level[256];
    cstring_t base_code;
    cstring_t art_code;
    cstring_t art;
    cstring_t art_path;
    cstring_t buttonpos;
    cstring_t tip;
    cstring_t ubertip;
    cstring_t hotkey;
    ability_t const *ability;
    abilityitem_t item;
    uint32_t ability_code = 0;
    uint32_t text_level = level;
    bool toggle_on = false;
    bool upgrade_research = false;
    uint32_t x = UINT_MAX;
    uint32_t y = UINT_MAX;

    if (!ent || !code || !*code || !button) {
        return false;
    }

    /* parse_segment() returns a shared static buffer. Command-card callers
     * commonly pass that buffer here, while tooltip level selection also uses
     * parse_segment(). Own the command string before any nested parsing so
     * ResearchTip/ResearchUbertip processing cannot overwrite the rawcode. */
    UI_CopyString(command_code, sizeof(command_code), code);
    code = command_code;

    memset(button, 0, sizeof(*button));
    ability = FindAbilityForCommand(code);
    if (strlen(code) == 4) {
        ability_code = G_AbilityCodeName(code);
        base_code = GetClassName(ability_code);
        upgrade_research = research && G_UpgradeData(ability_code)->id == ability_code;
    } else {
        base_code = code;
    }
    /* Attribute Bonus (Ihid / DataD) can contribute a passive without
     * consuming a command slot. Keep the learn menu independent. */
    if (!research && ability_code == MAKEFOURCC('A','a','m','k')) {
        uint32_t const alias = FS_SLKKey(code);
        uint32_t const rank = G_UnitAbilityLevel(ent, alias);
        if (S_SpellData(alias, MAX(1u, rank), 4) != 0.0f) return false;
    }
    art_code = G_CommandArtCode(ent, code);
    if (!ability && strlen(code) == 4) {
        ItemData_t const *stock_item = G_ItemData(ability_code);
        uint32_t const base_item_id = G_ItemBaseID(ability_code);
        if (stock_item->id == ability_code && base_item_id != ability_code &&
            !G_MapItemText(code, STR_ART)) {
            memcpy(item_art_code, &base_item_id, 4);
            item_art_code[4] = '\0';
            art_code = item_art_code;
        }
    }
    item = MAKE(abilityitem_t, .code = ability_code, .ability = ability);
    toggle_on = G_CommandButtonToggleOn(ent, &item, research, toggle_state);
#if BZ_COMPAT_WORKAROUNDS
    /* RoC's Human repair command is Ahrp, with Arep as its AbilityData code
     * alias. Its presentation is authored under Arep in CommonAbilityFunc.txt,
     * while the requested command remains Ahrp. An authored Ahrp presentation
     * takes precedence when present. */
    if ((!FindConfigValue(art_code, G_ResearchField(STR_ART, research && !upgrade_research)) ||
         !*FindConfigValue(art_code, G_ResearchField(STR_ART, research && !upgrade_research))) &&
        !strcmp(code, "Ahrp") && !strcmp(base_code, "Arep")) {
        art_code = base_code;
    }
#endif
    art = G_CommandButtonValue(
        FindConfigValue(art_code, G_ResearchField(STR_ART, research && !upgrade_research)),
        toggle_on ? FindConfigValue(art_code, STR_UNART) : NULL, toggle_on);
    /* CommonAbilityFunc authors Rally art as a comma-separated race list. Resolve
     * it to one icon for every command-card path before handing it to the client. */
    if (!strcmp(code, STR_CmdRally)) art = G_RallyCommandArt(ent);
    buttonpos = G_CommandButtonValue(
        FindConfigValue(art_code, G_ResearchField(STR_BUTTONPOS, research && !upgrade_research)),
        toggle_on ? FindConfigValue(art_code, STR_UNBUTTONPOS) : NULL, toggle_on);
    /* Keep the retail Healing Wave position if a compatibility data set omits
     * its command presentation row. */
    if ((!buttonpos || !*buttonpos) && !research && !strcmp(code, "AChv")) {
        buttonpos = "0,2";
    }
    tip = G_CommandButtonValue(
        FindConfigValue(art_code, G_ResearchField(STR_TIP, research && !upgrade_research)),
        toggle_on ? FindConfigValue(art_code, STR_UNTIP) : NULL, toggle_on);
    if ((!tip || !*tip) && strcmp(code, art_code)) {
        tip = FindConfigValue(code, G_ResearchField(STR_TIP, research && !upgrade_research));
    }
    /* Some stock abilities, including Destroyer Form (Aave), author a Name
     * but omit Tip and Ubertip. Keep their command buttons discoverable by
     * using that authored display name as the tooltip heading. */
    if (!tip || !*tip) tip = FindConfigValue(code, "Name");
    /* Feedback is a passive Spell Breaker ability and some data sets omit
     * its command-card presentation row. Keep the indicator visible with the
     * stock passive icon when no authored art is available. */
    if ((!art || !*art) && !research && !strcmp(code, "Afbk")) {
        art = "ReplaceableTextures\\CommandButtons\\BTNFeedback.blp";
        if (!tip || !*tip) tip = "Feedback";
    }
    if ((!art || !*art) && !research &&
        (!strcmp(code, "ACct") || !strcmp(code, "AOcr"))) {
        art = "ReplaceableTextures\\CommandButtons\\BTNCriticalStrike.blp";
        if (!tip || !*tip) tip = "Critical Strike";
    }
    if ((!art || !*art) && !research && !strcmp(code, "Aliq")) {
        art = "ReplaceableTextures\\CommandButtons\\BTNLiquidFire.blp";
        if (!tip || !*tip) tip = "Liquid Fire";
    }
    if ((!art || !*art) && !research && !strcmp(code, "AChv")) {
        art = "ReplaceableTextures\\CommandButtons\\BTNHealingWave.blp";
    }
    ubertip = G_CommandButtonValue(
        FindConfigValue(art_code, G_ResearchField(STR_UBERTIP, research && !upgrade_research)),
        toggle_on ? FindConfigValue(art_code, STR_UNUBERTIP) : NULL, toggle_on);
    if ((!ubertip || !*ubertip) && strcmp(code, art_code)) {
        ubertip = FindConfigValue(code, G_ResearchField(STR_UBERTIP, research && !upgrade_research));
    }
    if ((!tip || !*tip) && !research && !strcmp(code, "AChv")) tip = "Healing Wave";
    hotkey = G_CommandButtonValue(
        FindConfigValue(art_code, G_ResearchField(STR_HOTKEY, research && !upgrade_research)),
        toggle_on ? FindConfigValue(art_code, STR_UNHOTKEY) : NULL, toggle_on);
    UI_CopyString(art_level, sizeof(art_level), research ? G_StringForLevel(art, level) : art);
    art_path = G_UIArtPath(art_level);

    if (buttonpos && *buttonpos) {
        sscanf(buttonpos, "%u,%u", &x, &y);
    }

    UI_CopyString(button->art, sizeof(button->art), art_path);
    /* Tip and Ubertip are per-level lists. Live commands are built with level
     * 0, which would print the whole list, so hero skills show their learned
     * rank, or the first entry until one is learned. */
    if (!research && !text_level && ability_code && G_UnitIsHero(ent)) {
        text_level = MAX(1u, G_UnitAbilityLevel(ent, ability_code));
    }
    UI_CopyString(button->tooltip, sizeof(button->tooltip), G_CleanTooltipString(tip, text_level));
    UI_CopyString(button->ubertip, sizeof(button->ubertip), G_CleanTooltipString(ubertip, text_level));
    UI_CopyString(button->command, sizeof(button->command), code);
    if (!research && ability && (ability->flags & AB_AUTOCAST)) {
        strlcpy(button->alternate, "autocast ", sizeof(button->alternate));
        strlcat(button->alternate, code, sizeof(button->alternate));
        gameClient_t *client = ui_current_client ? ui_current_client : G_GetPlayerClientByNumber(ent->s.player);
        uint32_t const autocast_code = FS_SLKKey(code);
        bool active = G_UnitAutocastIsOn(ent, autocast_code);

        if (client && G_GetMainSelectedUnit(client) == ent) {
            active = G_SelectedSubgroupAutocastAllOn(client, ent, autocast_code);
        }
        button->alternate_active = active ? 1 : 0;
    }
    hotkey = research ? G_StringForLevel(hotkey, level) : hotkey;
    button->hotkey = hotkey && *hotkey ? *hotkey : '\0';
    button->x = x == UINT_MAX ? 255 : (uint8_t)MIN(x, 3);
    button->y = y == UINT_MAX ? 255 : (uint8_t)MIN(y, 2);
    button->research = research ? 1 : 0;
    button->level = level;
    button->active = (uint8_t)GetAbilityIndex(ability ? ability->proc : NULL);
    button->engaged = !research && toggle_on ? 1 : 0;
    button->queueable = !research && ability && (ability->flags & AB_QUEUEABLE);
    /* Stop represents the ordinary idle/default state. Hold owns the engaged
     * state while its persistent no-chase policy is active, including after
     * combat returns the unit to idle. */
    if (!research && ability && ability->proc == CAbilityStop) {
        button->engaged = !ent->orders->holding_position && ent->currentmove &&
                          ent->currentmove->think == ai_stand;
    } else if (!research && ability && ability->proc == CAbilityHoldPosition) {
        button->engaged = ent->orders->holding_position ? 1 : 0;
    }
    if (ability_code) {
        button->manacost = S_SpellNumber(ability_code, ABILITY_NUMBER_COST, text_level);
    }
    if (!button->art[0]) {
        fprintf(stderr,
                "G_BuildCommandButton: skipping missing art unit=%.4s code=%s art_code=%s raw_art=%s\n",
                (char *)&ent->class_id,
                base_code,
                art_code ? art_code : "",
                art ? art : "");
        return false;
    }
    return true;
}

bool G_BuildCommandButton(edict_t *ent, cstring_t code, bool research, uint32_t level, gameCommandButton_t *button) {
    return G_BuildCommandButtonState(ent, code, research, level, -1, button);
}

static void G_AddCommandButton(edict_t *ent,
                               gameCommandButton_t *buttons,
                               uint8_t max_buttons,
                               uint8_t *count,
                               cstring_t code,
                               bool research,
                               uint32_t level) {
    if (!buttons || !count || *count >= max_buttons) {
        return;
    }
    if (G_BuildCommandButton(ent, code, research, level, &buttons[*count])) {
        if (buttons[*count].x == 255 || buttons[*count].y == 255) {
            buttons[*count].x = *count % 4;
            buttons[*count].y = *count / 4;
        }
        (*count)++;
    }
}

/* Some stock producers reuse a Buttonpos across trained units. Move each later
 * collision to a free cell so a valid production command cannot be covered. */
static void G_ResolveProducerCommandButtonCollisions(edict_t *ent,
                                                     gameCommandButton_t *buttons,
                                                     uint8_t count) {
    if (!ent || !ent->data.UnitProfile || !ent->data.UnitProfile->trains || !count) return;

    FOR_LOOP(i, count) {
        bool collision = false;
        FOR_LOOP(j, i) {
            if (buttons[i].x == buttons[j].x && buttons[i].y == buttons[j].y) {
                collision = true;
                break;
            }
        }
        if (!collision) continue;

        bool placed = false;
        FOR_LOOP(y, 3) {
            FOR_LOOP(x, 4) {
                bool occupied = false;
                FOR_LOOP(j, i) {
                    if (buttons[j].x == x && buttons[j].y == y) {
                        occupied = true;
                        break;
                    }
                }
                if (occupied) continue;
                buttons[i].x = (uint8_t)x;
                buttons[i].y = (uint8_t)y;
                placed = true;
                break;
            }
            if (placed) break;
        }
    }
}

/* Neutral-elemental ability data reuses button positions across abilities
 * that are simultaneously present (Storm: Adsm/ANwk; Earth: ACpv/ANta). Keep
 * each command reachable by moving only the later duplicate to a free cell,
 * preferring the same bottom-row ability area. */
static void G_ResolveBrewmasterButtonCollisions(edict_t *ent,
                                                gameCommandButton_t *buttons,
                                                uint8_t count) {
    if (!ent || (ent->class_id != MAKEFOURCC('n','p','n','2') &&
                 ent->class_id != MAKEFOURCC('n','p','n','3'))) return;

    FOR_LOOP(i, count) {
        bool collision = false;
        FOR_LOOP(j, i) {
            if (buttons[i].x == buttons[j].x && buttons[i].y == buttons[j].y) {
                collision = true;
                break;
            }
        }
        if (!collision) continue;

        bool placed = false;
        for (int y = 2; y >= 0 && !placed; y--) {
            FOR_LOOP(x, 4) {
                bool occupied = false;
                FOR_LOOP(j, count) {
                    if (i != j && buttons[j].x == x && buttons[j].y == y) {
                        occupied = true;
                        break;
                    }
                }
                if (occupied) continue;
                buttons[i].x = (uint8_t)x;
                buttons[i].y = (uint8_t)y;
                placed = true;
                break;
            }
        }
    }
}

static bool G_IsImplementedAbility(cstring_t code) {
    ability_t const *ability = FindAbilityForCommand(code);
    return S_AbilityHasCommand(ability);
}

static bool G_AncientAbilityVisible(edict_t const *unit, ability_t const *ability) {
    return S_AncientAbilityAvailable(unit, ability);
}

bool G_UnitHasBuildMenu(edict_t const *unit) {
    UnitProfile_t const *profile = unit ? G_UnitProfile(unit->class_id) : NULL;
    gameClient_t *client = unit ? G_GetPlayerClientByNumber(unit->s.player) : NULL;

    if (!profile || !profile->builds || !*profile->builds || !client ||
        client->ps.number != unit->s.player) return false;
    PARSE_LIST(profile->builds, build, parse_segment) {
        uint32_t building_id = 0;
        char reason[128];
        if (strlen(build) != 4) continue;
        memcpy(&building_id, build, sizeof(building_id));
        buildCommandState_t const state = G_GetBuildCommandState(client, (edict_t *)unit,
                                                                  building_id, reason, sizeof(reason));
        if (state != BUILD_COMMAND_ABSENT && state != BUILD_COMMAND_HIDDEN) return true;
    }
    return false;
}

static bool G_HasCommandRawcode(gameCommandButton_t const *buttons, uint8_t count, uint32_t code) {
    FOR_LOOP(i, count) {
        uint32_t button_code = 0;
        if (strlen(buttons[i].command) < 4) continue;
        memcpy(&button_code, buttons[i].command, sizeof(button_code));
        if (button_code == code) return true;
    }
    return false;
}

static void G_AddResearchRequirementTooltip(gameCommandButton_t *button, uint32_t research,
                                            int32_t required_level) {
    char code[5] = {0};
    char description[sizeof(button->ubertip)];
    cstring_t name;

    if (!button || !research) return;
    memcpy(code, &research, 4);
    name = FindConfigValue(code, "Name");
    if (!name || !*name) name = FindConfigValue(code, STR_TIP);
    if (!name || !*name) name = code;
    name = G_CleanTooltipString(G_StringForLevel(name, (uint32_t)MAX(1, required_level)), 0);
    strlcpy(description, button->ubertip, sizeof(description));
    button->ubertip[0] = '\0';
    strlcpy(button->ubertip, "|cffffcc00Requires:|r|n|cffffcc00 - ",
            sizeof(button->ubertip));
    strlcat(button->ubertip, name, sizeof(button->ubertip));
    strlcat(button->ubertip, "|r", sizeof(button->ubertip));
    if (description[0]) {
        strlcat(button->ubertip, "|n", sizeof(button->ubertip));
        strlcat(button->ubertip, description, sizeof(button->ubertip));
    }
}

static void G_AddMagicSentryIndicator(edict_t *ent, gameCommandButton_t *buttons,
                                      uint8_t max_buttons, uint8_t *count) {
    static uint32_t const ability = MAKEFOURCC('A', 'd', 't', 's');
    static uint32_t const research = MAKEFOURCC('R', 'h', 's', 'e');
    gameClient_t *owner;
    uint8_t index;

    if (!ent || !buttons || !count || *count >= max_buttons ||
        !G_UnitAbilityLevel(ent, ability) || G_HasCommandRawcode(buttons, *count, ability)) return;
    owner = G_GetPlayerClientByNumber(ent->s.player);
    if (!owner || G_GetPlayerTechResearchedLevel(owner, research) <= 0) return;

    index = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, "Adts", false, 0);
    if (*count > index) { buttons[index].disabled = 1; buttons[index].indicator = 1; }
}

static void G_AddPillageIndicator(edict_t *ent, gameCommandButton_t *buttons,
                                  uint8_t max_buttons, uint8_t *count) {
    static uint32_t const ability = MAKEFOURCC('A', 's', 'a', 'l');
    static uint32_t const research = MAKEFOURCC('R', 'o', 'p', 'g');
    gameClient_t *owner;
    uint8_t index;

    if (!ent || !buttons || !count || *count >= max_buttons ||
        !G_UnitAbilityLevel(ent, ability) || G_HasCommandRawcode(buttons, *count, ability)) return;
    owner = G_GetPlayerClientByNumber(ent->s.player);
    if (!owner || G_GetPlayerTechResearchedLevel(owner, research) <= 0) return;

    index = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, "Asal", false, 0);
    if (*count > index) { buttons[index].disabled = 1; buttons[index].indicator = 1; }
}

static void G_AddDiseaseCloudIndicator(edict_t *ent, gameCommandButton_t *buttons,
                                       uint8_t max_buttons, uint8_t *count) {
    static uint32_t const research = MAKEFOURCC('R', 'u', 'p', 'c');
    static uint32_t const disease_cloud = MAKEFOURCC('A', 'a', 'p', 'l');
    static uint32_t const abomination_disease_cloud = MAKEFOURCC('A', 'a', 'p', '1');
    static uint32_t const meat_wagon_disease_cloud = MAKEFOURCC('A', 'p', 't', 's');
    gameClient_t *owner;
    uint32_t ability;
    char code[5] = {0};
    uint8_t index;

    if (!ent || !buttons || !count || *count >= max_buttons) return;
    ability = G_UnitAbilityLevel(ent, meat_wagon_disease_cloud) ? meat_wagon_disease_cloud :
              G_UnitAbilityLevel(ent, abomination_disease_cloud) ? abomination_disease_cloud : disease_cloud;
    if (!G_UnitAbilityLevel(ent, ability) ||
        G_HasCommandRawcode(buttons, *count, ability) ||
        G_HasCommandRawcode(buttons, *count, disease_cloud) ||
        G_HasCommandRawcode(buttons, *count, abomination_disease_cloud)) return;
    owner = G_GetPlayerClientByNumber(ent->s.player);
    if (!owner || owner->ps.number != ent->s.player ||
        G_GetPlayerTechMaxAllowed(owner, research) == 0) return;

    memcpy(code, &ability, 4);
    index = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, code, false, 0);
    if (*count > index) {
        buttons[index].disabled = 1;
        buttons[index].indicator = 1;
        buttons[index].indicator_dimmed = G_GetPlayerTechResearchedLevel(owner, research) <= 0;
        if (buttons[index].indicator_dimmed)
            G_AddResearchRequirementTooltip(&buttons[index], research, 1);
    }
}

static void G_AddExhumeCorpsesIndicator(edict_t *ent, gameCommandButton_t *buttons,
                                       uint8_t max_buttons, uint8_t *count) {
    static uint32_t const ability = MAKEFOURCC('A', 'e', 'x', 'h');
    char code[5] = {0};
    uint8_t index;

    if (!ent || !buttons || !count || *count >= max_buttons ||
        !G_UnitAbilityLevel(ent, ability) ||
        !G_UnitAbilityResearchVisible(ent, ability) ||
        G_HasCommandRawcode(buttons, *count, ability)) return;
    memcpy(code, &ability, 4);
    index = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, code, false, 0);
    if (*count > index) {
        buttons[index].disabled = 1;
        buttons[index].indicator = 1;
        buttons[index].indicator_dimmed = !G_UnitAbilityResearchAvailable(ent, ability);
        if (buttons[index].indicator_dimmed)
            G_AddResearchRequirementTooltip(&buttons[index], MAKEFOURCC('R','u','e','x'), 1);
    }
}

static void G_AddFreezingBreathIndicator(edict_t *ent, gameCommandButton_t *buttons,
                                         uint8_t max_buttons, uint8_t *count) {
    static uint32_t const ability = MAKEFOURCC('A', 'f', 'r', 'z');
    static uint32_t const research = MAKEFOURCC('R', 'u', 'f', 'b');
    gameClient_t *owner;
    uint8_t index;

    if (!ent || !buttons || !count || *count >= max_buttons ||
        !G_UnitAbilityLevel(ent, ability) || G_HasCommandRawcode(buttons, *count, ability)) return;
    if (!gi.CvarString || !atoi(gi.CvarString("fs_expansion", "0"))) return;
    owner = G_GetPlayerClientByNumber(ent->s.player);
    if (!owner || owner->ps.number != ent->s.player ||
        G_GetPlayerTechMaxAllowed(owner, research) == 0) return;

    index = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, "Afrz", false, 0);
    if (*count > index) {
        buttons[index].disabled = G_GetPlayerTechResearchedLevel(owner, research) <= 0;
        buttons[index].indicator = 1;
        buttons[index].indicator_dimmed = buttons[index].disabled;
        if (buttons[index].indicator_dimmed)
            G_AddResearchRequirementTooltip(&buttons[index], research, 1);
    }
}

static void G_AddBurningOilIndicator(edict_t *ent, gameCommandButton_t *buttons,
                                    uint8_t max_buttons, uint8_t *count) {
    static uint32_t const ability = MAKEFOURCC('A','b','o','f');
    static uint32_t const research = MAKEFOURCC('R','o','b','f');
    uint8_t index;

    if (!ent || ent->class_id != MAKEFOURCC('o','c','a','t') || !buttons || !count ||
        *count >= max_buttons || !G_UnitAbilityLevel(ent, ability) ||
        !G_UnitAbilityResearchVisible(ent, ability) || G_HasCommandRawcode(buttons, *count, ability)) return;
    index = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, "Abof", false, 0);
    if (*count <= index) return;
    buttons[index].disabled = !G_UnitAbilityResearchAvailable(ent, ability);
    buttons[index].indicator = 1;
    buttons[index].indicator_dimmed = buttons[index].disabled;
    if (buttons[index].indicator_dimmed)
        G_AddResearchRequirementTooltip(&buttons[index], research, 1);
}

static void G_AddPassiveEffectIndicator(edict_t *ent, gameCommandButton_t *buttons,
                                        uint8_t max_buttons, uint8_t *count,
                                        uint32_t owned_ability, uint32_t button_ability) {
    char code[5] = {0};
    uint32_t research_id = 0;
    int32_t required_level = 0;
    uint8_t index;

    if (!ent || !buttons || !count || *count >= max_buttons ||
        !G_UnitAbilityLevel(ent, owned_ability) || G_HasCommandRawcode(buttons, *count, button_ability)) return;
    memcpy(code, &button_ability, 4);
    index = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, code, false, 0);
    if (*count > index) {
        buttons[index].disabled = 1;
        buttons[index].indicator = 1;
        if (G_UnitAbilityResearchRequirement(ent, owned_ability, &research_id, &required_level)) {
            buttons[index].indicator_dimmed = !G_UnitAbilityResearchAvailable(ent, owned_ability);
            if (buttons[index].indicator_dimmed)
            G_AddResearchRequirementTooltip(&buttons[index], research_id, required_level);
        }
    }
}

static void G_AddPassiveEffectIndicators(edict_t *ent, gameCommandButton_t *buttons,
                                         uint8_t max_buttons, uint8_t *count) {
    static uint32_t const demolish = MAKEFOURCC('A','N','d','e');
    static uint32_t const feedback[] = { MAKEFOURCC('A','f','b','k') };
    static uint32_t const critical_strike[] = {
        MAKEFOURCC('A','C','c','t'), /* Critical Strike (creep) */
        MAKEFOURCC('A','O','c','r')  /* Critical Strike */
    };
    static uint32_t const pulverize[] = { MAKEFOURCC('A','C','p','v') }; /* Pulverize (Sea Giant) */
    static uint32_t const liquid_fire[] = { MAKEFOURCC('A','l','i','q') };
    static uint32_t const slow_poison[] = { MAKEFOURCC('A','s','p','o') };
    static uint32_t const spiked_shell[] = {
        MAKEFOURCC('A','N','t','h'), /* Spiked Shell */
        MAKEFOURCC('A','N','t','2')  /* Dragon Turtle Spiked Shell */
    };
    static uint32_t const hardened_skin[] = {
        MAKEFOURCC('A','s','s','k'), /* Hardened Skin */
        MAKEFOURCC('A','n','s','k')  /* Hardened Skin (Naga Turtle) */
    };
    static uint32_t const resistant_skin[] = {
        MAKEFOURCC('A','r','s','k'), /* Resistant Skin */
        MAKEFOURCC('A','C','r','k'), /* Resistant Skin (creep) */
        MAKEFOURCC('A','C','s','k')  /* Resistant Skin (Naga Royal Guard) */
    };
    static uint32_t const true_sight[] = {
        MAKEFOURCC('A','g','y','v'), /* Flying Machine True Sight */
        MAKEFOURCC('A','t','r','u')  /* Shade True Sight */
    };
    static uint32_t const spell_immunity[] = {
        MAKEFOURCC('A','m','i','m'), /* Spell Immunity */
        MAKEFOURCC('A','C','m','i'), /* Creep Magic Immunity */
        MAKEFOURCC('A','C','m','2'), /* Archimonde Magic Immunity */
        MAKEFOURCC('A','C','m','3')  /* Dragon Magic Immunity */
    };

    FOR_LOOP(i, sizeof(feedback) / sizeof(feedback[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, feedback[i], feedback[i]);
    FOR_LOOP(i, sizeof(critical_strike) / sizeof(critical_strike[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, critical_strike[i], critical_strike[i]);
    FOR_LOOP(i, sizeof(pulverize) / sizeof(pulverize[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, pulverize[i], pulverize[i]);
    FOR_LOOP(i, sizeof(liquid_fire) / sizeof(liquid_fire[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, liquid_fire[i], liquid_fire[i]);
    FOR_LOOP(i, sizeof(slow_poison) / sizeof(slow_poison[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, slow_poison[i], slow_poison[i]);
    FOR_LOOP(i, sizeof(spiked_shell) / sizeof(spiked_shell[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, spiked_shell[i], spiked_shell[i]);
    FOR_LOOP(i, sizeof(hardened_skin) / sizeof(hardened_skin[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, hardened_skin[i], hardened_skin[i]);
    FOR_LOOP(i, sizeof(resistant_skin) / sizeof(resistant_skin[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, resistant_skin[i], resistant_skin[i]);
    FOR_LOOP(i, sizeof(true_sight) / sizeof(true_sight[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, true_sight[i], true_sight[i]);
    /* Adtg aliases Atru but has no authored button art of its own. Show the
     * True Sight icon from Atru for Owl Scouts and other general detectors. */
    G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count,
        MAKEFOURCC('A','d','t','g'), MAKEFOURCC('A','t','r','u'));
    FOR_LOOP(i, sizeof(spell_immunity) / sizeof(spell_immunity[0]))
        G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, spell_immunity[i], spell_immunity[i]);
    G_AddPassiveEffectIndicator(ent, buttons, max_buttons, count, demolish, demolish);
}

/* Unit morph commands are available only on their authored source form. Some
 * destination unit rows retain the shared morph ability in UnitAbilities;
 * don't expose an unusable button after the transform has completed. */
static bool G_AbilityCommandMatchesMorphSource(edict_t const *ent, uint32_t rawcode,
                                               ability_t const *ability) {
    if (!ability || ability->proc != CAbilityMetamorphosis) return true;
    AbilityData_t const *data = G_AbilityData(rawcode);
    uint32_t const source_id = data ? data->level[0].data[0].id : 0;
    uint32_t const target_id = data ? data->level[0].unitID : 0;
    UnitBalance_t const *source;
    UnitBalance_t const *target;

    if (!ent || !source_id || !target_id) return true;
    source = G_UnitBalance(source_id);
    target = G_UnitBalance(target_id);
    /* Non-morph abilities may use DataA and UnitID independently. Treat them
     * as morph metadata only when both references identify actual unit rows. */
    if (!source || source->id != source_id || !target || target->id != target_id) return true;
    /* Bear Form is a toggle and its target row also authors Abrf so the bear
     * can return to the normal Druid form. Other morph commands stay source-only. */
    if (rawcode == MAKEFOURCC('A','b','r','f') && ent &&
        ent->class_id == MAKEFOURCC('e','d','c','m')) return true;
    return ent->class_id == source_id;
}

static void G_AddAbilityCommandButtons(edict_t *ent, gameCommandButton_t *buttons, uint8_t max_buttons,
                                       uint8_t *count, cstring_t code) {
    ability_t const *ability = FindAbilityForCommand(code);
    uint8_t idx;
    uint32_t rawcode;
    bool researched;
    bool research_visible;

    if (G_IsRepairDiagnosticRawcode(code)) {
        G_RepairAbilityDataTrace(ent, code);
        G_RepairCommandTrace(ent, code, "consider", ability, S_AbilityHasCommand(ability), false);
    }
    if (!S_AbilityHasCommand(ability) || !G_AncientAbilityVisible(ent, ability) ||
        strlen(code) != 4 || *count >= max_buttons) {
        if (G_IsRepairDiagnosticRawcode(code))
            G_RepairCommandTrace(ent, code, "filtered-command-or-capability", ability,
                                 S_AbilityHasCommand(ability) && G_AncientAbilityVisible(ent, ability), false);
        return;
    }
    /* Bear form uses its own attack and utility set. Roar is the exception:
     * TFT Mark of the Claw can expose it as a research-disabled command. */
    if (ent->class_id == MAKEFOURCC('e','d','c','m') &&
        ((ability->proc == CAbilityRoar && strcmp(code, "Aroa")) ||
         ability->proc == CAbilityRejuvination)) return;
    memcpy(&rawcode, code, sizeof(rawcode));
    /* Channel's DataC option bit 1 is "Visible"; maps hide dummy-cast channels. */
    if (ability->proc == CAbilityChannel && !((int)S_SpellData(rawcode, 1, 3) & 1)) return;
    if (!G_AbilityCommandMatchesMorphSource(ent, rawcode, ability)) return;
    if (!G_IsUnitAbilityAvailable(ent, rawcode)) {
        if (G_IsRepairDiagnosticRawcode(code)) G_RepairCommandTrace(ent, code, "filtered-unavailable", ability, false, false);
        return;
    }
    /* Entangle Gold Mine becomes hidden/permanent per unit while the resulting
     * mine exists. Keep the authored command unavailable for that overlay lifetime. */
    if (ability->proc == CAbilityEntangle && S_EntangleCommandHidden(ent, rawcode)) return;
    researched = G_UnitAbilityResearchAvailable(ent, rawcode);
    research_visible = G_UnitAbilityResearchVisible(ent, rawcode);
    if (!research_visible) {
        if (G_IsRepairDiagnosticRawcode(code)) G_RepairCommandTrace(ent, code, "filtered-research-visibility", ability, false, false);
        return;
    }
    /* Stand Down only has meaning while a Burrow contains cargo. Resolve by
     * implementation pointer rather than rawcode so custom abilities derived
     * from Astd inherit the same visibility rule. */
    if (ability->proc == CAbilityStandDown && (!S_CargoIsBurrow(ent) || !G_GetCargo(ent) || G_GetCargo(ent)->count == 0)) return;
    if (G_HasCommandRawcode(buttons, *count, rawcode)) {
        if (G_IsRepairDiagnosticRawcode(code)) G_RepairCommandTrace(ent, code, "filtered-duplicate", ability, true, false);
        return;
    }
    idx = *count;
    G_AddCommandButton(ent, buttons, max_buttons, count, code, false, 0);
    if (G_IsRepairDiagnosticRawcode(code)) {
        G_RepairCommandTrace(ent, code, "added", ability, true, *count > idx);
    }
    if (*count > idx) {
        if (!researched) {
            uint32_t research_id = 0;
            int32_t required_level = 0;
            buttons[idx].disabled = 1;
            if (G_UnitAbilityResearchRequirement(ent, rawcode, &research_id, &required_level))
                G_AddResearchRequirementTooltip(&buttons[idx], research_id, required_level);
        }
        G_SetCommandCooldown(&(commandCooldownParams_t){ .ent = ent, .code = rawcode, .level = 0, .button = &buttons[idx] });
    }
    if (!(ability->flags & AB_SEPARATE_OFF) || *count >= max_buttons) return;
    if (G_BuildCommandButtonState(ent, code, false, 0, 1, &buttons[*count])) {
        size_t used;
        if (buttons[*count].x == 255 || buttons[*count].y == 255) {
            buttons[*count].x = *count % 4;
            buttons[*count].y = *count / 4;
        }
        used = strlen(buttons[*count].command);
        snprintf(buttons[*count].command + used, sizeof(buttons[*count].command) - used, ":off");
        if (!researched) buttons[*count].disabled = 1;
        (*count)++;
    }
}

static void G_DisableCommandButton(gameCommandButton_t *button, cstring_t reason) {
    size_t used;

    if (!button) return;
    button->disabled = 1;
    if (!reason || !*reason) return;
    used = strlen(button->ubertip);
    snprintf(button->ubertip + used, sizeof(button->ubertip) - used,
             "%s|cffffcc00%s|r", used ? "|n" : "", reason);
}

static bool G_BuildHeroReviveButton(edict_t *altar, edict_t *hero, uint8_t slot,
                                    gameCommandButton_t *button) {
    char command[32];
    char fallback[128];
    cstring_t code;
    cstring_t art;
    cstring_t tip;
    cstring_t ubertip;

    if (!G_HeroCanBeRevivedAt(altar, hero) || !button) return false;
    code = GetClassName(hero->class_id);
    art = FindConfigValue(code, STR_ART);
    tip = hero->data.UnitProfile ? hero->data.UnitProfile->reviveTip : NULL;
    ubertip = hero->data.UnitProfile ? hero->data.UnitProfile->uberTip : NULL;
    if (!art || !*art) return false;

    memset(button, 0, sizeof(*button));
    UI_CopyString(button->art, sizeof(button->art), G_UIArtPath(art));
    if (tip && *tip) {
        UI_CopyString(button->tooltip, sizeof(button->tooltip), G_CleanTooltipString(tip, 0));
    } else {
        snprintf(fallback, sizeof(fallback), "Revive %s",
                 hero->data.UnitProfile && hero->data.UnitProfile->name ? hero->data.UnitProfile->name : code);
        UI_CopyString(button->tooltip, sizeof(button->tooltip), fallback);
    }
    UI_CopyString(button->ubertip, sizeof(button->ubertip), G_CleanTooltipString(ubertip, 0));
    snprintf(command, sizeof(command), "revive:%u", (unsigned)hero->s.number);
    UI_CopyString(button->command, sizeof(button->command), command);
    button->x = slot % 4;
    button->y = slot / 4;
    button->active = 255;
    return true;
}

uint8_t G_GetCommandButtons(edict_t *ent, gameCommandButton_t *buttons, uint8_t max_buttons) {
    cargo_t *ent_hold = G_GetCargo(ent);
    uint8_t count = 0;
    UnitBalance_t const *b;
    UnitWeapons_t const *w;
    UnitAbilities_t const *a;
    bool is_burrow;
    bool burrow_occupied;
    bool armed_structure;

    if (!ent || !ent->class_id || !buttons) {
        return 0;
    }
    memset(buttons, 0, sizeof(*buttons) * max_buttons);
    b = ent->data.UnitBalance;
    w = ent->data.UnitWeapons;
    a = ent->data.UnitAbilities;
    is_burrow = S_CargoIsBurrow(ent);
    burrow_occupied = is_burrow && ent_hold && ent_hold->count > 0;
    armed_structure = G_UnitIsStructure(ent) &&
        ((w->attack1.damageDice && S_UnitAttackSlotEnabled(ent, 0)) ||
         (w->attack2.damageDice && S_UnitAttackSlotEnabled(ent, 1)));

    /* Unsummon owns the building until destruction. Rally metadata remains
     * editable, but actions and cancellation are hidden. */
    if (G_BuildingIsUnsummoning(ent)) {
        if (G_UnitHasRally(ent))
            G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdRally, false, 0);
        return count;
    }

    /* In-place structure upgrades expose only Cancel while the existing edict
     * is in its Birth/progress state, matching the construction-style command
     * lock without treating the building as newly constructed. */
    if (G_BuildingUpgradeActive(ent)) {
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdCancelBuild, false, 0);
        return count;
    }

    /* Construction has its own command-card state.  Returning no buttons for
     * every birth move made spawned Human buildings impossible to cancel. */
    if (G_GetConstruction(ent)) {
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdCancelBuild, false, 0);
        return count;
    }
    /* Map-start buildings play their Birth move even though they are already
     * complete and usable. Only suppress the ordinary unit command card for
     * a mobile unit's birth presentation; the construction pointer above owns the
     * actual unfinished-building command state. */
    if (ent->currentmove && ent->currentmove->think == ai_birth && !G_UnitIsStructure(ent)) {
        return 0;
    }
    if (S_AncientIsMorphing(ent)) return 0;

    if (b->speed > 0 && !(ent->aiflags & AI_IMMOBILE)) {
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdMove, false, 0);
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdHoldPos, false, 0);
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdPatrol, false, 0);
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdStop, false, 0);
    } else if (burrow_occupied || (armed_structure &&
               (!S_AncientIsRooted(ent) || S_AncientCanShowRootedAttackCommand(ent)))) {
        /* Immobile armed structures (including Guard Towers) still need Stop
         * to cancel their current attack/order. Burrows expose it only while
         * occupied, when their attack slot is enabled. */
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdStop, false, 0);
    }
    if (!S_UnitPolymorphed(ent) && S_AncientCanShowRootedAttackCommand(ent) &&
        ((w->attack1.damageDice != 0 && S_UnitAttackSlotEnabled(ent, 0)) ||
         (w->attack2.damageDice != 0 && S_UnitAttackSlotEnabled(ent, 1))) && (!is_burrow || burrow_occupied)) {
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdAttack, false, 0);
        if ((S_UnitAttackSlotEnabled(ent, 0) && (ent->unit_state->attack1.weapon == WPN_ARTILLERY || ent->unit_state->attack1.weapon == WPN_ALINE)) ||
            (S_UnitAttackSlotEnabled(ent, 1) && (ent->unit_state->attack2.weapon == WPN_ARTILLERY || ent->unit_state->attack2.weapon == WPN_ALINE)))
            G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdAttackGround, false, 0);
    }
    /* Some WC3 data paths expose the Burrow hold/battle-stations abilities
     * without listing Astd in UnitAbilities.  Stand Down is nevertheless a
     * state command of an occupied Burrow, so synthesize its stock command
     * button while cargo exists.  G_AddAbilityCommandButtons() deduplicates
     * it if Astd is also present in the authored ability list. */
    if (burrow_occupied) {
        G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, "Astd");
    }
    if (G_UnitHasBuildMenu(ent)) {
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdBuild, false, 0);
    }
    if (a->heroAbilList) {
        uint8_t const idx = count;
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdSelectSkill, false, 0);
        if (count > idx) {
            buttons[idx].number = ent->unit_state->hero.skillpoints;
        }
    }
    if ((!S_AncientHasRootAbility(ent) || S_AncientIsRooted(ent)) && G_UnitHasRally(ent)) {
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdRally, false, 0);
    }
    if (a->abilList) {
        PARSE_LIST(a->abilList, abil, parse_segment) {
            char ability_code[5] = {0};
            if (strlen(abil) != 4) continue;
            memcpy(ability_code, abil, 4);
            if (G_IsRepairDiagnosticRawcode(ability_code)) {
                ability_t const *resolved = FindAbilityForCommand(ability_code);
                G_RepairAbilityDataTrace(ent, ability_code);
                G_RepairCommandTrace(ent, ability_code, "authored-list", resolved,
                                     resolved && S_AbilityHasCommand(resolved), false);
            }
            if (G_IsImplementedAbility(ability_code) && G_ActorHasSkill(ent, ability_code)) {
                /* Both stock Spirit Walker unit rows contain Acpf. Its
                 * corporeal form instead presents the reciprocal Aetf icon. */
                if (ent->class_id == MAKEFOURCC('o','s','p','w') &&
                    (!strcmp(ability_code, "Acpf") || !strcmp(ability_code, "Aetf")))
                    G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, "Aetf");
                else if (ent->class_id == MAKEFOURCC('o','s','p','m') && !strcmp(ability_code, "Aetf"))
                    G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, "Acpf");
                else
                    G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, ability_code);
            }
        }
    }
    /* The stock Bear Form unit row omits Roar. In TFT it is still a visible
     * disabled command while Mark of the Claw is available but unresearched. */
    if (ent->class_id == MAKEFOURCC('e','d','c','m'))
        G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, "Aroa");
    /* The retail Storm elemental (npn2) has Dispel Magic (Adsm). Some
     * map/object-data combinations omit the creep ability from the resolved
     * UnitAbilities row even though the spawned Storm still uses the stock
     * unit class. Keep its command available from the unit's canonical row;
     * the ability helper handles availability and duplicate buttons. */
    if (ent->class_id == MAKEFOURCC('n','p','n','2'))
        G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, "Adsm");
    G_AddBurningOilIndicator(ent, buttons, max_buttons, &count);
    FOR_LOOP(i, (ent->unit_state ? ARRAY_COUNT(ent->unit_state->overrides.added) : 0)) {
        char abil[5] = {0};
        uint32_t const code = ent->unit_state->overrides.added[i];
        if (!code || ent->unit_state->overrides.from_book[i]) continue;
        memcpy(abil, &code, 4);
        if (G_IsImplementedAbility(abil) && G_ActorHasSkill(ent, abil))
            G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, abil);
    }
    /* TFT uses AEvi for Illidan's Metamorphosis command and keeps that code
     * on Eevm. Preserve the learned command while the timed BEme morph is
     * active even if the transformed form's ability list lookup misses the
     * aliased rawcode. G_AddAbilityCommandButtons deduplicates it when the
     * authored ability-list path already added it. */
    if (ent->unit_state && unit_findstatus(ent, MAKEFOURCC('B','E','m','e'))) {
        FOR_LOOP(i, MAX_HERO_ABILITIES) {
            heroability_t const *rank = ent->unit_state->ranks + i;
            if (rank->level && G_AbilityCode(rank->code) == MAKEFOURCC('A','E','m','e')) {
                G_AddAbilityCommandButtons(ent, buttons, max_buttons, &count, GetClassName(rank->code));
                break;
            }
        }
    }
    /* Crypt Fiend Abur is classified as a passive because it also carries
     * lifecycle state, but TFT presents it as a research-gated command. The
     * transformed unit may omit Abur from its authored list. */
    if ((ent->class_id == MAKEFOURCC('u','c','r','y') ||
         ent->class_id == MAKEFOURCC('u','c','r','m')) &&
        G_UnitAbilityResearchVisible(ent, MAKEFOURCC('A','b','u','r')) &&
        !G_HasCommandRawcode(buttons, count, MAKEFOURCC('A','b','u','r'))) {
        uint8_t const idx = count;
        G_AddCommandButton(ent, buttons, max_buttons, &count, "Abur", false, 0);
        if (count > idx && !G_UnitAbilityResearchAvailable(ent, MAKEFOURCC('A','b','u','r'))) {
            uint32_t research_id = 0;
            int32_t required_level = 0;
            buttons[idx].disabled = 1;
            if (G_UnitAbilityResearchRequirement(ent, MAKEFOURCC('A','b','u','r'),
                                                  &research_id, &required_level))
                G_AddResearchRequirementTooltip(&buttons[idx], research_id, required_level);
        }
    }
    G_AddMagicSentryIndicator(ent, buttons, max_buttons, &count);
    G_AddPillageIndicator(ent, buttons, max_buttons, &count);
    G_AddDiseaseCloudIndicator(ent, buttons, max_buttons, &count);
    G_AddExhumeCorpsesIndicator(ent, buttons, max_buttons, &count);
    G_AddFreezingBreathIndicator(ent, buttons, max_buttons, &count);
    G_AddPassiveEffectIndicators(ent, buttons, max_buttons, &count);
    FOR_LOOP(i, ent->unit_state ? MAX_HERO_ABILITIES : 0) {
        heroability_t const *ha = ent->unit_state->ranks + i;
        if (ha->level > 0 && G_IsUnitAbilityAvailable(ent, ha->code) &&
            G_UnitAbilityResearchVisible(ent, ha->code) &&
            !G_HasCommandRawcode(buttons, count, ha->code)) {
            uint8_t const idx = count;
            G_AddCommandButton(ent, buttons, max_buttons, &count, GetClassName(ha->code), false, ha->level);
            if (count > idx) {
                if (!G_UnitAbilityResearchAvailable(ent, ha->code)) buttons[idx].disabled = 1;
                G_SetCommandCooldown(&(commandCooldownParams_t){ .ent = ent, .code = ha->code, .level = ha->level, .button = &buttons[idx] });
            }
        }
    }
    if ((!S_AncientHasRootAbility(ent) || S_AncientIsRooted(ent)) && G_UnitProfile(ent->class_id)->upgrade) {
        PARSE_LIST(G_UnitProfile(ent->class_id)->upgrade, upgrade_to, parse_segment) {
            char upgrade_code[5] = {0};
            gameClient_t *client = G_GetPlayerClientByNumber(ent->s.player);
            uint32_t unit_id = 0;
            buildCommandState_t state;
            buildingUpgradeCommandParams_t params;
            char reason[128];
            uint8_t idx;

            if (strlen(upgrade_to) != 4 || !client || client->ps.number != ent->s.player) continue;
            memcpy(upgrade_code, upgrade_to, 4);
            memcpy(&unit_id, upgrade_code, sizeof(unit_id));
            params = (buildingUpgradeCommandParams_t){
                .client = client, .producer = ent, .unit_id = unit_id,
                .reason = reason, .reason_size = sizeof(reason) };
            state = G_GetBuildingUpgradeCommandState(&params);
            if (state == BUILD_COMMAND_ABSENT || state == BUILD_COMMAND_HIDDEN) continue;
            idx = count;
            G_AddCommandButton(ent, buttons, max_buttons, &count, upgrade_code, false, 0);
            if (count > idx) {
                buttons[idx].building_upgrade = 1;
                if (state == BUILD_COMMAND_DISABLED) G_DisableCommandButton(&buttons[idx], reason);
            }
        }
    }
    if (G_UnitProfile(ent->class_id)->trains) {
        PARSE_LIST(G_UnitProfile(ent->class_id)->trains, unit, parse_segment) {
            char unit_code[5] = {0};
            gameClient_t *client = G_GetPlayerClientByNumber(ent->s.player);
            uint32_t unit_id = 0;
            buildCommandState_t state;
            char reason[128];
            uint8_t idx;

            if (strlen(unit) != 4 || !client || client->ps.number != ent->s.player) continue;
            memcpy(unit_code, unit, 4);
            memcpy(&unit_id, unit_code, sizeof(unit_id));
            state = G_GetTrainCommandState(client, ent, unit_id, reason, sizeof(reason));
            if (state == BUILD_COMMAND_ABSENT || state == BUILD_COMMAND_HIDDEN) continue;
            idx = count;
            G_AddCommandButton(ent, buttons, max_buttons, &count, unit_code, false, 0);
            if (state == BUILD_COMMAND_DISABLED && count > idx) {
                G_DisableCommandButton(&buttons[idx], reason);
            }
        }
    }
    if (G_UnitProfile(ent->class_id)->researches) {
        PARSE_LIST(G_UnitProfile(ent->class_id)->researches, upgrade, parse_segment) {
            char research_code[5] = {0};
            gameClient_t *client = G_GetPlayerClientByNumber(ent->s.player);
            uint32_t upgrade_id = 0;
            int32_t next_level = 0;
            buildCommandState_t state;
            char reason[128];
            uint8_t idx;

            if (strlen(upgrade) != 4 || !client || client->ps.number != ent->s.player) continue;
            memcpy(research_code, upgrade, 4);
            memcpy(&upgrade_id, research_code, sizeof(upgrade_id));
            state = G_GetResearchCommandState(client, ent, upgrade_id, &next_level, reason, sizeof(reason));
            if (state == BUILD_COMMAND_ABSENT || state == BUILD_COMMAND_HIDDEN) continue;
            idx = count;
            G_AddCommandButton(ent, buttons, max_buttons, &count, research_code, true, (uint32_t)next_level);
            if (state == BUILD_COMMAND_DISABLED && count > idx) {
                G_DisableCommandButton(&buttons[idx], reason);
            }
        }
    }
    if (G_UnitCanReviveHeroes(ent)) {
        FILTER_EDICTS(hero, hero->inuse && hero->s.player == ent->s.player) {
            if (count >= max_buttons) break;
            if (G_BuildHeroReviveButton(ent, hero, count, &buttons[count])) count++;
        }
    }
    /* The existing Cancel command can safely cancel the active revival. Do
     * not expose it for ordinary unit training until that queue has matching
     * refund semantics. */
    if (ent->build && G_HeroIsReviving(ent->build)) {
        G_AddCommandButton(ent, buttons, max_buttons, &count, STR_CmdCancel, false, 0);
    }

    G_ResolveProducerCommandButtonCollisions(ent, buttons, count);
    G_ResolveBrewmasterButtonCollisions(ent, buttons, count);
    if (S_ManaFlareActive(ent)) {
        FOR_LOOP(i, count) {
            /* Keep only the active Mana Flare toggle usable until Bmfl ends. */
            if (strncmp(buttons[i].command, "Amfl", 4) != 0)
                buttons[i].disabled = 1;
        }
    }
    return count;
}

bool G_BuildInventoryItem(edict_t *ent, edict_t *item, uint8_t slot, gameInventoryItem_t *out) {
    item_t *rec = G_ItemState(item);
    cstring_t item_name;
    cstring_t art;

    if (!ent || !out || slot >= G_InventoryCapacity(ent) || !rec ||
        rec->carrier != ent || rec->inventory_slot != slot || rec->in_world) return false;

    memset(out, 0, sizeof(*out));
    item_name = GetClassName(item->class_id);
    art = FindConfigValue(item_name, STR_ART);
    UI_CopyString(out->art, sizeof(out->art), G_UIArtPath(art));
    /* Item Tip is also used by shop purchase buttons and may intentionally
     * start with "Purchase".  Inventory owns the item already, so its title
     * comes from ItemData's display name instead of the purchase tooltip. */
    UI_CopyString(out->tooltip, sizeof(out->tooltip), G_ObjectName(item->class_id));
    UI_CopyString(out->ubertip, sizeof(out->ubertip), G_CleanTooltipString(FindConfigValue(item_name, STR_UBERTIP), 0));
    out->slot = slot;
    out->charges = G_ItemCharges(item);
    {
        cstring_t abilities = G_ItemAbilityList(item);
        if (abilities) {
            PARSE_LIST(abilities, ability_name, parse_segment) {
                uint32_t code;
                abilityCooldownWindow_t window;
                if (strlen(ability_name) != 4) continue;
                memcpy(&code, ability_name, sizeof(code));
                code = G_ItemCooldownCode(item, code);
                if (!code || !S_SpellCooldownWindow(ent, code, &window)) continue;
                out->cooldown_start_time = window.start_time;
                out->cooldown_end_time = window.end_time;
                out->cooldown = S_SpellCooldownFraction(ent, code, 0);
                break;
            }
        }
    }
    if (!out->art[0]) {
        fprintf(stderr, "G_BuildInventoryItem: missing Art item=%.4s slot=%u\n",
                (char *)&item->class_id, (unsigned)slot);
    }
    return true;
}

uint8_t G_GetInventory(edict_t *ent, gameInventoryItem_t *items, uint8_t max_items) {
    uint8_t count = 0;
    uint32_t capacity;

    if (!ent || !items) return 0;
    memset(items, 0, sizeof(*items) * max_items);
    capacity = G_InventoryCapacity(ent);
    FOR_LOOP(slot, capacity) {
        if (count >= max_items) break;
        if (G_BuildInventoryItem(ent, G_InventoryItem(ent, slot), (uint8_t)slot, &items[count])) count++;
    }
    return count;
}

uint8_t G_GetBuildQueue(edict_t *ent, gameQueueItem_t *queue, uint8_t max_queue) {
    research_t *study = G_GetResearch(ent);
    uint8_t count = 0;
    uint32_t cursor = G_Time();
    bool food_blocked = false;

    if (!ent || !queue || max_queue == 0) {
        return 0;
    }
    memset(queue, 0, sizeof(*queue) * max_queue);

    /* A structure upgrade is not a producer child: the selected building owns
     * its target/timer directly so entity identity survives the morph. Expose
     * that state through the same queue payload used by training/research. */
    if (G_BuildingUpgradeActive(ent)) {
        gameCommandButton_t button;
        uint32_t const duration = (uint32_t)(MAX(0.0f, study->duration) * 1000.0f);
        float progress = study->duration > 0.0f
            ? study->progress / study->duration : 1.0f;
        uint32_t const elapsed = (uint32_t)((float)duration * MAX(0.0f, MIN(1.0f, progress)));

        if (G_BuildCommandButton(ent, GetClassName(study->upgrade), false, 0, &button)) {
            UI_CopyString(queue[0].art, sizeof(queue[0].art), button.art);
        } else {
            UI_CopyString(queue[0].art, sizeof(queue[0].art),
                          G_UIArtPath(FindConfigValue(GetClassName(study->upgrade), STR_ART)));
        }
        queue[0].starttime = elapsed <= cursor ? cursor - elapsed : cursor;
        queue[0].endtime = queue[0].starttime + duration;
        return 1;
    }

    for (edict_t *build = ent->build; build && count < max_queue;
         build = G_HeroIsReviving(build) ? G_GetRevival(build)->queue_next : build->build) {
        uint32_t duration;
        float progress = 0;
        construction_t const *site = G_GetConstruction(build);
        research_t const *build_study = G_GetResearch(build);
        revival_t const *revival = G_GetRevival(build);
        food_t const *ledger = G_GetFood(build);

        if (G_UnitIsResearching(build)) {
            gameCommandButton_t button;
            duration = (uint32_t)(MAX(0.0f, build_study->duration) * 1000.0f);
            if (G_BuildCommandButton(ent, GetClassName(build_study->upgrade), true,
                                     (uint32_t)build_study->level, &button)) {
                UI_CopyString(queue[count].art, sizeof(queue[count].art), button.art);
            }
            if (count == 0 && build_study->duration > 0.0f) {
                progress = build_study->progress / build_study->duration;
                progress = MAX(0, MIN(progress, 1));
            }
        } else {
            cstring_t build_name = GetClassName(build->class_id);
            /* Tiny Structures author their own construction clock; the
             * progress bar used to run on the unit's buildTime instead. */
            duration = G_HeroIsReviving(build)
                ? (uint32_t)(G_HeroReviveTime(build) * 1000.0f)
                : (site && site->duration_ms > 0.0f)
                ? (uint32_t)site->duration_ms
                : (build->data.UnitBalance ? (uint32_t)MAX(0, build->data.UnitBalance->buildTime) * 1000 : 0);
            if (count == 0) {
                int32_t cost = build->data.UnitBalance ? MAX(0, build->data.UnitBalance->foodUsed) : 0;
                if (G_HeroIsReviving(build) && duration > 0) {
                    progress = revival->progress / ((float)duration / 1000.0f);
                    progress = MAX(0, MIN(progress, 1));
                } else if (site && site->type == CONSTRUCTION_HUMAN && duration > 0) {
                    progress = site->progress / (float)duration;
                    progress = MAX(0, MIN(progress, 1));
                    bool working = false;
                    FOR_LOOP(worker_index, globals.num_edicts) {
                        if (S_RepairWorkerAdvancingHumanConstruction(&g_edicts[worker_index], build)) {
                            working = true;
                            break;
                        }
                    }
                    if (!working) queue[count].flags |= UI_BUILDQUEUE_ITEM_PAUSED;
                } else if (build->health.max_value > 0) {
                    progress = build->health.value / build->health.max_value;
                    progress = MAX(0, MIN(progress, 1));
                }
                food_blocked = G_UnitHasFlag(build, UNIT_FLAG_TRAINING) && cost > 0 && (!ledger || ledger->used == 0) && G_FoodLimitsEnabled();
            }
            UI_CopyString(queue[count].art, sizeof(queue[count].art),
                          G_UIArtPath(FindConfigValue(build_name, STR_ART)));
        }

        if (food_blocked) {
            /* A food-stalled head has no meaningful predicted completion time.
             * Zero times are an explicit wire sentinel: the client holds the
             * progress bar at zero and still renders every waiting queue icon. */
            queue[count].starttime = 0;
            queue[count].endtime = 0;
        } else if (duration > 0) {
            uint32_t elapsed = (uint32_t)(duration * progress);
            queue[count].starttime = count == 0 && elapsed <= cursor ? cursor - elapsed : cursor;
            queue[count].endtime = queue[count].starttime + duration;
            cursor = queue[count].endtime;
        } else {
            queue[count].starttime = cursor;
            queue[count].endtime = cursor;
        }
        queue[count].progress = MAX(0.0f, MIN(progress, 1.0f));
#ifdef WC3_DEBUG_BUILD
        if (count == 0 && site && site->type == CONSTRUCTION_HUMAN) {
            fprintf(stderr, "WC3_BUILD queue-progress producer=%ld building=%ld id=%.4s construction_paused=%u progress=%.1f health=%.1f/%.1f fraction=%.4f duration_ms=%u queue_start=%u queue_end=%u frame=%u\n",
                    (long)(ent - g_edicts), (long)(build - g_edicts),
                    (cstring_t)&build->class_id, site->paused,
                    site->progress, build->health.value,
                    build->health.max_value, progress, duration,
                    queue[count].starttime, queue[count].endtime, build->s.frame);
        }
#endif
        count++;
        if ((G_HeroIsReviving(build) && revival->queue_next == build) ||
            (!G_HeroIsReviving(build) && build->build == build)) {
            break;
        }
    }
    return count;
}
