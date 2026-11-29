#ifndef COMMON_SERVER_API_H
#define COMMON_SERVER_API_H

#include "shared.h"
#include "session.h"

void SV_Init(void);
void SV_Frame(uint32_t msec);
void SV_FrameWorker(uint32_t msec);
bool SV_ProcessPendingRequests(void);
void SV_ApplyDeferredPauseCvar(void);
void SV_RequestSession(sessionAction_t action, cstring_t arg);
bool SV_TakeSessionPresentation(sessionRequest_t *request);
bool SV_TakeSessionTransition(sessionRequest_t *request);
/* BeforeMap (optional) is process-local preparation after validation, not a
 * game import. It must not run another request, command buffer or server tick. */
bool SV_ExecuteSessionTransition(sessionRequest_t const *request, void (*before_map)(cstring_t));
void SV_InitGameProgs(void);
void SV_Map(cstring_t mapFilename);
bool SV_GetSaveMap(cstring_t name, string_t map, uint32_t map_size);
bool SV_IsActive(void);
bool SV_NeedsFrame(void);
bool SV_LocalClientReadyForWorker(void); /* Current world has a spawned loopback client. */
bool SV_HasExternalControl(void);
void SV_SetPaused(bool paused);

#endif
