#include "server.h"
#include <stdlib.h>

static uint32_t SV_ClientPlayerNumber(client_t *cl) {
    return cl->playernum < MAX_PLAYERS ? cl->playernum : 0;
}

/* The game owns the mapping between lobby player numbers and client entities. */
static edict_t *SV_ClientEdict(client_t *cl) {
    return ge->ClientEntity(SV_ClientPlayerNumber(cl));
}

/* Continuation indexes come from the peer; reject malformed requests before indexing server tables. */
static int SV_SignonStart(int argc, cstring_t *argv, uint32_t count) {
    if (argc == 1) return 0;
    char *end;
    long start = argc == 2 ? strtol(argv[1], &end, 10) : -1;
    if (start < 0 || start > count || !argv[1][0] || *end) {
        fprintf(stderr, "SV_SignonStart: invalid %s continuation\n", argv[0]);
        return -1;
    }
    return (int)start;
}

/* Q2-style request pacing bounds UDP packets and avoids flooding the receiver during registration. */
void SV_Configstrings_f(client_t *cl, int argc, cstring_t *argv) {
    int start = SV_SignonStart(argc, argv, MAX_CONFIGSTRINGS);
    int page_start = start;
    uint32_t limit = SV_SignonLimit(&cl->netchan);
    if (cl->state != cs_connected || start < 0) {
        fprintf(stderr, "LAN server: rejected configstrings request client=%ld peer=%s state=%d start=%d argc=%d\n",
                (long)(cl - svs.clients), NET_AdrToString(&cl->netchan.remote_address),
                (int)cl->state, start, argc);
        return;
    }
    if (!cl->edict) cl->edict = SV_ClientEdict(cl);
    for (; start < MAX_CONFIGSTRINGS; start++) {
        if (!*sv.configstrings[start]) continue;
        /* The engine buffer is much larger than a UDP datagram; reserve room for the next request too. */
        if (cl->netchan.message.cursize + SV_ConfigStringWireSize(start) + 32 > limit) break;
        SV_WriteConfigString(&cl->netchan.message, start);
    }
    char next[32];
    if (start == MAX_CONFIGSTRINGS) strlcpy(next, "baselines", sizeof(next));
    else snprintf(next, sizeof(next), "configstrings %d", start);
    MSG_WriteByte(&cl->netchan.message, svc_mirror);
    MSG_WriteString(&cl->netchan.message, next);
    fprintf(stderr,
            "LAN server: signon configstrings client=%ld peer=%s requested=%d next=%s queued_bytes=%u limit=%u out_sequence=%u time=%u\n",
            (long)(cl - svs.clients), NET_AdrToString(&cl->netchan.remote_address), page_start,
            next, cl->netchan.message.cursize, limit, cl->netchan.outgoing_sequence, svs.realtime);
    Netchan_Transmit(NS_SERVER, &cl->netchan);
}

/* Baselines share the configstring continuation contract, so begin cannot overtake later entity pages. */
void SV_Baselines_f(client_t *cl, int argc, cstring_t *argv) {
    entityState_t empty = { 0 }, base;
    int start = SV_SignonStart(argc, argv, ge->num_edicts);
    int page_start = start;
    uint32_t limit = SV_SignonLimit(&cl->netchan);
    if (cl->state != cs_connected || start < 0) {
        fprintf(stderr, "LAN server: rejected baselines request client=%ld peer=%s state=%d start=%d argc=%d\n",
                (long)(cl - svs.clients), NET_AdrToString(&cl->netchan.remote_address),
                (int)cl->state, start, argc);
        return;
    }
    if (!sv.baselines) {
        fprintf(stderr, "SV_Baselines_f: missing map baselines\n");
        SV_DropClient(cl);
        return;
    }
    for (; start < ge->num_edicts; start++) {
        edict_t *ent = EDICT_NUM(start);
        if (ent->svflags & SVF_NOCLIENT) continue;
        if (cl->netchan.message.cursize + 512 + 32 > limit) break;
        /* An edict spawned after SV_CreateBaseline has a zeroed baseline whose number is 0. Sending it as-is
         * addressed every late entity's empty baseline to entity 0 and wiped that entity's real baseline on
         * the client, so address each baseline by its own slot. */
        base = sv.baselines[start];
        base.number = start;
        MSG_WriteByte(&cl->netchan.message, svc_spawnbaseline);
        MSG_WriteDeltaEntity(&cl->netchan.message, &empty, &base, true);
    }
    char next[32];
    if (start == ge->num_edicts) strlcpy(next, "precache", sizeof(next));
    else snprintf(next, sizeof(next), "baselines %d", start);
    MSG_WriteByte(&cl->netchan.message, svc_mirror);
    MSG_WriteString(&cl->netchan.message, next);
    fprintf(stderr,
            "LAN server: signon baselines client=%ld peer=%s requested=%d next=%s queued_bytes=%u limit=%u out_sequence=%u time=%u\n",
            (long)(cl - svs.clients), NET_AdrToString(&cl->netchan.remote_address), page_start,
            next, cl->netchan.message.cursize, limit, cl->netchan.outgoing_sequence, svs.realtime);
    Netchan_Transmit(NS_SERVER, &cl->netchan);
}

