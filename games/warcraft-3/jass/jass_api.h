#ifndef jass_api_h
#define jass_api_h

#include "common/shared.h"

KNOWN_AS(jass_s, jass_t);
KNOWN_AS(jass_function, jassFunc_t);
KNOWN_AS(jass_coroutine, jasscoroutine_t);
KNOWN_AS(jass_module, jassModule_t);

typedef uint32_t (*jassCFunction_t)(jass_t *);
typedef bool (*jassSnapshotIo_t)(void *context, void *data, uint32_t size);
typedef void (*jassFunctionTrace_t)(jass_t *vm, handle_t coroutine, cstring_t function,
                                   cstring_t phase);

typedef struct {
    void *context;
    jassSnapshotIo_t transfer;
    void *handles;
} jassSnapshot_t;

struct jass_module {
    cstring_t name;
    jassCFunction_t func;
};

/* Natives whose integer arguments or result are object rawcodes ('hfoo').
 * Scripts see the big-endian value (the original game's convention), the
 * engine keeps its little-endian four-character ids; the VM converts at the
 * native call boundary. Argument n (1-based) is bit n-1, the result is bit 31.
 * Order ids share an integer with rawcodes (a build or train order carries the
 * unit's rawcode): `order_mask` converts only values that cannot be a numeric
 * order id (>= 0x01000000). */
#define JASS_RAWCODE_ARG(n) (1u << ((n) - 1))
#define JASS_RAWCODE_RESULT 0x80000000u
typedef struct {
    cstring_t name;
    uint32_t mask;
    uint32_t order_mask;
} jassRawcode_t;

/* Byte-swap a rawcode between the script (big-endian) and engine (little-endian) form. */
uint32_t jass_rawcode_swap(uint32_t value);

typedef enum {
    JASS_MODE_JASS   = 0,
    JASS_MODE_GALAXY = 1,
} JASSMODE;

/* Forward-declared — WC3 defines playerState_s body; SC2 passes NULL for GetPlayerByNumber */
struct playerState_s;

typedef struct {
    handle_t (*MemAlloc)(long size);
    void   (*MemFree)(handle_t ptr);
    uint32_t  (*GetTime)(void);
    handle_t (*ReadFile)(cstring_t filename, uint32_t *size);
    jassModule_t const *natives;
    jassModule_t const *galaxy_natives;
    jassRawcode_t const *rawcodes; /* terminated by a NULL name */
    struct playerState_s *(*GetPlayerByNumber)(uint32_t number);
    void (*RuntimeError)(cstring_t message);
    bool (*SaveHandle)(cstring_t type, handle_t value, uint32_t *id);
    handle_t (*LoadHandle)(cstring_t type, uint32_t id);
    /* Optional host-side diagnostics for coroutine wake/resume. The VM passes
     * borrowed VM/coroutine handles and the host-owned trigger context. */
    void (*CoroutineTrace)(jass_t *vm, handle_t coroutine, handle_t trigger,
                           cstring_t function, cstring_t phase, uint32_t now,
                           uint32_t wake_time, bool yielded, bool done);
    bool (*TimerCoroutineValid)(handle_t timer, uint32_t generation);
    void (*VariableChanged)(cstring_t name, float before, float after);
    jassFunctionTrace_t FunctionTrace;
    /* Optional single-viewer context; NULL preserves per-player fanout. */
    struct playerState_s *(*SingleViewer)(void);
} jassHost_t;

/* VM lifecycle */
void   jass_sethost(jassHost_t const *host);
jass_t *jass_newstate(void);
void   jass_close(jass_t *j);
bool   jass_dofile(jass_t *j, cstring_t fileName);
bool   jass_dofile_ex(jass_t *j, cstring_t fileName, JASSMODE mode);
bool   jass_dobuffer(jass_t *j, string_t buffer);
bool   jass_dobuffer_ex(jass_t *j, string_t buffer, JASSMODE mode);
bool   jass_hasfunction(jass_t *j, cstring_t name);
void   jass_callbyname(jass_t *j, cstring_t name, bool spawn_coroutine);
void   jass_runevents(jass_t *j);
bool   jass_writesnapshot(jass_t *j, jassSnapshot_t *snapshot);
bool   jass_readsnapshot(jass_t *j, jassSnapshot_t *snapshot);
uint32_t  jass_programidentity(jass_t *j);

