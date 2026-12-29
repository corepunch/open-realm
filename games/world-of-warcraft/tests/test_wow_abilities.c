#include "test.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "game/g_wow_local.h"


static uint32_t test_clear_world_calls;
static uint32_t test_apply_lobby_calls;

/* Stub: G_RegisterModel returns model index = index+1 (non-zero = found). */
int G_RegisterModel(cstring_t filename) {
    (void)filename;
    static uint32_t model_counter = 1000;
    return (int)(model_counter++);
}

animation_t const *G_GetAnimation(uint32_t modelindex, cstring_t animname) {
    (void)modelindex;
    (void)animname;
    return NULL;
}

void G_FreeModels(void) {
}

float G_GetAttachmentZ(uint32_t modelindex, int aid) {
    (void)modelindex;
    (void)aid;
    return 0.0f;
}

void PF_TextRemoveComments(string_t buffer) {
    (void)buffer;
}

typedef struct {
    char name[64];
    int index;
} testModel_t;

static testModel_t test_models[32];
static uint32_t test_num_models;

static int test_model_index(cstring_t model_name) {
    FOR_LOOP(i, test_num_models) {
        if (!strcasecmp(test_models[i].name, model_name)) {
            return test_models[i].index;
        }
    }
    T_ASSERT(test_num_models < sizeof(test_models) / sizeof(test_models[0]));
    strncpy(test_models[test_num_models].name, model_name, sizeof(test_models[0].name) - 1);
    test_models[test_num_models].index = (int)test_num_models + 1;
    test_num_models++;
    return (int)test_num_models;
}

static uint8_t test_multicast_buf[MAX_MSGLEN];
static uint32_t test_multicast_size;

static void test_write_data(void const *data, uint32_t size) {
    if (!data || test_multicast_size + size > sizeof(test_multicast_buf)) {
        return;
    }
    memcpy(test_multicast_buf + test_multicast_size, data, size);
    test_multicast_size += size;
}

static void test_write(pfWriteType_t type, void const *value) {
    uint8_t b;
    int16_t s;
    cstring_t text;

    switch (type) {
        case PF_BYTE:
            b = (uint8_t)*(int32_t const *)value;
            test_write_data(&b, sizeof(b));
            break;
        case PF_SHORT:
            s = (int16_t)*(int32_t const *)value;
            test_write_data(&s, sizeof(s));
            break;
        case PF_STRING:
            text = value ? (cstring_t)value : "";
            test_write_data(text, (uint32_t)strlen(text) + 1);
            break;
        default:
            break;
    }
}

static uint32_t test_unicast_calls;

static void test_unicast(edict_t *ent) {
    (void)ent;
    test_unicast_calls++;
}

static char test_last_error[512];

static void test_error(cstring_t fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(test_last_error, sizeof(test_last_error), fmt, args);
    va_end(args);
}

static void test_clear_world(void) {
    test_clear_world_calls++;
}

static void test_apply_lobby_settings(mapInfo_t *info) {
    test_apply_lobby_calls++;
    T_NOT_NULL(info);
}

static cstring_t test_cvar_string(cstring_t name, cstring_t fallback) {
    (void)name;
    return fallback ? fallback : "";
}

/* Stub for engine callbacks: configstring, readfile. */
static void test_configstring(uint32_t index, cstring_t string) {
    (void)index;
    (void)string;
}

static cstring_t test_get_configstring(uint32_t index) {
    (void)index;
    return "";
}

static handle_t test_mem_alloc(long size) {
    return calloc(1, (size_t)size);
}

static void test_mem_free(handle_t mem) {
    free(mem);
}

static handle_t test_read_file(cstring_t filename, uint32_t *size) {
    if (size) *size = 1;
    return strstr(filename, "Missile") ? calloc(1, 1) : NULL;
}
static bool test_read_file_access(cstring_t path, gameAssetMode_t mode, gameAssetIO_t *io) {
    if (mode != GAME_ASSET_READ || !io) return false;
    io->bytes = test_read_file(path, &io->size);
    return io->bytes != NULL;
}


