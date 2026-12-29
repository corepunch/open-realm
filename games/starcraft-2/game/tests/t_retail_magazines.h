/* ArmMagazine probes use live edicts, ordinary attack commands, and child weapon dispatch. */
#include "shared/test.h"

typedef struct {
    struct game_export globals;
    struct game_import imports;
    edict_t edicts[64];
    struct client_s client;
    sc2Level_t level;
    sc2PlayerState_t players[32];
    uint32_t test_time, test_count;
} sc2RetailMagazineSaved_t;

static void sc2_retail_magazine_begin(sc2RetailMagazineSaved_t *saved) {
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
    saved->globals=globals; saved->imports=gi; saved->level=sc2_level;
    memcpy(saved->edicts,sc2_edicts,sizeof(saved->edicts));
    saved->client=sc2_clients[0]; memcpy(saved->players,sc2_players,sizeof(saved->players));
    saved->test_time=sc2_test_time; saved->test_count=sc2_test_count;
    memset(&sc2_level,0,sizeof(sc2_level)); memset(sc2_edicts,0,sizeof(saved->edicts));
    memset(sc2_players,0,sizeof(saved->players));
    globals.edicts=sc2_edicts; globals.max_clients=0; globals.num_edicts=3; globals.max_edicts=SC2_MAX_EDICTS;
    sc2_clients[0]=(struct client_s){0}; sc2_clients[0].ps.number=1;
    sc2_edicts[0]=(edict_t){.client=&sc2_clients[0]};
    gi.GetTime=sc2_test_clock; gi.Write=sc2_test_write; gi.unicast=sc2_test_unicast;
    gi.LinkEntity=sc2_test_link; gi.BoxEdicts=sc2_unit_action_no_box_edicts;
    sc2_test_time=100; sc2_test_count=0; SC2_CombatReset();
}

static void sc2_retail_magazine_end(sc2RetailMagazineSaved_t const *saved) {
    for (uint32_t i=1;i<globals.num_edicts && i<64;i++) if (sc2_edicts[i].inuse) {
        SC2_MagazineForget(&sc2_edicts[i]);
        SC2_UnitRemove(&sc2_edicts[i]);
    }
    SC2_CombatReset(); globals=saved->globals; gi=saved->imports; sc2_level=saved->level;
    memcpy(sc2_edicts,saved->edicts,sizeof(saved->edicts)); sc2_clients[0]=saved->client;
    memcpy(sc2_players,saved->players,sizeof(saved->players));
    sc2_test_time=saved->test_time; sc2_test_count=saved->test_count;
    SC2_TechTreeReset(); SC2_TechTreeBindCatalog();
}

static uint32_t sc2_retail_magazine_children(edict_t const *owner,cstring_t ammo) {
    uint32_t count=0;
    for (uint32_t i=1;i<globals.num_edicts;i++) {
        edict_t const *child=&sc2_edicts[i];
        count+=child->inuse && child->unit.initialized && SC2_UnitAlive(&child->unit) &&
            child->attached_to==owner->s.number && !strcmp(child->unit.type,ammo);
    }
    return count;
}

