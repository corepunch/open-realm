/* Server-authored multiboard / Team Resources presentation. */
#include "hud_local.h"

#define BZ_WC3_MB_WIDTH 0.287f // FDF units; widened for the resource columns while keeping the panel right-aligned
#define BZ_WC3_MB_MIN_NAME_WIDTH 0.105f // FDF units; minimum name column preserving the prior resource alignment
#define BZ_WC3_MB_NAME_CHAR_WIDTH 0.0058f // FDF units per byte; estimate name-column width before placing resource columns
#define BZ_WC3_MB_NAME_MAX_WIDTH 0.300f // FDF units; cap name expansion so long names retain the resource panel
#define WC3_MB_ROW_HEIGHT 0.016f // FDF units; one resource/cell row at HUD_FONT_SIZE
#define WC3_MB_HEADER_HEIGHT 0.020f // FDF units; title strip text height
#define WC3_MB_HEADER_PAD 0.006f // FDF units; title strip padding above/below the text
#define WC3_MB_PANEL_GAP 0.001f // FDF units; gap between the title strip and the body panel
#define WC3_MB_TOP 0.040f // FDF units; stack origin below the top edge, before timer/leaderboard offsets

static uint32_t MultiboardFont(void) {
    frameDef_t *title = hud.leaderboard.LeaderboardTitle;
    uint32_t font = title ? UI_LiveFont(title->Font.Index) : 0;
    return font ? font : GI_FontIndex(&gi, "Fonts\\FRIZQT__.TTF", HUD_FONT_SIZE);
}

static color32_t MultiboardPlayerColor(uint32_t color) {
    static color32_t const colors[] = {
        { 255, 3, 3, 255 }, { 0, 66, 255, 255 }, { 28, 230, 185, 255 }, { 84, 0, 129, 255 },
        { 255, 252, 1, 255 }, { 254, 138, 14, 255 }, { 32, 192, 0, 255 }, { 229, 91, 176, 255 },
        { 149, 150, 151, 255 }, { 126, 191, 241, 255 }, { 16, 98, 70, 255 }, { 78, 42, 4, 255 },
        { 155, 0, 0, 255 }, { 0, 0, 195, 255 }, { 0, 234, 255, 255 }, { 190, 0, 254, 255 },
        { 235, 205, 135, 255 }, { 248, 164, 139, 255 }, { 191, 255, 128, 255 }, { 220, 185, 235, 255 },
        { 40, 40, 40, 255 }, { 235, 240, 255, 255 }, { 0, 120, 30, 255 }, { 164, 111, 51, 255 },
    };
    return colors[MIN(color, 23u)];
}

static void MultiboardIcon(uint32_t parent, float x, float y, cstring_t art) {
    uiFrame_t frame = { 0 };
    frame.flags.type = FT_TEXTURE;
    frame.flagsvalue |= UIFLAG_TEXTURE_OVERLAY;
    frame.parent = parent;
    frame.tex.index = UI_LoadTexture(art, true);
    UI_SetFrameRect(&frame, x, y, 0.013f, 0.013f);
    frame.points.x[FPP_MIN].relativeTo = UI_PARENT;
    frame.points.y[FPP_MIN].relativeTo = UI_PARENT;
    UI_WriteProxyFrame(&frame, NULL, 0);
}

static uiBackdrop_t MultiboardBackdrop(void);

static void MultiboardButton(uint32_t parent, float x, float y, float w, float h,
                             cstring_t text) {
    uiFrame_t frame = { 0 };
    uiLabel_t label = { 0 };
    frame.flags.type = FT_STRING;
    frame.parent = parent;
    frame.text = text;
    frame.onclick = "team_resources_toggle";
    frame.color = COLOR32_WHITE;
    label.font = MultiboardFont();
    label.textalignx = FONT_JUSTIFYCENTER;
    label.textaligny = FONT_JUSTIFYMIDDLE;
    UI_SetFrameRect(&frame, x, y, w, h);
    frame.points.x[FPP_MIN].relativeTo = UI_PARENT;
    frame.points.y[FPP_MIN].relativeTo = UI_PARENT;
    UI_WriteProxyFrame(&frame, &label, sizeof(label));
}

