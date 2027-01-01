/*
 * sv_main.c — Main server loop and frame processing.
 *
 * The server advances the game in fixed-size time steps (FRAMETIME).
 * Every frame it reads pending client commands. When simulation is running it
 * advances one fixed game step and sends the resulting state; while paused it
 * keeps transport alive with frozen-state snapshots instead.
 *
 * Entry point called from the platform main loop: SV_Frame().
 */
#include "server.h"
#include "common/online.h"

//#define PRINT_ANIMATIONS

struct game_export *ge;
struct server sv;
struct server_static svs;

static PATHSTR sv_external_map;
static bool sv_external_map_pending;
static bool sv_external_quit_pending;
static _Thread_local bool sv_frame_worker;
static bool sv_deferred_pause_cvar;
static bool sv_deferred_pause_value;
static bool SV_ProcessExternalMap(void);

/* One latest transition, as before. Local presentations are separate so a
 * save or cinematic cannot replace a pending destination. Only the host
 * drains presentation, after the server tick (and any worker) has finished. */
#define SV_SESSION_PRESENTATION_MAX 16
static sessionRequest_t sv_session_transition;
static sessionRequest_t sv_session_presentation[SV_SESSION_PRESENTATION_MAX];
static uint32_t sv_session_presentation_count;

void SV_ClearSessionRequests(void) {
    sv_session_transition.type = SESSION_NONE;
    sv_session_presentation_count = 0;
}

void SV_RequestSession(sessionAction_t action, cstring_t arg) {
    sessionRequest_t pending = { .type = action };
    bool local_only = false;

    switch (action) {
    case SESSION_MAP:
    case SESSION_LEVEL:
        if (!arg || !*arg ||
            !Com_ResolveMapArgument(arg, pending.arg, sizeof(pending.arg))) return;
        break;
    case SESSION_MENU:
        /* Only an already registered menu route, never command text. */
        if (Cvar_Integer("dedicated", 0) || !arg || strncmp(arg, "menu_", 5) ||
            arg[5] == '\0' || strspn(arg, "abcdefghijklmnopqrstuvwxyz0123456789_") != strlen(arg) ||
            strlen(arg) >= sizeof(pending.arg)) return;
        strlcpy(pending.arg, arg, sizeof(pending.arg));
        break;
    case SESSION_SAVE_NAMED:
#ifndef TOOL_COMMON_NO_MPQ
        /* Checkpointing is synchronous, like the console save; it never
         * changes the active world while a game callback is on the stack. */
        SV_SaveNamed(arg);
#endif
        return;
    case SESSION_LOAD:
        if (Cvar_Integer("dedicated", 0)) return;
        if (!arg || !*arg || strchr(arg, '/') || strchr(arg, '\\') ||
            strlen(arg) >= sizeof(pending.arg)) return;
        strlcpy(pending.arg, arg, sizeof(pending.arg));
        break;
    case SESSION_SCRIPT_LOAD:
        if (!arg || !*arg || strlen(arg) >= sizeof(pending.arg)) return;
        strlcpy(pending.arg, arg, sizeof(pending.arg));
        break;
    case SESSION_MOVIE:
    case SESSION_MODEL_CINEMATIC:
        if (Cvar_Integer("dedicated", 0)) return;
        if (!arg || !*arg || strlen(arg) >= sizeof(pending.arg)) return;
        local_only = true;
        strlcpy(pending.arg, arg, sizeof(pending.arg));
        break;
    default:
        return;
    }

    if (local_only) {
        if (sv_session_presentation_count == SV_SESSION_PRESENTATION_MAX) {
            fprintf(stderr, "SV_RequestSession: local presentation queue full\n");
            return;
        }
        sv_session_presentation[sv_session_presentation_count++] = pending;
    } else {
        if (sv_session_transition.type != SESSION_NONE)
            fprintf(stderr, "SV_RequestSession: replacing pending transition %u with %u\n",
                    (unsigned)sv_session_transition.type, (unsigned)pending.type);
        sv_session_transition = pending;
    }
}

