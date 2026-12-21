#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stdarg.h>

#include "test.h"

/* The focused menu harness links common.c without the engine frame loop. */
void Com_ServerWorkerShutdown(void) {}
#include "common/ui_canvas.h"
#include "common/common.h"
#include "../menu/menu_local.h"
#include "../renderer/mdx/r_mdx.h"
#include "../menu/menu_dialog.h"
#include "../menu/menu_screen.h"
#include "../common/minimap_render.h"
#include "../common/campaign_progress.h"
#include "../common/difficulty.h"
#include "../../../common/mpq.h"
#include "../../../common/video_modes.h"

static char const *captured_image_path;
static char const *captured_model_path;
static char captured_command[8192];
static char captured_movie_path[MAX_PATHLEN];
static char captured_cvar_name[64];
static char captured_cvar_value[64];
static char captured_printf[512];
static uint32_t captured_draw_calls;
static uint32_t captured_dim_draws;
static uint32_t captured_dim_draw_index;
static uint32_t captured_text_draws;
static uint32_t captured_stand_sprites;
static uint32_t captured_realm_panel_sprites;
static uint32_t captured_sprite_calls;
static viewDef_t captured_glue_view;
static uint32_t captured_glue_views;
static PATHSTR captured_entity_anim;
static float captured_sprite_x[2];
static PATHSTR captured_sprite_anim[2];
static size2_t test_window_size = { 1000, 750 };
static UICANVASPOLICY test_canvas_policy = UI_CANVAS_STRETCH;
static uint32_t captured_birth_sprites;
static uint32_t captured_death_sprites;
static uint32_t captured_glue_changes;
static uintptr_t fake_texture_id;
static texture_t *hover_texture;
static uint32_t captured_hover_draws;
static rect_t captured_text_rects[8], popup_row_rect;
static drawBackdrop_t captured_backdrop;
static cstring_t popup_row_text;
static vec2_t fake_text_size;
static handle_t test_mpq_archive;
static bool hide_expansion_campaign_file;
static bool test_fs_expansion;
static bool test_war3x_archive_mounted;
static char test_saved_game_deleted[256];
static char test_saved_game_loaded[256];
static uint32_t test_saved_game_load_count;
static uint32_t test_campaign_strings_read_count;
static char registered_map_sources[2][4][128];
static uint32_t registered_map_source_count;
static bool test_skip_menu_transitions;
static bool test_background_birth_available = true;
static int test_vid_native = -1;
static cstring_t test_campaign_visibility;
static PATHSTR test_campaign_progress_path_buffer;
static cstring_t test_campaign_progress_path(void) {
    if (!test_campaign_progress_path_buffer[0])
        snprintf(test_campaign_progress_path_buffer, sizeof(test_campaign_progress_path_buffer), "%s",
                 Test_TempPath("campaign-progress-menu-test.orcp"));
    return test_campaign_progress_path_buffer;
}
#define test_campaign_progress_path test_campaign_progress_path()
static vec2_t test_mouse_pos;
static cstring_t test_map = "";
static uint32_t map_reads, texture_releases;
static char forwarded_command[1024];

static void test_glue_setup(void);
static void test_register_archive_map_source(cstring_t archive, cstring_t manifest,
                                             cstring_t virtual_prefix, cstring_t archive_prefix);
static int test_installer_fs_read(cstring_t file_name, void **buf);
static void test_capture_map_archive_source(cstring_t archive, cstring_t manifest,
                                            cstring_t virtual_prefix, cstring_t archive_prefix);
static void test_glue_tick(uint32_t msec);

static void test_play_music(cstring_t playlist) { (void)playlist; }
static void test_stop_music(void) {}

/* Host boundaries only: tests link the real command buffer, tokenizer, registration, and cvars. */
void Key_Init(void) {}
void Key_WriteBindings(FILE *file) { (void)file; }
void Cmd_ForwardToServer(cstring_t text) { snprintf(forwarded_command, sizeof(forwarded_command), "%s", text); }
void CL_SetGameplayBindings(void) {}
void CL_ControlGroupsLoad(cstring_t name) { (void)name; }
void CL_Connect(cstring_t host, unsigned short port) { (void)host; (void)port; }
void CL_BeginLoadingMap(cstring_t map) { (void)map; Cbuf_AddText("menu_ingame\n"); }
void CL_Shutdown(void) {}
void SV_Map(cstring_t path) { (void)path; }
bool SV_GetSaveMap(cstring_t name, string_t map, uint32_t size) { (void)name; (void)map; (void)size; return false; }
bool SV_LoadGame(cstring_t name, cstring_t map) { (void)name; (void)map; return false; }
void SV_Shutdown(void) {}
void Sys_Quit(void) {}
void PF_Sleep(uint32_t msec) { (void)msec; }

static void test_command_imports(void) {
    static bool ready;
    if (!ready) { Cbuf_Init(); Cvar_Init(); ready = true; }
    mi.Cmd_AddCommand = Cmd_AddCommand;
    mi.Cmd_Argc = Cmd_Argc;
    mi.Cmd_Argv = Cmd_Argv;
    mi.Cmd_ArgsFrom = Cmd_ArgsFrom;
    mi.PlayMusic = test_play_music;
    mi.StopMusic = test_stop_music;
    mi.FS_RegisterArchiveMapSource = test_register_archive_map_source;
}

static int fake_image_index(cstring_t name) {
    captured_model_path = name;
    return (name && *name) ? 456 : 0;
}

static void parse_fdf(char const *name, char const *src) {
    char *buf = strdup(src);
    T_NOT_NULL(buf);
    if (!buf) {
        return;
    }
    UI_ParseFDF_Buffer(name, buf);
    free(buf);
}

static int require_not_null(void const *ptr) {
    T_NOT_NULL(ptr);
    return ptr != NULL;
}

TEST(menu_fdf, retail_score_screen_layer_styles_are_parsed_without_skipping_children) {
    char text[] =
        "Frame \"FRAME\" \"ScoreScreenLayerStyleFixture\" { "
        "Frame \"MODEL\" \"ScoreScreenFixtureModel\" { "
        "LayerStyle \"NOSHADING\", "
        "Frame \"FRAME\" \"ScoreScreenFixtureChild\" { "
        "LayerStyle \"NOSHADING|IGNORETRACKEVENTS\", "
        "}, }, "
        "Frame \"FRAME\" \"ScoreScreenFixtureViewport\" { "
        "LayerStyle \"SETSVIEWPORT\", "
        "}, }";
    frameDef_t *root, *model, *child, *viewport;
    T_ASSERT(UI_ParseFDF_Buffer("score_layers.fdf", text));
    root = UI_FindFrame("ScoreScreenLayerStyleFixture");
    T_NOT_NULL(root);
    if (!root) return;
    model = UI_FindChildFrame(root, "ScoreScreenFixtureModel");
    child = model ? UI_FindChildFrame(model, "ScoreScreenFixtureChild") : NULL;
    viewport = UI_FindChildFrame(root, "ScoreScreenFixtureViewport");
    T_NOT_NULL(model);
    T_NOT_NULL(child);
    T_NOT_NULL(viewport);
    if (!model || !child || !viewport) return;
    T_ASSERT(model->LayerStyle & FDF_LAYERSTYLE_NOSHADING);
    T_ASSERT(child->LayerStyle & FDF_LAYERSTYLE_IGNORETRACKEVENTS);
    T_ASSERT(child->ui_flags & UIFLAG_PASSTHROUGH);
    T_ASSERT(viewport->LayerStyle & FDF_LAYERSTYLE_SETSVIEWPORT);
}

TEST(menu_fdf, minimap_content_rect_preserves_rectangular_map_aspect) {
    rect_t frame = { 10.0f, 20.0f, 100.0f, 100.0f };
    vec2_t wide = { 200.0f, 100.0f };
    vec2_t tall = { 100.0f, 200.0f };
    vec2_t invalid = { 0.0f, 100.0f };
    rect_t content;

    content = WC3_MinimapContentRect(&frame, &wide);
    T_FEQ(content.x, 10.0f, 0.001f);
    T_FEQ(content.y, 45.0f, 0.001f);
    T_FEQ(content.w, 100.0f, 0.001f);
    T_FEQ(content.h, 50.0f, 0.001f);

    content = WC3_MinimapContentRect(&frame, &tall);
    T_FEQ(content.x, 35.0f, 0.001f);
    T_FEQ(content.y, 20.0f, 0.001f);
    T_FEQ(content.w, 50.0f, 0.001f);
    T_FEQ(content.h, 100.0f, 0.001f);

    content = WC3_MinimapContentRect(&frame, &invalid);
    T_FEQ(content.x, frame.x, 0.001f);
    T_FEQ(content.y, frame.y, 0.001f);
    T_FEQ(content.w, frame.w, 0.001f);
    T_FEQ(content.h, frame.h, 0.001f);
}

static int test_fs_read_file(cstring_t file_name, void **buf) {
    handle_t file;
    uint32_t size;
    uint32_t read;
    void *data;

    if (!buf) {
        return -1;
    }
    *buf = NULL;
    if (strstr(file_name, ".w3m")) map_reads++;

    if (!test_mpq_archive &&
        !SFileOpenArchive("build/tests/tests.mpq", 0, 0, &test_mpq_archive)) {
        return -1;
    }

    if (hide_expansion_campaign_file &&
        file_name &&
        !strcasecmp(file_name, "UI\\CampaignStrings_exp.txt")) {
        return -1;
    }

    if (!SFileOpenFileEx(test_mpq_archive, file_name, SFILE_OPEN_FROM_MPQ, &file)) {
        return -1;
    }

    size = SFileGetFileSize(file, NULL);
    data = malloc((size_t)size + 1);
    if (!data) {
        SFileCloseFile(file);
        return -1;
    }
    if (!SFileReadFile(file, data, size, &read, NULL) || read != size) {
        free(data);
        SFileCloseFile(file);
        return -1;
    }
    SFileCloseFile(file);
    ((char *)data)[size] = '\0';
    *buf = data;
    return (int)size;
}

static int test_installer_fs_read(cstring_t file_name, void **buf) {
    static char const installer[] = "String Build = \"Files201\";\r\n";
    if (file_name && !strcasecmp(file_name, "SetupDat\\inst_files.ins")) {
        *buf = malloc(sizeof(installer));
        if (!*buf) return -1;
        memcpy(*buf, installer, sizeof(installer));
        return (int)(sizeof(installer) - 1);
    }
    return test_fs_read_file(file_name, buf);
}

static void test_capture_map_archive_source(cstring_t archive, cstring_t manifest,
                                            cstring_t virtual_prefix, cstring_t archive_prefix) {
    if (registered_map_source_count >= 2) return;
    char (*source)[128] = registered_map_sources[registered_map_source_count++];
    snprintf(source[0], sizeof(registered_map_sources[0][0]), "%s", archive);
    snprintf(source[1], sizeof(registered_map_sources[0][1]), "%s", manifest);
    snprintf(source[2], sizeof(registered_map_sources[0][2]), "%s", virtual_prefix);
    snprintf(source[3], sizeof(registered_map_sources[0][3]), "%s", archive_prefix);
}

static int test_campaign_strings_fs_read(cstring_t file_name, void **buf) {
    if (file_name && (!strcasecmp(file_name, "UI\\CampaignStrings.txt") ||
                      !strcasecmp(file_name, "UI\\CampaignStrings_exp.txt")))
        test_campaign_strings_read_count++;
    return test_fs_read_file(file_name, buf);
}

static int test_missing_fs_read(cstring_t file_name, void **buf) {
    (void)file_name;
    if (buf) *buf = NULL;
    return -1;
}

static bool test_fs_is_archive_mounted(cstring_t archive_name) {
    return test_war3x_archive_mounted && archive_name && !strcasecmp(archive_name, "War3x.mpq");
}

static void test_fs_free_file(void *buf) {
    free(buf);
}

static int test_image_index(cstring_t name) {
    return (name && *name) ? 123 : 0;
}

/* Commented out — currently unused by any test stub. */
/* static int test_model_index(cstring_t name) {
    return (name && *name) ? 456 : 0;
} */

static texture_t *test_load_texture(cstring_t name) {
    texture_t *texture = (texture_t *)(uintptr_t)(++fake_texture_id);

    captured_image_path = name;
    if (name && strstr(name, "Hover.blp")) {
        hover_texture = texture;
    }
    return texture;
}

static model_t *test_load_model(cstring_t name) {
    captured_model_path = name;
    return (model_t *)1;
}

static font_t *test_load_font(cstring_t name, uint32_t size) {
    (void)name;
    (void)size;
    return (font_t *)1;
}

static vec2_t test_get_text_size(drawText_t const *draw_text) {
    (void)draw_text;
    return fake_text_size;
}

/* Commented out — currently unused by any test stub. */
/* static VECTOR2 test_ui_get_mouse_fdf(void) {
    return test_mouse_pos;
} */

static void test_draw_text(drawText_t const *draw_text) {
    if (draw_text && popup_row_text == draw_text->text) popup_row_rect = draw_text->rect;
    if (captured_text_draws < sizeof(captured_text_rects) / sizeof(captured_text_rects[0]) &&
        draw_text) {
        captured_text_rects[captured_text_draws] = draw_text->rect;
    }
    captured_text_draws++;
}

static void test_draw_image_ex(drawImage_t const *draw_image) {
    captured_draw_calls++;
    if (draw_image && draw_image->texture == hover_texture) {
        captured_hover_draws++;
    }
    if (draw_image &&
        draw_image->color.r == 255 &&
        draw_image->color.g == 255 &&
        draw_image->color.b == 255 &&
        draw_image->color.a == 128) {
        captured_dim_draws++;
        captured_dim_draw_index = captured_draw_calls;
    }
}

static void test_draw_sprite(drawSprite_t const *sprite) {
    cstring_t anim = sprite->anim;
    float x = sprite->x;
    if (captured_sprite_calls < 2) {
        captured_sprite_x[captured_sprite_calls] = x;
        snprintf(captured_sprite_anim[captured_sprite_calls], sizeof(captured_sprite_anim[0]), "%s", anim ? anim : "");
    }
    captured_sprite_calls++;
    if (anim && !strcmp(anim, "Stand"))
        captured_stand_sprites++;
    if (anim && !strcmp(anim, "RealmSelection Stand"))
        captured_realm_panel_sprites++;
    if (anim && !strncmp(anim, "MainMenu Birth", strlen("MainMenu Birth")))
        captured_birth_sprites++;
    if (anim && !strncmp(anim, "MainMenu Death", strlen("MainMenu Death")))
        captured_death_sprites++;
}

static void test_glue_changed(void) { captured_glue_changes++; }

static void test_draw_backdrop(drawBackdrop_t const *draw_backdrop) {
    captured_backdrop = *draw_backdrop;
    captured_draw_calls++;
}

static size2_t test_get_window_size(void) {
    return test_window_size;
}

/* Stands in for the client canvas push: the renderer scene the glue anchors to follows window and policy. */
static rect_t test_get_scene_rect(void) { return UI_ResolveCanvas(test_window_size, test_canvas_policy).scene; }

static void test_release_texture(texture_t *texture) { (void)texture; texture_releases++; }
static void test_release_model(model_t *model) { (void)model; }
static bool test_entity_anim(model_t const *model, cstring_t anim, renderEntity_t *entity) {
    (void)model; (void)entity;
    snprintf(captured_entity_anim, sizeof(captured_entity_anim), "%s", anim ? anim : "");
    return true;
}
static bool test_animation_duration(model_t const *model, cstring_t anim, uint32_t *duration) {
    (void)model;
    if (anim && !strcmp(anim, "Birth") && !test_background_birth_available) return false;
    if (!anim || (strcmp(anim, "Birth") && strcmp(anim, "Stand")) || !duration) return false;
    *duration = 1000;
    return true;
}
static void test_render_frame(viewDef_t const *view) {
    captured_glue_view = *view;
    captured_glue_views++;
}
static refExport_t *test_get_renderer(void) {
    static refExport_t renderer = {
        .LoadTexture = test_load_texture,
        .ReleaseTexture = test_release_texture,
        .LoadModel = test_load_model,
        .ReleaseModel = test_release_model,
        .LoadFont = test_load_font,
        .GetWindowSize = test_get_window_size,
        .GetUISceneRect = test_get_scene_rect,
        .DrawImageEx = test_draw_image_ex,
        .DrawBackdrop = test_draw_backdrop,
        .DrawText = test_draw_text,
        .DrawSprite = test_draw_sprite,
        .SetEntityAnimFrame = test_entity_anim,
        .GetModelAnimationDuration = test_animation_duration,
        .RenderFrame = test_render_frame,
        .GetTextSize = test_get_text_size,
    };
    return &renderer;
}

static int test_font_index(cstring_t name, uint32_t size) {
    (void)name;
    (void)size;
    return 1;
}

static handle_t test_ui_mem_alloc(long size) {
    void *ptr = calloc(1u, (size_t)size);
    return ptr;
}

static void test_ui_mem_free(handle_t ptr) {
    free(ptr);
}

static void test_ui_printf(cstring_t fmt, ...) {
    va_list argptr;

    va_start(argptr, fmt);
    vsnprintf(captured_printf, sizeof(captured_printf), fmt ? fmt : "", argptr);
    va_end(argptr);
}

static void test_cmd_execute_text(cstring_t text) {
    if (text && !strcmp(text, "\n")) return;
    snprintf(captured_command, sizeof(captured_command), "%s", text ? text : "");
}

static bool test_play_movie(cstring_t path) {
    snprintf(captured_movie_path, sizeof(captured_movie_path), "%s", path ? path : "");
    return true;
}

static char test_connect_target[64];

static cstring_t test_cvar_string(cstring_t name, cstring_t fallback) {
    if (!strcmp(name, "map")) return test_map;
    if (!strcmp(name, "connect") && test_connect_target[0]) return test_connect_target;
    if (name && !strcmp(name, "ui_skip_transitions")) return test_skip_menu_transitions ? "1" : "0";
    if (name && !strcmp(name, "fs_expansion")) {
        return test_fs_expansion ? "1" : "0";
    }
    if (name && !strcmp(name, "game_port")) {
        return "27910";
    }
    if (name && !strcmp(name, "vid_native") && test_vid_native >= 0) {
        return test_vid_native ? "1" : "0";
    }
    if (name && !strcmp(name, "wc3_campaign_visibility") && test_campaign_visibility) {
        return test_campaign_visibility;
    }
    return fallback;
}

static char captured_registered_cvar_name[64];
static char captured_registered_cvar_default[16];
static uint32_t captured_registered_cvar_flags;

static void test_cvar_register(cstring_t name, cstring_t value, uint32_t flags) {
    snprintf(captured_registered_cvar_name, sizeof(captured_registered_cvar_name), "%s", name);
    snprintf(captured_registered_cvar_default, sizeof(captured_registered_cvar_default), "%s", value);
    captured_registered_cvar_flags = flags;
    Cvar_Get(name, value, flags);
}

static void test_cvar_set(cstring_t name, cstring_t value) {
    snprintf(captured_cvar_name, sizeof(captured_cvar_name), "%s", name ? name : "");
    snprintf(captured_cvar_value, sizeof(captured_cvar_value), "%s", value ? value : "");
    if (name && !strcmp(name, "fs_expansion")) test_fs_expansion = value && atoi(value) != 0;
    if (name && !strcmp(name, "connect")) snprintf(test_connect_target, sizeof(test_connect_target), "%s", value ? value : "");
}

static uint32_t test_list_saved_games(string_t out, uint32_t out_size) {
    static cstring_t const names[] = { "quick", "chapter-01", "unsafe/name", "stale" };
    uint32_t used = 0, count = 0;
    if (!out || !out_size) return 0;
    out[0] = '\0';
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        size_t const len = strlen(names[i]) + 1;
        if (!strcmp(names[i], test_saved_game_deleted)) continue;
        if (len + used + 1 > out_size) break;
        memcpy(out + used, names[i], len);
        used += (uint32_t)len;
        count++;
    }
    if (used < out_size) out[used] = '\0';
    return count;
}

static bool test_get_saved_game_map(cstring_t name, string_t map, uint32_t map_size) {
    cstring_t path = NULL;
    if (!strcmp(name, "quick")) path = "Maps\\FrozenThrone\\Campaign\\Human01.w3m";
    else if (!strcmp(name, "chapter-01")) path = "Maps\\Campaign\\Human02.w3m";
    if (!path || !map || !map_size || strlen(path) >= map_size) return false;
    memcpy(map, path, strlen(path) + 1);
    return true;
}

static bool test_delete_saved_game(cstring_t name) {
    snprintf(test_saved_game_deleted, sizeof(test_saved_game_deleted), "%s", name);
    return true;
}

static void test_load_saved_game(cstring_t name) {
    snprintf(test_saved_game_loaded, sizeof(test_saved_game_loaded), "%s", name);
    test_saved_game_load_count++;
}

static void test_register_archive_map_source(cstring_t archive, cstring_t manifest,
                                             cstring_t virtual_prefix, cstring_t archive_prefix) {
    (void)archive; (void)manifest; (void)virtual_prefix; (void)archive_prefix;
}

TEST(menu_fdf, saved_game_map_selects_tft_archives_from_campaign_path) {
    menuImport_t saved = mi;
    bool saved_expansion = test_fs_expansion;

    mi.Cvar_Set = test_cvar_set;
    test_fs_expansion = false;
    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    T_ASSERT(SinglePlayerMenu_PrepareSavedGameMap("Maps\\FrozenThrone\\Campaign\\Human01.w3m"));
    T_ASSERT(test_fs_expansion);
    T_STREQ(captured_cvar_name, "fs_expansion");
    T_STREQ(captured_cvar_value, "1");

    test_fs_expansion = false;
    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    T_ASSERT(SinglePlayerMenu_PrepareSavedGameMap("maps/frozenthrone/campaign/human01.w3m"));
    T_ASSERT(test_fs_expansion);

    test_fs_expansion = false;
    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    T_ASSERT(!SinglePlayerMenu_PrepareSavedGameMap("Maps\\Campaign\\Human02.w3m"));
    T_ASSERT(!test_fs_expansion);
    T_STREQ(captured_cvar_name, "");

    test_fs_expansion = saved_expansion;
    mi = saved;
}

TEST(menu_fdf, saved_game_browser_filters_loads_and_deletes_through_menu_callbacks) {
    menuImport_t saved = mi;
    bool saved_expansion = test_fs_expansion;
    bool saved_skip_transitions = test_skip_menu_transitions;
    frameDef_t *panel, *list, *load_button;
    uiMapListState_t *state;

    test_glue_setup();
    test_saved_game_deleted[0] = test_saved_game_loaded[0] = '\0';
    test_saved_game_load_count = 0;
    test_fs_expansion = false;
    mi.ListSaves = test_list_saved_games;
    mi.GetSaveMap = test_get_saved_game_map;
    mi.DeleteSave = test_delete_saved_game;
    mi.LoadSavedGame = test_load_saved_game;
    mi.Cvar_Set = test_cvar_set;
    mi.Cvar_Register = test_cvar_register;
    M_Init();

    test_skip_menu_transitions = true;
    M_ShowSinglePlayerMenu();
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &singlePlayerMenuScreen);
    Cmd_ExecuteString("menu_single_player_saved_games");

    panel = UI_FindFrame("SavedGamesPanel");
    list = UI_FindFrame("SavedGamesList");
    T_NOT_NULL(panel);
    T_NOT_NULL(list);
    if (!panel || !list) {
        mi = saved;
        return;
    }
    T_ASSERT(!panel->hidden);
    T_ASSERT(UI_FindFrame("MainPanel") && UI_FindFrame("MainPanel")->hidden);
    load_button = UI_FindChildFrame(UI_FindFrame("SavedGamesLoad"), "LoadSavedButton");
    T_NOT_NULL(load_button);
    if (!load_button) {
        mi = saved;
        return;
    }
    T_STREQ(load_button->OnClick, "menu_single_player_save_load");
    state = list->MapListControl.State;
    T_NOT_NULL(state);
    if (!state) {
        mi = saved;
        return;
    }
    T_EQ(state->count, 2);
    T_STREQ(state->items[0].name, "Quick Save");
    T_STREQ(state->items[0].path, "quick");
    T_STREQ(state->items[1].path, "chapter-01");

    Cmd_ExecuteString("menu_single_player_save_select 1");
    Cmd_ExecuteString("menu_single_player_save_load");
    T_STREQ(test_saved_game_loaded, "chapter-01");
    T_ASSERT(!test_fs_expansion);
    Cmd_ExecuteString("menu_single_player_save_select 0");
    Cmd_ExecuteString("menu_single_player_save_load");
    T_STREQ(test_saved_game_loaded, "quick");
    T_ASSERT(test_fs_expansion);
    T_EQ(test_saved_game_load_count, 2);

    Cmd_ExecuteString("menu_single_player_save_select 1");
    Cmd_ExecuteString("menu_single_player_save_delete_confirm");
    T_ASSERT(UI_FindFrame("SavedGameDeleteModal") != NULL);
    Cmd_ExecuteString("menu_single_player_save_delete");
    T_STREQ(test_saved_game_deleted, "chapter-01");
    T_EQ(state->count, 1);
    T_STREQ(state->items[0].path, "quick");

    M_Shutdown();
    test_fs_expansion = saved_expansion;
    test_skip_menu_transitions = saved_skip_transitions;
    mi = saved;
}

static void test_user_path(cstring_t rel, string_t out, uint32_t out_size) {
    (void)rel;
    if (!out || !out_size) return;
    snprintf(out, out_size, "%s", test_campaign_progress_path);
}

static void load_ui_files(cstring_t const *file_names, size_t count) {
    menuImport_t saved = mi;

    UI_ClearTemplates();
    memset(&mi, 0, sizeof(mi));
    mi.FS_ReadFile = test_fs_read_file;
    mi.FS_FreeFile = test_fs_free_file;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;

    mi.ImageIndex = test_image_index;
    mi.FontIndex = test_font_index;
    mi.GetRenderer = test_get_renderer;
    mi.Printf = test_ui_printf;
    test_command_imports();
    for (size_t i = 0; i < count; i++) {
        UI_ParseFDF(file_names[i]);
    }
    mi = saved;
}

static void reset_ui_state(void) {
    UI_ClearTemplates();
    UI_ClearTextures();
    captured_image_path = NULL;
    captured_model_path = NULL;
    captured_command[0] = '\0';
    captured_printf[0] = '\0';
    captured_draw_calls = 0;
    captured_dim_draws = 0;
    captured_dim_draw_index = 0;
    captured_text_draws = 0;
    captured_stand_sprites = 0;
    captured_realm_panel_sprites = 0;
    captured_sprite_calls = 0;
    captured_glue_views = 0;
    captured_entity_anim[0] = '\0';
    memset(captured_sprite_x, 0, sizeof(captured_sprite_x));
    memset(captured_sprite_anim, 0, sizeof(captured_sprite_anim));
    captured_birth_sprites = 0;
    captured_death_sprites = 0;
    captured_glue_changes = 0;
    fake_texture_id = 0;
    texture_releases = map_reads = 0;
    test_map = "";
    test_skip_menu_transitions = false;
    test_background_birth_available = true;
    test_vid_native = -1;
    hover_texture = NULL;
    captured_hover_draws = 0;
    memset(captured_text_rects, 0, sizeof(captured_text_rects));
    fake_text_size = MAKE(vec2_t, 0.050f, 0.016f);
    test_mouse_pos = MAKE(vec2_t, 0, 0);
    UI_ClearEditFocus();
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.ImageIndex = fake_image_index;
    mi.FontIndex = test_font_index;
    mi.GetRenderer = test_get_renderer;
    mi.Printf = test_ui_printf;
    test_command_imports();

    M_SetActive(true);
}

TEST(menu_fdf, parse_single_frame_definition) {
    frameDef_t *root;

    reset_ui_state();
    parse_fdf("single.fdf",
              "Frame \"FRAME\" \"Root\" { Width 0.5, Height 0.25, }");

    root = UI_FindFrame("Root");
    if (!require_not_null(root)) return;
    T_EQ(root->Type, FT_FRAME);
    T_FEQ(root->Width, 0.5f, 0.01f);
    T_FEQ(root->Height, 0.25f, 0.01f);
    T_NULL(root->Parent);
}

TEST(menu_fdf, compact_pool_preserves_capacity_and_reports_exhaustion) {
    frameDef_t *last = NULL;
    reset_ui_state();
    FOR_LOOP(i, MAX_UI_CLASSES - 1) last = UI_Spawn(FT_FRAME, NULL);
    T_NOT_NULL(last); T_ASSERT(last == &frames[MAX_UI_CLASSES - 1]);
    T_NULL(UI_Spawn(FT_FRAME, NULL));
    T_ASSERT(sizeof(framePoint_t) <= sizeof(void *) + 8);
}

