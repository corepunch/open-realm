/* Optional retail unit action audit. Catalog registration, command issue,
 * and observed effects stay distinct so button presence is not mistaken for
 * a working gameplay ability. */
#include "shared/test.h"
#include <stdlib.h>

typedef struct {
    struct game_export globals;
    edict_t edicts[2];
    struct client_s client;
} sc2UnitActionSaved_t;

typedef struct {
    uint32_t rows, buttons, registered, supported, enabled, rejected;
} sc2UnitActionCounts_t;

typedef struct {
    bool has_pair, registered, supported, enabled;
    cstring_t issue, effect;
} sc2UnitActionResult_t;

static sc2UnitAbil_t const *sc2_unit_action_find_ability(sc2UnitState_t const *unit, cstring_t ability) {
    if (!unit || !ability) return NULL;
    for (uint32_t i = 0; i < unit->abil_n; i++)
        if (!strcmp(unit->abils[i].link, ability)) return &unit->abils[i];
    return NULL;
}

static void sc2_unit_action_begin_world(sc2UnitActionSaved_t *saved, uint32_t player) {
    saved->globals = globals;
    saved->edicts[0] = sc2_edicts[0];
    saved->edicts[1] = sc2_edicts[1];
    saved->client = sc2_clients[0];
    globals.edicts = sc2_edicts;
    globals.max_clients = 1;
    globals.num_edicts = 2;
    sc2_clients[0] = (struct client_s){0};
    sc2_clients[0].ps.number = player;
    sc2_edicts[0] = (edict_t){ .client = &sc2_clients[0] };
}

static void sc2_unit_action_end_world(sc2UnitActionSaved_t const *saved) {
    globals = saved->globals;
    sc2_edicts[0] = saved->edicts[0];
    sc2_edicts[1] = saved->edicts[1];
    sc2_clients[0] = saved->client;
}

static edict_t *sc2_unit_action_prepare_unit(sc2MapObject_t const *object, uint32_t player) {
    edict_t *unit = &sc2_edicts[1];
    *unit = (edict_t){ .inuse = true, .selected = 1u << player,
                       .s = { .number = 1, .player = player } };
    SC2_UnitInit(unit, object);
    unit->move.mobile = SC2_ObjectIsMobile(object);
    unit->collision = object->radius;
    return unit;
}

static bool sc2_unit_action_is_stop(cstring_t ability, cstring_t command) {
    return (!strcmp(ability, "move") && !strcmp(command, "HoldPos")) ||
           (!strcmp(ability, "stop") && !strcmp(command, "Stop"));
}

