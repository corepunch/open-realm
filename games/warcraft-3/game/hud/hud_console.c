/*
 * hud_console.c — ConsoleUI backdrop, minimap, resource bar.
 *
 * Draws the static chrome of the in-game HUD: the textured console
 * frame at top/bottom, the minimap viewport rect, and the gold/lumber/
 * supply/upkeep resource bar.
 *
 * Blizzard's templates supply the skin; C code handles the final
 * composition and the minimap extension.
 */

#include "hud_local.h"

#define RESOURCE_TOOLTIP_TIP_SIZE 256
#define RESOURCE_TOOLTIP_UBERTIP_SIZE 2048
#define TIME_OF_DAY_TOOLTIP_SIZE 512

/* The four 0.085-wide upper buttons end at x=0.342.  The resource bar starts
 * at x=0.46171875, leaving the retail clock/mouse-listener strip between them. */
#define TIME_OF_DAY_HOVER_X 0.342f
#define TIME_OF_DAY_HOVER_Y 0.0f
#define TIME_OF_DAY_HOVER_W 0.11971875f
#define TIME_OF_DAY_HOVER_H 0.060f

typedef struct {
    char tip[RESOURCE_TOOLTIP_TIP_SIZE];
    char ubertip[RESOURCE_TOOLTIP_UBERTIP_SIZE];
} resourceTooltipText_t;

static resourceTooltipText_t resource_tooltips[4];
static char time_of_day_tooltip[TIME_OF_DAY_TOOLTIP_SIZE];

static cstring_t UI_OptionalGlobalString(cstring_t key) {
    cstring_t value;

    if (!key || !*key) return NULL;
    value = UI_GetString(key);
    return value && strcmp(value, key) ? value : NULL;
}

static cstring_t UI_GlobalStringOrFallback(cstring_t key, cstring_t fallback) {
    cstring_t value = UI_OptionalGlobalString(key);
    return value ? value : fallback;
}

static void UI_FormatTimeOfDayTooltip(void) {
    cstring_t tip = UI_GlobalStringOrFallback(
        "TIME_OF_DAY_TOOLTIP", "Time of Day ( |Cfffed312%s|R )");
    cstring_t ubertip = UI_GlobalStringOrFallback(
        "TIME_OF_DAY_UBERTIP",
        "This is the current time of day.|N |NThe time of day can affect visibility of units and the use of some abilities.");
    cstring_t value = strstr(tip, "%s");

    /* Retail's GlobalStrings.fdf owns both the wording and the yellow time
     * color. Keep that markup intact, but substitute a client-side token so a
     * static svc_layout continues to show the live replicated clock value. */
    if (value) {
        size_t prefix = (size_t)(value - tip);
        snprintf(time_of_day_tooltip, sizeof(time_of_day_tooltip),
                 "%.*s{time}%s\n%s", (int)prefix, tip, value + 2, ubertip);
    } else {
        snprintf(time_of_day_tooltip, sizeof(time_of_day_tooltip),
                 "%s\n%s", tip, ubertip);
    }
}

static void UI_AppendTooltipText(string_t out, uint32_t out_size, cstring_t text) {
    uint32_t used;

    if (!out || !out_size || !text || !*text) return;
    used = (uint32_t)strlen(out);
    if (used >= out_size - 1) return;
    snprintf(out + used, out_size - used, "%s", text);
}

static cstring_t UI_UpkeepLabel(uint32_t tier) {
    if (tier > 1) return UI_GlobalStringOrFallback("UPKEEP_HIGH", "High Upkeep");
    if (tier == 1) return UI_GlobalStringOrFallback("UPKEEP_LOW", "Low Upkeep");
    return UI_GlobalStringOrFallback("UPKEEP_NONE", "No Upkeep");
}

static bool UI_HasLumberUpkeepTax(void) {
    FOR_LOOP(i, game.constants.upkeepLumberTaxCount) {
        if (game.constants.upkeepLumberTax[i] > 0.0001f) return true;
    }
    return false;
}

