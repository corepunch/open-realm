/*
 * test_sc2_layout.c — SC2 .SC2Layout XML parser fixture tests.
 *
 * Tests parsing of custom .SC2Layout fixtures packed into the test MPQ,
 * verifying frame hierarchy, template inheritance, anchor resolution,
 * constants, include resolution, and frame tree flattening.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "client/model_matrix.h"
#include "games/starcraft-2/menu/menu_layout.h"
#include "test.h"

/* The production menu supplies the layout host table in this test binary. */
extern sc2LayoutImport_t sc2_layout_import;

#ifndef TEST_SC2_MPQ
#define TEST_SC2_MPQ "build/tests/test-sc2.SC2Maps"
#endif

static bool sc2_layout_tests_initialized;
static int test_image_index(cstring_t name) { return name && *name ? 17 : 0; }

static void setup_sc2_layout_tests(void) {
    if (sc2_layout_tests_initialized) return;

    cstring_t argv[] = { "test_sc2_layout", "-config", "" };
    Com_Init(3, argv);
    T_ASSERT(FS_AddArchive(TEST_SC2_MPQ) != NULL);

    /* Set up the SC2 layout host table so SC2_LayoutParseFile can read from the MPQ */
    memset(&sc2_layout_import, 0, sizeof(sc2_layout_import));
    sc2_layout_import.FS_ReadFile = FS_ReadFileQ3;
    sc2_layout_import.FS_FreeFile = FS_FreeFile;
    sc2_layout_import.ImageIndex = test_image_index;

    sc2_layout_tests_initialized = true;
}

/* ---- Test: constants are parsed and resolvable ---- */
TEST(sc2_layout, layout_constants_parsed) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestConstants.SC2Layout"));

    cstring_t red = SC2_LayoutResolveConstant("##TestColorRed");
    T_NOT_NULL(red);
    T_STREQ(red, "255,0,0");

    cstring_t green = SC2_LayoutResolveConstant("##TestColorGreen");
    T_NOT_NULL(green);
    T_STREQ(green, "0,255,0");

    cstring_t gap = SC2_LayoutResolveConstant("##TestGap");
    T_NOT_NULL(gap);
    T_STREQ(gap, "4");

    SC2_LayoutShutdown();
}

/* ---- Test: unknown constants return NULL ---- */
TEST(sc2_layout, layout_unknown_constant_returns_null) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();

    T_NULL(SC2_LayoutResolveConstant("##Nonexistent"));

    SC2_LayoutShutdown();
}

/* ---- Test: include resolution loads child file ---- */
TEST(sc2_layout, layout_include_resolves) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestIncluded.SC2Layout"));

    sc2Frame_t *frame = SC2_LayoutFindTemplate("IncludedFrame");
    T_NOT_NULL(frame);
    T_STREQ(frame->name, "IncludedFrame");
    T_EQ(frame->type, SC2_FRAMETYPE_FRAME);
    T_ASSERT(frame->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(frame->width, 100.0f, 0.01f);
    T_ASSERT(frame->flags & SC2_FRAME_HAS_HEIGHT);
    T_FEQ(frame->height, 50.0f, 0.01f);
    T_ASSERT(frame->flags & SC2_FRAME_HAS_VISIBLE);
    T_ASSERT(frame->flags & SC2_FRAME_VISIBLE);

    SC2_LayoutShutdown();
}