static sc2UnitActionResult_t sc2_unit_action_check_button(edict_t *client, edict_t *unit,
                                                           sc2CardButton_t const *button) {
    sc2UnitActionResult_t result = { .issue = "n/a", .effect = "not_checked" };
    if (!button || !button->abilcmd[0]) return result;
    char ability[64], command[64];
    result.has_pair = sscanf(button->abilcmd, "%63[^,],%63s", ability, command) == 2;
    if (!result.has_pair) {
        result.issue = "rejected_malformed";
        result.effect = "not_run";
        return result;
    }
    sc2UnitAbil_t const *state = sc2_unit_action_find_ability(&unit->unit, ability);
    result.registered = state != NULL;
    result.supported = SC2_CommandSupported(unit, ability, command);
    sc2OrderKind_t expected_kind = SC2_ORDER_NONE;
    result.enabled = SC2_CommandEnabled(unit, button->abilcmd, &expected_kind);
    bool basic_eligible=SC2_UnitAlive(&unit->unit) && !SC2_UnitHidden(&unit->unit) &&
                        !(unit->unit.states & (1u << SC2_UNIT_PAUSED)) && result.registered &&
                        !(state && (state->disabled || state->hidden));
    sc2TechAction_t const *catalog_action=NULL;
    bool const has_catalog_action=SC2_MapTechActionByAbilCmd(unit->unit.type,ability,command,
                                                              &catalog_action)==SC2_TECH_LOOKUP_FOUND &&
                                  catalog_action!=NULL;
    bool const is_toggle=SC2_AbilityToggleCommandSupported(unit,ability,command);
    if (is_toggle) T_EQ(result.enabled,basic_eligible && SC2_AbilityToggleCommandEnabled(unit,ability,command));
    else if (has_catalog_action) T_ASSERT(!result.enabled || (basic_eligible && result.supported));
    else {
        bool const expected=basic_eligible && result.supported;
        if (result.enabled!=expected) fprintf(stderr,"button eligibility mismatch unit=%s abilcmd=%s registered=%d supported=%d basic=%d catalog=%d toggle=%d\n",
            unit->unit.type,button->abilcmd,result.registered,result.supported,basic_eligible,has_catalog_action,is_toggle);
        T_EQ(result.enabled,expected);
    }
    sc2AbilityBehavior_t toggle_behavior={0};
    if (is_toggle) T_ASSERT(SC2_MapAbilityBehavior(ability,&toggle_behavior));
    int32_t toggle_before[8]={0};
    for (uint32_t i=0;is_toggle && i<toggle_behavior.behavior_count;i++)
        for (uint32_t j=0;j<unit->unit.behavior_n;j++) if (!strcmp(unit->unit.behaviors[j].link,toggle_behavior.behaviors[i]))
            toggle_before[i]=unit->unit.behaviors[j].count;

    unit->order.kind = SC2_ORDER_NONE;
    unit->order.target = 0;
    unit->move.moving = true;
    SC2_CancelCommand(client);
    client->client->pending_order = 0;
    uint8_t const queued_before=unit->production ? unit->production->count : 0;
    SC2_CommandButton(client, button->abilcmd);
    if (result.enabled) {
        bool immediate_stop = sc2_unit_action_is_stop(ability, command);
        uint32_t pending_producer=UINT32_MAX;
        sc2TechAction_t const *pending_action=SC2_PendingAction(client,&pending_producer);
        uint8_t const queued_after=unit->production ? unit->production->count : 0;
        bool queued=queued_after>queued_before;
        bool targeted=pending_action && pending_producer==unit->s.number;
        bool toggle_changed=false;
        if (is_toggle) {
            bool all_active=true,any_active=false;
            for (uint32_t i=0;i<toggle_behavior.behavior_count;i++) {
                int32_t count=0;
                for (uint32_t j=0;j<unit->unit.behavior_n;j++) if (!strcmp(unit->unit.behaviors[j].link,toggle_behavior.behaviors[i])) count=unit->unit.behaviors[j].count;
                all_active&=count>0; any_active|=count>0; toggle_changed|=count!=toggle_before[i];
            }
            toggle_changed=toggle_changed && ((!strcmp(command,"On") && all_active) || (!strcmp(command,"Off") && !any_active));
        }
        bool accepted=is_toggle ? toggle_changed : immediate_stop ? unit->order.kind==expected_kind && !unit->move.moving :
                      targeted || queued || (expected_kind!=SC2_ORDER_NONE && client->client->pending_order==expected_kind);
        T_ASSERT(accepted);
        result.issue = accepted ? "accepted" : "issue_mismatch";
        result.effect = !accepted ? "issue_mismatch" : is_toggle ? (!strcmp(command,"On") ? "toggle_enabled" : "toggle_disabled") :
                        immediate_stop ? "confirmed_stop" : queued ? "queued_effect_not_completed" : targeted ? "target_required" :
                        "order_accepted_effect_not_checked";
    } else {
        bool rejected = !SC2_PendingAction(client,NULL) &&
                        (!unit->production || unit->production->count==queued_before) &&
                        client->client->pending_order == 0 && unit->order.kind == SC2_ORDER_NONE;
        T_ASSERT(rejected);
        result.issue = !result.supported ? "rejected_unimplemented" :
                       !result.registered ? "rejected_missing_unit_ability" :
                       state && state->disabled ? "rejected_disabled" :
                       state && state->hidden ? "rejected_hidden" :
                       SC2_UnitHidden(&unit->unit) ? "rejected_not_selectable" : "rejected_unit_state";
        result.effect = "not_run";
    }
    return result;
}

static void sc2_unit_action_write_list(FILE *out, sc2UnitState_t const *unit, bool weapons) {
    uint32_t count = weapons ? unit->weapon_n : unit->abil_n;
    for (uint32_t i = 0; i < count; i++) {
        if (i) fputc(';', out);
        if (weapons) fputs(unit->weapons[i].link, out);
        else {
            fputs(unit->abils[i].link, out);
            if (unit->abils[i].disabled) fputs("[disabled]", out);
            if (unit->abils[i].hidden) fputs("[hidden]", out);
        }
    }
}

static void sc2_unit_action_write_buttons(FILE *out, edict_t *client, edict_t *unit,
                                          sc2UnitPresentation_t const *presentation,
                                          sc2UnitActionCounts_t *counts) {
    bool first = true;
    for (uint32_t i = 0; i < SC2_COMMAND_SLOTS; i++) {
        sc2CardButton_t const *button = &presentation->cards[i];
        if (!button->face[0]) continue;
        sc2UnitActionResult_t result = sc2_unit_action_check_button(client, unit, button);
        counts->buttons++;
        counts->registered += result.registered;
        counts->supported += result.supported;
        counts->enabled += result.enabled;
        counts->rejected += result.has_pair && !result.enabled;
        fprintf(out, "%s%s[%s]{%s|%s|%s|%s|%s}", first ? "" : ";", button->face,
                button->abilcmd, result.registered ? "registered" : result.has_pair ? "not_registered" : "n/a",
                result.supported ? "supported" : result.has_pair ? "rejected" : "n/a",
                result.enabled ? "enabled" : result.has_pair ? "rejected" : "n/a",
                result.issue, result.effect);
        first = false;
    }
}

