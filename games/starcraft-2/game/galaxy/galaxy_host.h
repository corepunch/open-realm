#ifndef galaxy_host_h
#define galaxy_host_h

#include "games/warcraft-3/jass/jass_api.h"

#define SC2_GALAXY_HOST_PLAYERS 32
#define SC2_GALAXY_PLAYER_ANY_LEGACY (-1)
static inline int sc2_player_limit(jass_t *j) {
    int32_t count;
    if (!jass_globalinteger(j,"c_maxPlayers",&count)) return SC2_GALAXY_HOST_PLAYERS;
    if (count < 1 || count > SC2_GALAXY_HOST_PLAYERS) {
        jass_rterror(j,"c_maxPlayers is outside [1,32]"); return 0;
    }
    return count;
}

typedef struct {
    uint32_t (*instance_count)(cstring_t type);
    cstring_t (*instance)(cstring_t type,uint32_t index);
    uint32_t (*field_count)(cstring_t type);
    cstring_t (*field)(cstring_t type,uint32_t index);
    int32_t (*field_type)(cstring_t type,cstring_t field);
    uint32_t (*field_value_count)(cstring_t type,cstring_t field);
    bool (*modifiable)(cstring_t type,cstring_t field);
    bool (*get)(cstring_t type,cstring_t instance,cstring_t field,uint32_t index,string_t out,uint32_t out_size);
    bool (*set)(cstring_t type,cstring_t instance,cstring_t field,uint32_t index,cstring_t value);
    bool (*reset)(cstring_t type,cstring_t instance,cstring_t field,int32_t index);
    bool (*reset_all)(void);
} sc2GalaxyUserDataApi_t;
extern sc2GalaxyUserDataApi_t sc2_galaxy_userdata;
typedef struct {
    bool (*campaign_bank_index_valid)(int32_t campaign_index);
    uint32_t (*campaign_bank_count)(int32_t player, int32_t campaign_index);
    cstring_t (*campaign_bank_name)(int32_t player, int32_t campaign_index, uint32_t ordinal);
} sc2GalaxyCampaignBankApi_t;
void galaxy_set_campaign_bank_api(sc2GalaxyCampaignBankApi_t const *api);

/* galaxy_set_script_dir — override the default "data/TRaynor01-galaxy" base
 * path used when resolving Galaxy include directives and script file paths. */
void galaxy_set_script_dir(cstring_t dir);

/* galaxy_open — set up JASSHOST, load MapScript (includes TriggerLibs via its
 * own include directives), return VM.  Returns NULL on load failure. */
jass_t *galaxy_open(handle_t (*readfile)(cstring_t, uint32_t *),
                   uint32_t  (*gettime)(void),
                   handle_t (*memalloc)(long),
                   void   (*memfree)(handle_t));

/* galaxy_start — run authored InitMap when present; retain the legacy entry sequence otherwise. */
void galaxy_start(jass_t *vm);

/* Host-originated story UI events. Values carry mission/difficulty/scene,
 * mercenary or research ids, and the victory difficulty as appropriate. */