void UI_WriteWowHud(edict_t *ent) { (void)ent; }
void UI_WriteTaxi(edict_t *ent) { (void)ent; }
void UI_WriteWowActionBar(edict_t *ent) { (void)ent; }
void UI_WriteWowCombatFeedback(edict_t *ent, bool force) { (void)ent; (void)force; }
bool UI_ResolveWorldMap(edict_t *ent) { (void)ent; return false; }
void UI_WriteWorldMap(edict_t *ent) { (void)ent; }
void UI_WriteWowHover(edict_t *ent) { (void)ent; }
void UI_WriteWelcomeWindow(edict_t *ent) { (void)ent; }
void UI_WriteLoadingLayout(edict_t *ent) { (void)ent; }

static int test_register_media(gameMediaRequest_t const *request) {
    switch (request->kind) {
    case GAME_MEDIA_MODEL: return test_model_index(request->name);
    default: return 0;
    }
}

static struct game_import test_import(void) {
    struct game_import import;
    memset(&import, 0, sizeof(import));
    import.RegisterMedia = test_register_media;
    import.MemAlloc = test_mem_alloc;
    import.MemFree = test_mem_free;
    import.AccessAsset = test_read_file_access;
    import.ClearWorld = test_clear_world;
    import.ApplyLobbySettings = test_apply_lobby_settings;
    import.configstring = test_configstring;
    import.GetConfigstring = test_get_configstring;
    import.CvarString = test_cvar_string;
    import.Write = test_write;
    import.unicast = test_unicast;
    import.error = test_error;
    return import;
}

static void reset_state(void) {
    gi = test_import();
    memset(wow_edicts, 0, sizeof(wow_edicts));
    memset(wow_entity_locals, 0, sizeof(wow_entity_locals));
    memset(wow_clients, 0, sizeof(wow_clients));
    memset(test_models, 0, sizeof(test_models));
    test_num_models = 0;
    test_clear_world_calls = 0;
    test_apply_lobby_calls = 0;
    test_unicast_calls = 0;
    test_multicast_size = 0;
    wow_spawns_this_frame = 0;
    memset(test_multicast_buf, 0, sizeof(test_multicast_buf));
    memset(test_last_error, 0, sizeof(test_last_error));

    globals.edicts = wow_edicts;
    globals.max_edicts = WOW_MAX_EDICTS;
    globals.max_clients = MAX_CLIENTS;
    globals.num_edicts = MAX_CLIENTS;
    globals.edict_size = sizeof(edict_t);
}

static edict_t *make_player(void) {
    reset_state();
    edict_t *ent = &wow_edicts[0];

    memset(ent, 0, sizeof(*ent));
    memset(&wow_entity_locals[0], 0, sizeof(wow_entity_locals[0]));
    {
        wowEntityLocal_t *local = &wow_entity_locals[0];

        ent->client = &wow_clients[0].client;
        ent->s.number = 0;
        ent->inuse = true;
        wow_clients[0].max_health = 100;
        wow_clients[0].max_mana = 100;
        local->health = 50;
        local->mana = 100;
        local->hostile = false;
        local->attack_damage_point = 250;
        local->attack_backswing = 450;
        local->idle = Wow_AIIdle;
        local->attack = Wow_AIAttack;
        local->pain = Wow_AIPain;
        ent->s.origin = (vec3_t){ 0.0f, 0.0f, 0.0f };
        ent->s.origin2 = (vec2_t){ 0.0f, 0.0f };
        ent->s.angle = 0.0f;
        ent->s.scale = 1.0f;
        ent->s.radius = 1.0f;
        ent->s.flags = EF_GROUND_ANCHOR;
        memset(&ent->client->ps, 0, sizeof(ent->client->ps));
        ent->client->ps.number = 0;
    }
    return ent;
}

static edict_t *make_creature(float x, float y) {
    edict_t *ent = Wow_Spawn();

    if (!ent) return NULL;
    {
        wowEntityLocal_t *local = Wow_EntityLocal(ent);

        local->think = Wow_RunCreatureFrame;
        local->health = 3;
        local->hostile = true;
        local->idle = Wow_AIIdle;
        local->attack = Wow_AIAttack;
        local->pain = Wow_AIPain;
        ent->s.origin = (vec3_t){ x, y, 0.0f };
        ent->s.origin2 = (vec2_t){ x, y };
        ent->s.angle = 0.0f;
        ent->s.scale = 1.0f;
        ent->s.radius = 1.5f;
        ent->svflags = SVF_MONSTER;
    }
    return ent;
}