bool SV_TakeSessionPresentation(sessionRequest_t *request) {
    if (!sv_session_presentation_count) return false;
    *request = sv_session_presentation[0];
    sv_session_presentation_count--;
    memmove(sv_session_presentation, sv_session_presentation + 1,
            sv_session_presentation_count * sizeof(sv_session_presentation[0]));
    return true;
}

bool SV_TakeSessionTransition(sessionRequest_t *request) {
    if (sv_session_transition.type == SESSION_NONE) return false;
    *request = sv_session_transition;
    sv_session_transition.type = SESSION_NONE;
    return true;
}

static bool SV_ProcessDedicatedSession(void) {
    sessionRequest_t pending;
    if (!Cvar_Integer("dedicated", 0) || !SV_TakeSessionTransition(&pending)) return false;
    SV_ExecuteSessionTransition(&pending, NULL);
    return true;
}

#define BZ_KEEPALIVE_MSEC 1000 // milliseconds; Quake 2's interval; keeps clients alive while waiting to spawn

bool SV_IsActive(void) {
    return svs.initialized && (sv.state == ss_lobby || sv.state == ss_game);
}

bool SV_HasExternalControl(void) {
    return ge && ge->ExternalActive && ge->ExternalActive();
}

bool SV_NeedsFrame(void) {
    return SV_IsActive() || SV_HasExternalControl();
}

/* A fresh map can replace the server session while the local client still
 * holds an active snapshot from the previous world. Wait for the new session
 * to accept that client's begin handshake before enabling worker ticks. */
bool SV_LocalClientReadyForWorker(void) {
    if (sv.state != ss_game) return false;
    FOR_LOOP(i, svs.num_clients) {
        client_t const *client = &svs.clients[i];
        if (client->state == cs_spawned && client->netchan.remote_address.type == NA_LOOPBACK)
            return true;
    }
    return false;
}

bool SV_RequestMap(cstring_t map) {
    PATHSTR resolved;

    if (!map || !*map) return false;
    if (!Com_ResolveMapArgument(map, resolved, sizeof(resolved))) return false;
    strlcpy(sv_external_map, resolved, sizeof(sv_external_map));
    sv_external_map_pending = true;
    return true;
}

void SV_RequestQuit(void) {
    sv_external_quit_pending = true;
}

bool SV_ProcessPendingRequests(void) {
    if (SV_ProcessExternalMap() || SV_ProcessDedicatedSession()) return true;
    if (!sv_external_quit_pending) return false;
    sv_external_quit_pending = false;
    Com_Quit();
    return true;
}

void SV_ApplyDeferredPauseCvar(void) {
    if (!sv_deferred_pause_cvar) return;
    Cvar_Set("paused", sv_deferred_pause_value ? "1" : "0");
    sv_deferred_pause_cvar = false;
}

static bool SV_ProcessExternalMap(void) {
    PATHSTR map;
    bool success;

    if (!sv_external_map_pending) return false;
    strlcpy(map, sv_external_map, sizeof(map));
    sv_external_map[0] = '\0';
    sv_external_map_pending = false;
    SV_Map(map);
    success = sv.state == ss_game;
    if (ge && ge->ExternalMapComplete) ge->ExternalMapComplete(map, success);
    return true;
}

/* Store one server-owned configstring and force reliable client resynchronization. */
void SV_SetConfigString(uint32_t index, cstring_t value, uint32_t len) {
    if (index >= MAX_CONFIGSTRINGS) {
        fprintf(stderr, "configstring: bad index %u\n", index);
        return;
    }
    if (!value) {
        value = "";
        len = 1;
    }
    uint32_t max = sizeof(sv.configstrings[index]) - 1;
    if (len > max) len = max;
    memset(sv.configstrings[index], 0, sizeof(sv.configstrings[index]));
    memcpy(sv.configstrings[index], value, len);
    /* Q2 publishes loading-time values through signon, not a second bulk live update that overflows UDP. */
    sv.syncstrings[index] = sv.state == ss_loading;
}

/* Batch bounds must account for fixed binary slots as well as theme-decorated strings. */
uint32_t SV_ConfigStringWireSize(uint32_t index) {
    if (index == CS_STATUSBAR) {
        return 1 + 2 + sizeof(*sv.configstrings);
    }
    return 1 + 2 + (uint32_t)strlen(ge->GetThemeValue(sv.configstrings[index])) + 1;
}