TEST(menu_fdf, failed_tree_clone_reclaims_partial_pool_allocations) {
    frameDef_t *root, *child, *last = NULL, *frame;
    uint32_t before = 0, after = 0;

    reset_ui_state();
    root = UI_Spawn(FT_FRAME, NULL);
    child = UI_Spawn(FT_TEXT, root);
    T_NOT_NULL(root); T_NOT_NULL(child);
    while ((frame = UI_Spawn(FT_FRAME, NULL))) last = frame;
    T_NOT_NULL(last);
    UI_FreeFrameTree(last);
    FOR_LOOP(i, MAX_UI_CLASSES) if (frames[i].inuse) ++before;

    T_NULL(UI_CloneFrameTree(root, NULL));
    FOR_LOOP(i, MAX_UI_CLASSES) if (frames[i].inuse) ++after;
    T_EQ(after, before);
    T_NOT_NULL(UI_Spawn(FT_FRAME, NULL));
    T_NULL(UI_Spawn(FT_FRAME, NULL));
    reset_ui_state();
}

TEST(menu_fdf, parse_nested_parent_child_relationship) {
    frameDef_t *root;
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("nested.fdf",
              "Frame \"FRAME\" \"Root\" { "
              "Frame \"TEXT\" \"Child\" { Text \"Hello\", }"
              " }");

    root = UI_FindFrame("Root");
    child = UI_FindFrame("Child");
    if (!require_not_null(root)) return;
    if (!require_not_null(child)) return;
    T_EQ(child->Type, FT_TEXT);
    T_ASSERT(child->Parent == root);
    T_STREQ(child->Text, "Hello");
}

TEST(menu_fdf, inherits_copies_compatible_type_fields) {
    frameDef_t *base;
    frameDef_t *derived;

    reset_ui_state();
    parse_fdf("inherits_ok.fdf",
              "Frame \"FRAME\" \"Base\" { Width 0.33, Height 0.44, }"
              "Frame \"FRAME\" \"Derived\" INHERITS \"Base\" { }"
    );

    base = UI_FindFrame("Base");
    derived = UI_FindFrame("Derived");

    if (!require_not_null(base)) return;
    if (!require_not_null(derived)) return;
    T_FEQ(derived->Width, base->Width, 0.01f);
    T_FEQ(derived->Height, base->Height, 0.01f);
    T_EQ(derived->Type, FT_FRAME);
}

TEST(menu_fdf, inherits_rejects_incompatible_type) {
    frameDef_t *base_text;
    frameDef_t *derived_frame;

    reset_ui_state();
    parse_fdf("inherits_bad.fdf",
              "Frame \"TEXT\" \"BaseText\" { Width 0.77, }"
              "Frame \"FRAME\" \"DerivedFrame\" INHERITS \"BaseText\" { Height 0.25, }"
    );

    base_text = UI_FindFrame("BaseText");
    derived_frame = UI_FindFrame("DerivedFrame");

    if (!require_not_null(base_text)) return;
    if (!require_not_null(derived_frame)) return;
    T_FEQ(base_text->Width, 0.77f, 0.01f);
    T_FEQ(derived_frame->Height, 0.25f, 0.01f);
    T_FEQ(derived_frame->Width, 0.0f, 0.01f);
}

TEST(menu_fdf, setpoint_top_left_sets_top_y_anchor) {
    frameDef_t *root;
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_tl.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint TOPLEFT, \"Root\", TOPLEFT, 0.01, -0.02,"
              " }"
              "}");

    root = UI_FindFrame("Root");
    child = UI_FindFrame("Child");
    if (!require_not_null(root)) return;
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MIN].used, 1);
    T_EQ(child->Points.x[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.x[FPP_MIN].offset, 0.01f, 0.01f);
    T_ASSERT(child->Points.x[FPP_MIN].relativeTo == root);

    T_EQ(child->Points.y[FPP_MIN].used, 1);
    T_EQ(child->Points.y[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.y[FPP_MIN].offset, -0.02f, 0.01f);
    T_ASSERT(child->Points.y[FPP_MIN].relativeTo == root);
}

TEST(menu_fdf, setallpoints_sets_min_and_max) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setall.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" { SetAllPoints, }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MIN].used, 1);
    T_EQ(child->Points.x[FPP_MAX].used, 1);
    T_EQ(child->Points.y[FPP_MIN].used, 1);
    T_EQ(child->Points.y[FPP_MAX].used, 1);
}

TEST(menu_fdf, anchor_translates_to_setpoint_state) {
    frameDef_t *frame;

    reset_ui_state();
    parse_fdf("anchor.fdf",
              "Frame \"FRAME\" \"Root\" { Anchor BOTTOMRIGHT, -0.03, 0.04, }");

    frame = UI_FindFrame("Root");
    if (!require_not_null(frame)) return;
    T_EQ(frame->Points.x[FPP_MAX].used, 1);
    T_EQ(frame->Points.y[FPP_MAX].used, 1);
    T_FEQ(frame->Points.x[FPP_MAX].offset, -0.03f, 0.01f);
    T_FEQ(frame->Points.y[FPP_MAX].offset, 0.04f, 0.01f);
}

TEST(menu_fdf, backdrop_flags_and_insets_are_parsed) {
    frameDef_t *frame;

    reset_ui_state();
    parse_fdf("backdrop_flags.fdf",
              "Frame \"BACKDROP\" \"BD\" {"
              " BackdropTileBackground,"
              " BackdropBlendAll,"
              " BackdropBackgroundInsets 0.1 0.2 0.3 0.4,"
              "}"
    );

    frame = UI_FindFrame("BD");
    if (!require_not_null(frame)) return;
    T_EQ(frame->Type, FT_BACKDROP);
    T_EQ(frame->Backdrop.TileBackground, 1);
    T_EQ(frame->Backdrop.BlendAll, 1);
    T_FEQ(frame->Backdrop.BackgroundInsets[0], 0.1f, 0.01f);
    T_FEQ(frame->Backdrop.BackgroundInsets[1], 0.2f, 0.01f);
    T_FEQ(frame->Backdrop.BackgroundInsets[2], 0.3f, 0.01f);
    T_FEQ(frame->Backdrop.BackgroundInsets[3], 0.4f, 0.01f);
}

/* WC3 FDF semantics: a backdrop without BackdropBlendAll ignores texture alpha; with it the renderer blends. */
TEST(menu_fdf, backdrop_blend_all_selects_renderer_opacity) {
    cstring_t const names[] = { "OpaqueBD", "BlendBD" };
    reset_ui_state();
    parse_fdf("backdrop_opacity.fdf",
              "Frame \"BACKDROP\" \"OpaqueBD\" { Width 0.1, Height 0.1, BackdropBackground \"EscMenuBackground\", }"
              "Frame \"BACKDROP\" \"BlendBD\" { Width 0.1, Height 0.1, BackdropBackground \"EscMenuBackground\", BackdropBlendAll, }");
    FOR_LOOP(i, 2) {
        frameDef_t *frame = UI_FindFrame(names[i]);
        if (!require_not_null(frame)) return;
        captured_backdrop = (drawBackdrop_t){0};
        captured_draw_calls = 0;
        UI_DrawFrame(frame);
        T_EQ(captured_draw_calls, 1);
        T_EQ(captured_backdrop.flags & DRAW_BG_OPAQUE, i ? 0 : DRAW_BG_OPAQUE);
    }
}

TEST(menu_fdf, vector_parser_accepts_f_suffixes) {
    frameDef_t *frame;

    reset_ui_state();
    parse_fdf("vector_f_suffix.fdf",
              "Frame \"TEXTBUTTON\" \"Button\" {"
              " ButtonPushedTextOffset -0.002f -0.003f,"
              "}");

    frame = UI_FindFrame("Button");
    if (!require_not_null(frame)) return;
    T_FEQ(frame->Button.PushedTextOffset.x, -0.002f, 0.01f);
    T_FEQ(frame->Button.PushedTextOffset.y, -0.003f, 0.01f);
}

TEST(menu_fdf, chat_display_tokens_map_to_text_area) {
    reset_ui_state();
    parse_fdf("chat_display.fdf", "Frame \"CHATDISPLAY\" \"Chat\" { ChatDisplayLineHeight 0.012, ChatDisplayBorderSize 0.034, }");
    frameDef_t *frame = UI_FindFrame("Chat");
    if (!require_not_null(frame)) return;
    T_FEQ(frame->TextArea.LineHeight, 0.012f, 0.01f);
    T_FEQ(frame->TextArea.Inset, 0.034f, 0.01f);
}

TEST(menu_fdf, comments_are_ignored_inside_frame_bodies) {
    frameDef_t *frame;

    reset_ui_state();
    parse_fdf("comments_in_body.fdf",
              "// leading file comment\n"
              "/* leading block comment */\n"
              "Frame \"BACKDROP\" \"CommentedFrame\" {\n"
              "    // Disabled source asset line from shipped FDF files\n"
              "    // Anchor TOPLEFT, 0.259375, -0.003125,\n"
              "    Anchor /* corner */ TOPLEFT, /* x */ 0.25, /* y */ -0.125,\n"
              "    Width 0.5, // inline value comment\n"
              "    Height /* block before value */ 0.25,\n"
              "}\n");

    frame = UI_FindFrame("CommentedFrame");
    if (!require_not_null(frame)) return;
    T_FEQ(frame->Points.x[FPP_MIN].offset, 0.25f, 0.01f);
    T_FEQ(frame->Points.y[FPP_MIN].offset, -0.125f, 0.01f);
    T_FEQ(frame->Width, 0.5f, 0.01f);
    T_FEQ(frame->Height, 0.25f, 0.01f);
}

