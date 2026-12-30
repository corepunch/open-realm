/* SC2 Galaxy host. Missing bindings raise protected script errors; see galaxy-native-coverage.json for legacy stubs. */

#include "galaxy_host.h"
#include "games/starcraft-2/game/hud/hud.h"
#include "games/starcraft-2/game/sc2_techtree.h"
#include "games/warcraft-3/jass/jass_api.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "galaxy_iteration.h"
#include "galaxy_datetime.h"
#include "galaxy_datatable.h"
extern handle_t jass_newhandle(jass_t *j,uint32_t size,cstring_t type);

/* -------------------------------------------------------------------------
 * ReadFile fallback for Galaxy script includes.
 * Tries VFS first, then <script_dir>/<filename>, then <filename> directly.
 * ------------------------------------------------------------------------- */
static char sc2_gdir[512] = "data/TRaynor01-galaxy";
static bool sc2_gmap_active;
static handle_t (*sc2_orig_readfile)(cstring_t, uint32_t *);
static handle_t (*sc2_memalloc)(long);
static void   (*sc2_memfree)(handle_t);
bool (*sc2_galaxy_storage_path)(cstring_t, string_t, uint32_t);
void galaxy_set_storage_path(bool (*path)(cstring_t, string_t, uint32_t)) { sc2_galaxy_storage_path = path; }

void galaxy_set_script_dir(cstring_t dir) {
    if (dir && *dir) { snprintf(sc2_gdir, sizeof(sc2_gdir), "%s", dir); sc2_gmap_active = true; }
    else sc2_gmap_active = false;
}

static handle_t sc2_galaxy_readfile(cstring_t filename, uint32_t *size) {
    char path[1024];
    FILE *f;
    long sz;
    string_t buf;

    if (sc2_orig_readfile) {
        handle_t h = sc2_orig_readfile(filename, size);
        if (h) return h;
    }
    snprintf(path, sizeof(path), "%s/%s", sc2_gdir, filename);
    f = fopen(path, "rb");
    if (!f) f = fopen(filename, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    buf = sc2_memalloc ? (string_t)sc2_memalloc((long)sz + 1) : (string_t)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz) {
        if (sc2_memfree) sc2_memfree(buf); else free(buf);
        return NULL;
    }
    buf[sz] = '\0';
    *size = (uint32_t)sz;
    return buf;
}

/* -------------------------------------------------------------------------
 * Callbacks into g_sc2.c — set during SC2_InitGalaxyHost()
 * ------------------------------------------------------------------------- */
void (*sc2_galaxy_on_camera)(float target_x, float target_y,
                             float yaw, float pitch,
                             float dist, float fov, float height_offset, float duration);
void (*sc2_galaxy_on_cinematic)(bool enable, float duration);
void (*sc2_galaxy_on_fade)(float alpha, float duration);
cstring_t (*sc2_galaxy_conversation_field)(cstring_t key, cstring_t field);
uint32_t (*sc2_galaxy_conversation_index_count)(cstring_t state_id);
cstring_t (*sc2_galaxy_conversation_index)(cstring_t state_id, uint32_t index);
float (*sc2_galaxy_sound_length)(cstring_t sound_id, int asset);
void (*sc2_galaxy_on_sound)(cstring_t sound_id, int asset);
void *(*sc2_galaxy_on_unit_create)(cstring_t model, int player,
                                   float x, float y, float angle);

bool (*sc2_galaxy_get_camera_by_id)(uint32_t map_id,
    float *tx, float *ty, float *tz,
    float *pitch, float *yaw, float *dist, float *fov, float *height_offset);
bool (*sc2_galaxy_get_point_by_id)(uint32_t map_id, float *x, float *y);
bool (*sc2_galaxy_world_height)(int32_t height_map, float x, float y, float *height);
bool (*sc2_galaxy_cliff_level)(float x, float y, int32_t *level);
char const *(*sc2_galaxy_get_unit_model)(cstring_t unit_type);
void (*sc2_galaxy_unit_set_position)(void *ent, float x, float y, float facing);
void (*sc2_galaxy_unit_move)(void *ent, float x, float y);
bool (*sc2_galaxy_unit_is_moving)(void *ent);
bool (*sc2_galaxy_unit_is_alive)(void *ent);
int (*sc2_galaxy_unit_owner)(void *ent);

sc2UnitState_t *(*sc2_galaxy_unit_state)(void *ent);
bool (*sc2_galaxy_unit_location)(void *ent, float *x, float *y, float *z, float *facing);
int32_t (*sc2_galaxy_unit_number)(void *ent);
void (*sc2_galaxy_unit_set_height)(void *ent, float world_z, float duration);
void (*sc2_galaxy_unit_set_scale)(void *ent, float scale);
void *(*sc2_galaxy_unit_from_id)(uint32_t map_id);
uint32_t (*sc2_galaxy_region_shape_count)(uint32_t id);
bool (*sc2_galaxy_region_shape)(uint32_t id,uint32_t index,float *x1,float *y1,float *x2,float *y2,uint8_t *kind,bool *positive);
void *(*sc2_galaxy_doodad_from_id)(uint32_t map_id);
bool (*sc2_galaxy_map_bounds)(float *x1,float *y1,float *x2,float *y2);
bool (*sc2_galaxy_region_id_by_name)(cstring_t name,uint32_t *id);
void (*sc2_galaxy_unit_changed)(void *ent);
void (*sc2_galaxy_unit_remove)(void *ent);
void (*sc2_galaxy_unit_set_owner)(void *ent, int player, bool change_color);
void (*sc2_galaxy_unit_select)(void *ent, int player, bool select);
bool (*sc2_galaxy_unit_is_selected)(void *ent, int player);
void (*sc2_galaxy_unit_team_color)(void *ent, int index);
bool (*sc2_galaxy_unit_is_flying)(void *ent);
float (*sc2_galaxy_unit_weapon_cooldown)(void *ent);
void (*sc2_galaxy_unit_set_weapon_cooldown)(void *ent, float seconds);
bool (*sc2_galaxy_unit_weapon_query)(void *ent,int index,int query,int argument,bool maximum,float *value);
bool (*sc2_galaxy_unit_harvest)(void *ent,int resource_kind,bool *harvesting,float *carried);
bool (*sc2_galaxy_weapon_exists)(cstring_t weapon_link);
bool (*sc2_galaxy_unit_threatens)(void *attacker,void *target,cstring_t alternate_type);
uint64_t (*sc2_galaxy_unit_filter_flags)(void *ent);
bool (*sc2_galaxy_unit_test_flag)(cstring_t type,int index);
bool (*sc2_galaxy_unit_test_attribute)(cstring_t type,int index);
bool (*sc2_galaxy_unit_type_exists)(cstring_t type);
uint32_t (*sc2_galaxy_tech_reverse_count)(bool upgrade,cstring_t id);
bool (*sc2_galaxy_tech_reverse_command)(bool upgrade,cstring_t id,uint32_t index,char *ability,size_t cap,int32_t *command);
cstring_t (*sc2_galaxy_map_name)(void);
bool (*sc2_galaxy_unit_transform)(void *ent, cstring_t newType);

void (*sc2_galaxy_on_actor_create)(unsigned actor_id, char const *model,
                                   unsigned unit_id, float x, float y);
void (*sc2_galaxy_on_actor_send)(unsigned actor_id, char const *msg);
void (*sc2_galaxy_on_actor_destroy)(unsigned actor_id);
sc2GalaxyUserDataApi_t sc2_galaxy_userdata;
static sc2GalaxyCampaignBankApi_t sc2_galaxy_campaign_banks;
void galaxy_set_campaign_bank_api(sc2GalaxyCampaignBankApi_t const *api) {
    sc2_galaxy_campaign_banks=api ? *api : (sc2GalaxyCampaignBankApi_t){0};
}

/* -------------------------------------------------------------------------
 * Domain modules — each brings its own state, helpers, and native functions.
 * ------------------------------------------------------------------------- */
#include "galaxy_collection.h"
#include "galaxy_bitmask.h"
#include "galaxy_string.h"
#include "galaxy_trigger.h"
#include "galaxy_gameclock.h"
#include "galaxy_player.h"
#include "galaxy_session.h"
#include "galaxy_point.h"
#include "galaxy_visibility.h"
#include "galaxy_catalog.h"
#include "galaxy_unit.h"
#include "galaxy_unit_catalog.h"
#include "galaxy_camera.h"
#include "galaxy_cinematic.h"
#include "galaxy_sound.h"
#include "galaxy_transmission.h"
#include "galaxy_ui.h"
#include "galaxy_game.h"
#include "galaxy_text.h"
#include "galaxy_texttag.h"
#include "galaxy_world.h"
#include "galaxy_dialog.h"
#include "galaxy_techtree.h"
#include "galaxy_actor.h"
#include "galaxy_bank.h"
#include "galaxy_campaign.h"
#include "galaxy_ui_challenge.h"
#include "galaxy_conversation.h"
#include "galaxy_userdata.h"
#include "galaxy_math.h"

static uint32_t sc2_event_value(jass_t *j, uint8_t expected, int which) {
    sc2evresp_t const *e = sc2_ev_now();
    bool selection = e && e->type == SC2_EV_BATTLE_SELECTION;
    int32_t n = !e || (e->type != expected && !selection) ? 0 : which == 1 ? e->ival : which == 2 ? e->ival2 : e->ival3;
    return jass_pushinteger(j, n);
}
static uint32_t sc2_EventBattleReportPanelMissionSelected(jass_t *j) { return sc2_event_value(j, SC2_EV_BATTLE_MISSION, 1); }
static uint32_t sc2_EventBattleReportPanelDifficultySelected(jass_t *j) { return sc2_event_value(j, SC2_EV_BATTLE_MISSION, 2); }
static uint32_t sc2_EventBattleReportPanelSceneSelected(jass_t *j) { return sc2_event_value(j, SC2_EV_BATTLE_SCENE, 3); }
static uint32_t sc2_EventVictoryPanelDifficultySelected(jass_t *j) { return sc2_event_value(j, SC2_EV_VICTORY_AGAIN, 1); }
static sc2evresp_t const *sc2_ping_now(void) { sc2evresp_t const *e = sc2_ev_now(); return e && e->type == SC2_EV_PING ? e : NULL; }
static uint32_t sc2_EventPingUnit(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return sc2_ev_h(j, e ? e->unit : 0, "unit"); }
static uint32_t sc2_EventPingUnitType(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return jass_pushstring(j, e ? e->text : ""); }
static uint32_t sc2_EventPingUnitControlPlayer(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return jass_pushinteger(j, e ? e->source_player : 0); }
static uint32_t sc2_EventPingUnitUpkeepPlayer(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return jass_pushinteger(j, e ? e->ival2 : 0); }
static uint32_t sc2_EventPingUnitPosition(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return jass_pushlighthandle(j, (handle_t)(uintptr_t)(e && e->unit ? sc2_point_new(j, (sc2GPoint_t){e->x,e->y,e->z,0}) : 0), "point"); }
static uint32_t sc2_EventPingPoint(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return jass_pushlighthandle(j, (handle_t)(uintptr_t)(e ? sc2_point_new(j, (sc2GPoint_t){e->point_x,e->point_y,0,0}) : 0), "point"); }
static uint32_t sc2_EventPingUnitIsUnderConstruction(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return jass_pushboolean(j, e && e->down); }
static uint32_t sc2_EventPingedMinimap(jass_t *j) { sc2evresp_t const *e = sc2_ping_now(); return jass_pushboolean(j, e && e->shift); }
static uint32_t sc2_EventPingOption(jass_t *j) { return sc2_event_value(j, SC2_EV_PING, 1); }

