/* Private catalog parsing/resolution for the supported damage-effect subset.
 * Included by sc2_map.c; unknown graphs/validators fail rather than inventing damage. */
static int sc2_catalog_target_bit(cstring_t name);
static bool sc2_damage_filter(cstring_t text, sc2DamageEffect_t *damage);
static bool sc2_combat_xml_attr_text(xmlNode *node,cstring_t name,char *out,size_t size) {
    xmlChar *text=xmlGetProp(node,(xmlChar const *)name);
    if (!text) return false;
    snprintf(out,size,"%s",(cstring_t)text); xmlFree(text); return true;
}
static sc2CatalogValidator_t const *sc2_find_validator(cstring_t id);
#define SC2_COMBAT_LINK_ARRAY_APPEND 0x80u
#define SC2_COMBAT_LINK_ARRAY_REMOVED 0x40u
#define SC2_COMBAT_LINK_ARRAY_PATCH 0x20u
enum { SC2_COMBAT_LINK_TEMPLATE_FILTER=2u };
enum { SC2_COMBAT_AREA_RADIUS_PRESENT=1u, SC2_COMBAT_AREA_ARC_PRESENT=2u, SC2_COMBAT_AREA_MAX_COUNT_PRESENT=4u };
static bool sc2_combat_add_link(sc2CombatEffect_t *effect,cstring_t id,uint8_t role,uint32_t at);
static bool sc2_compile_predicate_graph(cstring_t id,sc2CombatPredicate_t *predicates,uint8_t *count,uint8_t *result);
static int sc2_effect_index(xmlNode *node, uint32_t *next, uint32_t capacity) {
    char index[16];
    int at;
    if (sc2_xml_attr(node,"index",index,sizeof(index))) {
        at=atoi(index);
        if (at>=0 && (uint32_t)at<capacity && *next<=(uint32_t)at) *next=(uint32_t)at+1;
    } else at=(int)(*next)++;
    return at>=0 && (uint32_t)at<capacity ? at : -1;
}
static uint32_t sc2_mask_next_index(uint32_t mask) {
    uint32_t next=0;
    for (uint32_t i=0;i<32;i++) if (mask&(1u<<i)) next=i+1;
    return next;
}
static uint32_t sc2_combat_next_link_index(sc2CombatEffect_t const *effect,uint8_t role) {
    uint32_t next=0;
    FOR_LOOP(i,effect->link_count) if (effect->links[i].role==role && (uint32_t)effect->links[i].index>=next)
        next=(uint32_t)effect->links[i].index+1;
    return next;
}
static sc2CombatEffectLink_t *sc2_combat_find_link(sc2CombatEffect_t *effect,uint8_t role,uint32_t at) {
    FOR_LOOP(i,effect->link_count) if (effect->links[i].role==role && effect->links[i].index==at) return &effect->links[i];
    return NULL;
}
static bool sc2_combat_remove_link_at(sc2CombatEffect_t *effect,uint8_t role,uint32_t at) {
    if (at>=SC2_DAMAGE_EFFECTS) return false;
    sc2CombatEffectLink_t *link=sc2_combat_find_link(effect,role,at);
    if (!link) {
        if (effect->link_count>=SC2_DAMAGE_EFFECTS) return false;
        link=&effect->links[effect->link_count++]; memset(link,0,sizeof(*link));
        link->role=role; link->index=(uint8_t)at;
    }
    link->id[0]=0; link->flags=SC2_COMBAT_LINK_ARRAY_REMOVED;
    return true;
}
static bool sc2_combat_array_link(sc2CombatEffect_t *effect,cstring_t id,uint8_t role,uint32_t at,bool append) {
    if (id && !*id) return sc2_combat_remove_link_at(effect,role,at);
    if (!sc2_combat_add_link(effect,id,role,at)) return false;
    sc2CombatEffectLink_t *link=sc2_combat_find_link(effect,role,at);
    if (!link) return false;
    link->flags&=(uint8_t)~(SC2_COMBAT_LINK_ARRAY_APPEND|SC2_COMBAT_LINK_ARRAY_REMOVED);
    link->property_mask=0;
    if (append) link->flags|=SC2_COMBAT_LINK_ARRAY_APPEND;
    return true;
}
static sc2CombatEffectLink_t *sc2_combat_add_array_patch(sc2CombatEffect_t *effect,uint8_t role,uint32_t at) {
    if (at>=SC2_DAMAGE_EFFECTS) return NULL;
    sc2CombatEffectLink_t *link=sc2_combat_find_link(effect,role,at);
    if (!link) {
        if (effect->link_count>=SC2_DAMAGE_EFFECTS) return NULL;
        link=&effect->links[effect->link_count++]; memset(link,0,sizeof(*link));
        link->role=role; link->index=(uint8_t)at;
    }
    link->flags=(uint8_t)((link->flags&~(SC2_COMBAT_LINK_ARRAY_APPEND|SC2_COMBAT_LINK_ARRAY_REMOVED))|SC2_COMBAT_LINK_ARRAY_PATCH);
    return link;
}
enum { SC2_VF_WHICH=1u, SC2_VF_FIELD=2u, SC2_VF_COMPARE=4u, SC2_VF_VALUE=8u, SC2_VF_FILTERS=16u,
       SC2_VF_UNIT_TYPE=32u, SC2_VF_REFERENCE=64u, SC2_VF_LOCATION=128u, SC2_VF_CHILDREN=256u,
       SC2_VF_FIND=512u, SC2_VF_OTHER_LOCATION=1024u, SC2_VF_OTHER_EFFECT=2048u, SC2_VF_NEGATE=4096u,
       SC2_VF_OTHER_UNIT=8192u, SC2_VF_TYPE=16384u };
enum { SC2_CX_MODIFY_FLAGS=1u, SC2_CX_MARKER=2u, SC2_CX_VITAL=4u };
enum { SC2_CE_CHILD=1, SC2_CE_INITIAL=2, SC2_CE_PERIODIC=4, SC2_CE_LAUNCH=8,
       SC2_CE_IMPACT=16, SC2_CE_PERIOD=32, SC2_CE_DURATION=64, SC2_CE_SPEED=128,
       SC2_CE_PERIOD_COUNT=256, SC2_CE_CHANNELED=512, SC2_CE_AMMO=1024, SC2_CE_MOVER=2048,
       SC2_CE_INITIAL_DELAY=4096, SC2_CE_EXPIRE=8192, SC2_CE_SEARCH_FILTER=16384,
       SC2_CE_SEARCH_FLAGS=32768, SC2_CE_SWITCH=65536, SC2_CE_AREA=131072, SC2_CE_EXPIRE_DELAY=262144,
       SC2_CE_BEHAVIOR=524288, SC2_CE_SCOPE=1048576, SC2_CE_INITIAL_OFFSET=2097152,
       SC2_CE_PERIODIC_OFFSET=4194304, SC2_CE_FINAL=8388608, SC2_CE_MAX_COUNT=16777216,
       SC2_CE_LOCATIONS=33554432, SC2_CE_MIN_COUNT_ERROR=67108864, SC2_CE_AMMO_EFFECT=134217728,
       SC2_CE_TARGET_LOCATION=268435456, SC2_CE_WHICH_LOCATION=536870912, SC2_CE_TIME_SCALE=1073741824,
       SC2_CE_PERIODIC_VALIDATOR=2147483648u };