static bool UI_UpkeepBodyHasTierRanges(cstring_t text) {
    uint32_t ranges = 0;

    if (!text) return false;
    for (cstring_t p = text; *p; p++) {
        cstring_t q;
        if (!isdigit((unsigned char)*p)) continue;
        q = p;
        while (isdigit((unsigned char)*q)) q++;
        if (*q == '-' && isdigit((unsigned char)q[1])) {
            ranges++;
            p = q;
        }
    }
    return ranges >= 2;
}

static void UI_FormatUpkeepLegend(string_t out, uint32_t out_size,
                                  cstring_t info, bool use_wood_info) {
    uint32_t tier_count;

    if (!out || !out_size || !info || !*info) return;
    /* Thresholds delimit tiers; the final tier lies above the final threshold.
     * Tax arrays may be shorter, in which case gameplay clamps to their last
     * authored rate through G_GetUpkeep*RateForTier(). */
    tier_count = MIN(game.constants.upkeepUsageCount + 1, MAX_UPKEEP_TIERS + 1);

    FOR_LOOP(tier, tier_count) {
        int32_t lower = 0;
        int32_t upper;
        int32_t gold_rate = G_GetUpkeepGoldRateForTier(tier);
        int32_t lumber_rate = G_GetUpkeepLumberRateForTier(tier);
        cstring_t label = UI_UpkeepLabel(tier);
        char line[512];

        if (tier > 0 && tier - 1 < game.constants.upkeepUsageCount)
            lower = (int32_t)game.constants.upkeepUsage[tier - 1] + 1;
        if (tier < game.constants.upkeepUsageCount) {
            upper = (int32_t)game.constants.upkeepUsage[tier];
        } else if (game.constants.foodCeiling > 0) {
            upper = game.constants.foodCeiling;
        } else {
            /* Split Warcraft INFO formats require a min/max pair. If gameplay
             * has no food ceiling, keep the final reachable tier visible with
             * a compact fallback rather than silently dropping High Upkeep. */
            if (use_wood_info) {
                snprintf(line, sizeof(line), "|n%ld+ Food: %s|R (%ld%% G, %ld%% L)",
                         (long)lower, label, (long)gold_rate, (long)lumber_rate);
            } else {
                snprintf(line, sizeof(line), "|n%ld+ Food: %s|R (%ld%% income)",
                         (long)lower, label, (long)gold_rate);
            }
            UI_AppendTooltipText(out, out_size, line);
            continue;
        }

        if (upper < lower) continue;
        if (use_wood_info) {
            snprintf(line, sizeof(line), info, (int)lower, (int)upper, label,
                     (int)gold_rate, (int)lumber_rate);
        } else {
            snprintf(line, sizeof(line), info, (int)lower, (int)upper, label,
                     (int)gold_rate);
        }
        UI_AppendTooltipText(out, out_size, line);
    }
}

static void UI_FormatUpkeepUbertip(string_t out, uint32_t out_size) {
    cstring_t base = UI_OptionalGlobalString("RESOURCE_UBERTIP_UPKEEP");
    cstring_t info = NULL;
    bool wood_tax = UI_HasLumberUpkeepTax();
    bool use_wood_info = false;

    if (!out || !out_size) return;
    out[0] = '\0';
    if (base) UI_AppendTooltipText(out, out_size, base);

    /* Some data versions embed the whole tier table directly in the base
     * Ubertip. Preserve that authored/localized table. Otherwise prefer the
     * split INFO key and finally fall back to the retail row shape so older or
     * incomplete data still explains every reachable upkeep tier. */
    if (UI_UpkeepBodyHasTierRanges(base)) return;
    if (wood_tax) {
        info = UI_OptionalGlobalString("RESOURCE_UBERTIP_UPKEEP_INFO_WOOD");
        use_wood_info = info != NULL;
    }
    if (!info) info = UI_OptionalGlobalString("RESOURCE_UBERTIP_UPKEEP_INFO");
    if (!info) {
        info = UI_OptionalGlobalString("RESOURCE_UBERTIP_UPKEEP_INFO_WOOD");
        use_wood_info = info != NULL;
    }
    if (!info) {
        info = wood_tax
            ? "|n%d-%d Food: %s|R (%d%% G, %d%% L)"
            : "|n%d-%d Food: %s|R (%d%% income)";
        use_wood_info = wood_tax;
    }
    UI_FormatUpkeepLegend(out, out_size, info, use_wood_info);
}

