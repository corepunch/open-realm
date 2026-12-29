#ifndef SC2_TECH_CATALOG_PARSE_H
#define SC2_TECH_CATALOG_PARSE_H

enum {
    SC2_ABIL_PEON_MAINTAINED = 1u<<0, SC2_ABIL_PEON_HIDE = 1u<<1,
    SC2_ABIL_PEON_KILL_FINISH = 1u<<2, SC2_ABIL_KILL_ON_CANCEL = 1u<<3,
    SC2_ABIL_KILL_ON_FINISH = 1u<<4, SC2_ABIL_REFUND_MINERALS = 1u<<5,
    SC2_ABIL_REFUND_VESPENE = 1u<<6, SC2_ABIL_MORPH_UNIT = 1u<<7,
    SC2_ABIL_ACTIVITY = 1u<<8, SC2_ABIL_QUEUE_SIZE = 1u<<9, SC2_ABIL_ENERGY_COST = 1u<<10,
    SC2_INFO_OUTPUTS = 1u<<0, SC2_INFO_UPGRADE = 1u<<1,
    SC2_INFO_DURATION = 1u<<2, SC2_INFO_MINERALS = 1u<<3,
    SC2_INFO_VESPENE = 1u<<4, SC2_INFO_BUTTON = 1u<<5,
    SC2_INFO_BUTTON_STATE = 1u<<6, SC2_INFO_REQUIREMENTS = 1u<<7,
    SC2_CMD_BUTTON = 1u<<0, SC2_CMD_BUTTON_STATE = 1u<<1,
    SC2_CMD_REQUIREMENTS = 1u<<2
};
enum { SC2_MAG_EXTERNAL=1u<<0, SC2_MAG_AUTO_BUILD=1u<<1, SC2_MAG_AUTO_BUILD_ON=1u<<2, SC2_MAG_LEASH_RETARGET=1u<<3 };

static int sc2_tech_resource_index(cstring_t name) {
    if (sc2_streqi(name,"Minerals")) return SC2_TECH_RESOURCE_MINERALS;
    if (sc2_streqi(name,"Vespene")) return SC2_TECH_RESOURCE_VESPENE;
    if (sc2_streqi(name,"Terrazine")) return SC2_TECH_RESOURCE_TERRAZINE;
    if (sc2_streqi(name,"Custom")) return SC2_TECH_RESOURCE_CUSTOM;
    return -1;
}
static uint32_t sc2_tech_string_intern(sc2Catalog_t *catalog,cstring_t value) {
    if (!value || !*value) return 0;
    FOR_LOOP(i,catalog->tech_strings_count) if (!strcasecmp(catalog->tech_strings[i],value)) return i+1;
    if (catalog->tech_strings_count==catalog->tech_strings_capacity) {
        uint32_t capacity=catalog->tech_strings_capacity ? catalog->tech_strings_capacity*2 : 128;
        void *memory=realloc(catalog->tech_strings,(size_t)capacity*sizeof(*catalog->tech_strings));
        if (!memory) return 0;
        catalog->tech_strings=memory; catalog->tech_strings_capacity=capacity;
    }
    size_t len=strlen(value)+1;
    char *copy=malloc(len);
    if (!copy) return 0;
    memcpy(copy,value,len);
    catalog->tech_strings[catalog->tech_strings_count++]=copy;
    return catalog->tech_strings_count;
}