static void sc2_combat_mark_invalid(sc2CatalogCombat_t *entry,cstring_t field) {
    if (!entry->invalid) snprintf(entry->invalid_field,sizeof(entry->invalid_field),"%s",field);
    entry->invalid=true;
}
static bool sc2_combat_vector3(cstring_t text,float out[3]) {
    char *end=NULL;
    for (uint32_t i=0;i<3;i++) {
        out[i]=strtof(text,&end);
        if (end==text || !isfinite(out[i])) return false;
        if (i<2 && *end!=',') return false;
        text=i<2 ? end+1 : end;
    }
    return *text=='\0';
}
static uint8_t sc2_effect_location(cstring_t text) {
    static cstring_t const names[]={"","SourceUnit","CasterUnit","SourceUnitOrPoint","CasterUnitOrPoint","SourcePoint","TargetPoint","TargetUnit","TargetUnitOrPoint","CasterPoint","OriginPoint"};
    FOR_LOOP(i,SC2_ARRAY_LEN(names)) if (!strcmp(text,names[i])) return (uint8_t)i;
    return 0;
}
static bool sc2_effect_target_filter_alias(cstring_t effect_id,cstring_t validator_id) {
    size_t effect_length=effect_id?strlen(effect_id):0;
    return effect_length>0 && validator_id && strlen(validator_id)==effect_length+13 &&
        !strncmp(validator_id,effect_id,effect_length) && !strcmp(validator_id+effect_length,"TargetFilters");
}
static bool sc2_combat_target_filter_name(cstring_t validator_id) {
    size_t length=validator_id?strlen(validator_id):0;
    return length>13 && !strcmp(validator_id+length-13,"TargetFilters");
}
static bool sc2_combat_add_link(sc2CombatEffect_t *effect,cstring_t id,uint8_t role,uint32_t at) {
    if (!id || !*id || at>=SC2_DAMAGE_EFFECTS) return false;
    sc2CombatEffectLink_t *link=NULL;
    FOR_LOOP(i,effect->link_count) if (effect->links[i].role==role && effect->links[i].index==at) { link=&effect->links[i]; break; }
    if (!link) {
        if (effect->link_count>=SC2_DAMAGE_EFFECTS) return false;
        link=&effect->links[effect->link_count++];
        memset(link,0,sizeof(*link));
        link->predicate_index=-1;
    }
    snprintf(link->id,sizeof(link->id),"%s",id);
    link->role=role; link->index=(uint8_t)at;
    return true;
}
static void sc2_combat_clear_role(sc2CombatEffect_t *effect,uint8_t role) {
    uint32_t write=0;
    FOR_LOOP(i,effect->link_count) if (effect->links[i].role!=role) effect->links[write++]=effect->links[i];
    effect->link_count=(uint8_t)write;
}
static void sc2_combat_clear_link_index(sc2CombatEffect_t *effect,uint8_t role,uint32_t at) {
    uint32_t write=0;
    FOR_LOOP(i,effect->link_count) if (effect->links[i].role!=role || effect->links[i].index!=at)
        effect->links[write++]=effect->links[i];
    effect->link_count=(uint8_t)write;
}
static bool sc2_combat_array_role(uint8_t role) {
    return role==SC2_COMBAT_LINK_CHILD || role==SC2_COMBAT_LINK_INITIAL || role==SC2_COMBAT_LINK_PERIODIC ||
        role==SC2_COMBAT_LINK_SWITCH_CASE || role==SC2_COMBAT_LINK_AREA || role==SC2_COMBAT_LINK_VALIDATOR;
}
static bool sc2_combat_overlay_array_role(sc2CombatEffect_t *out,sc2CombatEffect_t const *raw,uint8_t role) {
    FOR_LOOP(i,raw->link_count) {
        sc2CombatEffectLink_t const *source=&raw->links[i];
        if (source->role!=role) continue;
        if (source->flags&SC2_COMBAT_LINK_ARRAY_REMOVED) { sc2_combat_clear_link_index(out,role,source->index); continue; }
        uint32_t at=(source->flags&SC2_COMBAT_LINK_ARRAY_APPEND)?sc2_combat_next_link_index(out,role):source->index;
        if (role==SC2_COMBAT_LINK_VALIDATOR && (source->flags&SC2_COMBAT_LINK_ARRAY_APPEND) && source->index==0) {
            sc2CombatEffectLink_t *template_slot=sc2_combat_find_link(out,role,0);
            if (template_slot && (template_slot->flags&SC2_COMBAT_LINK_TEMPLATE_FILTER)) at=0;
        }
        if (source->flags&SC2_COMBAT_LINK_ARRAY_PATCH) {
            sc2CombatEffectLink_t *target=sc2_combat_find_link(out,role,at);
            if (!target) {
                if (!source->id[0] || !sc2_combat_add_link(out,source->id,role,at)) return false;
                target=sc2_combat_find_link(out,role,at);
            }
            if (!target || (!target->id[0] && !source->id[0])) return false;
            if (source->id[0]) snprintf(target->id,sizeof(target->id),"%s",source->id);
            if (source->property_mask&SC2_COMBAT_AREA_RADIUS_PRESENT) target->radius=source->radius;
            if (source->property_mask&SC2_COMBAT_AREA_ARC_PRESENT) target->arc=source->arc;
            if (source->property_mask&SC2_COMBAT_AREA_MAX_COUNT_PRESENT) target->max_count=source->max_count;
            target->property_mask|=source->property_mask;
            continue;
        }
        if (!sc2_combat_add_link(out,source->id,role,at)) return false;
        sc2CombatEffectLink_t *target=sc2_combat_find_link(out,role,at);
        if (!target) return false;
        bool inherited_filter_template=role==SC2_COMBAT_LINK_VALIDATOR && (target->flags&SC2_COMBAT_LINK_TEMPLATE_FILTER) &&
            sc2_combat_target_filter_name(source->id) && !sc2_find_validator(source->id);
        *target=*source; target->index=(uint8_t)at;
        if (inherited_filter_template) target->flags|=SC2_COMBAT_LINK_TEMPLATE_FILTER;
        target->flags&=(uint8_t)~(SC2_COMBAT_LINK_ARRAY_APPEND|SC2_COMBAT_LINK_ARRAY_REMOVED);
        if (role==SC2_COMBAT_LINK_SWITCH_CASE && *source->validator) {
            uint8_t predicate=0;
            if (!sc2_compile_predicate_graph(source->validator,out->predicates,&out->predicate_count,&predicate)) return false;
            target->predicate_index=predicate;
        } else if (role==SC2_COMBAT_LINK_SWITCH_CASE) target->predicate_index=-1;
    }
    return true;
}
static void sc2_parse_runtime_effect_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root=xmlDocGetRootElement(doc);
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        cstring_t tag=(cstring_t)node->name;
        uint8_t kind=sc2_streqi(tag,"CEffectCreatePersistent") ? SC2_COMBAT_PERSISTENT :
            sc2_streqi(tag,"CEffectLaunchMissile") ? SC2_COMBAT_LAUNCH_MISSILE :
            sc2_streqi(tag,"CEffectSwitch") ? SC2_COMBAT_SWITCH :
            sc2_streqi(tag,"CEffectEnumArea") ? SC2_COMBAT_ENUM_AREA :
            sc2_streqi(tag,"CEffectUseMagazine") ? SC2_COMBAT_USE_MAGAZINE :
            sc2_streqi(tag,"CEffectReleaseMagazine") ? SC2_COMBAT_RELEASE_MAGAZINE :
            sc2_streqi(tag,"CEffectApplyBehavior") ? SC2_COMBAT_APPLY_BEHAVIOR :
            sc2_streqi(tag,"CEffectRemoveBehavior") ? SC2_COMBAT_REMOVE_BEHAVIOR :
            sc2_streqi(tag,"CEffectModifyUnit") ? SC2_COMBAT_MODIFY_UNIT :
            sc2_streqi(tag,"CEffectCreateUnit") ? SC2_COMBAT_CREATE_UNIT :
            sc2_streqi(tag,"CEffectTransferBehavior") ? SC2_COMBAT_TRANSFER_BEHAVIOR :
            sc2_streqi(tag,"CEffectIssueOrder") ? SC2_COMBAT_ISSUE_ORDER :
            sc2_streqi(tag,"CEffectDestroyPersistent") ? SC2_COMBAT_DESTROY_PERSISTENT :
            sc2_streqi(tag,"CEffectDamage") ? SC2_COMBAT_DAMAGE :
            sc2_streqi(tag,"CEffectSet") ? SC2_COMBAT_SET : 0;
        if (!kind) continue;
        char id[64], parent[64];
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
            char is_default[8];
            if (!sc2_xml_attr(node,"default",is_default,sizeof(is_default)) || !atoi(is_default)) continue;
            snprintf(id,sizeof(id),"$%s",tag);
        }
        sc2CatalogCombat_t *entry=NULL;
        for (uint32_t i=0;i<catalog->combat_effects_count;i++)
            if (!strcmp(catalog->combat_effects[i].value.id,id)) { entry=&catalog->combat_effects[i]; break; }
        if (!entry) {
            if (catalog->combat_effects_count>=4096) { fprintf(stderr,"SC2 combat effect catalog full: %s\n",id); continue; }
            if (catalog->combat_effects_count==catalog->combat_effects_capacity) {
                uint32_t capacity=catalog->combat_effects_capacity ? catalog->combat_effects_capacity*2 : 32;
                if (capacity>4096) capacity=4096;
                sc2CatalogCombat_t *grown=realloc(catalog->combat_effects,(size_t)capacity*sizeof(*grown));
                if (!grown) { fprintf(stderr,"SC2 combat effect catalog allocation failed: %s\n",id); continue; }
                memset(grown+catalog->combat_effects_capacity,0,(size_t)(capacity-catalog->combat_effects_capacity)*sizeof(*grown));
                catalog->combat_effects=grown; catalog->combat_effects_capacity=capacity;
            }
            entry=&catalog->combat_effects[catalog->combat_effects_count++];
            snprintf(entry->value.id,sizeof(entry->value.id),"%s",id);
        }
        entry->value.kind=kind;
        if (sc2_xml_attr(node,"parent",parent,sizeof(parent))) snprintf(entry->parent,sizeof(entry->parent),"%s",parent);
        uint32_t children=0, initial=0, periodic=0, periods=sc2_mask_next_index(entry->periods_mask), offsets=sc2_mask_next_index(entry->offsets_mask), validators=0, movers=0, cases=0, areas=0;
        uint32_t local_fields=0;
        bool validators_seen=false;
        for (xmlNode *c=node->children;c;c=c->next) {
            cstring_t name=(cstring_t)c->name;
            char value[128];
            bool const removed=sc2_xml_attr(c,"removed",value,sizeof(value)) && atoi(value)!=0;
            if (sc2_streqi(name,"EffectArray")) {
                if (!(local_fields&SC2_CE_CHILD)) children=sc2_combat_next_link_index(&entry->value,SC2_COMBAT_LINK_CHILD);
                local_fields|=SC2_CE_CHILD;
                char index_text[16]; bool explicit_index=sc2_xml_attr(c,"index",index_text,sizeof(index_text));
                int at=sc2_effect_index(c,&children,SC2_DAMAGE_EFFECTS);
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                if (removed) value[0]=0;
                else if (!sc2_combat_xml_attr_text(c,"value",value,sizeof(value))) { sc2_combat_mark_invalid(entry,name); continue; }
                if ((removed && !explicit_index) || !sc2_combat_array_link(&entry->value,value,SC2_COMBAT_LINK_CHILD,(uint32_t)at,!explicit_index)) sc2_combat_mark_invalid(entry,name);
                entry->fields|=SC2_CE_CHILD;
            } else if (sc2_streqi(name,"InitialEffect") || sc2_streqi(name,"EffectInitialArray")) {
                bool const array=sc2_streqi(name,"EffectInitialArray");
                if (array && !(local_fields&SC2_CE_INITIAL)) initial=sc2_combat_next_link_index(&entry->value,SC2_COMBAT_LINK_INITIAL);
                else if (!array && !(local_fields&SC2_CE_INITIAL)) sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_INITIAL);
                local_fields|=SC2_CE_INITIAL;
                char index_text[16]; bool explicit_index=!array || sc2_xml_attr(c,"index",index_text,sizeof(index_text));
                int at=!array ? 0 : sc2_effect_index(c,&initial,SC2_DAMAGE_EFFECTS);
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                if (removed) value[0]=0;
                else if (!sc2_combat_xml_attr_text(c,"value",value,sizeof(value))) { sc2_combat_mark_invalid(entry,name); continue; }
                if ((removed && !explicit_index) || !sc2_combat_array_link(&entry->value,value,SC2_COMBAT_LINK_INITIAL,(uint32_t)at,!explicit_index)) sc2_combat_mark_invalid(entry,name);
                entry->fields|=SC2_CE_INITIAL;
            } else if (sc2_streqi(name,"PeriodicEffectArray")) {
                if (!(local_fields&SC2_CE_PERIODIC)) periodic=sc2_combat_next_link_index(&entry->value,SC2_COMBAT_LINK_PERIODIC);
                local_fields|=SC2_CE_PERIODIC;
                char index_text[16]; bool explicit_index=sc2_xml_attr(c,"index",index_text,sizeof(index_text));
                int at=sc2_effect_index(c,&periodic,SC2_DAMAGE_EFFECTS);
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                if (removed) value[0]=0;
                else if (!sc2_combat_xml_attr_text(c,"value",value,sizeof(value))) { sc2_combat_mark_invalid(entry,name); continue; }
                if ((removed && !explicit_index) || !sc2_combat_array_link(&entry->value,value,SC2_COMBAT_LINK_PERIODIC,(uint32_t)at,!explicit_index)) sc2_combat_mark_invalid(entry,name);
                entry->fields|=SC2_CE_PERIODIC;
            } else if (sc2_streqi(name,"LaunchEffect")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_LAUNCH); if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_LAUNCH,0)) sc2_combat_mark_invalid(entry,name); entry->fields|=SC2_CE_LAUNCH; }
            } else if (sc2_streqi(name,"ImpactEffect")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_IMPACT); if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_IMPACT,0)) sc2_combat_mark_invalid(entry,name); entry->fields|=SC2_CE_IMPACT; }
            } else if (sc2_streqi(name,"ExpireEffect")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_EXPIRE); if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_EXPIRE,0)) sc2_combat_mark_invalid(entry,name); entry->fields|=SC2_CE_EXPIRE; }
            } else if (sc2_streqi(name,"FinalEffect") || sc2_streqi(name,"FinishEffect")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_FINAL); if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_FINAL,0)) sc2_combat_mark_invalid(entry,name); entry->fields|=SC2_CE_FINAL; }
            } else if (sc2_streqi(name,"ValidatorArray")) {
                entry->validators_present=true;
                if (!validators_seen) validators=sc2_combat_next_link_index(&entry->value,SC2_COMBAT_LINK_VALIDATOR);
                validators_seen=true;
                char index_text[16]; bool explicit_index=sc2_xml_attr(c,"index",index_text,sizeof(index_text));
                int at=sc2_effect_index(c,&validators,SC2_DAMAGE_VALIDATORS);
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                if (removed) value[0]=0;
                else if (!sc2_combat_xml_attr_text(c,"value",value,sizeof(value))) { sc2_combat_mark_invalid(entry,name); continue; }
                if ((removed && !explicit_index) || !sc2_combat_array_link(&entry->value,value,SC2_COMBAT_LINK_VALIDATOR,(uint32_t)at,!explicit_index)) {
                    sc2_combat_mark_invalid(entry,name);
                }
                else if (*value) {
                    sc2CombatEffectLink_t *link=sc2_combat_find_link(&entry->value,SC2_COMBAT_LINK_VALIDATOR,(uint32_t)at);
                    if (link) link->flags&=(uint8_t)~SC2_COMBAT_LINK_TEMPLATE_FILTER;
                    if (strstr(value,"##id##TargetFilters")) {
                        entry->weapon_filter_slot_mask|=(uint8_t)(1u<<(uint32_t)at);
                        if (link) link->flags|=SC2_COMBAT_LINK_TEMPLATE_FILTER;
                    }
                } else entry->weapon_filter_slot_mask&=(uint8_t)~(1u<<(uint32_t)at);
            } else if (sc2_streqi(name,"Behavior") || sc2_streqi(name,"BehaviorLink")) {
                if (sc2_xml_attr(c,"value",entry->value.behavior_id,sizeof(entry->value.behavior_id))) entry->fields|=SC2_CE_BEHAVIOR;
            } else if (sc2_streqi(name,"WhichUnit")) {
                if (sc2_xml_attr(c,"Value",value,sizeof(value))) {
                    uint8_t scope=(!strcmp(value,"Caster") || !strcmp(value,"Source"))?SC2_COMBAT_SCOPE_SOURCE:
                        !strcmp(value,"Target")?SC2_COMBAT_SCOPE_TARGET:0;
                    if (!scope) sc2_combat_mark_invalid(entry,name);
                    else if (kind==SC2_COMBAT_ISSUE_ORDER) { entry->value.order_unit_scope=scope; entry->order_unit_present=true; }
                    else { entry->value.behavior_scope=scope; entry->fields|=SC2_CE_SCOPE; }
                }
            } else if (sc2_streqi(name,"ImpactUnit")) {
                if (!sc2_xml_attr(c,"Value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else if (kind==SC2_COMBAT_TRANSFER_BEHAVIOR) {
                    if (!strcmp(value,"Caster") || !strcmp(value,"Source")) entry->value.transfer_impact_scope=SC2_COMBAT_SCOPE_SOURCE;
                    else if (!strcmp(value,"Target")) entry->value.transfer_impact_scope=SC2_COMBAT_SCOPE_TARGET;
                    else sc2_combat_mark_invalid(entry,name);
                    entry->transfer_impact_present=true;
                } else if (!strcmp(value,"Caster")) { entry->value.behavior_scope=SC2_COMBAT_SCOPE_SOURCE; entry->fields|=SC2_CE_SCOPE; }
                else if (!strcmp(value,"Target")) { entry->value.behavior_scope=SC2_COMBAT_SCOPE_TARGET; entry->fields|=SC2_CE_SCOPE; }
                else sc2_combat_mark_invalid(entry,name);
            } else if (sc2_streqi(name,"LaunchUnit") && kind==SC2_COMBAT_TRANSFER_BEHAVIOR) {
                char effect_id[64];
                if (!sc2_xml_attr(c,"Value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else {
                    uint8_t scope=(!strcmp(value,"Source") || !strcmp(value,"Caster"))?SC2_COMBAT_SCOPE_SOURCE:
                        !strcmp(value,"Target")?SC2_COMBAT_SCOPE_TARGET:0;
                    if (!scope) sc2_combat_mark_invalid(entry,name);
                    else {
                        entry->value.transfer_launch_scope=scope;
                        entry->transfer_launch_present=true;
                        if (sc2_xml_attr(c,"Effect",effect_id,sizeof(effect_id)) &&
                            !sc2_combat_add_link(&entry->value,effect_id,SC2_COMBAT_LINK_TRANSFER_LAUNCH,0))
                            sc2_combat_mark_invalid(entry,name);
                    }
                }
            } else if (sc2_streqi(name,"Abil") && kind==SC2_COMBAT_ISSUE_ORDER) {
                if (!sc2_xml_attr(c,"value",entry->value.ability_id,sizeof(entry->value.ability_id))) sc2_combat_mark_invalid(entry,name);
                else entry->order_ability_present=true;
            } else if (sc2_streqi(name,"Target") && kind==SC2_COMBAT_ISSUE_ORDER) {
                char effect_id[64];
                if (!sc2_xml_attr(c,"Value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else if (!strcmp(value,"Unknown") && id[0]=='$') { /* class default leaves target unset */ }
                else {
                    entry->value.order_target_location=sc2_effect_location(value);
                    if (!entry->value.order_target_location) sc2_combat_mark_invalid(entry,name);
                    if (sc2_xml_attr(c,"Effect",effect_id,sizeof(effect_id))) {
                        if (!sc2_combat_add_link(&entry->value,effect_id,SC2_COMBAT_LINK_ORDER_EFFECT,0)) sc2_combat_mark_invalid(entry,name);
                        else entry->value.links[entry->value.link_count-1].flags=entry->value.order_target_location;
                    }
                    entry->order_target_present=true;
                }
            } else if (sc2_streqi(name,"OwningPlayer") && kind==SC2_COMBAT_DESTROY_PERSISTENT) {
                if (!sc2_xml_attr(c,"Value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else {
                    uint8_t scope=!strcmp(value,"Source") ? SC2_COMBAT_SCOPE_SOURCE : !strcmp(value,"Target") ? SC2_COMBAT_SCOPE_TARGET : 0;
                    if (!scope) sc2_combat_mark_invalid(entry,name);
                    else { entry->value.destroy_owner_scope=scope; entry->destroy_owner_present=true; }
                }
            } else if (sc2_streqi(name,"Effect") && kind==SC2_COMBAT_DESTROY_PERSISTENT) {
                if (!sc2_combat_xml_attr_text(c,"value",entry->value.destroy_effect,sizeof(entry->value.destroy_effect)) || !entry->value.destroy_effect[0]) sc2_combat_mark_invalid(entry,name);
                else entry->destroy_effect_present=true;
            } else if (sc2_streqi(name,"Count") && kind==SC2_COMBAT_DESTROY_PERSISTENT) {
                if (!sc2_xml_attr(c,"value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else { entry->value.destroy_count=(uint32_t)strtoul(value,NULL,10); entry->value.destroy_count_present=true; entry->destroy_count_present=true; }
            } else if (sc2_streqi(name,"SpawnEffect")) {
                if (!entry->spawn_effect_present) sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_SPAWN_EFFECT);
                entry->spawn_effect_present=true;
                if (sc2_xml_attr(c,"value",value,sizeof(value))) {
                    if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_SPAWN_EFFECT,0)) sc2_combat_mark_invalid(entry,name);
                }
            } else if (sc2_streqi(name,"SpawnUnit")) {
                if (sc2_xml_attr(c,"value",entry->value.spawn_unit,sizeof(entry->value.spawn_unit))) entry->spawn_unit_present=true;
            } else if (sc2_streqi(name,"SpawnRange")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.spawn_range=strtof(value,NULL); entry->spawn_range_present=true; }
            } else if (sc2_streqi(name,"SpawnCount")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.spawn_count=(uint32_t)strtoul(value,NULL,10); entry->spawn_count_present=true; }
            } else if (sc2_streqi(name,"RallyUnit") || sc2_streqi(name,"SelectUnit")) {
                if (!sc2_xml_attr(c,"Value",value,sizeof(value)) || strcmp(value,"Unknown")) sc2_combat_mark_invalid(entry,name);
            } else if (sc2_streqi(name,"CreateFlags")) {
                char flag[64];
                if (!sc2_xml_attr(c,"index",flag,sizeof(flag)) || !sc2_xml_attr(c,"value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else {
                    uint32_t bit=!strcmp(flag,"Birth") ? SC2_COMBAT_CREATE_BIRTH :
                        !strcmp(flag,"DropOff") ? SC2_COMBAT_CREATE_DROPOFF :
                        !strcmp(flag,"OffsetByRadius") ? SC2_COMBAT_CREATE_OFFSET_BY_RADIUS :
                        !strcmp(flag,"Placement") ? SC2_COMBAT_CREATE_PLACEMENT :
                        !strcmp(flag,"ProvideFood") ? SC2_COMBAT_CREATE_PROVIDE_FOOD :
                        !strcmp(flag,"TechComplete") ? SC2_COMBAT_CREATE_TECH_COMPLETE :
                        !strcmp(flag,"UseFood") ? SC2_COMBAT_CREATE_USE_FOOD :
                        !strcmp(flag,"NormalizeSpawnOffset") ? SC2_COMBAT_CREATE_NORMALIZE_SPAWN_OFFSET :
                        !strcmp(flag,"SetFacing") ? SC2_COMBAT_CREATE_SET_FACING : 0;
                    if (!bit) sc2_combat_mark_invalid(entry,name);
                    else { entry->create_flags_mask|=bit; if (atoi(value)) entry->value.create_flags|=bit; else entry->value.create_flags&=~bit; }
                }
            } else if (sc2_streqi(name,"ModifyFlags")) {
                char flag[64];
                if (!sc2_xml_attr(c,"index",flag,sizeof(flag)) || !sc2_xml_attr(c,"value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else {
                    uint8_t bit=!strcmp(flag,"Hide") ? SC2_COMBAT_MODIFY_HIDE : !strcmp(flag,"NullifyMissile") ? SC2_COMBAT_MODIFY_NULLIFY_MISSILE : 0;
                    if (!bit) sc2_combat_mark_invalid(entry,name);
                    else {
                        entry->modify_flags_mask|=bit;
                        if (atoi(value)) entry->value.modify_flags|=bit;
                        else entry->value.modify_flags&=~bit;
                        entry->modify_fields|=SC2_CX_MODIFY_FLAGS;
                    }
                }
            } else if (sc2_streqi(name,"Marker")) {
                entry->marker_present=true; entry->modify_fields|=SC2_CX_MARKER;
                if (sc2_xml_attr(c,"Link",entry->value.marker_link,sizeof(entry->value.marker_link))) { }
                for (xmlNode *m=c->children;m;m=m->next) if (sc2_streqi((cstring_t)m->name,"MatchFlags")) {
                    char flag[64];
                    if (!sc2_xml_attr(m,"index",flag,sizeof(flag)) || !sc2_xml_attr(m,"value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                    else if (!strcmp(flag,"Link")) {
                        if (atoi(value)) entry->value.marker_match_flags|=SC2_COMBAT_MARKER_MATCH_LINK;
                        else entry->value.marker_match_flags&=~SC2_COMBAT_MARKER_MATCH_LINK;
                    } else if (!strcmp(flag,"Id")) {
                        if (atoi(value)) entry->value.marker_match_flags|=SC2_COMBAT_MARKER_MATCH_ID;
                        else entry->value.marker_match_flags&=~SC2_COMBAT_MARKER_MATCH_ID;
                    } else sc2_combat_mark_invalid(entry,name);
                }
            } else if (sc2_streqi(name,"VitalArray")) {
                entry->vital_present=true; entry->modify_fields|=SC2_CX_VITAL;
                if (!sc2_xml_attr(c,"index",entry->value.vital,sizeof(entry->value.vital))) sc2_combat_mark_invalid(entry,name);
                for (xmlNode *v=c->children;v;v=v->next) if (sc2_streqi((cstring_t)v->name,"Change")) {
                    if (!sc2_xml_attr(v,"value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                    else { entry->value.vital_change=strtof(value,NULL); entry->value.vital_change_present=true; }
                }
            } else if (sc2_streqi(name,"CaseArray")) {
                char validator[64],effect_id[64];
                if (!(local_fields&SC2_CE_SWITCH)) cases=sc2_combat_next_link_index(&entry->value,SC2_COMBAT_LINK_SWITCH_CASE);
                local_fields|=SC2_CE_SWITCH;
                char index_text[16]; bool explicit_index=sc2_xml_attr(c,"index",index_text,sizeof(index_text));
                int at=sc2_effect_index(c,&cases,SC2_DAMAGE_EFFECTS);
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                if (removed) effect_id[0]=0;
                else if (!sc2_combat_xml_attr_text(c,"Effect",effect_id,sizeof(effect_id))) { sc2_combat_mark_invalid(entry,name); continue; }
                if ((!removed || explicit_index) && sc2_combat_array_link(&entry->value,effect_id,SC2_COMBAT_LINK_SWITCH_CASE,(uint32_t)at,!explicit_index)) {
                    if (removed) { entry->fields|=SC2_CE_SWITCH; continue; }
                    {
                        sc2CombatEffectLink_t *link=sc2_combat_find_link(&entry->value,SC2_COMBAT_LINK_SWITCH_CASE,(uint32_t)at);
                        if (!link) sc2_combat_mark_invalid(entry,name);
                        else {
                            link->flags&=(uint8_t)(SC2_COMBAT_LINK_ARRAY_APPEND|SC2_COMBAT_LINK_ARRAY_REMOVED);
                            if (sc2_xml_attr(c,"Validator",validator,sizeof(validator))) snprintf(link->validator,sizeof(link->validator),"%s",validator);
                            if (sc2_xml_attr(c,"FallThrough",value,sizeof(value)) && atoi(value)) link->flags|=1;
                        }
                        entry->fields|=SC2_CE_SWITCH;
                    }
                } else sc2_combat_mark_invalid(entry,name);
            } else if (sc2_streqi(name,"CaseDefault")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_SWITCH_DEFAULT); if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_SWITCH_DEFAULT,0)) sc2_combat_mark_invalid(entry,name); entry->fields|=SC2_CE_SWITCH; }
            } else if (sc2_streqi(name,"AreaArray") && kind==SC2_COMBAT_ENUM_AREA) {
                if (!(local_fields&SC2_CE_AREA)) areas=sc2_combat_next_link_index(&entry->value,SC2_COMBAT_LINK_AREA);
                local_fields|=SC2_CE_AREA;
                char index_text[16]; bool explicit_index=sc2_xml_attr(c,"index",index_text,sizeof(index_text));
                int at=sc2_effect_index(c,&areas,SC2_DAMAGE_EFFECTS);
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                char effect_id[64];
                bool effect_present=!removed && sc2_combat_xml_attr_text(c,"Effect",effect_id,sizeof(effect_id));
                if (removed) effect_id[0]=0;
                if (removed && !explicit_index) { sc2_combat_mark_invalid(entry,name); continue; }
                sc2CombatEffectLink_t *link=NULL;
                if (removed) {
                    if (!sc2_combat_array_link(&entry->value,effect_id,SC2_COMBAT_LINK_AREA,(uint32_t)at,false)) { sc2_combat_mark_invalid(entry,name); continue; }
                } else if (explicit_index) {
                    link=sc2_combat_add_array_patch(&entry->value,SC2_COMBAT_LINK_AREA,(uint32_t)at);
                    if (!link) { sc2_combat_mark_invalid(entry,name); continue; }
                    if (effect_present) {
                        if (!*effect_id) { sc2_combat_mark_invalid(entry,name); continue; }
                        snprintf(link->id,sizeof(link->id),"%s",effect_id);
                    }
                } else {
                    if (!effect_present || !*effect_id || !sc2_combat_array_link(&entry->value,effect_id,SC2_COMBAT_LINK_AREA,(uint32_t)at,true)) { sc2_combat_mark_invalid(entry,name); continue; }
                    link=sc2_combat_find_link(&entry->value,SC2_COMBAT_LINK_AREA,(uint32_t)at);
                }
                if (removed) { entry->fields|=SC2_CE_AREA; continue; }
                if (!link) { sc2_combat_mark_invalid(entry,name); continue; }
                uint8_t authored_properties=0;
                if (sc2_xml_attr(c,"Radius",value,sizeof(value))) { link->radius=strtof(value,NULL); authored_properties|=SC2_COMBAT_AREA_RADIUS_PRESENT; }
                if (sc2_xml_attr(c,"Arc",value,sizeof(value))) { link->arc=strtof(value,NULL); authored_properties|=SC2_COMBAT_AREA_ARC_PRESENT; }
                if (sc2_xml_attr(c,"MaxCount",value,sizeof(value))) { link->max_count=(uint32_t)strtoul(value,NULL,10); authored_properties|=SC2_COMBAT_AREA_MAX_COUNT_PRESENT; }
                link->property_mask|=authored_properties;
                if ((!effect_present && !authored_properties) || (!explicit_index && !(authored_properties&SC2_COMBAT_AREA_RADIUS_PRESENT))) sc2_combat_mark_invalid(entry,name);
                entry->fields|=SC2_CE_AREA;
            } else if (sc2_streqi(name,"PeriodicPeriod") || sc2_streqi(name,"PeriodicPeriodArray")) {
                int at=sc2_streqi(name,"PeriodicPeriod") ? 0 : sc2_effect_index(c,&periods,SC2_COMBAT_PERIODS);
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                if (sc2_xml_attr(c,"value",value,sizeof(value))) {
                    entry->value.periods[at]=strtof(value,NULL); entry->fields|=SC2_CE_PERIOD;
                    entry->periods_mask|=1u<<at;
                    if (entry->value.periods_count<=at) entry->value.periods_count=(uint8_t)(at+1);
                }
            } else if (sc2_streqi(name,"ExpireDelay")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.expire_delay=strtof(value,NULL); entry->fields|=SC2_CE_EXPIRE_DELAY; }
            } else if (sc2_streqi(name,"Duration")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.duration=strtof(value,NULL); entry->fields|=SC2_CE_DURATION; }
            } else if (sc2_streqi(name,"InitialDelay")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.initial_delay=strtof(value,NULL); entry->fields|=SC2_CE_INITIAL_DELAY; }
            } else if (sc2_streqi(name,"InitialOffset")) {
                if (!sc2_xml_attr(c,"value",value,sizeof(value)) || !sc2_combat_vector3(value,entry->value.initial_offset)) sc2_combat_mark_invalid(entry,name);
                else entry->fields|=SC2_CE_INITIAL_OFFSET;
            } else if (sc2_streqi(name,"PeriodicOffsetArray")) {
                int at=sc2_effect_index(c,&offsets,SC2_COMBAT_PERIODS);
                if (at<0 || !sc2_xml_attr(c,"value",value,sizeof(value)) || !sc2_combat_vector3(value,entry->value.periodic_offsets[at])) sc2_combat_mark_invalid(entry,name);
                else { entry->offsets_mask|=1u<<at; entry->fields|=SC2_CE_PERIODIC_OFFSET; }
            } else if (sc2_streqi(name,"SearchFilters")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) {
                    sc2DamageEffect_t filter={0};
                    if (!sc2_damage_filter(value,&filter)) sc2_combat_mark_invalid(entry,name);
                    else { entry->value.search_required=filter.required; entry->value.search_excluded=filter.excluded; entry->fields|=SC2_CE_SEARCH_FILTER; }
                }
            } else if (sc2_streqi(name,"SearchFlags") && kind==SC2_COMBAT_ENUM_AREA) {
                char flag[64];
                if (sc2_xml_attr(c,"index",flag,sizeof(flag)) && sc2_xml_attr(c,"value",value,sizeof(value)) && atoi(value)) {
                    if (!strcmp(flag,"ExtendByUnitRadius")) entry->value.search_flags|=SC2_COMBAT_SEARCH_EXTEND_BY_UNIT_RADIUS;
                    else if (!strcmp(flag,"OffsetByUnitRadius")) entry->value.search_flags|=SC2_COMBAT_SEARCH_OFFSET_BY_UNIT_RADIUS;
                    else if (!strcmp(flag,"CallForHelp")) entry->value.search_flags|=SC2_COMBAT_SEARCH_CALL_FOR_HELP;
                    else if (!strcmp(flag,"OffsetAreaByAngle")) entry->value.search_flags|=SC2_COMBAT_SEARCH_OFFSET_AREA_BY_ANGLE;
                    else sc2_combat_mark_invalid(entry,name);
                    entry->fields|=SC2_CE_SEARCH_FLAGS;
                }
            } else if (sc2_streqi(name,"MaxCount")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.max_count=(uint32_t)strtoul(value,NULL,10); entry->fields|=SC2_CE_MAX_COUNT; }
            } else if (sc2_streqi(name,"MinCountError")) {
                if (!sc2_xml_attr(c,"value",value,sizeof(value)) || strcmp(value,"CantFindEnoughTargets")) sc2_combat_mark_invalid(entry,name);
                else { entry->value.min_count_error=1; entry->fields|=SC2_CE_MIN_COUNT_ERROR; }
            } else if (sc2_streqi(name,"LaunchLocation") || sc2_streqi(name,"ImpactLocation")) {
                bool launch=sc2_streqi(name,"LaunchLocation");
                if (!sc2_xml_attr(c,"Value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else {
                    uint8_t location=sc2_effect_location(value);
                    if (!location) sc2_combat_mark_invalid(entry,name);
                    else { if (launch) entry->value.launch_location=location; else entry->value.impact_location=location; entry->fields|=SC2_CE_LOCATIONS; }
                }
            } else if (sc2_streqi(name,"AmmoEffect")) {
                if (!sc2_xml_attr(c,"value",value,sizeof(value)) || !sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_AMMO_EFFECT,0)) sc2_combat_mark_invalid(entry,name);
                else entry->fields|=SC2_CE_AMMO_EFFECT;
            } else if (sc2_streqi(name,"TargetLocation")) {
                char effect_id[64];
                if (!sc2_xml_attr(c,"Value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else {
                    uint8_t location=sc2_effect_location(value);
                    if (!location) sc2_combat_mark_invalid(entry,name);
                    else {
                        entry->value.target_location=location;
                        if (sc2_xml_attr(c,"Effect",effect_id,sizeof(effect_id))) {
                            if (!sc2_combat_add_link(&entry->value,effect_id,SC2_COMBAT_LINK_TARGET_LOCATION,0)) sc2_combat_mark_invalid(entry,name);
                            else entry->value.links[entry->value.link_count-1].flags=location;
                        }
                        entry->fields|=SC2_CE_TARGET_LOCATION;
                    }
                }
            } else if (sc2_streqi(name,"ExcludeArray") && kind==SC2_COMBAT_ENUM_AREA) {
                char what[64];
                if (sc2_xml_attr(c,"Value",what,sizeof(what))) {
                    if (!strcmp(what,"Target")) entry->value.search_flags|=8;
                    else if (!strcmp(what,"Outer")) entry->value.search_flags|=16;
                    else sc2_combat_mark_invalid(entry,name);
                    entry->fields|=SC2_CE_SEARCH_FLAGS;
                }
            } else if (sc2_streqi(name,"PeriodCount")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.period_count=(uint32_t)MAX(0,atoi(value)); entry->fields|=SC2_CE_PERIOD_COUNT; }
            } else if (sc2_streqi(name,"Flags")) {
                char flag[64];
                if (sc2_xml_attr(c,"index",flag,sizeof(flag)) && !strcmp(flag,"Channeled") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                    entry->value.channeled=atoi(value)!=0; entry->fields|=SC2_CE_CHANNELED;
                } else if (sc2_xml_attr(c,"index",flag,sizeof(flag)) && !strcmp(flag,"PersistUntilDestroyed") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                    entry->value.persist_until_destroyed=atoi(value)!=0; entry->persist_until_destroyed_present=true;
                } else if (sc2_xml_attr(c,"index",flag,sizeof(flag)) && !strcmp(flag,"EffectFailure") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                    entry->value.effect_failure=atoi(value)!=0; entry->effect_failure_present=true;
                } else if (sc2_xml_attr(c,"index",flag,sizeof(flag)) && !strcmp(flag,"ValidateWeapon") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                    entry->value.validate_weapon=atoi(value)!=0; entry->validate_weapon_present=true;
                }
            } else if (sc2_streqi(name,"WhichLocation")) {
                if (!sc2_xml_attr(c,"Value",value,sizeof(value)) || !(entry->value.which_location=sc2_effect_location(value))) sc2_combat_mark_invalid(entry,name);
                else {
                    entry->fields|=SC2_CE_WHICH_LOCATION;
                    if (kind==SC2_COMBAT_DESTROY_PERSISTENT) {
                        entry->value.destroy_location=entry->value.which_location;
                        entry->destroy_location_present=true;
                    }
                }
            } else if (sc2_streqi(name,"TimeScaleSource")) {
                if (!sc2_xml_attr(c,"Value",value,sizeof(value))) sc2_combat_mark_invalid(entry,name);
                else if (!strcmp(value,"Global")) { entry->value.time_scale_source=SC2_COMBAT_TIME_SCALE_GLOBAL; entry->fields|=SC2_CE_TIME_SCALE; }
                else if (!strcmp(value,"Caster")) { entry->value.time_scale_source=SC2_COMBAT_TIME_SCALE_CASTER; entry->fields|=SC2_CE_TIME_SCALE; }
                else if (!strcmp(value,"Target")) { entry->value.time_scale_source=SC2_COMBAT_SCOPE_TARGET; entry->fields|=SC2_CE_TIME_SCALE; }
                else sc2_combat_mark_invalid(entry,name);
            } else if (sc2_streqi(name,"PeriodicValidator")) {
                if (!sc2_xml_attr(c,"value",entry->value.periodic_validator,sizeof(entry->value.periodic_validator))) sc2_combat_mark_invalid(entry,name);
                else entry->fields|=SC2_CE_PERIODIC_VALIDATOR;
            } else if (sc2_streqi(name,"Speed")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.speed=strtof(value,NULL); entry->fields|=SC2_CE_SPEED; }
            } else if (sc2_streqi(name,"FlightTime")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) entry->value.flight_time=strtof(value,NULL);
            } else if (sc2_streqi(name,"AmmoUnit")) {
                if (sc2_xml_attr(c,"value",entry->value.ammo_unit,sizeof(entry->value.ammo_unit))) entry->fields|=SC2_CE_AMMO;
            } else if (sc2_streqi(name,"Movers")) {
                char removed[8],range[64],index_text[16];
                int at;
                if (sc2_xml_attr(c,"index",index_text,sizeof(index_text))) {
                    at=atoi(index_text);
                    if (at>=0 && (uint32_t)at<SC2_COMBAT_MOVERS && movers<=(uint32_t)at) movers=(uint32_t)at+1;
                } else at=(int)movers++;
                if (at<0) { sc2_combat_mark_invalid(entry,name); continue; }
                uint32_t bit=1u<<(uint32_t)at;
                entry->mover_present_mask|=bit; entry->mover_removed_mask&=~bit;
                if (sc2_xml_attr(c,"removed",removed,sizeof(removed)) && atoi(removed)) {
                    entry->mover_removed_mask|=bit; memset(&entry->value.movers[at],0,sizeof(entry->value.movers[at]));
                    entry->fields|=SC2_CE_MOVER; continue;
                }
                sc2CombatMoverChoice_t *choice=&entry->value.movers[at];
                if (!sc2_xml_attr(c,"Link",choice->link,sizeof(choice->link)) || !*choice->link) { sc2_combat_mark_invalid(entry,name); continue; }
                if (sc2_xml_attr(c,"IfRangeLTE",range,sizeof(range))) {
                    choice->if_range_lte=strtof(range,NULL);
                    if (!isfinite(choice->if_range_lte) || choice->if_range_lte<0) sc2_combat_mark_invalid(entry,name);
                    choice->if_range_lte_present=true;
                }
                if ((uint32_t)at+1>entry->value.mover_count) entry->value.mover_count=(uint8_t)(at+1);
                snprintf(entry->value.mover,sizeof(entry->value.mover),"%s",choice->link);
                entry->fields|=SC2_CE_MOVER;
            }
        }
        uint32_t period_at=0;
        for (uint32_t i=0;i<entry->value.link_count;i++) if (entry->value.links[i].role==SC2_COMBAT_LINK_PERIODIC) {
            if (period_at<SC2_DAMAGE_EFFECTS) entry->value.links[i].time=entry->value.periods[period_at];
            period_at++;
        }
    }
}
static void sc2_parse_combat_catalog_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    sc2_parse_runtime_effect_doc(catalog,doc);
    xmlNode *root=xmlDocGetRootElement(doc);
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        cstring_t tag=(cstring_t)node->name;
        char id[64],value[256];
        bool damage=sc2_streqi(tag,"CEffectDamage"),set=sc2_streqi(tag,"CEffectSet");
        if (!damage && !set && !sc2_contains_i(tag,"CValidator")) continue;
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
            if (!sc2_xml_attr(node,"default",value,sizeof(value)) || !atoi(value)) continue;
            snprintf(id,sizeof(id),"$%s",tag);
        }
        if (!damage && !set) {
            sc2CatalogValidator_t *v=NULL;
            FOR_LOOP(i,catalog->validators_count) if (!strcmp(catalog->validators[i].id,id)) { v=&catalog->validators[i]; break; }
            if (!v) {
                if (catalog->validators_count==SC2_ARRAY_LEN(catalog->validators)) { fprintf(stderr,"SC2 validator catalog full: %s\n",id); continue; }
                v=&catalog->validators[catalog->validators_count++];
                snprintf(v->id,sizeof(v->id),"%s",id);
            }
            snprintf(v->class_name,sizeof(v->class_name),"%s",tag);
            v->supported=sc2_streqi(tag,"CValidatorUnitCompareField") || sc2_streqi(tag,"CValidatorUnitFilters") || sc2_streqi(tag,"CValidatorUnitType") ||
                sc2_streqi(tag,"CValidatorUnitCompareBehaviorCount") || sc2_streqi(tag,"CValidatorPlayerRequirement") ||
                sc2_streqi(tag,"CValidatorUnitCompareMarkerCount") || sc2_streqi(tag,"CValidatorLocationCompareRange") ||
                sc2_streqi(tag,"CValidatorLocationCompareCliffLevel") || sc2_streqi(tag,"CValidatorUnitCompareVital") ||
                sc2_streqi(tag,"CValidatorCombine") || sc2_streqi(tag,"CValidatorUnitMissileNullified") ||
                sc2_streqi(tag,"CValidatorUnitBehaviorState") || sc2_streqi(tag,"CValidatorUnitInWeaponRange") ||
                sc2_streqi(tag,"CValidatorLocation");
            v->filter_validator=sc2_streqi(tag,"CValidatorUnitFilters");
            sc2_xml_attr(node,"parent",v->parent,sizeof(v->parent));
            if (sc2_streqi(tag,"CValidatorUnitBehaviorState") &&
                sc2_xml_attr(node,"Enabled",value,sizeof(value))) {
                v->find=atoi(value)!=0; v->find_present=true; v->fields|=SC2_VF_FIND;
            }
            for (xmlNode *c=node->children;c;c=c->next) {
                if (sc2_streqi((cstring_t)c->name,"WhichUnit")) {
                    if (sc2_xml_attr(c,"Value",v->which,sizeof(v->which))) v->fields|=SC2_VF_WHICH;
                    if (sc2_xml_attr(c,"Effect",v->reference,sizeof(v->reference))) v->fields|=SC2_VF_REFERENCE;
                }
                else if (sc2_streqi((cstring_t)c->name,"OtherUnit") &&
                         sc2_xml_attr(c,"Value",v->other_which,sizeof(v->other_which))) v->fields|=SC2_VF_OTHER_UNIT;
                else if (sc2_streqi((cstring_t)c->name,"Field") && sc2_xml_attr(c,"value",v->field,sizeof(v->field))) v->fields|=SC2_VF_FIELD;
                else if (sc2_streqi((cstring_t)c->name,"Compare") && sc2_xml_attr(c,"value",v->compare,sizeof(v->compare))) v->fields|=SC2_VF_COMPARE;
                else if (sc2_streqi(tag,"CValidatorLocationCompareRange") && sc2_streqi((cstring_t)c->name,"Value")) {
                    bool effect_reference=sc2_xml_attr(c,"Effect",v->other_effect,sizeof(v->other_effect));
                    bool has_value=sc2_xml_attr(c,"Value",value,sizeof(value));
                    if (effect_reference) v->fields|=SC2_VF_OTHER_EFFECT;
                    if (has_value && sc2_effect_location(value)) {
                        snprintf(v->other_location,sizeof(v->other_location),"%s",value); v->fields|=SC2_VF_OTHER_LOCATION;
                    } else if (has_value) {
                        v->value=strtof(value,NULL); v->fields|=SC2_VF_VALUE;
                    }
                }
                else if (sc2_streqi((cstring_t)c->name,"Value") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                    if (sc2_streqi(tag,"CValidatorUnitType")) { snprintf(v->unit_type,sizeof(v->unit_type),"%s",value); v->fields|=SC2_VF_UNIT_TYPE; }
                    else if (sc2_streqi(tag,"CValidatorPlayerRequirement")) { snprintf(v->reference,sizeof(v->reference),"%s",value); v->fields|=SC2_VF_REFERENCE; }
                    else { v->value=strtof(value,NULL); v->fields|=SC2_VF_VALUE; }
                }
                else if ((sc2_streqi((cstring_t)c->name,"SearchFilters") || sc2_streqi((cstring_t)c->name,"Filters")) && sc2_xml_attr(c,"value",v->filters,sizeof(v->filters))) v->fields|=SC2_VF_FILTERS;
                else if (sc2_streqi((cstring_t)c->name,"Behavior") && sc2_xml_attr(c,"value",v->reference,sizeof(v->reference))) v->fields|=SC2_VF_REFERENCE;
                else if (sc2_streqi((cstring_t)c->name,"BehaviorState") && sc2_xml_attr(c,"value",v->reference,sizeof(v->reference))) v->fields|=SC2_VF_REFERENCE;
                else if (sc2_streqi((cstring_t)c->name,"Marker") && sc2_xml_attr(c,"value",v->reference,sizeof(v->reference))) v->fields|=SC2_VF_REFERENCE;
                else if (sc2_streqi((cstring_t)c->name,"Range") && sc2_xml_attr(c,"value",value,sizeof(value))) { v->value=strtof(value,NULL); v->fields|=SC2_VF_VALUE; }
                else if (sc2_streqi((cstring_t)c->name,"Vital")) {
                    if (sc2_xml_attr(c,"Value",v->field,sizeof(v->field)) || sc2_xml_attr(c,"value",v->field,sizeof(v->field)) || sc2_xml_attr(c,"index",v->field,sizeof(v->field))) v->fields|=SC2_VF_FIELD;
                }
                else if (sc2_streqi((cstring_t)c->name,"WhichLocation") && sc2_xml_attr(c,"Value",v->location,sizeof(v->location))) v->fields|=SC2_VF_LOCATION;
                else if (sc2_streqi((cstring_t)c->name,"OtherLocation")) {
                    if (sc2_xml_attr(c,"Value",v->other_location,sizeof(v->other_location))) v->fields|=SC2_VF_OTHER_LOCATION;
                    if (sc2_xml_attr(c,"Effect",v->other_effect,sizeof(v->other_effect))) v->fields|=SC2_VF_OTHER_EFFECT;
                }
                else if (sc2_streqi((cstring_t)c->name,"Find") && sc2_xml_attr(c,"value",value,sizeof(value))) { v->find=atoi(value)!=0; v->find_present=true; v->fields|=SC2_VF_FIND; }
                else if (sc2_streqi(tag,"CValidatorUnitBehaviorState") && sc2_streqi((cstring_t)c->name,"Enabled") &&
                         sc2_xml_attr(c,"value",value,sizeof(value))) { v->find=atoi(value)!=0; v->find_present=true; v->fields|=SC2_VF_FIND; }
                else if (sc2_streqi((cstring_t)c->name,"Type")) {
                    if (sc2_streqi(tag,"CValidatorUnitType") && sc2_xml_attr(c,"value",v->type,sizeof(v->type))) v->fields|=SC2_VF_COMPARE;
                    else if (sc2_streqi(tag,"CValidatorUnitCompareVital") && sc2_xml_attr(c,"value",v->type,sizeof(v->type))) v->fields|=SC2_VF_TYPE;
                    else if (sc2_xml_attr(c,"value",v->compare,sizeof(v->compare))) v->fields|=SC2_VF_COMPARE;
                }
                else if (sc2_streqi((cstring_t)c->name,"Negate") && sc2_xml_attr(c,"value",value,sizeof(value))) { v->negate=atoi(value)!=0; v->fields|=SC2_VF_NEGATE; }
                else if (sc2_streqi((cstring_t)c->name,"CombineArray")) {
                    if (sc2_xml_attr(c,"value",value,sizeof(value)) && v->child_count<SC2_DAMAGE_EFFECTS)
                        { snprintf(v->children[v->child_count++],64,"%s",value); v->fields|=SC2_VF_CHILDREN; }
                    else v->supported=false;
                }
            }
            continue;
        }
        sc2CatalogDamage_t *e=NULL;
        FOR_LOOP(i,catalog->damage_count) if (!strcmp(catalog->damage[i].id,id)) { e=&catalog->damage[i]; break; }
        if (!e) {
            if (catalog->damage_count==SC2_ARRAY_LEN(catalog->damage)) { fprintf(stderr,"SC2 effect catalog full: %s\n",id); continue; }
            e=&catalog->damage[catalog->damage_count++];
            snprintf(e->id,sizeof(e->id),"%s",id);
        }
        e->kind=set ? SC2_EFFECT_SET : SC2_EFFECT_DAMAGE;
        sc2_xml_attr(node,"parent",e->parent,sizeof(e->parent));
        uint32_t area=sc2_mask_next_index(e->area_mask),child=sc2_mask_next_index(e->child_mask),validator=sc2_mask_next_index(e->validator_mask);
        for (xmlNode *c=node->children;c;c=c->next) {
            cstring_t name=(cstring_t)c->name;
            bool removed=sc2_xml_attr(c,"removed",value,sizeof(value)) && atoi(value);
            if (sc2_streqi(name,"Amount") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                e->damage.amount=strtof(value,NULL); e->fields|=SC2_EF_AMOUNT;
            } else if (sc2_streqi(name,"ArmorReduction") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                char *end=NULL;
                float reduction=strtof(value,&end);
                if (end==value || *end || !isfinite(reduction) || reduction<0) e->invalid=true;
                else { e->damage.armor_reduction=reduction; e->damage.armor_reduction_present=true; e->fields|=SC2_EF_ARMOR_REDUCTION; }
            } else if (sc2_streqi(name,"AttributeBonus")) {
                char attribute[64];
                int bit=sc2_xml_attr(c,"index",attribute,sizeof(attribute)) ? sc2_catalog_target_bit(attribute) : -1;
                if (bit<7 || bit>=17) { e->invalid=true; continue; }
                uint16_t slot=(uint16_t)(1u<<(bit-7));
                if (removed) {
                    e->attribute_bonus_removed_mask|=slot;
                    e->attribute_bonus_mask&=(uint16_t)~slot;
                    e->damage.attribute_bonus[bit-7]=0;
                } else {
                    char *end=NULL;
                    float bonus=sc2_xml_attr(c,"value",value,sizeof(value)) ? strtof(value,&end) : NAN;
                    if (end==value || *end || !isfinite(bonus)) { e->invalid=true; continue; }
                    e->attribute_bonus_removed_mask&=(uint16_t)~slot;
                    e->attribute_bonus_mask|=slot;
                    e->damage.attribute_bonus[bit-7]=bonus;
                }
            } else if (sc2_streqi(name,"SearchFilters") && sc2_xml_attr(c,"value",e->filters,sizeof(e->filters))) e->fields|=SC2_EF_FILTER;
            else if (sc2_streqi(name,"SearchFlags") && sc2_xml_attr(c,"index",value,sizeof(value)) && !strcmp(value,"OffsetByUnitRadius")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { e->damage.offset_by_radius=atoi(value)!=0; e->fields|=SC2_EF_OFFSET; }
            } else if (sc2_streqi(name,"Flags") && sc2_xml_attr(c,"index",value,sizeof(value))) {
                char flag[64]; snprintf(flag,sizeof(flag),"%s",value);
                if (!sc2_xml_attr(c,"value",value,sizeof(value))) continue;
                if (!strcmp(flag,"Kill")) { e->damage.kill=atoi(value)!=0; e->fields|=SC2_EF_KILL; }
                else if (!strcmp(flag,"NoKillCredit")) { e->damage.no_kill_credit=atoi(value)!=0; e->fields|=SC2_EF_NO_KILL_CREDIT; }
            } else if (sc2_streqi(name,"ExcludeArray") && sc2_xml_attr(c,"Value",value,sizeof(value))) {
                if (!strcmp(value,"Target")) { e->damage.exclude_target=!removed; e->fields|=SC2_EF_EXCLUDE; }
                else if (!strcmp(value,"Outer")) { e->damage.exclude_outer=!removed; e->fields|=SC2_EF_EXCLUDE_OUTER; }
                else e->invalid=true;
            } else if (sc2_streqi(name,"AreaArray")) {
                int at=sc2_effect_index(c,&area,SC2_DAMAGE_AREAS);
                if (at<0) { e->invalid=true; continue; }
                e->area_mask|=1u<<at;
                sc2DamageArea_t *a=&e->damage.areas[at];
                if (removed) { e->area_fields[at]=4; continue; }
                e->area_fields[at]&=~4u;
                if (sc2_xml_attr(c,"Radius",value,sizeof(value))) { a->radius=strtof(value,NULL); e->area_fields[at]|=1; }
                if (sc2_xml_attr(c,"Fraction",value,sizeof(value))) { a->fraction=strtof(value,NULL); e->area_fields[at]|=2; }
            } else if (sc2_streqi(name,"EffectArray") || sc2_streqi(name,"ValidatorArray")) {
                bool val=sc2_streqi(name,"ValidatorArray");
                int at=sc2_effect_index(c,val ? &validator : &child,val ? SC2_DAMAGE_VALIDATORS : SC2_DAMAGE_EFFECTS);
                if (at<0) { e->invalid=true; continue; }
                char *link=val ? e->validators[at] : e->children[at];
                if (val) e->validator_mask|=1u<<at; else e->child_mask|=1u<<at;
                if (removed) *link=0; else sc2_xml_attr(c,"value",link,64);
            }
        }
    }
}
static sc2CatalogDamage_t const *sc2_find_effect(cstring_t id) {
    FOR_LOOP(i,sc2_persistent_catalog->damage_count) if (!strcmp(sc2_persistent_catalog->damage[i].id,id)) return &sc2_persistent_catalog->damage[i];
    return NULL;
}
static bool sc2_resolve_effect(cstring_t id, sc2CatalogDamage_t *out, uint32_t depth) {
    sc2CatalogDamage_t const *e=sc2_find_effect(id);
    if (!e || e->invalid || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    if (*e->parent && !sc2_resolve_effect(e->parent,out,depth+1)) return false;
    out->kind=e->kind;
    if (e->fields&SC2_EF_AMOUNT) out->damage.amount=e->damage.amount;
    if (e->fields&SC2_EF_ARMOR_REDUCTION) {
        out->damage.armor_reduction=e->damage.armor_reduction;
        out->damage.armor_reduction_present=true;
    }
    if (e->fields&SC2_EF_FILTER) snprintf(out->filters,sizeof(out->filters),"%s",e->filters);
    if (e->fields&SC2_EF_OFFSET) out->damage.offset_by_radius=e->damage.offset_by_radius;
    if (e->fields&SC2_EF_EXCLUDE) out->damage.exclude_target=e->damage.exclude_target;
    if (e->fields&SC2_EF_EXCLUDE_OUTER) out->damage.exclude_outer=e->damage.exclude_outer;
    if (e->fields&SC2_EF_KILL) out->damage.kill=e->damage.kill;
    if (e->fields&SC2_EF_NO_KILL_CREDIT) out->damage.no_kill_credit=e->damage.no_kill_credit;
    FOR_LOOP(i,SC2_DAMAGE_ATTRIBUTE_COUNT) {
        uint16_t const slot=(uint16_t)(1u<<i);
        if (e->attribute_bonus_removed_mask&slot) {
            out->damage.attribute_bonus_mask&=(uint16_t)~slot;
            out->damage.attribute_bonus[i]=0;
        } else if (e->attribute_bonus_mask&slot) {
            out->damage.attribute_bonus_mask|=slot;
            out->damage.attribute_bonus[i]=e->damage.attribute_bonus[i];
        }
    }
    FOR_LOOP(i,SC2_DAMAGE_AREAS) if (e->area_mask&(1u<<i)) {
        if (!(out->area_mask&(1u<<i))) out->damage.areas[i]=(sc2DamageArea_t){.fraction=1};
        if (e->area_fields[i]&4) out->damage.areas[i].radius=-1;
        else {
            if (e->area_fields[i]&1) out->damage.areas[i].radius=e->damage.areas[i].radius;
            if (e->area_fields[i]&2) out->damage.areas[i].fraction=e->damage.areas[i].fraction;
        }
    }
    FOR_LOOP(i,SC2_DAMAGE_EFFECTS) if (e->child_mask&(1u<<i)) snprintf(out->children[i],64,"%s",e->children[i]);
    FOR_LOOP(i,SC2_DAMAGE_VALIDATORS) if (e->validator_mask&(1u<<i)) snprintf(out->validators[i],64,"%s",e->validators[i]);
    out->area_mask|=e->area_mask;
    out->damage.catalog_resolved=true;
    return true;
}
static bool sc2_damage_filter(cstring_t text, sc2DamageEffect_t *damage) {
    char copy[256]; snprintf(copy,sizeof(copy),"%s",text);
    char *excluded=strchr(copy,';');
    if (excluded) *excluded++=0;
    for (int part=0;part<2;part++) {
        if (part && !excluded) continue;
        char *save=NULL;
        for (char *word=strtok_r(part ? excluded : copy,",",&save);word;word=strtok_r(NULL,",",&save)) {
            if (!strcmp(word,"-")) continue;
            int bit=sc2_catalog_target_bit(word);
            if (bit<0) return false;
            if (part) damage->excluded|=1ull<<bit; else damage->required|=1ull<<bit;
        }
    }
    return true;
}
static bool sc2_compile_effect(cstring_t id, sc2WeaponPresentation_t *out, sc2RadiusTest_t const *inherited, uint32_t inherited_n, uint32_t depth) {
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) { fprintf(stderr,"SC2 effect cycle/depth: %s\n",id); return false; }
    sc2CatalogDamage_t e={0};
    sc2CatalogDamage_t const *raw=sc2_find_effect(id);
    if (!raw) { fprintf(stderr,"SC2 unsupported/unresolved weapon effect: %s\n",id); return false; }
    cstring_t base=raw->kind==SC2_EFFECT_SET ? "$CEffectSet" : "$CEffectDamage";
    if (strcmp(id,base) && sc2_find_effect(base) && !sc2_resolve_effect(base,&e,0)) return false;
    if (!sc2_resolve_effect(id,&e,0)) { fprintf(stderr,"SC2 invalid effect inheritance: %s\n",id); return false; }
    sc2RadiusTest_t tests[SC2_DAMAGE_VALIDATORS];
    uint32_t count=inherited_n;
    if (count) memcpy(tests,inherited,count*sizeof(*tests));
    FOR_LOOP(i,SC2_DAMAGE_VALIDATORS) if (*e.validators[i]) {
        sc2CatalogValidator_t const *v=NULL;
        FOR_LOOP(j,sc2_persistent_catalog->validators_count) if (!strcmp(sc2_persistent_catalog->validators[j].id,e.validators[i])) { v=&sc2_persistent_catalog->validators[j]; break; }
        static cstring_t const ops[]={"LT","LE","EQ","NE","GE","GT"};
        int op=-1;
        if (v) FOR_LOOP(j,SC2_ARRAY_LEN(ops)) if (!strcmp(v->compare,ops[j])) op=(int)j;
        if (v && v->filter_validator && *v->filters) {
            /* Filter validators are applied to the damage leaf below. */
            continue;
        }
        if (v && v->supported && strcmp(v->field,"Radius")) continue;
        if (!v || !v->supported || strcmp(v->field,"Radius") || (*v->which && strcmp(v->which,"Target")) || op<0 || !isfinite(v->value) || count==SC2_DAMAGE_VALIDATORS) {
            fprintf(stderr,"SC2 unsupported weapon validator: %s (%s)\n",e.validators[i],id); return false;
        }
        tests[count++]=(sc2RadiusTest_t){v->value,(uint8_t)op};
    }
    if (e.kind==SC2_EFFECT_SET) {
        bool any=false;
        FOR_LOOP(i,SC2_DAMAGE_EFFECTS) if (*e.children[i]) {
            any=true;
            if (!sc2_compile_effect(e.children[i],out,tests,count,depth+1)) return false;
        }
        return any;
    }
    if (out->effect_count==SC2_DAMAGE_EFFECTS || !isfinite(e.damage.amount) || e.damage.amount<0) return false;
    sc2DamageEffect_t damage=e.damage;
    damage.validator_count=(uint8_t)count;
    if (count) memcpy(damage.validators,tests,count*sizeof(*tests));
    damage.area_count=0;
    FOR_LOOP(i,SC2_DAMAGE_AREAS) if ((e.area_mask&(1u<<i)) && e.damage.areas[i].radius>=0) {
        sc2DamageArea_t a=e.damage.areas[i];
        if (!isfinite(a.radius) || !isfinite(a.fraction) || a.fraction<0) return false;
        damage.areas[damage.area_count++]=a;
    }
    if (!sc2_damage_filter(e.filters,&damage)) { fprintf(stderr,"SC2 unsupported damage filter: %s (%s)\n",e.filters,id); return false; }
    out->effects[out->effect_count++]=damage;
    return true;
}