#ifdef BZ_TESTS
bool UI_TestUpkeepBodyHasTierRanges(cstring_t text) {
    return UI_UpkeepBodyHasTierRanges(text);
}

void UI_TestFormatUpkeepLegend(string_t out, uint32_t out_size, cstring_t info, bool use_wood_info) {
    if (out && out_size) out[0] = '\0';
    UI_FormatUpkeepLegend(out, out_size, info, use_wood_info);
}
#endif

static void UI_SetResourceTooltip(frameDef_t *frame, resourceTooltipText_t *storage,
                                  cstring_t label_key, cstring_t label_fallback,
                                  cstring_t ubertip_key) {
    cstring_t label;
    cstring_t body;

    if (!frame || !storage) return;
    label = UI_GlobalStringOrFallback(label_key, label_fallback);
    body = UI_OptionalGlobalString(ubertip_key);
    /* {value} is expanded on the client from this frame's Stat binding. This
     * deliberately follows the same replicated playerstate used to draw the
     * resource bar instead of freezing the value into an older layout packet. */
    snprintf(storage->tip, sizeof(storage->tip), "%s {value}", label);
    snprintf(storage->ubertip, sizeof(storage->ubertip), "%s", body ? body : "");
    frame->Tip = storage->tip;
    frame->Ubertip = storage->ubertip[0] ? storage->ubertip : NULL;
}

static void UI_SetUpkeepTooltip(frameDef_t *frame, resourceTooltipText_t *storage,
                                uint32_t tier, int32_t gold_rate) {
    cstring_t upkeep_label;
    cstring_t upkeep_prefix;
    cstring_t income_prefix;

    if (!frame || !storage) return;
    upkeep_label = UI_UpkeepLabel(tier);
    upkeep_prefix = UI_GlobalStringOrFallback("COLON_UPKEEP", "Upkeep:");
    income_prefix = UI_GlobalStringOrFallback("COLON_GOLD_INCOME_RATE", "Gold Income Rate:");

    /* UPKEEP_* strings carry their own Warcraft color prefix and intentionally
     * omit the reset. Close it before the income-rate line so the following
     * authored text does not inherit the tier color. */
    snprintf(storage->tip, sizeof(storage->tip), "%s %s|R|n%s %ld%%",
             upkeep_prefix, upkeep_label, income_prefix, (long)gold_rate);
    UI_FormatUpkeepUbertip(storage->ubertip, sizeof(storage->ubertip));
    frame->Tip = storage->tip;
    frame->Ubertip = storage->ubertip[0] ? storage->ubertip : NULL;
}

/* Retail 1.30+ ConsoleUI.fdf hangs ConsoleTexture05/06 tiles 0.256 outside the authored 4:3 root; classic
 * archives author none.  Collect them once so each console write can gate them on the recipient's class. */
static void UI_CollectConsoleWideChrome(void) {
    hud.console_wide_count = 0;
    FOR_LOOP(i, MAX_UI_CLASSES) {
        frameDef_t *it = frames + i;
        if (!it->inuse || it->Parent != hud.console.ConsoleUI || it->Type != FT_TEXTURE) continue;
        if (!UI_IsWideChromeKey(UI_ImageKey(it->Texture.Image))) continue;
        if (hud.console_wide_count == HUD_CONSOLE_WIDE_MAX) {
            fprintf(stderr, "WC3 HUD: more than %u widescreen console tiles; extra tile stays authored\n",
                    (unsigned)HUD_CONSOLE_WIDE_MAX);
            return;
        }
        hud.console_wide[hud.console_wide_count++] = it;
    }
}