static sc2CatalogResourceBehavior_t *sc2_catalog_resource_behavior(sc2Catalog_t *catalog, cstring_t id) {
    FOR_LOOP(i,catalog->resource_behaviors_count)
        if (!strcasecmp(catalog->resource_behaviors[i].value.id,id)) return &catalog->resource_behaviors[i];
    if (catalog->resource_behaviors_count==catalog->resource_behaviors_capacity) {
        uint32_t capacity=catalog->resource_behaviors_capacity ? catalog->resource_behaviors_capacity*2 : 32;
        void *memory=realloc(catalog->resource_behaviors,(size_t)capacity*sizeof(*catalog->resource_behaviors));
        if (!memory) return NULL;
        catalog->resource_behaviors=memory;
        catalog->resource_behaviors_capacity=capacity;
    }
    sc2CatalogResourceBehavior_t *row=&catalog->resource_behaviors[catalog->resource_behaviors_count++];
    memset(row,0,sizeof(*row)); snprintf(row->value.id,sizeof(row->value.id),"%s",id);
    row->source_root_index=catalog->current_source_root_index;
    return row;
}
static sc2CatalogHarvest_t *sc2_catalog_harvest(sc2Catalog_t *catalog, cstring_t id) {
    FOR_LOOP(i,catalog->harvest_abilities_count)
        if (!strcasecmp(catalog->harvest_abilities[i].value.ability_id,id)) return &catalog->harvest_abilities[i];
    if (catalog->harvest_abilities_count==catalog->harvest_abilities_capacity) {
        uint32_t capacity=catalog->harvest_abilities_capacity ? catalog->harvest_abilities_capacity*2 : 16;
        void *memory=realloc(catalog->harvest_abilities,(size_t)capacity*sizeof(*catalog->harvest_abilities));
        if (!memory) return NULL;
        catalog->harvest_abilities=memory;
        catalog->harvest_abilities_capacity=capacity;
    }
    sc2CatalogHarvest_t *row=&catalog->harvest_abilities[catalog->harvest_abilities_count++];
    memset(row,0,sizeof(*row)); snprintf(row->value.ability_id,sizeof(row->value.ability_id),"%s",id);
    row->source_root_index=catalog->current_source_root_index;
    return row;
}
static void sc2_parse_resource_behavior_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root=doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        char id[SC2_TECH_ID_LEN];
        if (node->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)node->name,"CBehaviorResource") ||
            !sc2_xml_attr(node,"id",id,sizeof(id))) continue;
        sc2CatalogResourceBehavior_t *row=sc2_catalog_resource_behavior(catalog,id);
        if (!row) continue;
        sc2_xml_attr(node,"parent",row->parent,sizeof(row->parent));
        row->source_root_index=catalog->current_source_root_index;
        for (xmlNode *child=node->children;child;child=child->next) {
            char value[128];
            if (child->type!=XML_ELEMENT_NODE || !sc2_xml_attr(child,"value",value,sizeof(value))) continue;
            sc2TechResourceBehavior_t *out=&row->value;
            if (sc2_streqi((cstring_t)child->name,"Capacity")) { out->capacity=strtof(value,NULL); out->value_mask|=SC2_TECH_RESOURCE_CAPACITY; }
            else if (sc2_streqi((cstring_t)child->name,"Contents")) { out->contents=strtof(value,NULL); out->value_mask|=SC2_TECH_RESOURCE_CONTENTS; }
            else if (sc2_streqi((cstring_t)child->name,"HarvestTime")) { out->harvest_time=strtof(value,NULL); out->value_mask|=SC2_TECH_RESOURCE_HARVEST_TIME; }
            else if (sc2_streqi((cstring_t)child->name,"HarvestAmount")) { out->harvest_amount=strtof(value,NULL); out->value_mask|=SC2_TECH_RESOURCE_HARVEST_AMOUNT; }
            else if (sc2_streqi((cstring_t)child->name,"ReturnDelay")) { out->return_delay=strtof(value,NULL); out->value_mask|=SC2_TECH_RESOURCE_RETURN_DELAY; }
            else if (sc2_streqi((cstring_t)child->name,"IdealHarvesters")) { out->ideal_harvester_count=strtof(value,NULL); out->value_mask|=SC2_TECH_RESOURCE_IDEAL_HARVESTERS; }
            else if (sc2_streqi((cstring_t)child->name,"EnabledSearchRadius")) { out->enabled_search_radius=strtof(value,NULL); out->value_mask|=SC2_TECH_RESOURCE_ENABLED_SEARCH_RADIUS; }
            else if (sc2_streqi((cstring_t)child->name,"CarryResourceBehavior")) { snprintf(out->carry_resource_behavior,sizeof(out->carry_resource_behavior),"%s",value); out->value_mask|=SC2_TECH_RESOURCE_CARRY_BEHAVIOR; }
            else if (sc2_streqi((cstring_t)child->name,"RequiredAlliance")) { snprintf(out->required_alliance,sizeof(out->required_alliance),"%s",value); out->value_mask|=SC2_TECH_RESOURCE_REQUIRED_ALLIANCE; }
            else if (sc2_streqi((cstring_t)child->name,"EnabledSearchFilters")) { snprintf(out->enabled_search_filters,sizeof(out->enabled_search_filters),"%s",value); out->value_mask|=SC2_TECH_RESOURCE_ENABLED_SEARCH_FILTERS; }
            else if (sc2_streqi((cstring_t)child->name,"RemoveWhenEmpty")) { out->remove_when_empty=atoi(value)!=0; out->value_mask|=SC2_TECH_RESOURCE_REMOVE_WHEN_EMPTY; }
            else if (sc2_streqi((cstring_t)child->name,"HideHarvester")) { out->hide_harvesters=atoi(value)!=0; out->value_mask|=SC2_TECH_RESOURCE_HIDE_HARVESTERS; }
            else if (sc2_streqi((cstring_t)child->name,"Flags")) {
                char flag[SC2_TECH_SLOT_LEN];
                if (!sc2_xml_attr(child,"index",flag,sizeof(flag))) continue;
                if (sc2_streqi(flag,"RemoveWhenEmpty")) { out->remove_when_empty=atoi(value)!=0; out->value_mask|=SC2_TECH_RESOURCE_REMOVE_WHEN_EMPTY; }
                else if (sc2_streqi(flag,"HideHarvesters") || sc2_streqi(flag,"HideHarvester")) {
                    out->hide_harvesters=atoi(value)!=0; out->value_mask|=SC2_TECH_RESOURCE_HIDE_HARVESTERS;
                }
            }
        }
    }
}
static void sc2_parse_harvest_ability_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root=doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        char id[SC2_TECH_ID_LEN];
        if (node->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)node->name,"CAbilHarvest")) continue;
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
            char is_default[8];
            if (!sc2_xml_attr(node,"default",is_default,sizeof(is_default)) || !atoi(is_default)) continue;
            snprintf(id,sizeof(id),"$CAbilHarvest");
        }
        sc2CatalogHarvest_t *row=sc2_catalog_harvest(catalog,id);
        if (!row) continue;
        if (sc2_xml_attr(node,"parent",row->parent,sizeof(row->parent))==false && !row->parent[0] && strcmp(id,"$CAbilHarvest"))
            snprintf(row->parent,sizeof(row->parent),"$CAbilHarvest");
        row->source_root_index=catalog->current_source_root_index;
        for (xmlNode *child=node->children;child;child=child->next) {
            char index[64],value[128];
            if (child->type!=XML_ELEMENT_NODE || !sc2_xml_attr(child,"value",value,sizeof(value))) continue;
            sc2TechHarvestInfo_t *out=&row->value;
            if (sc2_streqi((cstring_t)child->name,"Range")) { out->range=strtof(value,NULL); out->value_mask|=SC2_TECH_HARVEST_RANGE; }
            else if (sc2_streqi((cstring_t)child->name,"AcquireRadius")) { out->acquire_radius=strtof(value,NULL); out->value_mask|=SC2_TECH_HARVEST_ACQUIRE_RADIUS; }
            else if (sc2_xml_attr(child,"index",index,sizeof(index))) {
                int resource=sc2_tech_resource_index(index); if (resource<0) continue;
                uint32_t bit=1u<<resource;
                if (sc2_streqi((cstring_t)child->name,"ResourceAllowed")) {
                    out->resource_allowed_present_mask|=bit; out->resource_allowed[resource]=atoi(value)!=0;
                    if (atoi(value)) out->resource_allowed_mask|=bit; else out->resource_allowed_mask&=~bit;
                    out->value_mask|=SC2_TECH_HARVEST_ALLOWED;
                } else if (sc2_streqi((cstring_t)child->name,"ResourceAcquire")) {
                    out->resource_acquire_present_mask|=bit; if (atoi(value)) out->resource_acquire_mask|=bit; else out->resource_acquire_mask&=~bit;
                    out->value_mask|=SC2_TECH_HARVEST_ACQUIRE;
                } else if (sc2_streqi((cstring_t)child->name,"ResourceDestroy")) {
                    out->resource_destroy_present_mask|=bit; if (atoi(value)) out->resource_destroy_mask|=bit; else out->resource_destroy_mask&=~bit;
                    out->value_mask|=SC2_TECH_HARVEST_DESTROY;
                } else if (sc2_streqi((cstring_t)child->name,"ResourceAmountMultiplier")) {
                    out->resource_amount_multiplier_present_mask|=bit; out->resource_amount_multiplier[resource]=strtof(value,NULL);
                    out->value_mask|=SC2_TECH_HARVEST_AMOUNT_MULTIPLIER;
                } else if (sc2_streqi((cstring_t)child->name,"ResourceTimeMultiplier")) {
                    out->resource_time_multiplier_present_mask|=bit; out->resource_time_multiplier[resource]=strtof(value,NULL);
                    out->value_mask|=SC2_TECH_HARVEST_TIME_MULTIPLIER;
                } else if (sc2_streqi((cstring_t)child->name,"ResourceAmountRequest")) {
                    out->resource_amount_request_present_mask|=bit; out->resource_amount_request[resource]=strtof(value,NULL);
                    out->value_mask|=SC2_TECH_HARVEST_AMOUNT_REQUEST;
                }
            }
        }
    }
}

