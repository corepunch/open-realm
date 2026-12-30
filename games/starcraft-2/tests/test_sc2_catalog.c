/* Synthetic archive layers verify menu catalog precedence and markup cleanup. */
#include "common.h"
#include "games/starcraft-2/menu/menu_catalog.h"
#include "test.h"

extern menuImport_t mi;

static void sc2_catalog_test_read_all(cstring_t filename, menuReadFileLayerFn callback, void *userdata) {
    static char const assets_low[] = "UI/Test=Assets\\Textures\\low.dds\n";
    static char const assets_high[] = "UI/Test=Assets\\Textures\\high.dds\n";
    static char const product[] = "UI/Glues_Battlenet_TopNav_Bg=Assets\\Textures\\UI_Battlenet_Glues_TopNav_Bg.dds\n";
    static char const strings_low[] = "UI/HELLO=Low priority\n";
    static char const strings_high[] = "UI/HELLO=<s val=\"Greeting\"><h/>Hello <c val=\"Aqua\">captain</c><n/></s>\n";
    static char const navigation[] = "UI/ScreenNavigationSC2/CampaignButton=CAMPAIGN\n";
    if (!strcmp(filename, "GameData/Assets.txt")) {
        callback((handle_t)assets_low, sizeof(assets_low) - 1, userdata);
        callback((handle_t)assets_high, sizeof(assets_high) - 1, userdata);
    } else if (!strcmp(filename, "GameData/AssetsProduct.txt")) {
        callback((handle_t)product, sizeof(product) - 1, userdata);
    } else if (!strcmp(filename, "LocalizedData/GameStrings.txt")) {
        callback((handle_t)strings_low, sizeof(strings_low) - 1, userdata);
        callback((handle_t)strings_high, sizeof(strings_high) - 1, userdata);
        callback((handle_t)navigation, sizeof(navigation) - 1, userdata);
    }
}

TEST(sc2_menu, layered_catalog_lookup) {
    menuReadFileAllFn old_read_all = mi.FS_ReadFileAll;
    SC2_FreeCatalog();
    mi.FS_ReadFileAll = sc2_catalog_test_read_all;
    SC2_CatalogRequest("@@UI/Test", true);
    SC2_CatalogRequest("@UI/Glues_Battlenet_TopNav_Bg", true);
    SC2_CatalogRequest("@UI/HELLO", false);
    SC2_CatalogRequest("@UI/ScreenNavigationSC2/CampaignButton", false);
    SC2_CatalogRequest("@UI/MISSING", false);
    T_ASSERT(SC2_ReadCatalog());
    T_STREQ(SC2_CatalogValue("@@UI/Test", true), "Assets/Textures/high.dds");
    T_STREQ(SC2_CatalogValue("@UI/Glues_Battlenet_TopNav_Bg", true), "Assets/Textures/UI_Battlenet_Glues_TopNav_Bg.dds");
    T_STREQ(SC2_CatalogValue("@UI/HELLO", false), "Hello captain");
    T_STREQ(SC2_CatalogValue("@UI/ScreenNavigationSC2/CampaignButton", false), "CAMPAIGN");
    T_NULL(SC2_CatalogValue("@UI/MISSING", false));
    T_STREQ(SC2_CatalogValue("literal label", false), "literal label");
    SC2_FreeCatalog();
    mi.FS_ReadFileAll = old_read_all;
}