void SV_Begin_f(client_t *cl, int argc, cstring_t *argv) {
    uint32_t playernum;

    (void)argc;
    (void)argv;

    if (!cl->edict) {
        playernum = SV_ClientPlayerNumber(cl);
        cl->edict = SV_ClientEdict(cl);
        fprintf(stderr,
                "SV_Begin_f: assigned missing edict for client=%ld player=%u\n",
                (long)(cl - svs.clients),
                (unsigned)playernum);
    }
    fprintf(stderr,
            "LAN server: signon begin client=%ld peer=%s name=%s player=%u lobby_slot=%u time=%u\n",
            (long)(cl - svs.clients), NET_AdrToString(&cl->netchan.remote_address), cl->name,
            (unsigned)cl->playernum, (unsigned)cl->lobby_slot, svs.realtime);
    cl->state = cs_spawned;
    cl->lastframe = (uint32_t)-1;
    ge->ClientBegin(cl->edict);
}

/* The client could not decode a snapshot because it does not hold its delta base (Q2 sends -1 as its last frame).
 * Send the next snapshot in full; the frames sent before this request may have been discarded too. */
static void SV_NoDelta_f(client_t *cl, int argc, cstring_t *argv) {
    (void)argc;
    (void)argv;
    SV_ResetDeltaBase(cl);
}

void SV_PlayerInfo_f(client_t *cl, int argc, cstring_t *argv) {
    (void)argc;
    (void)argv;

    /* Assign the client's game edict (Quake 2/3 pattern) */
    cl->edict = SV_ClientEdict(cl);
}

void SV_New_f(client_t *cl, int argc, cstring_t *argv) {
    (void)argc;
    (void)argv;

    fprintf(stderr, "LAN server: signon new client=%ld peer=%s name=%s server_state=%d client_state=%d time=%u\n",
            (long)(cl - svs.clients), NET_AdrToString(&cl->netchan.remote_address), cl->name,
            (int)sv.state, (int)cl->state, svs.realtime);

    if (sv.state == ss_lobby) {
        SV_LobbyWriteSetup(cl);
        Netchan_Transmit(NS_SERVER, &cl->netchan);
        return;
    }
    SV_SendLoadingScreen(cl);
    MSG_WriteByte(&cl->netchan.message, svc_mirror);
    MSG_WriteString(&cl->netchan.message, "configstrings");
    Netchan_Transmit(NS_SERVER, &cl->netchan);
}

static uint32_t SV_ClientIndex(client_t *client) {
    if (!client || client < svs.clients || client >= svs.clients + MAX_CLIENTS) {
        return 0;
    }
    return (uint32_t)(client - svs.clients);
}

