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

TEST(sc2_retail_startup, vm_faults_are_rejected) {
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
