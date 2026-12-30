/* The retail shell is a stack of glue screens. Home's content feed and the
 * social controls are online-only. The navigation and menu remain local. */
#include "../menu_screen.h"
#include "../menu_catalog.h"
#include "../retail_custom.h"
#include "client/keys.h"
#include <time.h>
#include <ctype.h>

static struct {
    sc2BaseFrame_t *tabs[7], *menu, *panel, *options, *quit, *close, *clock;
    sc2BaseFrame_t *dialog, *title, *message, *yes, *no;
    sc2BaseFrame_t *campaign, *custom, *replay;
    sc2BaseFrame_t *login, *guest_button, *login_quit, *login_options, *nav, *foreground;
    bool guest;
    sc2BaseFrame_t *actions[8];
    unsigned count, tab;
    sc2MenuPage_t page;
    char time[16], subtitle[96];
    time_t minute;
} retail_menu;

static cstring_t const retail_tabs[] = {
    "HomeButton", "CampaignButton", "CooperativeButton", "MultiplayerButton",
    "CustomButton", "CollectionButton", "ReplayButton",
};

/* Do not allocate atlases or solve anchors for Battle.net feeds, animation
 * tracks, or service-owned controls outside the installed offline screens. */
static bool SC2_RetailInclude(sc2Frame_t const *f) {
    cstring_t parent = f->parent ? f->parent->name : "";
    cstring_t name = f->name;
    if (!strcmp(parent, "OfflineLogin"))
        return !strcmp(name, "Logo") || !strcmp(name, "LogoGlow") || !strcmp(name, "ExpansionTitle") || !strcmp(name, "LoginPanel") || !strcmp(name, "GuestButton") ||
            !strcmp(name, "ManageButton") || !strcmp(name, "OptionsButton") || !strcmp(name, "QuitButton");
    if (!strcmp(parent, "Account") || !strcmp(parent, "Password")) return !strcmp(name, "Image");
    if (!strcmp(parent, "GlueUI"))
        return !strcmp(name, "Anchor_Header") || !strcmp(name, "Anchor_Standard_Left") ||
            !strcmp(name, "Anchor_ActionButton") || !strcmp(name, "Anchor_OldContentContainer_Top") ||
            !strcmp(name, "Anchor_StandardContentContainer_Left") || !strcmp(name, "Anchor_OldContentContainer_Right") ||
            !strcmp(name, "Anchor_OldContentSidebar_Left");
    if (!strcmp(parent, "ScreenSingle")) return !strcmp(name, "CampaignSelectionPanel");
    if (!strcmp(parent, "CampaignSelectionPanel"))
        return !strcmp(name, "ForegroundFrame") || strstr(name, "Anchor") || strstr(name, "HitTest");
    if (!strcmp(parent, "ForegroundFrame")) return !strncmp(name, "FloatingContainer_", 18) || !strcmp(name, "Vignette");
    if (!strncmp(parent, "FloatingContainer_", 18))
        return !strcmp(name, "Background") || !strcmp(name, "Title") || !strcmp(name, "Divider") ||
            !strcmp(name, "EpisodeNumber") || !strcmp(name, "ProgressText");
    if (!strcmp(parent, "ScreenCustom")) return !strcmp(name, "OfflineTabControl") || !strcmp(name, "Vignette");
    if (!strcmp(parent, "OfflineTabControl")) return !strcmp(name, "OfflineMelee");
    if (!strcmp(parent, "OfflineMelee"))
        return strcmp(name, "Loading") && strcmp(name, "FilterEditBox") && strcmp(name, "ExpansionPulldown") &&
               strcmp(name, "JoinListBGBlur");
    if (!strcmp(parent, "ScrollBar")) return false;
    if (!strncmp(parent, "Item", 4))
        return !strcmp(name, "Name") || !strcmp(name, "NormalImage") || !strcmp(name, "HoverImage") || !strcmp(name, "SelectedImage");
    if (!strcmp(parent, "ScreenReplay"))
        return !strcmp(name, "AnchorFrame") || !strcmp(name, "TitleLabel") || !strcmp(name, "ReplayPanel") ||
               !strcmp(name, "AcceptButton") || !strcmp(name, "CreateLobbyButton");
    if (!strcmp(parent, "ReplayPanel"))
        return !strcmp(name, "FileListContainer") || !strcmp(name, "DetailersContainerOuterBorderImage") ||
               !strcmp(name, "DetailsContainerTitleLabel") || !strcmp(name, "ListEmptyLabel");
    if (!strcmp(parent, "FileListContainer"))
        return !strcmp(name, "ListContainerOuterBorder") || !strcmp(name, "NameButton") ||
               !strcmp(name, "DateButton") || !strcmp(name, "NameButtonLabel") || !strcmp(name, "DateButtonLabel");
    if (!strcmp(parent, "NameButton") || !strcmp(parent, "DateButton")) return false;
    if (!strcmp(parent, "ScreenNavigationSC2")) return !strcmp(name, "NavigationContainer");
    if (!strcmp(parent, "NavigationContainer")) {
        if (!strncmp(name, "ButtonDivider", 13) || !strcmp(name, "Background") ||
            !strcmp(name, "BackgroundHexShimmer")) return true;
        FOR_LOOP(i, sizeof(retail_tabs) / sizeof(*retail_tabs))
            if (!strcmp(name, retail_tabs[i])) return true;
        return false;
    }
    if (!strcmp(parent, "ScreenForegroundSC2")) return !strcmp(name, "SocialContainer");
    if (!strcmp(parent, "SocialContainer"))
        return !strcmp(name, "MenuButton") || !strcmp(name, "MenuPanel") || !strcmp(name, "GlueClock");
    if (!strcmp(parent, "MenuPanel") && !strcmp(name, "RegionPulldown")) return false;
    return strcmp(name, "NewContentFrame") && strcmp(name, "StimpackCacheFrame") &&
        strcmp(name, "TimeFormatFrame") && strcmp(name, "CoopXPBoostTooltipFormatFrame") &&
        strcmp(name, "CoopStimpackContainer");
}