static sc2CatalogCombat_t const *sc2_find_runtime_effect(cstring_t id) {
    FOR_LOOP(i,sc2_persistent_catalog->combat_effects_count)
        if (!strcmp(sc2_persistent_catalog->combat_effects[i].value.id,id)) return &sc2_persistent_catalog->combat_effects[i];
    return NULL;
}
static int sc2_predicate_compare(cstring_t text) {
    static cstring_t const ops[]={"LT","LE","EQ","NE","GE","GT"};
    FOR_LOOP(i,SC2_ARRAY_LEN(ops)) if (!strcmp(text,ops[i])) return (int)i;
    return -1;
}
static uint8_t sc2_predicate_unit_scope(cstring_t text) {
    if (!strcmp(text,"Source") || !strcmp(text,"Caster")) return SC2_COMBAT_SCOPE_SOURCE;
    if (!strcmp(text,"Target")) return SC2_COMBAT_SCOPE_TARGET;
    return 0;
}
static sc2CatalogValidator_t const *sc2_find_validator(cstring_t id) {
    FOR_LOOP(i,sc2_persistent_catalog->validators_count) if (!strcmp(sc2_persistent_catalog->validators[i].id,id)) return &sc2_persistent_catalog->validators[i];
    return NULL;
}
static bool sc2_resolve_validator_r(cstring_t id,sc2CatalogValidator_t *out,cstring_t *ancestors,uint32_t depth) {
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    FOR_LOOP(i,depth) if (!strcmp(ancestors[i],id)) return false;
    sc2CatalogValidator_t const *raw=sc2_find_validator(id);
    if (!raw || !raw->supported) return false;
    ancestors[depth]=raw->id;
    cstring_t parent=*raw->parent ? raw->parent : NULL;
    char base[64];
    if (!parent && strcmp(raw->id,"$CValidatorUnknown")) {
        snprintf(base,sizeof(base),"$%s",raw->class_name);
        if (strcmp(base,id) && sc2_find_validator(base)) parent=base;
    }
    if (!parent && (!strcmp(raw->class_name,"CValidatorLocationCompareRange") ||
                    !strcmp(raw->class_name,"CValidatorLocationCompareCliffLevel")) &&
        sc2_find_validator("$CValidatorLocation")) parent="$CValidatorLocation";
    if (parent) {
        if (!sc2_resolve_validator_r(parent,out,ancestors,depth+1)) return false;
    } else *out=(sc2CatalogValidator_t){0};
    snprintf(out->id,sizeof(out->id),"%s",raw->id);
    snprintf(out->class_name,sizeof(out->class_name),"%s",raw->class_name);
    out->supported=raw->supported; out->filter_validator=raw->filter_validator;
    if (raw->fields&SC2_VF_WHICH) snprintf(out->which,sizeof(out->which),"%s",raw->which);
    if (raw->fields&SC2_VF_OTHER_UNIT) snprintf(out->other_which,sizeof(out->other_which),"%s",raw->other_which);
    if (raw->fields&SC2_VF_FIELD) snprintf(out->field,sizeof(out->field),"%s",raw->field);
    if (raw->fields&SC2_VF_COMPARE) snprintf(out->compare,sizeof(out->compare),"%s",raw->compare);
    if (raw->fields&SC2_VF_VALUE) out->value=raw->value;
    if (raw->fields&SC2_VF_FILTERS) snprintf(out->filters,sizeof(out->filters),"%s",raw->filters);
    if (raw->fields&SC2_VF_UNIT_TYPE) snprintf(out->unit_type,sizeof(out->unit_type),"%s",raw->unit_type);
    if (raw->fields&SC2_VF_REFERENCE) snprintf(out->reference,sizeof(out->reference),"%s",raw->reference);
    if (raw->fields&SC2_VF_LOCATION) snprintf(out->location,sizeof(out->location),"%s",raw->location);
    if (raw->fields&SC2_VF_OTHER_LOCATION) snprintf(out->other_location,sizeof(out->other_location),"%s",raw->other_location);
    if (raw->fields&SC2_VF_OTHER_EFFECT) snprintf(out->other_effect,sizeof(out->other_effect),"%s",raw->other_effect);
    if (raw->fields&SC2_VF_CHILDREN) { out->child_count=raw->child_count; memcpy(out->children,raw->children,sizeof(out->children)); }
    if (raw->fields&SC2_VF_FIND) { out->find=raw->find; out->find_present=raw->find_present; }
    else if (!strcmp(raw->class_name,"CValidatorUnitBehaviorState")) {
        /* The Core class default validates that the state is disabled. */
        out->find=false; out->find_present=true;
    }
    if (raw->fields&SC2_VF_NEGATE) out->negate=raw->negate;
    if (raw->fields&SC2_VF_TYPE) snprintf(out->type,sizeof(out->type),"%s",raw->type);
    if (raw->fields&SC2_VF_COMPARE && !strcmp(raw->class_name,"CValidatorUnitType"))
        snprintf(out->type,sizeof(out->type),"%s",raw->type);
    return true;
}
static bool sc2_compile_predicate_r(cstring_t id,sc2CombatPredicate_t *predicates,uint8_t *count,uint8_t *result,uint32_t depth) {
    sc2CatalogValidator_t resolved={0}; cstring_t ancestors[SC2_MAX_CATALOG_PARENT_DEPTH]={0};
    if (!sc2_resolve_validator_r(id,&resolved,ancestors,0) || depth>=SC2_MAX_CATALOG_PARENT_DEPTH || *count>=SC2_DAMAGE_EFFECTS) return false;
    sc2CatalogValidator_t const *v=&resolved;
    uint8_t at=(*count)++;
    *result=at;
    sc2CombatPredicate_t *out=&predicates[at];
    *out=(sc2CombatPredicate_t){.scope=SC2_COMBAT_SCOPE_TARGET,.find=v->find,.find_present=v->find_present};
    bool source=!strcmp(v->which,"Caster") || !strcmp(v->which,"Source");
    if (source) out->scope=SC2_COMBAT_SCOPE_SOURCE;
    if (v->filter_validator) {
        sc2DamageEffect_t filter={0};
        if (!sc2_damage_filter(v->filters,&filter) || (*v->which && strcmp(v->which,"Target") && !source)) return false;
        out->kind=SC2_COMBAT_PREDICATE_FILTERS; out->required=filter.required; out->excluded=filter.excluded;
        return true;
    }
    if (!strcmp(v->class_name,"CValidatorUnitBehaviorState")) {
        if (!*v->reference) return false;
        out->kind=SC2_COMBAT_PREDICATE_BEHAVIOR_STATE;
        snprintf(out->reference,sizeof(out->reference),"%s",v->reference);
        out->find=v->find; out->find_present=v->find_present;
        return out->find_present;
    }
    if (!strcmp(v->class_name,"CValidatorUnitInWeaponRange")) {
        out->kind=SC2_COMBAT_PREDICATE_WEAPON_RANGE;
        out->scope=sc2_predicate_unit_scope(v->which);
        out->other_scope=sc2_predicate_unit_scope(v->other_which);
        return out->scope!=0 && out->other_scope!=0;
    }
    if (*v->unit_type) {
        if (*v->which && strcmp(v->which,"Target") && !source) return false;
        out->kind=SC2_COMBAT_PREDICATE_UNIT_TYPE;
        if (!*v->type || !strcmp(v->type,"Select")) out->unit_type_mode=SC2_COMBAT_UNIT_TYPE_EXACT;
        else if (!strcmp(v->type,"SelectAlias")) out->unit_type_mode=SC2_COMBAT_UNIT_TYPE_SELECT_ALIAS;
        else return false;
        snprintf(out->unit_type,sizeof(out->unit_type),"%s",v->unit_type);
        out->find=v->find;
        return true;
    }
    int op=sc2_predicate_compare(v->compare);
    if (!strcmp(v->class_name,"CValidatorUnitMissileNullified")) {
        out->kind=SC2_COMBAT_PREDICATE_MISSILE_ACTIVE;
        return true;
    }
    if (!strcmp(v->class_name,"CValidatorUnitCompareBehaviorCount")) {
        if (!*v->reference || !isfinite(v->value)) return false;
        if (op<0) op=SC2_COMPARE_EQ;
        out->kind=SC2_COMBAT_PREDICATE_BEHAVIOR_COUNT; out->compare=(uint8_t)op; out->value=v->value;
        snprintf(out->reference,sizeof(out->reference),"%s",v->reference); return true;
    }
    if (!strcmp(v->class_name,"CValidatorPlayerRequirement")) {
        if (!*v->reference) return false;
        out->kind=SC2_COMBAT_PREDICATE_PLAYER_REQUIREMENT; snprintf(out->reference,sizeof(out->reference),"%s",v->reference); return true;
    }
    if (!strcmp(v->class_name,"CValidatorUnitCompareMarkerCount")) {
        out->kind=SC2_COMBAT_PREDICATE_MARKER_COUNT; snprintf(out->reference,sizeof(out->reference),"%s",v->reference);
        out->compare=op>=0?(uint8_t)op:SC2_COMPARE_EQ; out->value=v->value; return true;
    }
    if (!strcmp(v->class_name,"CValidatorLocationCompareRange")) {
        if (op<0 || !isfinite(v->value)) return false;
        out->kind=SC2_COMBAT_PREDICATE_LOCATION_RANGE; out->compare=(uint8_t)op; out->value=v->value;
        uint8_t loc=sc2_effect_location(v->location); if (!loc) return false; out->location=loc;
        out->other_location=sc2_effect_location(v->other_location);
        snprintf(out->other_effect,sizeof(out->other_effect),"%s",v->other_effect);
        if (v->other_location[0] && !out->other_location) return false;
        if (v->other_effect[0] && (!out->other_location || !sc2_find_runtime_effect(v->other_effect))) return false;
        return true;
    }
    if (!strcmp(v->class_name,"CValidatorLocationCompareCliffLevel")) {
        uint8_t location=sc2_effect_location(v->location);
        if (op<0 || !isfinite(v->value) || !location) return false;
        out->kind=SC2_COMBAT_PREDICATE_CLIFF_LEVEL; out->compare=(uint8_t)op; out->value=v->value; out->location=location;
        out->value2=(float)location;
        out->other_location=sc2_effect_location(v->other_location);
        snprintf(out->other_effect,sizeof(out->other_effect),"%s",v->other_effect);
        return true;
    }
    if (!strcmp(v->class_name,"CValidatorUnitCompareVital")) {
        if (op<0 || !isfinite(v->value)) return false;
        out->kind=SC2_COMBAT_PREDICATE_VITAL; out->compare=(uint8_t)op; out->value=v->value;
        if (v->type[0] && strcmp(v->type,"Value") && strcmp(v->type,"Fraction")) return false;
        out->vital_value_type=!strcmp(v->type,"Fraction") ? SC2_COMBAT_VITAL_VALUE_FRACTION : SC2_COMBAT_VITAL_VALUE_DEFAULT;
        snprintf(out->reference,sizeof(out->reference),"%s",*v->field?v->field:"Life"); return true;
    }
    if (!strcmp(v->class_name,"CValidatorCombine")) {
        out->kind=SC2_COMBAT_PREDICATE_COMBINE;
        out->negate=v->negate;
        out->combine_op=!strcmp(v->compare,"And")?SC2_COMBAT_PREDICATE_AND:!strcmp(v->compare,"Or")?SC2_COMBAT_PREDICATE_OR:0;
        if (!out->combine_op || !v->child_count) return false;
        FOR_LOOP(i,v->child_count) {
            uint8_t child=0;
            if (!sc2_compile_predicate_r(v->children[i],predicates,count,&child,depth+1) || child>=8) return false;
            out->child_mask|=(uint8_t)(1u<<child); out->child_count++;
        }
        return true;
    }
    if (!strcmp(v->field,"Radius") && (!*v->which || !strcmp(v->which,"Target") || source) && op>=0 && isfinite(v->value)) {
        out->kind=SC2_COMBAT_PREDICATE_RADIUS; out->compare=(uint8_t)op; out->value=v->value;
        return true;
    }
    return false;
}
static bool sc2_compile_predicate_graph(cstring_t id,sc2CombatPredicate_t *predicates,uint8_t *count,uint8_t *result) {
    return sc2_compile_predicate_r(id,predicates,count,result,0);
}
static bool sc2_resolve_runtime_effect_r(cstring_t id,sc2CombatEffect_t *out,cstring_t *ancestors,uint32_t depth) {
    sc2CatalogCombat_t const *raw=sc2_find_runtime_effect(id);
    if (!raw || raw->invalid) { fprintf(stderr,"SC2 combat effect '%s': %s catalog node%s%s\n",id,raw?"invalid":"missing",raw?" at " : "",raw?raw->invalid_field:""); return false; }
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) { fprintf(stderr,"SC2 combat effect '%s': parent depth exceeded\n",id); return false; }
    for (uint32_t i=0;i<depth;i++) if (!strcmp(ancestors[i],id)) { fprintf(stderr,"SC2 combat effect '%s': cyclic parent chain\n",id); return false; }
    ancestors[depth]=raw->value.id;
    static struct { uint8_t kind; cstring_t base; } const bases[]={
        {SC2_COMBAT_DAMAGE,"$CEffectDamage"},{SC2_COMBAT_SET,"$CEffectSet"},
        {SC2_COMBAT_PERSISTENT,"$CEffectCreatePersistent"},{SC2_COMBAT_LAUNCH_MISSILE,"$CEffectLaunchMissile"},
        {SC2_COMBAT_SWITCH,"$CEffectSwitch"},{SC2_COMBAT_ENUM_AREA,"$CEffectEnumArea"},
        {SC2_COMBAT_USE_MAGAZINE,"$CEffectUseMagazine"},{SC2_COMBAT_APPLY_BEHAVIOR,"$CEffectApplyBehavior"},
        {SC2_COMBAT_REMOVE_BEHAVIOR,"$CEffectRemoveBehavior"},{SC2_COMBAT_RELEASE_MAGAZINE,"$CEffectReleaseMagazine"},
        {SC2_COMBAT_MODIFY_UNIT,"$CEffectModifyUnit"},{SC2_COMBAT_CREATE_UNIT,"$CEffectCreateUnit"},
        {SC2_COMBAT_TRANSFER_BEHAVIOR,"$CEffectTransferBehavior"},{SC2_COMBAT_ISSUE_ORDER,"$CEffectIssueOrder"},
        {SC2_COMBAT_DESTROY_PERSISTENT,"$CEffectDestroyPersistent"}
    };
    cstring_t base=NULL;
    FOR_LOOP(i,SC2_ARRAY_LEN(bases)) if (bases[i].kind==raw->value.kind) { base=bases[i].base; break; }
    cstring_t parent=*raw->parent ? raw->parent : base;
    if (parent && strcmp(id,parent)) {
        bool const explicit_parent=*raw->parent!=0;
        if (!sc2_find_runtime_effect(parent)) {
            if (explicit_parent) { fprintf(stderr,"SC2 combat effect '%s': missing parent '%s'\n",id,parent); return false; }
            /* Some SC2 effect classes (notably CEffectEnumArea) author their
             * class defaults directly on a named base row instead of a
             * synthetic $Class row.  An absent implicit base contributes no
             * inherited values; explicit missing parents remain errors. */
        } else if (!sc2_resolve_runtime_effect_r(parent,out,ancestors,depth+1)) {
            fprintf(stderr,"SC2 combat effect '%s': unresolved parent '%s'\n",id,parent); return false;
        }
    }
    out->kind=raw->value.kind;
    uint8_t roles[]={SC2_COMBAT_LINK_CHILD,SC2_COMBAT_LINK_INITIAL,SC2_COMBAT_LINK_PERIODIC,SC2_COMBAT_LINK_LAUNCH,SC2_COMBAT_LINK_IMPACT,SC2_COMBAT_LINK_EXPIRE,SC2_COMBAT_LINK_FINAL,SC2_COMBAT_LINK_SWITCH_CASE,SC2_COMBAT_LINK_SWITCH_DEFAULT,SC2_COMBAT_LINK_AREA,SC2_COMBAT_LINK_AMMO_EFFECT,SC2_COMBAT_LINK_TARGET_LOCATION};
    uint32_t masks[]={SC2_CE_CHILD,SC2_CE_INITIAL,SC2_CE_PERIODIC,SC2_CE_LAUNCH,SC2_CE_IMPACT,SC2_CE_EXPIRE,SC2_CE_FINAL,SC2_CE_SWITCH,SC2_CE_SWITCH,SC2_CE_AREA,SC2_CE_AMMO_EFFECT,SC2_CE_TARGET_LOCATION};
    FOR_LOOP(k,SC2_ARRAY_LEN(roles)) if (raw->fields&masks[k]) {
        if (sc2_combat_array_role(roles[k])) {
            if (!sc2_combat_overlay_array_role(out,&raw->value,roles[k])) return false;
            continue;
        }
        sc2_combat_clear_role(out,roles[k]);
        FOR_LOOP(i,raw->value.link_count) if (raw->value.links[i].role==roles[k]) {
            if (!sc2_combat_add_link(out,raw->value.links[i].id,roles[k],raw->value.links[i].index)) return false;
            FOR_LOOP(j,out->link_count) if (out->links[j].role==roles[k] && out->links[j].index==raw->value.links[i].index) {
                out->links[j]=raw->value.links[i];
            }
        }
    }
    if (raw->transfer_launch_present) {
        sc2_combat_clear_role(out,SC2_COMBAT_LINK_TRANSFER_LAUNCH);
        FOR_LOOP(i,raw->value.link_count) if (raw->value.links[i].role==SC2_COMBAT_LINK_TRANSFER_LAUNCH) {
            if (!sc2_combat_add_link(out,raw->value.links[i].id,SC2_COMBAT_LINK_TRANSFER_LAUNCH,raw->value.links[i].index)) return false;
            FOR_LOOP(j,out->link_count) if (out->links[j].role==SC2_COMBAT_LINK_TRANSFER_LAUNCH) out->links[j]=raw->value.links[i];
        }
        out->transfer_launch_scope=raw->value.transfer_launch_scope;
    }
    if (raw->transfer_impact_present) out->transfer_impact_scope=raw->value.transfer_impact_scope;
    if (raw->order_ability_present) snprintf(out->ability_id,sizeof(out->ability_id),"%s",raw->value.ability_id);
    if (raw->order_unit_present) out->order_unit_scope=raw->value.order_unit_scope;
    if (raw->order_target_present) {
        sc2_combat_clear_role(out,SC2_COMBAT_LINK_ORDER_EFFECT);
        FOR_LOOP(i,raw->value.link_count) if (raw->value.links[i].role==SC2_COMBAT_LINK_ORDER_EFFECT) {
            if (!sc2_combat_add_link(out,raw->value.links[i].id,SC2_COMBAT_LINK_ORDER_EFFECT,raw->value.links[i].index)) return false;
            FOR_LOOP(j,out->link_count) if (out->links[j].role==SC2_COMBAT_LINK_ORDER_EFFECT) out->links[j]=raw->value.links[i];
        }
        out->order_target_location=raw->value.order_target_location;
    }
    if (raw->validators_present) {
        if (!sc2_combat_overlay_array_role(out,&raw->value,SC2_COMBAT_LINK_VALIDATOR)) return false;
    }
    out->weapon_filter_slot_mask=0;
    FOR_LOOP(i,out->link_count) if (out->links[i].role==SC2_COMBAT_LINK_VALIDATOR && (out->links[i].flags&SC2_COMBAT_LINK_TEMPLATE_FILTER) && out->links[i].index<8)
        out->weapon_filter_slot_mask|=(uint8_t)(1u<<out->links[i].index);
    if (raw->spawn_effect_present) {
        sc2_combat_clear_role(out,SC2_COMBAT_LINK_SPAWN_EFFECT);
        FOR_LOOP(i,raw->value.link_count) if (raw->value.links[i].role==SC2_COMBAT_LINK_SPAWN_EFFECT) {
            if (!sc2_combat_add_link(out,raw->value.links[i].id,SC2_COMBAT_LINK_SPAWN_EFFECT,raw->value.links[i].index)) return false;
            FOR_LOOP(j,out->link_count) if (out->links[j].role==SC2_COMBAT_LINK_SPAWN_EFFECT) out->links[j]=raw->value.links[i];
        }
    }
    if (raw->fields&SC2_CE_PERIOD) {
        FOR_LOOP(i,SC2_COMBAT_PERIODS) if (raw->periods_mask&(1u<<i)) out->periods[i]=raw->value.periods[i];
        out->periods_count=MAX(out->periods_count,raw->value.periods_count);
    }
    if (raw->fields&SC2_CE_DURATION) out->duration=raw->value.duration;
    if (raw->fields&SC2_CE_EXPIRE_DELAY) out->expire_delay=raw->value.expire_delay;
    if (raw->fields&SC2_CE_INITIAL_DELAY) out->initial_delay=raw->value.initial_delay;
    if (raw->fields&SC2_CE_INITIAL_OFFSET) memcpy(out->initial_offset,raw->value.initial_offset,sizeof(out->initial_offset));
    if (raw->fields&SC2_CE_PERIODIC_OFFSET) FOR_LOOP(i,SC2_COMBAT_PERIODS) if (raw->offsets_mask&(1u<<i)) {
        memcpy(out->periodic_offsets[i],raw->value.periodic_offsets[i],sizeof(out->periodic_offsets[i]));
        out->periodic_offset_count=MAX(out->periodic_offset_count,(uint8_t)(i+1));
    }
    if (raw->fields&SC2_CE_WHICH_LOCATION) out->which_location=raw->value.which_location;
    if (raw->fields&SC2_CE_TIME_SCALE) out->time_scale_source=raw->value.time_scale_source;
    if (raw->fields&SC2_CE_PERIODIC_VALIDATOR) {
        snprintf(out->periodic_validator,sizeof(out->periodic_validator),"%s",raw->value.periodic_validator);
        uint8_t predicate=0;
        if (!sc2_compile_predicate_graph(out->periodic_validator,out->predicates,&out->predicate_count,&predicate)) return false;
        out->periodic_predicate_index=(int8_t)predicate;
        out->periodic_predicate=out->predicates[predicate];
        out->periodic_validator_supported=true;
    }
    if (raw->effect_failure_present) out->effect_failure=raw->value.effect_failure;
    if (raw->validate_weapon_present) { out->validate_weapon=raw->value.validate_weapon; out->validate_weapon_present=true; }
    if (raw->fields&SC2_CE_SPEED) out->speed=raw->value.speed;
    if (raw->value.flight_time>0) out->flight_time=raw->value.flight_time;
    if (raw->fields&SC2_CE_PERIOD_COUNT) out->period_count=raw->value.period_count;
    if (raw->fields&SC2_CE_CHANNELED) out->channeled=raw->value.channeled;
    if (raw->persist_until_destroyed_present) {
        out->persist_until_destroyed=raw->value.persist_until_destroyed;
        out->persist_until_destroyed_present=true;
    }
    if (raw->fields&SC2_CE_AMMO) {
        snprintf(out->ammo_unit,sizeof(out->ammo_unit),"%s",raw->value.ammo_unit);
        out->ammo_unit_present=true;
    }
    if (raw->fields&SC2_CE_MOVER) {
        for (uint32_t i=0;i<SC2_COMBAT_MOVERS;i++) if (raw->mover_present_mask&(1u<<i)) {
            if (raw->mover_removed_mask&(1u<<i)) memset(&out->movers[i],0,sizeof(out->movers[i]));
            else out->movers[i]=raw->value.movers[i];
            if (i+1>out->mover_count) out->mover_count=(uint8_t)(i+1);
        }
        if (raw->mover_present_mask) {
            out->mover[0]=0;
            for (int32_t i=(int32_t)out->mover_count-1;i>=0;i--) if (*out->movers[i].link) {
                snprintf(out->mover,sizeof(out->mover),"%s",out->movers[i].link); break;
            }
        } else snprintf(out->mover,sizeof(out->mover),"%s",raw->value.mover);
    }
    if (raw->fields&SC2_CE_SEARCH_FILTER) { out->search_required=raw->value.search_required; out->search_excluded=raw->value.search_excluded; out->search_filters_present=true; }
    if (raw->fields&SC2_CE_SEARCH_FLAGS) out->search_flags=raw->value.search_flags;
    if (raw->fields&(SC2_CE_AREA|SC2_CE_MAX_COUNT)) out->max_count=raw->value.max_count;
    if (raw->fields&SC2_CE_LOCATIONS) { out->launch_location=raw->value.launch_location; out->impact_location=raw->value.impact_location; }
    if (raw->fields&SC2_CE_MIN_COUNT_ERROR) out->min_count_error=raw->value.min_count_error;
    if (raw->fields&SC2_CE_AMMO_EFFECT) { /* Link rows are copied by their role above. */ }
    if (raw->fields&SC2_CE_TARGET_LOCATION) out->target_location=raw->value.target_location;
    if (raw->fields&SC2_CE_BEHAVIOR) snprintf(out->behavior_id,sizeof(out->behavior_id),"%s",raw->value.behavior_id);
    if (raw->fields&SC2_CE_SCOPE) out->behavior_scope=raw->value.behavior_scope;
    if (raw->modify_flags_mask) {
        out->modify_flags=(out->modify_flags&~raw->modify_flags_mask)|(raw->value.modify_flags&raw->modify_flags_mask);
    }
    if (raw->marker_present) {
        snprintf(out->marker_link,sizeof(out->marker_link),"%s",raw->value.marker_link);
        out->marker_match_flags=raw->value.marker_match_flags;
    }
    if (raw->vital_present) {
        snprintf(out->vital,sizeof(out->vital),"%s",raw->value.vital);
        out->vital_change=raw->value.vital_change;
        out->vital_change_present=raw->value.vital_change_present;
    }
    if (raw->spawn_unit_present) snprintf(out->spawn_unit,sizeof(out->spawn_unit),"%s",raw->value.spawn_unit);
    if (raw->spawn_range_present) out->spawn_range=raw->value.spawn_range;
    if (raw->spawn_count_present) out->spawn_count=raw->value.spawn_count;
    if (raw->destroy_effect_present) snprintf(out->destroy_effect,sizeof(out->destroy_effect),"%s",raw->value.destroy_effect);
    if (raw->destroy_count_present) { out->destroy_count=raw->value.destroy_count; out->destroy_count_present=true; }
    if (raw->destroy_owner_present) out->destroy_owner_scope=raw->value.destroy_owner_scope;
    if (raw->destroy_location_present) out->destroy_location=raw->value.destroy_location;
    if (out->kind==SC2_COMBAT_DESTROY_PERSISTENT) {
        sc2CatalogCombat_t const *persistent=sc2_find_runtime_effect(out->destroy_effect);
        if (!out->destroy_effect[0] || !persistent || persistent->value.kind!=SC2_COMBAT_PERSISTENT ||
            !out->destroy_count_present || !out->destroy_count ||
            (out->destroy_owner_scope!=SC2_COMBAT_SCOPE_SOURCE && out->destroy_owner_scope!=SC2_COMBAT_SCOPE_TARGET) ||
            !out->destroy_location) return false;
    }
    if (raw->create_flags_mask) out->create_flags=(out->create_flags&~raw->create_flags_mask)|(raw->value.create_flags&raw->create_flags_mask);
    FOR_LOOP(i,out->link_count) if (out->links[i].role==SC2_COMBAT_LINK_PERIODIC && out->links[i].index<SC2_COMBAT_PERIODS)
        out->links[i].time=out->periods[out->links[i].index];
    snprintf(out->id,sizeof(out->id),"%s",id);
    return true;
}
static bool sc2_resolve_mover_speed(cstring_t id,float *speed,float *flight_time,float *gravity,uint8_t *driver,cstring_t *ancestors,uint32_t depth) {
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    for (uint32_t i=0;i<depth;i++) if (!strcmp(ancestors[i],id)) return false;
    sc2CatalogMover_t const *mover=NULL;
    FOR_LOOP(i,sc2_persistent_catalog->movers_count) if (!strcmp(sc2_persistent_catalog->movers[i].id,id)) { mover=&sc2_persistent_catalog->movers[i]; break; }
    if (!mover) { fprintf(stderr,"SC2 missile mover '%s': missing catalog row (catalog has %u movers)\n",id,sc2_persistent_catalog->movers_count); return false; }
    ancestors[depth]=mover->id;
    bool child_motion=(mover->fields&(1|4))!=0;
    cstring_t parent=*mover->parent ? mover->parent :
        sc2_streqi(mover->class_name,"CMoverMissile") ? "$CMoverMissile" : "$CMover";
    if (strcmp(parent,id)) {
        sc2CatalogMover_t const *parent_mover=NULL;
        FOR_LOOP(i,sc2_persistent_catalog->movers_count)
            if (!strcmp(sc2_persistent_catalog->movers[i].id,parent)) { parent_mover=&sc2_persistent_catalog->movers[i]; break; }
        if (parent_mover && !sc2_resolve_mover_speed(parent,speed,flight_time,gravity,driver,ancestors,depth+1)) return false;
        if (!parent_mover && *mover->parent && !child_motion) return false;
    }
    if (mover->fields&1) *speed=mover->max_speed;
    if (mover->fields&4) *flight_time=mover->flight_time;
    if (mover->fields&8) *gravity=mover->gravity;
    if (mover->fields&16) *driver=mover->driver;
    return true;
}
static bool sc2_resolve_unit_mover(cstring_t unit_id,string_t out,uint32_t out_size,uint32_t depth) {
    if (!unit_id || !*unit_id || depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    sc2CatalogUnit_t const *unit=sc2_catalog_unit(sc2_persistent_catalog,unit_id);
    if (!unit) return false;
    if (*unit->parent && !sc2_resolve_unit_mover(unit->parent,out,out_size,depth+1)) return false;
    if (unit->string_mask&SC2_UNIT_STRING_MOVER) snprintf(out,out_size,"%s",unit->mover);
    return *out!=0;
}
static bool sc2_expand_ammo_mover(cstring_t source,cstring_t ammo,string_t out,uint32_t out_size) {
    uint32_t pos=0; out[0]=0;
    for (cstring_t p=source;*p;) {
        cstring_t value=p; uint32_t n=1;
        if (!strncmp(p,"##id##",6)) { value=ammo; n=(uint32_t)strlen(ammo); p+=6; }
        else if (!strncmp(p,"##",2)) return false;
        else p++;
        if (pos+n>=out_size) return false;
        memcpy(out+pos,value,n); pos+=n; out[pos]=0;
    }
    return pos>0;
}
static bool sc2_compile_effect_validators(cstring_t id,sc2CombatEffect_t *out,
                                         sc2CombatGraphDiagnostic_t *diagnostic) {
    uint8_t effect_predicates[SC2_DAMAGE_VALIDATORS]={0};
    uint8_t effect_predicate_count=0;
    FOR_LOOP(i,out->link_count) if (out->links[i].role==SC2_COMBAT_LINK_VALIDATOR) {
        char expanded[64];
        cstring_t validator_id=out->links[i].id;
        if (strstr(validator_id,"##")) {
            if (!sc2_expand_ammo_mover(validator_id,id,expanded,sizeof(expanded))) return false;
            validator_id=expanded;
            snprintf(out->links[i].id,sizeof(out->links[i].id),"%s",validator_id);
        }
        uint8_t predicate=0;
        if (!sc2_compile_predicate_graph(validator_id,out->predicates,&out->predicate_count,&predicate)) {
            if ((out->links[i].flags&SC2_COMBAT_LINK_TEMPLATE_FILTER) && !sc2_find_validator(validator_id) && out->kind==SC2_COMBAT_LAUNCH_MISSILE &&
                out->validate_weapon_present && !out->validate_weapon) continue;
            bool weapon_filter_class=(out->kind==SC2_COMBAT_LAUNCH_MISSILE && out->validate_weapon) ||
                out->kind==SC2_COMBAT_APPLY_BEHAVIOR || out->kind==SC2_COMBAT_REMOVE_BEHAVIOR;
            bool weapon_filter_slot=weapon_filter_class &&
                out->links[i].index<8 && (out->weapon_filter_slot_mask&(1u<<out->links[i].index));
            bool target_filter_alias=sc2_combat_target_filter_name(validator_id);
            if (weapon_filter_slot && target_filter_alias && !sc2_find_validator(validator_id)) {
                out->effect_predicate_weapon_filters=true;
                continue;
            }
            bool exact_effect_target_filter_alias=sc2_effect_target_filter_alias(id,validator_id);
            bool exact_area_filter_alias=out->kind==SC2_COMBAT_ENUM_AREA && out->search_filters_present &&
                exact_effect_target_filter_alias && !sc2_find_validator(validator_id);
            if (exact_area_filter_alias) {
                out->effect_predicate_weapon_filters=true;
                out->effect_predicate_search_filters=true;
                continue;
            }
            /* A ModifyUnit may mutate the caster while its effect-local
             * TargetFilters gate the selected weapon target. Accept only the
             * exact effect-id binding in that shape; unrelated missing
             * validators remain unsupported. */
            bool exact_modify_target_filter=out->kind==SC2_COMBAT_MODIFY_UNIT &&
                out->behavior_scope==SC2_COMBAT_SCOPE_SOURCE && exact_effect_target_filter_alias &&
                !sc2_find_validator(validator_id);
            if (exact_modify_target_filter) {
                out->effect_predicate_weapon_filters=true;
                continue;
            }
            sc2CatalogValidator_t resolved={0}; cstring_t ancestors[SC2_MAX_CATALOG_PARENT_DEPTH]={0};
            bool found=sc2_resolve_validator_r(validator_id,&resolved,ancestors,0);
            fprintf(stderr,"SC2 combat effect '%s': unsupported ValidatorArray entry '%s' (%s%s%s%s%s)\n",id,validator_id,
                found?resolved.class_name:"missing/unsupported",found?" field=":"",found?resolved.field:"",
                found?" filters=":"",found?resolved.filters:"");
            if (diagnostic && !diagnostic->validator_id[0]) {
                snprintf(diagnostic->effect_id,sizeof(diagnostic->effect_id),"%s",id);
                snprintf(diagnostic->validator_id,sizeof(diagnostic->validator_id),"%s",validator_id);
            }
            out->effect_predicate_supported=false;
            return false;
        }
        if (effect_predicate_count>=SC2_DAMAGE_VALIDATORS) return false;
        effect_predicates[effect_predicate_count++]=predicate;
    }
    if (effect_predicate_count==1) out->effect_predicate_index=(int8_t)effect_predicates[0];
    else if (effect_predicate_count>1) {
        if (out->predicate_count>=SC2_DAMAGE_EFFECTS) return false;
        uint8_t at=out->predicate_count++;
        sc2CombatPredicate_t *combine=&out->predicates[at];
        *combine=(sc2CombatPredicate_t){.kind=SC2_COMBAT_PREDICATE_COMBINE,
            .combine_op=SC2_COMBAT_PREDICATE_AND,.child_count=effect_predicate_count};
        FOR_LOOP(i,effect_predicate_count) {
            if (effect_predicates[i]>=8) return false;
            combine->child_mask|=(uint8_t)(1u<<effect_predicates[i]);
        }
        out->effect_predicate_index=(int8_t)at;
    }
    return true;
}
static bool sc2_resolve_runtime_effect(cstring_t id,sc2CombatEffect_t *out,
                                       sc2CombatGraphDiagnostic_t *diagnostic) {
    cstring_t ancestors[SC2_MAX_CATALOG_PARENT_DEPTH]={0};
    *out=(sc2CombatEffect_t){.periodic_predicate_index=-1,.effect_predicate_index=-1,.effect_predicate_supported=true};
    if (!sc2_resolve_runtime_effect_r(id,out,ancestors,0)) return false;
    if (strstr(out->ammo_unit,"##id##")) {
        out->ammo_unit_generated=true;
        char ammo[64];
        if (!sc2_expand_ammo_mover(out->ammo_unit,id,ammo,sizeof(ammo))) return false;
        snprintf(out->ammo_unit,sizeof(out->ammo_unit),"%s",ammo);
    }
    if (strstr(out->behavior_id,"##id##")) {
        char behavior[64];
        if (!sc2_expand_ammo_mover(out->behavior_id,id,behavior,sizeof(behavior))) return false;
        snprintf(out->behavior_id,sizeof(out->behavior_id),"%s",behavior);
    }
    if (strstr(out->mover,"##id##")) {
        char mover[64];
        if (!sc2_expand_ammo_mover(out->mover,id,mover,sizeof(mover))) return false;
        snprintf(out->mover,sizeof(out->mover),"%s",mover);
    }
    if (!sc2_compile_effect_validators(id,out,diagnostic)) return false;
    if (out->kind==SC2_COMBAT_LAUNCH_MISSILE && out->ammo_unit_present && *out->ammo_unit &&
        !out->ammo_unit_generated && !sc2_catalog_unit(sc2_persistent_catalog,out->ammo_unit)) {
        fprintf(stderr,"SC2 launch effect '%s': explicitly authored AmmoUnit '%s' is absent\n",id,out->ammo_unit);
        return false;
    }
    if (out->kind==SC2_COMBAT_DAMAGE || out->kind==SC2_COMBAT_SET) {
        sc2CatalogDamage_t resolved={0};
        if (!sc2_resolve_effect(id,&resolved,0)) return false;
        FOR_LOOP(i,SC2_DAMAGE_VALIDATORS) if (*resolved.validators[i]) {
            sc2CatalogValidator_t const *validator=NULL;
            FOR_LOOP(j,sc2_persistent_catalog->validators_count)
                if (!strcmp(sc2_persistent_catalog->validators[j].id,resolved.validators[i])) { validator=&sc2_persistent_catalog->validators[j]; break; }
            if (validator && validator->filter_validator) {
                sc2DamageEffect_t filter={0};
                if (!sc2_damage_filter(validator->filters,&filter)) return false;
                if (!strcmp(validator->which,"Caster")) {
                    out->source_required|=filter.required; out->source_excluded|=filter.excluded;
                } else {
                    out->primary_required|=filter.required; out->primary_excluded|=filter.excluded;
                }
            } else if (validator && validator->supported && !strcmp(validator->field,"Radius") &&
                       (!*validator->which || !strcmp(validator->which,"Target"))) {
                static cstring_t const ops[]={"LT","LE","EQ","NE","GE","GT"};
                int op=-1;
                FOR_LOOP(j,SC2_ARRAY_LEN(ops)) if (!strcmp(validator->compare,ops[j])) op=(int)j;
                if (op<0 || out->radius_test_count>=SC2_DAMAGE_VALIDATORS) return false;
                out->radius_tests[out->radius_test_count++]=(sc2RadiusTest_t){validator->value,(uint8_t)op};
            } else if (!validator || !validator->supported) return false;
        }
        if (out->kind==SC2_COMBAT_DAMAGE) {
            sc2WeaponPresentation_t compiled={0};
            if (!sc2_compile_effect(id,&compiled,NULL,0,0) || !compiled.effect_count) return false;
            out->damage=compiled.effects[0];
        }
    }
    if (out->kind==SC2_COMBAT_LAUNCH_MISSILE) {
        bool has_impact=false;
        FOR_LOOP(i,out->link_count) if (out->links[i].role==SC2_COMBAT_LINK_IMPACT && *out->links[i].id) has_impact=true;
        out->impact_optional=!has_impact;
        for (uint32_t i=0;i<out->mover_count;i++) if (*out->movers[i].link) {
            char expanded[64];
            if (!sc2_expand_ammo_mover(out->movers[i].link,id,expanded,sizeof(expanded)) ||
                !sc2_resolve_mover_speed(expanded,&out->movers[i].speed,&out->movers[i].flight_time,
                                         &out->movers[i].gravity,&out->movers[i].driver,
                                         (cstring_t[SC2_MAX_CATALOG_PARENT_DEPTH]){0},0) ||
                (out->movers[i].speed<=0 && !(out->movers[i].driver==SC2_COMBAT_MOVER_BALLISTIC && out->movers[i].flight_time>0))) {
                fprintf(stderr,"SC2 launch effect '%s': configured mover '%s' has no positive speed or ballistic FlightTime\n",id,expanded);
                return false;
            }
        }
        if (out->speed<=0) {
            char mover_name[64]={0},expanded[64];
            if (*out->mover) snprintf(mover_name,sizeof(mover_name),"%s",out->mover);
            else if (*out->ammo_unit && !sc2_resolve_unit_mover(out->ammo_unit,mover_name,sizeof(mover_name),0)) {
                fprintf(stderr,"SC2 launch effect '%s': ammo unit '%s' has no resolved mover\n",id,out->ammo_unit); return false;
            }
            if (!*mover_name) { fprintf(stderr,"SC2 launch effect '%s': no mover or positive speed\n",id); return false; }
            cstring_t token=*out->ammo_unit ? out->ammo_unit : id;
            if (!sc2_expand_ammo_mover(mover_name,token,expanded,sizeof(expanded))) return false;
            cstring_t ancestors[SC2_MAX_CATALOG_PARENT_DEPTH]={0};
            if (!sc2_resolve_mover_speed(expanded,&out->speed,&out->flight_time,&out->gravity,&out->mover_driver,ancestors,0) ||
                (out->speed<=0 && !(out->mover_driver==SC2_COMBAT_MOVER_BALLISTIC && out->flight_time>0))) {
                fprintf(stderr,"SC2 launch effect '%s': mover '%s' has no positive speed or ballistic FlightTime\n",id,expanded); return false;
            }
        }
        bool configured_mover=false;
        FOR_LOOP(i,out->mover_count) if (*out->movers[i].link) configured_mover=true;
        bool has_finish=false;
        FOR_LOOP(i,out->link_count) if (out->links[i].role==SC2_COMBAT_LINK_FINAL && *out->links[i].id) has_finish=true;
        if (out->ammo_unit_generated && !sc2_catalog_unit(sc2_persistent_catalog,out->ammo_unit) &&
            (!out->validate_weapon_present || out->validate_weapon || !configured_mover || !has_finish)) {
            fprintf(stderr,"SC2 launch effect '%s': generated AmmoUnit '%s' is absent without the authored no-weapon mover/finish path (validate=%u movers=%u impact=%u finish=%u)\n",id,out->ammo_unit,out->validate_weapon?1u:0u,out->mover_count,has_impact?1u:0u,has_finish?1u:0u);
            return false;
        }
    }
    return true;
}
