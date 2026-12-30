#include "games/starcraft-2/common/sc2_catalog_query_build.h"
#include "games/starcraft-2/common/sc2_presentation.h"
#include "games/starcraft-2/common/sc2_userdata.h"
#include "games/starcraft-2/game/galaxy/galaxy_catalog_enum.h"

TEST(galaxy, userdata_sparse_slots_return_declared_type_defaults) {
    T_STREQ(sc2_userdata_typed_default("User"), "|");
    T_STREQ(sc2_userdata_typed_default("Int"), "0");
    T_STREQ(sc2_userdata_typed_default("String"), "");
    T_ASSERT(sc2_userdata_typed_default("NotAUserDataType") == NULL);
    char type[32],instance[64];
    T_ASSERT(sc2_userdata_reference_type("",type,sizeof(type))); T_STREQ(type,"");
    T_ASSERT(sc2_userdata_reference_instance("",instance,sizeof(instance))); T_STREQ(instance,"");
    T_ASSERT(sc2_userdata_reference_type("CampaignPerkGroup;GPType1",type,sizeof(type))); T_STREQ(type,"CampaignPerkGroup");
    T_ASSERT(sc2_userdata_reference_instance("CampaignPerkGroup;GPType1",instance,sizeof(instance))); T_STREQ(instance,"GPType1");
    T_ASSERT(!sc2_userdata_reference_instance(";",instance,sizeof(instance)));
}

TEST(galaxy, catalog_class_ids_read_typed_vm_integer_globals) {
    gal_state_t s=gal_new();
    T_ASSERT(gal_run(&s,"const int c_classIdCAbilEffectTarget = 15; int c_classIdCUnitHero = 1; void main() {}"));
    int32_t value=-1;
    T_ASSERT(jass_globalinteger(s.j,"c_classIdCAbilEffectTarget",&value)); T_EQ(value,15);
    T_ASSERT(jass_globalinteger(s.j,"c_classIdCUnitHero",&value)); T_EQ(value,1);
    T_ASSERT(!jass_globalinteger(s.j,"missingClass",&value));
    gal_destroy(&s);
}

TEST(galaxy, catalog_enum_value_uses_catalog_field_generated_integer) {
    gal_state_t s=gal_new();
    T_ASSERT(gal_run(&s,"const int c_mapKindMission=0; const int c_mapKindUpgrade=2; const int c_objectiveTypePrimary=1; void main() {}"));
    int32_t value=-1;
    T_ASSERT(sc2_catalog_enum_value_for_scope(s.j,"CMap","Kind","Mission",&value)); T_EQ(value,0);
    T_ASSERT(sc2_catalog_enum_value_for_scope(s.j,"CMap","Kind","Upgrade",&value)); T_EQ(value,2);
    T_ASSERT(sc2_catalog_enum_value_for_scope(s.j,"CObjective","Type","Primary",&value)); T_EQ(value,1);
    T_ASSERT(!sc2_catalog_enum_value_for_scope(s.j,"CMap","Kind","Unknown",&value));
    T_ASSERT(!sc2_catalog_enum_value_for_scope(s.j,"CMap","Kind[0]","Unknown",&value));
    gal_destroy(&s);
}

