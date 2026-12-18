/*
 * hud_cinematic.c — Cinematic layer, gameplay transmissions, interface toggle,
 * and timed message overlay.
 *
 * SetCinematicScene is presentation state, not the UI-mode switch.  When the
 * normal interface is active a transmission temporarily owns the ordinary
 * portrait/message layers; when cinematic mode is active the same state is
 * rendered through CinematicPanel.
 */

#include "hud_local.h"
#include "hud_utils.h"

#define WC3_MESSAGE_CHARS_PER_SECOND 6.0f
#define WC3_MESSAGE_BASE_DURATION 5.0f

void UI_LoadHudCinematic(void) {
    if (hud.cinematic.CinematicPanel) return;
    CinematicPanel_Load(&hud.cinematic);
    /* Cinematic letterbox chrome is presentation, not 4:3 gameplay HUD content.
     * Keep portrait/text authored in the centered safe area, but let the top
     * and bottom backdrops reach the physical widescreen edges. */
    if (hud.cinematic.CinematicBottomBorder)
        hud.cinematic.CinematicBottomBorder->ui_flags |= UIFLAG_EXTEND_WIDESCREEN_X;
    if (hud.cinematic.CinematicTopBorder)
        hud.cinematic.CinematicTopBorder->ui_flags |= UIFLAG_EXTEND_WIDESCREEN_X;
}

/* Construct the message overlay frame tree inline; no FDF needed. */
void UI_LoadHudMessage(void) {
    if (hud.msg_text.Name[0]) return;
    UI_InitFrame(&hud.msg_root, FT_FRAME);
    snprintf(hud.msg_root.Name, sizeof(hud.msg_root.Name), "OpenWarcraftMessageOverlay");
    UI_SetAllPoints(&hud.msg_root);
    UI_InitFrame(&hud.msg_text, FT_TEXTAREA);
    snprintf(hud.msg_text.Name, sizeof(hud.msg_text.Name), "OpenWarcraftMessageText");
    UI_SetParent(&hud.msg_text, &hud.msg_root);
    UI_SetSize(&hud.msg_text, 0.30f, 0.145f);
    UI_SetPoint(&hud.msg_text, FRAMEPOINT_TOPLEFT, &hud.msg_root, FRAMEPOINT_TOPLEFT, 0.05f, -0.30f);
    hud.msg_text.Font.Size = 0.010f;
    hud.msg_text.Font.Index = GI_FontIndex(&gi, Theme_String("MasterFont", "Fonts\\FRIZQT__.TTF"), HUD_FONT_SIZE);
    hud.msg_text.TextArea.Inset = 0.0f;
}

/* Copy the constructed frame so one player's runtime text/position never mutates the shared template. */
static FRAMEDEF MessageFrame(vec2_t const *pos, cstring_t message) {
    FRAMEDEF frame = hud.msg_text;
    frame.Text = (string_t)message;
    frame.TextLength = strlen(message);
    /* WC3 DisplayTextToPlayer standard position is center-left (y=0.30 from screen top).
     * JASS y=0 is the baseline; positive y shifts the text upward.
     * WarSmash anchors messages at FramePoint.LEFT, y=0 (screen center) regardless of JASS y. */
    if (pos && pos->x >= 0.0f && pos->x <= UI_BASE_WIDTH && pos->y >= 0.0f && pos->y <= UI_BASE_HEIGHT)
        UI_SetPoint(&frame, FRAMEPOINT_TOPLEFT, &hud.msg_root, FRAMEPOINT_TOPLEFT, pos->x, -(0.30f - pos->y));
    return frame;
}

static bool HasTransmission(gameClient_t *client) {
    player_t *ps;

    if (!client) return false;
    ps = &client->ps;
    return ps->cinematic_portrait ||
           (ps->texts[PLAYERTEXT_SPEAKER] && ps->texts[PLAYERTEXT_SPEAKER][0]) ||
           (ps->texts[PLAYERTEXT_DIALOGUE] && ps->texts[PLAYERTEXT_DIALOGUE][0]);
}

static bool TransmissionTalking(gameClient_t *client) {
    return client && client->cinematic_voice_end_time &&
           G_Time() < client->cinematic_voice_end_time;
}