static void SV_LobbySayClient_f(client_t *cl, int argc, cstring_t *argv) {
    char text[256];
    size_t used = 0;

    if (argc < 2 || !argv) {
        return;
    }
    text[0] = '\0';
    for (int i = 1; i < argc; i++) {
        cstring_t value = argv[i] ? argv[i] : "";
        size_t len = strlen(value);

        if (used && used + 1 < sizeof(text)) {
            text[used++] = ' ';
            text[used] = '\0';
        }
        if (len >= sizeof(text) - used) {
            len = sizeof(text) - used - 1;
        }
        memcpy(text + used, value, len);
        used += len;
        text[used] = '\0';
    }
    SV_LobbyBroadcastChatFrom(SV_ClientIndex(cl), cl->name, text);
}

static void SV_LobbyRaceClient_f(client_t *cl, int argc, cstring_t *argv) {
    char *end;
    long value;

    if (argc != 2 || !argv[1] || !argv[1][0]) return;
    value = strtol(argv[1], &end, 10);
    if (*end || value < kPlayerRaceNone || value > kPlayerRaceNightElf) return;
    if (SV_LobbySetClientRace(cl, (playerRace_t)value)) SV_LobbyBroadcastSetup();
}

/* Quake 2 SV_Disconnect_f: the client announces it is leaving. This used to fall through to the game as an
 * unknown ClientCommand, so the slot stayed spawned and the game never learned the player was gone. */
void SV_Disconnect_f(client_t *cl, int argc, cstring_t *argv) {
    (void)argc; (void)argv;
    SV_DropClient(cl);
}

typedef struct {
    cstring_t name;
    void (*func)(client_t *client, int argc, cstring_t *argv);
} ucmd_t;

ucmd_t ucmds[] = {
    { "new", SV_New_f },
    { "configstrings", SV_Configstrings_f },
    { "baselines", SV_Baselines_f },
    { "playerinfo", SV_PlayerInfo_f },
    { "begin", SV_Begin_f },
    { "nodelta", SV_NoDelta_f },
    { "disconnect", SV_Disconnect_f },
    { "lobby_say", SV_LobbySayClient_f },
    { "lobby_race", SV_LobbyRaceClient_f },
    { NULL }
};

void SV_ExecuteUserCommand(sizeBuf_t *msg, client_t *client) {
    typedef char cmdarg_t[TOKEN_LEN];
    static cmdarg_t args[MAX_CMDARGS];
    static cstring_t argv[MAX_CMDARGS];
    uint32_t argc = 0;
    char command[2048];
    uint32_t remaining;
    uint8_t const *start, *end;
    parser_t p = { 0 };
    if (msg->readcount > msg->cursize) return;
    remaining = msg->cursize - msg->readcount;
    start = msg->data + msg->readcount;
    end = memchr(start, 0, remaining);
    if (!end) {
        msg->readcount = msg->cursize;
        return;
    }
    size_t const length = (size_t)(end - start);
    msg->readcount += (uint32_t)length + 1;
    if (length >= sizeof(command)) return;
    memcpy(command, start, length);
    command[length] = '\0';
    p.tok = p.token;
    p.str = command;
    for (cstring_t tok = ParserGetToken(&p); tok && argc < MAX_CMDARGS; tok = ParserGetToken(&p)) {
        strlcpy(args[argc], tok, sizeof(args[argc]));
        argv[argc] = args[argc];
        argc++;
    }
    if (p.error || argc == 0) {
        return;
    }
    for (ucmd_t *u = ucmds; u->name; u++) {
        if (!strcmp(argv[0], u->name)) {
            u->func(client, (int)argc, argv);
            return;
        }
    }
    /* Map restart can leave a stringcmd queued before playerinfo assigns the edict. */
    if (!client->edict) return;
    /* The seventh token is a local pick through the viewer's own active
     * unit. Never accept this hint from peers or across a level change.
     * The game still validates both actors and all targeting state. */
    if (argc == 7 && !strcmp(argv[0], "select") && !strcmp(argv[2], "touch") &&
        !strcmp(argv[5], "over") &&
        (client->state != cs_spawned || client->netchan.remote_address.type != NA_LOOPBACK))
        return;
    ge->ClientCommand(client->edict, argc, argv);
}