/* ---- Test: template inheritance — child inherits parent properties ---- */
TEST(sc2_layout, layout_template_inheritance) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestTemplates.SC2Layout"));

    /* Base template: 200x100 */
    sc2Frame_t *base = SC2_LayoutFindTemplate("TestBaseTemplate");
    T_NOT_NULL(base);
    T_ASSERT(base->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(base->width, 200.0f, 0.01f);
    T_ASSERT(base->flags & SC2_FRAME_HAS_HEIGHT);
    T_FEQ(base->height, 100.0f, 0.01f);
    T_EQ(base->num_anchors, 2);

    /* Button template inherits from base, overrides width/height */
    sc2Frame_t *button = SC2_LayoutFindTemplate("TestButtonTemplate");
    T_NOT_NULL(button);
    T_ASSERT(button->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(button->width, 300.0f, 0.01f);
    T_ASSERT(button->flags & SC2_FRAME_HAS_HEIGHT);
    T_FEQ(button->height, 75.0f, 0.01f);
    /* Should have 3 anchors: 2 inherited from base + 1 own */
    T_EQ(button->num_anchors, 3);

    SC2_LayoutShutdown();
}

/* ---- Test: template with nested children ---- */
TEST(sc2_layout, layout_template_children) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestTemplates.SC2Layout"));

    sc2Frame_t *container = SC2_LayoutFindTemplate("TestContainerTemplate");
    T_NOT_NULL(container);
    T_EQ(container->num_children, 2);

    /* First child: Background image */
    sc2Frame_t *bg = container->children[0];
    T_NOT_NULL(bg);
    T_STREQ(bg->name, "Background");
    T_EQ(bg->type, SC2_FRAMETYPE_IMAGE);
    T_ASSERT(bg->num_textures > 0);
    T_ASSERT(bg->textures[0].flags & SC2_TEX_HAS_TEXTURE);

    /* Second child: TitleLabel */
    sc2Frame_t *label = container->children[1];
    T_NOT_NULL(label);
    T_STREQ(label->name, "TitleLabel");
    T_EQ(label->type, SC2_FRAMETYPE_LABEL);

    SC2_LayoutShutdown();
}

/* ---- Test: full GameUI parse with includes, templates, and nesting ---- */
TEST(sc2_layout, layout_gameui_full_parse) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestGameUI.SC2Layout"));

    /* Root GameUI frame should exist */
    sc2Frame_t *gameui = SC2_LayoutFindTemplate("TestGameUI");
    T_NOT_NULL(gameui);
    T_EQ(gameui->type, SC2_FRAMETYPE_GAME_UI);

    /* Should have 4 children: IncludedPanel, ActionButton01, InfoPanel, CommandArea */
    T_ASSERT(gameui->num_children >= 4);

    /* Check IncludedPanel uses the included template */
    sc2Frame_t *included = gameui->children[0];
    T_NOT_NULL(included);
    T_STREQ(included->name, "IncludedPanel");
    T_ASSERT(included->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(included->width, 100.0f, 0.01f);

    /* Check ActionButton01 inherits from TestButtonTemplate (300x75) */
    sc2Frame_t *button = gameui->children[1];
    T_NOT_NULL(button);
    T_STREQ(button->name, "ActionButton01");
    T_ASSERT(button->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(button->width, 300.0f, 0.01f);
    T_ASSERT(button->flags & SC2_FRAME_HAS_HEIGHT);
    T_FEQ(button->height, 75.0f, 0.01f);

    SC2_LayoutShutdown();
}

/* ---- Test: deeply nested children in GameUI ---- */
TEST(sc2_layout, layout_nested_children) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestGameUI.SC2Layout"));

    sc2Frame_t *gameui = SC2_LayoutFindTemplate("TestGameUI");
    T_NOT_NULL(gameui);

    /* Find the CommandArea frame */
    sc2Frame_t *cmd_area = NULL;
    for (int i = 0; i < gameui->num_children; i++) {
        if (!strcasecmp(gameui->children[i]->name, "CommandArea")) {
            cmd_area = gameui->children[i];
            break;
        }
    }
    T_NOT_NULL(cmd_area);
    T_ASSERT(cmd_area->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(cmd_area->width, 450.0f, 0.01f);
    T_ASSERT(cmd_area->flags & SC2_FRAME_HAS_HEIGHT);
    T_FEQ(cmd_area->height, 300.0f, 0.01f);

    /* CommandArea should have 4 children: CommandBackground, Cmd01, Cmd02, UnitName */
    T_EQ(cmd_area->num_children, 4);

    /* Cmd01 and Cmd02 should be buttons with 76x76 */
    sc2Frame_t *cmd01 = cmd_area->children[1];
    T_NOT_NULL(cmd01);
    T_STREQ(cmd01->name, "Cmd01");
    T_EQ(cmd01->type, SC2_FRAMETYPE_BUTTON);
    T_ASSERT(cmd01->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(cmd01->width, 76.0f, 0.01f);

    sc2Frame_t *cmd02 = cmd_area->children[2];
    T_NOT_NULL(cmd02);
    T_STREQ(cmd02->name, "Cmd02");
    T_ASSERT(cmd02->flags & SC2_FRAME_HAS_WIDTH);
    T_FEQ(cmd02->width, 76.0f, 0.01f);

    SC2_LayoutShutdown();
}

/* ---- Test: shorthand <Anchor relative="$parent"/> fills all sides ---- */
TEST(sc2_layout, layout_shorthand_anchor) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestTemplates.SC2Layout"));

    /* Look for a template that uses the shorthand anchor.
     * TestContainerTemplate's child Background has <Anchor relative="$parent"/>. */
    sc2Frame_t *container = SC2_LayoutFindTemplate("TestContainerTemplate");
    T_NOT_NULL(container);
    sc2Frame_t *bg = container->children[0];
    T_NOT_NULL(bg);
    /* If shorthand was parsed, it should have 4 anchors (Top/Min, Bottom/Max, Left/Min, Right/Max) */
    T_EQ(bg->num_anchors, 4);

    /* Verify the four anchors */
    int found_top = 0, found_bottom = 0, found_left = 0, found_right = 0;
    for (int i = 0; i < bg->num_anchors; i++) {
        if (bg->anchors[i].side == SC2_SIDE_TOP)    found_top    = 1;
        if (bg->anchors[i].side == SC2_SIDE_BOTTOM) found_bottom = 1;
        if (bg->anchors[i].side == SC2_SIDE_LEFT)   found_left   = 1;
        if (bg->anchors[i].side == SC2_SIDE_RIGHT)  found_right  = 1;
        T_STREQ(bg->anchors[i].relative, "$parent");
    }
    T_ASSERT(found_top);
    T_ASSERT(found_bottom);
    T_ASSERT(found_left);
    T_ASSERT(found_right);

    SC2_LayoutShutdown();
}

/* ---- Test: anchor parsing ---- */
TEST(sc2_layout, layout_anchors_parsed) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestTemplates.SC2Layout"));

    sc2Frame_t *base = SC2_LayoutFindTemplate("TestBaseTemplate");
    T_NOT_NULL(base);
    T_EQ(base->num_anchors, 2);

    /* First anchor: Top, Min, offset 0 */
    T_EQ(base->anchors[0].side, SC2_SIDE_TOP);
    T_EQ(base->anchors[0].pos, SC2_POS_MIN);
    T_EQ(base->anchors[0].offset, 0);
    T_STREQ(base->anchors[0].relative, "$parent");

    /* Second anchor: Left, Min, offset 0 */
    T_EQ(base->anchors[1].side, SC2_SIDE_LEFT);
    T_EQ(base->anchors[1].pos, SC2_POS_MIN);

    SC2_LayoutShutdown();
}