static void WriteMessageLayer(edict_t *ent, vec2_t const *pos, cstring_t message) {
    FRAMEDEF frame;

    if (!ent || !hud.msg_text.Name[0]) return;
    UI_WriteStart(LAYER_MESSAGE);
    if (message && *message) {
        frame = MessageFrame(pos, message);
        UI_WriteFrame(&hud.msg_root);
        UI_WriteFrameWithChildren(&frame, &hud.msg_root);
    }
    UI_WriteEnd(ent);
}

static void WriteStoredMessageLayer(edict_t *ent) {
    gameClient_t *client;

    if (!ent || !ent->client) return;
    client = ent->client;
    WriteMessageLayer(ent,
                      client->message.end_time ? &client->message.position : NULL,
                      client->message.end_time ? client->message.text : NULL);
}

static void WriteGameplayTransmissionPortrait(edict_t *ent) {
    gameClient_t *client;
    uiFrame_t frame;

    if (!ent || !ent->client) return;
    client = ent->client;

    UI_WriteStart(LAYER_PORTRAIT);
    if (client->ps.cinematic_portrait) {
        memset(&frame, 0, sizeof(frame));
        frame.flags.type = FT_PORTRAIT;
        frame.color = COLOR32_WHITE;
        frame.tex.index = client->ps.stats[UI_PLAYERSTAT_CINEMATIC_PORTRAIT_MODEL];
        frame.stat = client->ps.stats[UI_PLAYERSTAT_CINEMATIC_PORTRAIT_COLOR];
        frame.text = TransmissionTalking(client) ? "Portrait Talk" : "Portrait";
        UI_SetFrameRect(&frame, WC3_HUD_PORTRAIT_X, WC3_HUD_PORTRAIT_Y,
                        WC3_HUD_PORTRAIT_WIDTH, WC3_HUD_PORTRAIT_HEIGHT);
        UI_WriteProxyFrame(&frame, NULL, 0);
    }
    UI_WriteEnd(ent);
}

/* Format the active transmission exactly as it appears in the gameplay message layer. */
static void format_gameplay_transmission_message(gameClient_t *client, string_t message, size_t size) {
    cstring_t speaker, dialogue;

    if (!message || !size) return;
    message[0] = '\0';
    if (!client) return;
    speaker = client->ps.texts[PLAYERTEXT_SPEAKER];
    dialogue = client->ps.texts[PLAYERTEXT_DIALOGUE];

    if (speaker && *speaker && dialogue && *dialogue) {
        snprintf(message, size, "|cffffcc00%s:|r %s", speaker, dialogue);
    } else if (speaker && *speaker) {
        snprintf(message, size, "|cffffcc00%s|r", speaker);
    } else if (dialogue && *dialogue) {
        snprintf(message, size, "%s", dialogue);
    }
}

/* Retain a non-empty transmission in the player's bounded Message Log history. */
void UI_RecordTransmissionMessage(edict_t *ent) {
    char message[1200];

    if (!ent || !ent->client) return;
    format_gameplay_transmission_message(ent->client, message, sizeof(message));
    if (*message) UI_MessageLogAppend(ent, UI_FormatMessageText(message));
}

static void WriteGameplayTransmissionMessage(edict_t *ent) {
    char message[1200];

    if (!ent || !ent->client) return;
    format_gameplay_transmission_message(ent->client, message, sizeof(message));
    WriteMessageLayer(ent, NULL, UI_FormatMessageText(message));
}

void UI_ClearLayer(edict_t *ent, uint32_t layer) {
    if (!ent) return;
    UI_WriteStart(layer);
    UI_WriteEnd(ent);
}

void UI_InvalidateDialoguePresentation(edict_t *ent) {
    if (ent && ent->client) ent->client->presentation_dirty = true;
}

void UI_WriteDialoguePresentation(edict_t *ent) {
    gameClient_t *client;

    if (!ent || !ent->client) return;
    client = ent->client;

    /* G_LoadMap normally binds both roots. Keep presentation APIs usable before
     * map load, matching the former per-panel lazy loaders. */
    if (!hud.cinematic.CinematicPanel) UI_LoadHudCinematic();
    if (!hud.msg_text.Name[0]) UI_LoadHudMessage();

    /* svc_layout is a server->client write and is not valid until ClientBegin
     * has completed.  JASS-facing state mutations retain presentation_dirty,
     * so skipping this transport write does not discard presentation state. */
    if (!client->connected) return;

    if (client->ps.client_ui_state == CLIENT_UI_CINEMATIC) {
        UI_WriteCinematicLayer(ent);
        return;
    }
    if (client->ps.client_ui_state != CLIENT_UI_GAME) return;

    if (HasTransmission(client)) {
        WriteGameplayTransmissionPortrait(ent);
        WriteGameplayTransmissionMessage(ent);
    } else {
        UI_WriteSelectedPortraitLayer(ent);
        WriteStoredMessageLayer(ent);
    }
}