static uint32_t sc2_unit_action_no_box_edicts(box2_t const *area, edict_t **list,
                                              uint32_t maxcount, bool (*pred)(edict_t const *)) {
    (void)area; (void)list; (void)maxcount; (void)pred;
    return 0;
}
static FILE *sc2_unit_action_effect_file(void) {
    static bool started;
    cstring_t path=getenv("SC2_UNIT_ACTION_EFFECT_PATH");
    T_ASSERT(path && *path);
    if (!path || !*path) return NULL;
    FILE *file=fopen(path,started ? "a" : "w");
    if (file) started=true;
    T_ASSERT(file!=NULL);
    return file;
}

typedef struct {
    struct game_export globals;
    struct game_import imports;
    edict_t *edicts;
    uint32_t edict_count;
    struct client_s client;
    sc2Level_t level;
    sc2PlayerState_t players[32];
    uint32_t test_time, test_count;
} sc2UnitActionFrameSaved_t;

static void sc2_unit_action_begin_frame_world(sc2UnitActionFrameSaved_t *saved, uint32_t edict_count) {
    saved->globals = globals; saved->imports = gi; saved->level = sc2_level;
    saved->edict_count=MAX(globals.num_edicts,edict_count);
    saved->edicts=calloc(saved->edict_count,sizeof(saved->edicts[0]));
    if (saved->edicts) memcpy(saved->edicts,sc2_edicts,saved->edict_count*sizeof(saved->edicts[0]));
    saved->client = sc2_clients[0];
    memcpy(saved->players, sc2_players, sizeof(saved->players));
    saved->test_time = sc2_test_time; saved->test_count = sc2_test_count;
    memset(&sc2_level, 0, sizeof(sc2_level));
    memset(sc2_edicts, 0, saved->edict_count*sizeof(saved->edicts[0]));
    memset(sc2_players, 0, sizeof(saved->players));
    globals.edicts = sc2_edicts; globals.max_clients = 0; globals.num_edicts = edict_count;
    globals.max_edicts = SC2_MAX_EDICTS;
    sc2_clients[0] = (struct client_s){0}; sc2_clients[0].ps.number = 1;
    sc2_edicts[0] = (edict_t){ .client = &sc2_clients[0] };
    gi.GetTime = sc2_test_clock; gi.Write = sc2_test_write; gi.unicast = sc2_test_unicast;
    gi.LinkEntity = sc2_test_link; gi.BoxEdicts = sc2_unit_action_no_box_edicts;
    sc2_test_time = 100; sc2_test_count = 0;
}

static void sc2_unit_action_end_frame_world(sc2UnitActionFrameSaved_t const *saved) {
    if (globals.num_edicts>saved->edict_count)
        memset(&sc2_edicts[saved->edict_count],0,(globals.num_edicts-saved->edict_count)*sizeof(sc2_edicts[0]));
    globals = saved->globals; gi = saved->imports; sc2_level = saved->level;
    if (saved->edicts) memcpy(sc2_edicts,saved->edicts,saved->edict_count*sizeof(saved->edicts[0]));
    free(saved->edicts);
    sc2_clients[0] = saved->client;
    memcpy(sc2_players, saved->players, sizeof(saved->players));
    sc2_test_time = saved->test_time; sc2_test_count = saved->test_count;
}

static bool sc2_unit_action_init_catalog_unit(edict_t *ent, cstring_t type, uint32_t number,
                                               uint32_t player, vec2_t point) {
    sc2MapObject_t object;
    if (!SC2_MapResolveUnit(type, &object)) return false;
    *ent = (edict_t){ .inuse = true, .selected = 1u << player,
                      .s = { .number = number, .player = player, .model = 1,
                             .origin = { point.x, point.y, 0 }, .scale = 1 } };
    SC2_UnitInit(ent, &object);
    ent->s.radius = SC2_ObjectRadius(&object);
    ent->collision = SC2_ObjectCollisionRadius(&object, ent->s.radius);
    ent->move.mobile = SC2_ObjectIsMobile(&object);
    ent->move.flying = !strcasecmp(object.mover, "Fly");
    ent->move.speed = ent->unit.speed;
    ent->move.height = object.move_height;
    return true;
}