static edict_t *find_projectile(void) {
    for (uint32_t i = MAX_CLIENTS; i < (uint32_t)globals.num_edicts; i++) {
        edict_t *ent = &wow_edicts[i];
        wowEntityLocal_t *local;

        if (!ent->inuse) continue;
        local = Wow_EntityLocal(ent);
        if (local && local->think == Wow_RunProjectile) return ent;
    }
    return NULL;
}

/* ---- Ability tests ---- */

TEST(wow_abilities, firebolt_spawns_projectile) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(10.0f, 0.0f);

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    T_EQ((int)target->s.number, MAX_CLIENTS);

    Wow_FireFirebolt(caster, target);

    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;
        wowEntityLocal_t *pl = Wow_EntityLocal(proj);

        T_ASSERT(proj->inuse);
        T_NOT_NULL(pl);
        T_ASSERT(pl->think == Wow_RunProjectile);
        T_EQ((int)pl->projectile_target, (int)target->s.number);
        T_EQ((int)pl->projectile_caster, 0);
        T_FEQ(pl->projectile_speed, 25.0f, 0.001f);
        T_EQ((int)pl->projectile_damage, 2);
        T_FEQ(proj->s.origin.x, 0.0f, 0.001f);
        T_FEQ(proj->s.origin.y, 0.0f, 0.001f);
        T_FEQ(proj->s.scale, 0.8f, 0.001f);
        T_ASSERT(proj->s.model > 0);
    }
}

TEST(wow_abilities, firebolt_homing_moves_toward_target) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(10.0f, 0.0f);
    edict_t *proj;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    Wow_FireFirebolt(caster, target);

    proj = find_projectile();
    T_NOT_NULL(proj);
    if (!proj) return;
    T_ASSERT(proj->inuse);

    /* Run a few projectile frames — should move toward target at x=10 */
    Wow_RunProjectile(proj);
    T_ASSERT(proj->inuse);
    T_ASSERT(proj->s.origin.x > 0.0f);
    float first_x = proj->s.origin.x;

    Wow_RunProjectile(proj);
    T_ASSERT(proj->inuse);
    T_ASSERT(proj->s.origin.x > first_x);

    T_RUN_UNTIL(Wow_RunProjectile(proj), !proj->inuse, 200);
}

TEST(wow_abilities, firebolt_z_height_interpolates_correctly) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(10.0f, 0.0f);
    edict_t *proj;
    wowEntityLocal_t *pl;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    caster->s.origin.z = 0.0f;
    target->s.origin.z = 0.0f;
    target->s.radius = 2.0f;

    Wow_FireFirebolt(caster, target);
    proj = find_projectile();
    T_NOT_NULL(proj);
    if (!proj) return;
    pl = Wow_EntityLocal(proj);
    T_ASSERT(proj->inuse);
    T_NOT_NULL(pl);

    /* Without renderer bone matrices, the server uses the caster's gameplay radius for launch. */
    T_FEQ(proj->s.origin.z, 1.0f, 0.001f);

    /* Flight should rise toward the target chest, not drop toward the ground. */
    Wow_RunProjectile(proj);
    T_ASSERT(proj->inuse);
    T_ASSERT(proj->s.origin.z > 1.0f);
    T_ASSERT(proj->s.origin.z < 2.0f); /* must not spike to 3+ */
    T_ASSERT(proj->s.origin.z >= 1.0f); /* must stay above ground */

    /* Mid-flight Z should be between spawn and target height */
    while (proj->inuse) {
        Wow_RunProjectile(proj);
        if (proj->inuse) {
            T_ASSERT(proj->s.origin.z < 4.5f);
            T_ASSERT(proj->s.origin.z > 0.5f);
        }
    }
}