TEST(menu_fdf, comments_are_ignored_between_setpoint_arguments) {
    frameDef_t *root;
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("comments_in_args.fdf",
              "Frame \"FRAME\" \"Root\" {\n"
              "    Width 0.8,\n"
              "    Frame \"FRAME\" \"Child\" {\n"
              "        SetPoint TOPLEFT /* after first arg */,\n"
              "                 // relative frame on the next line\n"
              "                 \"Root\",\n"
              "                 /* target point */ TOPLEFT,\n"
              "                 0.125 /* x before comma */,\n"
              "                 // y offset can be separated by a source comment\n"
              "                 -0.25,\n"
              "    }\n"
              "}\n");

    root = UI_FindFrame("Root");
    child = UI_FindFrame("Child");
    if (!require_not_null(root)) return;
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MIN].used, 1);
    T_EQ(child->Points.x[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.x[FPP_MIN].offset, 0.125f, 0.01f);
    T_ASSERT(child->Points.x[FPP_MIN].relativeTo == root);

    T_EQ(child->Points.y[FPP_MIN].used, 1);
    T_EQ(child->Points.y[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.y[FPP_MIN].offset, -0.25f, 0.01f);
    T_ASSERT(child->Points.y[FPP_MIN].relativeTo == root);
}

TEST(menu_fdf, comment_markers_inside_quoted_strings_are_preserved) {
    frameDef_t *text;
    frameDef_t *more_text;

    reset_ui_state();
    parse_fdf("quoted_comment_markers.fdf",
              "StringList {\n"
              "    QUOTED_TEXT \"literal // text and /* block marker */ text\",\n"
              "    MORE_TEXT \"more /* marker */ and // marker text\",\n"
              "}\n"
              "Frame \"TEXT\" \"QuotedText\" {\n"
              "    Text \"QUOTED_TEXT\", // real parser comment\n"
              "}\n"
              "Frame \"TEXT\" \"MoreText\" {\n"
              "    Text \"MORE_TEXT\", /* real block comment */\n"
              "}\n");

    text = UI_FindFrame("QuotedText");
    more_text = UI_FindFrame("MoreText");
    if (!require_not_null(text)) return;
    if (!require_not_null(more_text)) return;
    T_STREQ(text->Text, "literal // text and /* block marker */ text");
    T_STREQ(more_text->Text, "more /* marker */ and // marker text");
}

TEST(menu_fdf, global_stringlist_keys_resolve_and_clear_with_templates) {
    reset_ui_state();
    parse_fdf("global_strings.fdf",
              "StringList {\n"
              "    COLON_DAMAGE \"Damage:\"\n"
              "    COLON_FOOD_PROVIDED \"Food Provided:\"\n"
              "    COLON_STRENGTH \"Strength:\"\n"
              "    COLON_GOLD \"Gold:\"\n"
              "    INFOPANEL_LEVEL_CLASS \"Level %u %s\"\n"
              "    INVENTORY \"Inventory\"\n"
              "}\n");

    T_STREQ(UI_GetString("COLON_DAMAGE"), "Damage:");
    T_STREQ(UI_GetString("COLON_FOOD_PROVIDED"), "Food Provided:");
    T_STREQ(UI_GetString("COLON_STRENGTH"), "Strength:");
    T_STREQ(UI_GetString("COLON_GOLD"), "Gold:");
    T_STREQ(UI_GetString("INFOPANEL_LEVEL_CLASS"), "Level %u %s");
    T_STREQ(UI_GetString("INVENTORY"), "Inventory");

    UI_ClearTemplates();
    T_STREQ(UI_GetString("COLON_DAMAGE"), "COLON_DAMAGE");
}

TEST(menu_fdf, split_infopanel_stringlists_resolve_before_frame_parse) {
    frameDef_t *damage;
    frameDef_t *strength;

    reset_ui_state();
    parse_fdf("GlobalStrings.fdf",
              "StringList {\n"
              "    COLON_ARMOR \"Armor:\"\n"
              "}\n");
    parse_fdf("InfoPanelStrings.fdf",
              "StringList {\n"
              "    COLON_DAMAGE \"Damage:\"\n"
              "    COLON_STRENGTH \"Strength:\"\n"
              "}\n");
    parse_fdf("SimpleInfoPanel.fdf",
              "String \"DamageLabel\" { Text \"COLON_DAMAGE\", }\n"
              "String \"StrengthLabel\" { Text \"COLON_STRENGTH\", }\n");

    damage = UI_FindFrame("DamageLabel");
    strength = UI_FindFrame("StrengthLabel");
    if (!require_not_null(damage)) return;
    if (!require_not_null(strength)) return;

    T_STREQ(UI_GetString("COLON_ARMOR"), "Armor:");
    T_STREQ(UI_GetString("COLON_DAMAGE"), "Damage:");
    T_STREQ(damage->Text, "Damage:");
    T_STREQ(strength->Text, "Strength:");
}

TEST(menu_fdf, shipped_style_disabled_properties_do_not_escape_comments) {
    frameDef_t *root;
    frameDef_t *icon;
    frameDef_t *text;

    reset_ui_state();
    parse_fdf("resourcebar_comments.fdf",
              "/* ResourceBar-style source comments around disabled art. */\n"
              "Frame \"FRAME\" \"ResourceRoot\" {\n"
              "    Texture \"ResourceBarGoldIcon\" {\n"
              "        // Anchor TOPLEFT, 0.259375, -0.003125,\n"
              "        // File \"UpkeepIcon\",\n"
              "        Anchor TOPLEFT, 0.010, -0.020,\n"
              "        File \"UI\\\\Feedback\\\\Resources\\\\ResourceGold.blp\",\n"
              "    }\n"
              "    String \"ResourceBarUpkeepText\" {\n"
              "        // SetPoint TOPLEFT, \"ResourceBarGoldIcon\", TOPRIGHT, 0.004, 0.000,\n"
              "        SetPoint LEFT, \"ResourceBarGoldIcon\", RIGHT, 0.030, 0.000,\n"
              "        Text \"No Upkeep\",\n"
              "    }\n"
              "    // The parser must resume with real children after comment-only lines.\n"
              "    Frame \"TEXT\" \"AfterCommentText\" {\n"
              "        Text \"AFTER_COMMENT\",\n"
              "    }\n"
              "}\n");

    root = UI_FindFrame("ResourceRoot");
    icon = UI_FindFrame("ResourceBarGoldIcon");
    text = UI_FindFrame("ResourceBarUpkeepText");
    if (!require_not_null(root)) return;
    if (!require_not_null(icon)) return;
    if (!require_not_null(text)) return;

    T_ASSERT(icon->Parent == root);
    T_ASSERT(text->Parent == root);
    T_EQ(icon->Type, FT_TEXTURE);
    T_EQ(text->Type, FT_STRING);
    T_EQ(icon->Points.x[FPP_MIN].used, 1);
    T_FEQ(icon->Points.x[FPP_MIN].offset, 0.010f, 0.01f);
    T_EQ(text->Points.x[FPP_MIN].used, 1);
    T_FEQ(text->Points.x[FPP_MIN].offset, 0.030f, 0.01f);
    T_ASSERT(text->Points.x[FPP_MIN].relativeTo == icon);
    T_STREQ(text->Text, "No Upkeep");
    T_NOT_NULL(UI_FindFrame("AfterCommentText"));
}

TEST(menu_fdf, backdrop_background_adds_blp_extension) {
    frameDef_t *frame;

    reset_ui_state();
    parse_fdf("backdrop_bg_path.fdf",
              "Frame \"BACKDROP\" \"BD\" {"
              " BackdropBackground \"TestUI/Textures/checker_8x8\","
              "}");

    frame = UI_FindFrame("BD");
    if (!require_not_null(frame)) return;
    T_EQ(frame->Backdrop.Background, 1);
    T_NULL(captured_image_path);
    T_NOT_NULL(UI_GetTexture(frame->Backdrop.Background));
    T_ASSERT(UI_GetTexture(frame->Backdrop.Background) == UI_GetTexture(frame->Backdrop.Background));
    T_EQ(fake_texture_id, 1);
    T_NOT_NULL(captured_image_path);
    T_STREQ(captured_image_path, "TestUI/Textures/checker_8x8.blp");
}

TEST(menu_fdf, background_art_uses_model_index) {
    frameDef_t *sprite;

    reset_ui_state();
    parse_fdf("sprite_path.fdf",
              "Frame \"SPRITE\" \"SpriteA\" {"
              " BackgroundArt \"TestUI/Models/quad_sprite.mdx\","
              "}");

    sprite = UI_FindFrame("SpriteA");
    if (!require_not_null(sprite)) return;
    T_EQ(sprite->Type, FT_SPRITE);
    T_EQ(sprite->Portrait.model, 1);
    T_NOT_NULL(captured_model_path);
    T_STREQ(captured_model_path, "TestUI/Models/quad_sprite.mdx");
}

TEST(menu_fdf, collect_frame_tree_preorder_matches_writer_traversal) {
    frameDef_t const *out[8];
    uint32_t count;
    frameDef_t *root;
    frameDef_t *child_a;
    frameDef_t *child_b;
    frameDef_t *grand;

    reset_ui_state();
    parse_fdf("collect_tree.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"A\" {"
              "  Frame \"TEXT\" \"A1\" { Text \"x\", }"
              " }"
              " Frame \"FRAME\" \"B\" { }"
              "}");

    root = UI_FindFrame("Root");
    child_a = UI_FindFrame("A");
    child_b = UI_FindFrame("B");
    grand = UI_FindFrame("A1");
    if (!require_not_null(root)) return;
    if (!require_not_null(child_a)) return;
    if (!require_not_null(child_b)) return;
    if (!require_not_null(grand)) return;

    memset(out, 0, sizeof(out));
    count = UI_CollectFrameTree(root, out, 8);

    T_EQ((int)count, 4);
    T_ASSERT(out[0] == root);
    T_ASSERT(out[1] == child_a);
    T_ASSERT(out[2] == grand);
    T_ASSERT(out[3] == child_b);
}

TEST(menu_fdf, collect_frame_tree_skips_hidden_children) {
    frameDef_t const *out[4];
    uint32_t count;
    frameDef_t *root;
    frameDef_t *visible;
    frameDef_t *hidden;

    reset_ui_state();
    parse_fdf("collect_hidden.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Visible\" { }"
              " Frame \"FRAME\" \"Hidden\" { }"
              "}");

    root = UI_FindFrame("Root");
    visible = UI_FindFrame("Visible");
    hidden = UI_FindFrame("Hidden");
    if (!require_not_null(root)) return;
    if (!require_not_null(visible)) return;
    if (!require_not_null(hidden)) return;

    UI_SetHidden(hidden, true);

    memset(out, 0, sizeof(out));
    count = UI_CollectFrameTree(root, out, 4);

    T_EQ((int)count, 2);
    T_ASSERT(out[0] == root);
    T_ASSERT(out[1] == visible);
}

TEST(menu_fdf, collect_frame_tree_skips_button_control_art) {
    frameDef_t const *out[4];
    uint32_t count;
    frameDef_t *button;
    frameDef_t *text;

    reset_ui_state();
    parse_fdf("collect_button_art.fdf",
              "Frame \"GLUETEXTBUTTON\" \"Button\" {"
              " ControlBackdrop \"ButtonBackdrop\","
              " ControlPushedBackdrop \"ButtonPushedBackdrop\","
              " ControlDisabledBackdrop \"ButtonDisabledBackdrop\","
              " ControlMouseOverHighlight \"ButtonHighlight\","
              " Frame \"BACKDROP\" \"ButtonBackdrop\" { }"
              " Frame \"BACKDROP\" \"ButtonPushedBackdrop\" { }"
              " Frame \"BACKDROP\" \"ButtonDisabledBackdrop\" { }"
              " Frame \"HIGHLIGHT\" \"ButtonHighlight\" { }"
              " Frame \"TEXT\" \"ButtonText\" { Text \"x\", }"
              "}");

    button = UI_FindFrame("Button");
    text = UI_FindFrame("ButtonText");
    if (!require_not_null(button)) return;
    if (!require_not_null(text)) return;

    memset(out, 0, sizeof(out));
    count = UI_CollectFrameTree(button, out, 4);

    T_EQ((int)count, 2);
    T_ASSERT(out[0] == button);
    T_ASSERT(out[1] == text);
}

TEST(menu_fdf, collect_frame_tree_skips_editbox_text_frame) {
    frameDef_t const *out[4];
    uint32_t count;
    frameDef_t *editbox;

    reset_ui_state();
    parse_fdf("collect_editbox_text.fdf",
              "Frame \"EDITBOX\" \"Edit\" {"
              " EditTextFrame \"EditText\","
              " Frame \"TEXT\" \"EditText\" { Text \"x\", }"
              "}");

    editbox = UI_FindFrame("Edit");
    if (!require_not_null(editbox)) return;

    memset(out, 0, sizeof(out));
    count = UI_CollectFrameTree(editbox, out, 4);

    T_EQ((int)count, 1);
    T_ASSERT(out[0] == editbox);
}

TEST(menu_fdf, collect_frame_tree_returns_total_when_truncated) {
    frameDef_t const *out[2];
    uint32_t count;
    frameDef_t *root;

    reset_ui_state();
    parse_fdf("collect_truncated.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"A\" { }"
              " Frame \"FRAME\" \"B\" { }"
              " Frame \"FRAME\" \"C\" { }"
              "}");

    root = UI_FindFrame("Root");
    if (!require_not_null(root)) return;

    memset(out, 0, sizeof(out));
    count = UI_CollectFrameTree(root, out, 2);

    T_EQ((int)count, 4);
    T_ASSERT(out[0] == root);
    T_NOT_NULL(out[1]);
}

TEST(menu_fdf, find_child_frame_descends_recursively) {
    frameDef_t *root;
    frameDef_t *found;

    reset_ui_state();
    parse_fdf("find_child.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"L1\" {"
              "  Frame \"FRAME\" \"L2\" { }"
              " }"
              "}");

    root = UI_FindFrame("Root");
    if (!require_not_null(root)) return;

    found = UI_FindChildFrame(root, "L2");
    if (!require_not_null(found)) return;
    T_STREQ(found->Name, "L2");
}

TEST(menu_fdf, find_child_frame_type_descends_through_control_wrapper) {
    frameDef_t *root;
    frameDef_t *found;

    reset_ui_state();
    parse_fdf("find_child_type.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"CONTROL\" \"Decorated\" {"
              "  Frame \"FRAME\" \"Inner\" {"
              "   Frame \"LISTBOX\" \"Rows\" { }"
              "  }"
              " }"
              "}");

    root = UI_FindFrame("Root");
    if (!require_not_null(root)) return;

    found = UI_FindChildFrameType(root, FT_LISTBOX);
    if (!require_not_null(found)) return;
    T_STREQ(found->Name, "Rows");
}

TEST(menu_fdf, programmatic_setpoint_maps_to_points) {
    FRAMEDEF root;
    FRAMEDEF child;

    reset_ui_state();

    UI_InitFrame(&root, FT_FRAME);
    strcpy(root.Name, "Root");

    UI_InitFrame(&child, FT_FRAME);
    strcpy(child.Name, "Child");

    UI_SetPoint(&child, FRAMEPOINT_CENTER, &root, FRAMEPOINT_TOPLEFT, 0.11f, -0.22f);

    T_EQ(child.Points.x[FPP_MID].used, 1);
    T_EQ(child.Points.y[FPP_MID].used, 1);
    T_EQ(child.Points.x[FPP_MID].targetPos, FPP_MIN);
    T_EQ(child.Points.y[FPP_MID].targetPos, FPP_MIN);
    T_FEQ(child.Points.x[FPP_MID].offset, 0.11f, 0.01f);
    T_FEQ(child.Points.y[FPP_MID].offset, -0.22f, 0.01f);
    T_ASSERT(child.Points.x[FPP_MID].relativeTo == &root);
    T_ASSERT(child.Points.y[FPP_MID].relativeTo == &root);
}

TEST(menu_fdf, programmatic_setallpoints_sets_both_axes) {
    FRAMEDEF frame;

    reset_ui_state();
    UI_InitFrame(&frame, FT_FRAME);
    UI_SetAllPoints(&frame);

    T_EQ(frame.Points.x[FPP_MIN].used, 1);
    T_EQ(frame.Points.x[FPP_MAX].used, 1);
    T_EQ(frame.Points.y[FPP_MIN].used, 1);
    T_EQ(frame.Points.y[FPP_MAX].used, 1);
}

/* --- SetPoint: coverage for each FRAMEPOINT position --- */

TEST(menu_fdf, setpoint_top_maps_mid_x_max_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_top.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint TOP, \"Root\", TOP, 0.03, -0.07,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MID].used, 1);
    T_EQ(child->Points.x[FPP_MID].targetPos, FPP_MID);
    T_FEQ(child->Points.x[FPP_MID].offset, 0.03f, 0.01f);

    T_EQ(child->Points.y[FPP_MIN].used, 1);
    T_EQ(child->Points.y[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.y[FPP_MIN].offset, -0.07f, 0.01f);
}

TEST(menu_fdf, setpoint_topright_maps_max_x_max_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_topright.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint TOPRIGHT, \"Root\", TOPRIGHT, 0.05, -0.10,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MAX].used, 1);
    T_EQ(child->Points.x[FPP_MAX].targetPos, FPP_MAX);
    T_FEQ(child->Points.x[FPP_MAX].offset, 0.05f, 0.01f);

    T_EQ(child->Points.y[FPP_MIN].used, 1);
    T_EQ(child->Points.y[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.y[FPP_MIN].offset, -0.10f, 0.01f);
}

TEST(menu_fdf, setpoint_left_maps_min_x_mid_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_left.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint LEFT, \"Root\", LEFT, 0.02, 0.04,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MIN].used, 1);
    T_EQ(child->Points.x[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.x[FPP_MIN].offset, 0.02f, 0.01f);

    T_EQ(child->Points.y[FPP_MID].used, 1);
    T_EQ(child->Points.y[FPP_MID].targetPos, FPP_MID);
    T_FEQ(child->Points.y[FPP_MID].offset, 0.04f, 0.01f);
}

TEST(menu_fdf, setpoint_center_maps_mid_x_mid_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_center.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint CENTER, \"Root\", CENTER, 0.0, 0.0,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MID].used, 1);
    T_EQ(child->Points.x[FPP_MID].targetPos, FPP_MID);
    T_FEQ(child->Points.x[FPP_MID].offset, 0.0f, 0.01f);

    T_EQ(child->Points.y[FPP_MID].used, 1);
    T_EQ(child->Points.y[FPP_MID].targetPos, FPP_MID);
    T_FEQ(child->Points.y[FPP_MID].offset, 0.0f, 0.01f);
}

TEST(menu_fdf, setpoint_right_maps_max_x_mid_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_right.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint RIGHT, \"Root\", RIGHT, -0.06, 0.0,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MAX].used, 1);
    T_EQ(child->Points.x[FPP_MAX].targetPos, FPP_MAX);
    T_FEQ(child->Points.x[FPP_MAX].offset, -0.06f, 0.01f);

    T_EQ(child->Points.y[FPP_MID].used, 1);
    T_EQ(child->Points.y[FPP_MID].targetPos, FPP_MID);
    T_FEQ(child->Points.y[FPP_MID].offset, 0.0f, 0.01f);
}

TEST(menu_fdf, setpoint_bottomleft_maps_min_x_min_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_bottomleft.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint BOTTOMLEFT, \"Root\", BOTTOMLEFT, 0.01, 0.02,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MIN].used, 1);
    T_EQ(child->Points.x[FPP_MIN].targetPos, FPP_MIN);
    T_FEQ(child->Points.x[FPP_MIN].offset, 0.01f, 0.01f);

    T_EQ(child->Points.y[FPP_MAX].used, 1);
    T_EQ(child->Points.y[FPP_MAX].targetPos, FPP_MAX);
    T_FEQ(child->Points.y[FPP_MAX].offset, 0.02f, 0.01f);
}

TEST(menu_fdf, setpoint_bottom_maps_mid_x_min_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_bottom.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint BOTTOM, \"Root\", BOTTOM, 0.0, 0.08,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MID].used, 1);
    T_EQ(child->Points.x[FPP_MID].targetPos, FPP_MID);
    T_FEQ(child->Points.x[FPP_MID].offset, 0.0f, 0.01f);

    T_EQ(child->Points.y[FPP_MAX].used, 1);
    T_EQ(child->Points.y[FPP_MAX].targetPos, FPP_MAX);
    T_FEQ(child->Points.y[FPP_MAX].offset, 0.08f, 0.01f);
}

TEST(menu_fdf, setpoint_bottomright_maps_max_x_min_y) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setpoint_bottomright.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Frame \"FRAME\" \"Child\" {"
              "  SetPoint BOTTOMRIGHT, \"Root\", BOTTOMRIGHT, -0.04, 0.05,"
              " }"
              "}");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    T_EQ(child->Points.x[FPP_MAX].used, 1);
    T_EQ(child->Points.x[FPP_MAX].targetPos, FPP_MAX);
    T_FEQ(child->Points.x[FPP_MAX].offset, -0.04f, 0.01f);

    T_EQ(child->Points.y[FPP_MAX].used, 1);
    T_EQ(child->Points.y[FPP_MAX].targetPos, FPP_MAX);
    T_FEQ(child->Points.y[FPP_MAX].offset, 0.05f, 0.01f);
}

/* --- SetPoint: center-mutex behavior --- */

TEST(menu_fdf, setpoint_edge_overrides_and_clears_center) {
    FRAMEDEF frame;

    reset_ui_state();
    UI_InitFrame(&frame, FT_FRAME);

    /* Set CENTER first — both mid slots occupied */
    UI_SetPoint(&frame, FRAMEPOINT_CENTER, NULL, FRAMEPOINT_CENTER, 0.5f, 0.5f);
    T_EQ(frame.Points.x[FPP_MID].used, 1);
    T_EQ(frame.Points.y[FPP_MID].used, 1);

    /* Set TOPLEFT — should clear x-mid and y-mid, then fill x-min and y-min */
    UI_SetPoint(&frame, FRAMEPOINT_TOPLEFT, NULL, FRAMEPOINT_TOPLEFT, 0.0f, 0.0f);
    T_EQ(frame.Points.x[FPP_MID].used, 0);
    T_EQ(frame.Points.x[FPP_MIN].used, 1);
    T_EQ(frame.Points.y[FPP_MID].used, 0);
    T_EQ(frame.Points.y[FPP_MIN].used, 1);
}

TEST(menu_fdf, setpoint_center_ignored_when_edges_set) {
    FRAMEDEF frame;

    reset_ui_state();
    UI_InitFrame(&frame, FT_FRAME);

    /* Anchor x and y edges via TOPLEFT + BOTTOMRIGHT */
    UI_SetPoint(&frame, FRAMEPOINT_TOPLEFT, NULL, FRAMEPOINT_TOPLEFT, 0.0f, 0.0f);
    UI_SetPoint(&frame, FRAMEPOINT_BOTTOMRIGHT, NULL, FRAMEPOINT_BOTTOMRIGHT, 0.0f, 0.0f);

    /* Attempt to set CENTER — should be ignored on both axes */
    UI_SetPoint(&frame, FRAMEPOINT_CENTER, NULL, FRAMEPOINT_CENTER, 0.5f, 0.5f);

    T_EQ(frame.Points.x[FPP_MID].used, 0);
    T_EQ(frame.Points.y[FPP_MID].used, 0);
    /* Edges must still be intact */
    T_EQ(frame.Points.x[FPP_MIN].used, 1);
    T_EQ(frame.Points.x[FPP_MAX].used, 1);
    T_EQ(frame.Points.y[FPP_MIN].used, 1);
    T_EQ(frame.Points.y[FPP_MAX].used, 1);
}

/* --- SetAllPoints: detailed field verification --- */

TEST(menu_fdf, setallpoints_zero_offsets_and_target_positions) {
    FRAMEDEF frame;

    reset_ui_state();
    UI_InitFrame(&frame, FT_FRAME);
    UI_SetAllPoints(&frame);

    /* TOPLEFT anchor: x[MIN] left->left, y[MIN] top->top */
    T_FEQ(frame.Points.x[FPP_MIN].offset, 0.0f, 0.01f);
    T_EQ(frame.Points.x[FPP_MIN].targetPos, FPP_MIN);
    T_NULL(frame.Points.x[FPP_MIN].relativeTo);

    T_FEQ(frame.Points.y[FPP_MIN].offset, 0.0f, 0.01f);
    T_EQ(frame.Points.y[FPP_MIN].targetPos, FPP_MIN);
    T_NULL(frame.Points.y[FPP_MIN].relativeTo);

    /* BOTTOMRIGHT anchor: x[MAX] right->right, y[MAX] bottom->bottom */
    T_FEQ(frame.Points.x[FPP_MAX].offset, 0.0f, 0.01f);
    T_EQ(frame.Points.x[FPP_MAX].targetPos, FPP_MAX);
    T_NULL(frame.Points.x[FPP_MAX].relativeTo);

    T_FEQ(frame.Points.y[FPP_MAX].offset, 0.0f, 0.01f);
    T_EQ(frame.Points.y[FPP_MAX].targetPos, FPP_MAX);
    T_NULL(frame.Points.y[FPP_MAX].relativeTo);

    /* Center slot must remain unused */
    T_EQ(frame.Points.x[FPP_MID].used, 0);
    T_EQ(frame.Points.y[FPP_MID].used, 0);
}

TEST(menu_fdf, setallpoints_with_relative_frame_propagates_to_both_anchors) {
    frameDef_t *child;

    reset_ui_state();
    parse_fdf("setallpoints_rel.fdf",
              "Frame \"FRAME\" \"Anchor\" { Width 0.8, Height 0.6, }"
              "Frame \"FRAME\" \"Child\" { SetAllPoints, }");

    child = UI_FindFrame("Child");
    if (!require_not_null(child)) return;

    /* SetAllPoints via FDF uses NULL relativeTo (resolved at layout time) */
    T_EQ(child->Points.x[FPP_MIN].used, 1);
    T_EQ(child->Points.x[FPP_MAX].used, 1);
    T_EQ(child->Points.y[FPP_MIN].used, 1);
    T_EQ(child->Points.y[FPP_MAX].used, 1);
    T_FEQ(child->Points.x[FPP_MIN].offset, 0.0f, 0.01f);
    T_FEQ(child->Points.x[FPP_MAX].offset, 0.0f, 0.01f);
    T_FEQ(child->Points.y[FPP_MIN].offset, 0.0f, 0.01f);
    T_FEQ(child->Points.y[FPP_MAX].offset, 0.0f, 0.01f);
}

TEST(menu_fdf, text_uses_key_when_no_stringlist_entry_exists) {
    frameDef_t *text;

    reset_ui_state();
    parse_fdf("text_key_passthrough.fdf",
              "Frame \"TEXT\" \"TextA\" {"
              " Text \"TRIGSTR_999\","
              "}");

    text = UI_FindFrame("TextA");
    if (!require_not_null(text)) return;
    T_STREQ(text->Text, "TRIGSTR_999");
}

TEST(menu_fdf, long_stringlist_text_uses_dynamic_storage) {
    frameDef_t *text;

    reset_ui_state();
    parse_fdf("long_text.fdf",
              "StringList { LONG_TEXT "
              "\"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
              "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\","
              "}"
              "Frame \"TEXT\" \"TextA\" {"
              " Text \"LONG_TEXT\","
              "}");

    text = UI_FindFrame("TextA");
    if (!require_not_null(text)) return;
    T_EQ(strlen(text->Text), 124);
    T_ASSERT(text->Text != text->TextStorage);
    T_NULL(text->Tip);
    T_NULL(text->Ubertip);
}

TEST(menu_fdf, duplicate_name_prefers_first_template) {
    frameDef_t *found;

    reset_ui_state();
    parse_fdf("dup_name.fdf",
              "Frame \"FRAME\" \"Dup\" { Width 0.10, }"
              "Frame \"FRAME\" \"Dup\" { Width 0.20, }");

    found = UI_FindFrame("Dup");
    if (!require_not_null(found)) return;
    T_FEQ(found->Width, 0.10f, 0.01f);
}

TEST(menu_fdf, unknown_token_does_not_crash_existing_definitions) {
    frameDef_t *good;

    reset_ui_state();
    parse_fdf("unknown_token.fdf",
              "Frame \"FRAME\" \"Good\" { Width 0.5, }"
              "Frame \"FRAME\" \"Bad\" { UnknownThing 1, }");

    good = UI_FindFrame("Good");
    if (!require_not_null(good)) return;
    T_FEQ(good->Width, 0.5f, 0.01f);
}

TEST(menu_fdf, single_line_text_auto_height_uses_fdf_font_size) {
    frameDef_t *root;

    reset_ui_state();
    fake_text_size = MAKE(vec2_t, 0.050f, 0.016f);
    parse_fdf("text-height.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"TEXT\" \"AutoLabel\" {"
              "  SetPoint TOPLEFT, \"Root\", TOPLEFT, 0.1, -0.1,"
              "  FrameFont \"MasterFont\", 0.013, \"\","
              "  Text \"COLON_RESOLUTION\","
              " }"
              " Frame \"TEXT\" \"WrappedInfo\" {"
              "  Width 0.2,"
              "  SetPoint TOPLEFT, \"AutoLabel\", BOTTOMLEFT, 0.0, -0.03,"
              "  FrameFont \"MasterFont\", 0.013, \"\","
              "  Text \"GAMEPORT_INFO\","
              " }"
              "}");

    root = UI_FindFrame("Root");
    if (!require_not_null(root)) return;

    UI_DrawFrame(root);

    T_EQ(captured_text_draws, 2);
    T_FEQ(captured_text_rects[0].h, 0.013f, 0.0001f);
    T_FEQ(captured_text_rects[1].h, 0.016f, 0.0001f);
}

TEST(menu_fdf, campaign_difficulty_rejects_invalid_preference_and_isolates_melee_maps) {
    uint32_t difficulty = 99;
    char const *invalid[] = {
        "", "-1", "+1", "3", "4", "1junk", " 1", "1 ",
        "9999999999999999999999999999", "0x1", "1.0",
    };

    T_ASSERT(WC3_ParseCampaignDifficulty("0", &difficulty));
    T_EQ(difficulty, WC3_CAMPAIGN_DIFFICULTY_EASY);
    T_ASSERT(WC3_ParseCampaignDifficulty("01", &difficulty));
    T_EQ(difficulty, WC3_CAMPAIGN_DIFFICULTY_NORMAL);
    T_ASSERT(WC3_ParseCampaignDifficulty("2", &difficulty));
    T_EQ(difficulty, WC3_CAMPAIGN_DIFFICULTY_HARD);
    T_ASSERT(!WC3_ParseCampaignDifficulty(NULL, &difficulty));
    T_ASSERT(!WC3_ParseCampaignDifficulty("1", NULL));
    FOR_LOOP(i, sizeof(invalid) / sizeof(invalid[0])) {
        difficulty = 99;
        T_ASSERT(!WC3_ParseCampaignDifficulty(invalid[i], &difficulty));
        T_EQ(difficulty, 99);
        T_EQ(WC3_CampaignDifficultyOrNormal(invalid[i]), WC3_CAMPAIGN_DIFFICULTY_NORMAL);
    }
    T_EQ(WC3_CampaignDifficultyOrNormal(NULL), WC3_CAMPAIGN_DIFFICULTY_NORMAL);

    T_ASSERT(WC3_IsCampaignMap("Maps\\Campaign\\Human02.w3m"));
    T_ASSERT(WC3_IsCampaignMap("maps/campaign/human02.w3m"));
    T_ASSERT(WC3_IsCampaignMap("Maps\\FrozenThrone\\Campaign\\HumanX01.w3x"));
    T_ASSERT(WC3_IsCampaignMap("maps/frozenthrone/campaign/humanx01.w3x"));
    T_ASSERT(!WC3_IsCampaignMap("Maps\\Melee\\Test.w3m"));
    T_ASSERT(!WC3_IsCampaignMap(NULL));
    T_EQ(WC3_InitialGameDifficulty("Maps\\Campaign\\Human02.w3m", "2"), 2);
    T_EQ(WC3_InitialGameDifficulty("Maps/FrozenThrone/Campaign/HumanX01.w3x", "0"), 0);
    T_EQ(WC3_InitialGameDifficulty("Maps/Campaign/Human02.w3m", "2junk"), 1);
    T_EQ(WC3_InitialGameDifficulty("Maps\\Melee\\Test.w3m", "2"), 1);
    T_EQ(WC3_InitialGameDifficulty(NULL, "2"), 1);
}

TEST(menu_fdf, campaign_difficulty_registration_marks_loaded_setting_archived) {
    menuImport_t saved = mi;
    char previous_value[64];
    cvar_t *preference;
    char const *config_path = Test_TempPath("difficulty-menu-config.cfg");
    char config_line[1024];
    bool found_archived_preference = false;
    FILE *file;

    test_command_imports();
    reset_ui_state();
    snprintf(previous_value, sizeof(previous_value), "%s",
             Cvar_String(WC3_CAMPAIGN_DIFFICULTY_CVAR, WC3_CAMPAIGN_DIFFICULTY_DEFAULT));
    Cvar_Set(WC3_CAMPAIGN_DIFFICULTY_CVAR, "2");
    captured_registered_cvar_name[0] = 0;
    captured_registered_cvar_default[0] = 0;
    captured_registered_cvar_flags = 0;
    mi.Printf = test_ui_printf;
    mi.FS_ReadFile = test_missing_fs_read;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cvar_String = test_cvar_string;
    mi.Cvar_Register = test_cvar_register;
    M_Init();

    T_STREQ(captured_registered_cvar_name, WC3_CAMPAIGN_DIFFICULTY_CVAR);
    T_STREQ(captured_registered_cvar_default, WC3_CAMPAIGN_DIFFICULTY_DEFAULT);
    T_ASSERT(captured_registered_cvar_flags & CVAR_ARCHIVE);
    preference = Cvar_Get(WC3_CAMPAIGN_DIFFICULTY_CVAR, "1", 0);
    T_NOT_NULL(preference);
    if (preference) {
        T_STREQ(preference->string, "2");
        T_ASSERT(preference->flags & CVAR_ARCHIVE);
    }
    Cvar_WriteConfig(config_path);
    file = fopen(config_path, "rb");
    T_NOT_NULL(file);
    if (file) {
        while (fgets(config_line, sizeof(config_line), file)) {
            if (strstr(config_line, "seta wc3_campaign_difficulty \"2\""))
                found_archived_preference = true;
        }
        T_ASSERT(found_archived_preference);
        fclose(file);
    }
    M_Shutdown();
    Cvar_Set(WC3_CAMPAIGN_DIFFICULTY_CVAR, previous_value);
    mi = saved;
}

TEST(menu_fdf, gameplay_ignores_stale_glue_hit_test_cache) {
    menuImport_t saved = mi;
    frameDef_t *root;
    frameDef_t *button;

    reset_ui_state();
    mi.FS_ReadFile = test_missing_fs_read;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cvar_String = test_cvar_string;
    mi.Cmd_ExecuteText = test_cmd_execute_text;

    /* A startup map enters the initialized runtime with no standalone screen. */
    test_map = "Maps\\Campaign\\Human02.w3m";
    M_Init();

    parse_fdf("gameplay_input_ownership.fdf",
              "Frame \"FRAME\" \"InputOwnershipRoot\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"GLUETEXTBUTTON\" \"StaleMenuButton\" {"
              "  Width 0.2, Height 0.1,"
              "  SetPoint TOPLEFT, \"InputOwnershipRoot\", TOPLEFT, 0.1, -0.1,"
              " }"
              "}");

    root = UI_FindFrame("InputOwnershipRoot");
    button = UI_FindFrame("StaleMenuButton");
    if (!require_not_null(root) || !require_not_null(button)) {
        M_Shutdown();
        test_map = "";
        mi = saved;
        return;
    }
    UI_SetOnClick(button, "test_stale_menu_click");

    /* Simulate the retained rectangle from the last glue draw. The cache is
     * still hit-testable internally, but gameplay must not dispatch through it. */
    UI_DrawFrame(root);
    T_ASSERT(UI_HitTest(0.15f, 0.15f) != NULL);
    captured_command[0] = '\0';
    T_ASSERT(!M_MouseEvent(MENU_MOUSE_UP, 188, 144, 1, 0));
    T_STREQ(captured_command, "");

    M_Shutdown();
    test_map = "";
    mi = saved;
}

TEST(menu_fdf, glue_checkbox_toggles_and_draws_check_highlight) {
    frameDef_t *root;
    frameDef_t *checkbox;

    reset_ui_state();
    parse_fdf("checkbox.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"GLUECHECKBOX\" \"OptionCheck\" {"
              "  Width 0.024, Height 0.024,"
              "  SetPoint TOPLEFT, \"Root\", TOPLEFT, 0.1, -0.1,"
              "  ControlBackdrop \"OptionBackdrop\","
              "  Frame \"BACKDROP\" \"OptionBackdrop\" {"
              "   BackdropBackground \"Textures\\\\Black32.blp\","
              "  }"
              "  CheckBoxCheckHighlight \"OptionCheckMark\","
              "  Frame \"HIGHLIGHT\" \"OptionCheckMark\" {"
              "   HighlightType \"FILETEXTURE\","
              "   HighlightAlphaFile \"Textures\\\\White32.blp\","
              "   HighlightAlphaMode \"BLEND\","
              "  }"
              " }"
              "}");

    root = UI_FindFrame("Root");
    checkbox = UI_FindFrame("OptionCheck");
    if (!require_not_null(root)) return;
    if (!require_not_null(checkbox)) return;

    captured_draw_calls = 0;
    UI_DrawFrame(root);
    T_ASSERT(!checkbox->CheckBox.Checked);
    T_EQ(captured_draw_calls, 1);

    test_mouse_pos.x = 130;
    test_mouse_pos.y = 130;
    M_MouseEvent(MENU_MOUSE_DOWN, 130, 130, 1, 0);
    M_MouseEvent(MENU_MOUSE_UP, 130, 130, 1, 0);
    captured_draw_calls = 0;
    UI_DrawFrame(root);
    T_ASSERT(checkbox->CheckBox.Checked);
    T_EQ(captured_draw_calls, 2);

    M_MouseEvent(MENU_MOUSE_DOWN, 130, 130, 1, 0);
    M_MouseEvent(MENU_MOUSE_UP, 130, 130, 1, 0);
    captured_draw_calls = 0;
    UI_DrawFrame(root);
    T_ASSERT(!checkbox->CheckBox.Checked);
    T_EQ(captured_draw_calls, 1);
}

TEST(menu_fdf, control_map_list_receives_mouse_clicks) {
    frameDef_t *root;
    frameDef_t *list;
    uiMapListState_t state = {0};

    reset_ui_state();
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    parse_fdf("control_map_list.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"CONTROL\" \"MapListBox\" {"
              "  Width 0.3, Height 0.1,"
              "  SetPoint TOPLEFT, \"Root\", TOPLEFT, 0.1, -0.1,"
              " }"
              "}");

    root = UI_FindFrame("Root");
    list = UI_FindFrame("MapListBox");
    if (!require_not_null(root)) return;
    if (!require_not_null(list)) return;

    state.count = 2;
    snprintf(state.items[0].name, sizeof(state.items[0].name), "Campaign One");
    snprintf(state.items[1].name, sizeof(state.items[1].name), "Campaign Two");
    UI_BindMapList(list, &state, NULL, 4, "test_map_list_select %u");

    T_EQ(list->Type, FT_CONTROL);
    T_NOT_NULL(list->event_handler);

    /* Populate the layout cache, then click in the first 0.019-high row. */
    UI_DrawFrame(root);
    captured_command[0] = '\0';
    M_MouseEvent(MENU_MOUSE_DOWN, 188, 144, 1, 0);
    M_MouseEvent(MENU_MOUSE_UP, 188, 144, 1, 0);
    T_STREQ(captured_command, "test_map_list_select 0");
}

TEST(menu_fdf, popup_menu_hover_sets_flag_on_middle_row) {
    frameDef_t *root;
    frameDef_t *popup;

    reset_ui_state();
    parse_fdf("popup_hover.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"POPUPMENU\" \"GameMenu\" {"
              "  Width 0.18, Height 0.025,"
              /* FDF top-anchor Y offsets are positive upward, so -0.1 places the popup on-screen at y=0.1. */
              "  SetPoint TOPLEFT, \"Root\", TOPLEFT, 0.1, -0.1,"
              " }"
              "}");

    root = UI_FindFrame("Root");
    popup = UI_FindFrame("GameMenu");
    if (!require_not_null(root)) return;
    if (!require_not_null(popup)) return;

    /* Draw once to populate layout rects */
    UI_DrawFrame(root);

    /* The popup is at (0.1, 0.1) with size (0.18, 0.025) in FDF coords.
     * Window is 1000x750, scene is (0,0,0.8,0.6).
     * pixel = fdf * (1000/0.8, 750/0.6). */
    float mid_x = 0.1f + 0.18f * 0.5f;  /* 0.19 */
    float mid_y = 0.1f + 0.025f * 0.5f; /* 0.1125 */
    int px = (int)(mid_x / 0.8f * 1000.0f);
    int py = (int)(mid_y / 0.6f * 750.0f);

    M_MouseEvent(MENU_MOUSE_MOVE, px, py, 0, 0);

    T_ASSERT(popup->ui_flags & UIFLAG_HOVERED);
}

TEST(menu_fdf, button1_dropdown_backdrop_gets_hover_highlight) {
    frameDef_t *root;

    reset_ui_state();
    parse_fdf("dropdown_hover.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"HIGHLIGHT\" \"StandardBorderedButtonMouseOverHighlightTemplate\" {"
              "  HighlightType \"FILETEXTURE\","
              "  HighlightAlphaFile \"Textures\\\\Hover.blp\","
              "  HighlightAlphaMode \"ADD\","
              " }"
              " Frame \"POPUPMENU\" \"NameMenu\" {"
              "  Width 0.178125, Height 0.025,"
              "  SetPoint TOPLEFT, \"Root\", TOPLEFT, 0.1, -0.1,"
              "  ControlBackdrop \"PlayerSlotPopupMenuBackdrop\","
              "  Frame \"BACKDROP\" \"PlayerSlotPopupMenuBackdrop\" {"
              "   BackdropBackground \"UI\\\\Widgets\\\\Glues\\\\GlueScreen-Button1-BackdropBackground.blp\","
              "   BackdropEdgeFile \"UI\\\\Widgets\\\\Glues\\\\GlueScreen-Button1-BorderedBackdropBorder.blp\","
              "  }"
              " }"
              "}");

    root = UI_FindFrame("Root");
    if (!require_not_null(root)) return;
    T_NULL(hover_texture);

    test_mouse_pos.x = 130;
    test_mouse_pos.y = 130;
    UI_DrawFrame(root);
    M_MouseEvent(MENU_MOUSE_MOVE, 130, 130, 0, 0);
    captured_hover_draws = 0;
    UI_DrawFrame(root);

    T_NOT_NULL(hover_texture);
    T_EQ(captured_hover_draws, 1);
}

TEST(menu_fdf, backdrop_edge_without_corner_size_logs_error) {
    frameDef_t *root;

    reset_ui_state();
    parse_fdf("bad_backdrop.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"BACKDROP\" \"BrokenPanel\" {"
              "  Width 0.3, Height 0.2,"
              "  SetPoint CENTER, \"Root\", CENTER, 0, 0,"
              "  BackdropBackground \"Textures\\\\Black32.blp\","
              "  BackdropEdgeFile \"Textures\\\\White32.blp\","
              "  BackdropCornerFlags \"UL|UR|BL|BR|T|L|B|R\","
              " }"
              "}");

    root = UI_FindFrame("Root");
    if (!require_not_null(root)) return;
    UI_DrawFrame(root);
    T_ASSERT(strstr(captured_printf, "BackdropCornerSize is zero") != NULL);
}

TEST(menu_fdf, editbox_without_text_frame_click_focus_accepts_text_input) {
    frameDef_t *root;
    frameDef_t *editbox;

    reset_ui_state();
    parse_fdf("editbox_input.fdf",
              "Frame \"FRAME\" \"Root\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"EDITBOX\" \"ChatEditBox\" {"
              "  Width 0.3, Height 0.04,"
              "  SetPoint TOPLEFT, \"Root\", TOPLEFT, 0.1, -0.1,"
              " }"
              "}");

    root = UI_FindFrame("Root");
    editbox = UI_FindFrame("ChatEditBox");
    if (!require_not_null(root)) return;
    if (!require_not_null(editbox)) return;

    test_mouse_pos.x = 130;
    test_mouse_pos.y = 130;
    UI_DrawFrame(root);
    M_MouseEvent(MENU_MOUSE_DOWN, 130, 130, 1, 0);
    captured_draw_calls = 0;
    UI_DrawFrame(root);

    T_ASSERT(UI_EditHasFocus(editbox));
    M_TextInput("hello");
    T_STREQ(UI_EditValue(editbox), "hello");
    T_ASSERT(!M_EditKey(13, 0));
}

TEST(menu_fdf, options_video_mode_command_selects_fixed_or_native_mode) {
    menuImport_t saved = mi;
    char command[64];

    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.Cmd_ExecuteText = test_cmd_execute_text;

    Cmd_ExecuteString("menu_render_scale 1");
    T_STREQ(captured_command, "seta r_render_scale 75\n");
    Cmd_ExecuteString("menu_render_scale 42");
    T_STREQ(captured_command, "seta r_render_scale 75\n");

    captured_command[0] = '\0';
    Cmd_ExecuteString("menu_video_mode 5");
    T_STREQ(captured_command, "seta vid_native 0\nseta vid_mode 5\n");

    captured_command[0] = '\0';
    snprintf(command, sizeof(command), "menu_video_mode %u", (unsigned)video_mode_count());
    Cmd_ExecuteString(command);
    T_STREQ(captured_command, "seta vid_native 1\nseta vid_fullscreen 1\n");

    snprintf(captured_command, sizeof(captured_command), "unchanged");
    snprintf(command, sizeof(command), "menu_video_mode %u", (unsigned)video_mode_count() + 1);
    Cmd_ExecuteString(command);
    T_STREQ(captured_command, "unchanged");

    mi = saved;
}

TEST(menu_fdf, options_resolution_popup_appends_and_selects_native_mode) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\OptionsMenu.fdf",
    };
    menuImport_t saved = mi;
    frameDef_t *popup;
    frameDef_t *title;
    frameDef_t *menu;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.Cvar_String = test_cvar_string;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    test_vid_native = 1;

    T_ASSERT(optionsMenuScreen.load());
    optionsMenuScreen.init();

    /* Follow the native OptionsMenu ownership hierarchy so the fixture verifies the generated binding contract. */
    popup = UI_FindChildFrame(UI_FindFrame("OptionsMenu"), "ResolutionMenu");
    menu = popup ? UI_FindChildFrame(popup, "ResolutionPopupMenuMenu") : NULL;
    if (!require_not_null(popup) || !require_not_null(menu)) {
        test_vid_native = -1;
        mi = saved;
        return;
    }
    title = UI_FindChildFrame(popup, popup->Popup.TitleFrame);
    if (title) {
        frameDef_t *text = UI_FindChildFrame(title, "StandardPopupMenuTitleTextTemplate");
        if (text) title = text;
    }

    T_EQ(menu->Menu.ItemCount, video_mode_count() + 1);
    T_STREQ(menu->Menu.Items[video_mode_count()].text, "Native");
    if (require_not_null(title)) {
        T_STREQ(title->Text, "Native");
    }

    test_vid_native = -1;
    mi = saved;
}