TEST(sc2_unit_actions, retail_three_race_moves_advance_in_frame_scheduler) {
    static struct { cstring_t race, unit; } const cases[]={
        {"Terran","Marine"},{"Protoss","Zealot"},{"Zerg","Zergling"}
    };
    sc2UnitActionFrameSaved_t saved;
    FILE *effects=sc2_unit_action_effect_file();
    T_ASSERT(effects!=NULL);
    if (!effects) return;
    sc2_unit_action_begin_frame_world(&saved, 2);
    for (uint32_t i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        edict_t *unit = &sc2_edicts[1];
        T_ASSERT(sc2_unit_action_init_catalog_unit(unit, cases[i].unit, 1, 1, (vec2_t){10, 10}));
        T_STREQ(unit->unit.type, cases[i].unit);
        T_EQ(unit->s.number, 1u);
        T_ASSERT(unit->move.mobile);
        sc2OrderKind_t kind = SC2_ORDER_NONE;
        T_ASSERT(SC2_CommandEnabled(unit, "move,Move", &kind));
        T_EQ(kind, SC2_ORDER_MOVE);
        SC2_CommandButton(&sc2_edicts[0], "move,Move");
        bool const accepted=sc2_clients[0].pending_order==SC2_ORDER_MOVE;
        T_ASSERT(accepted);
        vec2_t const target = {16, 10};
        bool const pointed=SC2_CommandPoint(&sc2_edicts[0], &target);
        T_ASSERT(pointed);
        T_ASSERT(unit->move.moving);
        float const start = unit->s.origin2.x;
        SC2_RunFrame();
        bool const advanced=unit->s.origin2.x>start;
        T_ASSERT(advanced);
        fprintf(effects,"move\t%s\t%s\t%s\t%s\t%.3f\t%.3f\t%.3f\n",
                cases[i].race,cases[i].unit,accepted && pointed ? "accepted" : "rejected",
                advanced ? "frame_advanced" : "no_motion",start,unit->s.origin2.x,unit->unit.speed);
    }
    sc2_unit_action_end_frame_world(&saved);
    fclose(effects);
}

TEST(sc2_unit_actions, retail_three_race_weapons_damage_through_frame_scheduler) {
    static struct { cstring_t race, unit; } const cases[]={
        {"Terran","Marine"},{"Protoss","Zealot"},{"Zerg","Zergling"}
    };
    sc2UnitActionFrameSaved_t saved;
    FILE *effects=sc2_unit_action_effect_file();
    T_ASSERT(effects!=NULL);
    if (!effects) return;
    sc2_unit_action_begin_frame_world(&saved, 3);
    SC2_CombatReset();
    for (uint32_t i = 0; i < sizeof(cases)/sizeof(cases[0]); i++) {
        edict_t *attacker = &sc2_edicts[1], *target = &sc2_edicts[2];
        T_ASSERT(sc2_unit_action_init_catalog_unit(attacker, cases[i].unit, 1, 1, (vec2_t){10, 10}));
        T_ASSERT(sc2_unit_action_init_catalog_unit(target, "Marine", 2, 2, (vec2_t){10.05f, 10}));
        attacker->selected = 1u << 1;
        T_EQ(attacker->s.number, 1u); T_EQ(target->s.number, 2u);
        T_ASSERT(attacker->unit.weapon_n > 0);
        sc2WeaponPresentation_t weapon;
        bool const resolved=SC2_MapWeaponPresentation(attacker->unit.weapons[0].link, &weapon);
        sc2WeaponCombatView_t graph={0};
        bool const graph_resolved=SC2_MapWeaponCombat(attacker->unit.weapons[0].link,&graph);
        T_EQ(weapon.effect_count>0,resolved);
        T_ASSERT(weapon.effect[0]!=0);
        T_ASSERT(resolved && graph_resolved && graph.effect_count>0);
        T_ASSERT(weapon.damage>0);
        float const before = target->unit.vitals[0].value + target->unit.vitals[2].value;
        bool const accepted=SC2_CommandTarget(&sc2_edicts[0], 2);
        T_ASSERT(accepted);
        T_EQ(attacker->order.target, 2u);
        SC2_RunFrame();
        float after = target->unit.vitals[0].value + target->unit.vitals[2].value;
        T_ASSERT(after<before);
        fprintf(effects,"attack\t%s\t%s\t%s\t%s\t%s\t%s;range=%.3f;damage=%.3f\t%.3f\t%.3f\n",
                cases[i].race,cases[i].unit,attacker->unit.weapons[0].link,
                accepted ? "accepted" : "rejected",
                resolved ? "damage_effect_resolved" : "effect_unsupported",
                weapon.effect,weapon.range,weapon.damage,before,after);
    }
    sc2_unit_action_end_frame_world(&saved);
    fclose(effects);
}