/* ---- Test: texture references parsed ---- */
TEST(sc2_layout, layout_textures_parsed) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestTemplates.SC2Layout"));

    sc2Frame_t *container = SC2_LayoutFindTemplate("TestContainerTemplate");
    T_NOT_NULL(container);

    /* Background image child has a texture */
    sc2Frame_t *bg = container->children[0];
    T_NOT_NULL(bg);
    T_ASSERT(bg->num_textures > 0);
    T_ASSERT(bg->textures[0].flags & SC2_TEX_HAS_TEXTURE);
    T_STREQ(bg->textures[0].resource, "@@Test/Background");

    SC2_LayoutShutdown();
}

/* ---- Test: frame tree flattening ---- */
TEST(sc2_layout, layout_flatten_to_frames) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestGameUI.SC2Layout"));
    T_ASSERT(SC2_LayoutFlatten("TestGameUI"));

    /* Build the frame array from the TestGameUI root */
    uint32_t count = 0;
    sc2BaseFrame_t *frames = SC2_LayoutGetFrames(&count);

    /* Should have at least the GameUI frame and its direct children */
    T_ASSERT(count >= 5);

    /* First frame should be the root TestGameUI */
    T_EQ(frames[0].type, FT_FRAME);
    T_ASSERT(frames[0].size.width > 0 || frames[0].size.height > 0 ||
           frames[0].parent_index == (uint32_t)-1);
    sc2BaseFrame_t *background = SC2_LayoutFindFrameByName("CommandBackground");
    sc2BaseFrame_t *label = SC2_LayoutFindFrameByName("UnitName");
    T_NOT_NULL(background);
    T_EQ(background->image, 17);
    T_NOT_NULL(label);
    T_FEQ(label->size.width, 200.0f, 0.001f);
    T_FEQ(label->size.height, 20.0f, 0.001f);

    SC2_LayoutShutdown();
}


