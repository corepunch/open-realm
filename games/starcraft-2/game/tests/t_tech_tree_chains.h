typedef struct { cstring_t race, producer, ability, command, result, prerequisite; } sc2TechSequence_t;
typedef struct { bool enabled, issued; } sc2TechCommandResult_t;
static sc2TechCommandResult_t sc2_tech_tree_try_command(edict_t *client, edict_t *producer,
                                                         cstring_t abilcmd,
                                                         sc2TechAction_t const *action) {
    SC2_CancelCommand(client);
    uint32_t player=client->client->ps.number;
    for(uint32_t i=globals.max_clients;i<globals.num_edicts;i++) sc2_edicts[i].selected &= ~(1u<<player);
    producer->selected |= 1u<<player;
    T_ASSERT(SC2_SelectedUnit(client)==producer);
    sc2TechCommandResult_t result={.enabled=SC2_CommandEnabled(producer,abilcmd,NULL)};
    uint32_t queued=producer->production ? producer->production->count : 0;
    SC2_CommandButton(client,abilcmd);
    if (action && action->kind==SC2_TECH_ACTION_BUILD && sc2_clients[0].pending_action==action) {
        vec2_t point={producer->s.origin2.x+2.0f,producer->s.origin2.y};
        SC2_CommandPoint(client,&point);
    }
    result.issued=sc2_clients[0].pending_action==action || sc2_clients[0].pending_order!=SC2_ORDER_NONE ||
        producer->order.kind!=SC2_ORDER_NONE || (producer->production && producer->production->count>queued);
    return result;
}
static void sc2_tech_tree_write_sequence(FILE *out, sc2TechSequence_t const *s, cstring_t phase,
                                          cstring_t prerequisite_state, int owner,
                                          sc2TechCommandResult_t result) {
    fprintf(out,"%s,%s,%s,%s,%s,%s,%s,%s,%d,%s,%s,%s\n",s->race,s->producer,s->ability,s->command,
            s->result,s->prerequisite,phase,prerequisite_state,owner,result.enabled?"yes":"no",result.issued?"yes":"no",
            result.issued?"issued":"command_rejected");
}
TEST(sc2_tech_tree_retail, unlock_sequences) {
    static sc2TechSequence_t const seq[] = {
        {"Terran","SCV","TerranBuild","Build4","Barracks","SupplyDepot"},
        {"Protoss","Gateway","GatewayTrain","Train2","Stalker","CyberneticsCore"},
        {"Zerg","Larva","LarvaTrain","Train2","Zergling","SpawningPool"}
    };
    cstring_t path=getenv("SC2_TECH_TREE_CHAIN_CSV_PATH");
    T_ASSERT(path!=NULL); if(!path)return;
    FILE *out=fopen(path,"w"); T_ASSERT(out!=NULL); if(!out)return;
    fprintf(out,"race,producer,ability,command,result,prerequisite,phase,prerequisite_state,owner,enabled,issued,status\n");
    uint32_t saved_num=globals.num_edicts; struct client_s saved_client=sc2_clients[0];
    sc2PlayerState_t const saved_player=sc2_players[1];
    T_ASSERT(globals.edicts==sc2_edicts && globals.max_edicts>saved_num);
    if(globals.edicts!=sc2_edicts || globals.max_edicts<=saved_num){fclose(out);return;}
    SC2_TechTreeReset(); SC2_ProductionReset(); SC2_HarvestReset();
    sc2_edicts[0].client=&sc2_clients[0]; sc2_clients[0].ps.number=1;
    sc2_players[1].properties[SC2_PLAYER_PROP_MINERALS]=10000.0f;
    sc2_players[1].properties[SC2_PLAYER_PROP_VESPENE]=10000.0f;
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_USED]=0.0f;
    sc2_players[1].properties[SC2_PLAYER_PROP_SUPPLY_CAP]=200.0f;
    for(uint32_t i=0;i<sizeof(seq)/sizeof(seq[0]);i++) {
        sc2TechSequence_t const *s=&seq[i]; char abilcmd[96];
        snprintf(abilcmd,sizeof(abilcmd),"%s,%s",s->ability,s->command);
        edict_t *producer=SC2_GalaxyCreateUnit(s->producer,1,24.0f+4.0f*i,24.0f,0.0f);
        T_ASSERT(producer!=NULL); if(!producer)continue;
        sc2TechAction_t const *action=NULL;
        T_EQ(SC2_MapTechActionByAbilCmd(s->producer,s->ability,s->command,&action),SC2_TECH_LOOKUP_FOUND);
        T_ASSERT(action!=NULL);
        T_ASSERT(action && (action->value_mask&SC2_TECH_VALUE_COMMAND_INDEX));
        T_ASSERT(action && SC2_TechTreeSetAbilityAllowed(1,action->ability_id,action->command_index,true));
        sc2TechCommandResult_t before=sc2_tech_tree_try_command(&sc2_edicts[0],producer,abilcmd,action);
        sc2_tech_tree_write_sequence(out,s,"before","absent",1,before);
        T_ASSERT(!before.enabled && !before.issued);
        edict_t *foreign=SC2_GalaxyCreateUnit(s->prerequisite,2,40.0f+4.0f*i,24.0f,0.0f);
        T_ASSERT(foreign!=NULL);
        if(foreign) {
            sc2TechCommandResult_t other_owner=sc2_tech_tree_try_command(&sc2_edicts[0],producer,abilcmd,action);
            sc2_tech_tree_write_sequence(out,s,"foreign-only","only-foreign-scenario-spawned-complete",2,other_owner);
            T_ASSERT(!other_owner.enabled && !other_owner.issued);
        }
        edict_t *pre=SC2_GalaxyCreateUnit(s->prerequisite,1,32.0f+4.0f*i,24.0f,0.0f);
        T_ASSERT(pre!=NULL); if(!pre)continue;
        if (action) {
            sc2TechRequirement_t const *use=SC2_MapTechRequirement(action->use_requirement_id,SC2_TECH_REQ_USE);
            T_ASSERT(use!=NULL);
            sc2TechReqNode_t const *node=use ? SC2_MapTechRequirementNode(use->root_node) : NULL;
            T_ASSERT(node!=NULL);
            if (node) {
                uint32_t const actual=SC2_ProductionCountRequirement(1,node,SC2_TECH_COUNT_COMPLETE_ONLY,producer);
                T_EQ(actual,1);
            }
            T_ASSERT(SC2_TechTreeAbilityIsAllowed(1,action->ability_id,action->command_index));
            T_ASSERT(SC2_TechTreeRequirementAllows(1,action->use_requirement_id,SC2_TECH_REQ_USE));
        }
        sc2TechCommandResult_t after=sc2_tech_tree_try_command(&sc2_edicts[0],producer,abilcmd,action);
        sc2_tech_tree_write_sequence(out,s,"after","scenario-spawned-complete",1,after);
        T_ASSERT(after.enabled && after.issued);
        SC2_ProductionCancel(producer,true);
    }
    uint32_t end=globals.num_edicts;
    for(uint32_t i=saved_num;i<end;i++) if(sc2_edicts[i].inuse) {
        SC2_ProductionCancel(&sc2_edicts[i],true);
        SC2_HarvestEntityRemoved(&sc2_edicts[i]);
        SC2_UnitRemove(&sc2_edicts[i]);
    }
    SC2_TechTreeReset();
    globals.num_edicts=saved_num; sc2_clients[0]=saved_client; sc2_players[1]=saved_player; fclose(out);
    FILE *check=fopen(path,"r"); T_ASSERT(check!=NULL);
    if(check) {
        char row[512]; uint32_t rows=0; bool columns_ok=true;
        while(fgets(row,sizeof(row),check)) {
            uint32_t commas=0; for(char *p=row;*p;p++)if(*p==',')commas++;
            if(commas!=11)columns_ok=false;
            rows++;
        }
        fclose(check); T_EQ(rows,10); T_ASSERT(columns_ok);
    }
}