static void SV_AppendConfigString(sizeBuf_t *msg, uint32_t i) {
    MSG_WriteByte(msg, svc_configstring);
    MSG_WriteShort(msg, i);
    if (i == CS_STATUSBAR) {
        MSG_Write(msg, sv.configstrings[i], sizeof(*sv.configstrings));
    } else {
        MSG_WriteString(msg, ge->GetThemeValue(sv.configstrings[i]));
    }
}

static bool SV_QueueConfigString(client_t *client, uint32_t i) {
    uint32_t size = SV_ConfigStringWireSize(i);
    sizeBuf_t *reliable = Netchan_Reliable(&client->netchan);
    /* One reliable batch shares a datagram with at most a startup reply, which SV_SignonLimit shrinks to make room. */
    uint32_t limit = MIN(SV_DatagramLimit(&client->netchan), reliable->maxsize);

    if (size + 32 > limit) {
        fprintf(stderr, "SV_QueueConfigString: configstring %u exceeds message limit\n", (unsigned)i);
        return false;
    }
    /* Live configstrings are the reliable stream: resent until acknowledged, so a lost packet cannot drop a name. */
    if (reliable->cursize && reliable->cursize + size + 32 > limit) {
        Netchan_Transmit(NS_SERVER, &client->netchan);
        if (reliable->cursize) return false; // previous batch still in flight; retry next frame
    }
    SV_AppendConfigString(reliable, i);
    return true;
}

void SV_WriteConfigString(sizeBuf_t *msg, uint32_t i) {
    SV_AppendConfigString(msg, i);
    sv.syncstrings[i] = true;
}

/* Queue live configstrings before any later payload that may reference them.
 * syncstrings[] is global because the same update is appended to every current
 * client; clients that connect later receive the complete signon table. */
void SV_QueuePendingConfigStrings(void) {
    for (uint32_t i = 0; sv.state == ss_game && i < MAX_CONFIGSTRINGS; i++) {
        if (!*sv.configstrings[i] || sv.syncstrings[i]) continue;
        bool queued = true;
        FOR_LOOP(client_index, svs.num_clients) {
            client_t *client = &svs.clients[client_index];
            if (client->state == cs_free || client->state == cs_zombie) continue;
            if (!SV_QueueConfigString(client, i)) queued = false;
        }
        if (queued) sv.syncstrings[i] = true;
    }
}

void SV_SendClientDatagram(client_t *client) {
    uint32_t bytes;
    /* A modem still draining the last snapshot skips this one; the next delta is against what it acknowledged. */
    if (SV_ClientLinkBusy(client)) {
        bytes = Netchan_Transmit(NS_SERVER, &client->netchan);
    } else {
        SV_BuildClientFrame(client);
        bytes = SV_WriteFrameToClient(client);
    }
    /* Q2 "rate": the link stays busy until everything sent has drained at the client's modem speed, reliable stream
     * and netchan headers included (only the snapshot message used to be charged). */
    uint32_t const rate = (uint32_t)Cvar_Integer("sv_rate", 0);
    if (rate && bytes && Netchan_IsSequenced(&client->netchan))
        client->rate_clear_msec = MAX(svs.realtime, client->rate_clear_msec) + (uint32_t)((uint64_t)bytes * 1000 / rate);
}

/* Flush any un-synced config strings to all clients, then send a per-frame
 * datagram to every spawned client containing the current entity snapshot. */
static void SV_SendClientMessages(void) {
    SV_QueuePendingConfigStrings();
    FOR_LOOP(i, svs.num_clients) {
        client_t *client = &svs.clients[i];
        if (client->state == cs_spawned && sv.state == ss_game) {
            SV_SendClientDatagram(client);
        } else if (client->state == cs_connected || client->state == cs_spawned) {
            /* Q2 sends pending messages or a one-second keepalive while a client has no gameplay frames. */
            if (client->netchan.message.cursize || Netchan_Reliable(&client->netchan)->cursize || svs.realtime >= sv.keepalive) {
                if (!client->netchan.message.cursize) MSG_WriteByte(&client->netchan.message, svc_nop);
                Netchan_Transmit(NS_SERVER, &client->netchan);
            }
        }
    }
    if (svs.realtime >= sv.keepalive) sv.keepalive = svs.realtime + BZ_KEEPALIVE_MSEC;
}