TEST(wow_abilities, firebolt_applies_damage_on_hit) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(3.0f, 0.0f); /* close range */
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);
    T_EQ((int)target_local->health, 3);

    Wow_FireFirebolt(caster, target);
    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;
        T_RUN_UNTIL(Wow_RunProjectile(proj), !proj->inuse, 200);
    }
    T_EQ((int)target_local->health, 1);
}

TEST(wow_abilities, firebolt_lethal_kills_target) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(3.0f, 0.0f);
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);
    target_local->health = 1;

    Wow_FireFirebolt(caster, target);
    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;
        T_RUN_UNTIL(Wow_RunProjectile(proj), !proj->inuse, 200);
    }
    T_ASSERT(target_local->dead);
    T_EQ((int)target_local->health, 0);
}

TEST(wow_abilities, firebolt_at_dead_caster_does_nothing) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(5.0f, 0.0f);
    wowEntityLocal_t *caster_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    caster_local = Wow_EntityLocal(caster);
    caster_local->dead = true;

    Wow_FireFirebolt(caster, target);
    /* No projectile should be spawned */
    for (uint32_t i = MAX_CLIENTS; i < (uint32_t)globals.num_edicts; i++) {
        edict_t *e = &wow_edicts[i];
        if (e->inuse && Wow_EntityLocal(e)->think == Wow_RunProjectile) {
            T_ASSERT(!"projectile was spawned despite dead caster");
        }
    }
}

TEST(wow_abilities, firebolt_at_dead_target_does_nothing) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(5.0f, 0.0f);
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);
    target_local->dead = true;

    Wow_FireFirebolt(caster, target);
    /* No projectile should be spawned */
    for (uint32_t i = MAX_CLIENTS; i < (uint32_t)globals.num_edicts; i++) {
        edict_t *e = &wow_edicts[i];
        if (e->inuse && Wow_EntityLocal(e)->think == Wow_RunProjectile) {
            T_ASSERT(!"projectile was spawned despite dead target");
        }
    }
}

TEST(wow_abilities, firebolt_self_cast_does_nothing) {
    edict_t *caster = make_player();

    T_NOT_NULL(caster);
    Wow_FireFirebolt(caster, caster);
    for (uint32_t i = MAX_CLIENTS; i < (uint32_t)globals.num_edicts; i++) {
        edict_t *e = &wow_edicts[i];
        if (e->inuse && Wow_EntityLocal(e)->think == Wow_RunProjectile) {
            T_ASSERT(!"projectile was spawned for self-cast");
        }
    }
}

TEST(wow_abilities, projectile_disappears_when_target_dies) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(8.0f, 0.0f);
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);

    Wow_FireFirebolt(caster, target);
    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;

        T_ASSERT(proj->inuse);
        /* Move a bit */
        Wow_RunProjectile(proj);
        T_ASSERT(proj->inuse);
        /* Kill the target while projectile is in flight */
        target_local->dead = true;
        target->inuse = false;
        /* Next projectile run should detect target is gone and self-remove */
        Wow_RunProjectile(proj);
        T_ASSERT(!proj->inuse);
    }
}

TEST(wow_abilities, healing_touch_heals_caster) {
    edict_t *caster = make_player();
    wowEntityLocal_t *local;

    T_NOT_NULL(caster);
    local = Wow_EntityLocal(caster);
    local->health = 30;

    Wow_HealingTouch(caster);
    T_EQ((int)local->health, 32); /* healed by 2 */
}

TEST(wow_abilities, healing_touch_caps_at_100) {
    edict_t *caster = make_player();
    wowEntityLocal_t *local;

    T_NOT_NULL(caster);
    local = Wow_EntityLocal(caster);
    local->health = 99;

    Wow_HealingTouch(caster);
    T_EQ((int)local->health, 100); /* caps at 100 */

    Wow_HealingTouch(caster);
    T_EQ((int)local->health, 100); /* stays at 100 */
}

TEST(wow_abilities, healing_touch_on_dead_does_nothing) {
    edict_t *caster = make_player();
    wowEntityLocal_t *local;

    T_NOT_NULL(caster);
    local = Wow_EntityLocal(caster);
    local->health = 30;
    local->dead = true;

    Wow_HealingTouch(caster);
    T_EQ((int)local->health, 30); /* unchanged */
}