static struct { cstring_t container, title; } const retail_campaigns[] = {
    { "FloatingContainer_Liberty", "@UI/ExpansionLevel/WingsOfLiberty" },
    { "FloatingContainer_Swarm", "@UI/ExpansionLevel/HeartOfTheSwarm" },
    { "FloatingContainer_Void", "@UI/ExpansionLevel/LegacyOfTheVoid" },
    { "FloatingContainer_Nova", "@UI/NovaCovertOps" },
};

static bool SC2_RetailLoad(void) {
    static struct { cstring_t path, names[10]; } const files[] = {
        { "UI/Layout/Common/StandardConstants.SC2Layout", { NULL } },
        { "UI/Layout/Common/StandardNavigationTemplates.SC2Layout",
          { "BattlenetTopNavButtonTemplate", "BattlenetTopNavHomeButtonTemplate" } },
        { "UI/Layout/Common/StandardBattlenetTemplates.SC2Layout",
          { "BattlenetStandardButtonTemplate", "StandardGlueClock", "StandardSmallPanelTemplate",
            "BattlenetAlternateButtonTemplate", "BattlenetFilePanelBaseTemplate", "GameLaunchFilePanelBaseTemplate",
            "BattlenetReplayPanel", "BattlenetFileListButtonTemplate", "BattlenetEditBoxTemplate" } },
        { "UI/Layout/Common/StandardTemplates.SC2Layout", { "StandardButtonTemplate", "StandardButtonAlternateTemplate" } },
        { "UI/Layout/Common/StandardDialog.SC2Layout", { "DialogTemplate", "StandardDialogTemplate", "ConfirmationDialogTemplate" } },
        { "UI/Layout/Glue/ScreenBackgroundSC2.SC2Layout", { "BackgroundCutsceneTemplate" } },
        { "UI/Layout/Glue/ScreenLoginUnified.SC2Layout", { "ScreenLoginUnified" } },
        { "UI/Layout/Glue/OfflineLogin.SC2Layout", { "OfflineButtonGlow", "OfflineButtonBorder", "OfflineLogin" } },
        { "UI/Layout/Glue/GlueUI.SC2Layout", { "GlueUI" } },
        { "UI/Layout/Glue/CampaignSelectionPanel.SC2Layout", { "CampaignFloatingContainerTemplate", "CampaignSelectionPanel" } },
        { "UI/Layout/Glue/ScreenSingle.SC2Layout", { "ScreenSingle" } },
        { "UI/Layout/Glue/OfflineGameListPanel.SC2Layout",
          { "GamesListScrollBarTemplate", "OfflineGameTileListItemTemplate", "OfflineGameListPanelTemplate" } },
        { "UI/Layout/Glue/ScreenCustom.SC2Layout", { "ScreenCustom" } },
        { "UI/Layout/Glue/ScreenReplay.SC2Layout", { "ScreenReplay" } },
        { "UI/Layout/Glue/ScreenNavigationSC2.SC2Layout",
          { "ScreenNavigationButtonTemplate", "ScreenNavigationButtonVersionedTemplate", "ScreenNavigationSC2" } },
        { "UI/Layout/Glue/MenuPanel.SC2Layout", { "MenuButtonTemplate", "MenuPanelButtonTemplate", "MenuPanelTemplate" } },
        { "UI/Layout/Glue/ScreenForegroundSC2.SC2Layout", { "ScreenForegroundSC2" } },
    };
    static cstring_t const roots[] = {
        "BackgroundCutsceneTemplate", "OfflineLogin", "GlueUI", "ScreenSingle", "ScreenCustom", "ScreenReplay",
        "ScreenNavigationSC2", "ScreenForegroundSC2", "ConfirmationDialogTemplate", NULL
    };
    static cstring_t const strings[] = {
        "@UI/ExitDialogTitle", "@UI/ExitDialogMessage", "@UI/ExitDialog_Yes_Control", "@UI/ExitDialog_No_Control",
        "@UI/Options", "@UI/EnableSound", "@UI/On", "@UI/Off", "@UI/Close",
    };
    rect_t canvas = mi.GetRenderer()->GetUISceneRect();
    sc2_layout_import.aspect_state = canvas.w < 1.5f * canvas.h ? "4x3" : "16x9";
    sc2_layout_import.active_texture_layer = 0;
    sc2_layout_import.IncludeFrame = SC2_RetailInclude;
    SC2_LayoutInit();
    FOR_LOOP(i, sizeof(files) / sizeof(*files))
        if (!SC2_LayoutParseSelected(files[i].path, files[i].names)) return false;
    FOR_LOOP(i, sizeof(strings) / sizeof(*strings)) SC2_CatalogRequest(strings[i], false);
    FOR_LOOP(i, sizeof(retail_campaigns) / sizeof(*retail_campaigns)) SC2_CatalogRequest(retail_campaigns[i].title, false);
    if (!SC2_LayoutFlattenRoots(roots) || !SC2_MenuBindLayout(true)) return false;
    retail_menu.login = SC2_LayoutFindFrameByName("OfflineLogin");
    sc2BaseFrame_t *subtitle = SC2_LayoutFindChildFrame(retail_menu.login, "ExpansionTitle");
    if (subtitle && subtitle->text) {
        size_t used = 0;
        for (cstring_t c = subtitle->text; *c && used + 2 < sizeof(retail_menu.subtitle); ++c) {
            if (used) retail_menu.subtitle[used++] = ' ';
            retail_menu.subtitle[used++] = (char)toupper((unsigned char)*c);
        }
        retail_menu.subtitle[used] = 0;
        SC2_SetFrameText(subtitle, retail_menu.subtitle);
    }
    retail_menu.guest_button = SC2_LayoutFindChildFrame(retail_menu.login, "GuestButton");
    retail_menu.login_options = SC2_LayoutFindChildFrame(retail_menu.login, "OptionsButton");
    retail_menu.login_quit = SC2_LayoutFindChildFrame(retail_menu.login, "QuitButton");
    retail_menu.nav = SC2_LayoutFindFrameByName("ScreenNavigationSC2");
    retail_menu.foreground = SC2_LayoutFindFrameByName("ScreenForegroundSC2");
    retail_menu.campaign = SC2_LayoutFindFrameByName("ScreenSingle");
    retail_menu.custom = SC2_LayoutFindFrameByName("ScreenCustom");
    retail_menu.replay = SC2_LayoutFindFrameByName("ScreenReplay");
    SC2_SetFrameHidden(SC2_LayoutFindChildFrame(retail_menu.custom, "OfflineTabControl"), false);
    SC2_SetFrameHidden(SC2_LayoutFindFrameByName("ListEmptyLabel"), false);
    FOR_LOOP(i, sizeof(retail_campaigns) / sizeof(*retail_campaigns)) {
        sc2BaseFrame_t *panel = SC2_LayoutFindFrameByName(retail_campaigns[i].container);
        sc2BaseFrame_t *title = SC2_LayoutFindChildFrame(panel, "Title");
        if (title) SC2_SetFrameText(title, SC2_CatalogValue(retail_campaigns[i].title, false));
    }
    sc2BaseFrame_t *nav = SC2_LayoutFindFrameByName("NavigationContainer");
    FOR_LOOP(i, sizeof(retail_tabs) / sizeof(*retail_tabs)) {
        retail_menu.tabs[i] = SC2_LayoutFindChildFrame(nav, retail_tabs[i]);
        if (!retail_menu.tabs[i]) return false;
    }
    retail_menu.menu = SC2_LayoutFindFrameByName("MenuButton");
    retail_menu.clock = SC2_LayoutFindChildFrame(SC2_LayoutFindFrameByName("GlueClock"), "Label");
    retail_menu.panel = SC2_LayoutFindFrameByName("MenuPanel");
    retail_menu.options = SC2_LayoutFindChildFrame(retail_menu.panel, "OptionsButton");
    retail_menu.quit = SC2_LayoutFindChildFrame(retail_menu.panel, "QuitButton");
    retail_menu.close = SC2_LayoutFindChildFrame(retail_menu.panel, "CloseButton");
    retail_menu.dialog = SC2_LayoutFindFrameByName("ConfirmationDialogTemplate");
    retail_menu.title = SC2_LayoutFindChildFrame(retail_menu.dialog, "TitleLabel");
    retail_menu.message = SC2_LayoutFindChildFrame(retail_menu.dialog, "MessageLabel");
    retail_menu.yes = SC2_LayoutFindChildFrame(retail_menu.dialog, "Button");
    retail_menu.no = SC2_LayoutFindChildFrame(retail_menu.dialog, "SecondButton");
    return retail_menu.guest_button && retail_menu.login_options && retail_menu.login_quit &&
           retail_menu.menu && retail_menu.options && retail_menu.quit && retail_menu.close &&
           retail_menu.title && retail_menu.message && retail_menu.yes && retail_menu.no;
}