static void SV_ProcessPacket(netadr_t *from, sizeBuf_t *net_message, int r) {
    if (r >= 4) {
        int hdr;
        memcpy(&hdr, net_message->data, sizeof(hdr));
        if (hdr == -1) {
            SV_ConnectionlessPacket(from, net_message);
            return;
        }
    }
    client_t *client = SV_FindClientByAddr(from);
    if (client && client->state != cs_zombie && client->state != cs_free) {
        if (Netchan_IsSequenced(&client->netchan)) {
            if (!Netchan_Process(&client->netchan, net_message)) {
                if (client->state == cs_connected && from->type == NA_IP) {
                    fprintf(stderr,
                            "LAN server: dropped invalid/stale pre-spawn packet client=%ld peer=%s length=%d incoming_sequence=%u outgoing_sequence=%u time=%u\n",
                            (long)(client - svs.clients), NET_AdrToString(from), r,
                            client->netchan.incoming_sequence, client->netchan.outgoing_sequence, svs.realtime);
                }
                return;
            }
            SV_AcknowledgeFrames(client);
        }
        if (client->state == cs_connected && from->type == NA_IP) {
            fprintf(stderr,
                    "LAN server: accepted pre-spawn packet client=%ld peer=%s length=%d incoming_sequence=%u outgoing_sequence=%u time=%u\n",
                    (long)(client - svs.clients), NET_AdrToString(from), r,
                    client->netchan.incoming_sequence, client->netchan.outgoing_sequence, svs.realtime);
        }
        client->lastmessage = svs.realtime;
        SV_ParseClientMessage(net_message, client);
    }
}

/* A LAN guest that left without a disconnect (killed, cable pulled) only goes silent; without this its lobby slot
 * stayed taken for good. Only sequenced (UDP) channels are checked: there a live client acknowledges every keepalive,
 * so silence means it is gone. Loopback and EOS send no bare acknowledgement, and in a game or while loading a
 * client may be silent for other reasons, so the timeout covers the lobby only. */
static void SV_CheckTimeouts(void) {
    if (sv.state != ss_lobby) return;
    FOR_LOOP(i, svs.num_clients) {
        client_t *cl = &svs.clients[i];
        if ((cl->state != cs_connected && cl->state != cs_spawned) || !Netchan_IsSequenced(&cl->netchan) ||
            svs.realtime - cl->lastmessage <= BZ_LOBBY_TIMEOUT_MSEC)
            continue;
        fprintf(stderr,
                "LAN server: lobby client timed out client=%u peer=%s name=%s state=%d lobby_slot=%u silent_ms=%u incoming_sequence=%u outgoing_sequence=%u\n",
                i, NET_AdrToString(&cl->netchan.remote_address), cl->name, (int)cl->state,
                (unsigned)cl->lobby_slot, svs.realtime - cl->lastmessage,
                cl->netchan.incoming_sequence, cl->netchan.outgoing_sequence);
        SV_DropClient(cl);
    }
}

/* Read and dispatch all pending client messages from the network buffers. */
static void SV_ReadPackets(void) {
    static uint8_t net_message_buffer[MAX_MSGLEN];
    static sizeBuf_t net_message = {
        .data = net_message_buffer,
        .maxsize = MAX_MSGLEN,
        .cursize = 0,
        .readcount = 0,
    };
    netadr_t from;
    int r;
    while ((r = NET_GetLoopPacket(NS_SERVER, &from, &net_message)) != 0) {
        SV_ProcessPacket(&from, &net_message, r);
    }
    while ((r = NET_GetPacket(NS_SERVER, &from, &net_message)) != 0) {
        SV_ProcessPacket(&from, &net_message, r);
    }
}