typedef enum {
    SC2_GALAXY_EVENT_BATTLE_REPORT_EXIT,
    SC2_GALAXY_EVENT_BATTLE_REPORT_PLAY_MISSION,
    SC2_GALAXY_EVENT_BATTLE_REPORT_PLAY_SCENE,
    SC2_GALAXY_EVENT_LOAD_GAME_DONE,
    SC2_GALAXY_EVENT_MERCENARY_EXIT,
    SC2_GALAXY_EVENT_MERCENARY_PURCHASE,
    SC2_GALAXY_EVENT_MERCENARY_SELECTION_CHANGED,
    SC2_GALAXY_EVENT_RESEARCH_EXIT,
    SC2_GALAXY_EVENT_RESEARCH_PURCHASE,
    SC2_GALAXY_EVENT_VICTORY_EXIT,
    SC2_GALAXY_EVENT_VICTORY_PLAY_MISSION_AGAIN,
    SC2_GALAXY_EVENT_PING,
    SC2_GALAXY_EVENT_TRIGGER_UNIT_CHANGE_OWNER,
    SC2_GALAXY_EVENT_TRIGGER_UNIT_BEHAVIOR_CHANGE,
    SC2_GALAXY_EVENT_TRIGGER_UNIT_DAMAGE_ABSORBED,
    SC2_GALAXY_EVENT_TRIGGER_UNIT_HEALED,
    SC2_GALAXY_EVENT_TRIGGER_UNIT_ATTACKED2,
    SC2_GALAXY_EVENT_TRIGGER_UNIT_STARTED_ATTACK2,
    SC2_GALAXY_EVENT_TRIGGER_CAMERA_MOVE,
    SC2_GALAXY_EVENT_TRIGGER_PLAYER_EFFECT_USED,
    SC2_GALAXY_EVENT_TRIGGER_TARGET_MODE_UPDATE,
    SC2_GALAXY_EVENT_TRIGGER_MOUSE_MOVED,
    SC2_GALAXY_EVENT_TRIGGER_COMMAND_ERROR,
    SC2_GALAXY_EVENT_TRIGGER_ALERT,
    SC2_GALAXY_EVENT_TRIGGER_BATTLE_SELECTION,
    SC2_GALAXY_EVENT_TRIGGER_CONVERSATION_STATE,
    SC2_GALAXY_EVENT_TRIGGER_CUTSCENE_BOOKMARK,
    SC2_GALAXY_EVENT_TRIGGER_CUTSCENE_END,
    SC2_GALAXY_EVENT_TRIGGER_MOVIE_STARTED,
    SC2_GALAXY_EVENT_TRIGGER_MOVIE_FINISHED,
    SC2_GALAXY_EVENT_TRIGGER_MOVIE_FUNCTION,
    SC2_GALAXY_EVENT_TRIGGER_PLANET_LAUNCHED,
    SC2_GALAXY_EVENT_TRIGGER_PLANET_SELECTED,
    SC2_GALAXY_EVENT_TRIGGER_PLANET_CANCELED,
    SC2_GALAXY_EVENT_TRIGGER_PLANET_REPLAY,
    SC2_GALAXY_EVENT_TRIGGER_PLANET_BIRTH,
    SC2_GALAXY_EVENT_TRIGGER_PLANET_DEATH
} sc2GalaxyEventType_t;
typedef struct {
    int32_t player;
    union {
        struct { int32_t mission, difficulty, scene; } battle_report;
        struct { int32_t mercenary_id; } mercenary_selection;
        struct { int32_t research_id; } research_selection;
        struct { int32_t difficulty; } victory;
        struct {
            int32_t option, unit, control_player, upkeep_player;
            float point_x, point_y, unit_x, unit_y;
            bool has_unit, under_construction, minimap;
            char unit_type[64];
        } ping;
        struct {
            int32_t unit, player, value, value2, ability;
            float amount, point_x, point_y, point_z;
            char text[64];
        } trigger;
    } data;
} sc2GalaxyEvent_t;
void galaxy_emit_event(jass_t *vm, sc2GalaxyEventType_t type, sc2GalaxyEvent_t const *event);

/* galaxy_fire_mapinit — fire the MapInit event; call after galaxy_start(). */
void galaxy_fire_mapinit(jass_t *vm);
typedef struct {
    uint32_t registered;
    uint32_t fired;
    bool attempted;
    char first_error[256];
} sc2GalaxyMapInitStatus_t;
sc2GalaxyMapInitStatus_t galaxy_mapinit_status(void);
void galaxy_mapinit_note_error(cstring_t trigger, cstring_t message);

/* galaxy_tick — pump pending coroutines; call once per server frame. */
void galaxy_tick(jass_t *vm);

/* galaxy_close — destroy VM and reset all tables. */
void galaxy_close(jass_t *vm);

/* galaxy_reset — reset trigger/unit/point/camera tables without closing VM. */
void galaxy_reset(void);
/* DateTime wall clock can be supplied by the embedding game; NULL uses time(2). */
void galaxy_set_datetime_clock_source(int64_t (*source)(void));

/* galaxy_get_natives — return the SC2 native function table for JASSHOST. */
jassModule_t const *galaxy_get_natives(void);
void galaxy_set_server_cheat_query(bool (*query)(void));
void galaxy_set_storage_path(bool (*path)(cstring_t name, string_t out, uint32_t size));