static void SC2_RetailInit(void) {
    static cstring_t const unavailable[] = { "HelpButton", "TutorialButton", "CreditsButton", "LoginButton", "LogoutButton" };
    FOR_LOOP(i, sizeof(unavailable) / sizeof(*unavailable)) {
        sc2BaseFrame_t *f = SC2_LayoutFindChildFrame(retail_menu.panel, unavailable[i]);
        if (f) f->ui_flags |= SC2_UIFLAG_DISABLED;
    }
    sc2BaseFrame_t *watch = SC2_LayoutFindChildFrame(retail_menu.replay, "AcceptButton");
    sc2BaseFrame_t *lobby = SC2_LayoutFindChildFrame(retail_menu.replay, "CreateLobbyButton");
    if (watch) watch->ui_flags |= SC2_UIFLAG_DISABLED;
    if (lobby) lobby->ui_flags |= SC2_UIFLAG_DISABLED;
    retail_menu.tabs[2]->ui_flags |= SC2_UIFLAG_DISABLED;
    retail_menu.tabs[3]->ui_flags |= SC2_UIFLAG_DISABLED;
    retail_menu.tabs[5]->ui_flags |= SC2_UIFLAG_DISABLED;
}

static void SC2_RetailShutdown(void) {
    SC2_RetailCustomShutdown();
    memset(&retail_menu, 0, sizeof(retail_menu));
}