static void sc2_retail_magazine_attack_case(cstring_t owner_type,cstring_t target_type,cstring_t ammo,
                                             uint32_t initial_count,bool external) {
    sc2RetailMagazineSaved_t saved;
    sc2_retail_magazine_begin(&saved);
    T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[1],owner_type,1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[2],target_type,2,2,(vec2_t){10,10}));
    edict_t *owner=&sc2_edicts[1],*target=&sc2_edicts[2];
    owner->construction_complete=true; target->construction_complete=true;
    target->s.origin.x=owner->s.origin.x+owner->unit.radius+target->unit.radius+2.0f;
    target->s.origin2=(vec2_t){target->s.origin.x,target->s.origin.y};
    sc2UnitMagazine_t rows[8]; uint32_t count=SC2_MapUnitMagazines(owner_type,rows,8), found=UINT32_MAX;
    for (uint32_t i=0;i<count && i<8;i++) if (!strcmp(rows[i].ammo_unit,ammo)) { found=i; break; }
    T_ASSERT(found!=UINT32_MAX);
    if (found==UINT32_MAX) { sc2_retail_magazine_end(&saved); return; }
    sc2UnitMagazine_t const row=rows[found];
    fprintf(stderr,"SC2 retail magazine %s/%s count=%u max=%u external=%u flags=0x%x autobuild=%u autoon=%u time=%.3f requirements=%u\n",
        owner_type,ammo,row.count_start,row.count_max,row.external,row.flags_present,row.auto_build,row.auto_build_on,row.build_time,row.requirement_count);
    T_EQ(row.count_start,initial_count); T_EQ(row.external,external);
    T_EQ(SC2_MagazineLoaded(owner,row.index),initial_count);
    T_EQ(SC2_MagazineCountAtUnit(owner,ammo,false),initial_count);
    edict_t *peer=NULL;
    if (!strcmp(owner_type,"Carrier")) {
        globals.num_edicts=4;
        peer=&sc2_edicts[3];
        T_ASSERT(sc2_unit_action_init_catalog_unit(peer,owner_type,3,1,(vec2_t){10,20}));
        peer->construction_complete=true;
        T_EQ(SC2_MagazineLoaded(peer,row.index),initial_count);
        T_EQ(SC2_MagazineCountAtUnit(peer,ammo,false),initial_count);
    }
    for (uint32_t r=0;r<row.requirement_count;r++) {
        bool const source_allows=SC2_TechTreeRequirementAllowsForProducer(owner,row.requirements[r],SC2_TECH_REQ_USE);
        uint32_t const at_unit_count=SC2_MagazineCountAtUnit(owner,ammo,true);
        if (source_allows!=(at_unit_count<row.count_max)) fprintf(stderr,"SC2 magazine requirement probe: %s %s count=%u max=%u loaded=%u queued=%u allows=%u req=%s\n",
            owner_type,ammo,at_unit_count,row.count_max,SC2_MagazineLoaded(owner,row.index),at_unit_count-SC2_MagazineLoaded(owner,row.index),source_allows,row.requirements[r]);
        T_EQ(source_allows,at_unit_count<row.count_max);
        T_ASSERT(!SC2_TechTreeRequirementAllows(owner->s.player,row.requirements[r],SC2_TECH_REQ_USE));
    }
    SC2_MagazineTick();
    if (external) T_EQ(sc2_retail_magazine_children(owner,ammo),initial_count);
    bool child_order=false;
    if (!strcmp(owner_type,"BroodLord")) {
        uint32_t unrelated_index=globals.num_edicts++;
        T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[unrelated_index],"Wraith",unrelated_index,1,(vec2_t){10,10}));
        sc2_edicts[unrelated_index].attached_to=owner->s.number;
        uint32_t air_target_index=globals.num_edicts++;
        T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[air_target_index],"Wraith",air_target_index,2,(vec2_t){14,10}));
        T_ASSERT(!SC2_MagazineCanAttack(owner,&sc2_edicts[air_target_index],0));
        T_ASSERT(!SC2_MagazineAttack(owner,&sc2_edicts[air_target_index],0));
        for (uint32_t i=1;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
            sc2_edicts[i].attached_to==owner->s.number && !strcmp(sc2_edicts[i].unit.type,ammo))
            T_ASSERT(sc2_edicts[i].order.kind!=SC2_ORDER_ATTACK || sc2_edicts[i].order.target!=air_target_index);
        T_ASSERT(SC2_MagazineCanAttack(owner,target,0));
        T_ASSERT(SC2_MagazineAttack(owner,target,0));
        for (uint32_t i=1;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
            sc2_edicts[i].attached_to==owner->s.number && !strcmp(sc2_edicts[i].unit.type,ammo))
            child_order|=sc2_edicts[i].order.kind==SC2_ORDER_ATTACK && sc2_edicts[i].order.target==target->s.number;
        T_ASSERT(child_order);
    }

    float before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    bool accepted=SC2_CommandTarget(&sc2_edicts[0],target->s.number);
    T_ASSERT(accepted && owner->order.kind==SC2_ORDER_ATTACK);
    for (uint32_t elapsed=0;accepted && elapsed<12000;elapsed+=100) {
        SC2_RunFrame();
        if (!strcmp(owner_type,"BroodLord")) for (uint32_t i=1;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
            sc2_edicts[i].attached_to==owner->s.number && !strcmp(sc2_edicts[i].unit.type,ammo))
            child_order|=sc2_edicts[i].order.kind==SC2_ORDER_ATTACK && sc2_edicts[i].order.target==target->s.number;
        if (target->unit.vitals[0].value+target->unit.vitals[2].value<before) break;
        sc2_test_time+=100;
    }
    float after=target->unit.vitals[0].value+target->unit.vitals[2].value;
    T_ASSERT(after<before);
    if (!strcmp(owner_type,"Carrier")) {
        T_ASSERT(initial_count>0 && initial_count<=row.count_max);
        T_EQ(SC2_MagazineLoaded(owner,row.index),initial_count-1);
        T_EQ(SC2_MagazineLoaded(peer,row.index),initial_count);
        for (uint32_t r=0;r<row.requirement_count;r++)
            T_ASSERT(SC2_TechTreeRequirementAllowsForProducer(owner,row.requirements[r],SC2_TECH_REQ_USE));
        /* Carrier permits magazine auto-build but does not author AutoBuildOn. */
        T_ASSERT(row.auto_build && !row.auto_build_on && row.build_time==8.0f);
        sc2_test_time+=(uint32_t)(row.build_time*1000.0f)+1u;
        SC2_MagazineTick();
        T_EQ(SC2_MagazineLoaded(owner,row.index),initial_count-1);
        T_EQ(SC2_MagazineLoaded(peer,row.index),initial_count);
    }
    if (!strcmp(owner_type,"BroodLord")) T_ASSERT(child_order);
    sc2_retail_magazine_end(&saved);
}

TEST(sc2_retail_magazines, carrier_and_broodlord_arm_magazines_dispatch_authored_children) {
    sc2_retail_magazine_attack_case("Carrier","Marine","Interceptor",4,false);
    sc2_retail_magazine_attack_case("BroodLord","Marine","BroodlingEscort",2,true);
    sc2UnitMagazine_t selendis_rows[8];
    uint32_t const selendis_count=SC2_MapUnitMagazines("Selendis",selendis_rows,8);
    uint32_t selendis_index=UINT32_MAX;
    for (uint32_t i=0;i<selendis_count && i<8;i++)
        if (!strcmp(selendis_rows[i].ammo_unit,"SelendisInterceptor")) { selendis_index=i; break; }
    T_ASSERT(selendis_index!=UINT32_MAX);
    if (selendis_index!=UINT32_MAX)
        sc2_retail_magazine_attack_case("Selendis","AutoTestAttackTargetAir","SelendisInterceptor",
                                         selendis_rows[selendis_index].count_start,
                                         selendis_rows[selendis_index].external);
}
