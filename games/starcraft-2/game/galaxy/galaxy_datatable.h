/* Native Galaxy DataTable storage. */
#ifndef SC2_GALAXY_DATATABLE_H
#define SC2_GALAXY_DATATABLE_H

typedef struct sc2DataValue_s {
    char *name;
    int32_t type;
    union { int32_t integer; float number; handle_t handle; } value;
    handle_t handle_ref;
    char *string;
} sc2DataValue_t;
typedef struct sc2DataTable_s {
    sc2DataValue_t *values;
    uint32_t count, capacity;
    struct sc2DataTable_s *next;
} sc2DataTable_t;
typedef struct sc2DataVM_s { sc2DataTable_t global; } sc2DataVM_t;
static sc2DataTable_t *sc2_data_tables;
static sc2DataTable_t *sc2_data_event_overlay;
static void sc2_datatable_register(sc2DataTable_t *t) { t->next = sc2_data_tables; sc2_data_tables = t; }
static void sc2_datatable_unregister(sc2DataTable_t *t) {
    sc2DataTable_t **link = &sc2_data_tables;
    while (*link && *link != t) link = &(*link)->next;
    if (*link) *link = t->next;
    t->next = NULL;
}

static void sc2_datatable_clear(sc2DataTable_t *t) {
    if (!t) return;
    sc2DataTable_t *next = t->next;
    for (uint32_t i = 0; i < t->count; i++) {
        sc2DataValue_t *v = &t->values[i];
        free(v->name);
        free(v->string);
        if (v->handle_ref) jass_releaseownedhandle(v->handle_ref, v->value.handle);
    }
    free(t->values);
    memset(t, 0, sizeof(*t));
    t->next = next;
}
static void sc2_datatables_reset(void) {
    for (sc2DataTable_t *t = sc2_data_tables; t; t = t->next) sc2_datatable_clear(t);
}
static void sc2_datatable_destroy(void *data) {
    sc2DataTable_t *t = data;
    if (!t) return;
    sc2_datatable_unregister(t);
    sc2_datatable_clear(t);
    free(t);
}
static void sc2_datavm_destroy(void *data) {
    sc2DataVM_t *vm = data;
    if (!vm) return;
    sc2_datatable_unregister(&vm->global);
    sc2_datatable_clear(&vm->global);
    free(vm);
}
static sc2DataVM_t *sc2_data_vm(jass_t *j) {
    sc2DataVM_t *vm = jass_vmdata(j, NULL, NULL);
    if (!vm) {
        vm = calloc(1, sizeof(*vm));
        if (!vm) { jass_rterror(j, "DataTable VM allocation failed"); return NULL; }
        vm = jass_vmdata(j, vm, sc2_datavm_destroy);
        if (vm) sc2_datatable_register(&vm->global);
    }
    return vm;
}
static sc2DataTable_t *sc2_datatable_local(jass_t *j) {
    if (sc2_data_event_overlay) return sc2_data_event_overlay;
    sc2GalaxyThreadData_t *thread = sc2_galaxy_thread_data(j, false);
    sc2DataTable_t *t = thread ? thread->datatable : NULL;
    if (!t) {
        thread = sc2_galaxy_thread_data(j, true);
        if (!thread) return NULL;
        t = calloc(1, sizeof(*t));
        if (!t) { jass_rterror(j, "DataTable thread allocation failed"); return NULL; }
        thread->datatable = t;
        thread->datatable_destroy = sc2_datatable_destroy;
        sc2_datatable_register(t);
    }
    return t;
}
static sc2DataTable_t *sc2_datatable(jass_t *j) {
    if (jass_checkboolean(j, 1)) {
        sc2DataVM_t *vm = sc2_data_vm(j);
        return vm ? &vm->global : NULL;
    }
    return sc2_datatable_local(j);
}
static bool sc2_data_copy_value(sc2DataTable_t *dst, sc2DataValue_t const *src) {
    if (dst->count == dst->capacity) {
        uint32_t cap = dst->capacity ? dst->capacity * 2 : 8;
        sc2DataValue_t *p = realloc(dst->values, (size_t)cap * sizeof(*p));
        if (!p) return false;
        dst->values = p; dst->capacity = cap;
    }
    sc2DataValue_t *v = &dst->values[dst->count]; memset(v, 0, sizeof(*v));
    v->name = strdup(src->name);
    if (src->string) v->string = strdup(src->string);
    if (!v->name || (src->string && !v->string)) { free(v->name); free(v->string); return false; }
    v->type = src->type; v->value = src->value;
    v->handle_ref = src->handle_ref ? jass_retainownedref(src->handle_ref) : NULL;
    if (src->handle_ref && !v->handle_ref) { free(v->name); free(v->string); return false; }
    dst->count++;
    return true;
}
static bool sc2_datatable_copy(sc2DataTable_t *dst, sc2DataTable_t const *src) {
    for (uint32_t i = 0; i < src->count; i++)
        if (!sc2_data_copy_value(dst, &src->values[i])) return false;
    return true;
}
static void sc2_datatable_free_copy(sc2DataTable_t *t) {
    for (uint32_t i = 0; i < t->count; i++) {
        free(t->values[i].name); free(t->values[i].string);
        if (t->values[i].handle_ref) jass_releaseownedhandle(t->values[i].handle_ref, t->values[i].value.handle);
    }
    free(t->values); memset(t, 0, sizeof(*t));
}
static sc2DataValue_t *sc2_data_find(sc2DataTable_t *t, cstring_t n) {
    if (!t) return NULL;
    for (uint32_t i = 0; i < t->count; i++) if (!strcmp(t->values[i].name, n)) return &t->values[i];
    return NULL;
}
static sc2DataValue_t *sc2_data_put(jass_t *j, int type) {
    sc2DataTable_t *t = sc2_datatable(j);
    cstring_t n = jass_checkstring(j, 2);
    if (!t) return NULL;
    if (!n) n = "";
    sc2DataValue_t *v = sc2_data_find(t, n);
    if (!v) {
        if (t->count == t->capacity) {
            uint32_t cap = t->capacity ? t->capacity * 2 : 8;
            sc2DataValue_t *p = realloc(t->values, (size_t)cap * sizeof(*p));
            if (!p) { jass_rterror(j, "DataTable allocation failed"); return NULL; }
            t->values = p; t->capacity = cap;
        }
        v = &t->values[t->count];
        memset(v, 0, sizeof(*v));
        v->name = strdup(n);
        if (!v->name) { jass_rterror(j, "DataTable key allocation failed"); return NULL; }
        t->count++;
    } else {
        free(v->string); v->string = NULL;
        if (v->handle_ref) jass_releaseownedhandle(v->handle_ref, v->value.handle);
        memset(&v->value, 0, sizeof(v->value)); v->handle_ref = NULL;
    }
    v->type = type;
    return v;
}
static sc2DataValue_t *sc2_data_get(jass_t *j, int type) {
    cstring_t n = jass_checkstring(j, 2);
    sc2DataValue_t *v = sc2_data_find(sc2_datatable(j), n ? n : "");
    return v && v->type == type ? v : NULL;
}
static uint32_t sc2_DataTableClear(jass_t *j) { sc2_datatable_clear(sc2_datatable(j)); return 0; }
static uint32_t sc2_DataTableValueCount(jass_t *j) { sc2DataTable_t *t = sc2_datatable(j); return jass_pushinteger(j, t ? (int32_t)t->count : 0); }
static uint32_t sc2_DataTableValueName(jass_t *j) {
    sc2DataTable_t *t = sc2_datatable(j); int32_t i = jass_checkinteger(j, 2);
    return t && i >= 0 && (uint32_t)i < t->count ? jass_pushstring(j, t->values[i].name) : jass_pushnull(j);
}
static uint32_t sc2_DataTableValueExists(jass_t *j) {
    cstring_t n = jass_checkstring(j, 2);
    return jass_pushboolean(j, sc2_data_find(sc2_datatable(j), n ? n : "") != NULL);
}
static uint32_t sc2_DataTableValueType(jass_t *j) {
    cstring_t n = jass_checkstring(j, 2); sc2DataValue_t *v = sc2_data_find(sc2_datatable(j), n ? n : "");
    return jass_pushinteger(j, v ? v->type : -1);
}
static uint32_t sc2_DataTableValueRemove(jass_t *j) {
    sc2DataTable_t *t = sc2_datatable(j); cstring_t n = jass_checkstring(j, 2);
    if (!t) return 0;
    for (uint32_t i = 0; i < t->count; i++) if (!strcmp(t->values[i].name, n ? n : "")) {
        sc2DataValue_t *v = &t->values[i]; free(v->name); free(v->string);
        if (v->handle_ref) jass_releaseownedhandle(v->handle_ref, v->value.handle);
        memmove(v, v + 1, (t->count - i - 1) * sizeof(*v)); t->count--; break;
    }
    return 0;
}
#define SC2_DT_INT(Name,Type) \
static uint32_t sc2_DataTableSet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_put(j,Type); if(v)v->value.integer=jass_checkinteger(j,3); return 0; } \
static uint32_t sc2_DataTableGet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_get(j,Type); return jass_pushinteger(j,v?v->value.integer:0); }
#define SC2_DT_BOOL(Name,Type) \
static uint32_t sc2_DataTableSet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_put(j,Type); if(v)v->value.integer=jass_checkboolean(j,3); return 0; } \
static uint32_t sc2_DataTableGet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_get(j,Type); return jass_pushboolean(j,v&&v->value.integer); }
#define SC2_DT_HANDLE(Name,Type,Handle) \
static uint32_t sc2_DataTableSet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_put(j,Type); if(v){v->value.handle=jass_checkhandle(j,3,#Handle);v->handle_ref=jass_retainownedhandle(j,3);} return 0; } \
static uint32_t sc2_DataTableGet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_get(j,Type); return v&&v->handle_ref?jass_pushownedalias(j,v->handle_ref,v->value.handle,#Handle):jass_pushlighthandle(j,v?v->value.handle:NULL,#Handle); }
#define SC2_DT_STRING(Name,Type) \
static uint32_t sc2_DataTableSet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_put(j,Type); cstring_t s=jass_checkstring(j,3); if(v&&s){v->string=strdup(s);if(!v->string)jass_rterror(j,"DataTable string allocation failed");} return 0; } \
static uint32_t sc2_DataTableGet##Name(jass_t *j) { sc2DataValue_t *v=sc2_data_get(j,Type); return v&&v->string?jass_pushstring(j,v->string):jass_pushstring(j,""); }
SC2_DT_HANDLE(AbilCmd,0,abilcmd)
SC2_DT_HANDLE(Actor,1,actor)
SC2_DT_HANDLE(ActorScope,2,actorscope)
SC2_DT_HANDLE(AIFilter,3,aifilter)
SC2_DT_HANDLE(Bank,4,bank)
SC2_DT_BOOL(Bool,5)
SC2_DT_INT(Byte,6)
SC2_DT_HANDLE(CameraInfo,7,camerainfo)
SC2_DT_INT(Cinematic,8)
SC2_DT_INT(Color,9)
SC2_DT_INT(Control,10)
SC2_DT_INT(Conversation,11)
SC2_DT_INT(Dialog,13)
SC2_DT_HANDLE(Doodad,14,doodad)
static uint32_t sc2_DataTableSetFixed(jass_t *j) { sc2DataValue_t *v=sc2_data_put(j,15); if(v)v->value.number=jass_checknumber(j,3); return 0; }
static uint32_t sc2_DataTableGetFixed(jass_t *j) { sc2DataValue_t *v=sc2_data_get(j,15); return jass_pushnumber(j,v?v->value.number:0); }
SC2_DT_HANDLE(GenericHandle,16,generichandle)
SC2_DT_INT(Int,17)
SC2_DT_HANDLE(Marker,18,marker)
SC2_DT_INT(Objective,19)
SC2_DT_HANDLE(Order,20,order)
SC2_DT_INT(Ping,21)
SC2_DT_INT(Planet,22)
SC2_DT_HANDLE(PlayerGroup,23,playergroup)
SC2_DT_HANDLE(Point,24,point)
SC2_DT_INT(Portrait,25)
SC2_DT_HANDLE(Region,26,region)
SC2_DT_INT(Reply,27)
SC2_DT_HANDLE(Revealer,28,revealer)
SC2_DT_HANDLE(Sound,29,sound)
SC2_DT_HANDLE(SoundLink,30,soundlink)
SC2_DT_STRING(String,31)
SC2_DT_STRING(Text,32)
SC2_DT_HANDLE(Timer,33,timer)
SC2_DT_INT(Transmission,34)
SC2_DT_HANDLE(TransmissionSource,35,transmissionsource)
SC2_DT_HANDLE(Trigger,36,trigger)
SC2_DT_HANDLE(Unit,37,unit)
SC2_DT_HANDLE(UnitFilter,38,unitfilter)
SC2_DT_HANDLE(UnitGroup,39,unitgroup)
SC2_DT_HANDLE(UnitRef,40,unitref)
SC2_DT_HANDLE(Wave,41,wave)
SC2_DT_HANDLE(WaveInfo,42,waveinfo)
SC2_DT_HANDLE(WaveTarget,43,wavetarget)
#undef SC2_DT_INT
#undef SC2_DT_BOOL
#undef SC2_DT_HANDLE
#undef SC2_DT_STRING
#endif