static void MultiboardTitle(uint32_t parent, float x, float right_x, float y,
                            float w, float h, bool fit_text) {
    uiFrame_t frame = { 0 };
    uiNameTag_t tag = { 0 };
    frame.flags.type = FT_NAMETAG;
    if (fit_text) frame.flagsvalue |= UIFLAG_SIZE_TO_CONTENT;
    frame.parent = parent;
    frame.text = "Team Resources";
    frame.color = hud.leaderboard_default_title_color.a
        ? hud.leaderboard_default_title_color : COLOR32_WHITE;
    frame.size.height = h;
    tag = MAKE(uiNameTag_t,
        .background = MultiboardBackdrop(),
        .text = {
            .font = MultiboardFont(),
            .textalignx = FONT_JUSTIFYLEFT,
            .textaligny = FONT_JUSTIFYMIDDLE,
        },
        .padding_x = 0.007f,
        .padding_y = 0.003f,
    );
    if (fit_text) {
        UI_SetFramePoint(&frame.points.x[FPP_MAX], FPP_MAX, UI_PARENT,
                         right_x - UI_BASE_WIDTH, false);
        UI_SetFramePoint(&frame.points.y[FPP_MIN], FPP_MIN, UI_PARENT, y, true);
    } else {
        UI_SetFrameRect(&frame, x, y, w, h);
    }
    frame.points.x[FPP_MAX].relativeTo = UI_PARENT;
    frame.points.y[FPP_MIN].relativeTo = UI_PARENT;
    UI_WriteProxyFrame(&frame, &tag, sizeof(tag));
}

static void MultiboardText(uint32_t parent, float x, float y, float w, float h,
                           cstring_t value, color32_t color, uiFontJustificationH_t align) {
    uiFrame_t frame = { 0 };
    uiLabel_t label = { 0 };
    frame.flags.type = FT_STRING;
    frame.parent = parent;
    frame.text = value && *value ? value : " ";
    frame.color = color.a ? color : COLOR32_WHITE;
    label.font = MultiboardFont();
    label.textalignx = align;
    label.textaligny = FONT_JUSTIFYMIDDLE;
    UI_SetFrameRect(&frame, x, y, w, h);
    frame.points.x[FPP_MIN].relativeTo = UI_PARENT;
    frame.points.y[FPP_MIN].relativeTo = UI_PARENT;
    UI_WriteProxyFrame(&frame, &label, sizeof(label));
}

static uint32_t MultiboardRoot(void) {
    uiFrame_t root = { 0 };
    uint32_t number = ui_next_frame_number;
    root.flags.type = FT_SIMPLEFRAME;
    root.flagsvalue |= UIFLAG_EXTEND_WIDESCREEN_X;
    UI_SetFrameRect(&root, 0, 0, UI_BASE_WIDTH, UI_BASE_HEIGHT);
    UI_WriteProxyFrame(&root, NULL, 0);
    return number;
}

static void MultiboardPanel(uint32_t parent, float x, float y, float w, float h) {
    frameDef_t const *style = hud.leaderboard.LeaderboardBackdrop;
    uiFrame_t frame = { 0 };
    frame.flags.type = FT_BACKDROP;
    frame.parent = parent;
    frame.color = style && style->Color.a ? style->Color : COLOR32_WHITE;
    UI_SetFrameRect(&frame, x, y, w, h);
    frame.points.x[FPP_MIN].relativeTo = UI_PARENT;
    frame.points.y[FPP_MIN].relativeTo = UI_PARENT;
    uiBackdrop_t backdrop = MultiboardBackdrop();
    UI_WriteProxyFrame(&frame, &backdrop, sizeof(backdrop));
}

static uiBackdrop_t MultiboardBackdrop(void) {
    frameDef_t const *style = hud.leaderboard.LeaderboardBackdrop;
    if (!style) return (uiBackdrop_t){ 0 };
    return MAKE(uiBackdrop_t,
        .CornerFlags = style->Backdrop.CornerFlags,
        .CornerSize = style->Backdrop.CornerSize,
        .BackgroundSize = style->Backdrop.BackgroundSize,
        .BackgroundInsets = {
            style->Backdrop.BackgroundInsets[0], style->Backdrop.BackgroundInsets[1],
            style->Backdrop.BackgroundInsets[2], style->Backdrop.BackgroundInsets[3],
        },
        .EdgeFile = UI_LiveImage(style->Backdrop.EdgeFile),
        .Background = UI_LiveImage(style->Backdrop.Background),
        .TileBackground = style->Backdrop.TileBackground,
        .Opaque = !style->Backdrop.BlendAll,
        .Mirrored = style->Backdrop.Mirrored,
    );
}

