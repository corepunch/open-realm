/* Galaxy integer-loop state is owned by the active JASS thread/coroutine. */
#ifndef SC2_GALAXY_ITERATION_H
#define SC2_GALAXY_ITERATION_H

#include <stdlib.h>
#include <string.h>


typedef struct {
    int32_t current;
    int32_t end;
    bool done;
} sc2GalaxyIntLoopFrame_t;
typedef struct sc2GLoop_s sc2GLoop_t;

/* jass_threaddata has a single owner slot. Keep loop and DataTable state in
 * this shared per-thread object rather than installing independent owners. */
typedef struct sc2GalaxyThreadData_s {
    sc2GalaxyIntLoopFrame_t int_loop;
    bool int_loop_active;
    sc2GLoop_t *unit_group_loop;
    sc2GLoop_t *player_group_loop;
    void (*group_loops_destroy)(struct sc2GalaxyThreadData_s *);
    void *datatable;
    void (*datatable_destroy)(void *);
    struct sc2GalaxyThreadData_s *next;
} sc2GalaxyThreadData_t;
static sc2GalaxyThreadData_t *sc2_galaxy_threads;

static void sc2_galaxy_thread_data_destroy(void *ptr) {
    sc2GalaxyThreadData_t *data = ptr;
    if (!data) return;
    sc2GalaxyThreadData_t **link = &sc2_galaxy_threads;
    while (*link && *link != data) link = &(*link)->next;
    if (*link == data) *link = data->next;
    if (data->datatable && data->datatable_destroy)
        data->datatable_destroy(data->datatable);
    if (data->group_loops_destroy) data->group_loops_destroy(data);
    free(data);
}

static sc2GalaxyThreadData_t *sc2_galaxy_thread_data(jass_t *j, bool create) {
    sc2GalaxyThreadData_t *data = jass_threaddata(j, NULL, NULL);
    if (data || !create) return data;
    data = calloc(1, sizeof(*data));
    if (!data) {
        jass_rterror(j, "Galaxy thread state allocation failed");
        return NULL;
    }
    sc2GalaxyThreadData_t *installed = jass_threaddata(j, data, sc2_galaxy_thread_data_destroy);
    if (installed != data) { free(data); return installed; }
    data->next = sc2_galaxy_threads;
    sc2_galaxy_threads = data;
    return data;
}

static void sc2_galaxy_thread_data_reset(void) {
    for (sc2GalaxyThreadData_t *data = sc2_galaxy_threads; data; data = data->next) {
        data->int_loop_active = false;
        memset(&data->int_loop, 0, sizeof(data->int_loop));
        if (data->group_loops_destroy) data->group_loops_destroy(data);
        data->group_loops_destroy = NULL;
    }
}

static sc2GalaxyIntLoopFrame_t *sc2_galaxy_int_loop_current(jass_t *j) {
    sc2GalaxyThreadData_t *data = sc2_galaxy_thread_data(j, false);
    if (!data || !data->int_loop_active) {
        jass_rterror(j, "IntLoop operation without IntLoopBegin");
        return NULL;
    }
    return &data->int_loop;
}

static uint32_t sc2_IntLoopBegin(jass_t *j) {
    int32_t const start = jass_checkinteger(j, 1);
    int32_t const end = jass_checkinteger(j, 2);
    sc2GalaxyThreadData_t *data = sc2_galaxy_thread_data(j, true);
    if (!data) return 0;
    if (data->int_loop_active) {
        jass_rterror(j, "Nested IntLoop is not supported");
        return 0;
    }
    data->int_loop_active = true;
    data->int_loop = (sc2GalaxyIntLoopFrame_t){
        .current = start, .end = end, .done = start > end
    };
    return 0;
}

static uint32_t sc2_IntLoopDone(jass_t *j) {
    sc2GalaxyIntLoopFrame_t *frame = sc2_galaxy_int_loop_current(j);
    return frame ? jass_pushboolean(j, frame->done) : 0;
}

static uint32_t sc2_IntLoopCurrent(jass_t *j) {
    sc2GalaxyIntLoopFrame_t *frame = sc2_galaxy_int_loop_current(j);
    return frame ? jass_pushinteger(j, frame->current) : 0;
}

static uint32_t sc2_IntLoopStep(jass_t *j) {
    sc2GalaxyIntLoopFrame_t *frame = sc2_galaxy_int_loop_current(j);
    if (!frame) return 0;
    if (frame->done) {
        jass_rterror(j, "IntLoopStep after IntLoopDone");
        return 0;
    }
    if (frame->current == frame->end) {
        frame->done = true;
    } else {
        /* current < end while active, so increment cannot overflow. */
        frame->current++;
    }
    return 0;
}

static uint32_t sc2_IntLoopEnd(jass_t *j) {
    sc2GalaxyThreadData_t *data = sc2_galaxy_thread_data(j, false);
    if (!data || !data->int_loop_active) {
        jass_rterror(j, "IntLoopEnd without IntLoopBegin");
        return 0;
    }
    data->int_loop_active = false;
    memset(&data->int_loop, 0, sizeof(data->int_loop));
    return 0;
}

#endif /* SC2_GALAXY_ITERATION_H */