void UI_LoadHudConsole(void) {
    if (hud.console.ConsoleUI) return;
    /* ResourceBar.fdf references global resource/upkeep strings indirectly;
     * load that catalog explicitly instead of relying on another HUD panel to
     * have parsed it first. Missing strings degrade to descriptive fallbacks. */
    UI_EnsureFDF("UI\\FrameDef\\GlobalStrings.fdf");
    if (!ConsoleUI_Load(&hud.console)) return;
    UI_SetAllPoints(hud.console.ConsoleUI);
    UI_CollectConsoleWideChrome();
    ResourceBar_Load(&hud.res);
    UI_SetParent(hud.res.ResourceBarFrame, hud.console.ConsoleUI);
    UI_SetPoint(hud.res.ResourceBarFrame, FRAMEPOINT_TOPRIGHT, hud.console.ConsoleUI, FRAMEPOINT_TOPRIGHT, 0.0f, 0.0f);
    if (UpperButtonBar_Load(&hud.upper)) {
        /* UpperButtonBar.fdf is a separate authored root. Attach it to the
         * serialized ConsoleUI tree and bind the same server actions used by
         * the default F9-F12 bindings in share/config.cfg. */
        UI_SetParent(hud.upper.UpperButtonBarFrame, hud.console.ConsoleUI);
        UI_SetOnClick(hud.upper.UpperButtonBarQuestsButton, "quests");
        UI_SetOnClick(hud.upper.UpperButtonBarMenuButton, "menu");
        UI_SetOnClick(hud.upper.UpperButtonBarAlliesButton, "allies");
        UI_SetOnClick(hud.upper.UpperButtonBarChatButton, "log");
        snprintf(hud.upper_cmds[0], sizeof(hud.upper_cmds[0]), "%s", hud.upper.UpperButtonBarQuestsButton->OnClick);
        snprintf(hud.upper_cmds[1], sizeof(hud.upper_cmds[1]), "%s", hud.upper.UpperButtonBarMenuButton->OnClick);
        snprintf(hud.upper_cmds[2], sizeof(hud.upper_cmds[2]), "%s", hud.upper.UpperButtonBarAlliesButton->OnClick);
        snprintf(hud.upper_cmds[3], sizeof(hud.upper_cmds[3]), "%s", hud.upper.UpperButtonBarChatButton->OnClick);
    }
    UI_SetSize(hud.res.ResourceBarGoldText, hud.res.ResourceBarUpkeepText->Width, hud.res.ResourceBarGoldText->Height);
    UI_SetSize(hud.res.ResourceBarLumberText, hud.res.ResourceBarUpkeepText->Width, hud.res.ResourceBarLumberText->Height);
    UI_SetSize(hud.res.ResourceBarSupplyText, hud.res.ResourceBarUpkeepText->Width, hud.res.ResourceBarSupplyText->Height);
    hud.res.ResourceBarGoldText->Stat = PLAYERSTATE_RESOURCE_GOLD;
    hud.res.ResourceBarLumberText->Stat = PLAYERSTATE_RESOURCE_LUMBER;
    hud.res.ResourceBarSupplyText->Stat = PLAYERSTATE_RESOURCE_FOOD_USED;
}

