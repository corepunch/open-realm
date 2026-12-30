#ifndef SC2_HUD_SYNC_FRAME_H
#define SC2_HUD_SYNC_FRAME_H
#include "hud.h"

bool SC2_HUD_SyncFrameTypeSupported(int32_t type);
bool SC2_HUD_SetSyncFrameVisible(uint32_t player, int32_t type, bool visible);
bool SC2_HUD_GetSyncFrameVisible(uint32_t player, int32_t type, bool *visible);

#endif