TEST(galaxy, catalog_query_uses_scope_and_preserves_reference_entries) {
    static char const *const strings[]={"","CAbilEffectTarget","Base","PsiStrike","ReferencedOnly","Cost","Energy","","Cost[0].Vital[Energy]","25","bad"};
    static sc2CatalogQueryEntry_t const entries[]={
        {7,2,SC2_CATALOG_QUERY_NO_ENTRY,1,SC2_CATALOG_QUERY_ENTRY_DEFINED|SC2_CATALOG_QUERY_ENTRY_DEFAULT},
        {7,3,0,1,SC2_CATALOG_QUERY_ENTRY_DEFINED},
        {7,4,SC2_CATALOG_QUERY_NO_ENTRY,1,0}
    };
    static sc2CatalogQueryField_t const fields[]={ {.scope=1,.name=5,.type_category=-1,.flags=SC2_CATALOG_QUERY_ARRAY} };
    static sc2CatalogQueryValue_t const values[]={ {0,8,9,SC2_CATALOG_QUERY_ANY_PLAYER},{0,8,10,2} };
    static sc2CatalogQueryOverride_t overrides[4];
    sc2CatalogQuery_t q={.entries=entries,.entry_count=3,.fields=fields,.field_count=1,.values=values,.value_count=2,.overrides=overrides,.override_capacity=4,.strings=strings,.string_count=11};
    T_ASSERT(sc2_catalog_query_entry_count(&q,7)==3);
    T_STREQ(sc2_catalog_query_entry_get(&q,7,0),"");
    T_STREQ(sc2_catalog_query_entry_get(&q,7,1),"Base");
    T_STREQ(sc2_catalog_query_entry_get(&q,7,2),"PsiStrike");
    T_STREQ(sc2_catalog_query_entry_get(&q,7,3),"ReferencedOnly");
    T_STREQ(sc2_catalog_query_entry_get(&q,7,4),"");
    T_ASSERT(sc2_catalog_query_entry_valid(&q,7,"PsiStrike"));
    T_ASSERT(!sc2_catalog_query_entry_valid(&q,7,"ReferencedOnly"));
    T_ASSERT(sc2_catalog_query_entry_default(&q,7,"Base"));
    T_STREQ(sc2_catalog_query_field_value(&q,7,"Base","Cost[0].Vital[Energy]",1),"25");
    T_STREQ(sc2_catalog_query_entry_parent(&q,7,"PsiStrike"),"Base");
    T_STREQ(sc2_catalog_query_entry_scope(&q,7,"PsiStrike"),"CAbilEffectTarget");
    T_ASSERT(sc2_catalog_query_field_count(&q,"CAbilEffectTarget")==1);
    T_STREQ(sc2_catalog_query_field_get(&q,"CAbilEffectTarget",0),"Cost");
    T_ASSERT(sc2_catalog_query_field_exists(&q,"CAbilEffectTarget","Cost"));
    T_ASSERT(sc2_catalog_query_field_is_array(&q,"CAbilEffectTarget","Cost"));
    T_STREQ(sc2_catalog_query_field_type(&q,"CAbilEffectTarget","Cost"),"");
    T_ASSERT(sc2_catalog_query_field_type_category(&q,"CAbilEffectTarget","Cost")==-1);
    T_STREQ(sc2_catalog_query_field_value(&q,7,"PsiStrike","Cost[0].Vital[Energy]",1),"25");
    T_STREQ(sc2_catalog_query_field_value(&q,7,"ReferencedOnly","Cost[0].Vital[Energy]",1),"");
    T_ASSERT(sc2_catalog_query_field_value_count(&q,7,"PsiStrike","Cost[0].Vital[Energy]",1)==1);
    int32_t n=0;
    T_ASSERT(sc2_catalog_query_field_value_as_int(&q,7,"PsiStrike","Cost[0].Vital[Energy]",1,&n)); T_ASSERT(n==25);
    T_STREQ(sc2_catalog_query_field_value(&q,7,"PsiStrike","Cost[0].Vital[Energy]",2),"bad");
    T_ASSERT(!sc2_catalog_query_field_value_as_int(&q,7,"PsiStrike","Cost[0].Vital[Energy]",2,&n));
    T_ASSERT(sc2_catalog_query_field_value_set(&q,7,"PsiStrike","Cost[0].Vital[Energy]",1,"30"));
    T_STREQ(sc2_catalog_query_field_value(&q,7,"PsiStrike","Cost[0].Vital[Energy]",1),"30");
    T_STREQ(sc2_catalog_query_field_value(&q,7,"PsiStrike","Cost[0].Vital[Energy]",2),"bad");
    T_STREQ(sc2_catalog_query_field_value(&q,7,"Base","Cost[0].Vital[Energy]",1),"25");
}