static void UI_WriteTimeOfDayIndicator(gameClient_t *client) {
    uiFrame_t frame;
    uiFrame_t listener;
    cstring_t model;
    uint32_t parent;

    if (!client || !gi.RegisterMedia) return;
    model = Theme_PlayerString(client, "TimeOfDayIndicator", NULL);
    parent = UI_GetWrittenFrameNumber(hud.console.ConsoleUI);
    if (!model || !*model || !parent) return;

    memset(&frame, 0, sizeof(frame));
    frame.flags.type = FT_SPRITE;
    frame.color = COLOR32_WHITE;
    frame.tex.index = GI_ModelIndex(&gi, model);
    frame.stat = UI_PLAYERSTAT_ENV_PHASE;
    frame.flagsvalue |= UIFLAG_SPRITE_STAT_SEQUENCE;
    frame.value = (float)UI_PLAYERSTAT_ENV_VARIANT;
    frame.text = "#0";
    if (!frame.tex.index) return;

    /* Warsmash/retail-style time art is authored in model-space and anchored
     * at ConsoleUI's bottom-left; the model itself owns the clock geometry. */
    UI_SetFramePoint(&frame.points.x[FPP_MIN], FPP_MIN, UI_PARENT, 0.0f, false);
    UI_SetFramePoint(&frame.points.y[FPP_MAX], FPP_MAX, UI_PARENT, 0.0f, true);
    UI_WriteProxyFrameToParent(&frame, NULL, 0, parent);

    /* Retail exposes a distinct "Day Time Clock Mouse Listener" beneath the
     * clock origin frame. Mirror that separation: the model remains a passive
     * sprite while an invisible FRAME supplies the hover rect and tooltip. */
    UI_FormatTimeOfDayTooltip();
    memset(&listener, 0, sizeof(listener));
    listener.flags.type = FT_FRAME;
    listener.stat = UI_PLAYERSTAT_ENV_PHASE;
    listener.value = game.constants.gameDayHours > 0.0f
        ? game.constants.gameDayHours : 24.0f;
    listener.tooltip = time_of_day_tooltip;
    listener.size.width = TIME_OF_DAY_HOVER_W;
    listener.size.height = TIME_OF_DAY_HOVER_H;
    UI_SetFramePoint(&listener.points.x[FPP_MIN], FPP_MIN, UI_PARENT,
                     TIME_OF_DAY_HOVER_X, false);
    UI_SetFramePoint(&listener.points.y[FPP_MIN], FPP_MIN, UI_PARENT,
                     TIME_OF_DAY_HOVER_Y, true);
    UI_WriteProxyFrameToParent(&listener, NULL, 0, parent);
}

/* Native attention art has no FDF frame; anchor its authored model to the real button. */
static void UI_WriteQuestIndicator(gameClient_t *client) {
    uint32_t parent = UI_GetWrittenFrameNumber(hud.upper.UpperButtonBarQuestsButton);
    cstring_t model;
    uiFrame_t frame = { .flags.type = FT_SPRITE, .color = COLOR32_WHITE, .text = "Stand" };
    if (!client || client->quest_until <= level.time || !parent) return;
    model = Theme_PlayerString(client, "QuestChangedParticles", NULL);
    if (!model || !*model) {
        fprintf(stderr, "WC3: missing QuestChangedParticles skin model\n");
        return;
    }
    frame.tex.index = GI_ModelIndex(&gi, model);
    if (!frame.tex.index) {
        fprintf(stderr, "WC3: unable to register quest indicator %s\n", model);
        return;
    }
    frame.flagsvalue |= UIFLAG_SPRITE_OVERLAY;
    UI_SetFramePoint(&frame.points.x[FPP_MIN], FPP_MIN, UI_PARENT, 0, false);
    UI_SetFramePoint(&frame.points.y[FPP_MIN], FPP_MAX, UI_PARENT, 0, true);
    UI_WriteProxyFrameToParent(&frame, NULL, 0, parent);
}