TEST(sc2_tech_tree_retail, techtree_native_probe) {
    cstring_t report_path=getenv("SC2_TECH_TREE_NATIVE_CSV_PATH");
    T_ASSERT(report_path!=NULL); if(!report_path)return;
    uint32_t first=globals.num_edicts; sc2Level_t old_level=sc2_level;
    SC2_InitGalaxyHost(); galaxy_reset();
    jass_sethost(&(jassHost_t){.MemAlloc=sc2_test_alloc,.MemFree=free,.galaxy_natives=galaxy_get_natives()});
    jass_t *vm=jass_newstate(); T_ASSERT(vm!=NULL); if(!vm)return; sc2_level.vm=vm;
    char script[]="native abilcmd AbilityCommand(string a,int i); native void TechTreeAbilityAllow(int p,abilcmd c,bool allow);"
        "native bool TechTreeAbilityIsAllowed(int p,abilcmd c); native void TechTreeUpgradeAddLevel(int p,string t,int n);"
        "native int TechTreeUpgradeCount(int p,string t,int mode); native unitgroup UnitCreate(int n,string t,int style,int p,point at,fixed f);"
        "native unit UnitGroupUnit(unitgroup g,int i); native point Point(fixed x,fixed y); native void UnitSetCustomValue(unit u,int i,fixed v);"
        "void main(){unit u=UnitGroupUnit(UnitCreate(1,\"Marine\",0,1,Point(4.0,4.0),0.0),1); abilcmd c=AbilityCommand(\"Move\",0);"
        "bool allowed=TechTreeAbilityIsAllowed(1,c); if(allowed){UnitSetCustomValue(u,0,1.0);}"
        "TechTreeAbilityAllow(1,c,false); if(!TechTreeAbilityIsAllowed(1,c)){UnitSetCustomValue(u,1,1.0);}"
        "int before=TechTreeUpgradeCount(1,\"Stimpack\",4); if(before==0){UnitSetCustomValue(u,2,1.0);}"
        "TechTreeUpgradeAddLevel(1,\"Stimpack\",1); int after=TechTreeUpgradeCount(1,\"Stimpack\",4);"
        "if(after==before+1){UnitSetCustomValue(u,3,1.0);} if(after==before){UnitSetCustomValue(u,4,1.0);}"
        "UnitSetCustomValue(u,5,1.0); }";
    bool parsed=jass_dobuffer_ex(vm,script,JASS_MODE_GALAXY); T_ASSERT(parsed);
    if(!parsed) {
        fprintf(stderr,"sc2_tech_tree native script parse failed: %s\n",jass_rterror_message(vm));
        jass_close(vm); galaxy_reset(); sc2_level=old_level; return;
    }
    jass_callbyname(vm,"main",false);
    if(jass_rterror_pending(vm))fprintf(stderr,"sc2_tech_tree native script failed: %s\n",jass_rterror_message(vm));
    T_ASSERT(!jass_rterror_pending(vm)); edict_t *u=NULL;
    for(uint32_t i=first;i<globals.num_edicts;i++)if(sc2_edicts[i].inuse&&!strcmp(sc2_edicts[i].unit.type,"Marine")){u=&sc2_edicts[i];break;}
    T_ASSERT(u!=NULL); if(u){
        bool allowed_before=u->unit.custom[0]!=0, denied_after=u->unit.custom[1]!=0;
        bool count_before_zero=u->unit.custom[2]!=0, count_incremented=u->unit.custom[3]!=0;
        bool count_unchanged=u->unit.custom[4]!=0;
        bool reached_end=u->unit.custom[5]!=0;
        FILE *out=fopen(report_path,"w"); T_ASSERT(out!=NULL);
        if(out){fprintf(out,"ability,allowed_before,denied_after,upgrade,count_before_zero,count_incremented,count_unchanged,script_completed\nMove,%s,%s,Stimpack,%s,%s,%s,%s\n",allowed_before?"true":"false",denied_after?"true":"false",count_before_zero?"true":"false",count_incremented?"true":"false",count_unchanged?"true":"false",reached_end?"true":"false");fclose(out);}
        fprintf(stderr,"sc2_tech_tree: Move allowed before=%d denied after Allow(false)=%d; Stimpack count zero=%d incremented=%d unchanged=%d; script completed=%d\n",allowed_before,denied_after,count_before_zero,count_incremented,count_unchanged,reached_end);
        T_ASSERT(allowed_before); T_ASSERT(denied_after); T_ASSERT(count_before_zero); T_ASSERT(count_incremented); T_ASSERT(!count_unchanged); T_ASSERT(reached_end);
    }
    jass_close(vm); galaxy_reset(); sc2_level=old_level;
    for(uint32_t i=first;i<globals.num_edicts;i++){if(gi.UnlinkEntity)gi.UnlinkEntity(&sc2_edicts[i]);memset(&sc2_edicts[i],0,sizeof(sc2_edicts[i]));}
    globals.num_edicts=first;
}