static cstring_t sc2_layout_native_controls_xml =
    "<Desc>"
    "<Frame type=\"FileListBox\" name=\"BaseList\">"
    "<Width val=\"280\"/><Height val=\"140\"/><Alpha val=\"230\"/>"
    "<Text val=\"@UI/LongLocalizedMenuStringLongLocalizedMenuStringLongLocalizedMenuStringLongLocalizedMenuStringLongLocalizedMenuString\"/><Style val=\"@@StandardListBox\"/>"
    "<BackgroundImage val=\"$root/StandardTemplates/StandardListBoxBackground\"/>"
    "<SelectedImage val=\"$root/StandardTemplates/StandardListBoxItemSelectedImage\"/>"
    "<ItemHeight val=\"30\"/><ItemStyle val=\"@UI/MapItem\"/><LabelStyle val=\"@UI/MapLabel\"/>"
    "<RequiredDefines val=\"Prot|Terr|Zerg\"/><Insets top=\"6\" left=\"16\" bottom=\"12\" right=\"22\"/>"
    "<Frame type=\"Image\" name=\"NormalImage\"><Texture val=\"@UI/Base\" layer=\"0\"/>"
    "<TextureType val=\"Border\" layer=\"0\"/></Frame>"
    "<Frame type=\"Image\" name=\"HoverImage\"><Texture val=\"@UI/Hover\"/>"
    "<TextureType val=\"HorizontalBorder\"/></Frame></Frame>"
    "<Frame type=\"FileListBox\" name=\"MapList\" template=\"BaseList\">"
    "<Frame type=\"Image\" name=\"NormalImage\"><Texture val=\"@UI/Override\" layer=\"1\"/>"
    "<TextureType val=\"EndCap\" layer=\"1\"/><TextureCoords top=\"0.2\" left=\"0.1\" bottom=\"0.8\" right=\"0.9\" layer=\"1\"/>"
    "</Frame></Frame></Desc>";

static int sc2_layout_read_native_controls(cstring_t filename, void **buf) {
    size_t size = strlen(sc2_layout_native_controls_xml);
    (void)filename;
    *buf = malloc(size + 1);
    if (!*buf) return -1;
    memcpy(*buf, sc2_layout_native_controls_xml, size + 1);
    return (int)size;
}

static void sc2_layout_free_native_controls(void *buf) { free(buf); }
static int sc2_layout_layer_image_index(cstring_t name) {
    if (!strcmp(name, "@UI/Base")) return 21;
    if (!strcmp(name, "@UI/Override")) return 22;
    return test_image_index(name);
}

