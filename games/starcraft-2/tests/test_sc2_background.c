#include "common.h"
#include "games/starcraft-2/menu/menu_background.h"
#include "test.h"
#include <math.h>

extern menuImport_t mi;

static void sc2_background_test_read_all(cstring_t filename, menuReadFileLayerFn callback, void *userdata) {
    static char const layout[] = "<Root><State name=\"Planets\"><When ActiveCutscene=\"Cutscenes/MainMenuSpace.SC2Cutscene\"/></State></Root>";
    static char const cutscene[] = "<Root><CCutsceneNodeActiveCamera><CCutsceneElementActiveCamera objectGuid=\"camera\"/></CCutsceneNodeActiveCamera><CCutsceneNodeActiveLight><CCutsceneElementActiveLight lightID=\"GlueBackground\"/></CCutsceneNodeActiveLight><CCutsceneNodeActor guid=\"camera\" modelLink=\"MainMenuSpace\"/></Root>";
    static char const models[] = "<Catalog><CModel id=\"Other\"><Model value=\"wrong.m3\"/></CModel><CModel id=\"MainMenuSpace\" parent=\"UIGlue\"/><CModel id=\"UIGlue\"><Model value=\"Assets\\UI\\Glues\\##id##\\##id##.m3\"/></CModel></Catalog>";
    static char const lights[] = "<Catalog><CLight id=\"GlueBackground\"><ToDInfoArray index=\"0\" AmbientColor=\"0.082353,0.145098,0.141176\"><Param index=\"HDRSpecMultiplier\" value=\"2.63\"/><DirectionalLight index=\"Key\"><SpecularColor value=\"0.654902,0.847059,1.0\"/><SpecColorMultiplier value=\"1.928\"/><Color value=\"0.737255,0.886275,1.000000\"/><ColorMultiplier value=\"1.799000\"/><Direction value=\"0.169115,-0.974000,-0.150743\"/></DirectionalLight><DirectionalLight index=\"Fill\"><Color value=\"1.000000,0.321569,0.301961\"/><ColorMultiplier value=\"0.275000\"/><Direction value=\"-0.226722,0.930757,-0.286859\"/></DirectionalLight><DirectionalLight index=\"Back\"><Color value=\"0.349020,0.486275,1.000000\"/><ColorMultiplier value=\"1.884000\"/><Direction value=\"0.753593,-0.619669,-0.219336\"/></DirectionalLight></ToDInfoArray></CLight></Catalog>";
    if (!strcasecmp(filename, "UI/Layout/Glue/ScreenBackgroundSC2.SC2Layout"))
        callback((handle_t)layout, sizeof(layout) - 1, userdata);
    else if (!strcasecmp(filename, "Cutscenes/MainMenuSpace.SC2Cutscene"))
        callback((handle_t)cutscene, sizeof(cutscene) - 1, userdata);
    else if (!strcasecmp(filename, "GameData/ModelData.xml"))
        callback((handle_t)models, sizeof(models) - 1, userdata);
    else if (!strcasecmp(filename, "GameData/LightData.xml"))
        callback((handle_t)lights, sizeof(lights) - 1, userdata);
}

TEST(sc2_menu, retail_background_path) {
    menuReadFileAllFn old_read_all = mi.FS_ReadFileAll;
    char path[128] = {0};
    environLight_t lights[3] = {0};
    mi.FS_ReadFileAll = sc2_background_test_read_all;
    T_ASSERT(SC2_RetailBackgroundPath(path, sizeof(path), NULL));
    T_STREQ(path, "Assets\\UI\\Glues\\MainMenuSpace\\MainMenuSpace.m3");
    T_ASSERT(SC2_RetailBackgroundPath(path, sizeof(path), lights));
    T_ASSERT(lights[0].valid && lights[1].valid && lights[2].valid);
    T_EQ(lights[0].type, 1);
    T_FEQ(lights[0].specular.z, 1.928f * 2.63f, 0.00001f);
    T_FEQ(lights[1].specular.z, 0, 0.00001f);
    T_ASSERT(fabsf(lights[0].ambient.x - 0.082353f) < 0.00001f);
    T_ASSERT(fabsf(lights[0].ambient.y - 0.145098f) < 0.00001f);
    T_ASSERT(fabsf(lights[0].color.z - 1.0f) < 0.00001f);
    T_ASSERT(fabsf(lights[0].intensity - 1.799f) < 0.00001f);
    T_ASSERT(fabsf(lights[0].dir.x + 0.169115f) < 0.00001f);
    T_ASSERT(fabsf(lights[0].dir.y - 0.974f) < 0.00001f);
    T_ASSERT(fabsf(lights[0].dir.z - 0.150743f) < 0.00001f);
    T_ASSERT(fabsf(lights[0].ambient_intensity - 1.0f) < 0.00001f);
    T_ASSERT(fabsf(lights[1].ambient_intensity) < 0.00001f && fabsf(lights[2].ambient_intensity) < 0.00001f);
    T_ASSERT(fabsf(lights[1].ambient.x) < 0.00001f && fabsf(lights[2].ambient.x) < 0.00001f);
    T_ASSERT(fabsf(lights[1].color.x - 1.0f) < 0.00001f);
    T_ASSERT(fabsf(lights[1].intensity - 0.275f) < 0.00001f);
    T_ASSERT(fabsf(lights[1].dir.x - 0.226722f) < 0.00001f);
    T_ASSERT(fabsf(lights[2].color.z - 1.0f) < 0.00001f);
    T_ASSERT(fabsf(lights[2].intensity - 1.884f) < 0.00001f);
    T_ASSERT(lights[0].next == &lights[1] && lights[1].next == &lights[2] && !lights[2].next);
    T_ASSERT(!SC2_RetailBackgroundPath(path, 8, NULL));
    mi.FS_ReadFileAll = old_read_all;
}