/* The client edits text locally; the game owns its position, prompt and art. */
void UI_WriteMessageInputLayout(edict_t *ent) {
    uiFrame_t frame = {0};
    uiLabel_t label = {0};
    uint32_t root;
    if (!ent || !ent->client || !ent->client->connected) return;
    UI_WriteStart(LAYER_CLIENT_MESSAGE);
    root = MultiboardRoot();
    MultiboardPanel(root, 0.18f, 0.29f, 0.44f, 0.036f);
    frame.flags.type = FT_STRING;
    frame.parent = root;
    frame.stat = UI_STAT_CLIENT_MESSAGE_TEXT;
    frame.text = "Message: ";
    frame.color = COLOR32_WHITE;
    label.font = MultiboardFont();
    label.textalignx = FONT_JUSTIFYLEFT;
    label.textaligny = FONT_JUSTIFYMIDDLE;
    UI_SetFrameRect(&frame, 0.19f, 0.294f, 0.42f, 0.028f);
    frame.points.x[FPP_MIN].relativeTo = UI_PARENT;
    frame.points.y[FPP_MIN].relativeTo = UI_PARENT;
    UI_WriteProxyFrame(&frame, &label, sizeof(label));
    UI_WriteEnd(ent);
}


static uint32_t MultiboardTeamRows(uint32_t viewer) {
    uint32_t count = 0;
    FOR_LOOP(i, PLAYER_NEUTRAL_AGGRESSIVE) {
        if (!G_CanViewTeamResources(viewer, i)) continue;
        FOR_LOOP(slot, (uint32_t)game.max_clients) {
            if (game.clients[slot].ps.number == i) { count++; break; }
        }
    }
    return count;
}

static float MultiboardTeamNameWidth(uint32_t viewer) {
    size_t max_chars = 0;
    FOR_LOOP(i, PLAYER_NEUTRAL_AGGRESSIVE) {
        if (!G_CanViewTeamResources(viewer, i)) continue;
        FOR_LOOP(slot, (uint32_t)game.max_clients) {
            cstring_t name;
            if (game.clients[slot].ps.number != i) continue;
            name = game.clients[slot].ps.name ? game.clients[slot].ps.name : "";
            max_chars = MAX(max_chars, strlen(name));
            break;
        }
    }
    return MIN(BZ_WC3_MB_NAME_MAX_WIDTH,
               MAX(BZ_WC3_MB_MIN_NAME_WIDTH, (float)max_chars * BZ_WC3_MB_NAME_CHAR_WIDTH + 0.006f));
}