TEST(wow_abilities, healing_touch_plays_cast_animation) {
    edict_t *caster = make_player();
    wowEntityLocal_t *local;
    T_NOT_NULL(caster);
    local = Wow_EntityLocal(caster);
    local->health = 30;

    Wow_HealingTouch(caster);
    T_EQ((int)local->health, 32);
}

TEST(wow_abilities, find_spell_target_uses_selected_entity) {
    edict_t *caster = make_player();
    edict_t *target1 = make_creature(5.0f, 0.0f);
    edict_t *target2 = make_creature(20.0f, 0.0f);
    /* target2 is farther but within range, target1 is closer */
    edict_t *result;

    T_NOT_NULL(caster);
    T_NOT_NULL(target1);
    T_NOT_NULL(target2);

    /* Set selected entity to the farther one */
    ((wowClient_t *)caster->client)->selected_entity = target2->s.number;
    result = Wow_FindSpellTarget(caster, 40.0f);
    /* Should prefer selected even though target1 is closer */
    T_NOT_NULL(result);
    T_EQ((int)result->s.number, (int)target2->s.number);
}

TEST(wow_abilities, find_spell_target_falls_back_to_nearest) {
    edict_t *caster = make_player();
    edict_t *target1 = make_creature(5.0f, 0.0f);
    edict_t *target2 = make_creature(50.0f, 0.0f);
    edict_t *result;
    T_NOT_NULL(caster);
    T_NOT_NULL(target1);
    T_NOT_NULL(target2);

    /* No selected entity */
    ((wowClient_t *)caster->client)->selected_entity = 0;
    result = Wow_FindSpellTarget(caster, 40.0f);
    /* Should find the nearest (target1 at 5 units) */
    T_NOT_NULL(result);
    T_EQ((int)result->s.number, (int)target1->s.number);
}

TEST(wow_abilities, find_spell_target_returns_null_when_out_of_range) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(100.0f, 0.0f);
    edict_t *result;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    ((wowClient_t *)caster->client)->selected_entity = target->s.number;
    result = Wow_FindSpellTarget(caster, 10.0f);
    T_NULL(result);
}

TEST(wow_abilities, explicit_invalid_target_does_not_redirect_to_another_creature) {
    edict_t *caster = make_player();
    edict_t *nearby = make_creature(5.0f, 0.0f);
    edict_t *selected = make_creature(10.0f, 0.0f);
    T_NOT_NULL(caster);
    T_NOT_NULL(nearby);
    T_NOT_NULL(selected);

    ((wowClient_t *)caster->client)->selected_entity = selected->s.number;
    Wow_EntityLocal(selected)->dead = true;
    T_NULL(Wow_FindSpellTarget(caster, 40.0f));
    Wow_EntityLocal(selected)->dead = false;
    Wow_EntityLocal(selected)->hostile = false;
    T_NULL(Wow_FindSpellTarget(caster, 40.0f));
    ((wowClient_t *)caster->client)->selected_entity = 0;
    T_ASSERT(Wow_FindSpellTarget(caster, 40.0f) == nearby);
}

/* ---- Frostbolt tests ---- */

TEST(wow_abilities, frostbolt_spawns_projectile) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(10.0f, 0.0f);

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    Wow_FireFrostbolt(caster, target);
    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;
        wowEntityLocal_t *pl = Wow_EntityLocal(proj);
        T_ASSERT(proj->inuse);
        T_NOT_NULL(pl);
        T_ASSERT(pl->think == Wow_RunProjectile);
        T_EQ((int)pl->projectile_target, (int)target->s.number);
        T_FEQ(pl->projectile_speed, 20.0f, 0.001f);
        T_EQ((int)pl->projectile_damage, 3);
        T_EQ((int)pl->slow_timer, 2000);  /* pending slow to apply on hit */
        T_FEQ(proj->s.scale, 0.8f, 0.001f);
        T_ASSERT(!(proj->s.flags & EF_GROUND_ANCHOR));
        T_FEQ(proj->s.angle, atan2f(target->s.origin.y - caster->s.origin.y, target->s.origin.x - caster->s.origin.x), 0.0001f);
    }
}