static void SC2_RetailClick(sc2BaseFrame_t *f, float x, float y, int button, bool down) {
    if (f == retail_menu.guest_button) {
        retail_menu.guest = true;
        SC2_RetailShow(SC2_MENU_MAIN);
    } else if (f == retail_menu.menu) SC2_RetailShow(SC2_MENU_SYSTEM);
    else if (f == retail_menu.quit || f == retail_menu.login_quit) SC2_RetailShow(SC2_MENU_QUIT);
    else if (f == retail_menu.options || f == retail_menu.login_options) SC2_RetailShow(SC2_MENU_OPTIONS);
    else if (f == retail_menu.no) SC2_RetailShow(SC2_MENU_MAIN);
    else if (f == retail_menu.yes) {
        if (retail_menu.page == SC2_MENU_QUIT) SC2_QueueCommand("quit");
        else {
            mi.Cvar_Set("s_sound", atoi(mi.Cvar_String("s_sound", "1")) ? "0" : "1");
            SC2_RetailShow(SC2_MENU_OPTIONS);
        }
    } else {
        FOR_LOOP(i, sizeof(retail_tabs) / sizeof(*retail_tabs))
            if (retail_menu.tabs[i] == f) retail_menu.tab = i;
        SC2_RetailShow(SC2_MENU_MAIN);
    }
}