TEST(menu_fdf, options_sound_controls_update_archived_audio_cvars) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\OptionsMenu.fdf",
    };
    menuImport_t saved = mi;
    frameDef_t *checkbox;
    frameDef_t *slider;
    frameDef_t *sound_checkbox;
    frameDef_t *sound_slider;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.Cvar_String = test_cvar_string;
    mi.Cvar_Set = test_cvar_set;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;

    T_ASSERT(optionsMenuScreen.load());
    optionsMenuScreen.init();
    sound_checkbox = UI_FindFrame("SoundCheckBox");
    sound_slider = UI_FindFrame("SoundVolumeSlider");
    checkbox = UI_FindFrame("MusicCheckBox");
    slider = UI_FindFrame("MusicVolumeSlider");
    if (!require_not_null(sound_checkbox) || !require_not_null(sound_slider) ||
        !require_not_null(checkbox) || !require_not_null(slider)) {
        mi = saved;
        return;
    }
    T_ASSERT((sound_checkbox->ui_flags & UIFLAG_CHECKED) != 0);
    T_FEQ(sound_slider->Slider.InitialValue, sound_slider->Slider.MaxValue, 0.001f);

    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    sound_checkbox->ui_flags &= ~UIFLAG_CHECKED;
    sound_checkbox->CheckBox.Checked = false;
    optionsMenuScreen.refresh(0);
    T_STREQ(captured_cvar_name, "s_sound");
    T_STREQ(captured_cvar_value, "0");

    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    sound_slider->Slider.InitialValue = sound_slider->Slider.MinValue +
        0.4f * (sound_slider->Slider.MaxValue - sound_slider->Slider.MinValue);
    optionsMenuScreen.refresh(0);
    T_STREQ(captured_cvar_name, "s_volume");
    T_STREQ(captured_cvar_value, "0.40");

    T_ASSERT((checkbox->ui_flags & UIFLAG_CHECKED) != 0);
    T_FEQ(slider->Slider.MinValue, 0.0f, 0.001f);
    T_FEQ(slider->Slider.MaxValue, 10.0f, 0.001f);
    T_FEQ(slider->Slider.StepSize, 0.5f, 0.001f);
    T_FEQ(slider->Slider.InitialValue, 10.0f, 0.001f);

    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    checkbox->ui_flags &= ~UIFLAG_CHECKED;
    checkbox->CheckBox.Checked = false;
    optionsMenuScreen.refresh(0);
    T_STREQ(captured_cvar_name, "s_music");
    T_STREQ(captured_cvar_value, "0");

    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    slider->Slider.InitialValue = 3.5f;
    optionsMenuScreen.refresh(0);
    T_STREQ(captured_cvar_name, "s_musicvolume");
    T_STREQ(captured_cvar_value, "0.35");

    mi = saved;
}

TEST(menu_fdf, options_game_port_enter_applies_and_blurs) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\OptionsMenu.fdf",
    };
    frameDef_t *root;
    frameDef_t *editbox;
    menuImport_t saved = mi;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));

    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.Cvar_String = test_cvar_string;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;

    captured_command[0] = '\0';

    T_ASSERT(optionsMenuScreen.load());
    optionsMenuScreen.init();

    root = UI_FindFrame("OptionsMenu");
    editbox = UI_FindFrame("GamePortEditBox");
    if (!require_not_null(root)) {
        mi = saved;
        return;
    }
    if (!require_not_null(editbox)) {
        mi = saved;
        return;
    }

    UI_SetEditValue(editbox, "27911");
    test_mouse_pos.x = 130;
    test_mouse_pos.y = 130;
    /* Event hit testing consumes the layout cache built by the preceding draw. */
    UI_DrawFrame(root);
    M_MouseEvent(MENU_MOUSE_DOWN, 130, 130, 1, 0);
    T_ASSERT(UI_EditHasFocus(editbox));

    optionsMenuScreen.key_event(13, true);

    T_STREQ(captured_command, "seta game_port 27911\n");
    T_ASSERT(!UI_EditHasFocus(editbox));

    OptionsMenu_Apply();
    T_STREQ(captured_command, "vid_apply\nwriteconfig\n");

    mi = saved;
}

TEST(menu_fdf, esc_menu_confirm_quit_panel_is_available) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\UI\\EscMenuMainPanel.fdf",
    };
    frameDef_t *panel;
    frameDef_t *quit_button;
    frameDef_t *cancel_button;
    frameDef_t *message;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));

    panel = UI_FindFrame("ConfirmQuitPanel");
    quit_button = UI_FindFrame("ConfirmQuitQuitButton");
    cancel_button = UI_FindFrame("ConfirmQuitCancelButton");
    message = UI_FindFrame("ConfirmQuitMessageText");

    if (!require_not_null(panel)) return;
    if (!require_not_null(quit_button)) return;
    if (!require_not_null(cancel_button)) return;
    if (!require_not_null(message)) return;

    T_STREQ(quit_button->Text, "ConfirmQuitQuitButtonText");
    T_STREQ(cancel_button->Text, "ConfirmQuitCancelButtonText");
    T_STREQ(message->Text, "Are you sure you want to exit?");
}

TEST(menu_fdf, dialog_war3_supports_configurable_button_modes) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\DialogWar3.fdf",
    };
    frameDef_t *root;
    uiDialogWar3_t dialog;
    uiDialogWar3Init_t init = {
        .modal_name = "TestDialogModal",
        .template_name = "DialogWar3",
    };
    uiDialogWar3Config_t config = {
        .message = "CONFIRM_EXIT_MESSAGE",
        .icon = UI_DIALOG_WAR3_ICON_ERROR,
        .buttons = UI_DIALOG_WAR3_BUTTONS_OK,
        .ok_command = "menu_main",
    };

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    mi.GetRenderer = test_get_renderer;
    mi.Printf = test_ui_printf;
    test_command_imports();

    root = UI_Spawn(FT_FRAME, NULL);
    if (!require_not_null(root)) return;
    snprintf(root->Name, sizeof(root->Name), "%s", "TestDialogRoot");
    UI_SetSize(root, UI_BASE_WIDTH, UI_BASE_HEIGHT);

    T_ASSERT(UI_DialogWar3Init(&dialog, root, &init));
    T_ASSERT(!UI_DialogWar3Visible(&dialog));

    UI_DialogWar3Show(&dialog, &config);
    T_ASSERT(UI_DialogWar3Visible(&dialog));
    T_ASSERT(dialog.modal->Parent == NULL);
    T_STREQ(dialog.frames.DialogWar3->DialogBackdropName, "DialogBackdrop");
    T_NOT_NULL(UI_FindChildFrame(dialog.frames.DialogWar3, dialog.frames.DialogWar3->DialogBackdropName));
    T_STREQ(dialog.frames.DialogText->Text, "Are you sure you want to exit?");
    T_ASSERT(dialog.frames.DialogIcon->Backdrop.Background != 0);
    T_ASSERT(!dialog.frames.DialogButtonOKBackdrop->hidden);
    T_ASSERT(dialog.frames.DialogButtonNoBackdrop->hidden);
    T_ASSERT(dialog.frames.DialogButtonYesBackdrop->hidden);
    T_STREQ(dialog.frames.DialogButtonOK->OnClick, "menu_main");

    UI_DialogWar3Hide(&dialog);
    T_ASSERT(!UI_DialogWar3Visible(&dialog));
}

static cstring_t const authored_dialog_files[] = {
    "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
    /* DialogWar3.fdf must be pre-loaded: UI_DialogWar3EnsureTemplate("BattleNetDialogTemplate")
     * calls UI_EnsureFDF for it; without a prior load the deferred UI_EnsureFDF call hits a null
     * FS_ReadFile (load_ui_files restores mi before UI_DialogWar3Init runs). */
    "UI\\FrameDef\\Glue\\DialogWar3.fdf",
    "UI\\FrameDef\\Glue\\BattleNetTemplates.fdf",
    "UI\\FrameDef\\UI\\ScriptDialog.fdf",
};

TEST(menu_fdf, dialog_supports_battlenet_template) {
    frameDef_t *root;
    uiDialogWar3_t dialog;
    uiDialogWar3Init_t init = {
        .modal_name = "TestBattleNetDialogModal",
        .template_name = "BattleNetDialogTemplate",
    };
    uiDialogWar3Config_t config = {
        .message = "OpenWarcraft3\nA larger dialog template.",
        .buttons = UI_DIALOG_WAR3_BUTTONS_OK,
        .ok_command = "menu_main",
    };

    load_ui_files(authored_dialog_files, sizeof(authored_dialog_files) / sizeof(authored_dialog_files[0]));
    mi.GetRenderer = test_get_renderer;
    mi.Printf = test_ui_printf;
    test_command_imports();

    root = UI_Spawn(FT_FRAME, NULL);
    if (!require_not_null(root)) return;
    UI_SetSize(root, UI_BASE_WIDTH, UI_BASE_HEIGHT);

    T_ASSERT(UI_DialogWar3Init(&dialog, root, &init));
    T_ASSERT(dialog.frame->Width > 0.5f);
    T_ASSERT(dialog.frame->Height > 0.3f);
    T_ASSERT(dialog.icon == NULL);
    T_NOT_NULL(dialog.text);
    T_NOT_NULL(dialog.ok_button);
    T_NOT_NULL(dialog.frame->DialogBackdrop);
    T_ASSERT(dialog.ok_backdrop == dialog.ok_button);
    T_ASSERT(dialog.ok_button->Parent == dialog.frame);
    T_FEQ(dialog.text->Width, 0.48f, 0.001f);
    T_FEQ(dialog.text->Height, 0.25f, 0.001f);
    T_FEQ(dialog.ok_button->Width, 0.18f, 0.001f);
    T_FEQ(dialog.ok_button->Height, 0.031f, 0.001f);
    T_ASSERT(dialog.text->Points.x[FPP_MIN].relativeTo == dialog.frame);
    T_ASSERT(dialog.ok_button->Points.y[FPP_MAX].relativeTo == dialog.frame);

    UI_DialogWar3Show(&dialog, &config);
    T_ASSERT(UI_DialogWar3Visible(&dialog));
    T_STREQ(dialog.text->Text, "OpenWarcraft3\nA larger dialog template.");
    T_STREQ(dialog.ok_button->OnClick, "menu_main");
}

TEST(menu_fdf, dialog_supports_standard_authored_template) {
    frameDef_t *root;
    uiDialogWar3_t dialog;
    uiDialogWar3Init_t init = {
        .modal_name = "TestStandardDialogModal",
        .template_name = "StandardDialogTemplate",
    };

    load_ui_files(authored_dialog_files, sizeof(authored_dialog_files) / sizeof(authored_dialog_files[0]));
    mi.GetRenderer = test_get_renderer;
    mi.Printf = test_ui_printf;
    test_command_imports();
    root = UI_Spawn(FT_FRAME, NULL);
    if (!require_not_null(root)) return;
    UI_SetSize(root, UI_BASE_WIDTH, UI_BASE_HEIGHT);

    T_ASSERT(UI_DialogWar3Init(&dialog, root, &init));
    T_FEQ(dialog.frame->Width, 0.60f, 0.001f);
    T_FEQ(dialog.text->Width, 0.48f, 0.001f);
    T_FEQ(dialog.text->Height, 0.25f, 0.001f);
    T_FEQ(dialog.ok_button->Width, 0.159f, 0.001f);
    T_ASSERT(dialog.text->Points.x[FPP_MIN].relativeTo == dialog.frame);
    T_ASSERT(dialog.ok_button->Points.y[FPP_MAX].relativeTo == dialog.frame);
}

TEST(menu_fdf, dialog_preserves_script_text_and_authors_button) {
    frameDef_t *root;
    uiDialogWar3_t dialog;
    uiDialogWar3Init_t init = {
        .modal_name = "TestScriptDialogModal",
        .template_name = "ScriptDialog",
    };

    load_ui_files(authored_dialog_files, sizeof(authored_dialog_files) / sizeof(authored_dialog_files[0]));
    mi.GetRenderer = test_get_renderer;
    mi.Printf = test_ui_printf;
    test_command_imports();
    root = UI_Spawn(FT_FRAME, NULL);
    if (!require_not_null(root)) return;
    UI_SetSize(root, UI_BASE_WIDTH, UI_BASE_HEIGHT);

    T_ASSERT(UI_DialogWar3Init(&dialog, root, &init));
    T_FEQ(dialog.frame->Width, 0.288f, 0.001f);
    T_FEQ(dialog.frame->Height, 0.112f, 0.001f);
    T_STREQ(dialog.text->Name, "ScriptDialogText");
    T_FEQ(dialog.ok_button->Width, 0.159f, 0.001f);
    T_FEQ(dialog.ok_button->Height, 0.031f, 0.001f);
    T_ASSERT(dialog.ok_button->Points.y[FPP_MAX].relativeTo == dialog.frame);
}

TEST(menu_fdf, main_menu_quit_dialog_commands_quit) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\UI\\EscMenuTemplates.fdf",
        "UI\\FrameDef\\UI\\EscMenuMainPanel.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\MainMenu.fdf",
        "UI\\FrameDef\\Glue\\DialogWar3.fdf",
    };
    frameDef_t *global_exit_button;
    frameDef_t *exit_button;
    frameDef_t *logo;
    frameDef_t *modal;
    frameDef_t *dialog;
    frameDef_t *message;
    frameDef_t *icon;
    frameDef_t *ok_backdrop;
    frameDef_t *no_backdrop;
    frameDef_t *yes_backdrop;
    frameDef_t *no_button;
    frameDef_t *yes_button;
    menuImport_t saved = mi;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));

    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;

    captured_command[0] = '\0';

    M_ShowMainMenu();

    global_exit_button = UI_FindFrame("ExitButton");
    exit_button = UI_FindChildFrame(UI_FindFrame("MainMenuFrame"), "ExitButton");
    if (!require_not_null(exit_button)) {
        mi = saved;
        return;
    }
    T_ASSERT(global_exit_button != exit_button);
    T_ASSERT(!exit_button->hidden);
    T_STREQ(exit_button->OnClick, "menu_quit");
    frameDef_t *internet = UI_FindChildFrame(UI_FindFrame("MainMenuFrame"), "BattleNetButton");
    frameDef_t *local = UI_FindChildFrame(UI_FindFrame("MainMenuFrame"), "LocalAreaNetworkButton");
    T_NOT_NULL(internet); T_NOT_NULL(local);
    if (internet && local) {
        T_STREQ(internet->OnClick, "menu_online");
        T_STREQ(local->OnClick, "menu_multiplayer");
    }
    logo = UI_FindChildFrame(UI_FindFrame("MainMenuFrame"), "WarCraftIIILogo");
    if (!require_not_null(logo)) { mi = saved; return; }
    T_FEQ(logo->Points.x[FPP_MIN].offset, 0.13f, 0.001f);
    T_FEQ(logo->Points.y[FPP_MIN].offset, -0.08f, 0.001f);

    modal = UI_FindFrame("MainMenuQuitModal");
    if (!require_not_null(modal)) {
        mi = saved;
        return;
    }
    T_EQ(modal->Type, FT_DIALOG);
    T_ASSERT(modal->Parent == NULL);
    T_ASSERT(modal->hidden);
    T_ASSERT(UI_FindChildFrame(modal, "MainMenuQuitModalCover") == NULL);

    dialog = UI_FindChildFrame(modal, "DialogWar3");
    if (!require_not_null(dialog)) {
        mi = saved;
        return;
    }
    T_EQ(dialog->Type, FT_DIALOG);
    T_ASSERT(dialog->hidden);

    MainMenu_ShowQuitConfirm();
    T_ASSERT(!modal->hidden);
    T_ASSERT(!dialog->hidden);

    message = UI_FindChildFrame(dialog, "DialogText");
    icon = UI_FindChildFrame(dialog, "DialogIcon");
    ok_backdrop = UI_FindChildFrame(dialog, "DialogButtonOKBackdrop");
    no_backdrop = UI_FindChildFrame(dialog, "DialogButtonNoBackdrop");
    yes_backdrop = UI_FindChildFrame(dialog, "DialogButtonYesBackdrop");
    no_button = UI_FindChildFrame(dialog, "DialogButtonNo");
    yes_button = UI_FindChildFrame(dialog, "DialogButtonYes");

    if (!require_not_null(message)) {
        mi = saved;
        return;
    }
    if (!require_not_null(icon)) {
        mi = saved;
        return;
    }
    if (!require_not_null(ok_backdrop)) {
        mi = saved;
        return;
    }
    if (!require_not_null(no_backdrop)) {
        mi = saved;
        return;
    }
    if (!require_not_null(yes_backdrop)) {
        mi = saved;
        return;
    }
    if (!require_not_null(no_button)) {
        mi = saved;
        return;
    }
    if (!require_not_null(yes_button)) {
        mi = saved;
        return;
    }

    T_STREQ(message->Text, "Do you want to Quit?");
    T_ASSERT(icon->Backdrop.Background != 0);
    T_ASSERT(ok_backdrop->hidden);
    T_ASSERT(!no_backdrop->hidden);
    T_ASSERT(!yes_backdrop->hidden);
    T_STREQ(no_button->OnClick, "menu_main");
    T_STREQ(yes_button->OnClick, "quit");

    Cmd_ExecuteString(no_button->OnClick);
    T_ASSERT(modal->hidden);
    T_ASSERT(dialog->hidden);

    Cmd_ExecuteString(yes_button->OnClick);
    T_STREQ(forwarded_command, "quit");

    mi = saved;
}

TEST(menu_fdf, main_menu_realm_select_uses_realm_panel_anim) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\UI\\EscMenuTemplates.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\DialogWar3.fdf",
        "UI\\FrameDef\\Glue\\MainMenu.fdf",
    };
    menuImport_t saved = mi;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    UI_ResetGlueSceneModels();

    T_ASSERT(mainMenuScreen.load());
    mainMenuScreen.init();
    UI_GotoGluePanel(mainMenuScreen.glue, NULL, NULL);
    M_SetActive(true);
    M_Refresh(M_Time() + 1000);
    Cmd_ExecuteString("menu_realm_select");
    captured_stand_sprites = 0;
    captured_realm_panel_sprites = 0;
    captured_sprite_calls = 0;
    captured_death_sprites = 0;
    UI_DrawGlueScene();
    T_EQ(captured_death_sprites, 2);
    M_SetActive(true);
    M_Refresh(M_Time() + 667);
    M_Refresh(M_Time() + 1000);
    captured_stand_sprites = 0;
    captured_realm_panel_sprites = 0;
    UI_DrawGlueScene();
    T_EQ(captured_stand_sprites, 0);
    T_EQ(captured_realm_panel_sprites, 2);
    mi = saved;
}

TEST(menu_fdf, glue_sprite_layers_follow_widescreen_edges) {
    menuImport_t saved = mi;
    rect_t centered;

    reset_ui_state();
    load_ui_files((cstring_t[]){
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\MainMenu.fdf",
    }, 3);
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    test_window_size = MAKE(size2_t, 1280, 720);
    UI_ResetGlueSceneModels();
    captured_stand_sprites = 0;
    captured_realm_panel_sprites = 0;
    memset(captured_sprite_x, 0, sizeof(captured_sprite_x));

    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, NULL);
    /* Classic archives stretch the authored scene: both sprite layers stay at their 4:3 origins. */
    UI_DrawGlueScene();
    T_EQ(captured_sprite_calls, 2);
    T_FEQ(captured_sprite_x[0], 0.0f, 0.0001f);
    T_FEQ(captured_sprite_x[1], 0.0f, 0.0001f);
    UI_DrawFrames((frameDef_t const *[]){ UI_FindFrame("MainMenuFrame") }, 1);
    T_FEQ(UI_GetSceneRect().x, 0.0f, 0.0001f);
    T_FEQ(UI_GetSceneRect().w, 0.8f, 0.0001f);
    centered = UI_GetCenteredSceneRect();
    T_FEQ(centered.x, 0.0f, 0.0001f);
    T_FEQ(centered.w, 0.8f, 0.0001f);
    /* Widescreen archives widen the engine canvas: the right layer follows the extra width, glue frames the scene. */
    test_canvas_policy = UI_CANVAS_EXPAND_CENTER;
    captured_sprite_calls = 0;
    UI_DrawGlueScene();
    T_EQ(captured_sprite_calls, 2);
    T_FEQ(captured_sprite_x[0], 0.0f, 0.0001f);
    T_FEQ(captured_sprite_x[1], 0.266666f, 0.0001f);
    UI_DrawFrames((frameDef_t const *[]){ UI_FindFrame("MainMenuFrame") }, 1);
    T_FEQ(UI_GetSceneRect().x, 0.0f, 0.0001f);
    T_FEQ(UI_GetSceneRect().w, 1.066666f, 0.0001f);
    centered = UI_GetCenteredSceneRect();
    T_FEQ(centered.x, 0.133333f, 0.0001f);
    T_FEQ(centered.w, 0.8f, 0.0001f);
    test_canvas_policy = UI_CANVAS_STRETCH;
    test_window_size = MAKE(size2_t, 1000, 750);

    mi = saved;
}

TEST(menu_fdf, initial_glue_panel_finishes_birth_before_opening_screen) {
    menuImport_t saved = mi;

    reset_ui_state();
    memset(&mi, 0, sizeof(mi));
    mi.GetRenderer = test_get_renderer;
    UI_ResetGlueSceneModels();

    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, test_glue_changed);
    UI_DrawGlueScene();
    T_EQ(captured_birth_sprites, 2);
    T_EQ(captured_death_sprites, 0);
    T_EQ(captured_glue_changes, 0);
    M_SetActive(true);
    M_Refresh(M_Time() + 1000);
    T_EQ(captured_glue_changes, 1);

    mi = saved;
}

TEST(menu_fdf, options_glue_panel_tab_state_during_birth_and_idle) {
    menuImport_t saved = mi;

    reset_ui_state();
    memset(&mi, 0, sizeof(mi));
    mi.GetRenderer = test_get_renderer;
    UI_ResetGlueSceneModels();

    /* Navigate to Options panel, activating tab 1 (the "alternate" state). */
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, NULL);
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_OPTIONS, .tab = 1 }, NULL, NULL);

    /* The left enters its alternate pose while the right enters the base panel. */
    UI_DrawGlueScene();
    T_STREQ(captured_sprite_anim[0], "Options Morph@0.0000");
    T_STREQ(captured_sprite_anim[1], "Options Birth@0.0000");
    T_ASSERT(!UI_GlueSideReady(UI_GLUE_LEFT));
    T_ASSERT(!UI_GlueSideReady(UI_GLUE_RIGHT));
    M_SetActive(true);
    M_Refresh(M_Time() + 500);
    T_ASSERT(UI_GlueIsTransitioning());
    M_Refresh(M_Time() + 500);

    /* Now IDLE with active_tab=1: left shows Stand Alternate, right shows Stand. */
    captured_sprite_calls = 0;
    UI_DrawGlueScene();
    T_STREQ(captured_sprite_anim[0], "Options Stand Alternate");
    T_STREQ(captured_sprite_anim[1], "Options Stand");
    T_ASSERT(!UI_GlueIsTransitioning());

    /* Leave the alternate left pose through its authored Morph Alternate. */
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, NULL);
    captured_sprite_calls = 0;
    UI_DrawGlueScene();
    T_STREQ(captured_sprite_anim[0], "Options Morph Alternate@0.0000");
    T_STREQ(captured_sprite_anim[1], "Options Death@0.0000");

    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, tab_morph_plays_when_switching_tabs_at_idle) {
    menuImport_t saved = mi;

    reset_ui_state();
    memset(&mi, 0, sizeof(mi));
    mi.GetRenderer = test_get_renderer;
    UI_ResetGlueSceneModels();

    /* Arrive at SinglePlayer panel with default tab, then wait for IDLE. */
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_SINGLE_PLAYER }, NULL, NULL);
    M_SetActive(true);
    M_Refresh(M_Time() + 1000);  /* let Birth finish */

    /* Switch to tab 1 (SinglePlayerSkirmish) while IDLE. */
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_SINGLE_PLAYER, .tab = 1 }, NULL, NULL);
    captured_sprite_calls = 0;
    UI_DrawGlueScene();
    /* Left plays SinglePlayerSkirmish Morph, right stays at SinglePlayer Stand. */
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Morph@0.0000");
    T_STREQ(captured_sprite_anim[1], "SinglePlayer Stand");

    /* Advance past Morph duration (1000 ms). */
    M_Refresh(M_Time() + 1000);
    captured_sprite_calls = 0;
    UI_DrawGlueScene();
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Stand");
    T_STREQ(captured_sprite_anim[1], "SinglePlayer Stand");

    /* Switch back to tab 0. */
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_SINGLE_PLAYER }, NULL, NULL);
    captured_sprite_calls = 0;
    UI_DrawGlueScene();
    /* Left plays SinglePlayerSkirmish Morph Alternate (667 ms), right stays at Stand. */
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Morph Alternate@0.0000");
    T_STREQ(captured_sprite_anim[1], "SinglePlayer Stand");

    UI_ResetGlueSceneModels();
    mi = saved;
}

/* Screen commands and the scene share the production owner, but use fixture I/O. */
static void test_glue_setup(void) {
    LAN_ResetMapMemory();
    test_connect_target[0] = '\0';
    mi.Printf = test_ui_printf;
    test_command_imports();
    Cmd_ExecuteString("menu_ingame");
    reset_ui_state();
    mi.FS_ReadFile = test_fs_read_file;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cvar_String = test_cvar_string;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.UserPath = test_user_path;
    UI_ResetGlueSceneModels();
}

#if BZ_COMPAT_WORKAROUNDS
TEST(menu_fdf, classic_setup_map_sources_use_installer_build_folder) {
    menuImport_t saved = mi;
    test_glue_setup();
    memset(registered_map_sources, 0, sizeof(registered_map_sources));
    registered_map_source_count = 0;
    mi.FS_ReadFile = test_installer_fs_read;
    mi.FS_FreeFile = test_fs_free_file;
    mi.FS_RegisterArchiveMapSource = test_capture_map_archive_source;
    mi.Cvar_Register = test_cvar_register;

    M_Init();

    T_EQ(registered_map_source_count, 2);
    T_STREQ(registered_map_sources[0][0], "Setup.mpq");
    T_STREQ(registered_map_sources[0][1], "SetupDat\\maps.lst");
    T_STREQ(registered_map_sources[0][2], "Maps\\");
    T_STREQ(registered_map_sources[0][3], "Files201\\Maps\\");
    T_STREQ(registered_map_sources[1][1], "SetupDat\\Scenario.lst");
    T_STREQ(registered_map_sources[1][2], "Maps\\Scenario\\");
    T_STREQ(registered_map_sources[1][3], "Files201\\Maps\\Scenario\\");
    M_Shutdown();
    mi = saved;
}
#endif

static void test_glue_tick(uint32_t msec) {
    captured_sprite_calls = 0;
    M_Refresh(M_Time() + msec);
}

TEST(menu_fdf, glue_background_uses_edition_menu_zfog) {
    menuImport_t saved = mi;
    bool saved_expansion = test_fs_expansion;

    FOR_LOOP(edition, 2) {
        test_glue_setup();
        test_fs_expansion = edition != 0;
        M_SetActive(true);
        UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, NULL);
        UI_DrawGlueScene();
        T_ASSERT(captured_glue_view.fogEnable);
        T_FEQ(captured_glue_view.fogStart, edition ? 201 : 101, 0.001f);
        T_FEQ(captured_glue_view.fogEnd, edition ? 7001 : 5501, 0.001f);
        T_FEQ(captured_glue_view.fogColor.x, (edition ? 179 : 12) / 255.0f, 0.001f);
        T_FEQ(captured_glue_view.fogColor.y, (edition ? 180 : 21) / 255.0f, 0.001f);
        T_FEQ(captured_glue_view.fogColor.z, (edition ? 205 : 13) / 255.0f, 0.001f);
        T_ASSERT(!(captured_glue_view.rdflags & RDF_NOFOG));
    }
    UI_ResetGlueSceneModels();
    test_fs_expansion = saved_expansion;
    mi = saved;
}

static cstring_t test_menu_fog_text;
static int test_menu_fog_read(cstring_t path, void **buffer) {
    if (strcmp(path, "UI\\MiscData.txt")) return test_fs_read_file(path, buffer);
    *buffer = strdup(test_menu_fog_text);
    return (int)strlen(test_menu_fog_text);
}

TEST(menu_fdf, expansion_menu_zfog_accepts_singleton_and_disabled_rows) {
    menuImport_t saved = mi;
    bool saved_expansion = test_fs_expansion;
    cstring_t rows[] = {
        "[MenuZFog]\nStyle=0\nStart=321\nEnd=6543\nColor=255,20,30,40\n",
        "[MenuZFog]\nStyle=-1\nStart=321\nEnd=6543\nColor=255,20,30,40\n",
    };
    FOR_LOOP(i, 2) {
        test_glue_setup();
        test_fs_expansion = true;
        test_menu_fog_text = rows[i];
        mi.FS_ReadFile = test_menu_fog_read;
        M_SetActive(true);
        UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, NULL);
        UI_DrawGlueScene();
        T_EQ(captured_glue_view.fogEnable, i == 0);
        if (!i) {
            T_FEQ(captured_glue_view.fogStart, 321, 0.001f);
            T_FEQ(captured_glue_view.fogEnd, 6543, 0.001f);
            T_FEQ(captured_glue_view.fogColor.z, 40 / 255.0f, 0.001f);
        }
    }
    UI_ResetGlueSceneModels();
    test_fs_expansion = saved_expansion;
    mi = saved;
}

