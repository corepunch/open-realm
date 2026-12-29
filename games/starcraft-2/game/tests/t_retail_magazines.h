/* ArmMagazine probes use live edicts, ordinary attack commands, and child weapon dispatch. */
#include "shared/test.h"

#define SC2_RETAIL_MAGAZINE_PENDING_CAP 8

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
    SC2_MagazineReset();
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
            child->attached_to==owner->s.number && child->attached_owner_identity==owner->combat_identity &&
            !strcmp(child->unit.type,ammo);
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
    bool child_order=false,child_attack_accepted=false;
    uint32_t child_identity=0,child_number=0;
    if (!strcmp(owner_type,"BroodLord")) {
        uint32_t unrelated_index=globals.num_edicts++;
        T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[unrelated_index],"Wraith",unrelated_index,1,(vec2_t){10,10}));
        sc2_edicts[unrelated_index].attached_to=owner->s.number;
        uint32_t air_target_index=globals.num_edicts++;
        T_ASSERT(sc2_unit_action_init_catalog_unit(&sc2_edicts[air_target_index],"Wraith",air_target_index,2,(vec2_t){14,10}));
        T_ASSERT(!SC2_MagazineCanAttack(owner,&sc2_edicts[air_target_index],0));
        T_ASSERT(!SC2_MagazineAttack(owner,&sc2_edicts[air_target_index],0));
        for (uint32_t i=1;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
            sc2_edicts[i].attached_to==owner->s.number &&
            sc2_edicts[i].attached_owner_identity==owner->combat_identity && !strcmp(sc2_edicts[i].unit.type,ammo))
            T_ASSERT(sc2_edicts[i].order.kind!=SC2_ORDER_ATTACK || sc2_edicts[i].order.target!=air_target_index);
        T_ASSERT(SC2_MagazineCanAttack(owner,target,0));
        child_attack_accepted=SC2_MagazineAttack(owner,target,0);
        T_ASSERT(child_attack_accepted);
        for (uint32_t i=1;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
            sc2_edicts[i].attached_to==owner->s.number &&
            sc2_edicts[i].attached_owner_identity==owner->combat_identity && !strcmp(sc2_edicts[i].unit.type,ammo)) {
            bool const issued=sc2_edicts[i].order.kind==SC2_ORDER_ATTACK && sc2_edicts[i].order.target==target->s.number;
            if (issued && !child_order) { child_identity=sc2_edicts[i].combat_identity; child_number=sc2_edicts[i].s.number; }
            child_order|=issued;
        }
        T_ASSERT(child_order);
        T_ASSERT(child_identity!=0 && child_number!=0);
    }

    float before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    bool accepted=SC2_CommandTarget(&sc2_edicts[0],target->s.number);
    T_ASSERT(accepted && owner->order.kind==SC2_ORDER_ATTACK);
    for (uint32_t elapsed=0;accepted && elapsed<12000;elapsed+=100) {
        SC2_RunFrame();
        if (!strcmp(owner_type,"BroodLord")) for (uint32_t i=1;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
            sc2_edicts[i].attached_to==owner->s.number &&
            sc2_edicts[i].attached_owner_identity==owner->combat_identity && !strcmp(sc2_edicts[i].unit.type,ammo))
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
    if (!strcmp(owner_type,"BroodLord")) {
        T_ASSERT(child_order);
        T_ASSERT(child_identity!=0);
        if (child_attack_accepted && child_order && child_identity && after<before) {
            char evidence[192];
            snprintf(evidence,sizeof(evidence),"accepted=1;child_order=1;child_identity=%u;damage=%.3f;target=%s",
                child_identity,before-after,target_type);
            T_ASSERT(sc2_retail_acceptance_write("liberty","Zerg","BroodlingEscort","0","BroodlingEscort",
                "child_attack_damage",evidence));
        }
    }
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

TEST(sc2_retail_magazines, broodlord_full_hangars_launch_refill_per_producer) {
    sc2RetailMagazineSaved_t saved;
    sc2_retail_magazine_begin(&saved);
    globals.num_edicts=4;
    edict_t *owner=&sc2_edicts[1],*target=&sc2_edicts[2],*peer=&sc2_edicts[3];
    T_ASSERT(sc2_unit_action_init_catalog_unit(owner,"BroodLord",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Marine",2,2,(vec2_t){16,10}));
    /* Keep the peer outside the Marine's weapon acquisition range. */
    T_ASSERT(sc2_unit_action_init_catalog_unit(peer,"BroodLord",3,1,(vec2_t){40,40}));
    owner->construction_complete=true; peer->construction_complete=true; target->construction_complete=true;
    owner->selected=1u<<1;
    peer->selected=0;
    sc2UnitMagazine_t rows[8]={0};
    uint32_t count=SC2_MapUnitMagazines("BroodLord",rows,8),slot=UINT32_MAX;
    for (uint32_t i=0;i<count && i<8;i++) if (!strcmp(rows[i].ammo_unit,"BroodlingEscort")) { slot=i; break; }
    T_ASSERT(slot!=UINT32_MAX);
    if (slot==UINT32_MAX) { sc2_retail_magazine_end(&saved); return; }
    sc2UnitMagazine_t const row=rows[slot];
    T_EQ(row.count_start,2u); T_EQ(row.count_max,2u); T_ASSERT(row.external && row.auto_build && row.auto_build_on);
    SC2_MagazineTick();
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),2u);
    T_EQ(sc2_retail_magazine_children(peer,"BroodlingEscort"),2u);
    T_EQ(SC2_MagazineCountAtUnit(owner,"BroodlingEscort",false),2u);
    T_EQ(SC2_MagazineCountAtUnit(peer,"BroodlingEscort",false),2u);
    uint32_t loaded_children[2]={0},loaded_identities[2]={0},loaded_slots[2]={UINT32_MAX,UINT32_MAX};
    uint32_t loaded_child_count=0;
    for (uint32_t i=MAX(1u,globals.max_clients);i<globals.num_edicts;i++) {
        edict_t *candidate=&sc2_edicts[i];
        if (candidate->inuse && candidate->unit.initialized && candidate->attached_to==owner->s.number &&
            candidate->attached_owner_identity==owner->combat_identity &&
            !strcmp(candidate->unit.type,"BroodlingEscort") && loaded_child_count<2) {
            loaded_children[loaded_child_count]=candidate->s.number;
            loaded_identities[loaded_child_count]=candidate->combat_identity;
            for (uint32_t j=0;j<candidate->unit.weapon_n;j++) if (candidate->unit.weapons[j].link[0]) {
                loaded_slots[loaded_child_count]=j; break;
            }
            loaded_child_count++;
        }
    }
    T_EQ(loaded_child_count,2u);
    T_ASSERT(loaded_slots[0]!=UINT32_MAX && loaded_slots[1]!=UINT32_MAX);
    T_ASSERT(loaded_identities[0]!=0 && loaded_identities[1]!=0);
    for (uint32_t i=0;i<row.requirement_count;i++) {
        T_ASSERT(!SC2_TechTreeRequirementAllowsForProducer(owner,row.requirements[i],SC2_TECH_REQ_USE));
        T_ASSERT(!SC2_TechTreeRequirementAllowsForProducer(peer,row.requirements[i],SC2_TECH_REQ_USE));
    }
    T_ASSERT(SC2_MagazineCanAttack(owner,target,0));
    float const before=target->unit.vitals[0].value+target->unit.vitals[2].value;
    uint32_t const launches_before=SC2_CombatTestLaunchCount();
    uint32_t const impacts_before=SC2_CombatTestImpactCount();
    bool const accepted=SC2_CommandTarget(&sc2_edicts[0],target->s.number);
    bool const owner_order=accepted && owner->order.kind==SC2_ORDER_ATTACK && owner->order.target==target->s.number;
    T_ASSERT(owner_order);
    T_EQ(peer->order.kind,SC2_ORDER_NONE);
    sc2CombatPendingObservation_t pending[SC2_RETAIL_MAGAZINE_PENDING_CAP]={0};
    uint32_t pending_count=0;
    for (uint32_t elapsed=0;accepted && elapsed<12000;elapsed+=FRAMETIME) {
        SC2_RunFrame();
        for (uint32_t i=0;i<SC2_CombatTestPendingCount();i++) {
            sc2CombatPendingObservation_t candidate={0};
            if (!SC2_CombatTestPendingAt(i,&candidate) || candidate.target!=target->s.number ||
                strcmp(candidate.impact_effect,"BroodlingEscortDamageUnit")) continue;
            bool duplicate=false;
            for (uint32_t j=0;j<pending_count;j++)
                duplicate|=pending[j].source==candidate.source && pending[j].source_identity==candidate.source_identity;
            if (!duplicate && pending_count<SC2_RETAIL_MAGAZINE_PENDING_CAP) pending[pending_count++]=candidate;
        }
        if (pending_count || SC2_CombatTestImpactCount()>impacts_before) break;
        sc2_test_time+=FRAMETIME;
    }
    T_ASSERT(SC2_CombatTestLaunchCount()>launches_before);
    T_ASSERT(pending_count>0);
    T_EQ(peer->order.kind,SC2_ORDER_NONE);
    uint32_t impact_deadline=sc2_test_time;
    for (uint32_t p=0;p<pending_count;p++) {
        T_ASSERT(pending[p].due>pending[p].launch);
        T_ASSERT(!pending[p].physical_projectile);
        T_STREQ(pending[p].impact_effect,"BroodlingEscortDamageUnit");
        T_STREQ(pending[p].finish_effect,"BroodlingEscortImpactA");
        bool matched_child=false;
        for (uint32_t i=0;i<loaded_child_count;i++) if (pending[p].source==loaded_children[i]) {
            matched_child=true;
            T_ASSERT(loaded_identities[i]!=0);
            T_EQ(pending[p].source_identity,loaded_identities[i]);
            edict_t const *child=&sc2_edicts[loaded_children[i]];
            T_ASSERT(child->inuse && child->combat_identity==loaded_identities[i]);
            T_EQ(child->attached_to,0u);
        }
        T_ASSERT(matched_child);
        impact_deadline=MAX(impact_deadline,pending[p].due);
    }
    T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,before,0.001f);
    SC2_CommandButton(&sc2_edicts[0],"stop,Stop");
    while (pending_count && (int32_t)(impact_deadline-sc2_test_time)>0) {
        sc2_test_time+=FRAMETIME;
        SC2_RunFrame();
        if ((int32_t)(sc2_test_time-impact_deadline)<0) {
            T_FEQ(target->unit.vitals[0].value+target->unit.vitals[2].value,before,0.001f);
            T_EQ(SC2_CombatTestImpactCount(),impacts_before);
        }
    }
    sc2CombatImpactObservation_t impact={0};
    bool const impact_observed=SC2_CombatTestImpactCount()>impacts_before && SC2_CombatTestLastImpact(&impact);
    T_ASSERT(impact_observed);
    if (impact_observed) {
        T_EQ(impact.target,target->s.number);
        T_STREQ(impact.effect_id,"BroodlingEscortDamageUnit");
        bool matches_pending=false;
        for (uint32_t p=0;p<pending_count;p++)
            matches_pending|=impact.source==pending[p].source && impact.due==pending[p].due;
        T_ASSERT(matches_pending);
    }
    float const damage=before-target->unit.vitals[0].value-target->unit.vitals[2].value;
    T_ASSERT(damage>0.0f);
    if (impact_observed && owner_order && pending_count && pending[0].source_identity && damage>0.0f) {
        char evidence[192];
        snprintf(evidence,sizeof(evidence),"accepted=1;owner_order=1;child_identity=%u;loaded_before=2;damage=%.3f;target=Marine",
            pending[0].source_identity,damage);
        T_ASSERT(sc2_retail_acceptance_write("liberty","Zerg","BroodLord","0","BroodlingStrike",
            "magazine_child_damage",evidence));
    }
    SC2_MagazineTick();
    uint32_t const owner_after_launch=SC2_MagazineCountAtUnit(owner,"BroodlingEscort",false);
    uint32_t const owner_after_launch_queued=SC2_MagazineCountAtUnit(owner,"BroodlingEscort",true);
    T_ASSERT(owner_after_launch<=row.count_max);
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),owner_after_launch);
    T_ASSERT(owner_after_launch_queued>=owner_after_launch && owner_after_launch_queued<=row.count_max);
    T_EQ(SC2_MagazineCountAtUnit(peer,"BroodlingEscort",false),2u);
    T_EQ(sc2_retail_magazine_children(peer,"BroodlingEscort"),2u);
    for (uint32_t i=0;i<row.requirement_count;i++) {
        T_EQ(SC2_TechTreeRequirementAllowsForProducer(owner,row.requirements[i],SC2_TECH_REQ_USE),
             owner_after_launch_queued<row.count_max);
        T_ASSERT(!SC2_TechTreeRequirementAllowsForProducer(peer,row.requirements[i],SC2_TECH_REQ_USE));
    }
    uint32_t const refill_deadline=sc2_test_time+(uint32_t)(row.count_max*row.build_time*1000.0f)+FRAMETIME;
    while (SC2_MagazineCountAtUnit(owner,"BroodlingEscort",false)<row.count_max &&
           (int32_t)(refill_deadline-sc2_test_time)>0) {
        sc2_test_time+=FRAMETIME;
        SC2_RunFrame();
    }
    T_EQ(SC2_MagazineCountAtUnit(owner,"BroodlingEscort",false),row.count_max);
    T_EQ(SC2_MagazineCountAtUnit(peer,"BroodlingEscort",false),row.count_max);
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),2u);
    T_EQ(sc2_retail_magazine_children(peer,"BroodlingEscort"),2u);
    edict_t *lost=NULL;
    for (uint32_t i=1;i<globals.num_edicts;i++) if (sc2_edicts[i].inuse &&
        sc2_edicts[i].attached_to==peer->s.number &&
        sc2_edicts[i].attached_owner_identity==peer->combat_identity && !strcmp(sc2_edicts[i].unit.type,"BroodlingEscort")) {
        lost=&sc2_edicts[i]; break;
    }
    T_NOT_NULL(lost);
    if (lost) SC2_UnitSetProperty(&lost->unit,0,0);
    SC2_MagazineTick();
    T_EQ(SC2_MagazineCountAtUnit(owner,"BroodlingEscort",false),row.count_max);
    T_EQ(SC2_MagazineCountAtUnit(peer,"BroodlingEscort",false),1u);
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),row.count_max);
    T_EQ(sc2_retail_magazine_children(peer,"BroodlingEscort"),1u);
    uint32_t const peer_refill_deadline=sc2_test_time+(uint32_t)(row.count_max*row.build_time*1000.0f)+FRAMETIME;
    while (SC2_MagazineCountAtUnit(peer,"BroodlingEscort",false)<row.count_max &&
           (int32_t)(peer_refill_deadline-sc2_test_time)>0) {
        sc2_test_time+=FRAMETIME;
        SC2_RunFrame();
    }
    T_EQ(SC2_MagazineCountAtUnit(owner,"BroodlingEscort",false),row.count_max);
    T_EQ(SC2_MagazineCountAtUnit(peer,"BroodlingEscort",false),row.count_max);
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),row.count_max);
    T_EQ(sc2_retail_magazine_children(peer,"BroodlingEscort"),row.count_max);
    sc2_retail_magazine_end(&saved);
}

