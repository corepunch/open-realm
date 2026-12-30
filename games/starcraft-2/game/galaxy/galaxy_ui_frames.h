/* Sync-frame visibility natives backed by the active GameUI layout. */
#include "../hud/hud_sync_frame.h"

static bool sc2_text_tag_set_frame_visibility(uint32_t player, bool visible);
static bool sc2_text_tag_frame_visible(uint32_t player, bool *visible);

static uint32_t sc2_UISetFrameVisible(jass_t *j) {
    sc2GGroup_t *players = sc2_player_group_arg(j, 1);
    int32_t type = jass_checkinteger(j, 2);
    bool visible = jass_checkboolean(j, 3);
    if (!players || (type != 37 && !SC2_HUD_SyncFrameTypeSupported(type))) {
        char error[128];
        snprintf(error, sizeof(error), "UISetFrameVisible: invalid playergroup or unsupported sync frame type %d", type);
        jass_rterror(j, error);
        return 0;
    }
    for (int32_t i = 0; i < players->count; i++) {
        int32_t player = players->items[i];
        bool ok = player >= 0 && player < 32 &&
            (type == 37 ? sc2_text_tag_set_frame_visibility((uint32_t)player, visible)
                        : SC2_HUD_SetSyncFrameVisible((uint32_t)player, type, visible));
        if (!ok) {
            char error[128];
            snprintf(error, sizeof(error), "UISetFrameVisible: player %d or frame type %d is absent from GameUI layout", player, type);
            jass_rterror(j, error);
            return 0;
        }
    }
    return 0;
}

static uint32_t sc2_UIFrameVisible(jass_t *j) {
    int32_t player = jass_checkinteger(j, 1), type = jass_checkinteger(j, 2);
    bool visible = false;
    bool ok = player >= 0 && player < 32 &&
        (type == 37 ? sc2_text_tag_frame_visible((uint32_t)player, &visible)
                    : SC2_HUD_GetSyncFrameVisible((uint32_t)player, type, &visible));
    if (!ok) {
        char error[128];
        snprintf(error, sizeof(error), "UIFrameVisible: player %d or frame type %d is absent from GameUI layout", player, type);
        jass_rterror(j, error);
        return 0;
    }
    return jass_pushboolean(j, visible);
}
