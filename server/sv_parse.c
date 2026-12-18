#include "server.h"

/* A manual focus already in flight when a script locks the camera must
 * not turn into a detached follow camera on unlock. Consume both formats. */
static bool SV_FixedLocalFocus(client_t const *client) {
    return client->netchan.remote_address.type == NA_LOOPBACK && client->edict && client->edict->client &&
        (client->edict->client->ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS] & CURSOR_INPUT_FIXED_FOCUS);
}

void SV_ParseCameraPosition(sizeBuf_t *msg, client_t *client) {
    edict_t *clent = client->edict;
    float x = MSG_ReadFloat(msg);
    float y = MSG_ReadFloat(msg);
    /* A map restart can leave the previous world's camera packet queued before
     * the replacement client completes `begin`; consume it without addressing
     * the new world's still-unassigned player edict. */
    if (client->state != cs_spawned || !clent || SV_FixedLocalFocus(client)) return;
    ge->ClientInput(clent, &(inputCmd_t){ .action = BZ_INPUT_FOCUS, .focus = {x, y} });
}

void SV_ParseClientMessage(sizeBuf_t *msg, client_t *client) {
    uint8_t pack_id = 0;
    while (MSG_Read(msg, &pack_id, 1)) {
        switch (pack_id) {
            case clc_input: {
                inputCmd_t cmd;
                if (!MSG_ReadInput(msg, &cmd)) {
                    fprintf(stderr, "SV_ParseClientMessage: invalid controller input\n");
                    msg->readcount = msg->cursize;
                    return;
                }
                if (cmd.action == BZ_INPUT_FOCUS && SV_FixedLocalFocus(client)) break;
                /* Camera preferences precede `begin` on the same ordered
                 * message so the game can apply them before map scripts.
                 * No gameplay input is accepted until the client is spawned. */
                if (client->edict && (client->state == cs_spawned ||
                    (client->state == cs_connected && cmd.action == BZ_INPUT_CAMERA_PREFERENCE)))
                    ge->ClientInput(client->edict, &cmd);
                break;
            }
            case clc_camera_position:
                SV_ParseCameraPosition(msg, client);
                break;;
            case clc_stringcmd:
                SV_ExecuteUserCommand(msg, client);
                break;
                
            // Phase 8: Unit UI data requests
            case clc_request_unit_ui:
                SV_HandleUnitUIRequest(client, msg);
                break;
                
            default:
                fprintf(stderr, "Unknown message %d\n", pack_id);
                return;
        }
    }
}

#ifdef BZ_TESTS
#include "shared/test.h"

static int overlap_seen, ordinary_seen;
static void SV_TestOverlapDispatch(edict_t *ent, uint32_t argc, cstring_t argv[]) {
    T_ASSERT(ent != NULL);
    T_STREQ(argv[0], "select");
    T_STREQ(argv[1], "23");
    T_STREQ(argv[2], "touch");
    T_STREQ(argv[3], "-17");
    T_STREQ(argv[4], "430");
    if (argc == 7) {
        ++overlap_seen;
        T_STREQ(argv[5], "over");
        T_STREQ(argv[6], "54");
    } else {
        T_EQ(argc, 5);
        ++ordinary_seen;
    }
}
TEST(server_session, touch_overlap_local_pick_is_not_a_peer_command) {
    struct game_export *old = ge, api = { .ClientCommand = SV_TestOverlapDispatch };
    client_t *client = MemAlloc(sizeof(*client));
    edict_t viewer = { 0 };
    memset(client, 0, sizeof(*client));
    client->edict = &viewer;
    ge = &api;
    for (int mode = 0; mode < 3; ++mode) {
        uint8_t data[160];
        sizeBuf_t msg;
        SZ_Init(&msg, data, sizeof(data));
        client->state = mode == 1 ? cs_connected : cs_spawned;
        client->netchan.remote_address.type = mode == 0 ? NA_IP : NA_LOOPBACK;
        overlap_seen = ordinary_seen = 0;
        MSG_WriteByte(&msg, clc_stringcmd);
        MSG_WriteString(&msg, "select 23 touch -17 430 over 54");
        MSG_WriteByte(&msg, clc_stringcmd);
        MSG_WriteString(&msg, "select 23 touch -17 430");
        SV_ParseClientMessage(&msg, client);
        T_EQ(msg.readcount, msg.cursize);
        T_EQ(overlap_seen, mode == 2);
        T_EQ(ordinary_seen, 1);
    }
    ge = old;
    MemFree(client);
}

static uint32_t sv_focus_count, sv_view_count;
static void SV_TestFixedFocusInput(edict_t *viewer, inputCmd_t const *cmd) {
    (void)viewer;
    if (cmd->action == BZ_INPUT_FOCUS) sv_focus_count++;
    if (cmd->action == BZ_INPUT_VIEW) sv_view_count++;
}

static void SV_TestFixedFocusPacket(client_t *client) {
    uint8_t data[128];
    sizeBuf_t msg;
    SZ_Init(&msg, data, sizeof(data));
    MSG_WriteByte(&msg, clc_input);
    MSG_WriteInput(&msg, &(inputCmd_t){ .action = BZ_INPUT_FOCUS, .focus = { 15, 20 } });
    MSG_WriteByte(&msg, clc_input);
    MSG_WriteInput(&msg, &(inputCmd_t){ .action = BZ_INPUT_VIEW, .view = { .distance = 1650 } });
    MSG_WriteByte(&msg, clc_camera_position);
    MSG_WriteFloat(&msg, 50);
    MSG_WriteFloat(&msg, 99);
    sv_focus_count = sv_view_count = 0;
    SV_ParseClientMessage(&msg, client);
    T_EQ(msg.readcount, msg.cursize);
    T_EQ(sv_view_count, 1);
}

TEST(server_session, touch_fixed_focus_only_affects_loopback) {
    uint16_t const fixed = 1u << 2;
    struct game_export *old_game = ge, api = { .ClientInput = SV_TestFixedFocusInput };
    uint32_t const old_entities = svs.num_client_entities;
    gameClient_t gc = { 0 };
    edict_t viewer = { .client = &gc };
    client_t *client = MemAlloc(sizeof(*client));
    memset(client, 0, sizeof(*client));
    client->state = cs_spawned;
    client->edict = &viewer;
    svs.num_client_entities = 0;
    ge = &api;
    gc.ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = fixed | CURSOR_INPUT_MINIMAP_POINT;
    client->netchan.remote_address.type = NA_IP;
    SV_BuildClientFrame(client);
    T_EQ(client->frames[0].ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], CURSOR_INPUT_MINIMAP_POINT);
    SV_TestFixedFocusPacket(client);
    T_EQ(sv_focus_count, 2);
    client->netchan.remote_address.type = NA_LOOPBACK;
    SV_BuildClientFrame(client);
    T_EQ(client->frames[1].ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], fixed | CURSOR_INPUT_MINIMAP_POINT);
    SV_TestFixedFocusPacket(client);
    T_EQ(sv_focus_count, 0); /* stale focus cannot detach the game camera */
    gc.ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS] = CURSOR_INPUT_LOCATION_POINT;
    SV_BuildClientFrame(client);
    T_EQ(client->frames[2].ps.stats[UI_PLAYERSTAT_CURSOR_FLAGS], CURSOR_INPUT_LOCATION_POINT);
    SV_TestFixedFocusPacket(client);
    T_EQ(sv_focus_count, 2);
    ge = old_game;
    svs.num_client_entities = old_entities;
    MemFree(client);
}
#endif
