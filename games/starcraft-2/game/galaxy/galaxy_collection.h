/* Shared mutable collections; handles retain identity, copies own their storage. */
#define SC2_MAX_GROUPS 2048

typedef struct { int32_t *items; int count, capacity; } sc2GGroup_t;
static sc2GGroup_t sc2_unit_groups[SC2_MAX_GROUPS], sc2_player_groups[SC2_MAX_GROUPS];
static int32_t sc2_unit_group_n = 1, sc2_player_group_n = 1;
struct sc2GLoop_s { int kind, index; sc2GGroup_t snapshot; };

static void sc2_group_append(jass_t *j, sc2GGroup_t *g, int32_t value) {
    for (int i = 0; i < g->count; i++) if (g->items[i] == value) return;
    if (g->count == g->capacity) {
        int capacity = g->capacity ? g->capacity * 2 : 8;
        int32_t *items = realloc(g->items, capacity * sizeof(*items));
        if (!items) { jass_rterror(j, "Galaxy collection allocation failed"); return; }
        g->items = items; g->capacity = capacity;
    }
    g->items[g->count++] = value;
}
static void sc2_group_remove(sc2GGroup_t *g, int32_t value) {
    for (int i = 0; i < g->count; i++) if (g->items[i] == value) {
        memmove(g->items + i, g->items + i + 1, (--g->count - i) * sizeof(*g->items)); return;
    }
}
static int32_t sc2_group_new(jass_t *j, sc2GGroup_t *groups, int32_t *count, sc2GGroup_t const *source) {
    if (*count >= SC2_MAX_GROUPS) { jass_rterror(j, "Galaxy group table full"); return 0; }
    int32_t h = (*count)++;
    if (source) for (int i = 0; i < source->count; i++) sc2_group_append(j, &groups[h], source->items[i]);
    return h;
}
static sc2GLoop_t *sc2_loop_current(jass_t *j, int kind) {
    sc2GalaxyThreadData_t *data = sc2_galaxy_thread_data(j, false);
    if (!data) return NULL;
    return kind == 1 ? data->player_group_loop : data->unit_group_loop;
}
static sc2GLoop_t *sc2_loop_require(jass_t *j, int kind) {
    sc2GLoop_t *loop = sc2_loop_current(j, kind);
    if (!loop) jass_rterror(j, "Group loop operation without matching begin");
    return loop;
}
static void sc2_loop_thread_data_destroy(sc2GalaxyThreadData_t *data) {
    sc2GLoop_t *loops[] = { data->unit_group_loop, data->player_group_loop };
    for (uint32_t i = 0; i < 2; i++) if (loops[i]) {
        free(loops[i]->snapshot.items);
        free(loops[i]);
    }
    data->unit_group_loop = data->player_group_loop = NULL;
}
static void sc2_loop_begin(jass_t *j, int kind, sc2GGroup_t const *group) {
    sc2GalaxyThreadData_t *data = sc2_galaxy_thread_data(j, true);
    if (!data) return;
    sc2GLoop_t **slot = kind == 1 ? &data->player_group_loop : &data->unit_group_loop;
    if (*slot) {
        jass_rterror(j, kind == 1 ? "Nested PlayerGroupLoop is not supported" :
                     "Nested UnitGroupLoop is not supported");
        return;
    }
    sc2GLoop_t *loop = calloc(1, sizeof(*loop));
    if (!loop) { jass_rterror(j, "Galaxy loop allocation failed"); return; }
    *slot = loop;
    data->group_loops_destroy = sc2_loop_thread_data_destroy;
    loop->kind = kind;
    if (group) for (int i = 0; i < group->count; i++) sc2_group_append(j, &loop->snapshot, group->items[i]);
}
static void sc2_loop_end(jass_t *j, int kind) {
    sc2GalaxyThreadData_t *data = sc2_galaxy_thread_data(j, false);
    sc2GLoop_t *loop = sc2_loop_current(j, kind);
    if (!loop) { jass_rterror(j, "Group loop operation without matching begin"); return; }
    free(loop->snapshot.items);
    free(loop);
    if (kind == 1) data->player_group_loop = NULL;
    else data->unit_group_loop = NULL;
    if (!data->player_group_loop && !data->unit_group_loop) data->group_loops_destroy = NULL;
}
static void sc2_collections_reset(void) {
    for (int i = 0; i < SC2_MAX_GROUPS; i++) {
        free(sc2_unit_groups[i].items); free(sc2_player_groups[i].items);
    }
    memset(sc2_unit_groups, 0, sizeof(sc2_unit_groups));
    memset(sc2_player_groups, 0, sizeof(sc2_player_groups));
    sc2_unit_group_n = sc2_player_group_n = 1;
}