static int SV_FindIndex(cstring_t name, int start, int max, bool create) {
    if (!name || !name[0])
        return 0;
    int i;
    for (i=1 ; i<max && sv.configstrings[start+i][0] ; i++)
        if (!strcmp(sv.configstrings[start+i], name))
            return i;
    if (!create)
        return 0;
    if (i >= max) {
        fprintf(stderr,
                "SV_FindIndex: pool full start=%d max=%d name=%s\n",
                start,
                max,
                name);
        return 0;
    }
    SV_SetConfigString(start + i, name, (uint32_t)(strlen(name) + 1));
    return i;
}

int SV_ModelIndex(cstring_t name) {
//    if (!strcmp(name, "units\\human\\Peasant\\Peasant.mdx")) {
//        name = "Assets\\Units\\Terran\\MarineTychus\\MarineTychus.m3";
//    }
    PATHSTR model_filename = { 0 };
    cstring_t base;
    cstring_t slash;
    string_t ext;

    strlcpy(model_filename, name, sizeof(model_filename));
    base = model_filename;
    slash = strrchr(base, '\\');
    if (slash) {
        base = slash + 1;
    }
    slash = strrchr(base, '/');
    if (slash) {
        base = slash + 1;
    }
    ext = strrchr((string_t)base, '.');
    if (!ext) {
        size_t len = strlen(model_filename);
        if (len + 5 <= sizeof(model_filename)) {
            memcpy(model_filename + len, ".mdx", 5);
        }
    } else if (!strcasecmp(ext, ".mdl")) {
        memcpy(ext, ".mdx", 5);
    }
    int modelindex = SV_FindIndex(model_filename, CS_MODELS, MAX_MODELS, true);
    return modelindex;
}

int SV_SoundIndexAlias(cstring_t name, cstring_t alias) {
    if (!name || !*name) return 0;
    if (!alias) alias = "";
    if (strlen(alias) >= sizeof(sv.sound_aliases[0])) {
        fprintf(stderr, "SV_SoundIndexAlias: alias too long: %s\n", alias);
        return 0;
    }
    int i;
    for (i = 1; i < MAX_SOUNDS && sv.configstrings[CS_SOUNDS + i][0]; i++)
        if (!strcmp(sv.configstrings[CS_SOUNDS + i], name) && !strcmp(sv.sound_aliases[i], alias)) return i;
    if (i == MAX_SOUNDS) {
        fprintf(stderr, "SV_SoundIndexAlias: pool full for %s (%s)\n", name, alias);
        return 0;
    }
    strlcpy(sv.sound_aliases[i], alias, sizeof(sv.sound_aliases[i]));
    SV_SetConfigString(CS_SOUNDS + i, name, strlen(name) + 1);
    return i;
}

int SV_SoundIndex(cstring_t name) { return SV_SoundIndexAlias(name, NULL); }

int SV_ImageIndex(cstring_t name) {
    return SV_FindIndex(name, CS_IMAGES, MAX_IMAGES, true);
}

int SV_FontIndex(cstring_t name, uint32_t fontSize) {
    PATHSTR fontspec;
    snprintf(fontspec, sizeof(fontspec), "%s,%d", name, fontSize);
    return SV_FindIndex(fontspec, CS_FONTS, MAX_FONTSTYLES, true);
}

/* Advance the simulation by one frame: increment the frame counter and game
 * clock, then invoke the game library's RunFrame callback. */
void SV_RunGameFrame(void) {
    sv.framenum++;
    sv.time += FRAMETIME;
    ge->RunFrame();
}

/* Pause is a scheduler property, not a stopped server. Client commands must
 * still be readable so a modal can close/unpause, and spawned clients still
 * need traffic so their normal connection timeout does not fire. */
void SV_SetPaused(bool paused) {
    paused = !!paused;
    if (sv_frame_worker) {
        sv_deferred_pause_cvar = true;
        sv_deferred_pause_value = paused;
    } else {
        Cvar_Set("paused", paused ? "1" : "0");
    }
    if (sv.paused == paused) {
        return;
    }
    sv.paused = paused;
    sv.pause_msec = 0;

    /* Wall-clock time accumulated while paused must never become simulation
     * catch-up work. Keep realtime monotonic and rebase only the simulation
     * scheduler deadline. */
    if (!paused) {
        sv.next_frame_msec = svs.realtime;
    }
}