TEST(menu_fdf, glue_background_birth_hands_off_to_stand_at_authored_duration) {
    menuImport_t saved = mi;
    uint32_t const start = M_Time();
    char expected_stand[32];

    test_glue_setup();
    M_SetActive(true);
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, NULL);
    UI_DrawGlueScene();
    T_STREQ(captured_entity_anim, "Birth@0.0000");

    M_Refresh(start + 500);
    UI_DrawGlueScene();
    T_STREQ(captured_entity_anim, "Birth@0.5000");

    M_Refresh(start + 1000);
    UI_DrawGlueScene();
    snprintf(expected_stand, sizeof(expected_stand), "Stand@%.4f", (float)(M_Time() % 1000) / 1000.0f);
    T_STREQ(captured_entity_anim, expected_stand);

    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, glue_background_without_birth_uses_menu_clock_for_stand) {
    menuImport_t saved = mi;
    char expected_stand[32];

    test_glue_setup();
    test_background_birth_available = false;
    M_SetActive(true);
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, NULL);
    UI_DrawGlueScene();

    snprintf(expected_stand, sizeof(expected_stand), "Stand@%.4f", (float)(M_Time() % 1000) / 1000.0f);
    T_STREQ(captured_entity_anim, expected_stand);

    test_background_birth_available = true;
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, skip_glue_transitions_settles_scene_and_delivers_callbacks) {
    menuImport_t saved = mi;
    char expected_stand[32];
    test_glue_setup();
    test_skip_menu_transitions = true;

    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, test_glue_changed);
    T_EQ(captured_glue_changes, 1);
    T_ASSERT(!UI_GlueIsTransitioning());
    UI_DrawGlueScene();
    snprintf(expected_stand, sizeof(expected_stand), "Stand@%.4f", (float)(M_Time() % 1000) / 1000.0f);
    T_STREQ(captured_entity_anim, expected_stand);
    T_STREQ(captured_sprite_anim[0], "MainMenu Stand");

    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_OPTIONS }, test_glue_changed, test_glue_changed);
    T_EQ(captured_glue_changes, 3);
    T_ASSERT(!UI_GlueIsTransitioning());
    captured_sprite_calls = 0;
    UI_DrawGlueScene();
    T_STREQ(captured_sprite_anim[0], "Options Stand");

    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, glue_background_advances_isolated_particle_view_time) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\UI\\EscMenuTemplates.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\DialogWar3.fdf",
        "UI\\FrameDef\\Glue\\MainMenu.fdf",
    };
    menuImport_t saved = mi;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    UI_ResetGlueSceneModels();
    T_ASSERT(mainMenuScreen.load());
    mainMenuScreen.init();
    UI_GotoGluePanel(mainMenuScreen.glue, NULL, NULL);
    M_SetActive(true);
    M_Refresh(1000);
    captured_glue_views = 0;
    UI_DrawGlueScene();
    T_EQ(captured_glue_views, 1);
    T_EQ(captured_glue_view.time, 1000);
    T_ASSERT(captured_glue_view.rdflags & RDF_ISOLATED_PARTICLES);

    M_Refresh(1016);
    T_EQ(captured_glue_views, 2);
    T_EQ(captured_glue_view.time, 1016);
    T_EQ(captured_glue_view.deltaTime, 16);

    mainMenuScreen.shutdown();
    UI_ResetGlueSceneModels();
    mi = saved;
}

/* A click must finish its event stack before screen lifecycle callbacks run. */
TEST(menu_fdf, console_queue_defers_clicks_and_separates_commands) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_main");
    test_glue_tick(1000);
    frameDef_t *button = UI_FindFrame("OptionsButton");
    T_NOT_NULL(button);
    mi.Cmd_ExecuteText = Cbuf_AddText;
    mi.Cvar_Set = test_cvar_set;
    button->event_handler(button, MENU_MOUSE_DOWN, 0, 0, 1);
    button->event_handler(button, MENU_MOUSE_UP, 0, 0, 1);
    T_ASSERT(UI_GetCurrentScreen() == &mainMenuScreen);
    T_ASSERT(!M_IsTransitioning());
    Cbuf_Execute();
    T_ASSERT(M_IsTransitioning());
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &optionsMenuScreen);
    UI_QueueCommand("menu_video_mode 5");
    UI_QueueCommand("menu_single_player_difficulty 2");
    Cbuf_Execute();
    T_STREQ(Cvar_String("vid_mode", ""), "5");
    T_STREQ(captured_cvar_name, "wc3_campaign_difficulty");
    T_STREQ(captured_cvar_value, "2");
    Cmd_ExecuteString("menu_ingame");
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, text_input_respects_menu_activity_and_transition_lock) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_video");
    test_glue_tick(1000);
    frameDef_t *edit = UI_FindFrame("GamePortEditBox");
    T_NOT_NULL(edit);
    UI_SetEditValue(edit, "1234");
    UI_EditboxFocusOnHit(edit);
    M_SetActive(false);
    M_TextInput("5");
    T_STREQ(UI_EditValue(edit), "1234");
    M_SetActive(true);
    M_TextInput("5");
    T_STREQ(UI_EditValue(edit), "12345");
    Cmd_ExecuteString("menu_main");
    T_ASSERT(M_IsTransitioning());
    M_TextInput("6");
    menuExport_t api = M_GetAPI(mi);
    api.KeyEvent(8, 0, true, M_Time());
    T_STREQ(UI_EditValue(edit), "12345");
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(!M_IsTransitioning());
    Cmd_ExecuteString("menu_ingame");
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, console_commands_reject_malformed_numeric_arguments) {
    menuImport_t saved = mi;
    test_glue_setup();
    mi.Cvar_Set = test_cvar_set;
    char const *bad[] = {
        "menu_video_mode", "menu_video_mode -1", "menu_video_mode 4294967296",
        "menu_video_mode 999999999999999999999999999999999", "menu_video_mode 1junk",
        "menu_video_mode 1 2", "menu_single_player_difficulty -1", "menu_single_player_difficulty 2junk",
        "menu_game_setup_slot_type 1", "menu_game_setup_slot_race 1 2 3",
    };
    FOR_LOOP(i, sizeof(bad) / sizeof(bad[0])) {
        captured_command[0] = captured_cvar_name[0] = forwarded_command[0] = 0;
        Cmd_ExecuteString(bad[i]);
        T_STREQ(captured_command, "");
        T_STREQ(captured_cvar_name, "");
        T_STREQ(forwarded_command, "");
    }
    Cmd_ExecuteString(" \tmenu_video_mode \"5\"  // console comment");
    T_STREQ(captured_command, "seta vid_native 0\nseta vid_mode 5\n");
    UI_ResetGlueSceneModels();
    mi = saved;
}

/* Selector rows are named <ListBox>Row<slot><Part>; a blank or unused slot hides the whole row. */
static frameDef_t *sp_row(cstring_t box, uint32_t row, cstring_t part) {
    char name[64];
    snprintf(name, sizeof(name), "%sRow%u%s", box, (unsigned)row, part);
    return UI_FindFrame(name);
}

static bool sp_row_shows(cstring_t box, uint32_t row, cstring_t header, cstring_t name, bool camera,
                         uint32_t item) {
    frameDef_t *slot = sp_row(box, row, "");
    frameDef_t *label = sp_row(box, row, "Label"), *desc = sp_row(box, row, "Desc");
    frameDef_t *arrow = sp_row(box, row, "Button"), *cam = sp_row(box, row, "CameraButton");
    frameDef_t *button = camera ? cam : arrow;
    char command[64];

    snprintf(command, sizeof(command), "%s %u",
             strcmp(box, "CampaignListBox") ? "menu_single_player_mission_select" : "menu_single_player_campaign_select",
             (unsigned)item);
    return slot && label && desc && arrow && cam && !slot->hidden && !strcmp(label->Text, header) &&
        !strcmp(desc->Text, name) && !button->hidden && (camera ? arrow : cam)->hidden &&
        !strcmp(button->OnClick, command);
}

static bool sp_row_blank(cstring_t box, uint32_t row) {
    frameDef_t *slot = sp_row(box, row, "");
    return slot && slot->hidden;
}

/* Draw each cloned retail button state through the real menu path so authored tile geometry reaches the renderer. */
static void sp_row_icon_geometry(cstring_t box) {
    cstring_t const parts[] = { "Button", "CameraButton" };
    uint32_t const states[] = { 0, UIFLAG_PRESSED, UIFLAG_DISABLED };
    FOR_LOOP(i, 2) {
        frameDef_t *button = sp_row(box, 0, parts[i]);
        if (!require_not_null(button)) return;
        bool hidden = button->hidden;
        uint32_t flags = button->ui_flags;
        button->hidden = false;
        FOR_LOOP(j, 3) {
            button->ui_flags = states[j];
            captured_backdrop = (drawBackdrop_t){0};
            UI_DrawFrame(button);
            T_NOT_NULL(captured_backdrop.bg.texture);
            T_NOT_NULL(captured_backdrop.edge.texture);
            T_FEQ(captured_backdrop.backgroundSize, .032f, .00001f);
            T_FEQ(captured_backdrop.screen.w, .032f, .00001f);
            T_FEQ(captured_backdrop.screen.h, .032f, .00001f);
            T_FEQ(captured_backdrop.insets.left, j == 2 ? .004f : .007f, .00001f);
            T_EQ(captured_backdrop.flags, DRAW_TILE);
        }
        button->hidden = hidden;
        button->ui_flags = flags;
    }
}

TEST(menu_fdf, console_screen_commands_and_campaign_shortcuts) {
    menuImport_t saved = mi;
    test_glue_setup();
    mi.Cvar_Set = test_cvar_set;
    const struct { cstring_t cmd; uiScreen_t *screen; } cases[] = {
        { "menu_main", &mainMenuScreen },
        { "menu_quit", &mainMenuScreen },
        { "menu_disconnected", &mainMenuScreen },
        { "menu_realm_select", &mainMenuScreen },
        { "menu_credits", &creditsMenuScreen },
        { "menu_game", &singlePlayerMenuScreen },
        { "menu_single_player_skirmish", &gameSetupScreen },
        { "menu_multiplayer", &lanJoinScreen },
        { "menu_startserver", &lanJoinScreen },
        { "menu_joinserver", &lanJoinScreen },
        { "menu_options", &optionsMenuScreen },
        { "menu_video", &optionsMenuScreen },
        { "menu_options_sound", &optionsMenuScreen },
        { "menu_options_gameplay", &optionsMenuScreen },
        { "menu_keys", &optionsMenuScreen },
        { "menu_options_apply", &mainMenuScreen },
    };
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        forwarded_command[0] = 0;
        Cmd_ExecuteString(cases[i].cmd);
        test_glue_tick(667);
        test_glue_tick(1000);
        T_ASSERT(UI_GetCurrentScreen() == cases[i].screen);
        T_ASSERT(!M_IsTransitioning());
        T_STREQ(forwarded_command, "");
    }
    Cmd_ExecuteString("menu_loadgame");
    T_STREQ(captured_command, "load quick\n");
    Cmd_ExecuteString("menu_savegame");
    T_STREQ(captured_command, "save quick\n");
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_single_player_campaign");
    test_glue_tick(667);
    const struct { cstring_t cmd, title; } races[] = {
        { "menu_single_player_campaign_human", "The Scourge of Lordaeron" },
        { "menu_single_player_campaign_undead", "Path of the Damned" },
        { "menu_single_player_campaign_orc", "The Invasion of Kalimdor" },
        { "menu_single_player_campaign_night_elf", "Eternity's End" },
        { "menu_single_player_campaign_tutorial", "Exodus of the Horde" },
    };
    FOR_LOOP(i, sizeof(races) / sizeof(races[0])) {
        captured_model_path = NULL;
        Cmd_ExecuteString(races[i].cmd);
        T_STREQ(UI_FindFrame("MissionName")->Text, races[i].title);
        /* The 1.00 War3.mpq Tutorial layout has no Background key; its skin-name fallback must still load. */
        if (strstr(races[i].cmd, "tutorial")) T_STREQ(captured_model_path, "TutorialBackdrop");
        T_ASSERT(!UI_FindFrame("MissionSelectFrame")->hidden);
        Cmd_ExecuteString("menu_single_player_campaign_back");
        T_ASSERT(!UI_FindFrame("CampaignSelectFrame")->hidden);
    }
    /* The 1.00 Tutorial layout splits mission headers into TitleN and names cinematics without files. */
    {
        Cmd_ExecuteString("menu_single_player_campaign_tutorial");
#ifdef BZ_FFMPEG
        /* Intro, blank, Opening, two chapters: five slots centred 2.5 down; the Intro header comes from [Label]. */
        T_ASSERT(sp_row_shows("MissionListBox", 0, "", "The Prophecy", true, 0));
        T_ASSERT(sp_row_blank("MissionListBox", 1));
        T_ASSERT(sp_row_shows("MissionListBox", 2, "", "Thrall's Vision", true, 1));
        T_ASSERT(sp_row_shows("MissionListBox", 3, "Chapter One", "Chasing Visions", false, 2));
        T_STREQ(sp_row("MissionListBox", 2, "CameraButton")->OnClick, "menu_single_player_mission_select 1");
#else
        T_ASSERT(sp_row_shows("MissionListBox", 0, "Chapter One", "Chasing Visions", false, 0));
        T_ASSERT(sp_row_shows("MissionListBox", 1, "Chapter Two", "Departures", false, 1));
#endif
        Cmd_ExecuteString("menu_single_player_campaign_back");
    }
    Cmd_ExecuteString("menu_ingame");
    UI_ResetGlueSceneModels();
    mi = saved;
}

/* Exercise real screen commands, moving contents and input locks at the handoff edges. */
TEST(menu_fdf, glue_options_tabs_keep_right_controls_and_defer_left_content) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_options");
    test_glue_tick(1000);
    frameDef_t *old = UI_FindFrame("GameplayPanel"), *next = UI_FindFrame("VideoPanel");
    frameDef_t *button = UI_FindFrame("VideoButton"), *edit = UI_FindFrame("GamePortEditBox");
    T_NOT_NULL(old); T_NOT_NULL(next); T_NOT_NULL(button); T_NOT_NULL(edit);
    T_ASSERT(!old->hidden && next->hidden);
    T_FEQ(UI_ScreenFrameOffset(old), 0, 0.00001f);
    T_FEQ(UI_ScreenFrameOffset(button), 0, 0.00001f);
    Cmd_ExecuteString("menu_video");
    test_glue_tick(0);
    T_STREQ(captured_sprite_anim[0], "Options Morph Alternate@0.0000");
    T_STREQ(captured_sprite_anim[1], "Options Stand");
    T_ASSERT(!old->hidden && next->hidden); // Selection still belongs to the outgoing tab.
    T_FEQ(UI_ScreenFrameOffset(old), 0, 0.00001f);
    T_FEQ(UI_ScreenFrameOffset(edit), UI_ScreenFrameOffset(old), 0.00001f);
    T_FEQ(UI_ScreenFrameOffset(button), 0, 0.00001f);
    T_ASSERT(M_IsTransitioning());
    test_glue_tick(400);
    T_ASSERT(UI_ScreenFrameOffset(old) < -0.07f);
    T_FEQ(UI_ScreenFrameOffset(button), 0, 0.00001f);
    test_glue_tick(266);
    T_ASSERT(!old->hidden && next->hidden);
    test_glue_tick(1);
    T_ASSERT(old->hidden && !next->hidden);
    T_STREQ(captured_sprite_anim[0], "Options Morph@0.0000");
    T_ASSERT(UI_ScreenFrameOffset(next) < -0.59f);
    test_glue_tick(700);
    T_ASSERT(UI_ScreenFrameOffset(next) > 0.015f); // Native landing overshoot.
    T_FEQ(UI_ScreenFrameOffset(button), 0, 0.00001f);
    test_glue_tick(299);
    T_FEQ(UI_ScreenFrameOffset(next), 0, 0.001f);
    test_glue_tick(1);
    T_FEQ(UI_ScreenFrameOffset(next), 0, 0.00001f);
    T_ASSERT(!M_IsTransitioning());
    Cmd_ExecuteString("menu_video"); // Reselecting the same page must not animate.
    T_ASSERT(!M_IsTransitioning());
    Cmd_ExecuteString("menu_options_sound");
    test_glue_tick(300);
    Cmd_ExecuteString("menu_options_gameplay"); // Latest page wins without restarting the exit.
    test_glue_tick(367);
    T_ASSERT(!old->hidden && next->hidden);
    test_glue_tick(1000);
    T_ASSERT(!UI_FindFrame("GameplayPanel")->hidden);
    T_ASSERT(UI_FindFrame("SoundPanel")->hidden);
    T_ASSERT(!M_IsTransitioning());
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

TEST(menu_fdf, glue_lan_content_never_draws_on_outgoing_main_panels) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_main");
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_multiplayer");
    T_ASSERT(UI_GetCurrentScreen() == &mainMenuScreen);
    captured_text_draws = 0;
    test_glue_tick(0);
    T_FEQ(UI_ScreenFrameOffset(UI_FindFrame("OptionsButton")), 0, 0.00001f);
    T_STREQ(captured_sprite_anim[0], "MainMenu Death@0.0000");
    test_glue_tick(666);
    T_ASSERT(UI_GetCurrentScreen() == &mainMenuScreen);
    captured_text_draws = 0;
    test_glue_tick(1);
    T_ASSERT(UI_GetCurrentScreen() == &lanJoinScreen);
    T_ASSERT(captured_text_draws > 0);
    T_ASSERT(UI_ScreenFrameOffset(UI_FindFrame("GameListPanel")) < -0.59f);
    T_ASSERT(UI_ScreenFrameOffset(UI_FindFrame("JoinButton")) < -0.59f);
    test_glue_tick(999);
    T_ASSERT(captured_text_draws > 0);
    test_glue_tick(1);
    T_ASSERT(captured_text_draws > 0);
    T_FEQ(UI_ScreenFrameOffset(UI_FindFrame("GameListPanel")), 0, 0.00001f);
    T_FEQ(UI_ScreenFrameOffset(UI_FindFrame("JoinButton")), 0, 0.00001f);
    Cmd_ExecuteString("menu_startserver");
    T_ASSERT(UI_ScreenFrameOffset(UI_FindFrame("GameListPanel")) < -0.59f);
    T_ASSERT(UI_GlueSideReady(UI_GLUE_RIGHT));
    T_ASSERT(UI_ScreenFrameOffset(UI_FindFrame("CreateButton")) < -0.59f);
    test_glue_tick(1000);
    T_STREQ(captured_sprite_anim[0], "BattlenetCustomCreate Stand");
    Cmd_ExecuteString("menu_ingame");
    T_ASSERT(!M_IsTransitioning());
    mi = saved;
}

/* Cross-side anchors remain in FDF space; nested content receives motion once. */
TEST(menu_fdf, glue_motion_translates_draw_rects_without_changing_anchors) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_options");
    test_glue_tick(1000);
    parse_fdf("motion.fdf",
        "Frame \"FRAME\" \"MotionRoot\" { Width 0.8, Height 0.6,"
        " Frame \"TEXT\" \"FixedLabel\" { Width 0.1, Height 0.02,"
        "  SetPoint TOPLEFT, \"MotionRoot\", TOPLEFT, 0.6, -0.4,"
        "  FrameFont \"MasterFont\", 0.013, \"\", Text \"Fixed\", }"
        " Frame \"FRAME\" \"GameplayPanel\" { Width 0.3, Height 0.4,"
        "  SetPoint TOPLEFT, \"FixedLabel\", TOPLEFT, -0.5, 0,"
        "  Frame \"TEXT\" \"MovingLabel\" { Width 0.1, Height 0.02,"
        "   SetPoint TOPLEFT, \"GameplayPanel\", TOPLEFT, 0, 0,"
        "   FrameFont \"MasterFont\", 0.013, \"\", Text \"Moving\", }"
        "  Frame \"TEXT\" \"SiblingLabel\" { Width 0.1, Height 0.02,"
        "   SetPoint TOPLEFT, \"MovingLabel\", BOTTOMLEFT, 0, -0.01,"
        "   FrameFont \"MasterFont\", 0.013, \"\", Text \"Sibling\", }"
        " } }");
    frameDef_t *root = UI_FindFrame("MotionRoot");
    T_NOT_NULL(root);
    Cmd_ExecuteString("menu_video");
    test_glue_tick(400);
    captured_text_draws = 0;
    UI_DrawFrame(root);
    T_EQ(captured_text_draws, 3);
    float offset = UI_GlueSideOffset(UI_GLUE_LEFT);
    T_ASSERT(offset < -0.07f);
    T_FEQ(captured_text_rects[0].y, 0.4f, 0.00001f);
    T_FEQ(captured_text_rects[1].y, 0.4f + offset, 0.00001f);
    T_FEQ(captured_text_rects[2].y, 0.43f + offset, 0.00001f);
    rect_t scene = {0, 0, .8f, .6f};
    captured_text_draws = 0;
    UI_DrawFrameInScene(root, &scene);
    T_FEQ(captured_text_rects[1].y, 0.4f, 0.00001f);
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

TEST(menu_fdf, glue_same_panel_screen_navigation_completes) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_main");
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_credits");
    T_ASSERT(UI_GetCurrentScreen() == &creditsMenuScreen);
    Cmd_ExecuteString("menu_main");
    T_ASSERT(UI_GetCurrentScreen() == &mainMenuScreen);
    T_ASSERT(!M_IsTransitioning());

    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    Cmd_ExecuteString("menu_game");
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    T_ASSERT(M_IsTransitioning());
    test_glue_tick(667);
    T_ASSERT(UI_GetCurrentScreen() == &singlePlayerMenuScreen);
    T_ASSERT(!M_IsTransitioning());
    T_STREQ(captured_sprite_anim[0], "SinglePlayer Stand");
    Cmd_ExecuteString("menu_ingame");
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, glue_create_destination_and_live_lan_mode_changes) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_main");
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(667);
    test_glue_tick(1000);
    T_STREQ(captured_sprite_anim[0], "BattlenetCustomCreate Stand");
    T_STREQ(captured_sprite_anim[1], "BattlenetCustom Stand");
    Cmd_ExecuteString("menu_multiplayer");
    test_glue_tick(0);
    T_STREQ(captured_sprite_anim[0], "BattlenetCustomCreate Death@0.0000");
    test_glue_tick(667);
    T_STREQ(captured_sprite_anim[0], "BattlenetCustom Stand");
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(0);
    T_STREQ(captured_sprite_anim[0], "BattlenetCustomCreate Birth@0.0000");
    test_glue_tick(1000);
    T_STREQ(captured_sprite_anim[0], "BattlenetCustomCreate Stand");
    Cmd_ExecuteString("menu_ingame");
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, glue_morph_requests_queue_without_restarting) {
    menuImport_t saved = mi;
    glueDest_t base = { .panel = UI_GLUE_SINGLE_PLAYER }, tab = { .panel = UI_GLUE_SINGLE_PLAYER, .tab = 1 };
    test_glue_setup();
    UI_GotoGluePanel(base, NULL, NULL);
    test_glue_tick(1000);
    UI_GotoGluePanel(tab, NULL, NULL);
    test_glue_tick(500);
    UI_GotoGluePanel(tab, NULL, NULL);
    test_glue_tick(0);
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Morph@0.5000");
    UI_GotoGluePanel(base, NULL, NULL);
    test_glue_tick(0);
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Morph@0.5000");
    test_glue_tick(500);
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Morph Alternate@0.0000");
    test_glue_tick(667);
    T_STREQ(captured_sprite_anim[0], "SinglePlayer Stand");

    UI_GotoGluePanel(tab, NULL, NULL);
    test_glue_tick(500);
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_OPTIONS, .tab = 1 }, NULL, NULL);
    test_glue_tick(500); // Finish the in-flight skirmish Morph before leaving.
    test_glue_tick(667);
    test_glue_tick(1000);
    T_STREQ(captured_sprite_anim[0], "Options Stand Alternate");
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, glue_startup_screen_override_completes_birth) {
    menuImport_t saved = mi;
    test_glue_setup();
    Cmd_ExecuteString("menu_main");
    test_glue_tick(250);
    Cmd_ExecuteString("menu_options");
    T_ASSERT(UI_GetCurrentScreen() == &optionsMenuScreen);
    T_ASSERT(M_IsTransitioning());
    test_glue_tick(999);
    T_ASSERT(M_IsTransitioning());
    test_glue_tick(1);
    T_ASSERT(!M_IsTransitioning());
    T_STREQ(captured_sprite_anim[0], "Options Stand Alternate");
    Cmd_ExecuteString("menu_ingame");
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, glue_nondefault_tabs_exit_before_entering_next) {
    menuImport_t saved = mi;
    test_glue_setup();
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_BATTLENET_CUSTOM, .tab = 1 }, NULL, NULL);
    test_glue_tick(1000);
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_BATTLENET_CUSTOM, .tab = 2 }, NULL, NULL);
    test_glue_tick(0);
    T_STREQ(captured_sprite_anim[0], "BattlenetCustomCreate Death@0.0000");
    test_glue_tick(667);
    T_STREQ(captured_sprite_anim[0], "BattlenetAdvancedOptions Morph@0.0000");
    test_glue_tick(1000);
    T_STREQ(captured_sprite_anim[0], "BattlenetAdvancedOptions Morph@1.0000");
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, glue_retarget_and_close_deliver_only_latest_completion) {
    menuImport_t saved = mi;
    test_glue_setup();
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, NULL, test_glue_changed);
    test_glue_tick(500);
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_OPTIONS, .tab = 1 }, NULL, test_glue_changed);
    test_glue_tick(1000);
    T_EQ(captured_glue_changes, 1);
    T_STREQ(captured_sprite_anim[0], "Options Stand Alternate");
    UI_GotoGluePanel((glueDest_t){ .panel = UI_GLUE_MAIN_MENU }, test_glue_changed, test_glue_changed);
    test_glue_tick(300);
    UI_CloseGluePanel(test_glue_changed);
    test_glue_tick(367);
    T_EQ(captured_glue_changes, 2);
    test_glue_tick(1000);
    T_EQ(captured_glue_changes, 2);
    UI_ResetGlueSceneModels();
    mi = saved;
}

/* The fixture contains only the original MDLX SEQS chunk, not rendering data. */
static void test_glue_sequence_exists(cstring_t anim) {
    void *data = NULL;
    int size = test_fs_read_file("UI\\Glues\\SpriteLayers\\TopLeftPanel.mdx", &data);
    char name[80];
    bool found = false;
    snprintf(name, sizeof(name), "%s", anim);
    char *ratio = strchr(name, '@');
    if (ratio) *ratio = 0;
    T_ASSERT(size >= 12);
    if (size >= 12) {
        uint32_t const *head = data;
        T_EQ(head[0], MAKEFOURCC('M', 'D', 'L', 'X'));
        T_EQ(head[1], MAKEFOURCC('S', 'E', 'Q', 'S'));
        T_EQ(head[2], size - 12);
        mdxSequence_t const *seqs = (mdxSequence_t const *)((uint8_t const *)data + 12);
        FOR_LOOP(i, head[2] / sizeof(*seqs))
            if (!strcmp(name, seqs[i].name)) found = true;
    }
    if (!found) fprintf(stderr, "Test: unauthored glue sequence '%s'\n", name);
    T_ASSERT(found);
    free(data);
}

TEST(menu_fdf, glue_all_tab_sequences_exist_in_authored_model) {
    menuImport_t saved = mi;
    const glueDest_t tabs[] = {
        { .panel = UI_GLUE_SINGLE_PLAYER, .tab = 1 },
        { .panel = UI_GLUE_OPTIONS, .tab = 1 },
        { .panel = UI_GLUE_MULTIPLAYER_PRE_GAME_CHAT, .tab = 1 },
        { .panel = UI_GLUE_BATTLENET_CUSTOM, .tab = 1 },
        { .panel = UI_GLUE_BATTLENET_CUSTOM, .tab = 2 },
    };
    test_glue_setup();
    FOR_LOOP(i, sizeof(tabs) / sizeof(tabs[0])) {
        glueDest_t base = { .panel = tabs[i].panel };
        UI_ResetGlueSceneModels();
        UI_GotoGluePanel(base, NULL, NULL);
        test_glue_tick(1000);
        UI_GotoGluePanel(tabs[i], NULL, NULL);
        test_glue_tick(500);
        test_glue_sequence_exists(captured_sprite_anim[0]);
        test_glue_tick(500);
        test_glue_sequence_exists(captured_sprite_anim[0]);
        UI_GotoGluePanel(base, NULL, NULL);
        test_glue_tick(300);
        test_glue_sequence_exists(captured_sprite_anim[0]);
    }
    UI_ResetGlueSceneModels();
    mi = saved;
}