static sc2CatalogRequirement_t *sc2_catalog_requirement_root(sc2Catalog_t *catalog,cstring_t id,
                                                              sc2TechRequirementKind_t kind,cstring_t node_id) {
    uint32_t node_name=sc2_tech_string_intern(catalog,node_id);
    FOR_LOOP(i,catalog->requirements_count) {
        sc2CatalogRequirement_t *row=&catalog->requirements[i];
        if (row->value.kind==kind && !strcasecmp(row->value.id,id) && row->node_name==node_name) return row;
    }
    if (catalog->requirements_count==catalog->requirements_capacity) {
        uint32_t capacity=catalog->requirements_capacity ? catalog->requirements_capacity*2 : 32;
        void *memory=realloc(catalog->requirements,(size_t)capacity*sizeof(*catalog->requirements));
        if (!memory) return NULL;
        catalog->requirements=memory; catalog->requirements_capacity=capacity;
    }
    sc2CatalogRequirement_t *row=&catalog->requirements[catalog->requirements_count++];
    memset(row,0,sizeof(*row)); row->value.kind=kind;
    snprintf(row->value.id,sizeof(row->value.id),"%s",id);
    row->node_name=node_name;
    return row;
}
static sc2CatalogReqNode_t *sc2_catalog_requirement_node(sc2Catalog_t *catalog,cstring_t id) {
    uint32_t name=sc2_tech_string_intern(catalog,id);
    FOR_LOOP(i,catalog->requirement_nodes_count)
        if (catalog->requirement_nodes[i].name==name) return &catalog->requirement_nodes[i];
    if (catalog->requirement_nodes_count==catalog->requirement_nodes_capacity) {
        uint32_t capacity=catalog->requirement_nodes_capacity ? catalog->requirement_nodes_capacity*2 : 64;
        void *memory=realloc(catalog->requirement_nodes,(size_t)capacity*sizeof(*catalog->requirement_nodes));
        if (!memory) return NULL;
        catalog->requirement_nodes=memory; catalog->requirement_nodes_capacity=capacity;
    }
    uint32_t index=catalog->requirement_nodes_count++;
    sc2CatalogReqNode_t *row=&catalog->requirement_nodes[index];
    memset(row,0,sizeof(*row)); row->name=name;
    row->value.id=index+1;
    return row;
}
static sc2TechCompare_t sc2_tech_compare_for_class(cstring_t tag) {
    cstring_t suffix=strcasestr(tag,"CRequirement");
    if (!suffix) return SC2_TECH_COMPARE_NONE;
    suffix+=strlen("CRequirement");
    if (!strncasecmp(suffix,"Node",4)) suffix+=4;
    if (!strcasecmp(suffix,"Eq")) return SC2_TECH_COMPARE_EQ;
    if (!strcasecmp(suffix,"Ne")) return SC2_TECH_COMPARE_NE;
    if (!strcasecmp(suffix,"Le")) return SC2_TECH_COMPARE_LE;
    if (!strcasecmp(suffix,"Lt")) return SC2_TECH_COMPARE_LT;
    if (!strcasecmp(suffix,"Ge")) return SC2_TECH_COMPARE_GE;
    if (!strcasecmp(suffix,"Gt")) return SC2_TECH_COMPARE_GT;
    return SC2_TECH_COMPARE_NONE;
}
static void sc2_parse_requirement_data_doc(sc2Catalog_t *catalog,xmlDoc *doc) {
    xmlNode *root=doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        char id[SC2_TECH_ID_LEN];
        if (node->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)node->name,"CRequirement") ||
            !sc2_xml_attr(node,"id",id,sizeof(id))) continue;
        for (xmlNode *child=node->children;child;child=child->next) {
            char kind_name[32],link[256],removed[8];
            if (child->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)child->name,"NodeArray")) continue;
            if (!sc2_xml_attr(child,"index",kind_name,sizeof(kind_name))) continue;
            if (!sc2_streqi(kind_name,"Use") && !sc2_streqi(kind_name,"Show")) continue;
            if (!sc2_xml_attr(child,"Link",link,sizeof(link)) && !sc2_xml_attr(child,"link",link,sizeof(link))) link[0]='\0';
            bool is_removed=sc2_xml_attr(child,"removed",removed,sizeof(removed)) && atoi(removed)!=0;
            sc2TechRequirementKind_t kind=sc2_streqi(kind_name,"Use") ? SC2_TECH_REQ_USE : SC2_TECH_REQ_SHOW;
            sc2CatalogRequirement_t *row=sc2_catalog_requirement_root(catalog,id,kind,link);
            if (row) { row->value.present=!is_removed && link[0]; row->value.unresolved=!is_removed && !link[0]; }
        }
    }
}
static void sc2_parse_requirement_node_data_doc(sc2Catalog_t *catalog,xmlDoc *doc) {
    xmlNode *root=doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        char id[256]; cstring_t tag=(cstring_t)node->name;
        if (node->type!=XML_ELEMENT_NODE || !sc2_contains_i(tag,"CRequirement") ||
            !sc2_xml_attr(node,"id",id,sizeof(id))) continue;
        sc2CatalogReqNode_t *row=sc2_catalog_requirement_node(catalog,id);
        if (!row) continue;
        sc2TechReqNode_t *out=&row->value;
        if (sc2_contains_i(tag,"CRequirementAnd")) out->kind=SC2_TECH_NODE_AND;
        else if (sc2_contains_i(tag,"CRequirementOr")) out->kind=SC2_TECH_NODE_OR;
        else if (sc2_contains_i(tag,"CRequirementNot")) out->kind=SC2_TECH_NODE_NOT;
        else if (sc2_contains_i(tag,"CRequirementCountUnit")) out->kind=SC2_TECH_NODE_COUNT_UNIT;
        else if (sc2_contains_i(tag,"CRequirementCountUpgrade")) out->kind=SC2_TECH_NODE_COUNT_UPGRADE;
        else if (sc2_contains_i(tag,"CRequirementAllowUnit")) out->kind=SC2_TECH_NODE_ALLOW_UNIT;
        else if (sc2_contains_i(tag,"CRequirementConst")) out->kind=SC2_TECH_NODE_LITERAL;
        else if ((out->compare=sc2_tech_compare_for_class(tag))!=SC2_TECH_COMPARE_NONE) out->kind=SC2_TECH_NODE_COMPARE;
        else { out->kind=SC2_TECH_NODE_UNINTERPRETED; out->unresolved=false; }
        for (xmlNode *child=node->children;child;child=child->next) {
            char value[256],index[16];
            if (child->type!=XML_ELEMENT_NODE) continue;
            if (sc2_parse_xml_child_field(out,sc2_tech_requirement_node_fields,SC2_ARRAY_LEN(sc2_tech_requirement_node_fields),child,"value")) {
                if (sc2_streqi((cstring_t)child->name,"Value")) out->has_value=true;
                continue;
            }
            if (sc2_streqi((cstring_t)child->name,"OperandArray") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                uint32_t at=0;
                while (at<SC2_ARRAY_LEN(row->child_names) && (row->child_mask&(1u<<at))) at++;
                if (sc2_xml_attr(child,"index",index,sizeof(index))) { int parsed=atoi(index); if (parsed>=0 && parsed<8) at=(uint32_t)parsed; }
                if (at>=SC2_ARRAY_LEN(row->child_names)) { row->child_overflow=true; out->unresolved=true; continue; }
                uint32_t name=sc2_tech_string_intern(catalog,value);
                if (!(row->child_mask&(1u<<at))) row->child_count++;
                row->child_mask|=1u<<at; row->child_names[at]=name;
            } else if (sc2_streqi((cstring_t)child->name,"Count")) {
                char unlock[SC2_TECH_ID_LEN];
                sc2_xml_attr(child,"Link",out->link,sizeof(out->link));
                sc2_xml_attr(child,"State",out->state,sizeof(out->state));
                if (sc2_xml_attr(child,"Unlock",unlock,sizeof(unlock))) snprintf(out->unlock,sizeof(out->unlock),"%s",unlock);
            } else if (sc2_streqi((cstring_t)child->name,"Link") && sc2_xml_attr(child,"value",value,sizeof(value)))
                snprintf(out->link,sizeof(out->link),"%s",value);
            else if (sc2_streqi((cstring_t)child->name,"Value") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                out->value=strtof(value,NULL); out->has_value=true;
            }
        }
        if (out->kind==SC2_TECH_NODE_LITERAL && !out->has_value && row->name && row->name<=catalog->tech_strings_count) {
            char *end=NULL;
            float literal=strtof(catalog->tech_strings[row->name-1],&end);
            if (end && !*end) { out->value=literal; out->has_value=true; }
        }
    }
}
static void sc2_parse_upgrade_data_doc(sc2Catalog_t *catalog,xmlDoc *doc) {
    xmlNode *root=doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        char id[SC2_TECH_ID_LEN],parent[SC2_TECH_ID_LEN],value[32];
        bool is_default=false;
        if (node->type!=XML_ELEMENT_NODE || !sc2_contains_i((cstring_t)node->name,"CUpgrade")) continue;
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
            char def[8]; if (!sc2_xml_attr(node,"default",def,sizeof(def)) || !atoi(def)) continue;
            snprintf(id,sizeof(id),"$CUpgrade"); is_default=true;
        }
        sc2CatalogUpgrade_t *row=NULL;
        FOR_LOOP(i,catalog->upgrades_count) if (!strcasecmp(catalog->upgrades[i].id,id)) { row=&catalog->upgrades[i]; break; }
        if (!row) {
            if (catalog->upgrades_count==catalog->upgrades_capacity) {
                uint32_t capacity=catalog->upgrades_capacity ? catalog->upgrades_capacity*2 : 32;
                void *memory=realloc(catalog->upgrades,(size_t)capacity*sizeof(*catalog->upgrades));
                if (!memory) continue;
                catalog->upgrades=memory; catalog->upgrades_capacity=capacity;
            }
            row=&catalog->upgrades[catalog->upgrades_count++]; memset(row,0,sizeof(*row));
            snprintf(row->id,sizeof(row->id),"%s",id);
        }
        if (sc2_xml_attr(node,"parent",parent,sizeof(parent))) snprintf(row->parent,sizeof(row->parent),"%s",parent);
        else if (!is_default && !row->parent[0]) snprintf(row->parent,sizeof(row->parent),"$CUpgrade");
        row->source_root_index=catalog->current_source_root_index;
        for (xmlNode *child=node->children;child;child=child->next) {
            if (child->type==XML_ELEMENT_NODE && sc2_streqi((cstring_t)child->name,"MaxLevel") &&
                sc2_xml_attr(child,"value",value,sizeof(value))) {
                row->max_level=(uint32_t)MAX(0,atoi(value)); row->value_mask|=SC2_TECH_VALUE_MAX_LEVEL;
            }
        }
    }
}