TEST(sc2_layout, native_control_properties_and_layered_template_override) {
    setup_sc2_layout_tests();
    sc2LayoutImport_t saved = sc2_layout_import;
    SC2_LayoutInit();
    sc2_layout_import.FS_ReadFile = sc2_layout_read_native_controls;
    sc2_layout_import.FS_FreeFile = sc2_layout_free_native_controls;
    sc2_layout_import.ImageIndex = sc2_layout_layer_image_index;
    T_ASSERT(SC2_LayoutParseFile("synthetic-native-controls.SC2Layout"));
    T_ASSERT(SC2_LayoutFlatten("MapList"));

    sc2BaseFrame_t *list = SC2_LayoutFindFrameByName("MapList");
    sc2BaseFrame_t *normal = SC2_LayoutFindFrameByName("NormalImage");
    sc2BaseFrame_t *hover = SC2_LayoutFindFrameByName("HoverImage");
    T_NOT_NULL(list); T_NOT_NULL(normal); T_NOT_NULL(hover);
    T_STREQ(list->text, "@UI/LongLocalizedMenuStringLongLocalizedMenuStringLongLocalizedMenuStringLongLocalizedMenuStringLongLocalizedMenuString");
    T_STREQ(list->style, "@@StandardListBox");
    T_STREQ(list->item_style, "@UI/MapItem");
    T_STREQ(list->label_style, "@UI/MapLabel");
    T_STREQ(list->required_defines, "Prot|Terr|Zerg");
    T_STREQ(list->background_image, "$root/StandardTemplates/StandardListBoxBackground");
    T_STREQ(list->selected_image, "$root/StandardTemplates/StandardListBoxItemSelectedImage");
    T_EQ(list->item_height, 30);
    T_FEQ(list->size.width, 280.0f, 0.001f); T_FEQ(list->size.height, 140.0f, 0.001f);
    T_FEQ(list->alpha, 230.0f / 255.0f, 0.001f);
    T_FEQ(list->backdrop.insets[0], 6.0f, 0.001f); T_FEQ(list->backdrop.insets[1], 16.0f, 0.001f);
    T_FEQ(list->backdrop.insets[2], 12.0f, 0.001f); T_FEQ(list->backdrop.insets[3], 22.0f, 0.001f);
    sc2Frame_t *parsed = SC2_LayoutFindTemplate("MapList");
    sc2Frame_t *parsed_normal = NULL;
    FOR_LOOP(i, parsed->num_children)
        if (!strcmp(parsed->children[i]->name, "NormalImage")) parsed_normal = parsed->children[i];
    T_NOT_NULL(parsed_normal);
    T_EQ(parsed_normal->num_textures, 2);
    T_STREQ(parsed_normal->textures[0].resource, "@UI/Base");
    T_STREQ(parsed_normal->textures[1].resource, "@UI/Override");
    T_EQ(normal->image, 21u); T_ASSERT(normal->border); T_ASSERT(!normal->end_cap);
    T_ASSERT(hover->horizontal_border);

    sc2_layout_import.active_texture_layer = 1;
    T_ASSERT(SC2_LayoutFlatten("MapList"));
    normal = SC2_LayoutFindFrameByName("NormalImage");
    T_EQ(normal->image, 22u); T_ASSERT(!normal->border); T_ASSERT(normal->end_cap);
    T_FEQ(normal->texcoord.x, 0.1f, 0.001f); T_FEQ(normal->texcoord.y, 0.2f, 0.001f);
    T_FEQ(normal->texcoord.w, 0.8f, 0.001f); T_FEQ(normal->texcoord.h, 0.6f, 0.001f);
    parsed_normal->textures[1].flags |= SC2_TEX_LAYER_HIDDEN;
    T_ASSERT(SC2_LayoutFlatten("MapList"));
    normal = SC2_LayoutFindFrameByName("NormalImage");
    T_EQ(normal->image, 21u); T_ASSERT(normal->border); T_ASSERT(!normal->end_cap);
    SC2_LayoutShutdown();
    sc2_layout_import = saved;
}

/* ---- Test: multiple parses accumulate templates ---- */
TEST(sc2_layout, layout_multiple_parses) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();

    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestConstants.SC2Layout"));
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestIncluded.SC2Layout"));

    /* Both should be findable */
    T_NOT_NULL(SC2_LayoutFindTemplate("IncludedFrame"));
    cstring_t red = SC2_LayoutResolveConstant("##TestColorRed");
    T_NOT_NULL(red);

    SC2_LayoutShutdown();
}

/* ---- Test: reinit clears state ---- */
TEST(sc2_layout, layout_reinit_clears) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestIncluded.SC2Layout"));
    T_NOT_NULL(SC2_LayoutFindTemplate("IncludedFrame"));

    SC2_LayoutShutdown();
    SC2_LayoutInit();

    /* After reinit, template should not be found */
    T_NULL(SC2_LayoutFindTemplate("IncludedFrame"));

    SC2_LayoutShutdown();
}

/* ---- Test: constant reference in anchor offset ---- */
TEST(sc2_layout, layout_constant_offset) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestGameUI.SC2Layout"));

    sc2Frame_t *gameui = SC2_LayoutFindTemplate("TestGameUI");
    T_NOT_NULL(gameui);

    /* ActionButton01 has anchor with #TestGap offset (should be "4") */
    sc2Frame_t *button = gameui->children[1];
    T_NOT_NULL(button);
    T_ASSERT(button->num_anchors > 0);

    /* The constant value "4" should have been parsed as offset 4 */
    T_EQ(button->anchors[0].offset, 4);

    SC2_LayoutShutdown();
}

