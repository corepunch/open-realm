/* Generic opt-in check for the authored InitMap path of a staged retail map. */
#include "shared/test.h"

static bool sc2_retail_startup_vm_is_clean(jass_t *vm) {
    if (!vm) {
        fprintf(stderr, "sc2_retail_startup: Galaxy VM was not created\n");
        return false;
    }
    if (!jass_hasfunction(vm, "InitMap")) {
        fprintf(stderr, "sc2_retail_startup: authored InitMap is missing\n");
        return false;
    }

    bool clean = true;
    if (jass_rterror_pending(vm)) {
        fprintf(stderr, "sc2_retail_startup: InitMap startup error: %s\n",
                jass_rterror_message(vm));
        clean = false;
    }

    uint32_t missing = jass_missingcount(vm);
    for (uint32_t i = 0; i < missing; i++) {
        fprintf(stderr, "sc2_retail_startup: unresolved runtime function: %s\n",
                jass_missingname(vm, i));
        clean = false;
    }
    return clean;
}

TEST(sc2_retail_startup, selected_authored_initmap_finishes_cleanly) {
    T_ASSERT(sc2_retail_startup_vm_is_clean(sc2_level.vm));
}

TEST(sc2_retail_mapinit, selected_authored_callbacks_finish_cleanly) {
    jass_t *vm = sc2_level.vm;
    bool clean_before = sc2_retail_startup_vm_is_clean(vm);
    T_ASSERT(clean_before);
    if (!clean_before || !vm || !jass_hasfunction(vm, "InitMap")) return;

    sc2GalaxyMapInitStatus_t status = galaxy_mapinit_status();
    if (status.registered == 0) {
        fprintf(stderr, "sc2_retail_mapinit: selected map registered no MapInit callbacks\n");
        T_ASSERT(status.registered > 0);
        return;
    }

    /* A completed normal client startup is valid coverage. Never fire a
     * second time; validate the result that the host recorded. */
    if (status.attempted) {
        fprintf(stderr, "sc2_retail_mapinit: MapInit already attempted (%u/%u callbacks)\n",
                status.fired, status.registered);
    } else {
        uint32_t missing_before = jass_missingcount(vm);
        galaxy_fire_mapinit(vm);
        T_EQ(jass_missingcount(vm), missing_before);
        status = galaxy_mapinit_status();
    }

    T_EQ(status.fired, status.registered);
    T_ASSERT(status.first_error[0] == '\0');
    if (status.first_error[0])
        fprintf(stderr, "sc2_retail_mapinit: first callback error: %s\n", status.first_error);
    T_ASSERT(sc2_retail_startup_vm_is_clean(vm));
}

TEST(sc2_retail_startup, vm_faults_are_rejected) {
    /* A failed selected-map load means no Galaxy host was installed. Preserve
     * that failure in this test and avoid creating a VM without JASSHOST. */
    T_NOT_NULL(sc2_level.vm);
    if (!sc2_level.vm) return;
    jass_t *vm = jass_newstate();
    T_NOT_NULL(vm);
    if (!vm) return;

    char script[] = "void InitMap() {}";
    T_ASSERT(jass_dobuffer_ex(vm, script, JASS_MODE_GALAXY));
    T_ASSERT(sc2_retail_startup_vm_is_clean(vm));

    jass_callbyname(vm, "MissingStartupFunction", false);
    T_ASSERT(jass_rterror_pending(vm));
    T_ASSERT(jass_missingcount(vm) > 0);
    T_ASSERT(!sc2_retail_startup_vm_is_clean(vm));
    jass_rterror_clear(vm);
    jass_close(vm);
}