void UI_WriteMinimapFrame(void) {
    uiFrame_t frame;
    memset(&frame, 0, sizeof(frame));
    frame.flags.type = FT_MINIMAP;
    frame.color = COLOR32_WHITE;
    frame.tex.coord[1] = 0xff;
    frame.tex.coord[3] = 0xff;
    UI_SetFrameRect(&frame, 0.0070f, 0.4525f, 0.1395f, 0.1395f);
    UI_WriteProxyFrame(&frame, NULL, 0);
}

void UI_WriteConsoleBackdrop(gameClient_t *client, int32_t food_used, int32_t food_cap) {
    uint32_t upkeep_tier;
    cstring_t upkeep_text;
    color32_t upkeep_color;
    int32_t gold_rate;

    /* Keep symbolic DecorateFileNames keys in the payload; the local WC3 UI
     * resolves them for the recipient's race when the image configstring loads. */
    UI_SetCurrentClient(client);
    if (!hud.console.ConsoleUI) {
        UI_SetCurrentClient(NULL);
        return;
    }

    if (hud.upper.UpperButtonBarFrame) {
        frameDef_t *buttons[] = {
            hud.upper.UpperButtonBarQuestsButton,
            hud.upper.UpperButtonBarMenuButton,
            hud.upper.UpperButtonBarAlliesButton,
            hud.upper.UpperButtonBarChatButton,
        };
        FOR_LOOP(i, 4) UI_SetOnClick(buttons[i], "%s", hud.upper_cmds[i]);
    }

    gold_rate = (int32_t)client->ps.stats[PLAYERSTATE_GOLD_UPKEEP_RATE];

    upkeep_tier = G_GetPlayerUpkeepTier(client);
    upkeep_text = UI_UpkeepLabel(upkeep_tier);
    upkeep_color = upkeep_tier > 1 ? MAKE(color32_t, 255, 64, 64, 255)
                 : upkeep_tier == 1 ? MAKE(color32_t, 255, 200, 64, 255)
                                    : MAKE(color32_t, 96, 255, 96, 255);
    UI_SetText(hud.res.ResourceBarUpkeepText, "%s", upkeep_text);
    hud.res.ResourceBarUpkeepText->Font.Color = upkeep_color;
    hud.res.ResourceBarSupplyText->Font.Color = food_used > food_cap
        ? MAKE(color32_t, 255, 64, 64, 255)
        : COLOR32_WHITE;

    /* Resource-bar tooltip listeners follow these named value frames. Their
     * headings contain a client-side {value} token so hover text always uses
     * the same current Stat value as the visible resource bar. */
    UI_SetResourceTooltip(hud.res.ResourceBarGoldText, &resource_tooltips[0],
                          "COLON_GOLD", "Gold:", "RESOURCE_UBERTIP_GOLD");
    UI_SetResourceTooltip(hud.res.ResourceBarLumberText, &resource_tooltips[1],
                          "COLON_LUMBER", "Lumber:", "RESOURCE_UBERTIP_LUMBER");
    UI_SetResourceTooltip(hud.res.ResourceBarSupplyText, &resource_tooltips[2],
                          "COLON_FOOD", "Food:", "RESOURCE_UBERTIP_SUPPLY");
    UI_SetUpkeepTooltip(hud.res.ResourceBarUpkeepText, &resource_tooltips[3],
                        upkeep_tier, gold_rate);

    /* Class-gated chrome: a standard client never receives the extension tiles, so their configstrings are
     * only ever registered by a wide client's write (docs/architecture/ui-canvas.md). */
    FOR_LOOP(i, hud.console_wide_count) UI_SetHidden(hud.console_wide[i], client->canvas != UI_CANVAS_WIDE);
    UI_WriteFrameWithChildren(hud.console.ConsoleUI, NULL);
    UI_WriteTimeOfDayIndicator(client);
    UI_WriteQuestIndicator(client);
    /* Resource-bar fields are present even with no unit selected, so the
     * console layer must carry its own standard tooltip presentation frame. */
    UI_WriteTooltipFrame();
    UI_SetCurrentClient(NULL);
}