TEST(menu_fdf, main_menu_edition_button_defers_restart_after_death_frame) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\UI\\EscMenuTemplates.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\DialogWar3.fdf",
        "UI\\FrameDef\\Glue\\MainMenu.fdf",
    };
    menuImport_t saved = mi;
    frameDef_t *root;
    frameDef_t *edition;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.FS_ReadFile = test_fs_read_file;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.Cvar_String = test_cvar_string;
    mi.Cvar_Set = test_cvar_set;
    test_fs_expansion = false;
    hide_expansion_campaign_file = false;
    captured_command[0] = '\0';
    captured_cvar_name[0] = '\0';
    captured_cvar_value[0] = '\0';
    captured_death_sprites = 0;

    T_ASSERT(mainMenuScreen.load());
    mainMenuScreen.init();
    UI_ResetGlueSceneModels();
    UI_GotoGluePanel(mainMenuScreen.glue, NULL, NULL);
    test_glue_tick(1000);
    root = UI_FindFrame("MainMenuFrame");
    edition = root ? UI_FindChildFrame(root, "EditionButton") : NULL;
    if (!require_not_null(root) || !require_not_null(edition)) {
        mi = saved;
        return;
    }
    T_STREQ(edition->OnClick, "menu_edition");

    Cmd_ExecuteString(edition->OnClick);
    T_STREQ(captured_command, "");
    UI_DrawGlueScene();
    T_EQ(captured_death_sprites, 2);
    T_ASSERT(!test_fs_expansion);
    T_STREQ(captured_command, "");
    Cmd_ExecuteString("menu_edition");
    T_STREQ(captured_command, "");
    M_SetActive(true);
    M_Refresh(M_Time() + 667);
    T_ASSERT(test_fs_expansion);
    T_STREQ(captured_cvar_name, "fs_expansion");
    T_STREQ(captured_cvar_value, "1");
    T_STREQ(captured_command, "menu_restart\n");
    mainMenuScreen.shutdown();
    mi = saved;
}

TEST(menu_fdf, main_menu_clones_expansion_switch_when_retail_button_is_absent) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\UI\\EscMenuTemplates.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\DialogWar3.fdf",
        "UI\\FrameDef\\Glue\\MainMenu.fdf",
    };
    menuImport_t saved = mi;
    frameDef_t *root, *edition, *expansion, *single_player;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.FS_ReadFile = test_fs_read_file;
    mi.FS_FreeFile = test_fs_free_file;
    mi.FS_IsArchiveMounted = test_fs_is_archive_mounted;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.Cvar_String = test_cvar_string;
    mi.Cvar_Set = test_cvar_set;
    test_war3x_archive_mounted = true;

    T_ASSERT(mainMenuScreen.load());
    root = UI_FindFrame("MainMenuFrame");
    edition = root ? UI_FindChildFrame(root, "EditionButton") : NULL;
    if (!require_not_null(root) || !require_not_null(edition)) {
        mainMenuScreen.shutdown();
        UI_ResetGlueSceneModels();
        mi = saved;
        test_war3x_archive_mounted = false;
        return;
    }
    UI_FreeFrameTree(edition);
    mainMenuScreen.init();
    expansion = UI_FindChildFrame(root, "OpenRealmExpansionButton");
    single_player = UI_FindChildFrame(root, "SinglePlayerButton");
    if (!require_not_null(expansion) || !require_not_null(single_player)) {
        mainMenuScreen.shutdown();
        UI_ResetGlueSceneModels();
        mi = saved;
        test_war3x_archive_mounted = false;
        return;
    }
    T_STREQ(expansion->OnClick, "menu_edition");
    T_FEQ(single_player->Width, 0.149f, 0.0001f);

    mainMenuScreen.shutdown();
    T_NULL(UI_FindChildFrame(root, "OpenRealmExpansionButton"));
    test_war3x_archive_mounted = false;
    mi = saved;
}

TEST(menu_fdf, main_menu_edition_button_rolls_back_when_tft_data_is_missing) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\UI\\EscMenuTemplates.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\DialogWar3.fdf",
        "UI\\FrameDef\\Glue\\MainMenu.fdf",
    };
    menuImport_t saved = mi;
    frameDef_t *root;

    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.FS_ReadFile = test_fs_read_file;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.Cvar_String = test_cvar_string;
    mi.Cvar_Set = test_cvar_set;
    test_fs_expansion = false;
    hide_expansion_campaign_file = true;
    captured_command[0] = '\0';
    captured_printf[0] = '\0';

    T_ASSERT(mainMenuScreen.load());
    mainMenuScreen.init();
    UI_ResetGlueSceneModels();
    UI_GotoGluePanel(mainMenuScreen.glue, NULL, NULL);
    test_glue_tick(1000);
    root = UI_FindFrame("MainMenuFrame");
    if (!require_not_null(root)) {
        hide_expansion_campaign_file = false;
        mi = saved;
        return;
    }

    Cmd_ExecuteString("menu_edition");
    M_SetActive(true);
    M_Refresh(M_Time() + 667);
    T_ASSERT(!test_fs_expansion);
    T_STREQ(captured_command, "menu_restart\n");
    T_ASSERT(strstr(captured_printf, "The Frozen Throne data is unavailable.") != NULL);

    hide_expansion_campaign_file = false;
    mainMenuScreen.shutdown();
    mi = saved;
}

static void test_single_player_campaign_profile(bool tft) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\SinglePlayerMenu.fdf",
        "UI\\FrameDef\\Glue\\CampaignMenu.fdf",
        "UI\\FrameDef\\Glue\\MapListBox.fdf",
    };
    menuImport_t saved = mi;
    frameDef_t *root;
    frameDef_t *campaign_button;
    frameDef_t *skirmish_button;
    frameDef_t *cancel_button;
    frameDef_t *back_button;
    frameDef_t *campaign_select_frame;
    frameDef_t *mission_select_frame;
    frameDef_t *mission_name;
    frameDef_t *mission_name_header;
    frameDef_t *mission_list_box;
    frameDef_t *difficulty_title;
    frameDef_t *campaign_list_box;
    frameDef_t *human_button;

    hide_expansion_campaign_file = false;
    test_fs_expansion = tft;
    test_campaign_visibility = NULL;
    remove(test_campaign_progress_path);
    load_ui_files(files, sizeof(files) / sizeof(files[0]));

    memset(&mi, 0, sizeof(mi));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    mi.Cvar_String = test_cvar_string;
    mi.Cvar_Set = test_cvar_set;
    mi.FS_ReadFile = test_fs_read_file;
    mi.FS_FreeFile = test_fs_free_file;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.PlayMovie = test_play_movie;
    mi.UserPath = test_user_path;

    if (!singlePlayerMenuScreen.load()) {
        T_ASSERT(false);
        mi = saved;
        return;
    }
    captured_printf[0] = '\0';
    singlePlayerMenuScreen.init();
    if (!tft) T_ASSERT(strstr(captured_printf, "campaign 'Tutorial' has no Background key") != NULL);

    root = UI_FindFrame("SinglePlayerMenu");
    campaign_button = UI_FindFrame("CampaignButton");
    skirmish_button = UI_FindFrame("SkirmishButton");
    cancel_button = UI_FindFrame("CancelButton");
    back_button = UI_FindFrame("BackButton");

    if (!require_not_null(root)) {
        mi = saved;
        return;
    }
    if (!require_not_null(campaign_button)) {
        mi = saved;
        return;
    }
    if (!require_not_null(skirmish_button)) {
        mi = saved;
        return;
    }
    if (!require_not_null(cancel_button)) {
        mi = saved;
        return;
    }
    if (!require_not_null(back_button)) { mi = saved; return; }
    T_ASSERT(!root->hidden);
    T_STREQ(campaign_button->OnClick, "menu_single_player_campaign");
    T_STREQ(skirmish_button->OnClick, "menu_single_player_skirmish");
    T_STREQ(cancel_button->OnClick, "menu_main");
    T_STREQ(back_button->OnClick, "menu_single_player_campaign_back");

    SinglePlayerMenu_ShowCampaign();
    campaign_select_frame = UI_FindFrame("CampaignSelectFrame");
    human_button = UI_FindFrame("HumanButton");
    campaign_list_box = UI_FindFrame("CampaignListBox");

    test_campaign_visibility = "unlocked";
    SinglePlayerMenu_ShowCampaign();
    if (tft) {
        T_ASSERT(sp_row_shows("CampaignListBox", 0, "Sentinels Campaign", "Terror of the Tides", false, 0));
        T_ASSERT(sp_row_blank("CampaignListBox", 1));
    } else {
        /* This fixture's CampaignList excludes Tutorial/Prologue, so only the
         * seeded Human opening campaign can appear in unlocked mode. */
        T_ASSERT(sp_row_shows("CampaignListBox", 0, "Human Campaign", "The Scourge of Lordaeron", false, 0));
        T_ASSERT(sp_row_blank("CampaignListBox", 1));
    }
    test_campaign_visibility = NULL;
    SinglePlayerMenu_ShowCampaign();

    if (!require_not_null(human_button) || !require_not_null(campaign_list_box)) {
        mi = saved;
        return;
    }
    /* Retail-patched clients build the selector at runtime; the static 1.00 rows stay hidden. */
    T_ASSERT(human_button->Parent && human_button->Parent->hidden);
    T_ASSERT(UI_FindFrame("TutorialFrame") && UI_FindFrame("TutorialFrame")->hidden);
    T_ASSERT(!campaign_list_box->hidden);
    T_ASSERT(campaign_list_box->Parent == campaign_select_frame);
    T_FEQ(campaign_list_box->Width, 0.27f, 0.001f);
    T_FEQ(campaign_list_box->Height, 0.315625f, 0.0001f);
    T_FEQ(campaign_list_box->Points.x[FPP_MIN].offset, -0.287f, 0.001f);
    T_FEQ(campaign_list_box->Points.y[FPP_MIN].offset, -0.1274f, 0.0001f);
    /* Four campaigns, each followed by a blank slot: eight of ten slots, centred one slot down. */
    T_FEQ(sp_row("CampaignListBox", 0, "")->Points.y[FPP_MIN].offset, -0.0315625f, 0.0001f);
    T_ASSERT(tft ? sp_row_shows("CampaignListBox", 0, "Sentinels Campaign", "Terror of the Tides", false, 0)
                 : sp_row_shows("CampaignListBox", 0, "Human Campaign", "The Scourge of Lordaeron", false, 0));
    T_ASSERT(sp_row_blank("CampaignListBox", 1));
    T_ASSERT(tft ? sp_row_shows("CampaignListBox", 2, "Alliance Campaign", "Curse of the Blood Elves", false, 1)
                 : sp_row_shows("CampaignListBox", 2, "Undead Campaign", "Path of the Damned", false, 1));
    T_ASSERT(sp_row_blank("CampaignListBox", 7));
    T_ASSERT(sp_row_blank("CampaignListBox", 8));
    sp_row_icon_geometry("CampaignListBox");

    captured_command[0] = '\0';
    Cmd_ExecuteString(tft ? "menu_single_player_campaign_select 1" : "menu_single_player_campaign_select 0");
    T_STREQ(captured_command, "");

    mission_select_frame = UI_FindFrame("MissionSelectFrame");
    mission_name = UI_FindFrame("MissionName");
    mission_name_header = UI_FindFrame("MissionNameHeader");
    mission_list_box = UI_FindFrame("MissionListBox");
    if (!require_not_null(mission_select_frame) ||
        !require_not_null(mission_name) ||
        !require_not_null(mission_name_header) ||
        !require_not_null(mission_list_box)) {
        mi = saved;
        return;
    }
    T_ASSERT(campaign_select_frame->hidden);
    T_ASSERT(!mission_select_frame->hidden);
    T_ASSERT(!mission_list_box->hidden);
    sp_row_icon_geometry("MissionListBox");
    /* Retail shows Human's fourteen rows unscrolled: the mission box has sixteen slots on the same 0.285 centre. */
    T_FEQ(mission_list_box->Height, 16 * 0.0315625f, 0.0001f);
    T_FEQ(mission_list_box->Points.y[FPP_MIN].offset, -0.2852f + 8 * 0.0315625f, 0.0001f);
    T_STREQ(mission_name->Text,
            tft ? "Curse of the Blood Elves" : "The Scourge of Lordaeron");
    T_STREQ(mission_name_header->Text,
            tft ? "Alliance Campaign" : "Human Campaign");
#ifdef BZ_FFMPEG
    /* Intro, blank, Opening, three missions, Ending: seven of sixteen slots, centred 4.5 down. */
    T_FEQ(sp_row("MissionListBox", 0, "")->Points.y[FPP_MIN].offset, -4.5f * 0.0315625f, 0.0001f);
    T_ASSERT(sp_row_shows("MissionListBox", 0, "Introduction",
                          tft ? "Alliance Introduction" : "Human Introduction", true, 0));
    T_ASSERT(sp_row_blank("MissionListBox", 1));
    T_ASSERT(sp_row_shows("MissionListBox", 2, "Cinematic", tft ? "Alliance Opening" : "Human Opening", true, 1));
    T_ASSERT(tft ? sp_row_shows("MissionListBox", 3, "Chapter One", "Misconceptions", false, 2)
                 : sp_row_shows("MissionListBox", 3, "", "The Defense of Strahnbrad", false, 2));
    T_ASSERT(sp_row_shows("MissionListBox", 6, "Cinematic", tft ? "Alliance Ending" : "Human Ending", true, 5));
    captured_movie_path[0] = '\0';
    captured_command[0] = '\0';
    Cmd_ExecuteString(sp_row("MissionListBox", 0, "CameraButton")->OnClick);
    T_STREQ(captured_movie_path,
            tft ? "Movies\\HumanXIntro.mpq" : "Movies\\HumanIntro.mpq");
    T_STREQ(captured_command, "");
#else
    /* Three missions centred in sixteen slots: the column starts 6.5 slots down. */
    T_FEQ(sp_row("MissionListBox", 0, "")->Points.y[FPP_MIN].offset, -6.5f * 0.0315625f, 0.0001f);
    T_ASSERT(tft ? sp_row_shows("MissionListBox", 0, "Chapter One", "Misconceptions", false, 0)
                 : sp_row_shows("MissionListBox", 0, "", "The Defense of Strahnbrad", false, 0));
    T_ASSERT(tft ? sp_row_shows("MissionListBox", 1, "Chapter Two", "A Dark Covenant", false, 1)
                 : sp_row_shows("MissionListBox", 1, "", "Blackrock & Roll", false, 1));
    T_ASSERT(sp_row_blank("MissionListBox", 3));
#endif

    Cmd_ExecuteString(back_button->OnClick);
    T_ASSERT(!campaign_select_frame->hidden);
    T_ASSERT(mission_select_frame->hidden);

    if (!tft) {
        /* Eighteen missions overflow the sixteen slots: the column starts at the top and the wheel scrolls it. */
        float x = 0, y = 0;
        bool found = false;

        SinglePlayerMenu_LaunchCampaign("Scroll");
        singlePlayerMenuScreen.draw();
        T_FEQ(sp_row("MissionListBox", 0, "")->Points.y[FPP_MIN].offset, 0.0f, 0.0001f);
        T_ASSERT(sp_row_shows("MissionListBox", 0, "", "Scroll 0", false, 0));
        T_ASSERT(sp_row_shows("MissionListBox", 15, "", "Scroll 15", false, 15));
        /* The fixture CampaignMenu has no size, so the box may hang off its corner at negative coordinates. */
        for (float fy = -1.0f; fy < 1.0f && !found; fy += 0.005f)
            for (float fx = -1.0f; fx < 1.0f && !found; fx += 0.005f)
                if (UI_FrameContainsPoint(mission_list_box, fx, fy)) { x = fx; y = fy; found = true; }
        T_ASSERT(found);
        T_ASSERT(!singlePlayerMenuScreen.scroll(x, y, 0));
        T_ASSERT(singlePlayerMenuScreen.scroll(x, y, -1));
        T_ASSERT(sp_row_shows("MissionListBox", 0, "", "Scroll 1", false, 1));
        FOR_LOOP(i, 5) singlePlayerMenuScreen.scroll(x, y, -1);
        T_ASSERT(sp_row_shows("MissionListBox", 0, "", "Scroll 2", false, 2));
        T_ASSERT(sp_row_shows("MissionListBox", 15, "", "Scroll 17", false, 17));
        FOR_LOOP(i, 5) singlePlayerMenuScreen.scroll(x, y, 1);
        T_ASSERT(sp_row_shows("MissionListBox", 0, "", "Scroll 0", false, 0));
        Cmd_ExecuteString(back_button->OnClick);
        T_ASSERT(!campaign_select_frame->hidden);
    }

    captured_cvar_name[0] = '\0';
    captured_cvar_value[0] = '\0';
    Cmd_ExecuteString("menu_single_player_difficulty 2");
    T_STREQ(captured_cvar_name, "wc3_campaign_difficulty");
    T_STREQ(captured_cvar_value, "2");
    difficulty_title = UI_FindFrame("CampaignPopupMenuTitleTextTemplate");
    if (difficulty_title) {
        T_STREQ(difficulty_title->Text, UI_GetString("HARD"));
    }

    {
        wc3CampaignProgress_t progress;
        uint32_t const edition = tft ? WC3_CAMPAIGN_EDITION_TFT : WC3_CAMPAIGN_EDITION_ROC;
        wc3CampaignProgressKey_t const undead = MAKE(wc3CampaignProgressKey_t,
                                                      .edition = edition,
                                                      .campaign = 2);
        wc3CampaignProgressKey_t const human02 = MAKE(wc3CampaignProgressKey_t,
                                                       .edition = edition,
                                                       .campaign = 1,
                                                       .mission = 1);

        wc3_campaign_progress_init(&progress);
        T_ASSERT(wc3_campaign_progress_set_campaign(&progress, undead, true));
        T_ASSERT(wc3_campaign_progress_set_mission(&progress, human02, true));
        T_ASSERT(wc3_campaign_progress_complete_mission(&progress, human02, 2));
        T_ASSERT(wc3_campaign_progress_save(test_campaign_progress_path, &progress));
    }
    test_campaign_visibility = "unlocked";
    SinglePlayerMenu_ShowCampaign();
    /* Two campaigns plus their blanks: four slots centred three down, as in the retail fresh-profile capture. */
    T_FEQ(sp_row("CampaignListBox", 0, "")->Points.y[FPP_MIN].offset, -3.0f * 0.0315625f, 0.0001f);
    T_ASSERT(tft ? sp_row_shows("CampaignListBox", 0, "Alliance Campaign", "Curse of the Blood Elves", false, 0)
                 : sp_row_shows("CampaignListBox", 0, "Human Campaign", "The Scourge of Lordaeron", false, 0));
    T_ASSERT(sp_row_blank("CampaignListBox", 1));
    T_ASSERT(tft ? sp_row_shows("CampaignListBox", 2, "Scourge Campaign", "Legacy of the Damned", false, 1)
                 : sp_row_shows("CampaignListBox", 2, "Undead Campaign", "Path of the Damned", false, 1));
    T_ASSERT(sp_row_blank("CampaignListBox", 4));

    Cmd_ExecuteString("menu_single_player_campaign_select 0");
    {
        char completed_name[256];
        snprintf(completed_name, sizeof(completed_name), "%s (%s)",
                 tft ? "A Dark Covenant" : "Blackrock & Roll", UI_GetString("HARD"));
#ifdef BZ_FFMPEG
    T_ASSERT(tft ? sp_row_shows("MissionListBox", 4, "Chapter Two", completed_name, false, 3)
                 : sp_row_shows("MissionListBox", 4, "", completed_name, false, 3));
#else
    T_ASSERT(tft ? sp_row_shows("MissionListBox", 0, "Chapter One", "Misconceptions", false, 0)
                 : sp_row_shows("MissionListBox", 0, "", "The Defense of Strahnbrad", false, 0));
    T_ASSERT(tft ? sp_row_shows("MissionListBox", 1, "Chapter Two", completed_name, false, 1)
                 : sp_row_shows("MissionListBox", 1, "", completed_name, false, 1));
    T_ASSERT(sp_row_blank("MissionListBox", 2));
#endif
    }

    captured_command[0] = '\0';
    captured_cvar_name[0] = '\0';
    captured_cvar_value[0] = '\0';
#ifdef BZ_FFMPEG
    Cmd_ExecuteString("menu_single_player_mission_select 3");
#else
    Cmd_ExecuteString("menu_single_player_mission_select 1");
#endif
    T_STREQ(captured_cvar_name, "");
    T_STREQ(captured_cvar_value, "");
    T_STREQ(captured_command,
            tft
                ? "map \"Maps\\FrozenThrone\\Campaign\\HumanX02.w3x\""
                : "map \"Maps\\Campaign\\Human02.w3m\"");

    remove(test_campaign_progress_path);
    hide_expansion_campaign_file = false;
    test_fs_expansion = false;
    test_campaign_visibility = NULL;
    mi = saved;
}

TEST(menu_fdf, single_player_screen_loads_roc_campaigns) {
    test_single_player_campaign_profile(false);
}

TEST(menu_fdf, single_player_screen_loads_tft_campaigns) {
    test_single_player_campaign_profile(true);
}

TEST(menu_fdf, campaign_return_shortcut_loads_campaign_data_after_gameplay) {
    menuImport_t saved = mi;
    bool saved_expansion = test_fs_expansion;
    bool saved_skip_transitions = test_skip_menu_transitions;

    test_glue_setup();
    test_map = "Maps\\Campaign\\NightElf07.w3m";
    test_fs_expansion = false;
    test_skip_menu_transitions = true;
    test_campaign_visibility = NULL;
    test_campaign_strings_read_count = 0;
    remove(test_campaign_progress_path);
    mi.FS_ReadFile = test_campaign_strings_fs_read;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cvar_String = test_cvar_string;
    mi.Cvar_Register = test_cvar_register;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.GetRenderer = test_get_renderer;
    mi.UserPath = test_user_path;

    M_Init();
    T_NULL(UI_GetCurrentScreen()); /* Gameplay startup leaves no frontend screen initialized. */
    Cmd_ExecuteString("menu_single_player_campaign_night_elf");
    T_ASSERT(UI_GetCurrentScreen() == &singlePlayerMenuScreen);
    T_EQ(test_campaign_strings_read_count, 1);
    if (UI_FindFrame("MissionName"))
        T_STREQ(UI_FindFrame("MissionName")->Text, "Eternity's End");
    else
        T_ASSERT(false);
    T_ASSERT(UI_FindFrame("MissionSelectFrame") && !UI_FindFrame("MissionSelectFrame")->hidden);

    Cmd_ExecuteString("menu_single_player_campaign_back");
    T_ASSERT(UI_FindFrame("CampaignSelectFrame") && !UI_FindFrame("CampaignSelectFrame")->hidden);
    T_ASSERT(sp_row_shows("CampaignListBox", 0, "Human Campaign", "The Scourge of Lordaeron", false, 0));
    T_ASSERT(sp_row_shows("CampaignListBox", 6, "Night Elf Campaign", "Eternity's End", false, 3));
    T_EQ(test_campaign_strings_read_count, 1);

    M_Shutdown();
    test_map = "";
    remove(test_campaign_progress_path);
    test_fs_expansion = saved_expansion;
    test_skip_menu_transitions = saved_skip_transitions;
    mi = saved;
}

TEST(menu_fdf, campaign_backdrops_play_birth_before_stand) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\SinglePlayerMenu.fdf",
        "UI\\FrameDef\\Glue\\CampaignMenu.fdf",
        "UI\\FrameDef\\Glue\\MapListBox.fdf",
    };
    menuImport_t saved = mi;
    char expected_stand[32];

    test_glue_setup();
    load_ui_files(files, sizeof(files) / sizeof(files[0]));
    mi.Printf = test_ui_printf;
    test_command_imports();
    mi.GetRenderer = test_get_renderer;
    mi.Cvar_String = test_cvar_string;
    mi.FS_ReadFile = test_fs_read_file;
    mi.FS_FreeFile = test_fs_free_file;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.UserPath = test_user_path;
    test_fs_expansion = false;
    test_campaign_visibility = NULL;
    remove(test_campaign_progress_path);

    T_ASSERT(singlePlayerMenuScreen.load());
    singlePlayerMenuScreen.init();
    SinglePlayerMenu_ShowCampaign();
    captured_entity_anim[0] = '\0';
    singlePlayerMenuScreen.draw();
    T_STREQ(captured_entity_anim, "Birth@0.0000");

    M_SetActive(true);
    M_Refresh(M_Time() + 500);
    singlePlayerMenuScreen.draw();
    T_STREQ(captured_entity_anim, "Birth@0.5000");
    T_EQ(captured_glue_view.deltaTime, 500);
    T_ASSERT(captured_glue_view.rdflags & RDF_ISOLATED_PARTICLES);
    M_Refresh(M_Time() + 500);
    singlePlayerMenuScreen.draw();
    snprintf(expected_stand, sizeof(expected_stand), "Stand@%.4f",
             (float)(M_Time() % 1000) / 1000.0f);
    T_STREQ(captured_entity_anim, expected_stand);
    M_Refresh(M_Time() + 250);
    singlePlayerMenuScreen.draw();
    snprintf(expected_stand, sizeof(expected_stand), "Stand@%.4f",
             (float)(M_Time() % 1000) / 1000.0f);
    T_STREQ(captured_entity_anim, expected_stand);

    Cmd_ExecuteString("menu_single_player_campaign_orc");
    singlePlayerMenuScreen.draw();
    T_STREQ(captured_entity_anim, "Birth@0.0000");
    M_Refresh(M_Time() + 500);
    singlePlayerMenuScreen.draw();
    T_STREQ(captured_entity_anim, "Birth@0.5000");
    M_Refresh(M_Time() + 500);
    singlePlayerMenuScreen.draw();
    snprintf(expected_stand, sizeof(expected_stand), "Stand@%.4f",
             (float)(M_Time() % 1000) / 1000.0f);
    T_STREQ(captured_entity_anim, expected_stand);

    test_skip_menu_transitions = true;
    Cmd_ExecuteString("menu_single_player_campaign_human");
    singlePlayerMenuScreen.draw();
    snprintf(expected_stand, sizeof(expected_stand), "Stand@%.4f",
             (float)(M_Time() % 1000) / 1000.0f);
    T_STREQ(captured_entity_anim, expected_stand);
    test_skip_menu_transitions = false;

    remove(test_campaign_progress_path);
    mi = saved;
}

TEST(menu_fdf, campaign_backdrops_use_authored_fog_and_reset_between_scenes) {
    cstring_t files[] = {
        "UI\\FrameDef\\GlobalStrings.fdf",
        "UI\\FrameDef\\Glue\\StandardTemplates.fdf",
        "UI\\FrameDef\\Glue\\SinglePlayerMenu.fdf",
        "UI\\FrameDef\\Glue\\CampaignMenu.fdf",
        "UI\\FrameDef\\Glue\\MapListBox.fdf",
    };
    menuImport_t saved = mi;
    bool saved_expansion = test_fs_expansion;

    FOR_LOOP(edition, 2) {
        test_glue_setup();
        load_ui_files(files, sizeof(files) / sizeof(files[0]));
        mi.GetRenderer = test_get_renderer;
        mi.MemAlloc = test_ui_mem_alloc;
        mi.MemFree = test_ui_mem_free;
        test_fs_expansion = edition != 0;
        T_ASSERT(singlePlayerMenuScreen.load());
        singlePlayerMenuScreen.init();
        SinglePlayerMenu_ShowCampaign();
        if (!edition) {
            SinglePlayerMenu_LaunchCampaign("Tutorial");
            singlePlayerMenuScreen.draw();
            T_ASSERT(captured_glue_view.fogEnable);
            T_FEQ(captured_glue_view.fogStart, 17, .001f);
            T_FEQ(captured_glue_view.fogEnd, 2017, .001f);
            T_FEQ(captured_glue_view.fogColor.x, 3 / 255.0f, .001f);
            T_FEQ(captured_glue_view.fogColor.y, 53 / 255.0f, .001f);
            T_FEQ(captured_glue_view.fogColor.z, 79 / 255.0f, .001f);
            T_ASSERT(!(captured_glue_view.rdflags & RDF_NOFOG));
        }
        SinglePlayerMenu_LaunchCampaign("Human");
        singlePlayerMenuScreen.draw();
        T_ASSERT(captured_glue_view.fogEnable);
        T_FEQ(captured_glue_view.fogStart, edition ? 23 : 19, .001f);
        T_FEQ(captured_glue_view.fogEnd, edition ? 9023 : 9019, .001f);
        T_FEQ(captured_glue_view.fogColor.z, (edition ? 57 : 55) / 255.0f, .001f);
        SinglePlayerMenu_LaunchCampaign("Orc");
        singlePlayerMenuScreen.draw();
        T_ASSERT(!captured_glue_view.fogEnable);
        SinglePlayerMenu_LaunchCampaign("Human");
        singlePlayerMenuScreen.draw();
        T_ASSERT(captured_glue_view.fogEnable);
        T_FEQ(captured_glue_view.fogStart, edition ? 23 : 19, .001f);
        singlePlayerMenuScreen.shutdown();
    }
    test_fs_expansion = saved_expansion;
    mi = saved;
}