TEST(sc2_unit_actions, zealot_persistent_blades_follow_authored_periods) {
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,3);
    SC2_CombatReset();
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,"Zealot",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Marine",2,2,(vec2_t){10.05f,10}));
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(attacker->unit.weapon_n>0);
    T_ASSERT(SC2_MapWeaponCombat(attacker->unit.weapons[0].link,&combat));
    bool found_persistent=false,found_periodic=false,found_zero=false,found_late=false;
    for (uint32_t i=0;i<combat.effect_count;i++) if (combat.effects[i].kind==SC2_COMBAT_PERSISTENT) {
        sc2CombatEffect_t const *persistent=&combat.effects[i];
        found_persistent=persistent->channeled && persistent->period_count==2;
        for (uint32_t j=0;j<persistent->link_count;j++) found_periodic|=persistent->links[j].role==SC2_COMBAT_LINK_PERIODIC;
        found_zero=persistent->periods_count>=2 && fabsf(persistent->periods[0]-0.0f)<0.001f;
        found_late=persistent->periods_count>=2 && fabsf(persistent->periods[1]-0.28f)<0.001f;
    }
    T_ASSERT(found_persistent && found_periodic && found_zero && found_late);
    float health=target->unit.vitals[0].value+target->unit.vitals[2].value;
    T_FEQ(health,45.0f,0.001f);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    SC2_RunFrame(); /* Fire the persistent effect. */
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,37.0f,0.001f);
    sc2_test_time=379; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,37.0f,0.001f);
    sc2_test_time=380; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,29.0f,0.001f);
    sc2_test_time=700; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,29.0f,0.001f);
    SC2_CombatReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_unit_actions, zealot_channel_stops_periodic_blade_damage) {
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,3);
    SC2_CombatReset();
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,"Zealot",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Marine",2,2,(vec2_t){10.05f,10}));
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,37.0f,0.001f);
    attacker->order.kind=SC2_ORDER_STOP;
    attacker->order.target=0;
    sc2_test_time=380; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,37.0f,0.001f);
    SC2_CombatReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_unit_actions, photon_cannon_missile_uses_real_travel_time_at_two_ranges) {
    static struct { cstring_t attacker,weapon,target; float distances[2]; } const cases[]={
        {"PhotonCannon","PhotonCannon","Wraith",{2.0f,6.0f}},
    };
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,3);
    SC2_CombatReset();
    for (uint32_t c=0;c<sizeof(cases)/sizeof(cases[0]);c++) for (uint32_t d=0;d<2;d++) {
        SC2_CombatReset();
        edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
        T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,cases[c].attacker,1,1,(vec2_t){10,10}));
        T_ASSERT(sc2_unit_action_init_catalog_unit(target,cases[c].target,2,2,(vec2_t){10+cases[c].distances[d],10}));
        sc2WeaponCombatView_t combat={0};
        uint32_t slot=attacker->unit.weapon_n;
        for (uint32_t i=0;i<attacker->unit.weapon_n;i++) if (!strcmp(attacker->unit.weapons[i].link,cases[c].weapon)) slot=i;
        T_ASSERT(slot<attacker->unit.weapon_n);
        if (slot>=attacker->unit.weapon_n) continue;
        for (uint32_t i=0;i<attacker->unit.weapon_n;i++) attacker->unit.weapons[i].disabled=i!=slot;
        bool const graph_resolved=SC2_MapWeaponCombat(cases[c].weapon,&combat);
        T_ASSERT(graph_resolved);
        if (!graph_resolved) continue;
        float speed=0.0f;
        for (uint32_t i=0;i<combat.effect_count;i++) if (combat.effects[i].kind==SC2_COMBAT_LAUNCH_MISSILE)
            speed=MAX(speed,combat.effects[i].speed);
        T_ASSERT(speed>0.0f);
        T_ASSERT(SC2_WeaponCanTarget(attacker,target,&combat));
        float const before=target->unit.vitals[0].value+target->unit.vitals[2].value;
        T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
        uint32_t const launched_at=sc2_test_time;
        SC2_RunFrame();
        T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,before,0.001f);
        uint32_t const travel=(uint32_t)(Vector2_distance(&attacker->s.origin2,&target->s.origin2)/speed*1000.0f);
        T_ASSERT(travel>1u);
        sc2_test_time=launched_at+travel-1u; SC2_RunFrame();
        T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,before,0.001f);
        sc2_test_time=launched_at+travel; SC2_RunFrame();
        T_ASSERT(target->unit.vitals[0].value+target->unit.vitals[2].value<before);
    }
    SC2_CombatReset();
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,"PhotonCannon",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Wraith",2,2,(vec2_t){12,10}));
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("PhotonCannon",&combat));
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    uint32_t const launched_at=sc2_test_time;
    SC2_RunFrame();
    float speed=0.0f;
    for (uint32_t i=0;i<combat.effect_count;i++) if (combat.effects[i].kind==SC2_COMBAT_LAUNCH_MISSILE)
        speed=MAX(speed,combat.effects[i].speed);
    uint32_t const travel=(uint32_t)(Vector2_distance(&attacker->s.origin2,&target->s.origin2)/speed*1000.0f);
    T_ASSERT(travel>1u);
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Wraith",2,2,(vec2_t){12,10})); /* Reuse slot while missile is in flight. */
    float const replacement_health=target->unit.vitals[0].value+target->unit.vitals[2].value;
    sc2_test_time=launched_at+travel; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,replacement_health,0.001f);
    SC2_CombatReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_unit_actions, thor_hammer_uses_two_authored_period_entries) {
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,3);
    SC2_CombatReset();
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,"Thor",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Marine",2,2,(vec2_t){10.05f,10}));
    target->unit.vitals[0].max_value=100.0f; target->unit.vitals[0].value=100.0f; SC2_UpdateUnit(target);
    sc2WeaponCombatView_t combat={0};
    uint32_t slot=attacker->unit.weapon_n;
    for (uint32_t i=0;i<attacker->unit.weapon_n;i++) if (!strcmp(attacker->unit.weapons[i].link,"ThorsHammer")) slot=i;
    T_ASSERT(slot<attacker->unit.weapon_n);
    if (slot>=attacker->unit.weapon_n) { sc2_unit_action_end_frame_world(&saved); return; }
    for (uint32_t i=0;i<attacker->unit.weapon_n;i++) attacker->unit.weapons[i].disabled=i!=slot;
    T_ASSERT(SC2_MapWeaponCombat("ThorsHammer",&combat));
    bool period_valid=false;
    for (uint32_t i=0;i<combat.effect_count;i++) if (combat.effects[i].kind==SC2_COMBAT_PERSISTENT &&
        combat.effects[i].period_count==2 && combat.effects[i].periods_count>=2 &&
        fabsf(combat.effects[i].periods[0])<0.001f && fabsf(combat.effects[i].periods[1]-0.375f)<0.001f)
        period_valid=true;
    T_ASSERT(period_valid);
    T_ASSERT(SC2_CommandTarget(&sc2_edicts[0],2));
    SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value,70.0f,0.001f);
    sc2_test_time=474; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value,70.0f,0.001f);
    sc2_test_time=475; SC2_RunFrame();
    T_FEQ(target->unit.vitals[0].value,40.0f,0.001f);
    SC2_CombatReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_unit_actions, siege_cannon_respects_authored_minimum_range) {
    sc2UnitActionFrameSaved_t saved;
    sc2_unit_action_begin_frame_world(&saved,3);
    SC2_CombatReset();
    edict_t *attacker=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,"SiegeTankSieged",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Marine",2,2,(vec2_t){11.2f,10}));
    sc2WeaponCombatView_t combat={0};
    T_ASSERT(SC2_MapWeaponCombat("CrucioShockCannon",&combat));
    T_FEQ(combat.weapon.minimum_range,2.0f,0.001f);
    float const before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    attacker->order.kind=SC2_ORDER_ATTACK;
    attacker->order.target=target->s.number;
    SC2_RunOrders(attacker);
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,before,0.001f);
    T_ASSERT(!attacker->move.moving);
    sc2_unit_action_end_frame_world(&saved);

    sc2_unit_action_begin_frame_world(&saved,3);
    SC2_CombatReset();
    attacker=&sc2_edicts[1]; target=&sc2_edicts[2];
    T_ASSERT(sc2_unit_action_init_catalog_unit(attacker,"SiegeTankSieged",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Marine",2,2,(vec2_t){12.5f+attacker->unit.radius+target->unit.radius,10}));
    attacker->order.kind=SC2_ORDER_ATTACK;
    attacker->order.target=target->s.number;
    SC2_RunOrders(attacker);
    T_ASSERT(target->unit.vitals[0].value+target->unit.vitals[2].value<
             target->unit.vitals[0].max_value+target->unit.vitals[2].max_value);
    SC2_CombatReset();
    sc2_unit_action_end_frame_world(&saved);
}

TEST(sc2_unit_actions, retail_worker_transport_command_gates_match_dispatch) {
    static struct { cstring_t action,race,unit,ability,command; } const cases[]={
        {"work","Terran","SCV","SCVHarvest","SCVHarvest,Gather"},
        {"repair","Terran","SCV","Repair","Repair,Execute"},
        {"work","Protoss","Probe","ProbeHarvest","ProbeHarvest,Gather"},
        {"work","Zerg","Drone","DroneHarvest","DroneHarvest,Gather"},
        {"transport","Protoss","WarpPrism","WarpPrismTransport","WarpPrismTransport,Load"},
        {"transport","Protoss","WarpPrism","WarpPrismTransport","WarpPrismTransport,UnloadAt"},
    };
    sc2UnitActionFrameSaved_t saved;
    FILE *effects=sc2_unit_action_effect_file();
    T_ASSERT(effects!=NULL);
    if (!effects) return;
    sc2_unit_action_begin_frame_world(&saved,2);
    T_ASSERT(SC2_EconomyCredit(1,10000.0f,10000.0f));
    T_ASSERT(SC2_EconomyChangeSupplyCap(1,200.0f));
    for (uint32_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        edict_t *unit=&sc2_edicts[1];
        T_ASSERT(sc2_unit_action_init_catalog_unit(unit,cases[i].unit,1,1,(vec2_t){10,10}));
        T_ASSERT(SC2_SelectedUnit(&sc2_edicts[0])==unit);
        sc2UnitAbil_t const *ability=sc2_unit_action_find_ability(&unit->unit,cases[i].ability);
        T_ASSERT(ability!=NULL);
        bool const supported=SC2_CommandSupported(unit,cases[i].ability,strchr(cases[i].command,',')+1);
        bool const enabled=SC2_CommandEnabled(unit,cases[i].command,NULL);
        bool const basic_eligible=ability && SC2_UnitAlive(&unit->unit) && !SC2_UnitHidden(&unit->unit) &&
            !(unit->unit.states&(1u<<SC2_UNIT_PAUSED)) && !ability->disabled && !ability->hidden && supported;
        T_ASSERT(!enabled || basic_eligible);
        SC2_CancelCommand(&sc2_edicts[0]);
        sc2_edicts[0].client->pending_order=0; unit->order.kind=SC2_ORDER_NONE;
        uint8_t const queued_before=unit->production ? unit->production->count : 0;
        SC2_CommandButton(&sc2_edicts[0],cases[i].command);
        uint32_t pending_producer=UINT32_MAX;
        sc2TechAction_t const *pending=SC2_PendingAction(&sc2_edicts[0],&pending_producer);
        bool const queued=unit->production && unit->production->count>queued_before;
        bool const targeted=pending && pending_producer==unit->s.number;
        bool const accepted=sc2_edicts[0].client->pending_order!=0 ||
            unit->order.kind!=SC2_ORDER_NONE || queued || targeted;
        T_EQ(accepted,enabled);
        cstring_t outcome=accepted ? "accepted" : supported ? "rejected_gate" : "rejected_unimplemented";
        fprintf(effects,"%s\t%s\t%s\t%s\t%s\tnot_run\n",cases[i].action,cases[i].race,cases[i].unit,
                cases[i].command,outcome);
    }
    sc2_unit_action_end_frame_world(&saved);
    fclose(effects);
}

TEST(sc2_unit_actions, retail_race_forms_and_zerg_burrow_update_production_state) {
    static struct { cstring_t race,source,form; } const cases[]={
        {"Terran","SiegeTank","SiegeTankSieged"},
        {"Protoss","WarpPrism","WarpPrismPhasing"},
        {"Zerg","Zergling","Baneling"},
    };
    sc2UnitActionFrameSaved_t saved;
    gameTestMedia_t const saved_media=game_test_media;
    FILE *effects=sc2_unit_action_effect_file();
    T_ASSERT(effects!=NULL);
    if (!effects) return;
    sc2_unit_action_begin_frame_world(&saved,2);
    game_test_media.ModelIndex=sc2_test_model_index;
    gi.LinkEntity=sc2_test_link; gi.UnlinkEntity=sc2_test_link;
    for (uint32_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        edict_t *unit=&sc2_edicts[1];
        sc2MapObject_t destination={0};
        T_ASSERT(sc2_unit_action_init_catalog_unit(unit,cases[i].source,1,1,(vec2_t){10,10}));
        T_ASSERT(SC2_MapResolveUnit(cases[i].form,&destination));
        T_ASSERT(destination.model[0]!=0);
        bool const applied=SC2_UnitTransformFrom(unit,&destination);
        T_ASSERT(applied);
        if (applied) T_STREQ(unit->unit.type,cases[i].form);
        fprintf(effects,"form\t%s\t%s\t%s\t%s\t%s\n",cases[i].race,cases[i].source,cases[i].form,
                applied ? "direct_transform_applied" : "transform_rejected",
                applied ? "catalog_state_updated;model_unverified" : "not_run");
    }
    edict_t *drone=&sc2_edicts[1];
    T_ASSERT(sc2_unit_action_init_catalog_unit(drone,"Drone",1,1,(vec2_t){10,10}));
    SC2_UnitBurrow(drone);
    bool const burrowed=SC2_UnitIsBurrowed(&drone->unit) && !SC2_UnitCanMove(1);
    T_ASSERT(burrowed);
    SC2_UnitUnburrow(drone);
    bool const unburrowed=!SC2_UnitIsBurrowed(&drone->unit) && SC2_UnitCanMove(1);
    T_ASSERT(unburrowed);
    fprintf(effects,"burrow\tZerg\tDrone\tUnitBurrow/UnitUnburrow\t%s\t%s\n",
            burrowed && unburrowed ? "state_applied" : "state_mismatch",
            burrowed && unburrowed ? "movement_suppressed_and_restored" : "unverified");
    sc2_unit_action_end_frame_world(&saved);
    game_test_media=saved_media;
    fclose(effects);
}

static bool sc2_unit_action_read_manifest_row(FILE *manifest, char *line, size_t line_size,
                                               uint32_t expected[3], sc2RetailRosterRow_t *row) {
    while (fgets(line, (int)line_size, manifest)) {
        if (line[0] == '#') {
            T_ASSERT(sscanf(line, "#counts|%u|%u|%u", &expected[0], &expected[1], &expected[2]) == 3);
            continue;
        }
        if (!sc2_retail_roster_parse_row(line, row)) {
            fprintf(stderr, "sc2_unit_actions: malformed roster row: %s", line);
            T_ASSERT(false);
            return false;
        }
        return true;
    }
    return false;
}

TEST(sc2_unit_actions, retail_roster_buttons_and_dispatch_status) {
    cstring_t manifest_path = getenv("SC2_RETAIL_ROSTER_MANIFEST");
    cstring_t matrix_path = getenv("SC2_UNIT_ACTION_MATRIX_PATH");
    T_ASSERT(manifest_path && matrix_path);
    if (!manifest_path || !matrix_path) return;
    FILE *manifest = fopen(manifest_path, "r");
    FILE *matrix = fopen(matrix_path, "w");
    T_ASSERT(manifest != NULL);
    T_ASSERT(matrix != NULL);
    if (!manifest || !matrix) {
        if (manifest) fclose(manifest);
        if (matrix) fclose(matrix);
        return;
    }

    fprintf(matrix, "# SC2 retail action inventory; catalog-only pass.\n"
                    "# Base-card buttons are listed. Nested submenu contents are not represented by the current runtime presentation API.\n"
                    "# Registration, command issue, and per-unit effect are independent columns.\n"
                    "race\tunit\tmodel_path\tmover\tmobile\tspeed\tweapons\tabilities\tbuttons\n");
    uint32_t expected[3] = {0}, seen[3] = {0}, resolved = 0;
    sc2UnitActionCounts_t counts = {0};
    char line[512];
    sc2RetailRosterRow_t row;
    while (sc2_unit_action_read_manifest_row(manifest, line, sizeof(line), expected, &row)) {
        sc2UnitActionSaved_t unit_saved = {0};
        sc2_unit_action_begin_world(&unit_saved, (uint32_t)row.race_index + 1);
        seen[row.race_index]++;
        sc2MapObject_t object;
        if (!SC2_MapResolveUnit(row.id, &object)) {
            fprintf(matrix, "%s\t%s\t\t\t\t\t\t\tRESOLVE_FAILED\n", row.race, row.id);
            T_ASSERT(false);
            sc2_unit_action_end_world(&unit_saved);
            continue;
        }
        resolved++;
        edict_t *unit = sc2_unit_action_prepare_unit(&object, (uint32_t)row.race_index + 1);
        sc2UnitPresentation_t presentation = {0};
        bool have_presentation = SC2_MapUnitPresentation(row.id, &presentation);
        T_ASSERT(have_presentation);
        if (!have_presentation) {
            fprintf(matrix, "%s\t%s\t%s\t%s\t%d\t%.6g\t\t\tPRESENTATION_FAILED\n",
                    row.race, row.id, object.model, object.mover, unit->move.mobile, unit->unit.speed);
            sc2_unit_action_end_world(&unit_saved);
            continue;
        }
        fprintf(matrix, "%s\t%s\t%s\t%s\t%d\t%.6g\t", row.race, row.id,
                object.model, object.mover, unit->move.mobile, unit->unit.speed);
        sc2_unit_action_write_list(matrix, &unit->unit, true);
        fputc('\t', matrix);
        sc2_unit_action_write_list(matrix, &unit->unit, false);
        fputc('\t', matrix);
        sc2_unit_action_write_buttons(matrix, &sc2_edicts[0], unit, &presentation, &counts);
        fputc('\n', matrix);
        counts.rows++;
        sc2_unit_action_end_world(&unit_saved);
    }
    fclose(manifest);
    fclose(matrix);
    T_EQ(seen[0], expected[0]);
    T_EQ(seen[1], expected[1]);
    T_EQ(seen[2], expected[2]);
    T_EQ(resolved, expected[0] + expected[1] + expected[2]);
    fprintf(stderr, "sc2_unit_actions: resolved=%u/%u buttons=%u registered-links=%u dispatcher-supported=%u gate-enabled=%u explicit-rejections=%u; effects not checked per unit\n",
            resolved, expected[0] + expected[1] + expected[2], counts.buttons,
            counts.registered, counts.supported, counts.enabled, counts.rejected);
}