TEST(galaxy, catalog_query_modify_updates_player_override_with_retail_operations) {
    static char const *const strings[]={"","CAbilEffectTarget","Base","PsiStrike","Cost","Fixed","Cost[0].Vital[Energy]","25"};
    static sc2CatalogQueryEntry_t const entries[]={ {7,2,SC2_CATALOG_QUERY_NO_ENTRY,1,SC2_CATALOG_QUERY_ENTRY_DEFINED} };
    static sc2CatalogQueryField_t const fields[]={ {.scope=1,.name=4,.type=5,.type_category=3} };
    static sc2CatalogQueryValue_t const values[]={ {0,6,7,SC2_CATALOG_QUERY_ANY_PLAYER} };
    static sc2CatalogQueryOverride_t overrides[2];
    sc2CatalogQuery_t q={.entries=entries,.entry_count=1,.fields=fields,.field_count=1,.values=values,.value_count=1,.overrides=overrides,.override_capacity=2,.strings=strings,.string_count=8};
    char storage[32];
    T_ASSERT(sc2_catalog_query_field_value_modify(&q,7,"Base","Cost[0].Vital[Energy]",1,"3",SC2_CATALOG_QUERY_OP_ADD,storage,sizeof(storage)));
    T_STREQ(sc2_catalog_query_field_value(&q,7,"Base","Cost[0].Vital[Energy]",1),"28");
    T_ASSERT(sc2_catalog_query_field_value_modify(&q,7,"Base","Cost[0].Vital[Energy]",1,"2",SC2_CATALOG_QUERY_OP_ADD,storage,sizeof(storage)));
    T_STREQ(sc2_catalog_query_field_value(&q,7,"Base","Cost[0].Vital[Energy]",1),"30");
    T_ASSERT(sc2_catalog_query_field_value_modify(&q,7,"Base","Cost[0].Vital[Energy]",1,"0.2",SC2_CATALOG_QUERY_OP_ADD_BASE_MULTIPLY,storage,sizeof(storage)));
    T_STREQ(sc2_catalog_query_field_value(&q,7,"Base","Cost[0].Vital[Energy]",1),"35");
    T_ASSERT(sc2_catalog_query_field_value_modify(&q,7,"Base","Cost[0].Vital[Energy]",2,"custom",SC2_CATALOG_QUERY_OP_SET,storage,sizeof(storage)));
    T_STREQ(sc2_catalog_query_field_value(&q,7,"Base","Cost[0].Vital[Energy]",2),"custom");
    T_ASSERT(!sc2_catalog_query_field_value_modify(&q,7,"Base","Missing",1,"3",SC2_CATALOG_QUERY_OP_SET,storage,sizeof(storage)));
    T_ASSERT(!sc2_catalog_query_field_value_modify(&q,7,"Base","Cost[0].Vital[Energy]",1,"0",SC2_CATALOG_QUERY_OP_DIVIDE,storage,sizeof(storage)));
    T_ASSERT(!sc2_catalog_query_field_value_modify(&q,7,"Base","Cost[0].Vital[Energy]",1,"3",99,storage,sizeof(storage)));
}

TEST(galaxy, catalog_reference_parts_and_link_replacements_are_player_scoped) {
    char catalog[32],entry[64],path[128];
    T_ASSERT(sc2_catalog_reference_parts("Character,EvolutionMaster,Name[0]",catalog,sizeof(catalog),entry,sizeof(entry),path,sizeof(path)));
    T_STREQ(catalog,"Character"); T_STREQ(entry,"EvolutionMaster"); T_STREQ(path,"Name[0]");
    T_ASSERT(!sc2_catalog_reference_parts("Unit,Marine",catalog,sizeof(catalog),entry,sizeof(entry),path,sizeof(path)));
    char authored_value[]="OldAbility";
    sc2CatalogLinkReplacement_t links[4]={0}; uint32_t count=0;
    T_ASSERT(sc2_catalog_link_replacement_update(links,&count,4,1,0,"OldAbility","NewAbility"));
    T_ASSERT(sc2_catalog_link_replacement_update(links,&count,4,2,0,"OldAbility","OtherAbility"));
    T_STREQ(sc2_catalog_link_replacement_get(links,count,1,0,"OldAbility"),"NewAbility");
    T_STREQ(authored_value,"OldAbility");
    T_STREQ(sc2_catalog_link_replacement_get(links,count,2,0,"OldAbility"),"OtherAbility");
    T_STREQ(sc2_catalog_link_replacement_get(links,count,1,3,"OldAbility"),"OldAbility");
    T_ASSERT(sc2_catalog_link_replacement_update(links,&count,4,1,0,"OldAbility",""));
    T_STREQ(sc2_catalog_link_replacement_get(links,count,1,0,"OldAbility"),"OldAbility");
    T_EQ(count,1);
}

TEST(galaxy, catalog_value_substitutes_entry_id_for_short_and_long_ids) {
    sc2CatalogQueryStore_t store;
    T_ASSERT(sc2_cq_store_init(&store));
    T_STREQ(sc2_cq_substitute_id(&store,"Abil/##id##/##id##","M"),"Abil/M/M");
    char long_id[96]; memset(long_id,'L',sizeof(long_id)-1); long_id[sizeof(long_id)-1]='\0';
    char expected[256]; snprintf(expected,sizeof(expected),"Abil/%s/%s",long_id,long_id);
    T_STREQ(sc2_cq_substitute_id(&store,"Abil/##id##/##id##",long_id),expected);
    sc2_cq_store_destroy(&store);
}