static char const *utf16le_src_ascii;
static int utf16le_fs_read(cstring_t file_name, void **buf) {
    char const *src = utf16le_src_ascii;
    size_t len = strlen(src);
    /* Encode as UTF-16 LE: BOM (FF FE) then each ASCII char as two bytes. */
    size_t out_size = 2 + len * 2;
    unsigned char *data = malloc(out_size + 2);
    if (!data) return -1;
    data[0] = 0xFF; data[1] = 0xFE;
    for (size_t i = 0; i < len; i++) {
        data[2 + i * 2]     = (unsigned char)src[i];
        data[2 + i * 2 + 1] = 0x00;
    }
    data[out_size]     = 0;
    data[out_size + 1] = 0;
    *buf = data;
    (void)file_name;
    return (int)out_size;
}

static void utf16le_fs_free(void *buf) { free(buf); }

TEST(menu_fdf, utf16le_fdf_is_parsed_correctly) {
    menuImport_t saved = mi;
    frameDef_t *frame;

    reset_ui_state();
    UI_ClearTemplates();

    utf16le_src_ascii =
        "/* UTF-16 LE block comment at file start */\n"
        "// UTF-16 LE line comment\n"
        "Frame \"BACKDROP\" \"UTF16Frame\" {\n"
        "    Width 0.75,\n"
        "    Height 0.50,\n"
        "}\n";

    memset(&mi, 0, sizeof(mi));
    mi.FS_ReadFile = utf16le_fs_read;
    mi.FS_FreeFile = utf16le_fs_free;
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    mi.ImageIndex = fake_image_index;
    mi.FontIndex = test_font_index;
    mi.Printf = test_ui_printf;
    test_command_imports();

    UI_ParseFDF("utf16le_test.fdf");
    mi = saved;

    frame = UI_FindFrame("UTF16Frame");
    if (!require_not_null(frame)) return;
    T_EQ(frame->Type, FT_BACKDROP);
    T_FEQ(frame->Width, 0.75f, 0.01f);
    T_FEQ(frame->Height, 0.50f, 0.01f);
}

/* Parsing a template must not fetch art that an instantiated frame overrides. */
TEST(menu_fdf, unused_template_texture_stays_unloaded) {
    reset_ui_state();
    parse_fdf("template_art.fdf",
              "Frame \"BACKDROP\" \"Template\" { BackdropBackground \"Unused.blp\", }"
              "Frame \"BACKDROP\" \"Panel\" INHERITS \"Template\" { BackdropBackground \"Used.blp\", }");
    frameDef_t *panel = UI_FindFrame("Panel");
    if (!require_not_null(panel)) return;
    T_EQ(fake_texture_id, 0);
    T_NOT_NULL(UI_GetTexture(panel->Backdrop.Background));
    T_STREQ(captured_image_path, "Used.blp");
    T_EQ(fake_texture_id, 1);
    T_NOT_NULL(UI_GetTexture(UI_FindFrame("Template")->Backdrop.Background));
    T_STREQ(captured_image_path, "Unused.blp"); /* A real consumer still reaches the renderer's diagnostic path. */
    T_EQ(fake_texture_id, 2);
    T_NULL(UI_GetTexture(0)); T_NULL(UI_GetTexture(1024)); T_NULL(UI_GetTexture(50));
}

static int test_theme_read(cstring_t name, void **buf) {
    cstring_t text = "[Default]\nBackground=Default.blp\n[Human]\nBackground=Human.blp\nConsoleTexture05=Custom05.blp\n";
    (void)name; *buf = strdup(text); return (int)strlen(text);
}

static int test_versioned_theme_read(cstring_t name, void **buf) {
    cstring_t text =
        "[Default]\n"
        "GlueSpriteLayerBackground_V0=RocBackground.mdl\n"
        "GlueSpriteLayerBackground_V1=TftBackground.mdl\n"
        "GlueSpriteLayerTopLeft_V0=RocTopLeft.mdl\n"
        "GlueSpriteLayerTopLeft_V1=TftTopLeft.mdl\n"
        "CampaignFile_V0=UI\\CampaignStrings.txt\n"
        "CampaignFile_V1=UI\\CampaignStrings_exp.txt\n"
        "MainMenuLogo=SharedLogo.mdl\n"
        "MainMenuLogo_V0=RocLogo.mdl\n"
        "MainMenuLogo_V1=TftLogo.mdl\n"
        "OnlyTft_V1=TftOnly.mdl\n";
    (void)name; *buf = strdup(text); return (int)strlen(text);
}

TEST(menu_fdf, versioned_theme_keys_follow_expansion_edition) {
    menuImport_t saved = mi;

    reset_ui_state();
    mi.FS_ReadFile = test_versioned_theme_read;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cvar_String = test_cvar_string;
    UI_LoadTheme("UI\\war3skins.txt");

    test_fs_expansion = false;
    T_STREQ(Theme_String("GlueSpriteLayerBackground", "Default"), "RocBackground.mdl");
    T_STREQ(Theme_String("GlueSpriteLayerTopLeft", "Default"), "RocTopLeft.mdl");
    T_STREQ(Theme_String("CampaignFile", "Default"), "UI\\CampaignStrings.txt");

    test_fs_expansion = true;
    T_STREQ(Theme_String("GlueSpriteLayerBackground", "Default"), "TftBackground.mdl");
    T_STREQ(Theme_String("GlueSpriteLayerTopLeft", "Default"), "TftTopLeft.mdl");
    T_STREQ(Theme_String("CampaignFile", "Default"), "UI\\CampaignStrings_exp.txt");

    test_fs_expansion = false;
    UI_ClearTheme();
    mi = saved;
}

TEST(menu_fdf, unversioned_theme_key_precedes_edition_variant) {
    menuImport_t saved = mi;

    reset_ui_state();
    mi.FS_ReadFile = test_versioned_theme_read;
    mi.FS_FreeFile = test_fs_free_file;
    mi.Cvar_String = test_cvar_string;
    UI_LoadTheme("UI\\war3skins.txt");

    test_fs_expansion = false;
    T_STREQ(Theme_String("MainMenuLogo", "Default"), "SharedLogo.mdl");
    test_fs_expansion = true;
    T_STREQ(Theme_String("MainMenuLogo", "Default"), "SharedLogo.mdl");

    test_fs_expansion = false;
    T_STREQ(Theme_String("OnlyTft", "Default"), "OnlyTft");

    UI_ClearTheme();
    mi = saved;
}

TEST(menu_fdf, deferred_texture_cache_uses_menu_theme) {
    menuImport_t saved = mi;
    reset_ui_state();
    mi.FS_ReadFile = test_theme_read; mi.FS_FreeFile = test_fs_free_file;
    UI_LoadTheme("UI\\war3skins.txt");
    uint32_t index = UI_LoadTexture("Background", true);
    T_EQ(UI_LoadTexture("Background", true), index);
    T_EQ(fake_texture_id, 0);
    T_NOT_NULL(UI_GetTexture(index));
    T_STREQ(captured_image_path, "Default.blp");
    T_EQ(texture_releases, 0); T_EQ(fake_texture_id, 1);
    T_NOT_NULL(UI_GetTexture(index)); T_EQ(fake_texture_id, 1);
    T_STREQ(Theme_String("Background", "Human"), "Human.blp");
    UI_ClearTheme(); mi = saved;
}

static uint32_t menu_test_refreshes, menu_test_connected;
static void test_lan_refresh(void) { menu_test_refreshes++; }
static uint32_t test_lan_count(void) { return 1; }
static void test_lan_connect(uint32_t index) { menu_test_connected = index; }
static bool test_lan_server(uint32_t index, menuLanGame_t *out) {
    *out = (menuLanGame_t){ .hostname = "Fixture game", .mapname = "Maps\\Melee\\TwinRivers.w3m", .maxPlayers = 2 };
    return index == 0;
}
static int test_menu_map_list(cstring_t path, cstring_t ext, string_t out, int size) {
    cstring_t map = !strcmp(ext, ".w3m") ? "Maps\\Melee\\TwinRivers.w3m" : "Maps\\FrozenThrone\\TwinRivers.w3x";
    (void)path;
    snprintf(out, size, "%s", map);
    return 1;
}

static int test_menu_map_list_with_sidecar(cstring_t path, cstring_t ext, string_t out, int size) {
    size_t used;

    (void)path;
    if (strcmp(ext, ".w3m")) {
        return 0;
    }
    snprintf(out, size, "%s", "Maps\\Melee\\._TwinRivers.w3m");
    used = strlen(out) + 1;
    snprintf(out + used, size - used, "%s", "Maps\\Melee\\TwinRivers.w3m");
    return 2;
}

/* AppleDouble sidecars have no W3I, so they sort first and used to be the
 * first clickable row; the real map must become index zero instead. */