static uint32_t sc2_catalog_requirement_node_id(sc2Catalog_t const *catalog,uint32_t name) {
    FOR_LOOP(i,catalog->requirement_nodes_count)
        if (catalog->requirement_nodes[i].name==name) return i+1;
    return 0;
}
static bool sc2_finalize_requirement_catalog(sc2Catalog_t *catalog) {
    free(catalog->requirement_children);
    catalog->requirement_children=NULL; catalog->requirement_children_count=0; catalog->requirement_children_capacity=0;
    for (uint32_t i=0;i<catalog->requirement_nodes_count;i++) {
        sc2CatalogReqNode_t *row=&catalog->requirement_nodes[i];
        row->value.first_child=catalog->requirement_children_count;
        row->value.child_count=0;
        if (row->child_overflow) row->value.unresolved=true;
        for (uint32_t c=0;c<SC2_ARRAY_LEN(row->child_names);c++) {
            if (!(row->child_mask&(1u<<c))) continue;
            if (catalog->requirement_children_count==catalog->requirement_children_capacity) {
                uint32_t capacity=catalog->requirement_children_capacity ? catalog->requirement_children_capacity*2 : 64;
                void *memory=realloc(catalog->requirement_children,(size_t)capacity*sizeof(*catalog->requirement_children));
                if (!memory) return false;
                catalog->requirement_children=memory; catalog->requirement_children_capacity=capacity;
            }
            uint32_t child_id=sc2_catalog_requirement_node_id(catalog,row->child_names[c]);
            catalog->requirement_children[catalog->requirement_children_count++]=child_id;
            if (!child_id) row->value.unresolved=true;
            row->value.child_count++;
        }
        row->value.first_alias=0; row->value.alias_count=0;
    }
    for (uint32_t i=0;i<catalog->requirements_count;i++) {
        sc2CatalogRequirement_t *row=&catalog->requirements[i];
        if (!row->value.present) continue;
        row->value.root_node=sc2_catalog_requirement_node_id(catalog,row->node_name);
        if (!row->value.root_node) row->value.unresolved=true;
    }
    return true;
}