void galaxy_emit_event(jass_t *j, sc2GalaxyEventType_t type, sc2GalaxyEvent_t const *p) {
    if (!j || !p) return;
    static const uint8_t types[] = { SC2_EV_BATTLE_EXIT, SC2_EV_BATTLE_MISSION, SC2_EV_BATTLE_SCENE,
        SC2_EV_LOAD_DONE, SC2_EV_MERC_EXIT, SC2_EV_MERC_PURCHASE, SC2_EV_MERC_SELECT,
        SC2_EV_RESEARCH_EXIT, SC2_EV_RESEARCH_PURCHASE, SC2_EV_VICTORY_EXIT, SC2_EV_VICTORY_AGAIN,
        SC2_EV_PING, SC2_EV_UNIT_CHANGE_OWNER, SC2_EV_UNIT_BEHAVIOR, SC2_EV_UNIT_DAMAGE_ABSORBED,
        SC2_EV_UNIT_HEALED, SC2_EV_UNIT_ATTACKED2, SC2_EV_UNIT_STARTED_ATTACK2,
        SC2_EV_CAMERA_MOVE, SC2_EV_PLAYER_EFFECT, SC2_EV_TARGET_MODE, SC2_EV_MOUSE_MOVED,
        SC2_EV_COMMAND_ERROR, SC2_EV_ALERT, SC2_EV_BATTLE_SELECTION, SC2_EV_CONVERSATION_STATE,
        SC2_EV_CUTSCENE_BOOKMARK, SC2_EV_CUTSCENE_END, SC2_EV_MOVIE_STARTED, SC2_EV_MOVIE_FINISHED,
        SC2_EV_MOVIE_FUNCTION, SC2_EV_PLANET_LAUNCHED, SC2_EV_PLANET_SELECTED, SC2_EV_PLANET_CANCELED,
        SC2_EV_PLANET_REPLAY, SC2_EV_PLANET_BIRTH, SC2_EV_PLANET_DEATH };
    if ((unsigned)type >= sizeof(types) / sizeof(types[0])) return;
    sc2evresp_t e = { .type = types[type], .player = p->player };
    switch (type) {
    case SC2_GALAXY_EVENT_BATTLE_REPORT_PLAY_MISSION:
        e.ival = p->data.battle_report.mission; e.ival2 = p->data.battle_report.difficulty; break;
    case SC2_GALAXY_EVENT_BATTLE_REPORT_PLAY_SCENE:
        e.ival3 = p->data.battle_report.scene; break;
    case SC2_GALAXY_EVENT_MERCENARY_SELECTION_CHANGED: e.ival = p->data.mercenary_selection.mercenary_id; break;
    case SC2_GALAXY_EVENT_RESEARCH_PURCHASE: e.ival = p->data.research_selection.research_id; break;
    case SC2_GALAXY_EVENT_VICTORY_PLAY_MISSION_AGAIN: e.ival = p->data.victory.difficulty; break;
    case SC2_GALAXY_EVENT_PING:
        e.ival = p->data.ping.option; e.ival2 = p->data.ping.upkeep_player;
        e.source_player = p->data.ping.control_player; e.unit = p->data.ping.unit;
        e.x = p->data.ping.unit_x; e.y = p->data.ping.unit_y;
        e.point_x = p->data.ping.point_x; e.point_y = p->data.ping.point_y;
        e.down = p->data.ping.under_construction; e.shift = p->data.ping.minimap;
        snprintf(e.text, sizeof(e.text), "%s", p->data.ping.unit_type); break;
    case SC2_GALAXY_EVENT_TRIGGER_UNIT_CHANGE_OWNER:
        e.type = SC2_EV_UNIT_CHANGE_OWNER; e.unit = p->data.trigger.unit; e.player = p->data.trigger.player;
        e.owner_old = p->data.trigger.value; e.owner_new = p->data.trigger.value2; break;
    case SC2_GALAXY_EVENT_TRIGGER_UNIT_BEHAVIOR_CHANGE:
        e.type = SC2_EV_UNIT_BEHAVIOR; e.unit = p->data.trigger.unit; e.ival = p->data.trigger.value;
        snprintf(e.text, sizeof(e.text), "%s", p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_UNIT_DAMAGE_ABSORBED:
        e.type = SC2_EV_UNIT_DAMAGE_ABSORBED; e.unit = p->data.trigger.unit; e.amount = p->data.trigger.amount;
        snprintf(e.text, sizeof(e.text), "%s", p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_UNIT_HEALED:
        e.type = SC2_EV_UNIT_HEALED; e.unit = p->data.trigger.unit; e.ival = p->data.trigger.value;
        e.amount = p->data.trigger.amount; snprintf(e.text, sizeof(e.text), "%s", p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_UNIT_ATTACKED2:
    case SC2_GALAXY_EVENT_TRIGGER_UNIT_STARTED_ATTACK2:
        e.type = type == SC2_GALAXY_EVENT_TRIGGER_UNIT_ATTACKED2 ? SC2_EV_UNIT_ATTACKED2 : SC2_EV_UNIT_STARTED_ATTACK2;
        e.unit = p->data.trigger.unit; snprintf(e.text, sizeof(e.text), "%s", p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_CAMERA_MOVE:
        e.type = SC2_EV_CAMERA_MOVE; e.ival = p->data.trigger.value; break;
    case SC2_GALAXY_EVENT_TRIGGER_PLAYER_EFFECT_USED:
        e.type = SC2_EV_PLAYER_EFFECT; e.player = p->data.trigger.player;
        snprintf(e.text, sizeof(e.text), "%s", p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_TARGET_MODE_UPDATE:
        e.type = SC2_EV_TARGET_MODE; e.ival = p->data.trigger.value; e.abil = p->data.trigger.ability; break;
    case SC2_GALAXY_EVENT_TRIGGER_MOUSE_MOVED:
        e.type = SC2_EV_MOUSE_MOVED; e.player = p->data.trigger.player;
        e.ival = p->data.trigger.value; e.ival2 = p->data.trigger.value2;
        e.x = p->data.trigger.point_x; e.y = p->data.trigger.point_y; e.z = p->data.trigger.point_z; break;
    case SC2_GALAXY_EVENT_TRIGGER_COMMAND_ERROR:
        e.type = SC2_EV_COMMAND_ERROR; e.player = p->data.trigger.player; e.ival = p->data.trigger.value;
        e.abil = p->data.trigger.ability; break;
    case SC2_GALAXY_EVENT_TRIGGER_ALERT:
        e.type = SC2_EV_ALERT; e.player = p->data.trigger.player;
        snprintf(e.text, sizeof(e.text), "%s", p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_BATTLE_SELECTION:
        e.type=SC2_EV_BATTLE_SELECTION; e.ival=p->data.trigger.value; e.ival2=p->data.trigger.value2; e.ival3=p->data.trigger.ability; break;
    case SC2_GALAXY_EVENT_TRIGGER_CONVERSATION_STATE:
        e.type=SC2_EV_CONVERSATION_STATE; snprintf(e.text,sizeof(e.text),"%s",p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_CUTSCENE_BOOKMARK:
        e.type=SC2_EV_CUTSCENE_BOOKMARK; e.ival=p->data.trigger.value; snprintf(e.text,sizeof(e.text),"%s",p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_CUTSCENE_END: e.type=SC2_EV_CUTSCENE_END; e.ival=p->data.trigger.value; break;
    case SC2_GALAXY_EVENT_TRIGGER_MOVIE_STARTED: e.type=SC2_EV_MOVIE_STARTED; break;
    case SC2_GALAXY_EVENT_TRIGGER_MOVIE_FINISHED: e.type=SC2_EV_MOVIE_FINISHED; break;
    case SC2_GALAXY_EVENT_TRIGGER_MOVIE_FUNCTION:
        e.type=SC2_EV_MOVIE_FUNCTION; snprintf(e.text,sizeof(e.text),"%s",p->data.trigger.text); break;
    case SC2_GALAXY_EVENT_TRIGGER_PLANET_LAUNCHED: e.type=SC2_EV_PLANET_LAUNCHED; break;
    case SC2_GALAXY_EVENT_TRIGGER_PLANET_SELECTED:
        e.type=SC2_EV_PLANET_SELECTED; e.ival=p->data.trigger.value; e.ival2=p->data.trigger.value2; e.ival3=p->data.trigger.ability; break;
    case SC2_GALAXY_EVENT_TRIGGER_PLANET_CANCELED: e.type=SC2_EV_PLANET_CANCELED; break;
    case SC2_GALAXY_EVENT_TRIGGER_PLANET_REPLAY: e.type=SC2_EV_PLANET_REPLAY; break;
    case SC2_GALAXY_EVENT_TRIGGER_PLANET_BIRTH: e.type=SC2_EV_PLANET_BIRTH; break;
    case SC2_GALAXY_EVENT_TRIGGER_PLANET_DEATH: e.type=SC2_EV_PLANET_DEATH; break;
    default: break;
    }
    sc2_ev_emit(j, e);
}

/* -------------------------------------------------------------------------
 * VM lifecycle — resets all domain state and drives the JASS VM.
 * ------------------------------------------------------------------------- */
/* Defined in jdo.c — not part of the public JASS API; owned by this subsystem. */
void galaxy_loaded_reset(void);

static sc2GalaxyMapInitStatus_t sc2_mapinit_status;
static bool sc2_mapinit_dispatching;

void galaxy_reset(void) {
    memset(&sc2_mapinit_status, 0, sizeof(sc2_mapinit_status));
    sc2_mapinit_dispatching = false;
    sc2_text_tags_reset();
    sc2_sounds_reset();
    galaxy_datetime_reset();
    sc2_conversation_values_clear();
    sc2_banks_reset();
    sc2_campaign_reset();
    sc2_galaxy_cheats_reset();
    sc2_game_clock_reset();
    sc2_gmap_active = false;
    sc2_world_reset();
    sc2_objectives_reset();
    SC2_HUD_ResetCommandGates();
    SC2_HUD_DialogControlsReset();
    sc2_text_expressions_reset();
    sc2_galaxy_thread_data_reset();
    sc2_datatables_reset();
    sc2_collections_reset();
    memset(sc2_filters,0,sizeof(sc2_filters)); sc2_filter_n=1;
    memset(sc2_players,0,sizeof(sc2_players));
    for (uint32_t i=0;i<32;i++) sc2_players[i].color_index=-1;
    sc2_galaxy_session_reset();
    sc2_visibility_reset();
    memset(sc2_gunits,0,sizeof(sc2_gunits));
    memset(sc2_regions,0,sizeof(sc2_regions));
    memset(sc2_region_nodes,0,sizeof(sc2_region_nodes));
    sc2_region_n = sc2_region_node_n = 1;
    sc2_region_map_cache_n = 0; sc2_region_playable_handle = sc2_region_entire_handle = 0;
    sc2_last_unit_group = 0;

    for (uint32_t i = 0; i < sc2_trig_n; i++) {
        free((void *)sc2_trigs[i].func);  /* free strdup'd names */
        sc2_trigs[i].func = NULL;
    }
    memset(sc2_trigs, 0, sizeof(sc2_trigs));
    sc2_trig_n = 0;
    sc2_trig_next_id = 1;
    sc2_gunit_n = 0;
    sc2_unitref_reset();
    sc2_trigger_queue_reset();
    sc2_last_unit_handle = 0;
    sc2_gpoint_n = 1;
    sc2_gcam_n = 1;
    memset(sc2_gcargo,   0, sizeof(sc2_gcargo));
    memset(sc2_gcargo_n, 0, sizeof(sc2_gcargo_n));
    memset(sc2_gtransport, 0, sizeof(sc2_gtransport));
    sc2_last_cargo_handle = 0;
    memset(sc2_gabilcmds, 0, sizeof(sc2_gabilcmds));
    sc2_gabilcmd_n = 1;
    memset(sc2_gorders, 0, sizeof(sc2_gorders));
    sc2_gorder_n = 1;
    memset(sc2_uorders, 0, sizeof(sc2_uorders));
    memset(sc2_uorder_n, 0, sizeof(sc2_uorder_n));
    memset(sc2_gsounds, 0, sizeof(sc2_gsounds));
    sc2_gsound_n = 1;
    memset(sc2_gactors, 0, sizeof(sc2_gactors));
    sc2_gactor_n = 0;
    sc2_last_actor_handle = 0;
    sc2_scope_n = sc2_scope_last = 0;
    memset(sc2_evregs, 0, sizeof(sc2_evregs));
    sc2_timers_reset();
    memset(sc2_clock_ms, 0, sizeof(sc2_clock_ms));
    memset(sc2_ux, 0, sizeof(sc2_ux));
    memset(sc2_uy, 0, sizeof(sc2_uy));
    memset(sc2_uxy_set, 0, sizeof(sc2_uxy_set));
    sc2_evdepth = 0; sc2_trig_current = 0; sc2_ai_paused = false; sc2_timer_last = 0; sc2_ev_matched[0] = 0;
    memset(sc2_scopes, 0, sizeof(sc2_scopes));
    memset(sc2_unit_scope, 0, sizeof(sc2_unit_scope));

    galaxy_loaded_reset();
}

sc2GalaxyMapInitStatus_t galaxy_mapinit_status(void) {
    sc2GalaxyMapInitStatus_t status = sc2_mapinit_status;
    status.registered = 0;
    for (uint32_t i = 0; i < sc2_trig_n; i++)
        if (sc2_trigs[i].mapinit && sc2_trigs[i].func) status.registered++;
    return status;
}

void galaxy_mapinit_note_error(cstring_t trigger, cstring_t message) {
    if (!sc2_mapinit_dispatching || sc2_mapinit_status.first_error[0]) return;
    snprintf(sc2_mapinit_status.first_error, sizeof(sc2_mapinit_status.first_error),
             "%s: %s", trigger ? trigger : "MapInit", message ? message : "unknown runtime error");
}

void galaxy_fire_mapinit(jass_t *j) {
    sc2_mapinit_status.attempted = true;
    sc2_mapinit_status.fired = 0;
    sc2_mapinit_status.first_error[0] = '\0';
    sc2_mapinit_dispatching = true;
    fprintf(stderr, "galaxy_fire_mapinit: %u triggers registered, firing MapInit\n", sc2_trig_n);
    for (uint32_t i = 0; i < sc2_trig_n; i++) {
        if (sc2_trigs[i].mapinit && sc2_trigs[i].func) {
            fprintf(stderr, "  firing MapInit trigger: %s\n", sc2_trigs[i].func);
            int32_t before = sc2_trigs[i].exec_count;
            sc2_fire_trigger_func(j, &sc2_trigs[i], false, true);
            if (sc2_trigs[i].exec_count > before) sc2_mapinit_status.fired++;
        }
    }
    jass_runevents(j);
    if (jass_rterror_pending(j)) {
        galaxy_mapinit_note_error("MapInit", jass_rterror_message(j));
    }
    sc2_mapinit_dispatching = false;
}

jass_t *galaxy_open(handle_t (*readfile)(cstring_t, uint32_t *),
                   uint32_t  (*gettime)(void),
                   handle_t (*memalloc)(long),
                   void   (*memfree)(handle_t)) {
    char path[512];
    memset(&sc2_mapinit_status, 0, sizeof(sc2_mapinit_status));
    sc2_mapinit_dispatching = false;
    sc2_orig_readfile = readfile;
    sc2_memalloc      = memalloc;
    sc2_memfree       = memfree;
    jass_sethost(&(jassHost_t){
        .MemAlloc       = memalloc,
        .MemFree        = memfree,
        .GetTime        = gettime,
        .ReadFile       = sc2_galaxy_readfile,
        .galaxy_natives = galaxy_get_natives(),
    });
    jass_t *vm = jass_newstate();
    /* Load MapScript.galaxy only — it includes NativeLib/LibertyLib/CampaignLib
     * via its own `include` directives, each parsed exactly once.  Pre-loading
     * them separately causes each to be re-parsed 4–7 times via nested includes,
     * making initialization O(n^2) in the JASS VM's linked-list variable lookup. */
    strlcpy(path, sc2_gdir, sizeof(path));
    strlcat(path, "/MapScript.galaxy", sizeof(path));
    bool loaded = jass_dofile(vm, path);
    if (!loaded || jass_rterror_pending(vm)) {
        if (jass_rterror_pending(vm))
            fprintf(stderr, "galaxy_open: failed to parse MapScript.galaxy from %s: %s\n",
                    sc2_gdir, jass_rterror_message(vm));
        else
            fprintf(stderr, "galaxy_open: MapScript.galaxy is missing or unreadable in %s\n", sc2_gdir);
        jass_rterror_clear(vm);
        /* Script parsing only registers declarations. Preserve unit handles
         * populated by SC2_SpawnEntities before this optional script load. */
        jass_close(vm);
        return NULL;
    }
    return vm;
}

void galaxy_close(jass_t *vm) {
    if (vm) {
        for (uint32_t i = 0; i < jass_missingcount(vm); i++)
            fprintf(stderr, "galaxy: missing function: %s\n", jass_missingname(vm, i));
        jass_close(vm);
    }
    galaxy_reset();
}

void galaxy_start(jass_t *vm) {
    if (!vm) return;
    galaxy_datetime_capture_initial();
    if (jass_hasfunction(vm, "InitMap")) {
        fprintf(stderr, "galaxy_start: calling InitMap\n");
        jass_callbyname(vm, "InitMap", false);
        if (jass_rterror_pending(vm)) {
            fprintf(stderr, "galaxy_start: InitMap error: %s\n", jass_rterror_message(vm));
            return;
        }
        fprintf(stderr, "galaxy_start: done, %u triggers registered\n", sc2_trig_n);
        return;
    }
    /* Compatibility for scripts predating the authored InitMap entry point. */
    static cstring_t const libraries[]={"libNtve_InitVariables"};
    for (uint32_t i=0;i<sizeof(libraries)/sizeof(*libraries);i++) {
        if (!jass_hasfunction(vm,libraries[i])) continue; /* Maps may omit a library. */
        jass_callbyname(vm,libraries[i],false);
        if (jass_rterror_pending(vm)) {
            fprintf(stderr,"galaxy_start: %s error: %s\n",libraries[i],jass_rterror_message(vm));
            return;
        }
    }
    static cstring_t const entry[] = { "InitGlobals", "InitTriggers" };
    for (uint32_t i = 0; i < sizeof(entry) / sizeof(*entry); i++) {
        fprintf(stderr, "galaxy_start: calling %s\n", entry[i]);
        jass_callbyname(vm, entry[i], false);
        if (jass_rterror_pending(vm)) {
            fprintf(stderr, "galaxy_start: %s error: %s\n", entry[i], jass_rterror_message(vm));
            return;
        }
    }
    fprintf(stderr, "galaxy_start: done, %u triggers registered\n", sc2_trig_n);
}

void galaxy_tick(jass_t *vm) {
    uint32_t game_ms = sc2_game_clock_advance_ms();
    sc2_text_tags_tick();
    sc2_world_tick((float)game_ms / 1000.0f);
    sc2_ev_tick(vm, game_ms);
    sc2_run_unit_orders(vm);
    sc2_ev_spatial_tick(vm);
    sc2_trigger_queue_tick(vm);
    jass_runevents(vm);
    if (jass_rterror_pending(vm)) {
        fprintf(stderr, "galaxy: runtime error: %s\n", jass_rterror_message(vm));
        jass_rterror_clear(vm);
    }
}

/* -------------------------------------------------------------------------
 * Native table
 * ------------------------------------------------------------------------- */
static jassModule_t sc2_galaxy_natives[] = {
    { "UnitSetPropertyInt", sc2_UnitSetPropertyInt },
    { "UnitGetPropertyInt", sc2_UnitGetPropertyInt },
    { "UnitSetCustomValue", sc2_UnitSetCustomValue },
    { "UnitGetCustomValue", sc2_UnitGetCustomValue },
    { "PlayerGroupLoopCurrent", sc2_PlayerGroupLoopCurrent },
    { "PlayerModifyPropertyFixed", sc2_PlayerModifyPropertyFixed },
    { "PlayerGetPropertyInt", sc2_PlayerGetPropertyInt },
    { "PlayerGetPropertyFixed", sc2_PlayerGetPropertyFixed },
    { "PlayerSetDifficulty", sc2_PlayerSetDifficulty },
    { "PointSetHeight", sc2_PointSetHeight },
    { "PointSet", sc2_PointSet },
    { "PointsInRange", sc2_PointsInRange },
    { "RegionSetOffset", sc2_RegionSetOffset },
    { "OrderGetPlayer", sc2_OrderGetPlayer },
    { "OrderSetAbilityCommand", sc2_OrderSetAbilityCommand },
    { "OrderGetAbilityCommand", sc2_OrderGetAbilityCommand },
    { "OrderGetTargetType", sc2_OrderGetTargetType },
    { "OrderSetTargetPoint", sc2_OrderSetTargetPoint },
    { "OrderGetTargetPoint", sc2_OrderGetTargetPoint },
    { "OrderSetTargetUnit", sc2_OrderSetTargetUnit },
    { "OrderGetTargetUnit", sc2_OrderGetTargetUnit },
    { "OrderSetFlag", sc2_OrderSetFlag },
    { "OrderGetFlag", sc2_OrderGetFlag },
    { "OrderGetTargetPosition", sc2_OrderGetTargetPosition },

    { "ACos",                                sc2_ACos },
    { "ASin",                                sc2_ASin },
    { "ATan",                                sc2_ATan },
    { "ATan2",                               sc2_ATan2 },
    { "AbilityClass",                        sc2_AbilityClass },
    { "AbilityCommand",                      sc2_AbilityCommand },
    { "AbilityCommandGetAbility",            sc2_AbilityCommandGetAbility },
    { "AbilityCommandGetCommand",            sc2_AbilityCommandGetCommand },
    { "AbilityCommandGetAction",             sc2_AbilityCommandGetAction },
    { "AbsF",                                sc2_AbsF },
    { "AchievementAward",                    sc2_AchievementAward },
    { "AchievementErase",                    sc2_AchievementErase },
    { "AchievementPanelSetCategory",         sc2_AchievementPanelSetCategory },
    { "AchievementPanelSetVisible",          sc2_AchievementPanelSetVisible },
    { "AchievementPercentText",              sc2_AchievementPercentText },
    { "AchievementTermQuantitySet",          sc2_AchievementTermQuantitySet },
    { "AchievementsDisable",                 sc2_AchievementsDisable },
    { "ActorCreate",                         sc2_ActorCreate },
    { "ActorFrom",                           sc2_ActorFrom },
    { "ActorFromScope",                      sc2_ActorFromScope },
    { "ActorRegionCreate",                   sc2_ActorRegionCreate },
    { "ActorRegionSend",                     sc2_ActorRegionSend },
    { "ActorScopeFrom",                      sc2_ActorScopeFrom },
    { "ActorScopeFromActor",                 sc2_ActorScopeFromActor },
    { "ActorScopeKill",                      sc2_ActorScopeKill },
    { "ActorScopeFromUnit",                  sc2_ActorScopeFromUnit },
    { "ActorSend",                           sc2_ActorSend },
    { "AIDisableAllScouting",                sc2_AIDisableAllScouting },
    { "AITimePause",                         sc2_AITimePause },
    { "AITimeIsPaused",                      sc2_AITimeIsPaused },
    { "AIGetTime",                           sc2_AIGetTime },
    { "AngleBetweenPoints",                  sc2_AngleBetweenPoints },
    { "BitMaskAddBitMask", sc2_BitMaskAddBitMask },
    { "BitMaskAndBitMask", sc2_BitMaskAndBitMask },
    { "BitMaskCountOnBits", sc2_BitMaskCountOnBits },
    { "BitMaskFalseIndex", sc2_BitMaskFalseIndex },
    { "BitMaskInvert", sc2_BitMaskInvert },
    { "BitMaskIsEqual", sc2_BitMaskIsEqual },
    { "BitMaskLeftShift", sc2_BitMaskLeftShift },
    { "BitMaskMakeDefaultMask", sc2_BitMaskMakeDefaultMask },
    { "BitMaskOrBitMask", sc2_BitMaskOrBitMask },
    { "BitMaskReset", sc2_BitMaskReset },
    { "BitMaskRightShift", sc2_BitMaskRightShift },
    { "BitMaskSetIndex", sc2_BitMaskSetIndex },
    { "BitMaskTrueIndex", sc2_BitMaskTrueIndex },
    { "BitMaskXorBitMask", sc2_BitMaskXorBitMask },
    { "BankExists",                          sc2_BankExists },
    { "BankDeleteCampaignBanks",             sc2_BankDeleteCampaignBanks },
    { "BankLastCreated",                     sc2_BankLastCreated },
    { "BankLoad",                            sc2_BankLoad },
    { "BankName",                            sc2_BankName },
    { "BankOptionGet",                       sc2_BankOptionGet },
    { "BankOptionSet",                       sc2_BankOptionSet },
    { "BankPlayer",                          sc2_BankPlayer },
    { "BankReload",                          sc2_BankReload },
    { "BankWait",                            sc2_BankWait },
    { "BankSectionCount",                    sc2_BankSectionCount },
    { "BankSectionName",                     sc2_BankSectionName },
    { "BankKeyName",                         sc2_BankKeyName },
    { "BankKeyCount",                        sc2_BankKeyCount },
    { "BankValueIsType",                     sc2_BankValueIsType },
    { "BankValueGetAsFixed",                 sc2_BankValueGetAsFixed },
    { "BankValueGetAsPoint",                 sc2_BankValueGetAsPoint },
    { "BankValueSetFromFixed",               sc2_BankValueSetFromFixed },
    { "BankValueSetFromPoint",               sc2_BankValueSetFromPoint },
    { "BankKeyExists",                       sc2_BankKeyExists },
    { "BankKeyRemove",                       sc2_BankKeyRemove },
    { "BankRemove",                          sc2_BankRemove },
    { "BankSave",                            sc2_BankSave },
    { "BankSectionCreate",                   sc2_BankSectionCreate },
    { "BankSectionExists",                   sc2_BankSectionExists },
    { "BankSectionRemove",                   sc2_BankSectionRemove },
    { "BankValueGetAsFlag",                  sc2_BankValueGetAsFlag },
    { "BankValueGetAsInt",                   sc2_BankValueGetAsInt },
    { "BankValueGetAsString",                sc2_BankValueGetAsString },
    { "BankValueGetAsText",                  sc2_BankValueGetAsText },
    { "BankValueSetFromFlag",                sc2_BankValueSetFromFlag },
    { "BankValueSetFromInt",                 sc2_BankValueSetFromInt },
    { "BankValueSetFromString",              sc2_BankValueSetFromString },
    { "BankValueSetFromText",                sc2_BankValueSetFromText },
    { "CameraApplyInfo",                     sc2_CameraApplyInfo },
    { "CameraGetTarget",                     sc2_CameraGetTarget },
    { "CameraInfoDefault",                   sc2_CameraInfoDefault },
    { "CameraInfoFromId",                    sc2_CameraInfoFromId },
    { "CameraLockInput",                     sc2_CameraLockInput },
    { "CameraPan",                           sc2_CameraPan },
    { "CameraRestore",                       sc2_CameraRestore },
    { "CameraSave",                          sc2_CameraSave },
    { "CameraShakeStart",                    sc2_CameraShakeStart },
    { "CampaignMode",                        sc2_CampaignMode },
    { "StoryMode",                           sc2_StoryMode },
    { "CampaignProgressDeleteCampaignSave",  sc2_CampaignProgressDeleteCampaignSave },
    { "CampaignProgressEnableCampaignSaves", sc2_CampaignProgressEnableCampaignSaves },
    { "CampaignProgressEnableCampaignCompletedSaves", sc2_CampaignProgressEnableCampaignCompletedSaves },
    { "CampaignProgressSetCampaignFinished", sc2_CampaignProgressSetCampaignFinished },
    { "CampaignProgressSetImageFilePath",    sc2_CampaignProgressSetImageFilePath },
    { "CampaignProgressSetText",             sc2_CampaignProgressSetText },
    { "CampaignProgressSetTutorialFinished", sc2_CampaignProgressSetTutorialFinished },
    { "CatalogEntryClass",                   sc2_CatalogEntryClass },
    { "CatalogEntryCount",                   sc2_CatalogEntryCount },
    { "CatalogEntryGet",                     sc2_CatalogEntryGet },
    { "CatalogEntryIsDefault",               sc2_CatalogEntryIsDefault },
    { "CatalogEntryIsValid",                 sc2_CatalogEntryIsValid },
    { "CatalogEntryParent",                  sc2_CatalogEntryParent },
    { "CatalogEntryScope",                   sc2_CatalogEntryScope },
    { "CatalogFieldCount",                   sc2_CatalogFieldCount },
    { "CatalogFieldGet",                     sc2_CatalogFieldGet },
    { "CatalogFieldExists",                  sc2_CatalogFieldExists },
    { "CatalogFieldIsArray",                 sc2_CatalogFieldIsArray },
    { "CatalogFieldIsScope",                 sc2_CatalogFieldIsScope },
    { "CatalogFieldType",                    sc2_CatalogFieldType },
    { "CatalogFieldTypeCategory",            sc2_CatalogFieldTypeCategory },
    { "CatalogFieldValueCount",              sc2_CatalogFieldValueCount },
    { "CatalogFieldValueGet",                sc2_CatalogFieldValueGet },
    { "CatalogFieldValueGetAsInt",            sc2_CatalogFieldValueGetAsInt },
    { "CatalogFieldValueModify",             sc2_CatalogFieldValueModify },
    { "CatalogFieldValueSet",                sc2_CatalogFieldValueSet },
    { "CatalogReferenceCount",               sc2_CatalogReferenceCount },
    { "CatalogReferenceGet",                 sc2_CatalogReferenceGet },
    { "CatalogReferenceGetAsInt",            sc2_CatalogReferenceGetAsInt },
    { "CatalogReferenceModify",              sc2_CatalogReferenceModify },
    { "CatalogReferenceSet",                 sc2_CatalogReferenceSet },
    { "CatalogLinkReplace",                  sc2_CatalogLinkReplace },
    { "CatalogLinkReplacement",              sc2_CatalogLinkReplacement },
    { "CinematicDataRun",                    sc2_CinematicDataRun },
    { "CinematicDataStop",                   sc2_CinematicDataStop },
    { "CinematicFade",                       sc2_CinematicFade },
    { "CinematicMode",                       sc2_CinematicMode },
    { "CinematicOverlay",                    sc2_CinematicOverlay },
    { "Color255FromFixed", sc2_Color255FromFixed },
    { "ColorGetComponent", sc2_ColorGetComponent },
    { "Color",                               sc2_Color },
    { "ColorWithAlpha",                      sc2_ColorWithAlpha },
    { "ConversationDataResetNodeState",       sc2_ConversationDataResetNodeState },
    { "ConversationDataResetStateValues",    sc2_ConversationDataResetStateValues },
    { "ConversationDataChoiceGetPicked",      sc2_ConversationDataChoiceGetPicked },
    { "ConversationDataChoiceGetPickedCount", sc2_ConversationDataChoiceGetPickedCount },
    { "ConversationDataChoiceGetState",       sc2_ConversationDataChoiceGetState },
    { "ConversationDataChoiceSetPicked",      sc2_ConversationDataChoiceSetPicked },
    { "ConversationDataChoiceSetPickedCount", sc2_ConversationDataChoiceSetPickedCount },
    { "ConversationDataChoiceSetState",       sc2_ConversationDataChoiceSetState },
    { "ConversationDataLoadStateValues",     sc2_ConversationDataLoadStateValues },
    { "DateTimeIsAfter",                     sc2_DateTimeIsAfter },
    { "DateTimeIsBefore",                    sc2_DateTimeIsBefore },
    { "DateTimeToInt",                       sc2_DateTimeToInt },
    { "CurrentDateTimeGet",                  sc2_CurrentDateTimeGet },
    { "ConversationDataLoadStateValue",      sc2_ConversationDataLoadStateValue },
    { "ConversationDataLoadNodeState",        sc2_ConversationDataLoadNodeState },
    { "ConversationDataLineGetPickedCount",   sc2_ConversationDataLineGetPickedCount },
    { "ConversationDataLineSetPickedCount",   sc2_ConversationDataLineSetPickedCount },
    { "ConversationDataSaveNodeState",       sc2_ConversationDataSaveNodeState },
    { "ConversationDataSaveStateValues",     sc2_ConversationDataSaveStateValues },
    { "ConversationDataSaveStateValue",      sc2_ConversationDataSaveStateValue },
    { "ConversationDataStateFixedValue",     sc2_ConversationDataStateFixedValue },
    { "ConversationDataStateAbilCmd",        sc2_ConversationDataStateAbilCmd },
    { "ConversationDataStateAttachPoint",    sc2_ConversationDataStateAttachPoint },
    { "ConversationDataStateGetValue",       sc2_ConversationDataStateGetValue },
    { "ConversationDataStateImageEdge",      sc2_ConversationDataStateImageEdge },
    { "ConversationDataStateImagePath",     sc2_ConversationDataStateImagePath },
    { "ConversationDataStateIndex",          sc2_ConversationDataStateIndex },
    { "ConversationDataStateIndexCount",     sc2_ConversationDataStateIndexCount },
    { "ConversationDataStateName",           sc2_ConversationDataStateName },
    { "ConversationDataStateModel",          sc2_ConversationDataStateModel },
    { "ConversationDataStateMoviePath",      sc2_ConversationDataStateMoviePath },
    { "ConversationDataStateSetValue",       sc2_ConversationDataStateSetValue },
    { "ConversationDataStateText",           sc2_ConversationDataStateText },
    { "ConversationDataStateUpgrade",        sc2_ConversationDataStateUpgrade },
    { "Cos",                                 sc2_Cos },
    { "DataTableClear", sc2_DataTableClear },
    { "DataTableGetAIFilter", sc2_DataTableGetAIFilter },
    { "DataTableGetAbilCmd", sc2_DataTableGetAbilCmd },
    { "DataTableGetActor", sc2_DataTableGetActor },
    { "DataTableGetActorScope", sc2_DataTableGetActorScope },
    { "DataTableGetBank", sc2_DataTableGetBank },
    { "DataTableGetBool", sc2_DataTableGetBool },
    { "DataTableGetByte", sc2_DataTableGetByte },
    { "DataTableGetCameraInfo", sc2_DataTableGetCameraInfo },
    { "DataTableGetCinematic", sc2_DataTableGetCinematic },
    { "DataTableGetColor", sc2_DataTableGetColor },
    { "DataTableGetControl", sc2_DataTableGetControl },
    { "DataTableGetConversation", sc2_DataTableGetConversation },
    { "DataTableGetDialog", sc2_DataTableGetDialog },
    { "DataTableGetDoodad", sc2_DataTableGetDoodad },
    { "DataTableGetFixed", sc2_DataTableGetFixed },
    { "DataTableGetGenericHandle", sc2_DataTableGetGenericHandle },
    { "DataTableGetInt", sc2_DataTableGetInt },
    { "DataTableGetMarker", sc2_DataTableGetMarker },
    { "DataTableGetObjective", sc2_DataTableGetObjective },
    { "DataTableGetOrder", sc2_DataTableGetOrder },
    { "DataTableGetPing", sc2_DataTableGetPing },
    { "DataTableGetPlanet", sc2_DataTableGetPlanet },
    { "DataTableGetPlayerGroup", sc2_DataTableGetPlayerGroup },
    { "DataTableGetPoint", sc2_DataTableGetPoint },
    { "DataTableGetPortrait", sc2_DataTableGetPortrait },
    { "DataTableGetRegion", sc2_DataTableGetRegion },
    { "DataTableGetReply", sc2_DataTableGetReply },
    { "DataTableGetRevealer", sc2_DataTableGetRevealer },
    { "DataTableGetSound", sc2_DataTableGetSound },
    { "DataTableGetSoundLink", sc2_DataTableGetSoundLink },
    { "DataTableGetString", sc2_DataTableGetString },
    { "DataTableGetText", sc2_DataTableGetText },
    { "DataTableGetTimer", sc2_DataTableGetTimer },
    { "DataTableGetTransmission", sc2_DataTableGetTransmission },
    { "DataTableGetTransmissionSource", sc2_DataTableGetTransmissionSource },
    { "DataTableGetTrigger", sc2_DataTableGetTrigger },
    { "DataTableGetUnit", sc2_DataTableGetUnit },
    { "DataTableGetUnitFilter", sc2_DataTableGetUnitFilter },
    { "DataTableGetUnitGroup", sc2_DataTableGetUnitGroup },
    { "DataTableGetUnitRef", sc2_DataTableGetUnitRef },
    { "DataTableGetWave", sc2_DataTableGetWave },
    { "DataTableGetWaveInfo", sc2_DataTableGetWaveInfo },
    { "DataTableGetWaveTarget", sc2_DataTableGetWaveTarget },
    { "DataTableSetAIFilter", sc2_DataTableSetAIFilter },
    { "DataTableSetAbilCmd", sc2_DataTableSetAbilCmd },
    { "DataTableSetActor", sc2_DataTableSetActor },
    { "DataTableSetActorScope", sc2_DataTableSetActorScope },
    { "DataTableSetBank", sc2_DataTableSetBank },
    { "DataTableSetBool", sc2_DataTableSetBool },
    { "DataTableSetByte", sc2_DataTableSetByte },
    { "DataTableSetCameraInfo", sc2_DataTableSetCameraInfo },
    { "DataTableSetCinematic", sc2_DataTableSetCinematic },
    { "DataTableSetColor", sc2_DataTableSetColor },
    { "DataTableSetControl", sc2_DataTableSetControl },
    { "DataTableSetConversation", sc2_DataTableSetConversation },
    { "DataTableSetDialog", sc2_DataTableSetDialog },
    { "DataTableSetDoodad", sc2_DataTableSetDoodad },
    { "DataTableSetFixed", sc2_DataTableSetFixed },
    { "DataTableSetGenericHandle", sc2_DataTableSetGenericHandle },
    { "DataTableSetInt", sc2_DataTableSetInt },
    { "DataTableSetMarker", sc2_DataTableSetMarker },
    { "DataTableSetObjective", sc2_DataTableSetObjective },
    { "DataTableSetOrder", sc2_DataTableSetOrder },
    { "DataTableSetPing", sc2_DataTableSetPing },
    { "DataTableSetPlanet", sc2_DataTableSetPlanet },
    { "DataTableSetPlayerGroup", sc2_DataTableSetPlayerGroup },
    { "DataTableSetPoint", sc2_DataTableSetPoint },
    { "DataTableSetPortrait", sc2_DataTableSetPortrait },
    { "DataTableSetRegion", sc2_DataTableSetRegion },
    { "DataTableSetReply", sc2_DataTableSetReply },
    { "DataTableSetRevealer", sc2_DataTableSetRevealer },
    { "DataTableSetSound", sc2_DataTableSetSound },
    { "DataTableSetSoundLink", sc2_DataTableSetSoundLink },
    { "DataTableSetString", sc2_DataTableSetString },
    { "DataTableSetText", sc2_DataTableSetText },
    { "DataTableSetTimer", sc2_DataTableSetTimer },
    { "DataTableSetTransmission", sc2_DataTableSetTransmission },
    { "DataTableSetTransmissionSource", sc2_DataTableSetTransmissionSource },
    { "DataTableSetTrigger", sc2_DataTableSetTrigger },
    { "DataTableSetUnit", sc2_DataTableSetUnit },
    { "DataTableSetUnitFilter", sc2_DataTableSetUnitFilter },
    { "DataTableSetUnitGroup", sc2_DataTableSetUnitGroup },
    { "DataTableSetUnitRef", sc2_DataTableSetUnitRef },
    { "DataTableSetWave", sc2_DataTableSetWave },
    { "DataTableSetWaveInfo", sc2_DataTableSetWaveInfo },
    { "DataTableSetWaveTarget", sc2_DataTableSetWaveTarget },
    { "DataTableValueCount", sc2_DataTableValueCount },
    { "DataTableValueExists", sc2_DataTableValueExists },
    { "DataTableValueName", sc2_DataTableValueName },
    { "DataTableValueRemove", sc2_DataTableValueRemove },
    { "DataTableValueType", sc2_DataTableValueType },
    { "DialogControlHookupStandard",         sc2_DialogControlHookupStandard },
    { "DialogCreate",                        sc2_DialogCreate },
    { "DialogLastCreated",                   sc2_DialogLastCreated },
    { "DialogDestroy",                       sc2_DialogDestroy },
    { "DialogDestroyAll",                    sc2_DialogDestroyAll },
    { "DialogSetPosition",                   sc2_DialogSetPosition },
    { "DialogSetPositionRelative",           sc2_DialogSetPositionRelative },
    { "DialogSetTitle",                       sc2_DialogSetTitle },
    { "DialogGetOffsetX",                     sc2_DialogGetOffsetX },
    { "DialogGetOffsetY",                     sc2_DialogGetOffsetY },
    { "DialogSetSize",                       sc2_DialogSetSize },
    { "DialogSetTransparency",              sc2_DialogSetTransparency },
    { "DialogGetWidth",                      sc2_DialogGetWidth },
    { "DialogGetHeight",                     sc2_DialogGetHeight },
    { "DialogIsVisible",                     sc2_DialogIsVisible },
    { "DialogSetVisible",                    sc2_DialogSetVisible },
    { "DialogSetImage",                      sc2_DialogSetImage },
    { "DialogSetImageVisible",               sc2_DialogSetImageVisible },
    { "DialogControlCreate",                 sc2_DialogControlCreate },
    { "DialogControlCreateInPanel",           sc2_DialogControlCreateInPanel },
    { "DialogControlCreateFromTemplate",      sc2_DialogControlCreateFromTemplate },
    { "DialogControlCreateInPanelFromTemplate", sc2_DialogControlCreateInPanelFromTemplate },
    { "DialogControlHookup",                  sc2_DialogControlHookup },
    { "DialogControlAddItem",                sc2_DialogControlAddItem },
    { "DialogControlRemoveItem",             sc2_DialogControlRemoveItem },
    { "DialogControlRemoveAllItems",         sc2_DialogControlRemoveAllItems },
    { "DialogControlSelectItem",             sc2_DialogControlSelectItem },
    { "DialogControlClearSelectedItem",      sc2_DialogControlClearSelectedItem },
    { "DialogControlGetItemCount",           sc2_DialogControlGetItemCount },
    { "DialogControlGetSelectedItem",        sc2_DialogControlGetSelectedItem },
    { "DialogControlGetPropertyAsInt",       sc2_DialogControlGetPropertyAsInt },
    { "DialogControlGetPropertyAsText",      sc2_DialogControlGetPropertyAsText },
    { "DialogControlGetPropertyAsString",    sc2_DialogControlGetPropertyAsString },
    { "DialogControlGetPropertyAsColor",     sc2_DialogControlGetPropertyAsColor },
    { "DialogControlGetPropertyAsBool",      sc2_DialogControlGetPropertyAsBool },
    { "DialogControlDestroy",                sc2_DialogControlDestroy },
    { "DialogControlDestroyAll",             sc2_DialogControlDestroyAll },
    { "DialogControlGetType",                sc2_DialogControlGetType },
    { "DialogControlSetSize",                sc2_DialogControlSetSize },
    { "DialogControlGetDialog",              sc2_DialogControlGetDialog },
    { "DialogControlGetWidth",               sc2_DialogControlGetWidth },
    { "DialogControlGetHeight",              sc2_DialogControlGetHeight },
    { "DialogControlIsVisible",              sc2_DialogControlIsVisible },
    { "DialogControlIsEnabled",              sc2_DialogControlIsEnabled },
    { "DialogControlSetEnabled",              sc2_DialogControlSetEnabled },
    { "DialogControlLastCreated",             sc2_DialogControlLastCreated },
    { "DialogControlSetPosition",             sc2_DialogControlSetPosition },
    { "DialogControlSetPositionRelative",      sc2_DialogControlSetPositionRelative },
    { "DialogControlSetPropertyAsText",      sc2_DialogControlSetPropertyAsText },
    { "DialogControlSetPropertyAsString",    sc2_DialogControlSetPropertyAsString },
    { "DialogControlSetPropertyAsInt",       sc2_DialogControlSetPropertyAsInt },
    { "DialogControlSetPropertyAsFixed",     sc2_DialogControlSetPropertyAsFixed },
    { "DialogControlGetPropertyAsFixed",     sc2_DialogControlGetPropertyAsFixed },
    { "DialogControlFadeTransparency",        sc2_DialogControlFadeTransparency },
    { "DialogControlSetPropertyAsBool",      sc2_DialogControlSetPropertyAsBool },
    { "DialogControlSetPropertyAsColor",     sc2_DialogControlSetPropertyAsColor },
    { "DialogControlSetVisible",             sc2_DialogControlSetVisible },
    { "UISetChallengeHighScore",             sc2_UISetChallengeHighScore },
    { "UIGetChallengeHighScore",              sc2_UIGetChallengeHighScore },
    { "UISetChallengeMode",                   sc2_UISetChallengeMode },
    { "UISetChallengeScoreText",              sc2_UISetChallengeScoreText },
    { "DifficultyEnabled",                   sc2_DifficultyEnabled },
    { "DifficultyName",                      sc2_DifficultyName },
    { "DifficultyNameCampaign",              sc2_DifficultyNameCampaign },
    { "DistanceBetweenPoints",               sc2_DistanceBetweenPoints },
    { "EventButtonPressed",                  sc2_EventButtonPressed },
    { "EventBattleReportPanelMissionSelected", sc2_EventBattleReportPanelMissionSelected },
    { "EventBattleReportPanelDifficultySelected", sc2_EventBattleReportPanelDifficultySelected },
    { "EventBattleReportPanelSceneSelected", sc2_EventBattleReportPanelSceneSelected },
    { "EventChatMessage",                    sc2_EventChatMessage },
    { "EventCheatUsed",                      sc2_EventCheatUsed },
    { "EventCustomDialogResult",             sc2_EventCustomDialogResult },
    { "EventDialogControl",                  sc2_EventDialogControl },
    { "EventDialogControlEventType",         sc2_EventDialogControlEventType },
    { "EventGameMenuItemSelected",           sc2_EventGameMenuItemSelected },
    { "EventKeyAlt",                         sc2_EventKeyAlt },
    { "EventKeyControl",                     sc2_EventKeyControl },
    { "EventKeyPressed",                     sc2_EventKeyPressed },
    { "EventKeyShift",                       sc2_EventKeyShift },
    { "EventMouseClickedButton",             sc2_EventMouseClickedButton },
    { "EventMouseClickedPosXUI",             sc2_EventMouseClickedPosXUI },
    { "EventMouseClickedPosXWorld",          sc2_EventMouseClickedPosXWorld },
    { "EventMouseClickedPosYUI",             sc2_EventMouseClickedPosYUI },
    { "EventMouseClickedPosYWorld",          sc2_EventMouseClickedPosYWorld },
    { "EventMouseClickedPosZWorld",          sc2_EventMouseClickedPosZWorld },
    { "EventPlayer",                         sc2_EventPlayer },
    { "EventPlayerProperty",                 sc2_EventPlayerProperty },
    { "EventVictoryPanelDifficultySelected", sc2_EventVictoryPanelDifficultySelected },
    { "EventPingUnit",                        sc2_EventPingUnit },
    { "EventPingUnitType",                    sc2_EventPingUnitType },
    { "EventPingUnitControlPlayer",           sc2_EventPingUnitControlPlayer },
    { "EventPingUnitUpkeepPlayer",            sc2_EventPingUnitUpkeepPlayer },
    { "EventPingUnitPosition",                sc2_EventPingUnitPosition },
    { "EventPingUnitIsUnderConstruction",     sc2_EventPingUnitIsUnderConstruction },
    { "EventPingPoint",                       sc2_EventPingPoint },
    { "EventPingedMinimap",                   sc2_EventPingedMinimap },
    { "EventPingOption",                      sc2_EventPingOption },
    { "EventPurchaseMade",                   sc2_EventPurchaseMade },
    { "EventTimer",                          sc2_EventTimer },
    { "EventTrigger",                        sc2_EventTrigger },
    { "EventUnit",                           sc2_EventUnit },
    { "EventUnitAbility",                    sc2_EventUnitAbility },
    { "EventUnitAbilityStage",               sc2_EventUnitAbilityStage },
    { "EventUnitAttributePoints",            sc2_EventUnitAttributePoints },
    { "EventUnitBehavior",                   sc2_EventUnitBehavior },
    { "EventUnitCargo",                      sc2_EventUnitCargo },
    { "EventUnitCreatedAbil",                sc2_EventUnitCreatedAbil },
    { "EventUnitCreatedBehavior",            sc2_EventUnitCreatedBehavior },
    { "EventUnitCreatedUnit",                sc2_EventUnitCreatedUnit },
    { "EventUnitDamageAmount",               sc2_EventUnitDamageAmount },
    { "EventUnitDamageDeathCheck",           sc2_EventUnitDamageDeathCheck },
    { "EventUnitDamageEffect",               sc2_EventUnitDamageEffect },
    { "EventUnitDamageSourcePlayer",         sc2_EventUnitDamageSourcePlayer },
    { "EventUnitDamageSourcePoint",          sc2_EventUnitDamageSourcePoint },
    { "EventUnitDamageSourceUnit",           sc2_EventUnitDamageSourceUnit },
    { "EventUnitInventoryItem",              sc2_EventUnitInventoryItem },
    { "EventUnitInventoryItemContainer",     sc2_EventUnitInventoryItemContainer },
    { "EventUnitInventoryItemSlot",          sc2_EventUnitInventoryItemSlot },
    { "EventUnitInventoryItemTargetPoint",   sc2_EventUnitInventoryItemTargetPoint },
    { "EventUnitInventoryItemTargetUnit",    sc2_EventUnitInventoryItemTargetUnit },
    { "EventUnitOrder",                      sc2_EventUnitOrder },
    { "EventUnitPowerupUnit",                sc2_EventUnitPowerupUnit },
    { "EventUnitProgressObjectType",         sc2_EventUnitProgressObjectType },
    { "EventUnitProgressUnit",               sc2_EventUnitProgressUnit },
    { "EventUnitRegion",                     sc2_EventUnitRegion },
    { "EventUnitTarget",                     sc2_EventUnitTarget },
    { "EventUnitTargetPoint",                sc2_EventUnitTargetPoint },
    { "EventUnitTargetUnit",                 sc2_EventUnitTargetUnit },
    { "EventUnitXPDelta",                    sc2_EventUnitXPDelta },
    { "FixedToText",                         sc2_FixedToText },
    { "GetDateTimeDay",                      sc2_GetDateTimeDay },
    { "GetDateTimeHour",                     sc2_GetDateTimeHour },
    { "GetDateTimeMinute",                   sc2_GetDateTimeMinute },
    { "GetDateTimeMonth",                    sc2_GetDateTimeMonth },
    { "GetDateTimeSecond",                   sc2_GetDateTimeSecond },
    { "GetDateTimeWeekday",                  sc2_GetDateTimeWeekday },
    { "GetDateTimeYear",                     sc2_GetDateTimeYear },
    { "FixedToInt",                          sc2_FixedToInt },
    { "FixedToString",                       sc2_FixedToString },
    { "FormatNumber",                        sc2_FormatNumber },
    { "GameCheatAllow",                      sc2_GameCheatAllow },
    { "GameCheatIsAllowed",                  sc2_GameCheatIsAllowed },
    { "GameCheatsEnabled",                   sc2_GameCheatsEnabled },
    { "GameGetSpeed",                        sc2_GameGetSpeed },
    { "GameGetSpeedValue",                   sc2_GameGetSpeedValue },
    { "GameGetSpeedValueMinimum",            sc2_GameGetSpeedValueMinimum },
    { "GameIsDebugOptionSet",                sc2_GameIsDebugOptionSet },
    { "GameIsExaminable",                    sc2_GameIsExaminable },
    { "GameIsOnline",                        sc2_GameIsOnline },
    { "GameIsTestMap",                       sc2_GameIsTestMap },
    { "GameIsTransitionMap",                 sc2_GameIsTransitionMap },
    { "GameTestConfigType",                  sc2_GameTestConfigType },
    { "GameDataIsFullyDownloaded",            sc2_GameDataIsFullyDownloaded },
    { "GameMapIsBlizzard",                   sc2_GameMapIsBlizzard },
    { "GamePauseAllCharges",                 sc2_GamePauseAllCharges },
    { "GameSetBackground",                   sc2_GameSetBackground },
    { "GameSetLighting",                     sc2_GameSetLighting },
    { "GameSetSeedLocked",                   sc2_GameSetSeedLocked },
    { "GameSetSpeedLocked",                  sc2_GameSetSpeedLocked },
    { "GameSetSpeedValue",                   sc2_GameSetSpeedValue },
    { "GameSetSpeedValueMinimum",            sc2_GameSetSpeedValueMinimum },
    { "GameSetGlobalTimeScale",              sc2_GameSetGlobalTimeScale },
    { "GameGetGlobalTimeScale",              sc2_GameGetGlobalTimeScale },
    { "GameSetSeed",                         sc2_GameSetSeed },
    { "GameIsSeedLocked",                    sc2_GameIsSeedLocked },
    { "GameIsSpeedLocked",                   sc2_GameIsSpeedLocked },
    { "FormatDuration",                      sc2_FormatDuration },
    { "GameMapName",                         sc2_GameMapName },
    { "GameMapPath",                         sc2_GameMapPath },
    { "GameTimeOfDayPause",                  sc2_GameTimeOfDayPause },
    { "GameTimeOfDaySet",                    sc2_GameTimeOfDaySet },
    { "GameTimeOfDayGet",                    sc2_GameTimeOfDayGet },
    { "GameTimeOfDayGetLength",              sc2_GameTimeOfDayGetLength },
    { "GameTimeOfDaySetLength",              sc2_GameTimeOfDaySetLength },
    { "GameTimeOfDayIsPaused",               sc2_GameTimeOfDayIsPaused },
    { "GameSetMissionTimePaused",            sc2_GameSetMissionTimePaused },
    { "GameIsMissionTimePaused",             sc2_GameIsMissionTimePaused },
    { "GameGetMissionTime",                  sc2_GameGetMissionTime },
    { "GameSetAbsoluteTimeRemaining",        sc2_GameSetAbsoluteTimeRemaining },
    { "GameGetAbsoluteTimeRemaining",        sc2_GameGetAbsoluteTimeRemaining },
    { "GameSetAbsoluteTimeRemainingPaused",  sc2_GameSetAbsoluteTimeRemainingPaused },
    { "GameGetAbsoluteTimeRemainingPaused",  sc2_GameGetAbsoluteTimeRemainingPaused },
    { "HelpPanelAddTip",                     sc2_HelpPanelAddTip },
    { "HelpPanelDisplayPage",                sc2_HelpPanelDisplayPage },
    { "HelpPanelAddTutorial",                sc2_HelpPanelAddTutorial },
    { "HelpPanelEnableTechTreeButton",       sc2_HelpPanelEnableTechTreeButton },
    { "HelpPanelShowTechTreeRace",           sc2_HelpPanelShowTechTreeRace },
    { "InitialDateTimeGet",                  sc2_InitialDateTimeGet },
    { "IntLoopBegin",                        sc2_IntLoopBegin },
    { "IntLoopDone",                         sc2_IntLoopDone },
    { "IntLoopEnd",                          sc2_IntLoopEnd },
    { "IntLoopStep",                         sc2_IntLoopStep },
    { "IntLoopCurrent",                      sc2_IntLoopCurrent },
    { "IntToDateTime",                       sc2_IntToDateTime },
    { "IntToFixed",                          sc2_IntToFixed },
    { "IntToString",                         sc2_IntToString },
    { "IntToText",                           sc2_IntToText },
    { "MaxF",                                sc2_MaxF },
    { "MaxI",                                sc2_MaxI },
    { "MinF",                                sc2_MinF },
    { "MinI",                                sc2_MinI },
    { "MinimapPing",                         sc2_MinimapPing },
    { "ModF",                                sc2_ModF },
    { "ModI",                                sc2_ModI },
    { "ObjectiveCreate",                     sc2_ObjectiveCreate },
    { "ObjectiveDestroy",                    sc2_ObjectiveDestroy },
    { "ObjectiveGetName",                    sc2_ObjectiveGetName },
    { "ObjectiveGetDescription",             sc2_ObjectiveGetDescription },
    { "ObjectiveCreate3",                    sc2_ObjectiveCreate3 },
    { "ObjectiveGetPrimary",                 sc2_ObjectiveGetPrimary },
    { "ObjectiveGetState",                   sc2_ObjectiveGetState },
    { "ObjectiveLastCreated",                sc2_ObjectiveLastCreated },
    { "ObjectiveSetName",                    sc2_ObjectiveSetName },
    { "ObjectiveSetState",                   sc2_ObjectiveSetState },
    { "Order",                               sc2_Order },
    { "OrderSetPlayer",                      sc2_OrderSetPlayer },
    { "OrderTargetingPoint",                 sc2_OrderTargetingPoint },
    { "OrderTargetingUnit",                  sc2_OrderTargetingUnit },
    { "UnitOrderIsValid",                    sc2_UnitOrderIsValid },
    { "PingCreate",                          sc2_PingCreate },
    { "PingDestroy",                         sc2_PingDestroy },
    { "PingLastCreated",                     sc2_PingLastCreated },
    { "PingSetScale",                        sc2_PingSetScale },
    { "PingSetTooltip",                      sc2_PingSetTooltip },
    { "PlayerAddChargeRegen",                sc2_PlayerAddChargeRegen },
    { "PlayerAddChargeUsed",                 sc2_PlayerAddChargeUsed },
    { "PlayerAddCooldown",                   sc2_PlayerAddCooldown },
    { "PlayerBeaconAlert",                   sc2_PlayerBeaconAlert },
    { "PlayerBeaconClearTarget",             sc2_PlayerBeaconClearTarget },
    { "PlayerBeaconGetTargetPoint",          sc2_PlayerBeaconGetTargetPoint },
    { "PlayerBeaconGetTargetUnit",           sc2_PlayerBeaconGetTargetUnit },
    { "PlayerBeaconIsAutoCast",              sc2_PlayerBeaconIsAutoCast },
    { "PlayerBeaconIsFromUser",              sc2_PlayerBeaconIsFromUser },
    { "PlayerBeaconIsSet",                   sc2_PlayerBeaconIsSet },
    { "PlayerBeaconSetAutoCast",             sc2_PlayerBeaconSetAutoCast },
    { "PlayerBeaconSetTargetPoint",          sc2_PlayerBeaconSetTargetPoint },
    { "PlayerBeaconSetTargetUnit",           sc2_PlayerBeaconSetTargetUnit },
    { "PlayerCreateEffectPoint",             sc2_PlayerCreateEffectPoint },
    { "PlayerCreateEffectUnit",              sc2_PlayerCreateEffectUnit },
    { "PlayerDifficulty",                    sc2_PlayerDifficulty },
    { "PlayerGetAlliance",                   sc2_PlayerGetAlliance },
    { "PlayerGetChargeRegen",                sc2_PlayerGetChargeRegen },
    { "PlayerGetChargeUsed",                 sc2_PlayerGetChargeUsed },
    { "PlayerGetCooldown",                   sc2_PlayerGetCooldown },
    { "PlayerGetColorIndex",                  sc2_PlayerGetColorIndex },
    { "PlayerGetState",                      sc2_PlayerGetState },
    { "PlayerGroupActive",                   sc2_PlayerGroupActive },
    { "PlayerGroupAdd",                      sc2_PlayerGroupAdd },
    { "PlayerGroupAll",                      sc2_PlayerGroupAll },
    { "PlayerGroupAlliance",                 sc2_PlayerGroupAlliance },
    { "PlayerGroupClear",                    sc2_PlayerGroupClear },
    { "PlayerGroupCopy",                     sc2_PlayerGroupCopy },
    { "PlayerGroupCount",                    sc2_PlayerGroupCount },
    { "PlayerGroupEmpty",                    sc2_PlayerGroupEmpty },
    { "PlayerGroupHasPlayer",                sc2_PlayerGroupHasPlayer },
    { "PlayerGroupLoopBegin",                sc2_PlayerGroupLoopBegin },
    { "PlayerGroupLoopDone",                 sc2_PlayerGroupLoopDone },
    { "PlayerGroupLoopEnd",                  sc2_PlayerGroupLoopEnd },
    { "PlayerGroupLoopStep",                 sc2_PlayerGroupLoopStep },
    { "PlayerGroupNextPlayer",               sc2_PlayerGroupNextPlayer },
    { "PlayerGroupPlayer",                   sc2_PlayerGroupPlayer },
    { "PlayerGroupRemove",                   sc2_PlayerGroupRemove },
    { "PlayerGroupSingle",                   sc2_PlayerGroupSingle },
    { "PlayerModifyPropertyInt",             sc2_PlayerModifyPropertyInt },
    { "PlayerPauseAllCharges",               sc2_PlayerPauseAllCharges },
    { "PlayerPauseAllCooldowns",             sc2_PlayerPauseAllCooldowns },
    { "PlayerScoreValueEnable",              sc2_PlayerScoreValueEnable },
    { "PlayerScoreValueEnableAll",           sc2_PlayerScoreValueEnableAll },
    { "PlayerScoreValueGetAsFixed",          sc2_PlayerScoreValueGetAsFixed },
    { "PlayerScoreValueGetAsInt",            sc2_PlayerScoreValueGetAsInt },
    { "PlayerScoreValueSetFromFixed",        sc2_PlayerScoreValueSetFromFixed },
    { "PlayerScoreValueSetFromInt",          sc2_PlayerScoreValueSetFromInt },
    { "PlayerSetAlliance",                   sc2_PlayerSetAlliance },
    { "PlayerSetColorIndex",                  sc2_PlayerSetColorIndex },
    { "PlayerSetState",                      sc2_PlayerSetState },
    { "PlayerStatus",                        sc2_PlayerStatus },
    { "PlayerType",                          sc2_PlayerType },
    { "PlayerValidateEffectPoint",           sc2_PlayerValidateEffectPoint },
    { "PlayerValidateEffectUnit",            sc2_PlayerValidateEffectUnit },
    { "Point",                               sc2_Point },
    { "PointFromId",                         sc2_PointFromId },
    { "DoodadFromId",                        sc2_DoodadFromId },
    { "PointInterpolate", sc2_PointInterpolate },
    { "PointGetFacing",                      sc2_PointGetFacing },
    { "PointGetHeight",                      sc2_PointGetHeight },
    { "PointGetX",                           sc2_PointGetX },
    { "PointGetY",                           sc2_PointGetY },
    { "PointPathingCliffLevel",              sc2_PointPathingCliffLevel },
    { "CliffLevel",                          sc2_CliffLevel },
    { "WorldHeight",                         sc2_WorldHeight },
    { "PointReflect",                        sc2_PointReflect },
    { "PointSetFacing",                      sc2_PointSetFacing },
    { "PointWithOffset",                     sc2_PointWithOffset },
    { "PointWithOffsetPolar",                sc2_PointWithOffsetPolar },
    { "Pow",                                 sc2_Pow },
    { "PreloadAsset",                        sc2_PreloadAsset },
    { "PreloadImage",                        sc2_PreloadImage },
    { "PreloadModel",                        sc2_PreloadModel },
    { "PreloadMovie",                        sc2_PreloadMovie },
    { "PreloadObject",                       sc2_PreloadObject },
    { "PreloadScene",                        sc2_PreloadScene },
    { "PreloadScript",                       sc2_PreloadScript },
    { "PreloadSound",                        sc2_PreloadSound },
    { "RandomFixed",                         sc2_RandomFixed },
    { "RandomInt",                           sc2_RandomInt },
    { "RegionAddCircle",                     sc2_RegionAddCircle },
    { "RegionAddRect",                       sc2_RegionAddRect },
    { "RegionAddRegion",                     sc2_RegionAddRegion },
    { "RegionAttachToUnit",                  sc2_RegionAttachToUnit },
    { "RegionCircle",                        sc2_RegionCircle },
    { "RegionContainsPoint",                 sc2_RegionContainsPoint },
    { "RegionEmpty",                         sc2_RegionEmpty },
    { "RegionEntireMap",                     sc2_RegionEntireMap },
    { "RegionFromId",                        sc2_RegionFromId },
    { "RegionFromName",                      sc2_RegionFromName },
    { "RegionGetAttachUnit",                 sc2_RegionGetAttachUnit },
    { "RegionGetBoundsMax",                  sc2_RegionGetBoundsMax },
    { "RegionGetBoundsMin",                  sc2_RegionGetBoundsMin },
    { "RegionGetCenter",                     sc2_RegionGetCenter },
    { "RegionGetOffset",                     sc2_RegionGetOffset },
    { "RegionPlayableMap",                   sc2_RegionPlayableMap },
    { "RegionPlayableMapSet",                sc2_RegionPlayableMapSet },
    { "RegionRandomPoint",                   sc2_RegionRandomPoint },
    { "RegionRect",                          sc2_RegionRect },
    { "RegionSetCenter",                     sc2_RegionSetCenter },
    { "Sin",                                 sc2_Sin },
    { "SoundLink",                           sc2_SoundLink },
    { "SoundLinkAsset",                      sc2_SoundLinkAsset },
    { "SoundLinkId",                         sc2_SoundLinkId },
    { "SoundLengthQuery",                    sc2_SoundLengthQuery },
    { "SoundLengthQueryWait",                sc2_SoundLengthQueryWait },
    { "SoundLengthSync",                     sc2_SoundLengthSync },
    { "SoundPlay",                           sc2_SoundPlay },
    { "SoundPlayAtPoint",                    sc2_SoundPlayAtPoint },
    { "SoundPlayOnUnit",                     sc2_SoundPlayOnUnit },
    { "SoundPlayScene",                      sc2_SoundPlayScene },
    { "SoundPlaySceneFile",                  sc2_SoundPlaySceneFile },
    { "SoundChannelSetVolume",               sc2_SoundChannelSetVolume },
    { "SoundStop",                           sc2_SoundStop },
    { "SoundWait",                           sc2_SoundWait },
    { "SoundtrackDefault",                   sc2_SoundtrackDefault },
    { "SoundtrackPause",                     sc2_SoundtrackPause },
    { "SoundtrackPlay",                      sc2_SoundtrackPlay },
    { "SquareRoot",                          sc2_SquareRoot },
    { "StringCase", sc2_StringCase },
    { "StringCompare", sc2_StringCompare },
    { "StringContains", sc2_StringContains },
    { "StringEqual", sc2_StringEqual },
    { "StringFind", sc2_StringFind },
    { "StringExternal",                      sc2_StringExternal },
    { "StringExternalAsset",                 sc2_StringExternalAsset },
    { "StringExternalHotkey",                sc2_StringExternalHotkey },
    { "StringReplace", sc2_StringReplace },
    { "StringLength",                        sc2_StringLength },
    { "TextExpressionSetToken",              sc2_TextExpressionSetToken },
    { "TextExpressionAssemble",              sc2_TextExpressionAssemble },
    { "StringReplaceWord",                   sc2_StringReplaceWord },
    { "StringSub",                           sc2_StringSub },
    { "StringToInt", sc2_StringToInt },
    { "StringToText",                        sc2_StringToText },
    { "StringToFixed",                       sc2_StringToFixed },
    { "StringWord",                          sc2_StringWord },
    { "Tan",                                 sc2_Tan },
    { "TechTreeAbilityAllow",                sc2_TechTreeAbilityAllow },
    { "TechTreeAbilityIsAllowed",            sc2_TechTreeAbilityIsAllowed },
    { "TechTreeBehaviorAllow",               sc2_TechTreeBehaviorAllow },
    { "TechTreeBehaviorCount",               sc2_TechTreeBehaviorCount },
    { "TechTreeBehaviorIsAllowed",            sc2_TechTreeBehaviorIsAllowed },
    { "TechTreeRequirementsEnable",            sc2_TechTreeRequirementsEnable },
    { "TechTreeRequirementsEnabled",           sc2_TechTreeRequirementsEnabled },
    { "TechTreeRestrictionsEnable",          sc2_TechTreeRestrictionsEnable },
    { "TechTreeRestrictionsEnabled",         sc2_TechTreeRestrictionsEnabled },
    { "TechTreeSpecificRequirementEnable",   sc2_TechTreeSpecificRequirementEnable },
    { "TechTreeSpecificRequirementEnabled",  sc2_TechTreeSpecificRequirementEnabled },
    { "TechTreeUnitAllow",                    sc2_TechTreeUnitAllow },
    { "TechTreeUnitCount",                    sc2_TechTreeUnitCount },
    { "TechTreeUnitIsAllowed",                sc2_TechTreeUnitIsAllowed },
    { "TechTreeUnitProducedAbilCmd",          sc2_TechTreeUnitProducedAbilCmd },
    { "TechTreeUnitProducedAbilCmdCount",     sc2_TechTreeUnitProducedAbilCmdCount },
    { "TechTreeUnitProducesUnit",             sc2_TechTreeUnitProducesUnit },
    { "TechTreeUnitProducesUnitCount",        sc2_TechTreeUnitProducesUnitCount },
    { "TechTreeUnitProducesUpgrade",          sc2_TechTreeUnitProducesUpgrade },
    { "TechTreeUnitProducesUpgradeCount",     sc2_TechTreeUnitProducesUpgradeCount },
    { "TechTreeUnitHelp",                    sc2_TechTreeUnitHelp },
    { "TechTreeUnitHelpDefault",             sc2_TechTreeUnitHelpDefault },
    { "TechTreeUpgradeAddLevel",             sc2_TechTreeUpgradeAddLevel },
    { "TechTreeUpgradeAllow",                sc2_TechTreeUpgradeAllow },
    { "TechTreeUpgradeCount",                sc2_TechTreeUpgradeCount },
    { "TechTreeUpgradeIsAllowed",            sc2_TechTreeUpgradeIsAllowed },
    { "TechTreeUpgradeProducedAbilCmd",       sc2_TechTreeUpgradeProducedAbilCmd },
    { "TechTreeUpgradeProducedAbilCmdCount",  sc2_TechTreeUpgradeProducedAbilCmdCount },
    { "TextCase",                            sc2_TextCase },
    { "TextReplaceWord",                     sc2_TextReplaceWord },
    { "TextTimeFormat",                      sc2_TextTimeFormat },
    { "TextWithColor",                       sc2_TextWithColor },
    { "TextTagAttachToUnit",                 sc2_TextTagAttachToUnit },
    { "TextTagCreate",                       sc2_TextTagCreate },
    { "TextTagDestroy",                      sc2_TextTagDestroy },
    { "TextTagLastCreated",                  sc2_TextTagLastCreated },
    { "TextTagPause",                        sc2_TextTagPause },
    { "TextTagSetAlignment",                 sc2_TextTagSetAlignment },
    { "TextTagSetBackgroundBorderSize",      sc2_TextTagSetBackgroundBorderSize },
    { "TextTagSetBackgroundImage",           sc2_TextTagSetBackgroundImage },
    { "TextTagSetBackgroundOffset",          sc2_TextTagSetBackgroundOffset },
    { "TextTagSetColor",                     sc2_TextTagSetColor },
    { "TextTagSetEdgeImage",                 sc2_TextTagSetEdgeImage },
    { "TextTagSetFadedTransparency",         sc2_TextTagSetFadedTransparency },
    { "TextTagSetFontSize",                  sc2_TextTagSetFontSize },
    { "TextTagSetGravity",                   sc2_TextTagSetGravity },
    { "TextTagSetMaxSize",                   sc2_TextTagSetMaxSize },
    { "TextTagSetPosition",                  sc2_TextTagSetPosition },
    { "TextTagSetText",                      sc2_TextTagSetText },
    { "TextTagSetTextAlignment",             sc2_TextTagSetTextAlignment },
    { "TextTagSetTextShadow",                sc2_TextTagSetTextShadow },
    { "TextTagSetTime",                      sc2_TextTagSetTime },
    { "TextTagSetVelocity",                  sc2_TextTagSetVelocity },
    { "TextTagShow",                         sc2_TextTagShow },
    { "TextTagShowBackground",               sc2_TextTagShowBackground },
    { "TextTagVisible",                      sc2_TextTagVisible },
    { "TimerCreate",                         sc2_TimerCreate },
    { "TimerGetDuration",                    sc2_TimerGetDuration },
    { "TimerGetElapsed",                     sc2_TimerGetElapsed },
    { "TimerGetRemaining",                   sc2_TimerGetRemaining },
    { "TimerIsPaused",                       sc2_TimerIsPaused },
    { "TimerLastStarted",                    sc2_TimerLastStarted },
    { "TimerPause",                          sc2_TimerPause },
    { "TimerRestart",                        sc2_TimerRestart },
    { "TimerStart",                          sc2_TimerStart },
    { "TransmissionClear",                   sc2_TransmissionClear },
    { "TransmissionClearAll",                sc2_TransmissionClearAll },
    { "TransmissionLastSent",                sc2_TransmissionLastSent },
    { "TransmissionSend",                    sc2_TransmissionSend },
    { "TransmissionSource",                  sc2_TransmissionSource },
    { "TransmissionSourceFromModel",         sc2_TransmissionSourceFromModel },
    { "TransmissionSetOption",               sc2_TransmissionSetOption },
    { "TransmissionSourceFromUnit",          sc2_TransmissionSourceFromUnit },
    { "TransmissionWait",                    sc2_TransmissionWait },
    { "TriggerAddEventAbortMission",         sc2_TriggerAddEventAbortMission },
    { "TriggerAddEventBattleReportPanelExit", sc2_TriggerAddEventBattleReportPanelExit },
    { "TriggerAddEventBattleReportPanelSelectionChanged", sc2_TriggerAddEventBattleReportPanelSelectionChanged },
    { "TriggerAddEventBattleReportPanelPlayMission", sc2_TriggerAddEventBattleReportPanelPlayMission },
    { "TriggerAddEventBattleReportPanelPlayScene", sc2_TriggerAddEventBattleReportPanelPlayScene },
    { "TriggerAddEventButtonPressed",        sc2_TriggerAddEventButtonPressed },
    { "TriggerAddEventTriggerSkipped",        sc2_TriggerAddEventTriggerSkipped },
    { "TriggerAddEventCameraMove",            sc2_TriggerAddEventCameraMove },
    { "TriggerAddEventCommandError",          sc2_TriggerAddEventCommandError },
    { "TriggerAddEventAlert",                 sc2_TriggerAddEventAlert },
    { "TriggerAddEventChatMessage",          sc2_TriggerAddEventChatMessage },
    { "TriggerAddEventCheatUsed",            sc2_TriggerAddEventCheatUsed },
    { "TriggerAddEventCustomDialogDismissed", sc2_TriggerAddEventCustomDialogDismissed },
    { "TriggerAddEventDialogControl",        sc2_TriggerAddEventDialogControl },
    { "TriggerAddEventGameCreditsFinished",  sc2_TriggerAddEventGameCreditsFinished },
    { "TriggerAddEventConversationStateChanged", sc2_TriggerAddEventConversationStateChanged },
    { "TriggerAddEventCutsceneBookmarkFired", sc2_TriggerAddEventCutsceneBookmarkFired },
    { "TriggerAddEventCutsceneEndSceneFired", sc2_TriggerAddEventCutsceneEndSceneFired },
    { "TriggerAddEventGeneric",              sc2_TriggerAddEventGeneric },
    { "TriggerAddEventGameMenuItemSelected", sc2_TriggerAddEventGameMenuItemSelected },
    { "TriggerAddEventKeyPressed",           sc2_TriggerAddEventKeyPressed },
    { "TriggerAddEventLoadGameDone",          sc2_TriggerAddEventLoadGameDone },
    { "TriggerAddEventMapInit",              sc2_TriggerAddEventMapInit },
    { "TriggerAddEventMouseClicked",         sc2_TriggerAddEventMouseClicked },
    { "TriggerAddEventMouseMoved",            sc2_TriggerAddEventMouseMoved },
    { "TriggerAddEventMovieStarted",          sc2_TriggerAddEventMovieStarted },
    { "TriggerAddEventMovieFinished",         sc2_TriggerAddEventMovieFinished },
    { "TriggerAddEventMovieFunction",         sc2_TriggerAddEventMovieFunction },
    { "TriggerAddEventMercenaryPanelExit",   sc2_TriggerAddEventMercenaryPanelExit },
    { "TriggerAddEventMercenaryPanelPurchase", sc2_TriggerAddEventMercenaryPanelPurchase },
    { "TriggerAddEventMercenaryPanelSelectionChanged", sc2_TriggerAddEventMercenaryPanelSelectionChanged },
    { "TriggerAddEventResearchPanelExit",    sc2_TriggerAddEventResearchPanelExit },
    { "TriggerAddEventResearchPanelPurchase", sc2_TriggerAddEventResearchPanelPurchase },
    { "TriggerAddEventVictoryPanelExit",     sc2_TriggerAddEventVictoryPanelExit },
    { "TriggerAddEventVictoryPanelPlayMissionAgain", sc2_TriggerAddEventVictoryPanelPlayMissionAgain },
    { "TriggerAddEventPing",                 sc2_TriggerAddEventPing },
    { "TriggerAddEventPlayerEffectUsed",      sc2_TriggerAddEventPlayerEffectUsed },
    { "TriggerAddEventPlayerAIWave",         sc2_TriggerAddEventPlayerAIWave },
    { "TriggerAddEventPlayerAllianceChange", sc2_TriggerAddEventPlayerAllianceChange },
    { "TriggerAddEventPlayerLeft",           sc2_TriggerAddEventPlayerLeft },
    { "TriggerAddEventPlayerPropChange",     sc2_TriggerAddEventPlayerPropChange },
    { "TriggerAddEventPlanetMissionLaunched", sc2_TriggerAddEventPlanetMissionLaunched },
    { "TriggerAddEventPlanetMissionSelected", sc2_TriggerAddEventPlanetMissionSelected },
    { "TriggerAddEventPlanetPanelCanceled",   sc2_TriggerAddEventPlanetPanelCanceled },
    { "TriggerAddEventPlanetPanelReplayPressed", sc2_TriggerAddEventPlanetPanelReplayPressed },
    { "TriggerAddEventPlanetPanelBirthComplete", sc2_TriggerAddEventPlanetPanelBirthComplete },
    { "TriggerAddEventPlanetPanelDeathComplete", sc2_TriggerAddEventPlanetPanelDeathComplete },
    { "TriggerAddEventPurchaseExit",         sc2_TriggerAddEventPurchaseExit },
    { "TriggerAddEventPurchaseMade",         sc2_TriggerAddEventPurchaseMade },
    { "TriggerAddEventSaveGame",             sc2_TriggerAddEventSaveGame },
    { "TriggerAddEventSaveGameDone",         sc2_TriggerAddEventSaveGameDone },
    { "TriggerAddEventSelectedPurchaseCategoryChanged", sc2_TriggerAddEventSelectedPurchaseCategoryChanged },
    { "TriggerAddEventSelectedPurchaseItemChanged", sc2_TriggerAddEventSelectedPurchaseItemChanged },
    { "TriggerAddEventTimeElapsed",          sc2_TriggerAddEventTimeElapsed },
    { "TriggerAddEventTimePeriodic",         sc2_TriggerAddEventTimePeriodic },
    { "TriggerAddEventTimer",                sc2_TriggerAddEventTimer },
    { "TriggerAddEventUnitAbility",          sc2_TriggerAddEventUnitAbility },
    { "TriggerAddEventUnitAcquiredTarget",   sc2_TriggerAddEventUnitAcquiredTarget },
    { "TriggerAddEventUnitArmMagazineProgress", sc2_TriggerAddEventUnitArmMagazineProgress },
    { "TriggerAddEventUnitAttacked",         sc2_TriggerAddEventUnitAttacked },
    { "TriggerAddEventUnitAttacked2",        sc2_TriggerAddEventUnitAttacked2 },
    { "TriggerAddEventUnitAttributeChange",  sc2_TriggerAddEventUnitAttributeChange },
    { "TriggerAddEventUnitBecomesIdle",      sc2_TriggerAddEventUnitBecomesIdle },
    { "TriggerAddEventUnitCargo",            sc2_TriggerAddEventUnitCargo },
    { "TriggerAddEventUnitClick",            sc2_TriggerAddEventUnitClick },
    { "TriggerAddEventUnitConstructProgress", sc2_TriggerAddEventUnitConstructProgress },
    { "TriggerAddEventUnitCreated",          sc2_TriggerAddEventUnitCreated },
    { "TriggerAddEventUnitDamaged",          sc2_TriggerAddEventUnitDamaged },
    { "TriggerAddEventUnitDamageAbsorbed",   sc2_TriggerAddEventUnitDamageAbsorbed },
    { "TriggerAddEventUnitDied",             sc2_TriggerAddEventUnitDied },
    { "TriggerAddEventUnitBehaviorChange",   sc2_TriggerAddEventUnitBehaviorChange },
    { "TriggerAddEventUnitChangeOwner",      sc2_TriggerAddEventUnitChangeOwner },
    { "TriggerAddEventUnitHealed",           sc2_TriggerAddEventUnitHealed },
    { "TriggerAddEventUnitGainExperience",   sc2_TriggerAddEventUnitGainExperience },
    { "TriggerAddEventUnitGainLevel",        sc2_TriggerAddEventUnitGainLevel },
    { "TriggerAddEventUnitHighlight",        sc2_TriggerAddEventUnitHighlight },
    { "TriggerAddEventUnitInventoryChange",  sc2_TriggerAddEventUnitInventoryChange },
    { "TriggerAddEventUnitOrder",            sc2_TriggerAddEventUnitOrder },
    { "TriggerAddEventUnitPowerup",          sc2_TriggerAddEventUnitPowerup },
    { "TriggerAddEventUnitProperty",         sc2_TriggerAddEventUnitProperty },
    { "TriggerAddEventUnitRange",            sc2_TriggerAddEventUnitRange },
    { "TriggerAddEventUnitRangePoint",       sc2_TriggerAddEventUnitRangePoint },
    { "TriggerAddEventUnitRegion",           sc2_TriggerAddEventUnitRegion },
    { "TriggerAddEventUnitRemoved",          sc2_TriggerAddEventUnitRemoved },
    { "TriggerAddEventUnitResearchProgress", sc2_TriggerAddEventUnitResearchProgress },
    { "TriggerAddEventUnitRevive",           sc2_TriggerAddEventUnitRevive },
    { "TriggerAddEventUnitSelected",         sc2_TriggerAddEventUnitSelected },
    { "TriggerAddEventUnitSpecializeProgress", sc2_TriggerAddEventUnitSpecializeProgress },
    { "TriggerAddEventUnitStartedAttack",    sc2_TriggerAddEventUnitStartedAttack },
    { "TriggerAddEventUnitStartedAttack2",   sc2_TriggerAddEventUnitStartedAttack2 },
    { "TriggerAddEventUnitTrainProgress",    sc2_TriggerAddEventUnitTrainProgress },
    { "TriggerAddEventTargetModeUpdate",     sc2_TriggerAddEventTargetModeUpdate },
    { "TriggerDebugOutput",                  sc2_TriggerDebugOutput },
    { "TriggerDebugOutputEnable",             sc2_TriggerDebugOutputEnable },
    { "TriggerDebugEnableType",               sc2_TriggerDebugEnableType },
    { "TriggerDebugSetTypeFile",              sc2_TriggerDebugSetTypeFile },
    { "TriggerEvaluate",                      sc2_TriggerEvaluate },
    { "TriggerActiveCount",                   sc2_TriggerActiveCount },
    { "TriggerFind",                          sc2_TriggerFind },
    { "TriggerGetEvalCount",                  sc2_TriggerGetEvalCount },
    { "TriggerGetFunction",                   sc2_TriggerGetFunction },
    { "TriggerResetCounts",                    sc2_TriggerResetCounts },
    { "TriggerWaitForTrigger",                 sc2_TriggerWaitForTrigger },
    { "TriggerCreate",                       sc2_TriggerCreate },
    { "TriggerDestroy",                      sc2_TriggerDestroy },
    { "TriggerEventParamName",               sc2_TriggerEventParamName },
    { "TriggerSendEvent",                    sc2_TriggerSendEvent },
    { "TriggerEnable",                       sc2_TriggerEnable },
    { "EventGenericName",                    sc2_EventGenericName },
    { "EventCameraMoveReason",               sc2_EventCameraMoveReason },
    { "EventCommandErrorValue",               sc2_EventCommandErrorValue },
    { "EventCommandErrorAbilCmd",             sc2_EventCommandErrorAbilCmd },
    { "EventAlert",                           sc2_EventAlert },
    { "EventPlayerEffectUsed",               sc2_EventPlayerEffectUsed },
    { "EventMouseMovedPosXUI",                sc2_EventMouseMovedPosXUI },
    { "EventMouseMovedPosYUI",                sc2_EventMouseMovedPosYUI },
    { "EventMouseMovedPosXWorld",             sc2_EventMouseMovedPosXWorld },
    { "EventMouseMovedPosYWorld",             sc2_EventMouseMovedPosYWorld },
    { "EventMouseMovedPosZWorld",             sc2_EventMouseMovedPosZWorld },
    { "EventTargetModeAbilCmd",              sc2_EventTargetModeAbilCmd },
    { "EventTargetModeState",                sc2_EventTargetModeState },
    { "EventUnitOwnerOld",                   sc2_EventUnitOwnerOld },
    { "EventUnitOwnerNew",                   sc2_EventUnitOwnerNew },
    { "EventUnitGetWeapon",                  sc2_EventUnitGetWeapon },
    { "EventUnitHealEffect",                 sc2_EventUnitHealEffect },
    { "EventUnitHealVital",                  sc2_EventUnitHealVital },
    { "EventUnitHealAmount",                 sc2_EventUnitHealAmount },
    { "EventUnitDamageAbsorbed",             sc2_EventUnitDamageAbsorbed },
    { "EventConversationState",               sc2_EventConversationState },
    { "EventCutsceneId",                      sc2_EventCutsceneId },
    { "EventCutsceneBookmark",                sc2_EventCutsceneBookmark },
    { "EventPlanetPanelMissionSelected",      sc2_EventPlanetPanelMissionSelected },
    { "EventPlanetPanelDifficultySelected",   sc2_EventPlanetPanelDifficultySelected },
    { "TriggerExecute",                      sc2_TriggerExecute },
    { "TriggerGetCurrent",                   sc2_TriggerGetCurrent },
    { "TriggerGetExecCount",                 sc2_TriggerGetExecCount },
    { "TriggerIsEnabled",                    sc2_TriggerIsEnabled },
    { "TriggerQueueClear",                   sc2_TriggerQueueClear },
    { "TriggerQueueEnter",                   sc2_TriggerQueueEnter },
    { "TriggerQueueExit",                    sc2_TriggerQueueExit },
    { "TriggerQueueIsEmpty",                 sc2_TriggerQueueIsEmpty },
    { "TriggerQueuePause",                   sc2_TriggerQueuePause },
    { "TriggerSkippableBegin",               sc2_TriggerSkippableBegin },
    { "TriggerSkippableEnd",                 sc2_TriggerSkippableEnd },
    { "TriggerStop",                         sc2_TriggerStop },
    { "UIAlertPoint",                        sc2_UIAlertPoint },
    { "UIAlertUnit",                         sc2_UIAlertUnit },
    { "UIClearMessages",                     sc2_UIClearMessages },
    { "UIDisplayMessage",                    sc2_UIDisplayMessage },
    { "GameUserDisplayMessage",              sc2_GameUserDisplayMessage },
    { "GameUserClearMessages",               sc2_GameUserClearMessages },
    { "UIFlyerHelperClearOverride",          sc2_UIFlyerHelperClearOverride },
    { "UIFlyerHelperOverride",               sc2_UIFlyerHelperOverride },
    { "UIFrameVisible",                      sc2_UIFrameVisible },
    { "UISetCursorVisible",                  sc2_UISetCursorVisible },
    { "UISetCommandAllowed",                  sc2_UISetCommandAllowed },
    { "UISetHotkeyAllowed",                   sc2_UISetHotkeyAllowed },
    { "UISetDragSelectEnabled",                sc2_UISetDragSelectEnabled },
    { "UISetFrameVisible",                   sc2_UISetFrameVisible },
    { "UISetGameMenuItemVisible",            sc2_UISetGameMenuItemVisible },
    { "UISetMode",                           sc2_UISetMode },
    { "UISetRestartLoadingScreen",           sc2_UISetRestartLoadingScreen },
    { "UnitBehaviorAdd",                     sc2_UnitBehaviorAdd },
    { "UnitBehaviorRemove",                  sc2_UnitBehaviorRemove },
    { "UnitCargoCreate",                     sc2_UnitCargoCreate },
    { "UnitCargoGroup",                      sc2_UnitCargoGroup },
    { "UnitCargoLastCreated",                sc2_UnitCargoLastCreated },
    { "UnitCargoLastCreatedGroup",           sc2_UnitCargoLastCreatedGroup },
    { "UnitClearInfoText",                   sc2_UnitClearInfoText },
    { "UnitClearSelection",                  sc2_UnitClearSelection },
    { "UnitCreate",                          sc2_UnitCreate },
    { "UnitFilter",                          sc2_UnitFilter },
    { "UnitFilterMatch",                     sc2_UnitFilterMatch },
    { "UnitFilterGetState",                  sc2_UnitFilterGetState },
    { "UnitFilterSetState",                  sc2_UnitFilterSetState },
    { "UnitFilterStr",                       sc2_UnitFilterStr },
    { "UnitForceStatusBar",                  sc2_UnitForceStatusBar },
    { "UnitFromId",                          sc2_UnitFromId },
    { "UnitGetAttachmentPoint",              sc2_UnitGetAttachmentPoint },
    { "UnitGetFacing",                       sc2_UnitGetFacing },
    { "UnitGetGoalPosition",                  sc2_UnitGetGoalPosition },
    { "UnitGetHeight",                       sc2_UnitGetHeight },
    { "UnitGetOwner",                        sc2_UnitGetOwner },
    { "UnitGetTag",                          sc2_UnitGetTag },
    { "UnitGetPosition",                     sc2_UnitGetPosition },
    { "UnitGetPropertyFixed",                sc2_UnitGetPropertyFixed },
    { "UnitGetType",                         sc2_UnitGetType },
    { "UnitGroup",                           sc2_UnitGroup },
    { "UnitGroupAdd",                        sc2_UnitGroupAdd },
    { "UnitGroupAddUnitGroup",               sc2_UnitGroupAddUnitGroup },
    { "UnitGroupAlliance",                   sc2_UnitGroupAlliance },
    { "UnitGroupClear",                      sc2_UnitGroupClear },
    { "UnitGroupCenterOfGroup",              sc2_UnitGroupCenterOfGroup },
    { "UnitGroupClosestToPoint",             sc2_UnitGroupClosestToPoint },
    { "UnitGroupCopy",                       sc2_UnitGroupCopy },
    { "UnitGroupCount",                      sc2_UnitGroupCount },
    { "UnitCount",                           sc2_UnitCount },
    { "UnitCountAlliance",                   sc2_UnitCountAlliance },
    { "UnitGroupEmpty",                      sc2_UnitGroupEmpty },
    { "UnitGroupFilter",                     sc2_UnitGroupFilter },
    { "UnitGroupFilterAlliance",             sc2_UnitGroupFilterAlliance },
    { "UnitGroupFilterPlane",                sc2_UnitGroupFilterPlane },
    { "UnitGroupFilterPlayer",               sc2_UnitGroupFilterPlayer },
    { "UnitGroupFilterRegion",               sc2_UnitGroupFilterRegion },
    { "UnitGroupFilterThreat",               sc2_UnitGroupFilterThreat },
    { "UnitGroupHasUnit",                    sc2_UnitGroupHasUnit },
    { "UnitGroupIdle",                       sc2_UnitGroupIdle },
    { "UnitGroupIssueOrder",                 sc2_UnitGroupIssueOrder },
    { "UnitGroupLoopBegin",                  sc2_UnitGroupLoopBegin },
    { "UnitGroupLoopCurrent",                sc2_UnitGroupLoopCurrent },
    { "UnitGroupLoopDone",                   sc2_UnitGroupLoopDone },
    { "UnitGroupLoopEnd",                    sc2_UnitGroupLoopEnd },
    { "UnitGroupLoopStep",                   sc2_UnitGroupLoopStep },
    { "UnitGroupNearestUnit",                sc2_UnitGroupNearestUnit },
    { "UnitGroupPauseAll",                   sc2_UnitGroupPauseAll },
    { "UnitGroupRandomUnit",                 sc2_UnitGroupRandomUnit },
    { "UnitGroupRemove",                     sc2_UnitGroupRemove },
    { "UnitGroupRemoveUnitGroup",            sc2_UnitGroupRemoveUnitGroup },
    { "UnitGroupSearch",                     sc2_UnitGroupSearch },
    { "UnitGroupTestPlane",                  sc2_UnitGroupTestPlane },
    { "UnitGroupUnit",                       sc2_UnitGroupUnit },
    { "UnitGroupUnitFromEnd",                sc2_UnitGroupUnitFromEnd },
    { "UnitGroupWaitUntilIdle",              sc2_UnitGroupWaitUntilIdle },
    { "UnitInventoryGroup",                  sc2_UnitInventoryGroup },
    { "UnitIsAlive",                         sc2_UnitIsAlive },
    { "UnitIsHarvesting",                    sc2_UnitIsHarvesting },
    { "UnitLevel",                           sc2_UnitLevel },
    { "UnitIsValid",                         sc2_UnitIsValid },
    { "UnitIssueOrder",                      sc2_UnitIssueOrder },
    { "UnitKill",                            sc2_UnitKill },
    { "UnitLastCreated",                     sc2_UnitLastCreated },
    { "UnitLastCreatedGroup",                sc2_UnitLastCreatedGroup },
    { "UnitLoadModel",                       sc2_UnitLoadModel },
    { "UnitPauseAll",                        sc2_UnitPauseAll },
    { "UnitRefFromUnit",                     sc2_UnitRefFromUnit },
    { "UnitRefFromVariable",                 sc2_UnitRefFromVariable },
    { "UnitEventSetNullVariableInvalid",      sc2_UnitEventSetNullVariableInvalid },
    { "UnitRefToUnit",                       sc2_UnitRefToUnit },
    { "UnitRemove",                          sc2_UnitRemove },
    { "UnitRevive",                          sc2_UnitRevive },
    { "UnitTransformUnit",                   sc2_UnitTransformUnit },
    { "UnitXPTotal",                         sc2_UnitXPTotal },
    { "UnitSetCursor",                       sc2_UnitSetCursor },
    { "UnitSetFacing",                       sc2_UnitSetFacing },
    { "UnitSetHeight",                       sc2_UnitSetHeight },
    { "UnitSetInfoText",                     sc2_UnitSetInfoText },
    { "UnitSelect",                         sc2_UnitSelect },
    { "UnitGroupSelect",                    sc2_UnitGroupSelect },
    { "UnitIsSelected",                     sc2_UnitIsSelected },
    { "UnitGroupSelected",                  sc2_UnitGroupSelected },
    { "UnitCargo",                          sc2_UnitCargo },
    { "UnitTransport",                      sc2_UnitTransport },
    { "UnitCargoValue",                     sc2_UnitCargoValue },
    { "UnitOrderCount",                     sc2_UnitOrderCount },
    { "UnitOrder",                          sc2_UnitOrder },
    { "UnitOrderHasAbil",                   sc2_UnitOrderHasAbil },
    { "UnitOrderIsAcquired",                sc2_UnitOrderIsAcquired },
    { "UnitSetAIOption",                    sc2_UnitSetAIOption },
    { "UnitGetAIOption",                    sc2_UnitGetAIOption },
    { "UnitResetSpeed",                     sc2_UnitResetSpeed },
    { "UnitResetTeamColorIndex",            sc2_UnitResetTeamColorIndex },
    { "UnitTestPlane",                      sc2_UnitTestPlane },
    { "UnitAbilityCount",                   sc2_UnitAbilityCount },
    { "UnitAbilityGet",                     sc2_UnitAbilityGet },
    { "UnitAbilityExists",                  sc2_UnitAbilityExists },
    { "UnitAbilityCheck",                   sc2_UnitAbilityCheck },
    { "UnitAbilityEnable",                  sc2_UnitAbilityEnable },
    { "UnitAbilityShow",                    sc2_UnitAbilityShow },
    { "UnitAbilityGetLevel",                sc2_UnitAbilityGetLevel },
    { "UnitAbilityChangeLevel",             sc2_UnitAbilityChangeLevel },
    { "UnitGetCooldown",                    sc2_UnitGetCooldown },
    { "UnitAddCooldown",                    sc2_UnitAddCooldown },
    { "UnitGetChargeUsed",                  sc2_UnitGetChargeUsed },
    { "UnitAddChargeUsed",                  sc2_UnitAddChargeUsed },
    { "UnitGetChargeRegen",                 sc2_UnitGetChargeRegen },
    { "UnitAddChargeRegen",                 sc2_UnitAddChargeRegen },
    { "UnitAbilityGetCooldown",             sc2_UnitAbilityGetCooldown },
    { "UnitAbilityAddCooldown",             sc2_UnitAbilityAddCooldown },
    { "UnitAbilityGetChargeUsed",           sc2_UnitAbilityGetChargeUsed },
    { "UnitAbilityAddChargeUsed",           sc2_UnitAbilityAddChargeUsed },
    { "UnitAbilityGetChargeRegen",          sc2_UnitAbilityGetChargeRegen },
    { "UnitAbilityAddChargeRegen",          sc2_UnitAbilityAddChargeRegen },
    { "UnitBehaviorGetCooldown",            sc2_UnitBehaviorGetCooldown },
    { "UnitBehaviorAddCooldown",            sc2_UnitBehaviorAddCooldown },
    { "UnitBehaviorGetChargeUsed",          sc2_UnitBehaviorGetChargeUsed },
    { "UnitBehaviorAddChargeUsed",          sc2_UnitBehaviorAddChargeUsed },
    { "UnitBehaviorGetChargeRegen",         sc2_UnitBehaviorGetChargeRegen },
    { "UnitBehaviorAddChargeRegen",         sc2_UnitBehaviorAddChargeRegen },
    { "UnitWeaponCount",                    sc2_UnitWeaponCount },
    { "UnitWeaponGet",                      sc2_UnitWeaponGet },
    { "UnitWeaponIsEnabled",                sc2_UnitWeaponIsEnabled },
    { "UnitWeaponPeriod",                   sc2_UnitWeaponPeriod },
    { "UnitWeaponRange",                    sc2_UnitWeaponRange },
    { "UnitWeaponCheck",                    sc2_UnitWeaponCheck },
    { "UnitWeaponDamage",                   sc2_UnitWeaponDamage },
    { "UnitWeaponsPlaneTest",               sc2_UnitWeaponsPlaneTest },
    { "UnitWeaponPeriodRemaining",          sc2_UnitWeaponPeriodRemaining },
    { "UnitWeaponSetPeriodRemaining",       sc2_UnitWeaponSetPeriodRemaining },
    { "UnitWeaponAdd",                      sc2_UnitWeaponAdd },
    { "UnitWeaponRemove",                   sc2_UnitWeaponRemove },
    { "UserDataField", sc2_UserDataField },
    { "UserDataFieldCount", sc2_UserDataFieldCount },
    { "UserDataFieldIsModifiable", sc2_UserDataFieldIsModifiable },
    { "UserDataFieldType", sc2_UserDataFieldType },
    { "UserDataFieldValueCount", sc2_UserDataFieldValueCount },
    { "UserDataGetAbilCmd", sc2_UserDataGetAbilCmd },
    { "UserDataGetActor", sc2_UserDataGetActor },
    { "UserDataGetColor", sc2_UserDataGetColor },
    { "UserDataGetCompare", sc2_UserDataGetCompare },
    { "UserDataGetFixed", sc2_UserDataGetFixed },
    { "UserDataGetGameLink", sc2_UserDataGetGameLink },
    { "UserDataGetImagePath", sc2_UserDataGetImagePath },
    { "UserDataGetImageEdge", sc2_UserDataGetImageEdge },
    { "UserDataGetImageAttachPoint", sc2_UserDataGetImageAttachPoint },
    { "UserDataGetInt", sc2_UserDataGetInt },
    { "UserDataGetModel", sc2_UserDataGetModel },
    { "UserDataGetMovie", sc2_UserDataGetMovie },
    { "UserDataGetSound", sc2_UserDataGetSound },
    { "UserDataGetString", sc2_UserDataGetString },
    { "UserDataGetText", sc2_UserDataGetText },
    { "UserDataGetUnit", sc2_UserDataGetUnit },
    { "UserDataGetUpgrade", sc2_UserDataGetUpgrade },
    { "UserDataGetUserType", sc2_UserDataGetUserType },
    { "UserDataGetUserInstance", sc2_UserDataGetUserInstance },
    { "UserDataInstance", sc2_UserDataInstance },
    { "UserDataInstanceCount", sc2_UserDataInstanceCount },
    { "UserDataResetValue", sc2_UserDataResetValue },
    { "UserDataResetInstance", sc2_UserDataResetInstance },
    { "UserDataResetType", sc2_UserDataResetType },
    { "UserDataResetAll", sc2_UserDataResetAll },
    { "UserDataSetInt", sc2_UserDataSetInt },
    { "UserDataSetFixed", sc2_UserDataSetFixed },
    { "UserDataSetAbilCmd", sc2_UserDataSetAbilCmd },
    { "UserDataSetActor", sc2_UserDataSetActor },
    { "UserDataSetColor", sc2_UserDataSetColor },
    { "UserDataSetCompare", sc2_UserDataSetCompare },
    { "UserDataSetGameLink", sc2_UserDataSetGameLink },
    { "UserDataSetImagePath", sc2_UserDataSetImagePath },
    { "UserDataSetImageEdge", sc2_UserDataSetImageEdge },
    { "UserDataSetImageAttachPoint", sc2_UserDataSetImageAttachPoint },
    { "UserDataSetModel", sc2_UserDataSetModel },
    { "UserDataSetMovie", sc2_UserDataSetMovie },
    { "UserDataSetSound", sc2_UserDataSetSound },
    { "UserDataSetString", sc2_UserDataSetString },
    { "UserDataSetText", sc2_UserDataSetText },
    { "UserDataSetUnit", sc2_UserDataSetUnit },
    { "UserDataSetUpgrade", sc2_UserDataSetUpgrade },
    { "UserDataSetUser", sc2_UserDataSetUser },
    { "UserDataSaveInstance", sc2_UserDataSaveInstance },
    { "UserDataLoadInstance", sc2_UserDataLoadInstance },
    { "UserDataSaveType", sc2_UserDataSaveType },
    { "UserDataLoadType", sc2_UserDataLoadType },
    { "UserDataTypeFromReference", sc2_UserDataTypeFromReference },
    { "UserDataInstanceFromReference", sc2_UserDataInstanceFromReference },
    { "UnitBehaviorAddPlayer",              sc2_UnitBehaviorAddPlayer },
    { "UnitBehaviorRemovePlayer",           sc2_UnitBehaviorRemovePlayer },
    { "UnitBehaviorTransfer",               sc2_UnitBehaviorTransfer },
    { "UnitHasBehavior",                    sc2_UnitHasBehavior },
    { "UnitBehaviorEnabled",                sc2_UnitBehaviorEnabled },
    { "UnitBehaviorCount",                  sc2_UnitBehaviorCount },
    { "UnitBehaviorCountAll",               sc2_UnitBehaviorCountAll },
    { "UnitBehaviorGet",                    sc2_UnitBehaviorGet },
    { "UnitBehaviorDuration",               sc2_UnitBehaviorDuration },
    { "UnitBehaviorSetDuration",            sc2_UnitBehaviorSetDuration },
    { "UnitSetOwner",                        sc2_UnitSetOwner },
    { "UnitSetPosition",                     sc2_UnitSetPosition },
    { "UnitSetPropertyFixed",                sc2_UnitSetPropertyFixed },
    { "UnitSetScale",                        sc2_UnitSetScale },
    { "UnitSetState",                        sc2_UnitSetState },
    { "UnitSetTeamColorIndex",               sc2_UnitSetTeamColorIndex },
    { "UnitTechTreeBehaviorCount",           sc2_UnitTechTreeBehaviorCount },
    { "UnitTechTreeUnitCount",               sc2_UnitTechTreeUnitCount },
    { "UnitTechTreeUpgradeCount",            sc2_UnitTechTreeUpgradeCount },
    { "UnitTestState",                       sc2_UnitTestState },
    { "UnitTypeAnimationLoad",               sc2_UnitTypeAnimationLoad },
    { "UnitTypeAnimationUnload",             sc2_UnitTypeAnimationUnload },
    { "UnitTypeFromString",                  sc2_UnitTypeFromString },
    { "UnitTypeGetCost",                     sc2_UnitTypeGetCost },
    { "UnitTypeGetName",                     sc2_UnitTypeGetName },
    { "UnitTypeGetProperty",                 sc2_UnitTypeGetProperty },
    { "UnitTypeIsAffectedByUpgrade",         sc2_UnitTypeIsAffectedByUpgrade },
    { "UnitTypeTestAttribute",               sc2_UnitTypeTestAttribute },
    { "UnitTypeTestFlag",                    sc2_UnitTypeTestFlag },
    { "UnitUnloadModel",                     sc2_UnitUnloadModel },
    { "UnitWaitUntilIdle",                   sc2_UnitWaitUntilIdle },
    { "VictoryPanelAddAchievement",          sc2_VictoryPanelAddAchievement },
    { "VictoryPanelAddCustomStatisticLine",  sc2_VictoryPanelAddCustomStatisticLine },
    { "VictoryPanelAddTrackedStatistic",     sc2_VictoryPanelAddTrackedStatistic },
    { "VisEnable",                           sc2_VisEnable },
    { "VisExploreArea",                      sc2_VisExploreArea },
    { "VisIsEnabled",                        sc2_VisIsEnabled },
    { "VisIsVisibleForPlayer",               sc2_VisIsVisibleForPlayer },
    { "VisRevealArea",                       sc2_VisRevealArea },
    { "VisRevealerCreate",                   sc2_VisRevealerCreate },
    { "VisRevealerDestroy",                  sc2_VisRevealerDestroy },
    { "VisRevealerEnable",                   sc2_VisRevealerEnable },
    { "VisRevealerLastCreated",              sc2_VisRevealerLastCreated },
    { "VisRevealerUpdate",                   sc2_VisRevealerUpdate },
    { "Wait",                                sc2_Wait },
    { "BoolToInt",                           sc2_BoolToInt },
    { "AbsI",                                sc2_AbsI },
    { "Ceiling",                             sc2_Ceiling },
    { "CeilingI",                            sc2_CeilingI },
    { "Floor",                               sc2_Floor },
    { "FloorI",                              sc2_FloorI },
    { "Log2",                                sc2_Log2 },
    { "Log2I",                               sc2_Log2I },
    { "Pow2",                                sc2_Pow2 },
    { "Pow2I",                               sc2_Pow2I },
    { "PowI",                                sc2_PowI },
    { "Round",                               sc2_Round },
    { "RoundI",                              sc2_RoundI },
    { "SquareRootI",                         sc2_SquareRootI },
    { "Trunc",                               sc2_Trunc },
    { "TruncI",                              sc2_TruncI },
    { NULL, NULL },
};

jassModule_t const *galaxy_get_natives(void) { return sc2_galaxy_natives; }

/* Combat publishes the same unit response handles as native property/death operations. */
void galaxy_combat_damage(jass_t *vm, void *source, void *target, float damage,
                          bool shields_changed, bool life_changed, bool died) {
    if (!vm) return;
    int32_t source_h=0,target_h=0;
    FOR_LOOP(i,sc2_gunit_n) {
        if (sc2_gunits[i]==source) source_h=i+1;
        if (sc2_gunits[i]==target) target_h=i+1;
    }
    if (!target_h) return;
    sc2evresp_t event={ .unit=target_h,.source=source_h,.source_player=sc2_ev_owner(source_h),.player=sc2_ev_owner(target_h),.amount=damage,.death=died,.dmg=true };
    event.type=SC2_EV_ATTACKED; sc2_ev_emit(vm,event);
    event.type=SC2_EV_DAMAGED; sc2_ev_emit(vm,event);
    event.type=SC2_EV_PROP;
    if (shields_changed) { event.ival=8; sc2_ev_emit(vm,event); }
    if (life_changed) { event.ival=0; sc2_ev_emit(vm,event); }
    if (died) { event.type=SC2_EV_DIED; sc2_ev_emit(vm,event); }
}

/* Selection changes are synchronous with the edict bit update so EventUnit and EventPlayer
 * remain valid for the duration of the callback, including nested selection calls. */
void galaxy_unit_selection_changed(jass_t *vm, void *unit, int player, bool selected) {
    int32_t handle;
    if (!vm || !unit || player < 0 || player >= 32) return;
    handle = sc2_unit_register(vm, unit);
    if (!handle) return;
    sc2_ev_emit(vm, (sc2evresp_t){
        .type = SC2_EV_SELECT,
        .unit = handle,
        .player = player,
        .ival = selected,
    });
}

/* Resource/supply updates are authoritative game-module writes, but use the
 * same event shape as Galaxy PlayerModifyProperty natives. */
void galaxy_player_property_changed(jass_t *vm, int player, int property, float value) {
    if (!vm || player < 0 || player >= 32 || property < 0 || property >= 16 || !isfinite(value)) return;
    sc2_ev_emit(vm, (sc2evresp_t){
        .type = SC2_EV_PLAYER_PROP,
        .player = player,
        .ival = property,
        .amount = value,
    });
}