/* Heap allocation (via jass_host.MemAlloc/MemFree) */
handle_t jass_alloc(long size);
void   jass_free(handle_t ptr);

/* Return the root VM state (coroutine states share globals with the root). */
jass_t *jass_getroot(jass_t *j);
bool jass_isrunning(jass_t *j);
/* Host-owned data attached to the active execution thread. */
void *jass_threaddata(jass_t *j, void *data, void (*destroy)(void *));
void *jass_vmdata(jass_t *j, void *data, void (*destroy)(void *));
void jass_haltevents(jass_t *j);

/* Runtime error boundary */
void   jass_rterror(jass_t *j, cstring_t message);
bool   jass_rterror_pending(jass_t *j);
cstring_t jass_rterror_message(jass_t *j);
void   jass_rterror_clear(jass_t *j);
/* Unique missing calls persist until VM close, independently of the latest error. */
uint32_t  jass_missingcount(jass_t *j);
cstring_t jass_missingname(jass_t *j, uint32_t index);

/* Stack / value API */
int32_t   jass_checkinteger(jass_t *j, int index);
float  jass_checknumber(jass_t *j, int index);
bool   jass_checkboolean(jass_t *j, int index);
void jass_pop(jass_t *j, uint32_t count);
cstring_t jass_checkstring(jass_t *j, int index);
handle_t jass_checkhandle(jass_t *j, int index, cstring_t type);
bool jass_globalinteger(jass_t *j, cstring_t name, int32_t *value);
handle_t jass_globalref(jass_t *j, cstring_t name, cstring_t type);
handle_t jass_globalhandlefromref(jass_t *j, handle_t reference, cstring_t type);
/* Mark a VM-owned, correctly typed handle unusable across all aliases. */
/* Hashtable entries borrow host-managed handles, but must participate in
 * the VM reference count for owned handles such as temporary locations. */
handle_t jass_retainownedhandle(jass_t *j, int index);
handle_t jass_retainownedref(handle_t reference);
void jass_releaseownedhandle(handle_t ref, handle_t value);
uint32_t jass_pushownedalias(jass_t *j, handle_t ref, handle_t value, cstring_t type);
void jass_invalidateownedhandle(jass_t *j, int index, cstring_t type);
uint32_t  jass_pushnull(jass_t *j);
uint32_t  jass_pushnullhandle(jass_t *j, cstring_t type);
uint32_t  jass_pushinteger(jass_t *j, int32_t value);
uint32_t  jass_pushnumber(jass_t *j, float value);
uint32_t  jass_pushboolean(jass_t *j, bool value);
uint32_t  jass_pushstring(jass_t *j, cstring_t value);
uint32_t  jass_pushstringlen(jass_t *j, cstring_t value, uint32_t len);
uint32_t  jass_pushlighthandle(jass_t *j, handle_t value, cstring_t type);
jasscoroutine_t *jass_startcoroutinebyname(jass_t *j, cstring_t name);
jasscoroutine_t *jass_startcoroutinebynameforplayer(jass_t *j, cstring_t name, struct playerState_s *player);
void jass_coroutinetag(jasscoroutine_t *co, uint32_t tag);
uint32_t jass_countcoroutinetag(jass_t *j, uint32_t tag);
void jass_stopcoroutinetag(jass_t *j, uint32_t tag);
handle_t jass_threadidentity(jass_t *j);
bool jass_threadactive(jass_t *j, handle_t thread);
void jass_stopthread(jass_t *j, handle_t thread);
bool jass_isrunning(jass_t *j);
bool   jass_callcoroutinebyname(jass_t *j, cstring_t name);
bool   jass_callcoroutinebynamewithtag(jass_t *j, cstring_t name, uint32_t tag);
void   jass_sleep(jass_t *j, uint32_t msec);
void   jass_waituntil(jass_t *j, bool (*predicate)(jass_t *, void *), void *data, void (*destroy)(void *));
void   jass_settimercontext(handle_t timer);

#endif