/* ---- Test: multiple textures (layers) ---- */
TEST(sc2_layout, layout_texture_layers) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestTemplates.SC2Layout"));

    /* TestColorBox has no textures defined — verify empty state */
    sc2Frame_t *box = SC2_LayoutFindTemplate("TestColorBox");
    T_NOT_NULL(box);
    T_EQ(box->num_textures, 0);

    /* Background has exactly 1 texture */
    sc2Frame_t *container = SC2_LayoutFindTemplate("TestContainerTemplate");
    T_NOT_NULL(container);
    sc2Frame_t *bg = container->children[0];
    T_EQ(bg->num_textures, 1);

    SC2_LayoutShutdown();
}

/* ---- Test: flattened frames from test fixture have valid parent structure ---- */
TEST(sc2_layout, layout_flattened_frames_hierarchy) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestGameUI.SC2Layout"));
    T_ASSERT(SC2_LayoutFlatten("TestGameUI"));

    uint32_t count = 0;
    sc2BaseFrame_t *frames = SC2_LayoutGetFrames(&count);
    T_ASSERT(count >= 5);

    /* Root: parent_index == -1 */
    T_EQ(frames[0].parent_index, (uint32_t)-1);

    /* All non-root frames must have a valid parent_index */
    for (uint32_t i = 1; i < count; i++)
        T_ASSERT(frames[i].parent_index < count);

    SC2_LayoutShutdown();
}

/* ---- Test: SC2_LayoutFindFrameByType returns correct root types ---- */
TEST(sc2_layout, layout_find_by_type) {
    setup_sc2_layout_tests();
    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestGameUI.SC2Layout"));
    T_ASSERT(SC2_LayoutFlatten("TestGameUI"));

    /* GameUI root should be findable */
    sc2BaseFrame_t *gameui = SC2_LayoutFindFrameByType(SC2_FRAMETYPE_GAME_UI);
    T_NOT_NULL(gameui);
    T_EQ(gameui->parent_index, (uint32_t)-1);

    /* TestGameUI fixture has a GameUI type root; child panels may not exist
     * since TestGameUI.SC2Layout doesn't define ConsolePanel/ResourcePanel. */
    sc2BaseFrame_t *console = SC2_LayoutFindFrameByType(SC2_FRAMETYPE_CONSOLE_PANEL);
    sc2BaseFrame_t *resource = SC2_LayoutFindFrameByType(SC2_FRAMETYPE_RESOURCE_PANEL);
    /* These are allowed to be NULL since the test fixture doesn't define them.
     * The important thing is they don't crash and return the expected type when present. */
    if (console) T_ASSERT(console->parent_index != (uint32_t)-1);
    if (resource) T_ASSERT(resource->parent_index != (uint32_t)-1);

    SC2_LayoutShutdown();
}


/* The archive fixture exercises multi-file glue template inheritance independently of the shipped menu. */
TEST(sc2_layout, layout_build_main_menu) {
    setup_sc2_layout_tests();

    SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/Common/StandardConstants.SC2Layout"));
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/Common/StandardTemplates.SC2Layout"));
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/Glue/GlueMainMenu.SC2Layout"));
    T_ASSERT(SC2_LayoutFlatten("GlueMainMenu"));

    uint32_t count = 0;
    sc2BaseFrame_t *frames = SC2_LayoutGetFrames(&count);
    (void)frames;
    T_ASSERT(count >= 6);

    sc2BaseFrame_t *root = SC2_LayoutFindFrameByName("GlueMainMenu");
    T_NOT_NULL(root);
    T_EQ(root->parent_index, (uint32_t)-1);

    sc2BaseFrame_t *campaign = SC2_LayoutFindFrameByName("CampaignButton");
    sc2BaseFrame_t *custom   = SC2_LayoutFindFrameByName("CustomButton");
    sc2BaseFrame_t *options  = SC2_LayoutFindFrameByName("OptionsButton");
    sc2BaseFrame_t *quit     = SC2_LayoutFindFrameByName("QuitButton");
    T_NOT_NULL(campaign);
    T_NOT_NULL(custom);
    T_NOT_NULL(options);
    T_NOT_NULL(quit);

    T_FEQ(campaign->size.width, 300.0f, 0.01f);
    T_FEQ(campaign->size.height, 60.0f, 0.01f);
    T_FEQ(custom->size.width, 300.0f, 0.01f);
    T_FEQ(quit->size.width, 300.0f, 0.01f);

    SC2_LayoutShutdown();
}