static void SC2_RetailAction(sc2BaseFrame_t *f) {
    if (f->ui_flags & SC2_UIFLAG_DISABLED) return;
    f->on_event = SC2_RetailClick;
    retail_menu.actions[retail_menu.count++] = f;
}

void SC2_RetailShow(sc2MenuPage_t page) {
    SC2_MenuFocus(NULL);
    FOR_LOOP(i, retail_menu.count) retail_menu.actions[i]->on_event = NULL;
    retail_menu.count = 0;
    retail_menu.page = page;
    bool dialog = page == SC2_MENU_OPTIONS || page == SC2_MENU_QUIT;
    if (page == SC2_MENU_CUSTOM || page == SC2_MENU_CAMPAIGN || page == SC2_MENU_SYSTEM) retail_menu.guest = true;
    SC2_SetFrameHidden(retail_menu.login, retail_menu.guest);
    SC2_SetFrameHidden(retail_menu.nav, !retail_menu.guest);
    SC2_SetFrameHidden(retail_menu.foreground, !retail_menu.guest);
    SC2_SetFrameHidden(retail_menu.panel, page != SC2_MENU_SYSTEM);
    SC2_SetFrameHidden(retail_menu.dialog, !dialog);
    if (page == SC2_MENU_CAMPAIGN) retail_menu.tab = 1;
    if (page == SC2_MENU_CUSTOM) retail_menu.tab = 4;
    SC2_SetFrameHidden(retail_menu.campaign, retail_menu.tab != 1);
    SC2_SetFrameHidden(retail_menu.custom, retail_menu.tab != 4);
    SC2_SetFrameHidden(retail_menu.replay, retail_menu.tab != 6);
    SC2_RetailCustomShow(retail_menu.tab == 4 && !dialog && page != SC2_MENU_SYSTEM);
    if (page == SC2_MENU_SYSTEM) {
        SC2_RetailAction(retail_menu.options);
        SC2_RetailAction(retail_menu.quit);
        SC2_RetailAction(retail_menu.close);
    } else if (dialog) {
        bool quit = page == SC2_MENU_QUIT;
        cstring_t toggle = atoi(mi.Cvar_String("s_sound", "1")) ? "@UI/On" : "@UI/Off";
        SC2_SetFrameText(retail_menu.title, SC2_CatalogValue(quit ? "@UI/ExitDialogTitle" : "@UI/Options", false));
        SC2_SetFrameText(retail_menu.message, SC2_CatalogValue(quit ? "@UI/ExitDialogMessage" : "@UI/EnableSound", false));
        SC2_SetFrameText(retail_menu.yes, SC2_CatalogValue(quit ? "@UI/ExitDialog_Yes_Control" : toggle, false));
        SC2_SetFrameText(retail_menu.no, SC2_CatalogValue(quit ? "@UI/ExitDialog_No_Control" : "@UI/Close", false));
        SC2_RetailAction(retail_menu.no);
        SC2_RetailAction(retail_menu.yes);
    } else if (!retail_menu.guest) {
        SC2_RetailAction(retail_menu.guest_button);
        SC2_RetailAction(retail_menu.login_options);
        SC2_RetailAction(retail_menu.login_quit);
    } else {
        FOR_LOOP(i, sizeof(retail_tabs) / sizeof(*retail_tabs)) {
            sc2BaseFrame_t *f = retail_menu.tabs[i];
            if (i == retail_menu.tab) f->ui_flags |= SC2_UIFLAG_CHECKED;
            else f->ui_flags &= ~SC2_UIFLAG_CHECKED;
            SC2_RetailAction(f);
        }
        SC2_RetailAction(retail_menu.menu);
        SC2_MenuFocus(retail_menu.tabs[retail_menu.tab]);
        return;
    }
    SC2_MenuFocus(retail_menu.actions[0]);
}