static xmlDoc *test_catalog_query_read_doc(void *context,char const *root,char const *path) {
    (void)context;
    static char const manifest[]="<Includes><Catalog path=\"GameData/SC2Data.xml\"/></Includes>";
    /* This is the retail nested Cost/Vital grammar used by PsiStrikeBlink. */
    static char const data[]="<Catalog><CAbilEffectTarget id=\"PsiStrikeBlink\"><Cost><Vital index=\"Energy\" value=\"35\"/></Cost></CAbilEffectTarget><CAbilEffectTarget id=\"FenixCharge\"><Cost><Cooldown Location=\"Unit\"/></Cost></CAbilEffectTarget></Catalog>";
    char const *xml=NULL;
    if (!strcmp(root,"Swarm") && !strcmp(path,"GameData.xml")) xml=manifest;
    if (!strcmp(root,"Swarm") && !strcmp(path,"GameData/SC2Data.xml")) xml=data;
    return xml ? xmlReadMemory(xml,(int)strlen(xml),NULL,NULL,0) : NULL;
}
static xmlDoc *test_catalog_query_array_read_doc(void *context,char const *root,char const *path) {
    (void)context;
    static char const manifest[]="<Includes><Catalog path=\"GameData/MapData.xml\"/></Includes>";
    static char const data[]="<Catalog><CMap id=\"StoryMission\"><ObjectiveArray value=\"ObjectiveA\"/><ObjectiveArray value=\"ObjectiveB\"/><ObjectiveArray value=\"ObjectiveC\"/><SingletonArray value=\"Solo\"/><MixedArray index=\"1\" value=\"Explicit1\"/><MixedArray value=\"Implicit0\"/><MixedArray index=\"3\" value=\"Explicit3\"/></CMap><CMap id=\"ChildMission\" parent=\"StoryMission\"><ObjectiveArray value=\"ChildA\"/></CMap></Catalog>";
    char const *xml=NULL;
    if (!strcmp(root,"Swarm") && !strcmp(path,"GameData.xml")) xml=manifest;
    if (!strcmp(root,"Swarm") && !strcmp(path,"GameData/MapData.xml")) xml=data;
    return xml ? xmlReadMemory(xml,(int)strlen(xml),NULL,NULL,0) : NULL;
}
TEST(galaxy, catalog_query_counts_repeated_scalar_array_nodes_by_authored_order) {
    sc2CatalogQueryStore_t store;
    T_ASSERT(sc2_cq_store_init(&store));
    static char const *const roots[]={"Swarm",NULL};
    T_ASSERT(sc2_catalog_query_load_kind(&store,53,"Map",roots,NULL,NULL,test_catalog_query_array_read_doc));
    T_EQ(sc2_catalog_query_field_value_count(&store.query,53,"StoryMission","ObjectiveArray",1),3u);
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","ObjectiveArray[0]",1),"ObjectiveA");
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","ObjectiveArray[1]",1),"ObjectiveB");
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","ObjectiveArray[2]",1),"ObjectiveC");
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","ObjectiveArray[3]",1),"");
    T_EQ(sc2_catalog_query_field_value_count(&store.query,53,"StoryMission","SingletonArray",1),1u);
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","SingletonArray[0]",1),"Solo");
    T_EQ(sc2_catalog_query_field_value_count(&store.query,53,"StoryMission","MixedArray",1),3u);
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","MixedArray[0]",1),"Implicit0");
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","MixedArray[1]",1),"Explicit1");
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"StoryMission","MixedArray[3]",1),"Explicit3");
    T_EQ(sc2_catalog_query_field_value_count(&store.query,53,"ChildMission","ObjectiveArray",1),3u);
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"ChildMission","ObjectiveArray[0]",1),"ChildA");
    T_STREQ(sc2_catalog_query_field_value(&store.query,53,"ChildMission","ObjectiveArray[1]",1),"ObjectiveB");
    sc2_cq_store_destroy(&store);
}
TEST(galaxy, catalog_query_loader_reads_retail_nested_cost_path_lazily) {
    sc2CatalogQueryStore_t store;
    T_ASSERT(sc2_cq_store_init(&store));
    static char const *const roots[]={"Swarm",NULL};
    T_ASSERT(sc2_catalog_query_load_kind(&store,0,"Abil",roots,NULL,NULL,test_catalog_query_read_doc));
    T_ASSERT(sc2_catalog_query_entry_valid(&store.query,0,"PsiStrikeBlink"));
    T_STREQ(sc2_catalog_query_entry_scope(&store.query,0,"PsiStrikeBlink"),"CAbilEffectTarget");
    T_ASSERT(sc2_catalog_query_field_is_array(&store.query,"CAbilEffectTarget","Cost"));
    T_STREQ(sc2_catalog_query_field_value(&store.query,0,"PsiStrikeBlink","Cost[0].Vital[Energy]",1),"35");
    T_STREQ(sc2_catalog_query_field_value(&store.query,0,"FenixCharge","Cost[0].Vital[Energy]",1),"0");
    T_STREQ(sc2_catalog_query_field_value(&store.query,0,"FenixCharge","Cost[0].Other[Unknown]",1),"");
    T_STREQ(sc2_catalog_query_field_value(&store.query,0,"FenixCharge","Cost[0].Vital[Unknown]",1),"");
    T_STREQ(sc2_catalog_query_field_value(&store.query,0,"FenixCharge","Missing[0].Vital[Energy]",1),"");
    sc2_cq_store_destroy(&store);
}