void UI_WriteMultiboard(edict_t *ent) {
    gameClient_t *client;
    multiboard_t *board;
    uint32_t client_index, viewer, root, rows = 0, cols = 0;
    bool team = false, minimized = false;
    float width = BZ_WC3_MB_WIDTH, name_width = BZ_WC3_MB_MIN_NAME_WIDTH;
    float height, body_height, body_y, x, y;

    if (!ent || !(client = ent->client)) return;
    client_index = (uint32_t)(client - game.clients);
    viewer = client->ps.number;
    board = G_VisibleMultiboard(client_index);
    if (!board && !G_IsMultiboardSuppressed(&client->ps)) {
        rows = MultiboardTeamRows(viewer);
        team = rows > 0;
        cols = 4;
        minimized = (level.team_resources_collapsed_clients & (1u << client_index)) != 0;
    } else if (board) {
        rows = MIN(board->rows, (uint32_t)MAX_MULTIBOARD_ROWS);
        cols = MIN(board->cols, (uint32_t)MAX_MULTIBOARD_COLS);
        minimized = (board->minimized_clients & (1u << client_index)) != 0;
        /* Maps size columns through MultiboardSetItemWidth; the panel follows the widest row. */
        {
            float widest = 0.0f;
            FOR_LOOP(r, rows) {
                float row_width = 0.0f;
                FOR_LOOP(c, cols) row_width += board->cells[r * MAX_MULTIBOARD_COLS + c].width;
                if (row_width > widest) widest = row_width;
            }
            if (widest > 0.0f) width = widest + 0.014f;
        }
    }
    if (team) {
        name_width = MultiboardTeamNameWidth(viewer);
        width += name_width - BZ_WC3_MB_MIN_NAME_WIDTH;
    }
    if (!team && !board) { UI_ClearLayer(ent, WC3_LAYER_MULTIBOARD); return; }

    body_height = team
        ? (minimized ? 0.0f : rows * WC3_MB_ROW_HEIGHT + 0.012f)
        : (minimized ? 0.0f : rows * WC3_MB_ROW_HEIGHT) + 0.006f;
    height = team ? WC3_MB_HEADER_HEIGHT + WC3_MB_HEADER_PAD +
                    (minimized ? 0.0f : WC3_MB_PANEL_GAP + body_height)
                  : WC3_MB_HEADER_HEIGHT + body_height;
    x = UI_BASE_WIDTH - width - HUD_HERO_SHORTCUT_EDGE_X;
    /* Timer, leaderboard, title and resources form one top-right stack. */
    y = WC3_MB_TOP + UI_TimerDialogLeaderboardOffset(viewer)
        + UI_LeaderboardMultiboardOffset(viewer);
    UI_SetCurrentClient(client);
    UI_WriteStart(WC3_LAYER_MULTIBOARD);
    root = MultiboardRoot();
    if (team) {
        /* Keep the Team Resources heading in its own bordered strip directly
         * above the resource rows, matching the stock stacked HUD panels. */
        float const header_height = WC3_MB_HEADER_HEIGHT + WC3_MB_HEADER_PAD;
        float const header_square = header_height;
        float const title_width = width - header_square - WC3_MB_PANEL_GAP;
        float const square_x = x + title_width + WC3_MB_PANEL_GAP;
        body_y = y + header_height + WC3_MB_PANEL_GAP;
        if (!minimized) MultiboardPanel(root, x, body_y, width, body_height);
        if (minimized)
            MultiboardTitle(root, x, x + title_width, y,
                            title_width, header_height, true);
        else
            MultiboardPanel(root, x, y, title_width, header_height);
        MultiboardPanel(root, square_x, y, header_square, header_height);
        if (!minimized)
            MultiboardText(root, x + 0.007f, y + 0.003f,
                           title_width - 0.014f, WC3_MB_HEADER_HEIGHT,
                           "Team Resources", hud.leaderboard_default_title_color,
                           FONT_JUSTIFYLEFT);
        MultiboardButton(root, square_x, y + 0.003f, header_square,
                         WC3_MB_HEADER_HEIGHT, minimized ? "+" : "-");
    } else {
        body_y = y;
        MultiboardPanel(root, x, y, width, height);
        MultiboardText(root, x + 0.007f, y,
                       width - 0.014f, WC3_MB_HEADER_HEIGHT, board->title,
                       hud.leaderboard_default_title_color, FONT_JUSTIFYLEFT);
    }
    if (!minimized) {
        if (team) {
            uint32_t row = 0;
            FOR_LOOP(i, PLAYER_NEUTRAL_AGGRESSIVE) {
                player_t *owner;
                gameClient_t *owner_client;
                char gold[32], lumber[32], food[32];
                int32_t food_used, food_cap;
                float yy;
                if (!G_CanViewTeamResources(viewer, i)) continue;
                owner_client = NULL;
                FOR_LOOP(slot, (uint32_t)game.max_clients)
                    if (game.clients[slot].ps.number == i) { owner_client = &game.clients[slot]; break; }
                if (!owner_client) continue;
                owner = &owner_client->ps;
                yy = body_y + 0.006f + row++ * WC3_MB_ROW_HEIGHT;
                snprintf(gold, sizeof(gold), "%ld", (long)owner->stats[PLAYERSTATE_RESOURCE_GOLD]);
                snprintf(lumber, sizeof(lumber), "%ld", (long)owner->stats[PLAYERSTATE_RESOURCE_LUMBER]);
                food_used = owner->stats[PLAYERSTATE_RESOURCE_FOOD_USED];
                food_cap = G_GetEffectiveFoodCap(owner_client);
                snprintf(food, sizeof(food), "%ld/%ld",
                         (long)food_used, (long)food_cap);
                MultiboardText(root, x + 0.007f, yy, name_width - 0.007f, WC3_MB_ROW_HEIGHT,
                               owner->name, MultiboardPlayerColor(owner->color), FONT_JUSTIFYLEFT);
                MultiboardIcon(root, x + name_width, yy + 0.0015f, "GoldIcon");
                MultiboardText(root, x + name_width + 0.014f, yy, 0.040f, WC3_MB_ROW_HEIGHT,
                               gold, hud.leaderboard_default_item_color, FONT_JUSTIFYLEFT);
                MultiboardIcon(root, x + name_width + 0.056f, yy + 0.0015f, "LumberIcon");
                MultiboardText(root, x + name_width + 0.070f, yy, 0.040f, WC3_MB_ROW_HEIGHT,
                               lumber, hud.leaderboard_default_item_color, FONT_JUSTIFYLEFT);
                MultiboardIcon(root, x + name_width + 0.112f, yy + 0.0015f, "SupplyIcon");
                MultiboardText(root, x + name_width + 0.126f, yy, 0.054f, WC3_MB_ROW_HEIGHT,
                               food, food_used >= food_cap
                                   ? MAKE(color32_t, 255, 64, 64, 255)
                                   : MAKE(color32_t, 96, 255, 96, 255),
                               FONT_JUSTIFYLEFT);
            }
        } else if (cols) {
            FOR_LOOP(r, rows) FOR_LOOP(c, cols) {
                struct gmultiboardcell_s const *cell =
                    &board->cells[r * MAX_MULTIBOARD_COLS + c];
                float cw = cell->width > 0.0f ? cell->width : (width - 0.014f) / cols;
                float xx = x + 0.007f;
                /* HUD Y grows downward: title on top, first row right below it. */
                float yy = y + WC3_MB_HEADER_HEIGHT + r * WC3_MB_ROW_HEIGHT;
                FOR_LOOP(prev, c) {
                    float const pw = board->cells[r * MAX_MULTIBOARD_COLS + prev].width;
                    xx += pw > 0.0f ? pw : (width - 0.014f) / cols;
                }
                if (cell->show_icon && cell->icon[0]) {
                    uiFrame_t icon = { 0 };
                    icon.flags.type = FT_TEXTURE;
                    icon.flagsvalue |= UIFLAG_TEXTURE_OVERLAY;
                    icon.parent = root;
                    icon.tex.index = GI_ImageIndex(&gi, cell->icon);
                    UI_SetFrameRect(&icon, xx, yy + 0.001f, 0.012f, 0.012f);
                    icon.points.x[FPP_MIN].relativeTo = UI_PARENT;
                    icon.points.y[FPP_MIN].relativeTo = UI_PARENT;
                    UI_WriteProxyFrame(&icon, NULL, 0);
                    xx += 0.013f;
                    cw -= 0.013f;
                }
                if (cell->show_value)
                    MultiboardText(root, xx, yy, cw, WC3_MB_ROW_HEIGHT, cell->value,
                                   cell->value_color_set ? cell->value_color : COLOR32_WHITE,
                                   FONT_JUSTIFYLEFT);
            }
        }
    }
    UI_WriteEnd(ent);
}