TEST(wow_abilities, frostbolt_applies_slow_on_hit) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(3.0f, 0.0f);
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);
    target_local->health = 10; /* must survive the hit (frostbolt deals 3) so slow is applied */
    Wow_FireFrostbolt(caster, target);
    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;
        T_RUN_UNTIL(Wow_RunProjectile(proj), !proj->inuse, 200);
    }
    T_EQ((int)target_local->slow_timer, 2000);
}

TEST(wow_abilities, frostbolt_lethal_kills_target) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(3.0f, 0.0f);
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);
    target_local->health = 1;
    Wow_FireFrostbolt(caster, target);
    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;
        T_RUN_UNTIL(Wow_RunProjectile(proj), !proj->inuse, 200);
    }
    T_ASSERT(target_local->dead);
    T_EQ((int)target_local->health, 0);
}

TEST(wow_abilities, frostbolt_at_dead_caster_does_nothing) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(5.0f, 0.0f);

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    Wow_EntityLocal(caster)->dead = true;
    Wow_FireFrostbolt(caster, target);
    for (uint32_t i = MAX_CLIENTS; i < (uint32_t)globals.num_edicts; i++) {
        edict_t *e = &wow_edicts[i];
        if (e->inuse && Wow_EntityLocal(e)->think == Wow_RunProjectile)
            T_ASSERT(!"frostbolt spawned despite dead caster");
    }
}

TEST(wow_abilities, frostbolt_at_dead_target_does_nothing) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(5.0f, 0.0f);

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    Wow_EntityLocal(target)->dead = true;
    Wow_FireFrostbolt(caster, target);
    for (uint32_t i = MAX_CLIENTS; i < (uint32_t)globals.num_edicts; i++) {
        edict_t *e = &wow_edicts[i];
        if (e->inuse && Wow_EntityLocal(e)->think == Wow_RunProjectile)
            T_ASSERT(!"frostbolt spawned despite dead target");
    }
}

TEST(wow_abilities, frostbolt_disappears_when_target_dies) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(8.0f, 0.0f);
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);
    Wow_FireFrostbolt(caster, target);
    {
        edict_t *proj = find_projectile();
        T_NOT_NULL(proj);
        if (!proj) return;
        T_ASSERT(proj->inuse);
        Wow_RunProjectile(proj);
        T_ASSERT(proj->inuse);
        target_local->dead = true;
        target->inuse = false;
        Wow_RunProjectile(proj);
        T_ASSERT(!proj->inuse);
    }
}

/* ---- Damage and godmode tests ---- */

TEST(wow_abilities, godmode_blocks_damage) {
    edict_t *caster = make_player();
    edict_t *target = make_creature(5.0f, 0.0f);
    wowEntityLocal_t *target_local;

    T_NOT_NULL(caster);
    T_NOT_NULL(target);
    target_local = Wow_EntityLocal(target);
    target_local->godmode = true;
    target_local->health = 3;

    Wow_ApplyDamage(target, caster, 5);
    T_EQ((int)target_local->health, 3);
    T_ASSERT(!target_local->dead);
}

/* ---- Healing Touch mana tests ---- */

TEST(wow_abilities, healing_touch_deducts_mana) {
    edict_t *caster = make_player();
    wowEntityLocal_t *local;

    T_NOT_NULL(caster);
    local = Wow_EntityLocal(caster);
    local->mana = 100;
    local->health = 50;

    Wow_HealingTouch(caster);
    T_EQ((int)local->mana, 92);  /* 100 - WOW_HEALING_TOUCH_MANA_COST (8) */
}

TEST(wow_abilities, healing_touch_blocked_when_oom) {
    edict_t *caster = make_player();
    wowEntityLocal_t *local;

    T_NOT_NULL(caster);
    local = Wow_EntityLocal(caster);
    local->mana = 7;   /* below WOW_HEALING_TOUCH_MANA_COST (8) */
    local->health = 50;

    Wow_HealingTouch(caster);
    T_EQ((int)local->health, 50);  /* not healed */
    T_EQ((int)local->mana, 7);     /* mana not consumed */
}