/* -------------------------------------------------------------------------
 * Callbacks from Galaxy natives into g_sc2.c.
 * Set these function pointers during SC2_InitGalaxyHost() before galaxy_open.
 * ------------------------------------------------------------------------- */

/* CameraApplyInfo — move the client camera (duration=0: instant snap). */
extern void (*sc2_galaxy_on_camera)(float target_x, float target_y,
                                    float yaw, float pitch,
                                    float distance, float fov, float height_offset,
                                    float duration);

/* CinematicMode — toggle letterbox bars on/off. */
extern void (*sc2_galaxy_on_cinematic)(bool enable, float duration);

/* CinematicFade — set screen fade alpha (0=clear, 1=black). */
extern void (*sc2_galaxy_on_fade)(float alpha, float duration);

/* Sound catalog lookup: returns the selected asset duration in seconds. */
extern cstring_t (*sc2_galaxy_conversation_field)(cstring_t key, cstring_t field);
extern uint32_t (*sc2_galaxy_conversation_index_count)(cstring_t state_id);
extern cstring_t (*sc2_galaxy_conversation_index)(cstring_t state_id, uint32_t index);
extern float (*sc2_galaxy_sound_length)(cstring_t sound_id, int asset);
extern void (*sc2_galaxy_on_sound)(cstring_t sound_id, int asset);

/* UnitCreate returns edict_t *cast to void*, *or NULL. Host headings are radians; native APIs decode degrees. */
extern void *(*sc2_galaxy_on_unit_create)(cstring_t unit_type, int player,
                                          float x, float y, float angle);

/* Map data lookups — filled from sc2_map objects by g_sc2.c */

/* Camera lookup: fills target, orientation, optics; returns false if not found */
extern bool (*sc2_galaxy_get_camera_by_id)(uint32_t map_id,
    float *target_x, float *target_y, float *target_z,
    float *pitch, float *yaw, float *distance, float *fov, float *height_offset);

/* Point lookup: fills x, y from a POINT-type map object; returns false if not found */
extern bool (*sc2_galaxy_get_point_by_id)(uint32_t map_id, float *x, float *y);
/* Retail terrain queries backed by the active SC2 map. */
extern bool (*sc2_galaxy_world_height)(int32_t height_map, float x, float y, float *height);
extern bool (*sc2_galaxy_cliff_level)(float x, float y, int32_t *level);

/* Unit model: resolves unit type name to M3 model path; returns "" if unknown */
extern char const *(*sc2_galaxy_get_unit_model)(cstring_t unit_type);

/* Entity operations via unit handle pointer */
extern void (*sc2_galaxy_unit_set_position)(void *ent, float x, float y, float facing);
extern void (*sc2_galaxy_unit_move)(void *ent, float x, float y);
extern bool (*sc2_galaxy_unit_is_moving)(void *ent);
extern bool (*sc2_galaxy_unit_is_alive)(void *ent);
extern int (*sc2_galaxy_unit_owner)(void *ent);

/* Actor lifecycle — called when Galaxy scripts create, message, or destroy actors.
 * actor_id: 1-based index into sc2_gactors[]; unit_id: owning unit or 0. */
extern void (*sc2_galaxy_on_actor_create)(unsigned actor_id, char const *model,
                                          unsigned unit_id, float x, float y);
extern void (*sc2_galaxy_on_actor_send)(unsigned actor_id, char const *msg);
extern void (*sc2_galaxy_on_actor_destroy)(unsigned actor_id);