void UI_ShowInterface(edict_t *ent, bool flag, float duration) {
    (void)duration;
    if (!ent || !ent->client) return;
    ent->client->ps.client_ui_state = flag ? CLIENT_UI_GAME : CLIENT_UI_CINEMATIC;
    if (flag)
        ent->client->ps.uiflags = 1 << LAYER_CINEMATIC;
    else
        ent->client->ps.uiflags = ~(1u << LAYER_CINEMATIC);
    UI_InvalidateDialoguePresentation(ent);
}

void UI_ShowGameInterface(edict_t *ent) {
    UI_WriteDialoguePresentation(ent);
    if (ent && ent->client && ent->client->connected)
        ent->client->presentation_dirty = false;
}

typedef enum { HUD_TEXT_NORMAL, HUD_TEXT_TIMED_PLAYER, HUD_TEXT_TRANSIENT } hudTextKind_t;

static timedTextBatch_t *TimedTextBatch(gameClient_t const *client) {
    uint32_t const player = client->ps.number;
    return player < MAX_PLAYERS ? &level.timed_text_batches[player] : NULL;
}

/* One layer is written after the simulation tick. A burst of timed messages
 * sharing its anchor and lifetime is one block; the history stays per call.
 * Never truncate an incoming line to use the last few bytes of that block. */
static bool AppendTimedLine(playerMessage_t *box, cstring_t line) {
    size_t const used = strlen(box->text);
    size_t const count = strlen(line);
    bool const reset = used >= 2 && box->text[used - 2] == '|' &&
        (box->text[used - 1] == 'r' || box->text[used - 1] == 'R');
    cstring_t const sep = !reset && (strstr(box->text, "|c") || strstr(box->text, "|C")) ? "|r\n" : "\n";
    size_t const gap = strlen(sep);
    if (!used || !count || used + gap + count >= sizeof(box->text)) return false;
    memcpy(box->text + used, sep, gap);
    memcpy(box->text + used + gap, line, count + 1);
    return true;
}

static void UI_ShowTextInternal(edict_t *ent, vec2_t const *pos, cstring_t text, float duration,
                                hudTextKind_t kind) {
    gameClient_t *client;
    cstring_t resolved, message;

    if (!ent || !ent->client) return;
    /* G_LoadMap eagerly binds the HUD, but JASS tests and startup callbacks can
     * reach this API before a map exists; preserve the old lazy-init contract. */
    if (!hud.msg_text.Name[0]) UI_LoadHudMessage();
    if (!hud.msg_text.Name[0]) return;
    client = ent->client;
    resolved = UI_LevelStringSafe(text);
    message = UI_FormatMessageText(resolved);
    bool const timed = kind == HUD_TEXT_TIMED_PLAYER && duration > 0.0f && resolved && *resolved;

    if (duration < 0.0f)
        duration = (float)strlen(resolved) / WC3_MESSAGE_CHARS_PER_SECOND + WC3_MESSAGE_BASE_DURATION;
    if (duration <= 0.0f) {
        UI_ClearTextMessages(ent);
        return;
    }

    vec2_t const anchor = pos ? *pos : MAKE(vec2_t, 0.05f, 0.0f);
    uint32_t const now = G_Time();
    uint32_t const end = now + MAX(1u, (uint32_t)(duration * 1000.0f));
    timedTextBatch_t *batch = TimedTextBatch(client);
    playerMessage_t *box = &client->message;
    bool const same = timed && batch && batch->duration == duration &&
        batch->frame == level.framenum && batch->start_time == now &&
        box->end_time != 0 && box->end_time == end &&
        box->position.x == anchor.x && box->position.y == anchor.y;
    if (!same || !AppendTimedLine(box, message)) {
        snprintf(box->text, sizeof(box->text), "%s", message);
    }
    box->position = anchor;
    box->end_time = end;
    if (batch) *batch = timed ? (timedTextBatch_t){level.framenum, now, duration} : (timedTextBatch_t){0};
    if (kind != HUD_TEXT_TRANSIENT) UI_MessageLogAppend(ent, message);

    /* A gameplay transmission owns LAYER_MESSAGE while active.  Preserve an
     * ordinary message started underneath it and reveal that message when the
     * transmission ends if its own lifetime has not expired. */
    if (client->ps.client_ui_state == CLIENT_UI_GAME && HasTransmission(client)) return;
    UI_InvalidateDialoguePresentation(ent);
}