/* Main server tick called from the platform event loop with the elapsed
 * milliseconds since the last call.  Network input remains live while the
 * authoritative simulation is paused. */
static void SV_FrameInternal(uint32_t msec, bool process_requests) {
    uint32_t external_steps = 0, completed_steps = 0;
    bool external_clock;
    if (Cvar_Integer("online_mode", 0) && SV_IsActive() && !Online_Ready()) {
        fprintf(stderr, "Internet host lost its online session: %s\n", Online_Status());
        SV_Shutdown();
        return;
    }
    if (sv.state == ss_lobby && Cvar_Integer("online_mode", 0) && svs.lobby.active) {
        uint32_t humans = 0, capacity = 0;
        for (uint32_t i = 0; i < svs.lobby.slot_count; i++) {
            lobbySlot_t const *slot = &svs.lobby.slots[i];
            if (!slot->visible) continue;
            if (slot->type == LOBBY_SLOT_HUMAN || slot->type == LOBBY_SLOT_OPEN) capacity++;
            if (slot->type == LOBBY_SLOT_HUMAN && slot->occupied) humans++;
        }
        Online_Host(svs.lobby.map_path, svs.lobby.map_name, humans, capacity, svs.lobby.game_speed);
    }
    svs.realtime += msec;
    SV_ReapZombieClients();
    SV_ReadPackets();
    SV_CheckTimeouts(); /* after the reads, so packets queued during a long frame still count */

    /*External control is a game-export capability, but simulation advancement
     *remains server-owned. This poll runs before pause/clock scheduling so a
     *stepped controller can request work while normal realtime advancement is
     *suppressed. */
    if (ge && ge->ExternalFrame) external_steps = ge->ExternalFrame();

    if (process_requests && SV_ProcessPendingRequests()) return;

    external_clock = ge && ge->ExternalOwnsClock && ge->ExternalOwnsClock();
    if (external_steps) {
        if (sv.state == ss_game && !sv.paused) {
            FOR_LOOP(i, external_steps) {
                SV_RunGameFrame();
                completed_steps++;
                if (sv.paused || !ge || sv_external_map_pending || sv_external_quit_pending ||
                    (ge->ExternalCanAdvance && !ge->ExternalCanAdvance())) break;
            }
        }
        if (ge && ge->ExternalStepComplete) ge->ExternalStepComplete(completed_steps);
        if (svs.initialized) SV_SendClientMessages();
        return;
    }

    if (sv.state == ss_lobby) {
        /* An unchanged lobby previously sent nothing and timed out even its own loopback host. */
        SV_SendClientMessages();
        return;
    }

    if (sv.paused || external_clock) {
        sv.pause_msec += msec;
        if (sv.pause_msec >= FRAMETIME) {
            sv.pause_msec %= FRAMETIME;
            SV_SendClientMessages();
        }
        return;
    }

    if (sv.state == ss_game && Cvar_Integer("sv_wait_for_begin", 0)) {
        bool connected = false, spawned = false;
        FOR_LOOP(i, svs.num_clients) {
            connected |= svs.clients[i].state == cs_connected;
            spawned |= svs.clients[i].state == cs_spawned;
        }
        if (connected && !spawned) {
            sv.next_frame_msec = svs.realtime;
            SV_SendClientMessages();
            return;
        }
    }

    if (sv.state != ss_game || svs.realtime < sv.next_frame_msec) {
        return;
    }

    sv.next_frame_msec = SV_ClampSimulationDeadline(svs.realtime, sv.next_frame_msec);
    SV_RunGameFrame();
    sv.next_frame_msec += FRAMETIME;
    SV_SendClientMessages();
}

void SV_Frame(uint32_t msec) {
    SV_FrameInternal(msec, true);
}

void SV_FrameWorker(uint32_t msec) {
    sv_frame_worker = true;
    SV_FrameInternal(msec, false);
    sv_frame_worker = false;
}