/* Native adapters address server-owned unit state; the VM has no duplicate vital store. */
#include <math.h>
#include "games/starcraft-2/common/sc2_unit_state.h"
extern sc2UnitState_t *(*sc2_galaxy_unit_state)(void *ent);
extern bool (*sc2_galaxy_unit_location)(void *ent, float *x, float *y, float *z, float *facing);
extern int32_t (*sc2_galaxy_unit_number)(void *ent);
/* UnitSetHeight takes an absolute world-space Z and interpolates for duration seconds. */
extern void (*sc2_galaxy_unit_set_height)(void *ent, float world_z, float duration);
extern void (*sc2_galaxy_unit_set_scale)(void *ent, float scale);
extern void *(*sc2_galaxy_unit_from_id)(uint32_t map_id);
extern uint32_t (*sc2_galaxy_region_shape_count)(uint32_t id);
extern bool (*sc2_galaxy_region_shape)(uint32_t id,uint32_t index,float *x1,float *y1,float *x2,float *y2,uint8_t *kind,bool *positive);
extern void *(*sc2_galaxy_doodad_from_id)(uint32_t map_id);
extern bool (*sc2_galaxy_map_bounds)(float *x1,float *y1,float *x2,float *y2);
extern bool (*sc2_galaxy_region_id_by_name)(cstring_t name,uint32_t *id);
extern void (*sc2_galaxy_unit_changed)(void *ent);
extern void (*sc2_galaxy_unit_remove)(void *ent);
extern void (*sc2_galaxy_unit_set_owner)(void *ent, int player, bool change_color);
/* Selection lives on the edict; player is the Galaxy player number, which is also the selection bit. */
extern void (*sc2_galaxy_unit_select)(void *ent, int player, bool select);
extern bool (*sc2_galaxy_unit_is_selected)(void *ent, int player);
/* Team-color override index; a negative index restores the owner's color. */
extern void (*sc2_galaxy_unit_team_color)(void *ent, int index);
extern bool (*sc2_galaxy_unit_is_flying)(void *ent);
/* Engine attack cooldown is the live timer used by SC2 weapon dispatch. */
extern float (*sc2_galaxy_unit_weapon_cooldown)(void *ent);
extern void (*sc2_galaxy_unit_set_weapon_cooldown)(void *ent, float seconds);
enum {
    SC2_GALAXY_WEAPON_PERIOD=1, SC2_GALAXY_WEAPON_RANGE,
    SC2_GALAXY_WEAPON_DAMAGE, SC2_GALAXY_WEAPON_TARGET_PLANE
};
extern bool (*sc2_galaxy_unit_weapon_query)(void *ent, int index, int query,
                                            int argument, bool maximum, float *value);
extern bool (*sc2_galaxy_weapon_exists)(cstring_t weapon_link);
extern bool (*sc2_galaxy_unit_threatens)(void *attacker, void *target, cstring_t alternate_type);
extern uint64_t (*sc2_galaxy_unit_filter_flags)(void *ent);
extern bool (*sc2_galaxy_unit_test_flag)(cstring_t type,int index);
extern bool (*sc2_galaxy_unit_test_attribute)(cstring_t type,int index);
extern cstring_t (*sc2_galaxy_map_name)(void);
extern bool (*sc2_galaxy_unit_type_exists)(cstring_t type);
extern uint32_t (*sc2_galaxy_tech_reverse_count)(bool upgrade,cstring_t id);
extern bool (*sc2_galaxy_tech_reverse_command)(bool upgrade,cstring_t id,uint32_t index,char *ability,size_t cap,int32_t *command);
enum { SC2_GALAXY_UNIT_FLAG_AI_CHANGELING = 55 };
/* UnitTransformUnit — change a unit to a new catalog type; returns false if unknown. */
extern bool (*sc2_galaxy_unit_transform)(void *ent, cstring_t newType);
extern bool (*sc2_galaxy_unit_harvest)(void *ent, int resource_kind, bool *harvesting, float *carried);

typedef struct {
    float properties[16]; uint32_t states, alliances[32];
    int difficulty, type, color_index; bool active;
} sc2PlayerState_t;
extern sc2PlayerState_t sc2_players[32];

typedef struct {
    int32_t test_config_type;
    bool test_map, test_map_auto, examinable, online, transition_map, blizzard_map;
    uint32_t data_fully_downloaded_players;
} sc2GalaxySessionContext_t;
void galaxy_set_session_context(sc2GalaxySessionContext_t const *context);

/* Debug-only state inspection for bounded cinematic traces. */
extern void *sc2_gunits[];
extern uint32_t sc2_gunit_n;

void galaxy_combat_damage(jass_t *vm, void *source, void *target, float damage,
                          bool shields_changed, bool life_changed, bool died);
void galaxy_unit_selection_changed(jass_t *vm, void *unit, int player, bool selected);
void galaxy_player_property_changed(jass_t *vm, int player, int property, float value);

#endif