static sc2CatalogAbility_t *sc2_catalog_ability_get(sc2Catalog_t *catalog,cstring_t id,cstring_t class_name,bool create) {
    FOR_LOOP(i,catalog->abilities_count) if (!strcasecmp(catalog->abilities[i].id,id)) {
        if (class_name && *class_name) snprintf(catalog->abilities[i].class_name,sizeof(catalog->abilities[i].class_name),"%s",class_name);
        return &catalog->abilities[i];
    }
    if (!create) return NULL;
    if (catalog->abilities_count==catalog->abilities_capacity) {
        uint32_t capacity=catalog->abilities_capacity ? catalog->abilities_capacity*2 : 64;
        void *memory=realloc(catalog->abilities,(size_t)capacity*sizeof(*catalog->abilities));
        if (!memory) return NULL;
        catalog->abilities=memory; catalog->abilities_capacity=capacity;
    }
    sc2CatalogAbility_t *row=&catalog->abilities[catalog->abilities_count++];
    memset(row,0,sizeof(*row)); snprintf(row->id,sizeof(row->id),"%s",id);
    if (class_name) snprintf(row->class_name,sizeof(row->class_name),"%s",class_name);
    return row;
}
static uint32_t sc2_catalog_ability_index(sc2Catalog_t const *catalog,cstring_t id) {
    FOR_LOOP(i,catalog->abilities_count) if (!strcasecmp(catalog->abilities[i].id,id)) return i;
    return UINT32_MAX;
}
static sc2CatalogAbilityInfo_t *sc2_catalog_ability_info_get(sc2Catalog_t *catalog,uint32_t ability_index,cstring_t slot) {
    FOR_LOOP(i,catalog->ability_infos_count) if (catalog->ability_infos[i].ability_index==ability_index && !strcasecmp(catalog->ability_infos[i].slot,slot)) return &catalog->ability_infos[i];
    if (catalog->ability_infos_count==catalog->ability_infos_capacity) {
        uint32_t capacity=catalog->ability_infos_capacity ? catalog->ability_infos_capacity*2 : 128;
        void *memory=realloc(catalog->ability_infos,(size_t)capacity*sizeof(*catalog->ability_infos));
        if (!memory) return NULL;
        catalog->ability_infos=memory; catalog->ability_infos_capacity=capacity;
    }
    sc2CatalogAbilityInfo_t *row=&catalog->ability_infos[catalog->ability_infos_count++];
    memset(row,0,sizeof(*row)); row->ability_index=ability_index; snprintf(row->slot,sizeof(row->slot),"%s",slot);
    return row;
}
static sc2CatalogAbilityCommand_t *sc2_catalog_ability_command_get(sc2Catalog_t *catalog,uint32_t ability_index,cstring_t slot) {
    FOR_LOOP(i,catalog->ability_commands_count) if (catalog->ability_commands[i].ability_index==ability_index && !strcasecmp(catalog->ability_commands[i].slot,slot)) return &catalog->ability_commands[i];
    if (catalog->ability_commands_count==catalog->ability_commands_capacity) {
        uint32_t capacity=catalog->ability_commands_capacity ? catalog->ability_commands_capacity*2 : 64;
        void *memory=realloc(catalog->ability_commands,(size_t)capacity*sizeof(*catalog->ability_commands));
        if (!memory) return NULL;
        catalog->ability_commands=memory; catalog->ability_commands_capacity=capacity;
    }
    sc2CatalogAbilityCommand_t *row=&catalog->ability_commands[catalog->ability_commands_count++];
    memset(row,0,sizeof(*row)); row->ability_index=ability_index; snprintf(row->slot,sizeof(row->slot),"%s",slot);
    return row;
}
static bool sc2_catalog_ability_behavior_add(sc2Catalog_t *catalog,uint32_t ability_index,cstring_t behavior) {
    FOR_LOOP(i,catalog->ability_behavior_links_count)
        if (catalog->ability_behavior_links[i].ability_index==ability_index && !strcasecmp(catalog->ability_behavior_links[i].behavior,behavior)) return true;
    if (catalog->ability_behavior_links_count==catalog->ability_behavior_links_capacity) {
        uint32_t capacity=catalog->ability_behavior_links_capacity ? catalog->ability_behavior_links_capacity*2 : 32;
        if (capacity>4096) return false;
        void *memory=realloc(catalog->ability_behavior_links,(size_t)capacity*sizeof(*catalog->ability_behavior_links));
        if (!memory) return false;
        catalog->ability_behavior_links=memory; catalog->ability_behavior_links_capacity=capacity;
    }
    sc2CatalogAbilityBehavior_t *row=&catalog->ability_behavior_links[catalog->ability_behavior_links_count++];
    row->ability_index=ability_index; snprintf(row->behavior,sizeof(row->behavior),"%s",behavior);
    return true;
}
static void sc2_catalog_ability_slot_set(sc2Catalog_t *catalog,cstring_t class_name,cstring_t slot,uint32_t command_index) {
    FOR_LOOP(i,catalog->ability_slots_count) if (!strcasecmp(catalog->ability_slots[i].class_name,class_name) && !strcasecmp(catalog->ability_slots[i].slot,slot)) {
        catalog->ability_slots[i].command_index=command_index; return;
    }
    if (catalog->ability_slots_count==catalog->ability_slots_capacity) {
        uint32_t capacity=catalog->ability_slots_capacity ? catalog->ability_slots_capacity*2 : 64;
        void *memory=realloc(catalog->ability_slots,(size_t)capacity*sizeof(*catalog->ability_slots));
        if (!memory) return;
        catalog->ability_slots=memory; catalog->ability_slots_capacity=capacity;
    }
    sc2CatalogAbilitySlot_t *row=&catalog->ability_slots[catalog->ability_slots_count++];
    snprintf(row->class_name,sizeof(row->class_name),"%s",class_name);
    snprintf(row->slot,sizeof(row->slot),"%s",slot); row->command_index=command_index;
}
static bool sc2_catalog_add_requirement_name(char reqs[8][SC2_TECH_ID_LEN],uint8_t *count,cstring_t raw) {
    *count=0;
    char copy[256]; snprintf(copy,sizeof(copy),"%s",raw ? raw : "");
    for (char *part=strtok(copy,",;");part;part=strtok(NULL,",;")) {
        while (*part==' ' || *part=='\t') part++;
        if (!*part) continue;
        bool exists=false;
        for (uint32_t i=0;i<*count;i++) if (!strcasecmp(reqs[i],part)) exists=true;
        if (exists) continue;
        if (*count>=8) return false;
        snprintf(reqs[*count],SC2_TECH_ID_LEN,"%s",part); (*count)++;
    }
    return true;
}
static bool sc2_catalog_info_array_slot(xmlNode *child,char slot[SC2_TECH_SLOT_LEN],uint32_t *unindexed) {
    if (sc2_xml_attr(child,"index",slot,SC2_TECH_SLOT_LEN)) return true;
    /* Some morph records carry parallel SectionArray/DurationArray data without an index. */
    snprintf(slot,SC2_TECH_SLOT_LEN,"$unindexed%u",(*unindexed)++);
    return true;
}
static sc2XmlField_t const sc2_abil_info_fields[] = {
    SC2_STRUCT_XML_STRING_FIELD(sc2CatalogAbilityInfo_t,"Upgrade",upgrade_id),
    SC2_STRUCT_XML_FIELD(sc2CatalogAbilityInfo_t,"Time",duration,SC2_XML_FIELD_FLOAT),
};
static bool sc2_parse_abil_info_scalar(sc2CatalogAbilityInfo_t *info,cstring_t name,cstring_t value) {
    if (!sc2_parse_xml_field(info,sc2_abil_info_fields,SC2_ARRAY_LEN(sc2_abil_info_fields),name,value)) return false;
    if (sc2_streqi(name,"Upgrade")) info->fields|=SC2_INFO_UPGRADE;
    if (sc2_streqi(name,"Time")) info->fields|=SC2_INFO_DURATION;
    return true;
}
static void sc2_parse_abil_info_sections(sc2CatalogAbilityInfo_t *info,xmlNode *info_node) {
    float total=0;
    bool found=false;
    for (xmlNode *section=info_node->children;section;section=section->next) {
        char section_id[SC2_TECH_SLOT_LEN];
        if (section->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)section->name,"SectionArray") ||
            !sc2_xml_attr(section,"index",section_id,sizeof(section_id)) || !sc2_streqi(section_id,"Stats")) continue;
        for (xmlNode *duration=section->children;duration;duration=duration->next) {
            char value[64];
            if (duration->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)duration->name,"DurationArray") ||
                !sc2_xml_attr(duration,"value",value,sizeof(value))) continue;
            total+=strtof(value,NULL); found=true;
        }
    }
    if (found && !(info->fields&SC2_INFO_DURATION)) { info->duration=total; info->fields|=SC2_INFO_DURATION; }
}
static bool sc2_parse_ability_doc(sc2Catalog_t *catalog,xmlDoc *doc) {
    xmlNode *root=doc ? xmlDocGetRootElement(doc) : NULL;
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        char id[SC2_TECH_ID_LEN],parent[SC2_TECH_ID_LEN],value[256];
        bool is_default=false;
        cstring_t class_name=(cstring_t)node->name;
        if (node->type!=XML_ELEMENT_NODE || strncasecmp(class_name,"CAbil",5)) continue;
        if (!sc2_xml_attr(node,"id",id,sizeof(id))) {
            char def[8]; if (!sc2_xml_attr(node,"default",def,sizeof(def)) || !atoi(def)) continue;
            snprintf(id,sizeof(id),"$%s",class_name); is_default=true;
        }
        sc2CatalogAbility_t *ability=sc2_catalog_ability_get(catalog,id,class_name,true);
        if (!ability) continue;
        if (sc2_xml_attr(node,"parent",parent,sizeof(parent))) snprintf(ability->parent,sizeof(ability->parent),"%s",parent);
        else if (!is_default && !ability->parent[0]) snprintf(ability->parent,sizeof(ability->parent),"$%s",class_name);
        ability->source_root_index=catalog->current_source_root_index;
        if (sc2_xml_attr(node,"Requirements",value,sizeof(value)) || sc2_xml_attr(node,"Requirement",value,sizeof(value)))
            if (!sc2_catalog_add_requirement_name(ability->requirements,&ability->requirement_count,value)) ability->requirement_overflow=true;
        uint32_t class_order=0,unindexed_info=0;
        bool class_order_known=true;
        for (xmlNode *child=node->children;child;child=child->next) {
            if (child->type!=XML_ELEMENT_NODE) continue;
            if (sc2_streqi((cstring_t)child->name,"InfoArray")) {
                char slot[SC2_TECH_SLOT_LEN],removed[8];
                sc2_catalog_info_array_slot(child,slot,&unindexed_info);
                if (is_default && catalog->current_source_root_index==0) {
                    if (slot[0]=='$') class_order_known=false;
                    else if (class_order_known) sc2_catalog_ability_slot_set(catalog,class_name,slot,class_order++);
                }
                sc2CatalogAbilityInfo_t *info=sc2_catalog_ability_info_get(catalog,(uint32_t)(ability-catalog->abilities),slot);
                if (!info) continue;
                info->source_root_index=catalog->current_source_root_index;
                info->removed=sc2_xml_attr(child,"removed",removed,sizeof(removed)) && atoi(removed)!=0;
                if (info->removed) continue;
                if (sc2_xml_attr(child,"Unit",value,sizeof(value))) {
                    info->output_count=0; snprintf(info->outputs[0],sizeof(info->outputs[0]),"%s",value);
                    info->quantity[0]=1; info->quantity_mask|=1u; info->output_count=1; info->fields|=SC2_INFO_OUTPUTS;
                }
                if (sc2_xml_attr(child,"CountStart",value,sizeof(value))) info->count_start=(uint16_t)MAX(0,atoi(value));
                if (sc2_xml_attr(child,"CountMax",value,sizeof(value))) info->count_max=(uint16_t)MAX(0,atoi(value));
                sc2_xml_attr(child,"Manage",info->manage,sizeof(info->manage));
                if (sc2_xml_attr(child,"LeashRetarget",value,sizeof(value))) { info->leash_retarget=atoi(value)!=0; info->magazine_flags|=SC2_MAG_LEASH_RETARGET; }
                if (sc2_xml_attr(child,"Upgrade",value,sizeof(value))) sc2_parse_abil_info_scalar(info,"Upgrade",value);
                if (sc2_xml_attr(child,"Time",value,sizeof(value))) sc2_parse_abil_info_scalar(info,"Time",value);
                sc2_parse_abil_info_sections(info,child);
                if (sc2_xml_attr(child,"Quantity",value,sizeof(value)) && info->output_count) { info->quantity[0]=(uint32_t)MAX(0,atoi(value)); info->quantity_mask|=1u; }
                if (sc2_xml_attr(child,"Requirements",value,sizeof(value)) || sc2_xml_attr(child,"Requirement",value,sizeof(value))) {
                    if (!sc2_catalog_add_requirement_name(info->requirements,&info->requirement_count,value)) info->requirement_overflow=true;
                    else if (info->requirement_count) info->fields|=SC2_INFO_REQUIREMENTS;
                }
                for (xmlNode *sub=child->children;sub;sub=sub->next) {
                    char index[32],raw[256];
                    if (sub->type!=XML_ELEMENT_NODE) continue;
                    if (sc2_streqi((cstring_t)sub->name,"Unit") && sc2_xml_attr(sub,"value",raw,sizeof(raw))) {
                        if (!(info->fields&SC2_INFO_OUTPUTS)) { info->output_count=0; info->fields|=SC2_INFO_OUTPUTS; }
                        uint32_t at=info->output_count;
                        if (sc2_xml_attr(sub,"index",index,sizeof(index))) { int n=atoi(index); if (n>=0 && n<4) at=(uint32_t)n; }
                        if (at<SC2_ARRAY_LEN(info->outputs)) {
                            if (at>=info->output_count) info->output_count=(uint8_t)(at+1);
                            snprintf(info->outputs[at],sizeof(info->outputs[at]),"%s",raw); info->quantity[at]=1; info->quantity_mask|=1u<<at;
                            if (sc2_xml_attr(sub,"Quantity",index,sizeof(index))) { info->quantity[at]=(uint32_t)MAX(0,atoi(index)); info->quantity_mask|=1u<<at; }
                        } else info->output_overflow=true;
                    } else if ((sc2_streqi((cstring_t)sub->name,"Upgrade") || sc2_streqi((cstring_t)sub->name,"Time")) &&
                               sc2_xml_attr(sub,"value",raw,sizeof(raw))) {
                        sc2_parse_abil_info_scalar(info,(cstring_t)sub->name,raw);
                    } else if (sc2_streqi((cstring_t)sub->name,"Resource") && sc2_xml_attr(sub,"index",index,sizeof(index)) && sc2_xml_attr(sub,"value",raw,sizeof(raw))) {
                        int resource=sc2_tech_resource_index(index);
                        if (resource==SC2_TECH_RESOURCE_MINERALS) { info->mineral_cost=strtof(raw,NULL); info->fields|=SC2_INFO_MINERALS; }
                        if (resource==SC2_TECH_RESOURCE_VESPENE) { info->vespene_cost=strtof(raw,NULL); info->fields|=SC2_INFO_VESPENE; }
                    } else if ((sc2_streqi((cstring_t)sub->name,"Requirements") || sc2_streqi((cstring_t)sub->name,"Requirement")) && sc2_xml_attr(sub,"value",raw,sizeof(raw))) {
                        if (!sc2_catalog_add_requirement_name(info->requirements,&info->requirement_count,raw)) info->requirement_overflow=true;
                        else if (info->requirement_count) info->fields|=SC2_INFO_REQUIREMENTS;
                    } else if (sc2_streqi((cstring_t)sub->name,"Button")) {
                        if (sc2_xml_attr(sub,"DefaultButtonFace",raw,sizeof(raw))) { snprintf(info->button_id,sizeof(info->button_id),"%s",raw); info->fields|=SC2_INFO_BUTTON; }
                        if (sc2_xml_attr(sub,"State",raw,sizeof(raw))) { snprintf(info->button_state,sizeof(info->button_state),"%s",raw); info->fields|=SC2_INFO_BUTTON_STATE; }
                        if (sc2_xml_attr(sub,"Requirements",raw,sizeof(raw)) || sc2_xml_attr(sub,"Requirement",raw,sizeof(raw))) {
                            if (!sc2_catalog_add_requirement_name(info->requirements,&info->requirement_count,raw)) info->requirement_overflow=true;
                            else if (info->requirement_count) info->fields|=SC2_INFO_REQUIREMENTS;
                        }
                    } else if (sc2_streqi((cstring_t)sub->name,"EffectArray") && sc2_xml_attr(sub,"index",index,sizeof(index)) && sc2_xml_attr(sub,"value",raw,sizeof(raw))) {
                        if (!strcmp(index,"Death")) snprintf(info->death_effect,sizeof(info->death_effect),"%s",raw);
                        else if (!strcmp(index,"Release")) snprintf(info->release_effect,sizeof(info->release_effect),"%s",raw);
                    } else if (sc2_streqi((cstring_t)sub->name,"Charge")) {
                        sc2_xml_attr(sub,"Link",info->charge_ability,sizeof(info->charge_ability));
                        if (sc2_xml_attr(sub,"Location",raw,sizeof(raw))) {
                            if (!strcmp(raw,"Unit")) info->charge_location=SC2_MAGAZINE_LOCATION_UNIT;
                            else if (!strcmp(raw,"Point")) info->charge_location=SC2_MAGAZINE_LOCATION_POINT;
                        }
                    } else if (sc2_streqi((cstring_t)sub->name,"LeashRetarget") && sc2_xml_attr(sub,"value",raw,sizeof(raw))) {
                        info->leash_retarget=atoi(raw)!=0; info->magazine_flags|=SC2_MAG_LEASH_RETARGET;
                    } else if (sc2_streqi((cstring_t)sub->name,"Flags") && sc2_xml_attr(sub,"index",index,sizeof(index)) && sc2_xml_attr(sub,"value",raw,sizeof(raw))) {
                        bool enabled=atoi(raw)!=0;
                        if (!strcmp(index,"External")) { info->external=enabled; info->magazine_flags|=SC2_MAG_EXTERNAL; }
                        else if (!strcmp(index,"AutoBuild")) { info->auto_build=enabled; info->magazine_flags|=SC2_MAG_AUTO_BUILD; }
                        else if (!strcmp(index,"AutoBuildOn")) { info->auto_build_on=enabled; info->magazine_flags|=SC2_MAG_AUTO_BUILD_ON; }
                    }
                }
            } else if (sc2_streqi((cstring_t)child->name,"CmdButtonArray")) {
                char slot[SC2_TECH_SLOT_LEN],removed[8];
                if (!sc2_xml_attr(child,"index",slot,sizeof(slot))) continue;
                if (is_default && catalog->current_source_root_index==0 && class_order_known)
                    sc2_catalog_ability_slot_set(catalog,class_name,slot,class_order++);
                sc2CatalogAbilityCommand_t *cmd=sc2_catalog_ability_command_get(catalog,(uint32_t)(ability-catalog->abilities),slot);
                if (!cmd) continue;
                cmd->source_root_index=catalog->current_source_root_index;
                cmd->removed=sc2_xml_attr(child,"removed",removed,sizeof(removed)) && atoi(removed)!=0;
                if (cmd->removed) continue;
                if (sc2_xml_attr(child,"DefaultButtonFace",value,sizeof(value))) { snprintf(cmd->button_id,sizeof(cmd->button_id),"%s",value); cmd->fields|=SC2_CMD_BUTTON; }
                if (sc2_xml_attr(child,"State",value,sizeof(value))) { snprintf(cmd->button_state,sizeof(cmd->button_state),"%s",value); cmd->fields|=SC2_CMD_BUTTON_STATE; }
                if (sc2_xml_attr(child,"Requirements",value,sizeof(value)) || sc2_xml_attr(child,"Requirement",value,sizeof(value))) {
                    if (!sc2_catalog_add_requirement_name(cmd->requirements,&cmd->requirement_count,value)) cmd->requirement_overflow=true;
                    else if (cmd->requirement_count) cmd->fields|=SC2_CMD_REQUIREMENTS;
                }
            } else if (sc2_streqi((cstring_t)child->name,"QueueSize") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                ability->queue_capacity=(uint32_t)MAX(0,atoi(value)); ability->fields|=SC2_ABIL_QUEUE_SIZE;
            } else if (sc2_streqi((cstring_t)child->name,"Cost")) {
                for (xmlNode *cost=child->children;cost;cost=cost->next) {
                    char vital[32];
                    if (cost->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)cost->name,"Vital") ||
                        !sc2_xml_attr(cost,"index",vital,sizeof(vital)) || strcmp(vital,"Energy") ||
                        !sc2_xml_attr(cost,"value",value,sizeof(value))) continue;
                    ability->energy_cost=strtof(value,NULL); ability->energy_cost_present=true;
                    ability->fields|=SC2_ABIL_ENERGY_COST;
                }
            } else if (sc2_streqi((cstring_t)child->name,"BehaviorArray") && sc2_xml_attr(child,"value",value,sizeof(value)) && *value) {
                if (!sc2_catalog_ability_behavior_add(catalog,(uint32_t)(ability-catalog->abilities),value)) {
                    fprintf(stderr,"SC2 ability '%s': BehaviorArray catalog capacity exceeded\n",ability->id);
                    return false;
                }
            } else if (sc2_streqi((cstring_t)child->name,"External") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                ability->external=atoi(value)!=0;
            } else if (sc2_streqi((cstring_t)child->name,"PeonMaintained") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                ability->peon_maintained=atoi(value)!=0; ability->fields|=SC2_ABIL_PEON_MAINTAINED;
            } else if (sc2_streqi((cstring_t)child->name,"PeonHide") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                ability->peon_hide=atoi(value)!=0; ability->fields|=SC2_ABIL_PEON_HIDE;
            } else if (sc2_streqi((cstring_t)child->name,"PeonKillFinish") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                ability->peon_kill_finish=atoi(value)!=0; ability->fields|=SC2_ABIL_PEON_KILL_FINISH;
            } else if (sc2_streqi((cstring_t)child->name,"MorphUnit") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                snprintf(ability->morph_unit_id,sizeof(ability->morph_unit_id),"%s",value); ability->fields|=SC2_ABIL_MORPH_UNIT;
            } else if (sc2_streqi((cstring_t)child->name,"Activity") && sc2_xml_attr(child,"value",value,sizeof(value))) {
                snprintf(ability->activity,sizeof(ability->activity),"%s",value); ability->fields|=SC2_ABIL_ACTIVITY;
            } else if ((sc2_streqi((cstring_t)child->name,"FlagArray") || sc2_streqi((cstring_t)child->name,"Flags")) &&
                       sc2_xml_attr(child,"index",parent,sizeof(parent)) && sc2_xml_attr(child,"value",value,sizeof(value))) {
                bool enabled=atoi(value)!=0;
                if (sc2_streqi(parent,"PeonMaintained")) { ability->peon_maintained=enabled; ability->fields|=SC2_ABIL_PEON_MAINTAINED; }
                else if (sc2_streqi(parent,"PeonHide")) { ability->peon_hide=enabled; ability->fields|=SC2_ABIL_PEON_HIDE; }
                else if (sc2_streqi(parent,"PeonKillFinish")) { ability->peon_kill_finish=enabled; ability->fields|=SC2_ABIL_PEON_KILL_FINISH; }
                else if (sc2_streqi(parent,"KillOnCancel")) { ability->kill_on_cancel=enabled; ability->fields|=SC2_ABIL_KILL_ON_CANCEL; }
                else if (sc2_streqi(parent,"KillOnFinish")) { ability->kill_on_finish=enabled; ability->fields|=SC2_ABIL_KILL_ON_FINISH; }
                else if (sc2_streqi(parent,"External")) ability->external=enabled;
                else if (sc2_streqi(parent,"Toggle")) { ability->toggle=enabled; ability->toggle_present=true; }
            } else if (sc2_streqi((cstring_t)child->name,"Refund") && sc2_xml_attr(child,"index",parent,sizeof(parent)) && sc2_xml_attr(child,"value",value,sizeof(value))) {
                if (sc2_streqi(parent,"Minerals")) { ability->refund_minerals=strtof(value,NULL); ability->fields|=SC2_ABIL_REFUND_MINERALS; }
                if (sc2_streqi(parent,"Vespene")) { ability->refund_vespene=strtof(value,NULL); ability->fields|=SC2_ABIL_REFUND_VESPENE; }
            } else if (sc2_streqi((cstring_t)child->name,"RefundFraction")) {
                for (xmlNode *resource=child->children;resource;resource=resource->next) {
                    char resource_id[32];
                    if (resource->type!=XML_ELEMENT_NODE || !sc2_streqi((cstring_t)resource->name,"Resource") ||
                        !sc2_xml_attr(resource,"index",resource_id,sizeof(resource_id)) || !sc2_xml_attr(resource,"value",value,sizeof(value))) continue;
                    if (sc2_streqi(resource_id,"Minerals")) { ability->refund_minerals=strtof(value,NULL); ability->fields|=SC2_ABIL_REFUND_MINERALS; }
                    else if (sc2_streqi(resource_id,"Vespene")) { ability->refund_vespene=strtof(value,NULL); ability->fields|=SC2_ABIL_REFUND_VESPENE; }
                }
            }
        }
    }
    return true;
}

#endif