TEST(sc2_retail_magazines, owner_slot_reuse_does_not_adopt_stale_children) {
    sc2RetailMagazineSaved_t saved;
    sc2_retail_magazine_begin(&saved);
    edict_t *owner=&sc2_edicts[1],*target=&sc2_edicts[2];
    T_ASSERT(sc2_unit_action_init_catalog_unit(owner,"BroodLord",1,1,(vec2_t){10,10}));
    T_ASSERT(sc2_unit_action_init_catalog_unit(target,"Marine",2,2,(vec2_t){14,10}));
    owner->construction_complete=true; target->construction_complete=true;
    uint32_t const old_owner_identity=owner->combat_identity;
    T_ASSERT(old_owner_identity!=0);
    SC2_MagazineTick();
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),2u);
    uint32_t old_child_ids[2]={0},old_child_identities[2]={0},old_children=0;
    for (uint32_t i=1;i<globals.num_edicts && old_children<2;i++) {
        edict_t const *child=&sc2_edicts[i];
        if (child->inuse && child->attached_to==owner->s.number &&
            child->attached_owner_identity==old_owner_identity && !strcmp(child->unit.type,"BroodlingEscort")) {
            old_child_ids[old_children]=child->s.number;
            old_child_identities[old_children]=child->combat_identity;
            old_children++;
        }
    }
    T_EQ(old_children,2u);
    SC2_UnitRemove(owner);
    for (uint32_t i=0;i<old_children;i++) {
        edict_t const *child=&sc2_edicts[old_child_ids[i]];
        T_ASSERT(child->inuse && child->unit.initialized && SC2_UnitAlive(&child->unit));
        T_EQ(child->combat_identity,old_child_identities[i]);
        T_EQ(child->attached_to,0u); T_EQ(child->attached_owner_identity,0u);
    }

    T_ASSERT(sc2_unit_action_init_catalog_unit(owner,"BroodLord",1,1,(vec2_t){10,10}));
    owner->construction_complete=true;
    uint32_t const new_owner_identity=owner->combat_identity;
    T_ASSERT(new_owner_identity!=0 && new_owner_identity!=old_owner_identity);
    T_EQ(SC2_MagazineLoaded(owner,7),0u);
    owner->combat_identity=old_owner_identity;
    T_EQ(SC2_MagazineLoaded(owner,0),0u);
    owner->combat_identity=new_owner_identity;
    char saved_owner_type[sizeof(owner->unit.type)];
    memcpy(saved_owner_type,owner->unit.type,sizeof(saved_owner_type));
    snprintf(owner->unit.type,sizeof(owner->unit.type),"Marine");
    T_EQ(SC2_MagazineLoaded(owner,0),0u);
    memcpy(owner->unit.type,saved_owner_type,sizeof(saved_owner_type));
    uint32_t const peer_index=globals.num_edicts++;
    edict_t *peer=&sc2_edicts[peer_index];
    T_ASSERT(sc2_unit_action_init_catalog_unit(peer,"BroodLord",peer_index,1,(vec2_t){10,20}));
    peer->construction_complete=true;
    T_EQ(SC2_MagazineLoaded(peer,7),0u);
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),0u);
    T_EQ(sc2_retail_magazine_children(peer,"BroodlingEscort"),0u);
    T_ASSERT(!SC2_MagazineRelease(owner,target,NULL,NULL,0));
    T_ASSERT(!SC2_MagazineRelease(peer,target,NULL,NULL,0));
    SC2_MagazineTick();
    T_EQ(sc2_retail_magazine_children(owner,"BroodlingEscort"),2u);
    T_EQ(sc2_retail_magazine_children(peer,"BroodlingEscort"),2u);
    uint32_t fresh_children=0;
    for (uint32_t i=1;i<globals.num_edicts;i++) {
        edict_t const *child=&sc2_edicts[i];
        if (!child->inuse || strcmp(child->unit.type,"BroodlingEscort")) continue;
        bool old_child=false;
        for (uint32_t old=0;old<old_children;old++) old_child|=child->s.number==old_child_ids[old];
        if (old_child) continue;
        T_ASSERT(child->attached_to==owner->s.number || child->attached_to==peer->s.number);
        T_EQ(child->attached_owner_identity,child->attached_to==owner->s.number ? new_owner_identity : peer->combat_identity);
        fresh_children++;
    }
    T_EQ(fresh_children,4u);
    for (uint32_t i=0;i<old_children;i++) {
        edict_t *child=&sc2_edicts[old_child_ids[i]];
        T_ASSERT(child->inuse && child->combat_identity==old_child_identities[i]);
        T_EQ(child->attached_to,0u);
        T_ASSERT(child->order.kind!=SC2_ORDER_ATTACK || child->order.target!=target->s.number);
    }
    sc2_retail_magazine_end(&saved);
}
