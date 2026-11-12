/*
 * screens/main_menu.c — SC2 main menu screen controller.
 *
 * Loads the GlueMainMenu.SC2Layout frame tree and wires button click
 * commands for Campaign, Custom Game, Options, and Quit.
 */

#include "../menu_local.h"
#include "../menu_screen.h"

static sc2BaseFrame_t *menu_root;
static sc2BaseFrame_t *btn_campaign;
static sc2BaseFrame_t *btn_custom;
static sc2BaseFrame_t *btn_options;
static sc2BaseFrame_t *btn_quit;

static bool SC2_MainMenu_Load(void) {
    if (!SC2_MenuBuildLayout()) return true;
    menu_root = SC2_MenuFindFrame("GlueMainMenu");
    return menu_root == NULL;
}

static void SC2_MainMenu_Init(void) {
    if (!menu_root) return;

    btn_campaign = SC2_MenuFindChild(menu_root, "CampaignButton");
    btn_custom   = SC2_MenuFindChild(menu_root, "CustomButton");
    btn_options  = SC2_MenuFindChild(menu_root, "OptionsButton");
    btn_quit     = SC2_MenuFindChild(menu_root, "QuitButton");

    /* Fall back to alternate names from some SC2 layout versions. */
    if (!btn_campaign) btn_campaign = SC2_MenuFindChild(menu_root, "PlayButton");
    if (!btn_custom)   btn_custom   = SC2_MenuFindChild(menu_root, "MultiplayerButton");

    SC2_SetFrameOnClick(btn_campaign, "menu_campaign");
    SC2_SetFrameOnClick(btn_custom,   "menu_custom");
    SC2_SetFrameOnClick(btn_options,  "menu_options");
    SC2_SetFrameOnClick(btn_quit,     "menu_quit");

    mi.Printf("SC2_MainMenu_Init: root=%p buttons=%p/%p/%p/%p\n",
              (void *)menu_root, (void *)btn_campaign, (void *)btn_custom,
              (void *)btn_options, (void *)btn_quit);
}

static void SC2_MainMenu_Shutdown(void) {
    menu_root = NULL;
    btn_campaign = btn_custom = btn_options = btn_quit = NULL;
}

static void SC2_MainMenu_Refresh(int msec) {
    (void)msec;
}

static void SC2_MainMenu_Draw(void) {
    if (menu_root) SC2_DrawFrames(menu_root);
}

static void SC2_MainMenu_KeyEvent(int key, bool down) {
    (void)key;
    (void)down;
}

void SC2_ShowMainMenu(void) {
    /* Nothing extra needed — the screen controller handles setup. */
}

void SC2_MainMenuShowQuit(void) {
    SC2_QueueCommand("quit");
}

sc2Screen_t sc2MainMenuScreen = {
    .name      = "main",
    .load      = SC2_MainMenu_Load,
    .init      = SC2_MainMenu_Init,
    .shutdown  = SC2_MainMenu_Shutdown,
    .refresh   = SC2_MainMenu_Refresh,
    .draw      = SC2_MainMenu_Draw,
    .key_event = SC2_MainMenu_KeyEvent,
};
