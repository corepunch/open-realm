/* Private catalog parsing/resolution for the supported damage-effect subset.
 * Included by sc2_map.c; unknown graphs/validators fail rather than inventing damage. */
static int sc2_catalog_target_bit(cstring_t name);
static int sc2_effect_index(xmlNode *node, uint32_t *next, uint32_t capacity) {
    char index[16];
    int at=sc2_xml_attr(node,"index",index,sizeof(index)) ? atoi(index) : (int)(*next)++;
    return at>=0 && (uint32_t)at<capacity ? at : -1;
}
enum { SC2_CE_CHILD=1, SC2_CE_INITIAL=2, SC2_CE_PERIODIC=4, SC2_CE_LAUNCH=8,
       SC2_CE_IMPACT=16, SC2_CE_PERIOD=32, SC2_CE_DURATION=64, SC2_CE_SPEED=128,
       SC2_CE_PERIOD_COUNT=256, SC2_CE_CHANNELED=512, SC2_CE_AMMO=1024, SC2_CE_MOVER=2048 };
static bool sc2_combat_add_link(sc2CombatEffect_t *effect,cstring_t id,uint8_t role,uint32_t at) {
    if (!id || !*id || at>=SC2_DAMAGE_EFFECTS) return false;
    sc2CombatEffectLink_t *link=NULL;
    FOR_LOOP(i,effect->link_count) if (effect->links[i].role==role && effect->links[i].index==at) { link=&effect->links[i]; break; }
    if (!link) {
        if (effect->link_count>=SC2_DAMAGE_EFFECTS) return false;
        link=&effect->links[effect->link_count++];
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
static void sc2_parse_runtime_effect_doc(sc2Catalog_t *catalog, xmlDoc *doc) {
    xmlNode *root=xmlDocGetRootElement(doc);
    for (xmlNode *node=root ? root->children : NULL;node;node=node->next) {
        cstring_t tag=(cstring_t)node->name;
        uint8_t kind=sc2_streqi(tag,"CEffectCreatePersistent") ? SC2_COMBAT_PERSISTENT :
            sc2_streqi(tag,"CEffectLaunchMissile") ? SC2_COMBAT_LAUNCH_MISSILE :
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
        uint32_t children=0, initial=0, periodic=0, periods=0;
        uint32_t local_fields=0;
        for (xmlNode *c=node->children;c;c=c->next) {
            cstring_t name=(cstring_t)c->name;
            char value[128];
            if (sc2_streqi(name,"EffectArray")) {
                if (!(local_fields&SC2_CE_CHILD)) sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_CHILD);
                local_fields|=SC2_CE_CHILD;
                int at=sc2_effect_index(c,&children,SC2_DAMAGE_EFFECTS);
                if (at<0) { entry->invalid=true; continue; }
                if (sc2_xml_attr(c,"value",value,sizeof(value)) && !sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_CHILD,(uint32_t)at)) entry->invalid=true;
                entry->fields|=SC2_CE_CHILD;
            } else if (sc2_streqi(name,"InitialEffect") || sc2_streqi(name,"EffectInitialArray")) {
                if (!(local_fields&SC2_CE_INITIAL)) sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_INITIAL);
                local_fields|=SC2_CE_INITIAL;
                int at=sc2_streqi(name,"InitialEffect") ? 0 : sc2_effect_index(c,&initial,SC2_DAMAGE_EFFECTS);
                if (at<0) { entry->invalid=true; continue; }
                if (sc2_xml_attr(c,"value",value,sizeof(value)) && !sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_INITIAL,(uint32_t)at)) entry->invalid=true;
                entry->fields|=SC2_CE_INITIAL;
            } else if (sc2_streqi(name,"PeriodicEffectArray")) {
                if (!(local_fields&SC2_CE_PERIODIC)) sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_PERIODIC);
                local_fields|=SC2_CE_PERIODIC;
                int at=sc2_effect_index(c,&periodic,SC2_DAMAGE_EFFECTS);
                if (at<0) { entry->invalid=true; continue; }
                if (sc2_xml_attr(c,"value",value,sizeof(value)) && !sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_PERIODIC,(uint32_t)at)) entry->invalid=true;
                entry->fields|=SC2_CE_PERIODIC;
            } else if (sc2_streqi(name,"LaunchEffect")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_LAUNCH); if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_LAUNCH,0)) entry->invalid=true; entry->fields|=SC2_CE_LAUNCH; }
            } else if (sc2_streqi(name,"ImpactEffect")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { sc2_combat_clear_role(&entry->value,SC2_COMBAT_LINK_IMPACT); if (!sc2_combat_add_link(&entry->value,value,SC2_COMBAT_LINK_IMPACT,0)) entry->invalid=true; entry->fields|=SC2_CE_IMPACT; }
            } else if (sc2_streqi(name,"PeriodicPeriod") || sc2_streqi(name,"PeriodicPeriodArray")) {
                int at=sc2_streqi(name,"PeriodicPeriod") ? 0 : sc2_effect_index(c,&periods,SC2_DAMAGE_EFFECTS);
                if (at<0) { entry->invalid=true; continue; }
                if (sc2_xml_attr(c,"value",value,sizeof(value))) {
                    entry->value.periods[at]=strtof(value,NULL); entry->fields|=SC2_CE_PERIOD;
                    if (entry->value.periods_count<=at) entry->value.periods_count=(uint8_t)(at+1);
                }
            } else if (sc2_streqi(name,"ExpireDelay")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.duration=strtof(value,NULL); entry->fields|=SC2_CE_DURATION; }
            } else if (sc2_streqi(name,"PeriodCount")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.period_count=(uint32_t)MAX(0,atoi(value)); entry->fields|=SC2_CE_PERIOD_COUNT; }
            } else if (sc2_streqi(name,"Flags")) {
                char flag[64];
                if (sc2_xml_attr(c,"index",flag,sizeof(flag)) && !strcmp(flag,"Channeled") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                    entry->value.channeled=atoi(value)!=0; entry->fields|=SC2_CE_CHANNELED;
                }
            } else if (sc2_streqi(name,"Speed")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { entry->value.speed=strtof(value,NULL); entry->fields|=SC2_CE_SPEED; }
            } else if (sc2_streqi(name,"AmmoUnit")) {
                if (sc2_xml_attr(c,"value",entry->value.ammo_unit,sizeof(entry->value.ammo_unit))) entry->fields|=SC2_CE_AMMO;
            } else if (sc2_streqi(name,"Movers")) {
                if (sc2_xml_attr(c,"Link",entry->value.mover,sizeof(entry->value.mover))) entry->fields|=SC2_CE_MOVER;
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
            v->supported=sc2_streqi(tag,"CValidatorUnitCompareField") || sc2_streqi(tag,"CValidatorUnitFilters");
            v->filter_validator=sc2_streqi(tag,"CValidatorUnitFilters");
            if (sc2_xml_attr(node,"parent",value,sizeof(value))) v->supported=false;
            for (xmlNode *c=node->children;c;c=c->next) {
                if (sc2_streqi((cstring_t)c->name,"WhichUnit")) sc2_xml_attr(c,"Value",v->which,sizeof(v->which));
                else if (sc2_streqi((cstring_t)c->name,"Field")) sc2_xml_attr(c,"value",v->field,sizeof(v->field));
                else if (sc2_streqi((cstring_t)c->name,"Compare")) sc2_xml_attr(c,"value",v->compare,sizeof(v->compare));
                else if (sc2_streqi((cstring_t)c->name,"Value") && sc2_xml_attr(c,"value",value,sizeof(value))) v->value=strtof(value,NULL);
                else if (sc2_streqi((cstring_t)c->name,"SearchFilters") || sc2_streqi((cstring_t)c->name,"Filters")) sc2_xml_attr(c,"value",v->filters,sizeof(v->filters));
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
        uint32_t area=0,child=0,validator=0;
        for (xmlNode *c=node->children;c;c=c->next) {
            cstring_t name=(cstring_t)c->name;
            bool removed=sc2_xml_attr(c,"removed",value,sizeof(value)) && atoi(value);
            if (sc2_streqi(name,"Amount") && sc2_xml_attr(c,"value",value,sizeof(value))) {
                e->damage.amount=strtof(value,NULL); e->fields|=SC2_EF_AMOUNT;
            } else if (sc2_streqi(name,"SearchFilters") && sc2_xml_attr(c,"value",e->filters,sizeof(e->filters))) e->fields|=SC2_EF_FILTER;
            else if (sc2_streqi(name,"SearchFlags") && sc2_xml_attr(c,"index",value,sizeof(value)) && !strcmp(value,"OffsetByUnitRadius")) {
                if (sc2_xml_attr(c,"value",value,sizeof(value))) { e->damage.offset_by_radius=atoi(value)!=0; e->fields|=SC2_EF_OFFSET; }
            } else if (sc2_streqi(name,"ExcludeArray") && sc2_xml_attr(c,"Value",value,sizeof(value))) {
                if (!strcmp(value,"Target")) { e->damage.exclude_target=!removed; e->fields|=SC2_EF_EXCLUDE; }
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
    if (e->fields&SC2_EF_FILTER) snprintf(out->filters,sizeof(out->filters),"%s",e->filters);
    if (e->fields&SC2_EF_OFFSET) out->damage.offset_by_radius=e->damage.offset_by_radius;
    if (e->fields&SC2_EF_EXCLUDE) out->damage.exclude_target=e->damage.exclude_target;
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
static bool sc2_resolve_runtime_effect_r(cstring_t id,sc2CombatEffect_t *out,cstring_t *ancestors,uint32_t depth) {
    sc2CatalogCombat_t const *raw=sc2_find_runtime_effect(id);
    if (!raw || raw->invalid) { fprintf(stderr,"SC2 combat effect '%s': missing or invalid catalog node\n",id); return false; }
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) { fprintf(stderr,"SC2 combat effect '%s': parent depth exceeded\n",id); return false; }
    for (uint32_t i=0;i<depth;i++) if (!strcmp(ancestors[i],id)) { fprintf(stderr,"SC2 combat effect '%s': cyclic parent chain\n",id); return false; }
    ancestors[depth]=raw->value.id;
    cstring_t base=raw->value.kind==SC2_COMBAT_DAMAGE ? "$CEffectDamage" :
        raw->value.kind==SC2_COMBAT_SET ? "$CEffectSet" :
        raw->value.kind==SC2_COMBAT_PERSISTENT ? "$CEffectCreatePersistent" :
        raw->value.kind==SC2_COMBAT_LAUNCH_MISSILE ? "$CEffectLaunchMissile" : NULL;
    cstring_t parent=*raw->parent ? raw->parent : base;
    if (parent && strcmp(id,parent)) {
        bool const explicit_parent=*raw->parent!=0;
        if (!sc2_find_runtime_effect(parent)) {
            if (explicit_parent) { fprintf(stderr,"SC2 combat effect '%s': missing parent '%s'\n",id,parent); return false; }
        } else if (!sc2_resolve_runtime_effect_r(parent,out,ancestors,depth+1)) {
            fprintf(stderr,"SC2 combat effect '%s': unresolved parent '%s'\n",id,parent); return false;
        }
    }
    out->kind=raw->value.kind;
    uint8_t roles[]={SC2_COMBAT_LINK_CHILD,SC2_COMBAT_LINK_INITIAL,SC2_COMBAT_LINK_PERIODIC,SC2_COMBAT_LINK_LAUNCH,SC2_COMBAT_LINK_IMPACT};
    uint32_t masks[]={SC2_CE_CHILD,SC2_CE_INITIAL,SC2_CE_PERIODIC,SC2_CE_LAUNCH,SC2_CE_IMPACT};
    FOR_LOOP(k,SC2_ARRAY_LEN(roles)) if (raw->fields&masks[k]) {
        sc2_combat_clear_role(out,roles[k]);
        FOR_LOOP(i,raw->value.link_count) if (raw->value.links[i].role==roles[k] &&
                !sc2_combat_add_link(out,raw->value.links[i].id,roles[k],raw->value.links[i].index)) return false;
    }
    if (raw->fields&SC2_CE_PERIOD) { memcpy(out->periods,raw->value.periods,sizeof(out->periods)); out->periods_count=raw->value.periods_count; }
    if (raw->fields&SC2_CE_DURATION) out->duration=raw->value.duration;
    if (raw->fields&SC2_CE_SPEED) out->speed=raw->value.speed;
    if (raw->fields&SC2_CE_PERIOD_COUNT) out->period_count=raw->value.period_count;
    if (raw->fields&SC2_CE_CHANNELED) out->channeled=raw->value.channeled;
    if (raw->fields&SC2_CE_AMMO) snprintf(out->ammo_unit,sizeof(out->ammo_unit),"%s",raw->value.ammo_unit);
    if (raw->fields&SC2_CE_MOVER) snprintf(out->mover,sizeof(out->mover),"%s",raw->value.mover);
    FOR_LOOP(i,out->link_count) if (out->links[i].role==SC2_COMBAT_LINK_PERIODIC && out->links[i].index<SC2_DAMAGE_EFFECTS)
        out->links[i].time=out->periods[out->links[i].index];
    snprintf(out->id,sizeof(out->id),"%s",id);
    return true;
}
static bool sc2_resolve_mover_speed(cstring_t id,float *speed,cstring_t *ancestors,uint32_t depth) {
    if (depth>=SC2_MAX_CATALOG_PARENT_DEPTH) return false;
    for (uint32_t i=0;i<depth;i++) if (!strcmp(ancestors[i],id)) return false;
    sc2CatalogMover_t const *mover=NULL;
    FOR_LOOP(i,sc2_persistent_catalog->movers_count) if (!strcmp(sc2_persistent_catalog->movers[i].id,id)) { mover=&sc2_persistent_catalog->movers[i]; break; }
    if (!mover) { fprintf(stderr,"SC2 missile mover '%s': missing catalog row (catalog has %u movers)\n",id,sc2_persistent_catalog->movers_count); return false; }
    ancestors[depth]=mover->id;
    bool child_speed=(mover->fields&1)!=0;
    cstring_t parent=*mover->parent ? mover->parent :
        sc2_streqi(mover->class_name,"CMoverMissile") ? "$CMoverMissile" : "$CMover";
    if (strcmp(parent,id)) {
        sc2CatalogMover_t const *parent_mover=NULL;
        FOR_LOOP(i,sc2_persistent_catalog->movers_count)
            if (!strcmp(sc2_persistent_catalog->movers[i].id,parent)) { parent_mover=&sc2_persistent_catalog->movers[i]; break; }
        if (parent_mover && !sc2_resolve_mover_speed(parent,speed,ancestors,depth+1)) return false;
        if (!parent_mover && *mover->parent && !child_speed) return false;
    }
    if (mover->fields&1) *speed=mover->max_speed;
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
static bool sc2_resolve_runtime_effect(cstring_t id,sc2CombatEffect_t *out) {
    cstring_t ancestors[SC2_MAX_CATALOG_PARENT_DEPTH]={0};
    *out=(sc2CombatEffect_t){0};
    if (!sc2_resolve_runtime_effect_r(id,out,ancestors,0)) return false;
    if (strstr(out->ammo_unit,"##id##")) {
        char ammo[64];
        if (!sc2_expand_ammo_mover(out->ammo_unit,id,ammo,sizeof(ammo))) return false;
        snprintf(out->ammo_unit,sizeof(out->ammo_unit),"%s",ammo);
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
            } else return false;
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
        if (!has_impact) { fprintf(stderr,"SC2 launch effect '%s': missing ImpactEffect\n",id); return false; }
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
            if (!sc2_resolve_mover_speed(expanded,&out->speed,ancestors,0) || out->speed<=0) {
                fprintf(stderr,"SC2 launch effect '%s': mover '%s' has no positive MaxSpeed\n",id,expanded); return false;
            }
        }
    }
    return true;
}