void G_UpdateMultiboards(void) {
    uint32_t dirty = level.multiboard_dirty_clients;
    FOR_LOOP(i, MIN((uint32_t)game.max_clients, (uint32_t)MAX_CLIENTS)) {
        edict_t *ent;
        if (!(dirty & (1u << i))) continue;
        if (game.clients[i].connected) {
            ent = G_GetPlayerEntityByNumber(game.clients[i].ps.number);
            if (ent && ent->client) UI_WriteMultiboard(ent);
        }
        level.multiboard_dirty_clients &= ~(1u << i);
    }
}

/* Resource transactions may belong to a computer or departed owner, and the
 * per-frame resource compare pass reports those owners too.  Dirty only
 * connected allied viewers; the regular multiboard pass coalesces multiple
 * changes into one HUD write per viewer. */
void G_MarkMultiboardPlayerDirty(uint32_t owner) {
    if (owner >= PLAYER_NEUTRAL_AGGRESSIVE) return;
    FOR_LOOP(i, MIN((uint32_t)game.max_clients, (uint32_t)MAX_CLIENTS)) {
        gameClient_t *viewer = &game.clients[i];
        if (viewer->connected && G_CanViewTeamResources(viewer->ps.number, owner))
            level.multiboard_dirty_clients |= 1u << i;
    }
}
