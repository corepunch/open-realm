static uint32_t galaxy_test_region_shape_calls;
static int galaxy_test_doodad_marker;
static void *galaxy_test_doodad(uint32_t id) { return id==83 ? &galaxy_test_doodad_marker : NULL; }
static uint32_t galaxy_test_region_count(uint32_t id) { return id==7 ? 2 : 0; }
static bool galaxy_test_region_shape(uint32_t id,uint32_t i,float *x1,float *y1,float *x2,float *y2,uint8_t *kind,bool *positive) {
    if(id!=7||i>1||!x1||!y1||!x2||!y2||!kind||!positive)return false;
    galaxy_test_region_shape_calls++;
    *x1=5;*y1=5;*x2=i?1:4;*y2=i?0:3;*kind=i?2:3;*positive=!i;return true;
}
static bool galaxy_test_region_bounds(float *x1,float *y1,float *x2,float *y2) { *x1=0;*y1=0;*x2=20;*y2=20;return true; }
static bool galaxy_test_region_id_by_name(cstring_t name,uint32_t *id) { if(name&&!strcmp(name,"Authored Region")){*id=7;return true;}return false; }
TEST(galaxy, vm_map_region_id_uses_authored_region) {
    gal_state_t s = gal_new();
    galaxy_test_region_shape_calls = 0;
    galaxy_reset(); gal_use_natives(); sc2_galaxy_region_shape_count=galaxy_test_region_count; sc2_galaxy_region_shape=galaxy_test_region_shape; sc2_galaxy_map_bounds=galaxy_test_region_bounds; sc2_galaxy_region_id_by_name=galaxy_test_region_id_by_name; sc2_galaxy_doodad_from_id=galaxy_test_doodad;
    T_ASSERT(gal_parse(&s,
        "native region RegionFromId(int id);\n"
        "native bool RegionContainsPoint(region r, point p);\n"
        "native point Point(fixed x, fixed y);\n"
        "native fixed PointGetX(point p);\n"
        "native fixed PointGetY(point p);\n"
        "native point RegionGetCenter(region r);\n"
        "native point RegionGetBoundsMin(region r);\n"
        "native point RegionGetBoundsMax(region r);\n"
        "native region RegionFromName(string name);\n"
        "native doodad DoodadFromId(int id);\n"
        "native region RegionEntireMap();\n"
        "native region RegionPlayableMap();\n"
        "native void RegionPlayableMapSet(region r);\n"
        "native point RegionRandomPoint(region r);\n"
        "native void TestFail(string message);\n"
        "region gv_r; region gv_r2; point gv_p; point gv_c; point gv_lo; point gv_hi;\n"
        "void check_region() {\n"
        "gv_r=RegionFromId(7); gv_r2=RegionFromId(7);\n"
        "if (gv_r==null) { TestFail(\"region id lookup\"); }\n"
        "if (gv_r!=gv_r2) { TestFail(\"cached region identity\"); }\n"
        "if (RegionContainsPoint(gv_r,Point(5.0,5.0))) { TestFail(\"negative circle\"); }\n"
        "if (!RegionContainsPoint(gv_r,Point(7.0,5.0))) { TestFail(\"diamond containment\"); }\n"
        "if (RegionFromName(\"Authored Region\")!=gv_r) { TestFail(\"region name lookup\"); }\n"
        "gv_c=RegionGetCenter(gv_r); gv_lo=RegionGetBoundsMin(gv_r); gv_hi=RegionGetBoundsMax(gv_r);\n"
        "if (PointGetX(gv_c)!=5.0 || PointGetY(gv_c)!=5.0) { TestFail(\"shape weighted center\"); }\n"
        "if (PointGetX(gv_lo)!=1.0 || PointGetY(gv_lo)!=2.0 || PointGetX(gv_hi)!=9.0 || PointGetY(gv_hi)!=8.0) { TestFail(\"diamond bounds\"); }\n"
        "RegionPlayableMapSet(gv_r);\n"
        "if (RegionPlayableMap()!=gv_r) { TestFail(\"playable region\"); }\n"
        "if (RegionEntireMap()==null) { TestFail(\"entire map region\"); }\n"
        "if (RegionFromName(\"missing\")!=null) { TestFail(\"missing region\"); }\n"
        "if (DoodadFromId(83)==null || DoodadFromId(99999)!=null) { TestFail(\"doodad ID lookup\"); }\n"
        "gv_p=RegionRandomPoint(gv_r);\n"
        "if (!RegionContainsPoint(gv_r,gv_p)) { TestFail(\"random point\"); }\n"
        "}\n"));
    jass_callbyname(s.j, "check_region", false);
    bool passed = !jass_rterror_pending(s.j);
    T_ASSERT(galaxy_test_region_shape_calls == 2);
    jass_callbyname(s.j, "check_region", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    T_ASSERT(galaxy_test_region_shape_calls == 2);
    galaxy_reset();
    sc2_galaxy_region_shape_count=galaxy_test_region_count;
    sc2_galaxy_region_shape=galaxy_test_region_shape;
    sc2_galaxy_map_bounds=galaxy_test_region_bounds;
    sc2_galaxy_region_id_by_name=galaxy_test_region_id_by_name;
    jass_callbyname(s.j, "check_region", false);
    T_ASSERT(!jass_rterror_pending(s.j));
    T_ASSERT(galaxy_test_region_shape_calls == 4);
    sc2_galaxy_region_shape_count=NULL; sc2_galaxy_region_shape=NULL; sc2_galaxy_map_bounds=NULL; sc2_galaxy_region_id_by_name=NULL; sc2_galaxy_doodad_from_id=NULL; galaxy_reset(); gal_destroy(&s);
    T_ASSERT(passed);
}
