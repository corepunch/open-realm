#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "games/starcraft-2/menu/menu_style.h"
#include "games/starcraft-2/menu/menu_local.h"
#include "test.h"

static cstring_t style_fixture =
    "<StyleFile>"
    "<Constant name=\"FontHeader\" val=\"UI/Fonts/Eurostile-Bol.otf\"/>"
    "<Constant name=\"BlizzardGlobal\" val=\"UI\\Fonts\\bl.ttf\"/>"
    "<FontGroup name=\"ExtHeaderFontGroup\"><CodepointRange font=\"#BlizzardGlobal\"/><CodepointRange font=\"UI\\Fonts\\EurostileExt-Med.otf\"/></FontGroup>"
    "<Constant name=\"FontHeaderExtended\" val=\"ExtHeaderFontGroup\"/>"
    "<Constant name=\"FontSizeSmall\" val=\"16\"/>"
    "<Constant name=\"ColorWhite\" val=\"255,255,255\"/>"
    "<Constant name=\"Accent\" val=\"c1ffff\"/>"
    "<Style name=\"BaseTemplate\" textcolor=\"#ColorWhite\" disabledcolor=\"888888\"/>"
    "<Style name=\"HeaderTemplate\" template=\"BaseTemplate\" font=\"#FontHeader\"/>"
    "<Style name=\"HeaderExtendedTemplate\" template=\"BaseTemplate\" font=\"#FontHeaderExtended\"/>"
    "<Style name=\"BattlenetTopNav\" template=\"HeaderExtendedTemplate\" height=\"21\" textcolor=\"9aebff\" vjustify=\"Middle\" hjustify=\"Center\" highlightcolor=\"#ColorWhite\" disabledcolor=\"39506d\"/>"
    "<Style name=\"GlueTitle\" template=\"HeaderTemplate\" height=\"38\" textcolor=\"#Accent\" vjustify=\"Middle\" hjustify=\"Left\"/>"
    "<Style name=\"ScreenButtonText\" template=\"HeaderTemplate\" height=\"14\" vjustify=\"Middle\" hjustify=\"Center\" textcolor=\"52e787\" highlightcolor=\"ffffff\"/>"
    "<Style name=\"StandardListBox\" template=\"BaseTemplate\" height=\"20\" vjustify=\"Middle\" hjustify=\"Left\"/>"
    "<Style name=\"BattlenetLoginLabel\" template=\"HeaderExtendedTemplate\" height=\"17\" textcolor=\"#ColorWhite\" styleflags=\"!Shadow|Glow|Uppercase\" glowcolor=\"008AFF\"/>"
    "<Style name=\"GlowChild\" template=\"BattlenetLoginLabel\" styleflags=\"!Glow|Shadow\" glowcolor=\"00C8FF\"/>"
    "<Style name=\"Dialog\" template=\"FontHeader\" height=\"28\"/>"
    "</StyleFile>";

static int style_read(cstring_t path, void **buf) {
    size_t size = strlen(style_fixture) + 1;
    (void)path;
    *buf = malloc(size);
    if (!*buf) return -1;
    memcpy(*buf, style_fixture, size);
    return (int)(size - 1);
}

static void style_free(void *buf) { free(buf); }

TEST(sc2_style, inherited_glue_styles_and_constants) {
    menuImport_t previous = mi;
    sc2MenuStyle_t style;
    mi.FS_ReadFile = style_read;
    mi.FS_FreeFile = style_free;

    T_ASSERT(SC2_ReadStyles());
    T_ASSERT(SC2_GetStyle("GlueTitle", &style));
    T_STREQ(style.font, "UI/Fonts/Eurostile-Bol.otf");
    T_EQ(style.height, 38);
    T_EQ(style.color.r, 193); T_EQ(style.color.g, 255); T_EQ(style.color.b, 255); T_EQ(style.color.a, 255);
    T_EQ(style.vjustify, 1); T_EQ(style.hjustify, 0);

    T_ASSERT(SC2_GetStyle("ScreenButtonText", &style));
    T_EQ(style.height, 14); T_EQ(style.hjustify, 1); T_EQ(style.vjustify, 1);
    T_EQ(style.color.r, 82); T_EQ(style.color.g, 231); T_EQ(style.color.b, 135);
    T_EQ(style.highlight.r, 255); T_EQ(style.highlight.g, 255); T_EQ(style.highlight.b, 255);
    T_EQ(style.disabled.r, 136); T_EQ(style.disabled.g, 136); T_EQ(style.disabled.b, 136);

    T_ASSERT(SC2_GetStyle("BattlenetTopNav", &style));
    T_STREQ(style.font, "UI/Fonts/EurostileExt-Med.otf");
    T_EQ(style.height, 21); T_EQ(style.hjustify, 1); T_EQ(style.vjustify, 1);
    T_EQ(style.color.r, 154); T_EQ(style.color.g, 235); T_EQ(style.color.b, 255);
    T_EQ(style.highlight.r, 255); T_EQ(style.highlight.g, 255); T_EQ(style.highlight.b, 255);
    T_EQ(style.disabled.r, 57); T_EQ(style.disabled.g, 80); T_EQ(style.disabled.b, 109);

    T_ASSERT(SC2_GetStyle("StandardListBox", &style));
    T_EQ(style.height, 20); T_EQ(style.hjustify, 0); T_EQ(style.vjustify, 1);
    T_ASSERT(SC2_GetStyle("BattlenetLoginLabel", &style));
    T_ASSERT(style.glow);
    T_EQ(style.glow_color.r, 0); T_EQ(style.glow_color.g, 138); T_EQ(style.glow_color.b, 255);
    T_ASSERT(SC2_GetStyle("GlowChild", &style));
    T_ASSERT(!style.glow);
    T_EQ(style.glow_color.r, 0); T_EQ(style.glow_color.g, 200); T_EQ(style.glow_color.b, 255);
    T_ASSERT(SC2_GetStyle("Dialog", &style));
    T_STREQ(style.font, "UI/Fonts/Eurostile-Bol.otf");
    T_EQ(style.height, 28);
    T_ASSERT(!SC2_GetStyle("missing", &style));
    SC2_FreeStyles();
    mi = previous;
}
