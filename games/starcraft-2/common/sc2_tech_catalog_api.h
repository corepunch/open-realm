#ifndef SC2_TECH_CATALOG_API_H
#define SC2_TECH_CATALOG_API_H

static sc2CatalogAbility_t const *sc2_catalog_ability_id(sc2Catalog_t const *catalog,cstring_t id) {
    FOR_LOOP(i,catalog->abilities_count) if (!strcasecmp(catalog->abilities[i].id,id)) return &catalog->abilities[i];
    return NULL;
}
static void sc2_resolve_ability_info(sc2CatalogAbility_t const *ability,cstring_t slot,
                                     sc2CatalogAbilityInfo_t *out,bool *found,uint32_t depth) {
    if (!ability || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*ability->parent) sc2_resolve_ability_info(sc2_catalog_ability_id(sc2_persistent_catalog,ability->parent),slot,out,found,depth+1);
    uint32_t index=(uint32_t)(ability-sc2_persistent_catalog->abilities);
    FOR_LOOP(i,sc2_persistent_catalog->ability_infos_count) {
        sc2CatalogAbilityInfo_t const *row=&sc2_persistent_catalog->ability_infos[i];
        if (row->ability_index!=index || strcasecmp(row->slot,slot)) continue;
        if (row->removed) { *found=false; memset(out,0,sizeof(*out)); continue; }
        *found=true;
        if (row->fields&SC2_INFO_OUTPUTS) { out->output_count=row->output_count; memcpy(out->outputs,row->outputs,sizeof(out->outputs)); memcpy(out->quantity,row->quantity,sizeof(out->quantity)); out->quantity_mask=row->quantity_mask; out->output_overflow=row->output_overflow; }
        if (row->fields&SC2_INFO_UPGRADE) snprintf(out->upgrade_id,sizeof(out->upgrade_id),"%s",row->upgrade_id);
        if (row->fields&SC2_INFO_DURATION) out->duration=row->duration;
        if (row->fields&SC2_INFO_MINERALS) out->mineral_cost=row->mineral_cost;
        if (row->fields&SC2_INFO_VESPENE) out->vespene_cost=row->vespene_cost;
        if (row->fields&SC2_INFO_BUTTON) snprintf(out->button_id,sizeof(out->button_id),"%s",row->button_id);
        if (row->fields&SC2_INFO_BUTTON_STATE) snprintf(out->button_state,sizeof(out->button_state),"%s",row->button_state);
        if (row->fields&SC2_INFO_REQUIREMENTS) { out->requirement_count=row->requirement_count; memcpy(out->requirements,row->requirements,sizeof(out->requirements)); out->requirement_overflow=row->requirement_overflow; }
        out->fields|=row->fields;
    }
}
static void sc2_resolve_ability_command(sc2CatalogAbility_t const *ability,cstring_t slot,
                                        sc2CatalogAbilityCommand_t *out,bool *found,uint32_t depth) {
    if (!ability || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*ability->parent) sc2_resolve_ability_command(sc2_catalog_ability_id(sc2_persistent_catalog,ability->parent),slot,out,found,depth+1);
    uint32_t index=(uint32_t)(ability-sc2_persistent_catalog->abilities);
    FOR_LOOP(i,sc2_persistent_catalog->ability_commands_count) {
        sc2CatalogAbilityCommand_t const *row=&sc2_persistent_catalog->ability_commands[i];
        if (row->ability_index!=index || strcasecmp(row->slot,slot)) continue;
        if (row->removed) { *found=false; memset(out,0,sizeof(*out)); continue; }
        *found=true;
        if (row->fields&SC2_CMD_BUTTON) snprintf(out->button_id,sizeof(out->button_id),"%s",row->button_id);
        if (row->fields&SC2_CMD_BUTTON_STATE) snprintf(out->button_state,sizeof(out->button_state),"%s",row->button_state);
        if (row->fields&SC2_CMD_REQUIREMENTS) { out->requirement_count=row->requirement_count; memcpy(out->requirements,row->requirements,sizeof(out->requirements)); out->requirement_overflow=row->requirement_overflow; }
        out->fields|=row->fields;
    }
}
static void sc2_resolve_ability_defaults(sc2CatalogAbility_t const *ability,sc2CatalogAbility_t *out,uint32_t depth) {
    if (!ability || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*ability->parent) sc2_resolve_ability_defaults(sc2_catalog_ability_id(sc2_persistent_catalog,ability->parent),out,depth+1);
    if (ability->fields&SC2_ABIL_PEON_MAINTAINED) out->peon_maintained=ability->peon_maintained;
    if (ability->fields&SC2_ABIL_PEON_HIDE) out->peon_hide=ability->peon_hide;
    if (ability->fields&SC2_ABIL_PEON_KILL_FINISH) out->peon_kill_finish=ability->peon_kill_finish;
    if (ability->fields&SC2_ABIL_KILL_ON_CANCEL) out->kill_on_cancel=ability->kill_on_cancel;
    if (ability->fields&SC2_ABIL_KILL_ON_FINISH) out->kill_on_finish=ability->kill_on_finish;
    if (ability->fields&SC2_ABIL_REFUND_MINERALS) out->refund_minerals=ability->refund_minerals;
    if (ability->fields&SC2_ABIL_REFUND_VESPENE) out->refund_vespene=ability->refund_vespene;
    if (ability->fields&SC2_ABIL_MORPH_UNIT) snprintf(out->morph_unit_id,sizeof(out->morph_unit_id),"%s",ability->morph_unit_id);
    if (ability->fields&SC2_ABIL_ACTIVITY) snprintf(out->activity,sizeof(out->activity),"%s",ability->activity);
    if (ability->fields&SC2_ABIL_QUEUE_SIZE) out->queue_capacity=ability->queue_capacity;
    if (ability->fields&SC2_ABIL_ENERGY_COST) { out->energy_cost=ability->energy_cost; out->energy_cost_present=ability->energy_cost_present; }
    out->fields|=ability->fields;
}
static sc2TechActionKind_t sc2_tech_action_kind(cstring_t class_name) {
    if (strcasestr(class_name,"Build")) return SC2_TECH_ACTION_BUILD;
    if (strcasestr(class_name,"Train") || strcasestr(class_name,"WarpTrain")) return SC2_TECH_ACTION_TRAIN;
    if (strcasestr(class_name,"Research")) return SC2_TECH_ACTION_RESEARCH;
    if (strcasestr(class_name,"Morph")) return SC2_TECH_ACTION_MORPH;
    if (strcasestr(class_name,"Harvest")) return SC2_TECH_ACTION_HARVEST;
    return SC2_TECH_ACTION_UNKNOWN;
}
static bool sc2_tech_info_slot_for_command(sc2CatalogAbility_t const *ability,cstring_t command_slot,
                                           char info_slot[SC2_TECH_SLOT_LEN]) {
    sc2CatalogAbilityInfo_t info={0}; bool found=false;
    sc2_resolve_ability_info(ability,command_slot,&info,&found,0);
    if (found) { snprintf(info_slot,SC2_TECH_SLOT_LEN,"%s",command_slot); return true; }
    if (!sc2_streqi(ability->class_name,"CAbilMorph") || !sc2_streqi(command_slot,"Execute")) return false;
    char candidate[SC2_TECH_SLOT_LEN]="";
    uint32_t count=0;
    sc2CatalogAbility_t const *at=ability;
    for (uint32_t depth=0;at && depth<SC2_MAX_CATALOG_PARENT_DEPTH;depth++) {
        uint32_t ability_index=(uint32_t)(at-sc2_persistent_catalog->abilities);
        FOR_LOOP(i,sc2_persistent_catalog->ability_infos_count) {
            sc2CatalogAbilityInfo_t const *row=&sc2_persistent_catalog->ability_infos[i];
            if (row->ability_index!=ability_index || strncasecmp(row->slot,"$unindexed",10)) continue;
            if (!count) { snprintf(candidate,sizeof(candidate),"%s",row->slot); count=1; }
            else if (strcasecmp(candidate,row->slot)) count=2;
        }
        at=*at->parent ? sc2_catalog_ability_id(sc2_persistent_catalog,at->parent) : NULL;
    }
    if (count!=1) return false;
    snprintf(info_slot,SC2_TECH_SLOT_LEN,"%s",candidate);
    return true;
}
static bool sc2_tech_action_append(sc2Catalog_t *catalog,sc2CatalogUnit_t *unit,
                                   sc2TechAction_t const *action,sc2TechOutput_t const *outputs,
                                   uint32_t output_count,sc2TechRequirement_t const *requirements,
                                   uint32_t requirement_count) {
    if (catalog->tech_actions_count==catalog->tech_actions_capacity) {
        uint32_t capacity=catalog->tech_actions_capacity ? catalog->tech_actions_capacity*2 : 128;
        void *memory=realloc(catalog->tech_actions,(size_t)capacity*sizeof(*catalog->tech_actions));
        if (!memory) return false;
        catalog->tech_actions=memory; catalog->tech_actions_capacity=capacity;
    }
    if (catalog->tech_outputs_count+output_count>catalog->tech_outputs_capacity) {
        uint32_t capacity=MAX(catalog->tech_outputs_capacity*2,catalog->tech_outputs_count+output_count);
        if (capacity<128) capacity=128;
        void *memory=realloc(catalog->tech_outputs,(size_t)capacity*sizeof(*catalog->tech_outputs));
        if (!memory) return false;
        catalog->tech_outputs=memory; catalog->tech_outputs_capacity=capacity;
    }
    if (catalog->action_requirements_count+requirement_count>catalog->action_requirements_capacity) {
        uint32_t capacity=MAX(catalog->action_requirements_capacity*2,catalog->action_requirements_count+requirement_count);
        if (capacity<128) capacity=128;
        void *memory=realloc(catalog->action_requirements,(size_t)capacity*sizeof(*catalog->action_requirements));
        if (!memory) return false;
        catalog->action_requirements=memory; catalog->action_requirements_capacity=capacity;
    }
    sc2TechAction_t row=*action;
    row.ordinal=unit->tech_action_count++; row.first_output=catalog->tech_outputs_count; row.output_count=output_count;
    row.first_requirement=catalog->action_requirements_count; row.requirement_count=requirement_count;
    if (output_count) memcpy(&catalog->tech_outputs[catalog->tech_outputs_count],outputs,output_count*sizeof(*outputs));
    if (requirement_count) memcpy(&catalog->action_requirements[catalog->action_requirements_count],requirements,requirement_count*sizeof(*requirements));
    catalog->tech_outputs_count+=output_count; catalog->action_requirements_count+=requirement_count;
    catalog->tech_actions[catalog->tech_actions_count++]=row;
    return true;
}
static void sc2_tech_adjust_input_cost(sc2TechAction_t *action,sc2CatalogUnit_t const *producer,
                                       sc2CatalogAbility_t const *defaults) {
    if (action->cost_source!=SC2_TECH_COST_UNIT ||
        (action->kind!=SC2_TECH_ACTION_MORPH && !(action->kind==SC2_TECH_ACTION_BUILD && defaults->peon_kill_finish))) return;
    sc2TechUnitEconomy_t input;
    if (!SC2_MapUnitEconomy(producer->id,&input)) return;
    if ((action->value_mask&SC2_TECH_VALUE_MINERALS) && (input.value_mask&SC2_TECH_VALUE_MINERALS)) action->mineral_cost-=input.mineral_cost;
    if ((action->value_mask&SC2_TECH_VALUE_VESPENE) && (input.value_mask&SC2_TECH_VALUE_VESPENE)) action->vespene_cost-=input.vespene_cost;
    if ((action->value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED) && (input.value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED)) action->supply_required-=input.supply_required;
}
static uint32_t sc2_tech_collect_card_ids(sc2CatalogUnit_t const *unit,char ids[64][SC2_TECH_SLOT_LEN],uint32_t count,uint32_t depth) {
    if (!unit || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return count;
    if (*unit->parent) count=sc2_tech_collect_card_ids(sc2_catalog_unit(sc2_persistent_catalog,unit->parent),ids,count,depth+1);
    for (uint32_t at=unit->first_card;at;at=sc2_persistent_catalog->cards[at].next) {
        cstring_t id=sc2_persistent_catalog->cards[at].card_id;
        bool seen=false;
        if (!*id) continue;
        FOR_LOOP(i,count) if (!strcasecmp(ids[i],id)) { seen=true; break; }
        if (!seen && count<64) snprintf(ids[count++],SC2_TECH_SLOT_LEN,"%s",id);
        else if (!seen) fprintf(stderr,"SC2 tech catalog: too many named cards on '%s'\n",unit->id);
    }
    return count;
}
static uint32_t sc2_tech_card_chain(sc2CatalogUnit_t const *unit,sc2CatalogUnit_t const *chain[SC2_MAX_CATALOG_PARENT_DEPTH]) {
    uint32_t count=0;
    while (unit && count<SC2_MAX_CATALOG_PARENT_DEPTH) {
        chain[count++]=unit;
        unit=*unit->parent ? sc2_catalog_unit(sc2_persistent_catalog,unit->parent) : NULL;
    }
    return count;
}
static bool sc2_tech_card_entry_active(sc2CatalogUnit_t const *chain[SC2_MAX_CATALOG_PARENT_DEPTH],uint32_t depth,
                                       sc2CatalogCard_t const *entry) {
    for (uint32_t level=0;level<depth;level++) {
        for (uint32_t at=chain[level]->first_card;at;at=sc2_persistent_catalog->cards[at].next) {
            sc2CatalogCard_t const *later=&sc2_persistent_catalog->cards[at];
            if (later->button.index==entry->button.index && !strcasecmp(later->card_id,entry->card_id)) return false;
        }
    }
    for (uint32_t at=entry->next;at;at=sc2_persistent_catalog->cards[at].next) {
        sc2CatalogCard_t const *later=&sc2_persistent_catalog->cards[at];
        if (later->button.index==entry->button.index && !strcasecmp(later->card_id,entry->card_id)) return false;
    }
    return !entry->button.removed;
}
static bool sc2_tech_has_action(sc2Catalog_t const *catalog,sc2CatalogUnit_t const *unit,cstring_t ability,cstring_t slot) {
    FOR_LOOP(i,unit->tech_action_count) {
        sc2TechAction_t const *row=&catalog->tech_actions[unit->tech_action_first+i];
        if (!strcasecmp(row->ability_id,ability) && !strcasecmp(row->command_slot,slot)) return true;
    }
    return false;
}
static uint32_t sc2_tech_producer_queue_capacity(sc2CatalogUnit_t *unit) {
    if (unit->tech_queue_capacity_resolved) return unit->tech_queue_capacity;
    char links[256][SC2_LINK_LEN]; uint32_t count=SC2_MapUnitLinks(unit->id,SC2_LINK_ABIL,links,SC2_ARRAY_LEN(links));
    unit->tech_queue_capacity=0; unit->tech_queue_capacity_present=false;
    FOR_LOOP(i,count) {
        sc2CatalogAbility_t const *ability=sc2_catalog_ability_id(sc2_persistent_catalog,links[i]);
        if (!ability || !sc2_streqi(ability->class_name,"CAbilQueue")) continue;
        sc2CatalogAbility_t defaults={0}; sc2_resolve_ability_defaults(ability,&defaults,0);
        if (defaults.fields&SC2_ABIL_QUEUE_SIZE) {
            unit->tech_queue_capacity_present=true;
            unit->tech_queue_capacity=MAX(unit->tech_queue_capacity,defaults.queue_capacity);
        }
    }
    unit->tech_queue_capacity_resolved=true;
    return unit->tech_queue_capacity;
}
static bool sc2_tech_action_build_row(sc2Catalog_t *catalog,sc2CatalogUnit_t *unit,
                                      sc2CatalogAbility_t const *ability,cstring_t command_slot,
                                      cstring_t info_slot,sc2CardButton_t const *card,cstring_t card_id) {
    sc2CatalogAbilityInfo_t info={0}; sc2CatalogAbilityCommand_t command={0};
    sc2CatalogAbility_t defaults={0}; bool has_info=false,has_command=false;
    sc2_resolve_ability_info(ability,info_slot,&info,&has_info,0);
    sc2_resolve_ability_command(ability,command_slot,&command,&has_command,0);
    sc2_resolve_ability_defaults(ability,&defaults,0);
    sc2TechAction_t action={0};
    snprintf(action.producer_id,sizeof(action.producer_id),"%s",unit->id);
    snprintf(action.ability_id,sizeof(action.ability_id),"%s",ability->id);
    snprintf(action.ability_class,sizeof(action.ability_class),"%s",ability->class_name);
    snprintf(action.command_slot,sizeof(action.command_slot),"%s",command_slot);
    snprintf(action.card_id,sizeof(action.card_id),"%s",card_id ? card_id : "");
    snprintf(action.source_root,sizeof(action.source_root),"%s",sc2_catalog_source_names[MIN(ability->source_root_index,(uint8_t)(SC2_ARRAY_LEN(sc2_catalog_source_names)-1))]);
    action.command_index=-1; action.kind=sc2_tech_action_kind(ability->class_name);
    if (defaults.fields&SC2_ABIL_MORPH_UNIT) {
        snprintf(action.morph_unit_id,sizeof(action.morph_unit_id),"%s",defaults.morph_unit_id);
        action.value_mask|=SC2_TECH_VALUE_MORPH_UNIT;
    }
    if ((defaults.fields&SC2_ABIL_ACTIVITY) && sc2_streqi(defaults.activity,"UI/Morphing") &&
        (!defaults.morph_unit_id[0] || !sc2_streqi(defaults.morph_unit_id,"Egg"))) action.kind=SC2_TECH_ACTION_MORPH;
    if (action.kind==SC2_TECH_ACTION_UNKNOWN) return false;
    FOR_LOOP(i,catalog->ability_slots_count) if (!strcasecmp(catalog->ability_slots[i].class_name,ability->class_name) &&
        !strcasecmp(catalog->ability_slots[i].slot,command_slot)) {
        action.command_index=(int32_t)catalog->ability_slots[i].command_index;
        action.value_mask|=SC2_TECH_VALUE_COMMAND_INDEX;
        break;
    }
    if (info.fields&SC2_INFO_UPGRADE) {
        snprintf(action.upgrade_id,sizeof(action.upgrade_id),"%s",info.upgrade_id);
        action.value_mask|=SC2_TECH_VALUE_UPGRADE_ID;
    }
    if (info.fields&SC2_INFO_DURATION) { action.duration=info.duration; action.value_mask|=SC2_TECH_VALUE_DURATION; }
    if (info.fields&SC2_INFO_MINERALS) {
        action.mineral_cost=info.mineral_cost; action.value_mask|=SC2_TECH_VALUE_MINERALS; action.cost_source=SC2_TECH_COST_ABILITY;
    }
    if (info.fields&SC2_INFO_VESPENE) {
        action.vespene_cost=info.vespene_cost; action.value_mask|=SC2_TECH_VALUE_VESPENE; action.cost_source=SC2_TECH_COST_ABILITY;
    }
    if (defaults.fields&SC2_ABIL_PEON_MAINTAINED) { action.peon_maintained=defaults.peon_maintained; action.value_mask|=SC2_TECH_VALUE_PEON_MAINTAINED; }
    if (defaults.fields&SC2_ABIL_PEON_HIDE) { action.peon_hide=defaults.peon_hide; action.value_mask|=SC2_TECH_VALUE_PEON_HIDE; }
    if (defaults.fields&SC2_ABIL_PEON_KILL_FINISH) { action.peon_kill_finish=defaults.peon_kill_finish; action.value_mask|=SC2_TECH_VALUE_PEON_KILL_FINISH; }
    if (defaults.fields&SC2_ABIL_KILL_ON_CANCEL) { action.kill_on_cancel=defaults.kill_on_cancel; action.value_mask|=SC2_TECH_VALUE_KILL_ON_CANCEL; }
    if (defaults.fields&SC2_ABIL_KILL_ON_FINISH) { action.kill_on_finish=defaults.kill_on_finish; action.value_mask|=SC2_TECH_VALUE_KILL_ON_FINISH; }
    if (defaults.fields&SC2_ABIL_REFUND_MINERALS) { action.refund_minerals=defaults.refund_minerals; action.value_mask|=SC2_TECH_VALUE_REFUND_MINERALS; }
    if (defaults.fields&SC2_ABIL_REFUND_VESPENE) { action.refund_vespene=defaults.refund_vespene; action.value_mask|=SC2_TECH_VALUE_REFUND_VESPENE; }
    if (action.kind==SC2_TECH_ACTION_TRAIN || action.kind==SC2_TECH_ACTION_RESEARCH) {
        action.queue_capacity=sc2_tech_producer_queue_capacity(unit);
        if (unit->tech_queue_capacity_present) action.value_mask|=SC2_TECH_VALUE_QUEUE_CAPACITY;
    }
    if (info.button_id[0]) snprintf(action.button_id,sizeof(action.button_id),"%s",info.button_id);
    if (command.button_id[0]) snprintf(action.button_id,sizeof(action.button_id),"%s",command.button_id);
    if (card && card->face[0]) snprintf(action.button_id,sizeof(action.button_id),"%s",card->face);
    if (action.button_id[0]) action.value_mask|=SC2_TECH_VALUE_BUTTON;
    cstring_t button_state=(command.fields&SC2_CMD_BUTTON_STATE)?command.button_state:info.button_state;
    snprintf(action.button_state_name,sizeof(action.button_state_name),"%s",button_state);
    action.button_state=SC2_TECH_BUTTON_DEFAULT;
    if (sc2_streqi(button_state,"Restricted")) action.button_state=SC2_TECH_BUTTON_RESTRICTED;
    else if (sc2_streqi(button_state,"Suppressed")) action.button_state=SC2_TECH_BUTTON_SUPPRESSED;
    else if (button_state[0] && !sc2_streqi(button_state,"Default") && !sc2_streqi(button_state,"Available")) action.button_state=SC2_TECH_BUTTON_UNKNOWN;
    if ((command.fields&SC2_CMD_BUTTON_STATE) || (info.fields&SC2_INFO_BUTTON_STATE)) action.value_mask|=SC2_TECH_VALUE_BUTTON_STATE;
    if (card) snprintf(action.raw_abilcmd,sizeof(action.raw_abilcmd),"%s",card->abilcmd);
    else snprintf(action.raw_abilcmd,sizeof(action.raw_abilcmd),"%s,%s",ability->id,command_slot);
    sc2TechOutput_t outputs[4]={0}; uint32_t output_count=0;
    if (has_info && (info.fields&SC2_INFO_OUTPUTS)) FOR_LOOP(i,info.output_count) if (info.outputs[i][0]) {
        if (output_count>=SC2_ARRAY_LEN(outputs)) { action.outputs_unresolved=true; break; }
        snprintf(outputs[output_count].unit_id,sizeof(outputs[output_count].unit_id),"%s",info.outputs[i]);
        outputs[output_count].ordinal=output_count; outputs[output_count].quantity=info.quantity[i];
        outputs[output_count].value_mask|=SC2_TECH_VALUE_QUANTITY;
        output_count++;
    }
    sc2TechRequirement_t reqs[16]={0}; uint32_t req_count=0;
    for (uint32_t i=0;i<info.requirement_count+command.requirement_count;i++) {
        cstring_t id=i<info.requirement_count?info.requirements[i]:command.requirements[i-info.requirement_count];
        bool resolved=false;
        for (uint32_t kind=SC2_TECH_REQ_USE;kind<=SC2_TECH_REQ_SHOW;kind++) {
            sc2TechRequirement_t const *req=SC2_MapTechRequirement(id,(sc2TechRequirementKind_t)kind);
            if (!req) continue;
            resolved=true;
            if (req_count<SC2_ARRAY_LEN(reqs)) reqs[req_count++]=*req; else action.requirements_unresolved=true;
            if (kind==SC2_TECH_REQ_USE) { snprintf(action.use_requirement_id,sizeof(action.use_requirement_id),"%s",id); action.value_mask|=SC2_TECH_VALUE_USE_REQUIREMENT; }
            else { snprintf(action.show_requirement_id,sizeof(action.show_requirement_id),"%s",id); action.value_mask|=SC2_TECH_VALUE_SHOW_REQUIREMENT; }
            action.requirements_unresolved|=req->unresolved;
        }
        if (!resolved) action.requirements_unresolved=true;
    }
    action.requirements_unresolved|=info.requirement_overflow||command.requirement_overflow;
    action.requirements_unresolved|=!has_info && action.kind!=SC2_TECH_ACTION_HARVEST;
    action.outputs_unresolved|=info.output_overflow;
    if (output_count) {
        float minerals=0,vespene=0,supply_required=0,supply_provided=0;
        bool has_minerals=true,has_vespene=true,has_supply=true,has_supply_provided=true;
        for (uint32_t i=0;i<output_count;i++) {
            sc2TechUnitEconomy_t economy;
            uint32_t quantity=outputs[i].quantity ? outputs[i].quantity : 1;
            action.quantity+=quantity;
            if (!SC2_MapUnitEconomy(outputs[i].unit_id,&economy)) {
                has_minerals=has_vespene=has_supply=has_supply_provided=false;
                continue;
            }
            minerals+=economy.mineral_cost*quantity; vespene+=economy.vespene_cost*quantity;
            supply_required+=economy.supply_required*quantity; supply_provided+=economy.supply_provided*quantity;
            has_minerals=has_minerals && (economy.value_mask&SC2_TECH_VALUE_MINERALS);
            has_vespene=has_vespene && (economy.value_mask&SC2_TECH_VALUE_VESPENE);
            has_supply=has_supply && (economy.value_mask&SC2_TECH_VALUE_SUPPLY_REQUIRED);
            has_supply_provided=has_supply_provided && (economy.value_mask&SC2_TECH_VALUE_SUPPLY_PROVIDED);
        }
        action.value_mask|=SC2_TECH_VALUE_QUANTITY;
        if (!(action.value_mask&SC2_TECH_VALUE_MINERALS) && has_minerals) {
            action.mineral_cost=minerals; action.value_mask|=SC2_TECH_VALUE_MINERALS; action.cost_source=SC2_TECH_COST_UNIT;
        }
        if (!(action.value_mask&SC2_TECH_VALUE_VESPENE) && has_vespene) {
            action.vespene_cost=vespene; action.value_mask|=SC2_TECH_VALUE_VESPENE; action.cost_source=SC2_TECH_COST_UNIT;
        }
        if (action.cost_source==SC2_TECH_COST_UNIT) action.value_mask|=SC2_TECH_VALUE_UNIT_COST_SOURCE;
        if (has_supply) { action.supply_required=supply_required; action.value_mask|=SC2_TECH_VALUE_SUPPLY_REQUIRED; }
        if (has_supply_provided) { action.supply_provided=supply_provided; action.value_mask|=SC2_TECH_VALUE_SUPPLY_PROVIDED; }
        sc2_tech_adjust_input_cost(&action,unit,&defaults);
    }
    if (!sc2_tech_action_append(catalog,unit,&action,outputs,output_count,reqs,req_count)) return false;
    return true;
}
static void sc2_build_abilarray_actions(sc2Catalog_t *catalog,sc2CatalogUnit_t *unit) {
    char links[256][SC2_LINK_LEN];
    uint32_t link_count=SC2_MapUnitLinks(unit->id,SC2_LINK_ABIL,links,SC2_ARRAY_LEN(links));
    FOR_LOOP(l,link_count) {
        sc2CatalogAbility_t const *ability=sc2_catalog_ability_id(catalog,links[l]);
        if (!ability || sc2_tech_action_kind(ability->class_name)==SC2_TECH_ACTION_UNKNOWN) continue;
        uint32_t ability_index=(uint32_t)(ability-catalog->abilities);
        FOR_LOOP(i,catalog->ability_infos_count) {
            sc2CatalogAbilityInfo_t const *source=&catalog->ability_infos[i];
            if (source->ability_index!=ability_index || source->removed) continue;
            char command_slot[SC2_TECH_SLOT_LEN]; snprintf(command_slot,sizeof(command_slot),"%s",source->slot);
            if (!strncasecmp(source->slot,"$unindexed",10)) {
                sc2CatalogAbilityCommand_t cmd={0}; bool has=false;
                sc2_resolve_ability_command(ability,"Execute",&cmd,&has,0);
                if (has) snprintf(command_slot,sizeof(command_slot),"Execute");
            }
            if (sc2_tech_has_action(catalog,unit,ability->id,command_slot)) continue;
            sc2_tech_action_build_row(catalog,unit,ability,command_slot,source->slot,NULL,"");
        }
        FOR_LOOP(i,catalog->ability_commands_count) {
            sc2CatalogAbilityCommand_t const *source=&catalog->ability_commands[i];
            if (source->ability_index!=ability_index || source->removed || sc2_tech_has_action(catalog,unit,ability->id,source->slot)) continue;
            sc2_tech_action_build_row(catalog,unit,ability,source->slot,source->slot,NULL,"");
        }
    }
}
static void sc2_build_all_tech_actions(void) {
    if (!sc2_persistent_catalog) return;
    sc2Catalog_t *catalog=sc2_persistent_catalog;
    for (uint32_t u=0;u<catalog->units_count;u++) {
        sc2CatalogUnit_t *unit=&catalog->units[u];
        unit->tech_action_first=catalog->tech_actions_count; unit->tech_action_count=0; unit->tech_actions_ready=true;
        char card_ids[64][SC2_TECH_SLOT_LEN]={{0}};
        uint32_t card_count=sc2_tech_collect_card_ids(unit,card_ids,1,0);
        sc2CatalogUnit_t const *chain[SC2_MAX_CATALOG_PARENT_DEPTH];
        uint32_t chain_count=sc2_tech_card_chain(unit,chain);
        for (uint32_t c=0;c<card_count;c++) for (int level=(int)chain_count-1;level>=0;level--)
            for (uint32_t at=chain[level]->first_card;at;at=catalog->cards[at].next) {
                sc2CatalogCard_t const *entry=&catalog->cards[at];
                sc2CardButton_t const *card=&entry->button;
                if (strcasecmp(entry->card_id,card_ids[c]) || !sc2_tech_card_entry_active(chain,(uint32_t)level,entry) || !card->abilcmd[0]) continue;
                char raw[sizeof(card->abilcmd)],ability_id[SC2_TECH_ID_LEN],slot[SC2_TECH_SLOT_LEN],info_slot[SC2_TECH_SLOT_LEN];
                snprintf(raw,sizeof(raw),"%s",card->abilcmd);
                char *comma=strchr(raw,','); if (!comma) continue;
                *comma++='\0'; snprintf(ability_id,sizeof(ability_id),"%s",raw); snprintf(slot,sizeof(slot),"%s",comma);
                sc2CatalogAbility_t const *ability=sc2_catalog_ability_id(catalog,ability_id);
                if (!ability) continue;
                if (sc2_tech_info_slot_for_command(ability,slot,info_slot))
                    sc2_tech_action_build_row(catalog,unit,ability,slot,info_slot,card,entry->card_id);
                else sc2_tech_action_build_row(catalog,unit,ability,slot,slot,card,entry->card_id);
            }
        sc2_build_abilarray_actions(catalog,unit);
    }
}
uint32_t SC2_MapTechActionCount(cstring_t producer_id) {
    sc2CatalogUnit_t const *unit=sc2_persistent_catalog && producer_id ? sc2_catalog_unit(sc2_persistent_catalog,producer_id) : NULL;
    return unit && unit->tech_actions_ready ? unit->tech_action_count : 0;
}
sc2TechAction_t const *SC2_MapTechAction(cstring_t producer_id,uint32_t ordinal) {
    sc2CatalogUnit_t const *unit=sc2_persistent_catalog && producer_id ? sc2_catalog_unit(sc2_persistent_catalog,producer_id) : NULL;
    if (!unit || !unit->tech_actions_ready || ordinal>=unit->tech_action_count) return NULL;
    return &sc2_persistent_catalog->tech_actions[unit->tech_action_first+ordinal];
}
sc2TechOutput_t const *SC2_MapTechActionOutput(sc2TechAction_t const *action,uint32_t ordinal) {
    if (!sc2_persistent_catalog || !action || ordinal>=action->output_count ||
        action->first_output+ordinal>=sc2_persistent_catalog->tech_outputs_count) return NULL;
    return &sc2_persistent_catalog->tech_outputs[action->first_output+ordinal];
}
static bool sc2_tech_reverse_match(sc2TechAction_t const *action,cstring_t id,bool upgrade) {
    if (!action || !(action->value_mask&SC2_TECH_VALUE_COMMAND_INDEX)) return false;
    if (upgrade) return (action->value_mask&SC2_TECH_VALUE_UPGRADE_ID) && !strcmp(action->upgrade_id,id);
    for (uint32_t i=0;i<action->output_count;i++) {
        sc2TechOutput_t const *out=SC2_MapTechActionOutput(action,i);
        if (out && !strcmp(out->unit_id,id)) return true;
    }
    return false;
}
static bool sc2_tech_reverse_duplicate(uint32_t row,cstring_t id,bool upgrade) {
    sc2TechAction_t const *action=&sc2_persistent_catalog->tech_actions[row];
    for (uint32_t i=0;i<row;i++) {
        sc2TechAction_t const *prev=&sc2_persistent_catalog->tech_actions[i];
        if (prev->command_index==action->command_index && !strcmp(prev->ability_id,action->ability_id) &&
            sc2_tech_reverse_match(prev,id,upgrade)) return true;
    }
    return false;
}
static sc2TechAction_t const *sc2_tech_reverse_at(cstring_t id,bool upgrade,uint32_t wanted) {
    if (!sc2_persistent_catalog || !id || !*id) return NULL;
    uint32_t seen=0;
    for (uint32_t i=0;i<sc2_persistent_catalog->tech_actions_count;i++) {
        sc2TechAction_t const *action=&sc2_persistent_catalog->tech_actions[i];
        if (!sc2_tech_reverse_match(action,id,upgrade) || sc2_tech_reverse_duplicate(i,id,upgrade)) continue;
        if (seen++==wanted) return action;
    }
    return NULL;
}
static uint32_t sc2_tech_reverse_count(cstring_t id,bool upgrade) {
    if (!sc2_persistent_catalog || !id || !*id) return 0;
    uint32_t count=0;
    for (uint32_t i=0;i<sc2_persistent_catalog->tech_actions_count;i++)
        if (sc2_tech_reverse_match(&sc2_persistent_catalog->tech_actions[i],id,upgrade) &&
            !sc2_tech_reverse_duplicate(i,id,upgrade)) count++;
    return count;
}
uint32_t SC2_MapTechUnitProducerCount(cstring_t id) { return sc2_tech_reverse_count(id,false); }
sc2TechAction_t const *SC2_MapTechUnitProducerAt(cstring_t id,uint32_t n) { return sc2_tech_reverse_at(id,false,n); }
uint32_t SC2_MapTechUpgradeProducerCount(cstring_t id) { return sc2_tech_reverse_count(id,true); }
sc2TechAction_t const *SC2_MapTechUpgradeProducerAt(cstring_t id,uint32_t n) { return sc2_tech_reverse_at(id,true,n); }
sc2TechRequirement_t const *SC2_MapTechActionRequirement(sc2TechAction_t const *action,uint32_t ordinal) {
    if (!sc2_persistent_catalog || !action || ordinal>=action->requirement_count ||
        action->first_requirement+ordinal>=sc2_persistent_catalog->action_requirements_count) return NULL;
    return &sc2_persistent_catalog->action_requirements[action->first_requirement+ordinal];
}
sc2TechLookupStatus_t SC2_MapTechActionByAbilCmd(cstring_t producer_id,cstring_t ability_id,cstring_t command_slot,
                                                  sc2TechAction_t const **action) {
    if (action) *action=NULL;
    if (!producer_id || !ability_id || !command_slot || !action) return SC2_TECH_LOOKUP_MISSING;
    sc2CatalogUnit_t const *unit=sc2_catalog_unit(sc2_persistent_catalog,producer_id);
    if (!unit || !unit->tech_actions_ready) return SC2_TECH_LOOKUP_MISSING;
    FOR_LOOP(i,unit->tech_action_count) {
        sc2TechAction_t const *row=&sc2_persistent_catalog->tech_actions[unit->tech_action_first+i];
        if (!strcasecmp(row->ability_id,ability_id) && !strcasecmp(row->command_slot,command_slot)) {
            if (*action) { *action=NULL; return SC2_TECH_LOOKUP_AMBIGUOUS; }
            *action=row;
        }
    }
    return *action ? SC2_TECH_LOOKUP_FOUND : SC2_TECH_LOOKUP_MISSING;
}
sc2TechLookupStatus_t SC2_MapTechActionByCommand(cstring_t ability_id,int32_t command_index,sc2TechAction_t const **action) {
    if (action) *action=NULL;
    if (!sc2_persistent_catalog || !ability_id || command_index<0 || !action) return SC2_TECH_LOOKUP_MISSING;
    FOR_LOOP(i,sc2_persistent_catalog->tech_actions_count) {
        sc2TechAction_t const *row=&sc2_persistent_catalog->tech_actions[i];
        if (!(row->value_mask&SC2_TECH_VALUE_COMMAND_INDEX) || row->command_index!=command_index || strcasecmp(row->ability_id,ability_id)) continue;
        *action=row;
        return SC2_TECH_LOOKUP_FOUND;
    }
    return *action ? SC2_TECH_LOOKUP_FOUND : SC2_TECH_LOOKUP_MISSING;
}
static void sc2_resolve_unit_economy(sc2CatalogUnit_t const *unit, sc2TechUnitEconomy_t *out, uint32_t depth) {
    if (!unit || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*unit->parent) sc2_resolve_unit_economy(sc2_catalog_unit(sc2_persistent_catalog,unit->parent),out,depth+1);
    if (unit->economy_mask & SC2_TECH_VALUE_MINERALS) out->mineral_cost=unit->mineral_cost;
    if (unit->economy_mask & SC2_TECH_VALUE_VESPENE) out->vespene_cost=unit->vespene_cost;
    if (unit->economy_mask & SC2_TECH_VALUE_BUILD_TIME) out->build_time=unit->build_time;
    if (unit->economy_mask & SC2_TECH_VALUE_RESOURCE_TYPE) snprintf(out->resource_type,sizeof(out->resource_type),"%s",unit->resource_type);
    if (unit->economy_mask & SC2_TECH_VALUE_RESOURCE_STATE) snprintf(out->resource_state,sizeof(out->resource_state),"%s",unit->resource_state);
    if (unit->economy_mask & (SC2_TECH_VALUE_SUPPLY_REQUIRED|SC2_TECH_VALUE_SUPPLY_PROVIDED)) {
        out->supply_required=unit->properties[12]; out->supply_provided=unit->properties[13];
    }
    out->value_mask |= unit->economy_mask;
    for (uint32_t i=0;i<SC2_TECH_RESOURCE_COUNT;i++) if (unit->resource_dropoff_present_mask & (1u<<i)) {
        out->resource_dropoff_present_mask |= 1u<<i;
        out->resource_dropoff_mask=(out->resource_dropoff_mask & ~(1u<<i)) | (unit->resource_dropoff_mask & (1u<<i));
    }
    if (unit->built_on_present) {
        out->built_on_present=true;
        out->built_on_count=MIN(unit->built_on_count,(uint32_t)SC2_TECH_BUILT_ON_MAX);
        memcpy(out->built_on,unit->built_on,sizeof(out->built_on));
    }
    snprintf(out->source_root,sizeof(out->source_root),"%s",sc2_catalog_source_names[MIN(unit->source_root_index,(uint8_t)(SC2_ARRAY_LEN(sc2_catalog_source_names)-1))]);
}
bool SC2_MapUnitEconomy(cstring_t unit_id, sc2TechUnitEconomy_t *out) {
    sc2CatalogUnit_t const *unit;
    if (!sc2_persistent_catalog || !unit_id || !out) return false;
    unit=sc2_catalog_unit(sc2_persistent_catalog,unit_id);
    if (!unit) return false;
    memset(out,0,sizeof(*out));
    snprintf(out->unit_id,sizeof(out->unit_id),"%s",unit_id);
    sc2_resolve_unit_economy(sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),out,0);
    sc2_resolve_unit_economy(unit,out,0);
    return true;
}
static sc2CatalogHarvest_t const *sc2_catalog_harvest_find(sc2Catalog_t const *catalog,cstring_t id) {
    FOR_LOOP(i,catalog->harvest_abilities_count)
        if (!strcasecmp(catalog->harvest_abilities[i].value.ability_id,id)) return &catalog->harvest_abilities[i];
    return NULL;
}
static void sc2_resolve_harvest_info(sc2CatalogHarvest_t const *row,sc2TechHarvestInfo_t *out,uint32_t depth) {
    if (!row || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*row->parent) sc2_resolve_harvest_info(sc2_catalog_harvest_find(sc2_persistent_catalog,row->parent),out,depth+1);
    sc2TechHarvestInfo_t const *src=&row->value;
    if (src->value_mask & SC2_TECH_HARVEST_RANGE) out->range=src->range;
    if (src->value_mask & SC2_TECH_HARVEST_ACQUIRE_RADIUS) out->acquire_radius=src->acquire_radius;
    for (uint32_t i=0;i<SC2_TECH_RESOURCE_COUNT;i++) {
        uint32_t bit=1u<<i;
        if (src->resource_allowed_present_mask&bit) {
            out->resource_allowed_present_mask|=bit; out->resource_allowed[i]=src->resource_allowed[i];
            if (src->resource_allowed[i]) out->resource_allowed_mask|=bit; else out->resource_allowed_mask&=~bit;
        }
        if (src->resource_acquire_present_mask&bit) {
            out->resource_acquire_present_mask|=bit;
            if (src->resource_acquire_mask&bit) out->resource_acquire_mask|=bit; else out->resource_acquire_mask&=~bit;
        }
        if (src->resource_destroy_present_mask&bit) {
            out->resource_destroy_present_mask|=bit;
            if (src->resource_destroy_mask&bit) out->resource_destroy_mask|=bit; else out->resource_destroy_mask&=~bit;
        }
        if (src->resource_amount_multiplier_present_mask&bit) { out->resource_amount_multiplier_present_mask|=bit; out->resource_amount_multiplier[i]=src->resource_amount_multiplier[i]; }
        if (src->resource_time_multiplier_present_mask&bit) { out->resource_time_multiplier_present_mask|=bit; out->resource_time_multiplier[i]=src->resource_time_multiplier[i]; }
        if (src->resource_amount_request_present_mask&bit) { out->resource_amount_request_present_mask|=bit; out->resource_amount_request[i]=src->resource_amount_request[i]; }
    }
    out->value_mask|=src->value_mask;
    snprintf(out->source_root,sizeof(out->source_root),"%s",sc2_catalog_source_names[MIN(row->source_root_index,(uint8_t)(SC2_ARRAY_LEN(sc2_catalog_source_names)-1))]);
}
bool SC2_MapHarvestInfo(cstring_t ability_id,sc2TechHarvestInfo_t *out) {
    if (!sc2_persistent_catalog || !ability_id || !out) return false;
    sc2CatalogHarvest_t const *row=sc2_catalog_harvest_find(sc2_persistent_catalog,ability_id);
    if (!row) return false;
    memset(out,0,sizeof(*out)); snprintf(out->ability_id,sizeof(out->ability_id),"%s",ability_id);
    sc2_resolve_harvest_info(row,out,0);
    return true;
}
static sc2CatalogResourceBehavior_t const *sc2_catalog_resource_behavior_find(sc2Catalog_t const *catalog,cstring_t id) {
    FOR_LOOP(i,catalog->resource_behaviors_count)
        if (!strcasecmp(catalog->resource_behaviors[i].value.id,id)) return &catalog->resource_behaviors[i];
    return NULL;
}
static void sc2_resolve_resource_behavior(sc2CatalogResourceBehavior_t const *row,sc2TechResourceBehavior_t *out,uint32_t depth) {
    if (!row || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*row->parent) sc2_resolve_resource_behavior(sc2_catalog_resource_behavior_find(sc2_persistent_catalog,row->parent),out,depth+1);
    sc2TechResourceBehavior_t const *src=&row->value;
    if (src->value_mask&SC2_TECH_RESOURCE_CAPACITY) out->capacity=src->capacity;
    if (src->value_mask&SC2_TECH_RESOURCE_CONTENTS) out->contents=src->contents;
    if (src->value_mask&SC2_TECH_RESOURCE_HARVEST_TIME) out->harvest_time=src->harvest_time;
    if (src->value_mask&SC2_TECH_RESOURCE_HARVEST_AMOUNT) out->harvest_amount=src->harvest_amount;
    if (src->value_mask&SC2_TECH_RESOURCE_RETURN_DELAY) out->return_delay=src->return_delay;
    if (src->value_mask&SC2_TECH_RESOURCE_IDEAL_HARVESTERS) out->ideal_harvester_count=src->ideal_harvester_count;
    if (src->value_mask&SC2_TECH_RESOURCE_ENABLED_SEARCH_RADIUS) out->enabled_search_radius=src->enabled_search_radius;
    if (src->value_mask&SC2_TECH_RESOURCE_CARRY_BEHAVIOR) snprintf(out->carry_resource_behavior,sizeof(out->carry_resource_behavior),"%s",src->carry_resource_behavior);
    if (src->value_mask&SC2_TECH_RESOURCE_REQUIRED_ALLIANCE) snprintf(out->required_alliance,sizeof(out->required_alliance),"%s",src->required_alliance);
    if (src->value_mask&SC2_TECH_RESOURCE_ENABLED_SEARCH_FILTERS) snprintf(out->enabled_search_filters,sizeof(out->enabled_search_filters),"%s",src->enabled_search_filters);
    if (src->value_mask&SC2_TECH_RESOURCE_REMOVE_WHEN_EMPTY) out->remove_when_empty=src->remove_when_empty;
    if (src->value_mask&SC2_TECH_RESOURCE_HIDE_HARVESTERS) out->hide_harvesters=src->hide_harvesters;
    out->value_mask|=src->value_mask;
    out->resource_type_mask|=src->resource_type_mask;
    out->resource_state_mask|=src->resource_state_mask;
    snprintf(out->source_root,sizeof(out->source_root),"%s",sc2_catalog_source_names[MIN(row->source_root_index,(uint8_t)(SC2_ARRAY_LEN(sc2_catalog_source_names)-1))]);
}
static void sc2_resolve_resource_behavior_types(void) {
    if (!sc2_persistent_catalog) return;
    for (uint32_t i=0;i<sc2_persistent_catalog->units_count;i++) {
        sc2CatalogUnit_t const *unit=&sc2_persistent_catalog->units[i];
        sc2LinkSlots_t slots={0}; sc2TechUnitEconomy_t economy;
        sc2_resolve_unit_links(sc2_persistent_catalog,sc2_catalog_unit(sc2_persistent_catalog,"$CUnit"),SC2_LINK_BEHAVIOR,&slots,0);
        sc2_resolve_unit_links(sc2_persistent_catalog,unit,SC2_LINK_BEHAVIOR,&slots,0);
        if (!SC2_MapUnitEconomy(unit->id,&economy)) continue;
        int resource=sc2_tech_resource_index(economy.resource_type);
        uint32_t type_bit=resource>=0 ? 1u<<resource : 0;
        uint32_t state_bit=!strcasecmp(economy.resource_state,"Raw") ? SC2_TECH_RESOURCE_STATE_RAW :
            !strcasecmp(economy.resource_state,"Harvestable") ? SC2_TECH_RESOURCE_STATE_HARVESTABLE : 0;
        if (!type_bit && !state_bit) continue;
        for (uint32_t s=0;s<slots.count;s++) {
            if (!slots.present[s]) continue;
            sc2CatalogResourceBehavior_t *row=(sc2CatalogResourceBehavior_t *)sc2_catalog_resource_behavior_find(sc2_persistent_catalog,slots.link[s]);
            if (!row) continue;
            row->value.resource_type_mask|=type_bit;
            row->value.resource_state_mask|=state_bit;
        }
    }
}
bool SC2_MapResourceBehavior(cstring_t behavior_id,sc2TechResourceBehavior_t *out) {
    if (!sc2_persistent_catalog || !behavior_id || !out) return false;
    sc2CatalogResourceBehavior_t const *row=sc2_catalog_resource_behavior_find(sc2_persistent_catalog,behavior_id);
    if (!row) return false;
    memset(out,0,sizeof(*out)); snprintf(out->id,sizeof(out->id),"%s",behavior_id);
    sc2_resolve_resource_behavior(row,out,0);
    return true;
}
static sc2CatalogUpgrade_t const *sc2_catalog_upgrade_find(sc2Catalog_t const *catalog,cstring_t id) {
    FOR_LOOP(i,catalog->upgrades_count) if (!strcasecmp(catalog->upgrades[i].id,id)) return &catalog->upgrades[i];
    return NULL;
}
static void sc2_resolve_upgrade_info(sc2CatalogUpgrade_t const *row,sc2UpgradeInfo_t *out,uint32_t depth) {
    if (!row || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return;
    if (*row->parent) sc2_resolve_upgrade_info(sc2_catalog_upgrade_find(sc2_persistent_catalog,row->parent),out,depth+1);
    if (row->value_mask&SC2_TECH_VALUE_MAX_LEVEL) out->max_level=row->max_level;
    out->value_mask|=row->value_mask;
    snprintf(out->source_root,sizeof(out->source_root),"%s",sc2_catalog_source_names[MIN(row->source_root_index,(uint8_t)(SC2_ARRAY_LEN(sc2_catalog_source_names)-1))]);
}
bool SC2_MapUpgradeInfo(cstring_t upgrade_id,sc2UpgradeInfo_t *out) {
    if (!sc2_persistent_catalog || !upgrade_id || !out) return false;
    sc2CatalogUpgrade_t const *row=sc2_catalog_upgrade_find(sc2_persistent_catalog,upgrade_id);
    if (!row) return false;
    memset(out,0,sizeof(*out)); snprintf(out->id,sizeof(out->id),"%s",upgrade_id);
    sc2_resolve_upgrade_info(row,out,0);
    return true;
}

uint32_t SC2_MapTechRequirementCount(cstring_t requirement_id,sc2TechRequirementKind_t kind) {
    uint32_t count=0;
    if (!sc2_persistent_catalog || !requirement_id) return 0;
    FOR_LOOP(i,sc2_persistent_catalog->requirements_count) {
        sc2TechRequirement_t const *row=&sc2_persistent_catalog->requirements[i].value;
        if (row->present && row->kind==kind && !strcasecmp(row->id,requirement_id)) count++;
    }
    return count;
}
sc2TechRequirement_t const *SC2_MapTechRequirementAt(cstring_t requirement_id,sc2TechRequirementKind_t kind,uint32_t ordinal) {
    if (!sc2_persistent_catalog || !requirement_id) return NULL;
    FOR_LOOP(i,sc2_persistent_catalog->requirements_count) {
        sc2TechRequirement_t const *row=&sc2_persistent_catalog->requirements[i].value;
        if (!row->present || row->kind!=kind || strcasecmp(row->id,requirement_id)) continue;
        if (!ordinal--) return row;
    }
    return NULL;
}
sc2TechRequirement_t const *SC2_MapTechRequirement(cstring_t requirement_id,sc2TechRequirementKind_t kind) {
    return SC2_MapTechRequirementAt(requirement_id,kind,0);
}
sc2TechReqNode_t const *SC2_MapTechRequirementNode(uint32_t node_id) {
    if (!sc2_persistent_catalog || !node_id || node_id>sc2_persistent_catalog->requirement_nodes_count) return NULL;
    return &sc2_persistent_catalog->requirement_nodes[node_id-1].value;
}
sc2TechReqNode_t const *SC2_MapTechRequirementChild(sc2TechReqNode_t const *node,uint32_t ordinal) {
    if (!sc2_persistent_catalog || !node || ordinal>=node->child_count ||
        node->first_child+ordinal>=sc2_persistent_catalog->requirement_children_count) return NULL;
    uint32_t child_id=sc2_persistent_catalog->requirement_children[node->first_child+ordinal];
    return child_id ? SC2_MapTechRequirementNode(child_id) : NULL;
}
static bool sc2_finalize_tech_aliases(sc2Catalog_t *catalog) {
    if (!catalog || catalog!=sc2_persistent_catalog) return false;
    for (uint32_t r=0;r<catalog->requirement_nodes_count;r++) {
        sc2CatalogReqNode_t *row=&catalog->requirement_nodes[r];
        sc2TechReqNode_t *node=&row->value;
        node->first_alias=catalog->tech_aliases_count; node->alias_count=0;
        if (node->kind!=SC2_TECH_NODE_COUNT_UNIT || strncasecmp(node->link,"Alias_",6)) continue;
        for (uint32_t u=0;u<catalog->units_count;u++) {
            char links[SC2_MAX_LINK_SLOTS][SC2_LINK_LEN];
            uint32_t count=SC2_MapUnitLinks(catalog->units[u].id,SC2_LINK_TECH_ALIAS,links,SC2_ARRAY_LEN(links));
            bool matches=false;
            FOR_LOOP(i,count) if (!strcasecmp(links[i],node->link)) { matches=true; break; }
            if (!matches) continue;
            bool duplicate=false;
            FOR_LOOP(i,node->alias_count)
                if (!strcasecmp(catalog->tech_aliases[node->first_alias+i].unit_id,catalog->units[u].id)) { duplicate=true; break; }
            if (duplicate) continue;
            if (catalog->tech_aliases_count==catalog->tech_aliases_capacity) {
                uint32_t capacity=catalog->tech_aliases_capacity ? catalog->tech_aliases_capacity*2 : 32;
                void *memory=realloc(catalog->tech_aliases,(size_t)capacity*sizeof(*catalog->tech_aliases));
                if (!memory) return false;
                catalog->tech_aliases=memory; catalog->tech_aliases_capacity=capacity;
            }
            sc2TechAlias_t *alias=&catalog->tech_aliases[catalog->tech_aliases_count++];
            snprintf(alias->source_id,sizeof(alias->source_id),"%s",node->link);
            snprintf(alias->unit_id,sizeof(alias->unit_id),"%s",catalog->units[u].id);
            node->alias_count++;
        }
        if (!node->alias_count) node->unresolved=true;
    }
    return true;
}
sc2TechAlias_t const *SC2_MapTechRequirementAlias(sc2TechReqNode_t const *node,uint32_t ordinal) {
    if (!sc2_persistent_catalog || !node || ordinal>=node->alias_count || !node->id ||
        node->id>sc2_persistent_catalog->requirement_nodes_count) return NULL;
    uint32_t index=node->first_alias+ordinal;
    return index<sc2_persistent_catalog->tech_aliases_count ? &sc2_persistent_catalog->tech_aliases[index] : NULL;
}

#endif