void UI_ShowText(edict_t *ent, vec2_t const *pos, cstring_t text, float duration) {
    UI_ShowTextInternal(ent, pos, text, duration, HUD_TEXT_NORMAL);
}

void UI_ShowTimedPlayerText(edict_t *ent, vec2_t const *pos, cstring_t text, float duration) {
    UI_ShowTextInternal(ent, pos, text, duration, HUD_TEXT_TIMED_PLAYER);
}

void UI_ShowTransientText(edict_t *ent, vec2_t const *pos, cstring_t text, float duration) {
    UI_ShowTextInternal(ent, pos, text, duration, HUD_TEXT_TRANSIENT);
}

void UI_ClearTextMessages(edict_t *ent) {
    gameClient_t *client;

    if (!ent || !ent->client) return;
    client = ent->client;
    timedTextBatch_t *batch = TimedTextBatch(client);
    if (batch) *batch = (timedTextBatch_t){0};
    memset(&client->message, 0, sizeof(client->message));
    if (client->ps.client_ui_state == CLIENT_UI_GAME && HasTransmission(client)) return;
    UI_InvalidateDialoguePresentation(ent);
}

void UI_WriteCinematicLayer(edict_t *ent) {
    gameClient_t *client;
    gameClient_t *previous_client;
    player_t *ps;

    if (!ent || !ent->client) return;
    client = ent->client;
    ps = &client->ps;

    if (!hud.cinematic.CinematicPanel) {
        /* A pre-map presentation has no authored cinematic root; clear the
         * client layer so the state transition still reaches the network. */
        UI_ClearLayer(ent, LAYER_CINEMATIC);
        return;
    }

    bool has_portrait = ps->cinematic_portrait != 0;
    bool has_speaker = ps->texts[PLAYERTEXT_SPEAKER] && ps->texts[PLAYERTEXT_SPEAKER][0];
    bool has_dialogue = ps->texts[PLAYERTEXT_DIALOGUE] && ps->texts[PLAYERTEXT_DIALOGUE][0];
    bool has_scene = has_portrait || has_speaker || has_dialogue;

    /* Hide the whole scene panel only when there's nothing to show. */
    UI_SetHidden(hud.cinematic.CinematicScenePanel, !has_scene);
    /* Hide portrait sub-frames individually when there's no portrait. */
    UI_SetHidden(hud.cinematic.CinematicPortraitBackground, !has_portrait);
    UI_SetHidden(hud.cinematic.CinematicPortrait, !has_portrait);
    UI_SetHidden(hud.cinematic.CinematicPortraitCover, !has_portrait);
    UI_SetHidden(hud.cinematic.CinematicSpeakerText, !has_speaker);
    UI_SetHidden(hud.cinematic.CinematicDialogueText, !has_dialogue);

    if (has_portrait) {
        /* FT_PORTRAIT serialization reads Portrait.model; Texture.Image left the transmitted model at zero. */
        UI_SetPortraitFrameModel(hud.cinematic.CinematicPortrait,
                                 ps->stats[UI_PLAYERSTAT_CINEMATIC_PORTRAIT_MODEL]);
        hud.cinematic.CinematicPortrait->Stat = ps->stats[UI_PLAYERSTAT_CINEMATIC_PORTRAIT_COLOR];
        hud.cinematic.CinematicPortrait->Text = TransmissionTalking(client) ? "Portrait Talk" : "Portrait";
    }

    if (has_speaker) {
        UI_SetText(hud.cinematic.CinematicSpeakerText, "%s", ps->texts[PLAYERTEXT_SPEAKER]);
        hud.cinematic.CinematicSpeakerText->Font.Color = MAKE(color32_t, 252, 211, 18, 255);
    }

    if (has_dialogue) {
        hud.cinematic.CinematicDialogueText->Stat = MAX_STATS + PLAYERTEXT_DIALOGUE;
        hud.cinematic.CinematicDialogueText->Font.Color = COLOR32_WHITE;
    }

    previous_client = ui_current_client;
    UI_SetCurrentClient(client);
    UI_WriteLayout(ent, hud.cinematic.CinematicPanel, LAYER_CINEMATIC);
    UI_SetCurrentClient(previous_client);
}