void SC2_RetailShowReplays(void) {
    retail_menu.guest = true;
    retail_menu.tab = 6;
    SC2_RetailShow(SC2_MENU_MAIN);
}

static void SC2_RetailDraw(void) {
    time_t now = time(NULL);
    if (retail_menu.guest && retail_menu.clock && now / 60 != retail_menu.minute) {
        retail_menu.minute = now / 60;
        struct tm *local = localtime(&now);
        if (local) strftime(retail_menu.time, sizeof(retail_menu.time), "%H:%M", local);
        SC2_SetFrameText(retail_menu.clock, retail_menu.time);
    }
    SC2_DrawFrames();
}

static bool SC2_RetailScroll(float x, float y, int delta) {
    return SC2_RetailCustomScroll(delta);
}

static void SC2_RetailKey(int key, bool down) {
    if (!down || SC2_RetailCustomKey(key)) return;
    if (key == K_ESCAPE) {
        if (retail_menu.page == SC2_MENU_SYSTEM || retail_menu.page == SC2_MENU_OPTIONS || retail_menu.page == SC2_MENU_QUIT)
            SC2_RetailShow(SC2_MENU_MAIN);
        else SC2_RetailShow(retail_menu.guest ? SC2_MENU_SYSTEM : SC2_MENU_QUIT);
    } else if (key == K_ENTER || key == K_SPACE) SC2_MenuActivate(SC2_MenuFocused());
    else if (key >= '1' && key <= '7') SC2_MenuActivate(retail_menu.tabs[key - '1']);
    else if (key == K_TAB || key == K_LEFTARROW || key == K_UPARROW || key == K_RIGHTARROW || key == K_DOWNARROW) {
        unsigned n = retail_menu.count;
        unsigned step = key == K_LEFTARROW || key == K_UPARROW ? n - 1 : 1;
        FOR_LOOP(i, n) {
            if (retail_menu.actions[i] != SC2_MenuFocused()) continue;
            SC2_MenuFocus(retail_menu.actions[(i + step) % n]);
            break;
        }
    }
}

sc2Screen_t sc2RetailScreen = {
    .name = "ScreenLoginUnified", .load = SC2_RetailLoad, .init = SC2_RetailInit,
    .shutdown = SC2_RetailShutdown, .draw = SC2_RetailDraw, .key_event = SC2_RetailKey, .scroll = SC2_RetailScroll,
};