TEST(menu_fdf, sidecar_map_files_are_not_listed) {
    menuImport_t saved = mi;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_with_sidecar;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_lan_refresh");
    Cmd_ExecuteString("menu_lan_select 0");
    Cmd_ExecuteString("menu_lan_open");
    Cmd_ExecuteString("menu_lan_select 1"); /* row 0 is "[..]" */
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Melee\\TwinRivers.w3m");
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* Localized Blizzard maps start their war3map.wts with the UTF-8 BOM re-encoded through CP1250, which hid
 * STRING 0 (the map name) and left the raw TRIGSTR_000 in the list. */
TEST(menu_fdf, map_strings_survive_mangled_bom) {
    menuImport_t saved = mi;
    char mangled[] = "\xC4\x8F\xC2\xBB\xC5\xBCSTRING 0\r\n{\r\nGrabie\xC5\xBC\r\n}\r\n\r\nSTRING 1\r\n{\r\n1na1\r\n}\r\n";
    char real[] = "\xEF\xBB\xBFSTRING 0\r\n{\r\nName\r\n}\r\n";
    mapInfo_t info;
    char out[64];

    memset(&mi, 0, sizeof(mi));
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;

    memset(&info, 0, sizeof(info));
    UI_ParseTrigStrings(mangled, &info);
    UI_ResolveMapInfoString(&info, "TRIGSTR_000", out, sizeof(out));
    T_STREQ(out, "Grabie\xC5\xBC");
    UI_ResolveMapInfoString(&info, "TRIGSTR_001", out, sizeof(out));
    T_STREQ(out, "1na1");
    UI_FreeMapInfo(&info);

    memset(&info, 0, sizeof(info));
    UI_ParseTrigStrings(real, &info);
    UI_ResolveMapInfoString(&info, "TRIGSTR_000", out, sizeof(out));
    T_STREQ(out, "Name");
    UI_FreeMapInfo(&info);
    mi = saved;
}

static char const test_world_edit_strings[] =
    "\xEF\xBB\xBF[WorldEditStrings]\r\nWESTRING_MAPSIZE_TINY=Bardzo ma\xC5\x82""a\r\n"
    "WESTRING_MAPSIZE_LARGE=Du\xC5\xBC""a\r\nWESTRING_LOCALE_LORDAERON_WINTER=Zima Lordaeronu\r\n";

static int test_world_edit_read(cstring_t path, void **out) {
    if (strcmp(path, "UI\\WorldEditGameStrings.txt")) {
        *out = NULL;
        return -1;
    }
    *out = (void *)test_world_edit_strings;
    return (int)sizeof(test_world_edit_strings) - 1;
}

static void test_world_edit_free(handle_t data) { (void)data; }

/* Size and tileset labels come from the localized string table; missing keys fall back to English. */
TEST(menu_fdf, map_size_and_tileset_use_localized_strings) {
    menuImport_t saved = mi;

    memset(&mi, 0, sizeof(mi));
    mi.MemAlloc = test_ui_mem_alloc;
    mi.MemFree = test_ui_mem_free;
    UI_ClearWorldEditStrings();
    T_STREQ(UI_MapSizeName(96, 96), "Small"); /* no table loaded yet: English fallback */
    UI_ClearWorldEditStrings();

    mi.FS_ReadFile = test_world_edit_read;
    mi.FS_FreeFile = test_world_edit_free;
    T_STREQ(UI_MapSizeName(64, 64), "Bardzo ma\xC5\x82""a");
    T_STREQ(UI_MapSizeName(96, 96), "Small"); /* key absent from the table */
    T_STREQ(UI_MapSizeName(160, 160), "Du\xC5\xBC""a");
    T_STREQ(UI_MapSizeName(192, 192), "Huge");
    T_STREQ(UI_MapSizeName(256, 256), "Epic");
    T_STREQ(UI_MapTilesetName('W'), "Zima Lordaeronu");
    T_STREQ(UI_MapTilesetName('J'), "Dalaran Ruins");
    T_NULL(UI_MapTilesetName('?'));
    UI_ClearWorldEditStrings();
    mi = saved;
}

/* Map descriptions use CRLF; a lone CR draws as a missing glyph. */
TEST(menu_fdf, map_info_text_normalizes_line_breaks) {
    char text[] = "One\r\nTwo\rThree\tFour\nFive";

    UI_SanitizeMapInfoText(text);
    T_STREQ(text, "One\nTwo\nThree Four\nFive");
}

static int test_menu_map_list_folders(cstring_t path, cstring_t ext, string_t out, int size) {
    static cstring_t const files[] = {
        "Maps\\Zeta.w3m", "Maps\\Alpha.w3m", "Maps\\Download\\Inner.w3m", "Maps\\Download\\Deep\\Leaf.w3m",
    };
    size_t used = 0;
    int count = 0;

    (void)path;
    if (!strcmp(ext, ".w3x")) {
        snprintf(out, size, "%s", "Maps\\Hidden.w3x");
        return 1;
    }
    if (strcmp(ext, ".w3m")) {
        return 0;
    }
    for (uint32_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        used += (size_t)snprintf(out + used, size - used, "%s", files[i]) + 1;
        count++;
    }
    return count;
}

/* Folders come first, Enter opens them, "[..]" returns and re-selects the folder that was left. */
TEST(menu_fdf, map_list_browses_folders) {
    menuImport_t saved = mi;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_folders;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_lan_refresh");
    /* Root: the Download folder, then maps; the first map is selected by default. */
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Alpha.w3m");
    /* Reign of Chaos hides the .w3x map: the root holds only Download, Alpha and Zeta. */
    Cmd_ExecuteString("menu_lan_select 2");
    Cmd_ExecuteString("menu_lan_select 3"); /* out of range, ignored */
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Zeta.w3m");
    Cmd_ExecuteString("menu_lan_select 0");
    T_NULL(LAN_SelectedMapPath());
    Cmd_ExecuteString("menu_lan_open");
    /* Download: "[..]" is selected, then folder Deep, then the map. */
    T_NULL(LAN_SelectedMapPath());
    Cmd_ExecuteString("menu_lan_select 2");
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Download\\Inner.w3m");
    Cmd_ExecuteString("menu_lan_select 1");
    Cmd_ExecuteString("menu_lan_open");
    Cmd_ExecuteString("menu_lan_select 1");
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Download\\Deep\\Leaf.w3m");
    Cmd_ExecuteString("menu_lan_select 0");
    Cmd_ExecuteString("menu_lan_open"); /* up to Download, Deep selected */
    Cmd_ExecuteString("menu_lan_select 0");
    Cmd_ExecuteString("menu_lan_open"); /* up to the root, Download selected */
    T_NULL(LAN_SelectedMapPath());
    Cmd_ExecuteString("menu_lan_select 1");
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Alpha.w3m");
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* The single-player custom game is one screen: picking a map in the list stays local, nothing is published. */
TEST(menu_fdf, skirmish_screen_follows_map_list_selection) {
    menuImport_t saved = mi;
    frameDef_t *start;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_folders;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    captured_command[0] = '\0';
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    /* The first map of the root is selected by default. */
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Alpha.w3m");
    start = UI_FindFrame("StartGameButton");
    T_NOT_NULL(start);
    Cmd_ExecuteString("menu_lan_select 2");
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Zeta.w3m");
    T_NULL(strstr(captured_command, "lobby_"));
    /* Return accepts the selected map and Escape cancels, as in the original client. */
    captured_command[0] = '\0';
    T_ASSERT(LAN_MapListKeyEvent(13));
    T_ASSERT(strstr(captured_command, "menu_game_setup_start") != NULL);
    captured_command[0] = '\0';
    gameSetupScreen.key_event(27, true);
    T_ASSERT(strstr(captured_command, "menu_game") != NULL);
    /* Home, End, PageUp and PageDown move the selection by rows (five rows are visible here). */
    T_ASSERT(LAN_MapListKeyEvent(146));
    T_NULL(LAN_SelectedMapPath());
    T_ASSERT(LAN_MapListKeyEvent(147));
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Zeta.w3m");
    T_ASSERT(LAN_MapListKeyEvent(144));
    T_NULL(LAN_SelectedMapPath());
    T_ASSERT(LAN_MapListKeyEvent(145));
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Zeta.w3m");
    /* A folder row has no map: nothing can be started. */
    Cmd_ExecuteString("menu_lan_select 0");
    T_NULL(LAN_SelectedMapPath());
    T_ASSERT(start->disabled);
    Cmd_ExecuteString("menu_lan_open");
    Cmd_ExecuteString("menu_lan_select 2");
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Download\\Inner.w3m");
    T_ASSERT(!start->disabled);
    /* Leaving and reopening starts again at the root with the first map and its lobby. */
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    captured_command[0] = '\0';
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Alpha.w3m");
    T_NULL(strstr(captured_command, "lobby_"));
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

static int test_menu_map_list_transport(cstring_t path, cstring_t ext, string_t out, int size) {
    (void)path;
    if (strcmp(ext, ".w3m")) {
        return 0;
    }
    snprintf(out, size, "%s", "Maps\\Transport.w3m");
    return 1;
}

/* A connect target left by a remote lobby must not lock the solo screen in guest mode. */
TEST(menu_fdf, skirmish_ignores_stale_connect_target) {
    menuImport_t saved = mi;
    frameDef_t *start;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_folders;
    mi.Cvar_Set = test_cvar_set;
    mi.Cvar_String = test_cvar_string;
    snprintf(test_connect_target, sizeof(test_connect_target), "192.0.2.1");
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    T_EQ(test_connect_target[0], '\0');
    start = UI_FindFrame("StartGameButton");
    T_NOT_NULL(start);
    T_ASSERT(!start->disabled);
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* Slots come from the real map; choosing the loaded map again and a lobby echo of that map change nothing. */
TEST(menu_fdf, skirmish_keeps_slot_edits_over_reselect_and_lobby_echo) {
    menuImport_t saved = mi;
    lobbyState_t echo = {
        .active = true, .map_path = "Maps\\Transport.w3m", .slot_count = 2,
        .slots = {
            { .visible = true, .type = LOBBY_SLOT_HUMAN, .map_player = 0 },
            { .visible = true, .type = LOBBY_SLOT_OPEN, .map_player = 1, .race = 3, .team = 4, .color = 7 },
        },
    };
    unsigned slot, visible, player, type, race, team, color;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_transport;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Transport.w3m");
    GameSetup_SetSlotType(1, LOBBY_SLOT_COMPUTER);
    Cmd_ExecuteString("menu_lan_select 0"); /* the row of the map that is already loaded */
    GameSetup_UpdateLobbySetup(&echo);     /* a stale echo of the same map */
    captured_command[0] = '\0';
    T_ASSERT(GameSetup_StartGame());
    T_ASSERT(strstr(captured_command, "lobby_slot 1 ") != NULL);
    T_EQ(sscanf(strstr(captured_command, "lobby_slot 1 "), "lobby_slot %u %u %u %u %u %u %u",
                &slot, &visible, &player, &type, &race, &team, &color), 7);
    T_EQ(type, LOBBY_SLOT_COMPUTER);
    T_ASSERT(race != 3 && team != 4 && color != 7);
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* Lobby packets only matter on the lobby screen or in the LAN/online flow, not in the solo menus. */
TEST(menu_fdf, stale_lobby_echo_does_not_open_setup_from_solo_menu) {
    menuImport_t saved = mi;
    lobbyState_t echo = { .active = true, .map_path = "Maps\\Transport.w3m", .slot_count = 1 };
    menuExport_t api;

    test_glue_setup();
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() != NULL);
    api = M_GetAPI(mi);
    api.UpdateLobbySetup(&echo);
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() != &gameSetupScreen);
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* A guest that connected from the LAN browser, or at startup from the main menu, still follows the lobby. */
TEST(menu_fdf, lobby_echo_takes_a_connected_guest_to_the_setup_screen) {
    menuImport_t saved = mi;
    lobbyState_t echo = {
        .active = true, .map_path = "Maps\\Transport.w3m", .slot_count = 2,
        .slots = { { .visible = true, .type = LOBBY_SLOT_HUMAN }, { .visible = true, .type = LOBBY_SLOT_OPEN, .map_player = 1 } },
    };
    menuExport_t api;

    FOR_LOOP(from_browser, 2) {
        test_glue_setup();
        mi.Cvar_Set = test_cvar_set;
        mi.Cvar_String = test_cvar_string;
        mi.LAN_RefreshServers = test_lan_refresh;
        mi.LAN_NumServers = test_lan_count;
        mi.LAN_Server = test_lan_server;
        mi.LAN_ConnectServer = test_lan_connect;
        snprintf(test_connect_target, sizeof(test_connect_target), "192.0.2.1");
        Cmd_ExecuteString("menu_main");
        test_glue_tick(667);
        test_glue_tick(1000);
        T_NOT_NULL(UI_GetCurrentScreen());
        if (from_browser) {
            Cmd_ExecuteString("menu_joinserver");
            test_glue_tick(1000);
            T_ASSERT(UI_GetCurrentScreen() == &lanJoinScreen);
        } else {
            T_ASSERT(UI_GetCurrentScreen() != &lanJoinScreen);
        }
        api = M_GetAPI(mi);
        api.UpdateLobbySetup(&echo);
        test_glue_tick(667);
        test_glue_tick(1000);
        T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
        Cmd_ExecuteString("menu_ingame");
        mi = saved;
    }
}

/* The host's own lobby screen keeps applying echoes. */
TEST(menu_fdf, lobby_echo_is_applied_on_the_host_lobby_screen) {
    menuImport_t saved = mi;
    lobbyState_t echo = {
        .active = true, .map_path = "Maps\\Transport.w3m", .slot_count = 2,
        .slots = {
            { .visible = true, .type = LOBBY_SLOT_HUMAN, .map_player = 0 },
            { .visible = true, .type = LOBBY_SLOT_COMPUTER, .map_player = 1 },
        },
    };
    menuExport_t api;
    unsigned slot, visible, player, type;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_transport;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_lan_start");
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    api = M_GetAPI(mi);
    api.UpdateLobbySetup(&echo);
    captured_command[0] = '\0';
    T_ASSERT(GameSetup_StartGame());
    T_ASSERT(strstr(captured_command, "lobby_slot 1 ") != NULL);
    T_EQ(sscanf(strstr(captured_command, "lobby_slot 1 "), "lobby_slot %u %u %u %u", &slot, &visible, &player, &type), 4);
    T_EQ(type, LOBBY_SLOT_COMPUTER); /* the map itself would have left it Open */
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

static void test_noop_action(void) {
}

/* While a screen transition is pending, the solo entry is refused and leaves everything as it was. */
TEST(menu_fdf, skirmish_entry_is_refused_while_a_transition_is_pending) {
    menuImport_t saved = mi;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_folders;
    mi.Cvar_Set = test_cvar_set;
    mi.Cvar_String = test_cvar_string;
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    snprintf(test_connect_target, sizeof(test_connect_target), "192.0.2.1");
    M_TransitionToAction(test_noop_action);
    Cmd_ExecuteString("menu_single_player_skirmish");
    T_STREQ(test_connect_target, "192.0.2.1");
    T_ASSERT(!LAN_IsSinglePlayerCreate());
    test_glue_tick(667);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    T_EQ(test_connect_target[0], '\0');
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* No lobby is created for a map that cannot be read: Start refuses and sends nothing. */
TEST(menu_fdf, skirmish_start_refuses_an_unreadable_map) {
    menuImport_t saved = mi;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_folders;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Alpha.w3m"); /* the fixture has no map data behind it */
    captured_command[0] = '\0';
    T_ASSERT(!GameSetup_StartGame());
    T_NULL(strstr(captured_command, "lobby_"));
    T_NULL(strstr(captured_command, "map "));
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* A guest backing out of the join or of the lobby is no longer a guest for late lobby packets. */
TEST(menu_fdf, guest_leaving_ignores_late_lobby_packets) {
    menuImport_t saved = mi;
    lobbyState_t echo = {
        .active = true, .map_path = "Maps\\Transport.w3m", .slot_count = 2,
        .slots = { { .visible = true, .type = LOBBY_SLOT_HUMAN }, { .visible = true, .type = LOBBY_SLOT_OPEN, .map_player = 1 } },
    };
    menuExport_t api;

    /* 0: leaving the browser for the main menu, 1: leaving the lobby for the main menu,
     * 2: leaving the lobby for the LAN list, where the packet is still addressed to the old lobby. */
    FOR_LOOP(variant, 3) {
        bool const from_setup = variant > 0;

        test_glue_setup();
        mi.Cvar_Set = test_cvar_set;
        mi.Cvar_String = test_cvar_string;
        mi.LAN_RefreshServers = test_lan_refresh;
        mi.LAN_NumServers = test_lan_count;
        mi.LAN_Server = test_lan_server;
        mi.LAN_ConnectServer = test_lan_connect;
        Cmd_ExecuteString("menu_joinserver");
        test_glue_tick(1000);
        T_ASSERT(UI_GetCurrentScreen() == &lanJoinScreen);
        snprintf(test_connect_target, sizeof(test_connect_target), "192.0.2.1"); /* the join was started */
        api = M_GetAPI(mi);
        if (from_setup) {
            api.UpdateLobbySetup(&echo);
            test_glue_tick(667);
            test_glue_tick(1000);
            T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
        }
        Cmd_ExecuteString(variant == 2 ? "menu_joinserver" : "menu_main");
        test_glue_tick(667);
        test_glue_tick(1000);
        T_EQ(test_connect_target[0], '\0');
        api.UpdateLobbySetup(&echo);
        test_glue_tick(667);
        test_glue_tick(1000);
        T_ASSERT(UI_GetCurrentScreen() != &gameSetupScreen);
        Cmd_ExecuteString("menu_ingame");
        mi = saved;
    }
}

TEST(menu_fdf, explicit_host_lobby_opens_setup_from_main_menu) {
    menuImport_t saved = mi;
    lobbyState_t echo = { .active = true, .map_path = "Maps\\Transport.w3m" };

    test_glue_setup();
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_main");
    test_glue_tick(667);
    test_glue_tick(1000);
    menuExport_t api = M_GetAPI(mi);
    api.UpdateLobbySetup(&echo);
    T_ASSERT(UI_GetCurrentScreen() != &gameSetupScreen);

    Cmd_ExecuteString("menu_host_lobby");
    api.UpdateLobbySetup(&echo);
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    captured_command[0] = '\0';
    T_ASSERT(GameSetup_StartGame());
    T_NOT_NULL(strstr(captured_command, "map \"Maps\\\\Transport.w3m\""));
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

TEST(menu_fdf, guest_echo_does_not_override_pending_lan_exit) {
    menuImport_t saved = mi;
    lobbyState_t echo = { .active = true, .map_path = "Maps\\Transport.w3m" };

    test_glue_setup();
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_joinserver");
    test_glue_tick(1000);
    snprintf(test_connect_target, sizeof(test_connect_target), "192.0.2.1");
    menuExport_t api = M_GetAPI(mi);
    api.UpdateLobbySetup(&echo);
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);

    Cmd_ExecuteString("menu_multiplayer");
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    api.UpdateLobbySetup(&echo);
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &lanJoinScreen);
    T_EQ(test_connect_target[0], '\0');
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* A LAN guest's Cancel and Escape end its session ("disconnect") and return to the game list, as in the original. They
 * used to open the create screen (Cancel) or the list (Escape) and stay connected, so the host kept the guest's slot. */
TEST(menu_fdf, lan_guest_lobby_exits_disconnect_and_open_the_game_list) {
    menuImport_t saved = mi;
    lobbyState_t echo = { .active = true, .map_path = "Maps\\Transport.w3m" };
    frameDef_t *cancel, *join;
    rect_t rect;

    FOR_LOOP(escape, 2) {
        test_glue_setup();
        mi.Cvar_Set = test_cvar_set;
        Cmd_ExecuteString("menu_joinserver");
        test_glue_tick(1000);
        snprintf(test_connect_target, sizeof(test_connect_target), "192.0.2.1");
        menuExport_t api = M_GetAPI(mi);
        api.UpdateLobbySetup(&echo);
        test_glue_tick(667);
        test_glue_tick(1000);
        T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
        cancel = UI_FindChildFrame(UI_FindFrame("GameChatroom"), "CancelButton");
        T_NOT_NULL(cancel);
        T_STREQ(cancel->OnClick, "menu_lobby_leave");
        captured_command[0] = '\0';
        if (escape) {
            api.KeyEvent(27, 0, true, M_Time());
            T_STREQ(captured_command, "menu_lobby_leave\n");
        }
        Cmd_ExecuteString("menu_lobby_leave");
        T_STREQ(captured_command, "disconnect\n");
        test_glue_tick(667);
        test_glue_tick(1000);
        T_ASSERT(UI_GetCurrentScreen() == &lanJoinScreen);
        join = UI_FindFrame("JoinButton");
        T_NOT_NULL(join);
        T_ASSERT(UI_FrameLaidOutRect(join, &rect)); /* the game list, not the create screen */
        T_EQ(test_connect_target[0], '\0');
        Cmd_ExecuteString("menu_ingame");
        mi = saved;
    }
}

/* The host's own lobby exits are unchanged: no disconnect, Cancel to the create screen, Escape to the list. */
TEST(menu_fdf, host_lobby_exits_keep_their_destinations) {
    menuImport_t saved = mi;
    lobbyState_t echo = { .active = true, .map_path = "Maps\\Transport.w3m" };
    frameDef_t *cancel;

    test_glue_setup();
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_host_lobby");
    menuExport_t api = M_GetAPI(mi);
    api.UpdateLobbySetup(&echo);
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    cancel = UI_FindChildFrame(UI_FindFrame("GameChatroom"), "CancelButton");
    T_NOT_NULL(cancel);
    T_STREQ(cancel->OnClick, "menu_startserver");
    captured_command[0] = '\0';
    api.KeyEvent(27, 0, true, M_Time());
    T_STREQ(captured_command, "menu_multiplayer\n");
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* Entries with identical kind, path and name (two hosts of one map) at different rows are not a double click. */
TEST(menu_fdf, map_list_double_click_needs_the_same_row) {
    uiMapListState_t list;

    memset(&list, 0, sizeof(list));
    list.count = 2;
    FOR_LOOP(i, 2) {
        list.items[i].kind = UI_MAP_ITEM_MAP;
        snprintf(list.items[i].name, sizeof(list.items[i].name), "Player");
        snprintf(list.items[i].path, sizeof(list.items[i].path), "Maps\\Alpha.w3m");
    }
    T_ASSERT(!UI_MapListIsDoubleClick(&list, 0, 1000));
    T_ASSERT(!UI_MapListIsDoubleClick(&list, 1, 1100));
}

/* Opening a folder and coming back rebuilds the very same entry at the very same row: still not a double click. */
TEST(menu_fdf, map_list_double_click_breaks_when_folders_are_opened) {
    menuImport_t saved = mi;
    uiMapListState_t *list;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_folders;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(1000);
    list = LAN_MapListState();
    Cmd_ExecuteString("menu_lan_select 0"); /* the Download folder */
    T_ASSERT(!UI_MapListIsDoubleClick(list, 0, 1000));
    LAN_OpenSelectedFolder();               /* into Download, "[..]" selected */
    LAN_OpenSelectedFolder();               /* back to the root with Download selected */
    T_ASSERT(!UI_MapListIsDoubleClick(list, 0, 1200));
    T_ASSERT(UI_MapListIsDoubleClick(list, 0, 1300));
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* A double click needs the same entry twice within the window; a rebuilt view reusing the row does not count. */
TEST(menu_fdf, map_list_double_click_matches_the_entry) {
    uiMapListState_t list;
    uiMapListState_t other;

    memset(&list, 0, sizeof(list));
    list.count = 2;
    list.items[0].kind = UI_MAP_ITEM_FOLDER;
    snprintf(list.items[0].name, sizeof(list.items[0].name), "Download");
    snprintf(list.items[0].path, sizeof(list.items[0].path), "Maps\\Download");
    list.items[1].kind = UI_MAP_ITEM_MAP;
    snprintf(list.items[1].name, sizeof(list.items[1].name), "Alpha");
    snprintf(list.items[1].path, sizeof(list.items[1].path), "Maps\\Alpha.w3m");
    other = list;

    T_ASSERT(!UI_MapListIsDoubleClick(&list, 0, 1000));
    T_ASSERT(UI_MapListIsDoubleClick(&list, 0, 1300));
    T_ASSERT(!UI_MapListIsDoubleClick(&list, 0, 1400)); /* a third click starts a new pair */
    T_ASSERT(!UI_MapListIsDoubleClick(&list, 0, 2000)); /* the window has passed */
    T_ASSERT(!UI_MapListIsDoubleClick(&list, 1, 2100)); /* another row */
    T_ASSERT(!UI_MapListIsDoubleClick(&list, 0, 2200));
    list.items[0] = list.items[1]; /* the folder opened and a map took its row */
    T_ASSERT(!UI_MapListIsDoubleClick(&list, 0, 2300));
    T_ASSERT(!UI_MapListIsDoubleClick(&other, 0, 2400)); /* another list */
    other.generation++;                                  /* the same entry, but the view was rebuilt */
    T_ASSERT(!UI_MapListIsDoubleClick(&other, 0, 2450));
    T_ASSERT(UI_MapListIsDoubleClick(&other, 0, 2500));
}

/* Start creates the lobby first, then configures it, then starts the map. A stale connect target is dropped. */
TEST(menu_fdf, skirmish_start_creates_lobby_in_order) {
    menuImport_t saved = mi;
    char const *lobby, *config, *map;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_transport;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_game");
    test_glue_tick(667);
    test_glue_tick(1000);
    captured_cvar_name[0] = captured_cvar_value[0] = '\0';
    captured_command[0] = '\0';
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    T_STREQ(captured_cvar_name, "connect");
    T_STREQ(captured_cvar_value, "");
    T_NULL(strstr(captured_command, "lobby_"));
    Cmd_ExecuteString("menu_lan_select 0");
    Cmd_ExecuteString("menu_lan_select 0"); /* the same row again changes nothing */
    T_NULL(strstr(captured_command, "lobby_"));
    captured_command[0] = '\0';
    Cmd_ExecuteString("menu_game_setup_start");
    lobby = strstr(captured_command, "lobby_start_local \"Maps\\\\Transport.w3m\"");
    config = strstr(captured_command, "lobby_config ");
    map = strstr(captured_command, "map \"Maps\\\\Transport.w3m\"");
    T_NOT_NULL(lobby);
    T_NOT_NULL(config);
    T_NOT_NULL(map);
    T_ASSERT(lobby < config && config < map);
    T_NULL(UI_GetCurrentScreen());
    lobbyState_t echo = { .active = true, .map_path = "Maps\\Transport.w3m" };
    menuExport_t api = M_GetAPI(mi);
    api.UpdateLobbySetup(&echo);
    T_NULL(UI_GetCurrentScreen());
    mi = saved;
}

/* The LAN create list reopens where it was left, Return on a map goes on to the lobby and Escape goes back. */
TEST(menu_fdf, lan_create_list_remembers_folder_and_map) {
    menuImport_t saved = mi;

    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list_folders;
    mi.Cvar_Set = test_cvar_set;
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(1000);
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Alpha.w3m");
    Cmd_ExecuteString("menu_lan_select 0");
    Cmd_ExecuteString("menu_lan_open"); /* Download */
    Cmd_ExecuteString("menu_lan_select 2"); /* row 1 is the Deep folder */
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Download\\Inner.w3m");
    Cmd_ExecuteString("menu_main");
    test_glue_tick(667);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(667);
    test_glue_tick(1000);
    T_STREQ(LAN_SelectedMapPath(), "Maps\\Download\\Inner.w3m");
    captured_command[0] = '\0';
    T_ASSERT(LAN_MapListKeyEvent(13));
    T_ASSERT(strstr(captured_command, "menu_lan_start") != NULL);
    captured_command[0] = '\0';
    lanJoinScreen.key_event(27, true);
    T_ASSERT(strstr(captured_command, "menu_multiplayer") != NULL);
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

/* Native preview placement must fit the entire authored border above the compact metadata rows. */
TEST(menu_fdf, map_preview_fits_compact_and_full_panes) {
    menuImport_t saved = mi;
    test_glue_setup();
    T_ASSERT(UI_EnsureFDF("UI\\FrameDef\\Glue\\MapInfoPane.fdf"));
    frameDef_t *source = UI_FindFrame("MapInfoPane");
    T_NOT_NULL(source);
    float heights[] = { 0.223125f, 0.36f };
    FOR_LOOP(i, 2) {
        frameDef_t *root = UI_CloneFrameTree(source, NULL);
        UI_SetSize(root, 0.271875f, heights[i]);
        UI_LayoutMapInfoPane(root);
        frameDef_t *preview = UI_FindChildFrame(root, "MinimapImage");
        frameDef_t *border = UI_FindChildFrame(root, "MinimapImageBackdrop");
        frameDef_t *label = UI_FindChildFrame(root, "SuggestedPlayersLabel");
        float bottom = -preview->Points.y[FPP_MIN].offset + (preview->Height + border->Height) * 0.5f;
        T_ASSERT(bottom <= -label->Points.y[FPP_MIN].offset);
        T_FEQ(preview->Width / preview->Height, 1.0f, 0.0001f);
        float width = preview->Width;
        UI_LayoutMapInfoPane(root);
        T_FEQ(preview->Width, width, 0.0001f);
        if (i == 1) T_FEQ(preview->Width, UI_FindChildFrame(source, "MinimapImage")->Width, 0.0001f);
    }
    Cmd_ExecuteString("menu_ingame");
    mi = saved;
}

TEST(menu_fdf, console_lan_and_lobby_commands_deliver_arguments) {
    menuImport_t saved = mi;
    test_glue_setup();
    mi.FS_GetFileList = test_menu_map_list;
    mi.Cvar_Set = test_cvar_set;
    mi.LAN_RefreshServers = test_lan_refresh;
    mi.LAN_NumServers = test_lan_count;
    mi.LAN_Server = test_lan_server;
    mi.LAN_ConnectServer = test_lan_connect;
    menu_test_refreshes = 0;
    menu_test_connected = UINT32_MAX;
    Cmd_ExecuteString("menu_joinserver");
    T_ASSERT(menu_test_refreshes > 0);
    Cmd_ExecuteString("menu_lan_select 0");
    Cmd_ExecuteString("menu_lan_join");
    T_EQ(menu_test_connected, 0);
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_startserver");
    test_glue_tick(1000);
    Cmd_ExecuteString("menu_lan_refresh");
    T_NULL(LAN_SelectedMapPath()); /* the root lists only folders */
    Cmd_ExecuteString("menu_lan_select 1");
    Cmd_ExecuteString("menu_lan_open"); /* Melee */
    Cmd_ExecuteString("menu_lan_select 1"); /* row 0 is "[..]" */
    T_NOT_NULL(LAN_SelectedMapPath());
    Cmd_ExecuteString("menu_lan_start");
    test_glue_tick(667);
    test_glue_tick(1000);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    Cmd_ExecuteString("menu_game_setup_map \"Maps\\Melee\\TwinRivers.w3m\"");
    T_ASSERT(strstr(captured_command, "lobby_prepare \"Maps\\\\Melee\\\\TwinRivers.w3m\"") != NULL);
    lobbyState_t state = {
        .active = true, .map_path = "Maps\\Melee\\TwinRivers.w3m", .slot_count = 2,
        .slots = { { .visible = true, .type = LOBBY_SLOT_HUMAN }, { .visible = true, .type = LOBBY_SLOT_COMPUTER } },
    };
    GameSetup_UpdateLobbySetup(&state);
    char const *commands[] = {
        "menu_game_setup_slot_type 0 1", "menu_game_setup_slot_race 0 1",
        "menu_game_setup_slot_team_next 0", "menu_game_setup_slot_color_next 0",
    };
    FOR_LOOP(i, sizeof(commands) / sizeof(commands[0])) {
        captured_command[0] = 0;
        Cmd_ExecuteString(commands[i]);
        unsigned slot, visible, player, type, race, team, color;
        T_EQ(sscanf(captured_command, "lobby_slot %u %u %u %u %u %u %u", &slot, &visible, &player, &type, &race, &team, &color), 7);
        T_EQ(slot, 0);
        if (i == 0) T_EQ(type, 1);
        if (i == 1) T_EQ(race, 1);
        if (i == 2) T_EQ(team, 1);
        if (i == 3) T_EQ(color, 1);
    }
    Cmd_ExecuteString("menu_game_setup_chat 1 \"hello  team\"");
    frameDef_t *chat = UI_FindFrame("GameSetupChatText");
    T_NOT_NULL(chat);
    T_ASSERT(strstr(chat->Text, "|cffffffffhello  team|r") != NULL);
    Cmd_ExecuteString("menu_game_setup_chat hello everyone");
    T_ASSERT(strstr(chat->Text, "|cffffcc00hello everyone|r") != NULL);
    Cmd_ExecuteString("menu_game_setup_chat 0 \"123abc stays text\"");
    T_ASSERT(strstr(chat->Text, "123abc stays text") != NULL);
    /* A received line arrives as data: separators, quotes and UTF-8 are shown as typed. */
    menuExport_t chat_api = M_GetAPI(mi);
    T_NOT_NULL(chat_api.LobbyChat);
    chat_api.LobbyChat("Zażółć; \"gęślą\" // jaźń", false);
    T_ASSERT(strstr(chat->Text, "|cffffcc00Zażółć; \"gęślą\" // jaźń|r") != NULL);
    captured_command[0] = 0;
    Cmd_ExecuteString("menu_game_setup_start");
    T_NULL(UI_GetCurrentScreen());
    T_ASSERT(strstr(captured_command, "map \"Maps\\\\Melee\\\\TwinRivers.w3m\"") != NULL);
    chat_api.LobbyChat("Message received after leaving the lobby", false);
    T_NULL(UI_GetCurrentScreen());
    T_ASSERT(strstr(chat->Text, "Message received after leaving the lobby") == NULL);
    /* Reuse the loaded lobby fixture to check the solo presentation contract. */
    Cmd_ExecuteString("menu_single_player_skirmish");
    test_glue_tick(1000);
    M_ShowGameSetupMenu();
    test_glue_tick(0);
    T_ASSERT(UI_GetCurrentScreen() == &gameSetupScreen);
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Stand");
    T_STREQ(captured_sprite_anim[1], "SinglePlayer Stand");
    Cmd_ExecuteString("menu_game_setup_map \"Maps\\Transport.w3m\"");
    test_glue_tick(0);
    T_STREQ(captured_sprite_anim[0], "SinglePlayerSkirmish Stand");
    T_STREQ(captured_sprite_anim[1], "SinglePlayer Stand");
    chat_api.LobbyChat("Delayed multiplayer chat in solo setup", false);
    T_ASSERT(strstr(chat->Text, "Delayed multiplayer chat in solo setup") == NULL);
    /* Select real popup rows: a visible title change alone must not conceal a rejected command. */
    struct { cstring_t popup, menu; uint32_t value; } const picks[] = {
        { "NameMenu", "NamePopupMenuMenu", LOBBY_SLOT_COMPUTER },
        { "NameMenu", "NamePopupMenuMenu", LOBBY_SLOT_CLOSED },
        { "NameMenu", "NamePopupMenuMenu", LOBBY_SLOT_OPEN },
        { "NameMenu", "NamePopupMenuMenu", LOBBY_SLOT_COMPUTER },
        { "RaceMenu", "RacePopupMenuMenu", kPlayerRaceOrc },
        { "RaceMenu", "RacePopupMenuMenu", kPlayerRaceNone },
        { "RaceMenu", "RacePopupMenuMenu", kPlayerRaceHuman },
    };
    FOR_LOOP(edition, 2) {
        test_fs_expansion = edition;
        Cmd_ExecuteString("menu_game_setup_map \"Maps\\Transport.w3m\""); /* fresh slots from the map */
        frameDef_t *row = UI_FindFrame("CreateGamePlayerSlot1");
        T_NOT_NULL(row);
        FOR_LOOP(i, sizeof(picks) / sizeof(picks[0])) {
            frameDef_t *popup = UI_FindChildFrame(row, picks[i].popup);
            frameDef_t *menu = UI_FindChildFrame(popup, picks[i].menu);
            T_NOT_NULL(popup);
            T_NOT_NULL(menu);
            UI_TogglePopup(popup);
            popup_row_text = menu->Menu.Items[picks[i].value].text;
            popup_row_rect = (rect_t){0};
            UI_DrawFrame(UI_FindFrame("GameChatroom"));
            T_ASSERT(popup_row_rect.h > 0);
            captured_command[0] = 0;
            UI_PopupSelectItem(popup_row_rect.x + popup_row_rect.w / 2, popup_row_rect.y + popup_row_rect.h / 2);
            popup_row_text = NULL;
            Cbuf_AddText(captured_command);
            Cbuf_AddText("\n");
            captured_command[0] = 0;
            Cbuf_Execute();
            unsigned slot = 0, visible = 0, player = 0, type = 0, race = 0, team = 0, color = 0;
            /* The solo screen keeps its edits local: nothing is sent until Start publishes them. */
            T_NULL(strstr(captured_command, "lobby_"));
            T_ASSERT(GameSetup_StartGame());
            char const *slot_line = strstr(captured_command, "lobby_slot 1 ");
            T_NOT_NULL(slot_line);
            T_EQ(sscanf(slot_line, "lobby_slot %u %u %u %u %u %u %u", &slot, &visible, &player, &type, &race, &team, &color), 7);
            T_EQ(slot, 1);
            T_EQ(player, 1);
            if (i < 4) T_EQ(type, picks[i].value);
            else { T_EQ(type, LOBBY_SLOT_COMPUTER); T_EQ(race, picks[i].value); }
        }
        captured_command[0] = 0;
        T_ASSERT(GameSetup_StartGame());
        unsigned f[7] = {0};
        T_ASSERT(strstr(captured_command, "lobby_slot 1 ") != NULL);
        T_EQ(sscanf(strstr(captured_command, "lobby_slot 1 "), "lobby_slot %u %u %u %u %u %u %u",
                    &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6]), 7);
        T_EQ(f[3], LOBBY_SLOT_COMPUTER);
        T_EQ(f[4], kPlayerRaceHuman);
        T_EQ(f[6], 1);
        T_ASSERT(strstr(captured_command, "map ") != NULL);
    }
    test_fs_expansion = false;
    Cmd_ExecuteString("menu_ingame");
    UI_ResetGlueSceneModels();
    mi = saved;
}

/* ---- uidump / click diagnostics --------------------------------------------------------------------------- */

static char uidump_lines[8192];
static void uidump_collect(cstring_t line, void *user) {
    (void)user;
    strlcat(uidump_lines, line, sizeof(uidump_lines));
    strlcat(uidump_lines, "\n", sizeof(uidump_lines));
}

static void uidump_parse_fixture(void) {
    reset_ui_state();
    parse_fdf("uidump.fdf",
              "Frame \"FRAME\" \"UiRoot\" {"
              " Width 0.8, Height 0.6,"
              " Frame \"GLUETEXTBUTTON\" \"UiBtn\" {"
              "  Width 0.2, Height 0.1,"
              "  SetPoint TOPLEFT, \"UiRoot\", TOPLEFT, 0.1, -0.1,"
              " }"
              " Frame \"GLUETEXTBUTTON\" \"UiHiddenBtn\" {"
              "  Width 0.1, Height 0.05,"
              "  SetPoint TOPLEFT, \"UiRoot\", TOPLEFT, 0.5, -0.1,"
              " }"
              " Frame \"GLUETEXTBUTTON\" \"Dup\" {"
              "  Width 0.1, Height 0.05,"
              "  SetPoint TOPLEFT, \"UiRoot\", TOPLEFT, 0.1, -0.4,"
              " }"
              " Frame \"GLUETEXTBUTTON\" \"Dup\" {"
              "  Width 0.1, Height 0.05,"
              "  SetPoint TOPLEFT, \"UiRoot\", TOPLEFT, 0.5, -0.4,"
              " }"
              "}");
}

TEST(menu_fdf, uidump_prints_one_stable_line_per_frame) {
    menuImport_t saved = mi;
    size2_t const saved_window = test_window_size;
    frameDef_t *button, *hidden;
    unsigned id;
    char name[64], type[64], fdf[64], parent[64];
    float x, y, w, h, px, py, pw, ph;

    uidump_parse_fixture();
    mi.GetRenderer = test_get_renderer;
    test_window_size = MAKE(size2_t, 1280, 800);
    button = UI_FindFrame("UiBtn");
    hidden = UI_FindFrame("UiHiddenBtn");
    if (!require_not_null(button) || !require_not_null(hidden)) { test_window_size = saved_window; mi = saved; return; }
    UI_SetTextPointer(button, "say \"hi\"\nnow");
    UI_SetHidden(hidden, true);
    UI_DrawFrame(UI_FindFrame("UiRoot"));

    uidump_lines[0] = '\0';
    T_EQ(UI_DumpFrames("Btn", uidump_collect, NULL), 2);
    T_ASSERT(strstr(uidump_lines, "UIDUMP screen=- window=1280x800 scene=0.000000,0.000000,0.800000,0.600000\n") == uidump_lines);
    T_ASSERT(strstr(uidump_lines, "UIDUMP end n=2\n") != NULL);
    T_ASSERT(strstr(uidump_lines, " name=UiRoot ") == NULL); /* the filter is a substring of the name */
    T_EQ(sscanf(strstr(uidump_lines, "UIFRAME id="), "UIFRAME id=%u name=%63s type=%63s fdf=%63s parent=%63s", &id, name, type, fdf, parent), 5);
    T_STREQ(name, "UiBtn"); T_STREQ(type, "GLUETEXTBUTTON"); T_STREQ(fdf, "uidump.fdf"); T_STREQ(parent, "UiRoot");
    T_ASSERT(strstr(uidump_lines, " visible=1 enabled=1 interactive=1 hit=1 text=\"say \\\"hi\\\"\\nnow\" tex=- rect=0.100000,0.100000,0.200000,0.100000 px=") != NULL);
    T_EQ(sscanf(strstr(uidump_lines, " rect="), " rect=%f,%f,%f,%f px=%f,%f,%f,%f", &x, &y, &w, &h, &px, &py, &pw, &ph), 8);
    T_ASSERT(fabsf(px - 160.0f) < 0.06f && fabsf(py - 800.0f * 0.1f / 0.6f) < 0.06f);
    T_ASSERT(fabsf(pw - 320.0f) < 0.06f && fabsf(ph - 800.0f * 0.1f / 0.6f) < 0.06f);
    /* A hidden frame is listed, but it has no geometry and cannot be hit. */
    T_ASSERT(strstr(uidump_lines, "name=UiHiddenBtn type=GLUETEXTBUTTON fdf=uidump.fdf parent=UiRoot visible=0 enabled=1 interactive=0 hit=0 text=\"\" tex=- rect=- px=-\n") != NULL ||
             strstr(uidump_lines, "name=UiHiddenBtn type=GLUETEXTBUTTON fdf=uidump.fdf parent=UiRoot visible=0 enabled=1 interactive=1 hit=0 text=\"\" tex=- rect=- px=-\n") != NULL);
    test_window_size = saved_window;
    mi = saved;
}

static bool uidump_click_ok(cstring_t spec, uint32_t button, int *px, int *py) {
    char result[256];
    bool ok = UI_ClickFrame(spec, button, result, sizeof(result));
    if (ok) T_EQ(sscanf(strstr(result, " px="), " px=%d,%d", px, py), 2);
    else *px = *py = -1;
    return ok;
}

TEST(menu_fdf, click_by_name_lands_on_the_frame_centre_at_any_window_size) {
    menuImport_t saved = mi;
    size2_t const saved_window = test_window_size;
    UICANVASPOLICY const saved_policy = test_canvas_policy;
    struct { size2_t window; UICANVASPOLICY policy; } const cases[] = {
        { { 1280, 800 }, UI_CANVAS_STRETCH }, { { 1920, 1080 }, UI_CANVAS_STRETCH },
        { { 1600, 700 }, UI_CANVAS_EXPAND }, { { 1920, 1080 }, UI_CANVAS_EXPAND_CENTER },
    };

    uidump_parse_fixture();
    mi.GetRenderer = test_get_renderer;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    UI_SetOnClick(UI_FindFrame("UiBtn"), "test_click_button");
    FOR_LOOP(i, sizeof(cases) / sizeof(cases[0])) {
        rect_t rect, scene;
        int px, py;
        test_window_size = cases[i].window;
        test_canvas_policy = cases[i].policy;
        scene = test_get_scene_rect();
        UI_DrawFrame(UI_FindFrame("UiRoot"));
        T_ASSERT(UI_FrameLaidOutRect(UI_FindFrame("UiBtn"), &rect));
        captured_command[0] = '\0';
        T_ASSERT(uidump_click_ok("UiBtn", 1, &px, &py));
        T_ASSERT(abs(px - (int)lroundf((rect.x + rect.w * 0.5f - scene.x) / scene.w * (float)test_window_size.width)) <= 1);
        T_ASSERT(abs(py - (int)lroundf((rect.y + rect.h * 0.5f - scene.y) / scene.h * (float)test_window_size.height)) <= 1);
        T_STREQ(captured_command, "test_click_button");
    }
    test_window_size = saved_window;
    test_canvas_policy = saved_policy;
    mi = saved;
}

TEST(menu_fdf, click_refuses_frames_a_pointer_could_not_reach) {
    menuImport_t saved = mi;
    char result[256];
    int px, py, first_x, second_x;

    uidump_parse_fixture();
    mi.GetRenderer = test_get_renderer;
    mi.Cmd_ExecuteText = test_cmd_execute_text;
    UI_DrawFrame(UI_FindFrame("UiRoot"));

    T_ASSERT(!UI_ClickFrame("NoSuchFrame", 1, result, sizeof(result)));
    T_STREQ(result, "UICLICK fail name=NoSuchFrame reason=not-found");
    T_ASSERT(!UI_ClickFrame("UiBtn", 4, result, sizeof(result)));
    T_ASSERT(strstr(result, "reason=bad-arguments") != NULL);

    UI_SetEnabled(UI_FindFrame("UiBtn"), false);
    UI_DrawFrame(UI_FindFrame("UiRoot"));
    T_ASSERT(!UI_ClickFrame("UiBtn", 1, result, sizeof(result)));
    T_STREQ(result, "UICLICK fail name=UiBtn reason=disabled");
    UI_SetEnabled(UI_FindFrame("UiBtn"), true);

    UI_SetPoint(UI_FindFrame("UiBtn"), FRAMEPOINT_TOPLEFT, UI_FindFrame("UiRoot"), FRAMEPOINT_TOPLEFT, 1.5f, -0.1f);
    UI_DrawFrame(UI_FindFrame("UiRoot"));
    T_ASSERT(!UI_ClickFrame("UiBtn", 1, result, sizeof(result)));
    T_STREQ(result, "UICLICK fail name=UiBtn reason=outside-window");

    UI_SetHidden(UI_FindFrame("UiHiddenBtn"), true);
    UI_DrawFrame(UI_FindFrame("UiRoot"));
    T_ASSERT(!UI_ClickFrame("UiHiddenBtn", 1, result, sizeof(result)));
    T_ASSERT(strstr(result, "reason=hidden") != NULL || strstr(result, "reason=not-laid-out") != NULL);

    /* Same name twice: #n is explicit, a bare name takes the topmost (last drawn) one. */
    T_ASSERT(uidump_click_ok("Dup#1", 1, &first_x, &py));
    T_ASSERT(uidump_click_ok("Dup#2", 1, &second_x, &py));
    T_ASSERT(first_x < second_x);
    T_ASSERT(uidump_click_ok("Dup", 1, &px, &py));
    T_EQ(px, second_x);
    T_ASSERT(!UI_ClickFrame("Dup#3", 1, result, sizeof(result)));
    T_STREQ(result, "UICLICK fail name=Dup#3 reason=not-found");
    T_ASSERT(!UI_ClickFrame("Dup#4294967297", 1, result, sizeof(result)));
    T_STREQ(result, "UICLICK fail name=Dup#4294967297 reason=not-found");

    char long_name[sizeof(UINAME) + 1];
    memset(long_name, 'A', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    T_ASSERT(!UI_ClickFrame(long_name, 1, result, sizeof(result)));
    T_ASSERT(strstr(result, "reason=bad-arguments") != NULL);
    mi = saved;
}

TEST(menu_fdf, click_command_is_enabled_only_by_the_exact_environment_value) {
    T_ASSERT(UI_ClickEnabledByEnvironment("1"));
    T_ASSERT(!UI_ClickEnabledByEnvironment(NULL));
    T_ASSERT(!UI_ClickEnabledByEnvironment(""));
    T_ASSERT(!UI_ClickEnabledByEnvironment("0"));
    T_ASSERT(!UI_ClickEnabledByEnvironment("true"));
    T_ASSERT(!UI_ClickEnabledByEnvironment("11"));
}