/* Native console cameras survive flattening and partial template overrides, including explicit zeroes. */
TEST(sc2_layout, model_camera_payload) {
    setup_sc2_layout_tests(); SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/TestTemplates.SC2Layout"));
    T_ASSERT(SC2_LayoutFlatten("ConsoleModelBase"));
    sc2Frame_t *base = SC2_LayoutFindTemplate("ConsoleModelBase");
    T_NOT_NULL(base); T_NOT_NULL(base->resolved_frame);
    uiModel_t model = base->resolved_frame->model;
    T_EQ(base->resolved_frame->model_flags, BZ_SC2_MODEL_FIELDS);
    T_FEQ(model.pos.x, -1, .0001f); T_FEQ(model.pos.y, -1, .0001f);
    T_FEQ(model.eye.y, -5, .0001f); T_FEQ(model.scale.z, 1, .0001f);
    T_FEQ(model.znear, 1, .0001f); T_FEQ(model.zfar, 1000, .0001f);
    T_FEQ(model.aspect, 4.0f / 3, .0001f); T_EQ(model.projection, UI_MODEL_ORTHOGRAPHIC);
    T_ASSERT(SC2_LayoutFlatten("ConsoleModelOverride"));
    sc2Frame_t *child = SC2_LayoutFindTemplate("ConsoleModelOverride");
    T_NOT_NULL(child); T_NOT_NULL(child->resolved_frame);
    model = child->resolved_frame->model;
    T_EQ(child->resolved_frame->model_flags, BZ_SC2_MODEL_FIELDS);
    T_FEQ(model.pos.x, 0, .0001f); T_FEQ(model.pos.y, 0, .0001f);
    T_FEQ(model.eye.y, -5, .0001f); T_FEQ(model.fov, 60, .0001f);
    T_EQ(model.projection, UI_MODEL_PERSPECTIVE);
    SC2_LayoutShutdown();
}

/* Widening a viewport expands horizontal space, retaining authored size and bottom/side anchors. */
TEST(sc2_layout, model_camera_widescreen) {
    uiModel_t model = { .eye = {0,-5,0}, .pos = {-1,-1,0}, .scale = {1,1,1},
        .fov = 90, .znear = 1, .zfar = 1000, .aspect = 4.0f / 3, .projection = UI_MODEL_ORTHOGRAPHIC };
    mat4_t narrow, wide;
    M_ModelMatrix(&model, 4.0f / 3, &narrow); M_ModelMatrix(&model, 16.0f / 9, &wide);
    vec3_t a = Matrix4_multiply_vector3(&narrow, &(vec3_t){0,0,0});
    vec3_t b = Matrix4_multiply_vector3(&wide, &(vec3_t){0,0,0});
    T_FEQ(a.x, -1, .0001f); T_FEQ(b.x, a.x, .0001f); T_FEQ(a.y, -1, .0001f);
    T_FEQ(b.y, a.y, .0001f);
    a = Matrix4_multiply_vector3(&narrow, &(vec3_t){.5f,0,.25f});
    b = Matrix4_multiply_vector3(&wide, &(vec3_t){.5f,0,.25f});
    T_FEQ(b.y, a.y, .0001f); T_FEQ((b.x + 1) * (16.0f/9), (a.x + 1) * (4.0f/3), .0001f);
    model.pos.x = 1; M_ModelMatrix(&model, 16.0f/9, &wide);
    b = Matrix4_multiply_vector3(&wide, &(vec3_t){0,0,0}); T_FEQ(b.x, 1, .0001f);
    model.projection = UI_MODEL_PERSPECTIVE; model.pos = (vec3_t){0};
    M_ModelMatrix(&model, 16.0f/9, &wide);
    b = Matrix4_multiply_vector3(&wide, &(vec3_t){0,0,0});
    T_FEQ(b.x, 0, .0001f); T_FEQ(b.y, 0, .0001f); T_ASSERT(b.z > -1 && b.z < 1);
}

TEST(sc2_layout, native_minimap_templates_merge_icons_and_center_atlas) {
    setup_sc2_layout_tests(); SC2_LayoutInit();
    T_ASSERT(SC2_LayoutParseFile("UI/Layout/UI/MinimapPanel.SC2Layout"));
    T_ASSERT(SC2_LayoutFlatten("MinimapPanelTemplate"));
    sc2BaseFrame_t *ping=SC2_LayoutFindFrameByName("PingButton");
    sc2BaseFrame_t *terrain=SC2_LayoutFindFrameByName("TerrainButton");
    T_NOT_NULL(ping); T_NOT_NULL(terrain);
    sc2BaseFrame_t *icon=SC2_LayoutFindChildFrame(ping,"Icon");
    sc2BaseFrame_t *other=SC2_LayoutFindChildFrame(terrain,"Icon");
    sc2BaseFrame_t *normal=SC2_LayoutFindChildFrame(ping,"NormalImage");
    T_NOT_NULL(icon); T_NOT_NULL(other); T_NOT_NULL(normal);
    T_ASSERT(icon!=other); T_EQ(icon->image,17);
    T_EQ(icon->points.x[FPP_MIN].relative_index,ping->number);
    T_EQ(other->points.x[FPP_MAX].relative_index,terrain->number);
    T_ASSERT(normal->points.x[FPP_MID].used);
    T_ASSERT(!normal->points.x[FPP_MIN].used);
    T_FEQ(normal->texcoord.h,0.5f,0.001f);
    T_ASSERT(normal->number<icon->number);
    SC2_LayoutShutdown();
}

static cstring_t sc2_layout_selected_xml =
    "<Desc><!-- selection fixture -->"
    "<Frame type='Button' Name='Navigation'>"
    "menu text and non-element content should be ignored"
    "<Frame type='Frame' Name='HitTestFrame'>"
    "<Anchor side='Left' relative='$parent' pos='Min' offset='2'/>"
    "</Frame>"
    "<StateGroup name='AspectRatioState'><State name='Wide'>"
    "<Action frame='$this/HitTestFrame' type='SetAnchor' side='Left' relative='$parent' pos='Max' offset='23'/>"
    "<Action frame='$this/HitTestFrame' type='SetProperty' style='WideHitTarget'/>"
    "</State></StateGroup></Frame>"
    "<Frame type='Frame' Name='NotSelected'><Width val='999'/></Frame></Desc>";

static int sc2_layout_read_selected(cstring_t filename, void **buf) {
    size_t size = strlen(sc2_layout_selected_xml);
    (void)filename;
    *buf = malloc(size + 1);
    if (!*buf) return -1;
    memcpy(*buf, sc2_layout_selected_xml, size + 1);
    return (int)size;
}

static void sc2_layout_free_selected(void *buf) { free(buf); }

TEST(sc2_layout, parse_selected_aspect_state_and_non_element_content) {
    setup_sc2_layout_tests();
    sc2LayoutImport_t saved = sc2_layout_import;
    static cstring_t const selected[] = { "Navigation", NULL };
    SC2_LayoutInit();
    sc2_layout_import.FS_ReadFile = sc2_layout_read_selected;
    sc2_layout_import.FS_FreeFile = sc2_layout_free_selected;
    sc2_layout_import.aspect_state = "Wide";

    T_ASSERT(SC2_LayoutParseSelected("synthetic-selected.SC2Layout", selected));
    sc2Frame_t *navigation = SC2_LayoutFindTemplate("Navigation");
    T_NOT_NULL(navigation);
    T_NULL(SC2_LayoutFindTemplate("NotSelected"));
    T_EQ(navigation->num_children, 1);
    sc2Frame_t *hit_test = navigation->children[0];
    T_STREQ(hit_test->name, "HitTestFrame");
    T_STREQ(hit_test->style, "WideHitTarget");
    T_ASSERT(hit_test->flags & SC2_FRAME_HAS_STYLE);
    T_EQ(hit_test->num_anchors, 1);
    T_EQ(hit_test->anchors[0].side, SC2_SIDE_LEFT);
    T_EQ(hit_test->anchors[0].pos, SC2_POS_MAX);
    T_EQ(hit_test->anchors[0].offset, 23);
    T_STREQ(hit_test->anchors[0].relative, "$parent");

    SC2_LayoutShutdown();
    sc2_layout_import = saved;
}
