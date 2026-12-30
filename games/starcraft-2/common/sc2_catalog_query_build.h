#ifndef SC2_CATALOG_QUERY_BUILD_H
#define SC2_CATALOG_QUERY_BUILD_H

/* Lazy per-kind catalog snapshot builder. Callers provide the active layer roots
 * and the small set of files which can define the requested catalog kind. */
#include "common/tinyxml.h"
#include "sc2_catalog_query.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef xmlDoc *(*sc2CatalogQueryReadDoc_t)(void *context,char const * root,char const * path);
typedef struct {
    sc2CatalogQuery_t query;
    char **owned_strings;
    uint32_t strings_capacity;
    uint32_t *string_hash_slots;
    uint32_t string_hash_capacity;
    uint32_t *entry_hash_slots;
    uint32_t entry_hash_capacity;
    uint32_t *value_hash_slots;
    uint32_t value_hash_capacity;
    uint32_t *parent_ids;
    uint32_t parent_ids_capacity;
    uint32_t entry_capacity, field_capacity, value_capacity;
} sc2CatalogQueryStore_t;

static uint32_t sc2_cq_hash_bytes(void const *data,size_t size) {
    uint32_t h=2166136261u; unsigned char const *p=(unsigned char const *)data;
    for (size_t i=0;i<size;++i) h=(h^p[i])*16777619u;
    return h ? h : 1;
}
static uint32_t sc2_cq_hash_string(char const * s) { return sc2_cq_hash_bytes(s,strlen(s)); }
static bool sc2_cq_grow(void **items,uint32_t *capacity,uint32_t needed,size_t item_size) {
    if (needed<=*capacity) return true;
    uint32_t next=*capacity ? *capacity : 64;
    while (next<needed) { if (next>UINT32_MAX/2) { next=needed; break; } next*=2; }
    if (next>SIZE_MAX/item_size) return false;
    void *p=realloc(*items,(size_t)next*item_size); if (!p) return false;
    *items=p; *capacity=next; return true;
}
static bool sc2_cq_rehash_strings(sc2CatalogQueryStore_t *s,uint32_t capacity) {
    uint32_t *slots=(uint32_t *)calloc(capacity,sizeof(*slots)); if (!slots) return false;
    for (uint32_t i=1;i<s->query.string_count;++i) {
        uint32_t at=sc2_cq_hash_string(s->owned_strings[i])&(capacity-1);
        while (slots[at]) at=(at+1)&(capacity-1); slots[at]=i;
    }
    free(s->string_hash_slots); s->string_hash_slots=slots; s->string_hash_capacity=capacity; s->query.string_lookup=slots; s->query.string_lookup_capacity=capacity; return true;
}
static uint32_t sc2_cq_intern(sc2CatalogQueryStore_t *s,char const * text) {
    if (!text || !*text) return 0;
    if (!s->string_hash_capacity && !sc2_cq_rehash_strings(s,128)) return 0;
    if ((s->query.string_count+1)*10>s->string_hash_capacity*7 && !sc2_cq_rehash_strings(s,s->string_hash_capacity*2)) return 0;
    uint32_t at=sc2_cq_hash_string(text)&(s->string_hash_capacity-1);
    while (s->string_hash_slots[at]) { uint32_t i=s->string_hash_slots[at]; if (!strcmp(s->owned_strings[i],text)) return i; at=(at+1)&(s->string_hash_capacity-1); }
    if (!sc2_cq_grow((void **)&s->owned_strings,&s->strings_capacity,s->query.string_count+1,sizeof(*s->owned_strings))) return 0;
    size_t len=strlen(text); char *copy=(char *)malloc(len+1); if (!copy) return 0; memcpy(copy,text,len+1);
    uint32_t i=s->query.string_count++; s->owned_strings[i]=copy; s->query.strings=(char const *const *)s->owned_strings;
    s->string_hash_slots[at]=i; return i;
}
static cstring_t sc2_cq_substitute_id(sc2CatalogQueryStore_t *s,cstring_t value,cstring_t id) {
    static cstring_t const marker="##id##";
    if (!s || !value || !id || !strstr(value,marker)) return value ? value : "";
    size_t input=strlen(value),id_len=strlen(id),markers=0,marker_len=strlen(marker);
    for (cstring_t p=value;(p=strstr(p,marker));p+=marker_len) ++markers;
    size_t output=input;
    if (id_len>=marker_len) {
        size_t delta=id_len-marker_len;
        if (delta && markers>(SIZE_MAX-input-1)/delta) return "";
        output+=markers*delta;
    } else {
        size_t delta=marker_len-id_len;
        if (markers>input/delta) return "";
        output-=markers*delta;
    }
    char *expanded=malloc(output+1); if (!expanded) return "";
    char *dst=expanded; cstring_t src=value;
    while (*src) {
        cstring_t at=strstr(src,marker);
        if (!at) { size_t n=strlen(src); memcpy(dst,src,n); dst+=n; break; }
        size_t n=(size_t)(at-src); memcpy(dst,src,n); dst+=n;
        memcpy(dst,id,id_len); dst+=id_len; src=at+marker_len;
    }
    *dst='\0'; uint32_t index=sc2_cq_intern(s,expanded); free(expanded);
    return index ? s->query.strings[index] : "";
}
static uint32_t sc2_cq_entry_hash(int32_t catalog,uint32_t id) {
    uint32_t x[2]={(uint32_t)catalog,id}; return sc2_cq_hash_bytes(x,sizeof(x));
}
static bool sc2_cq_rehash_entries(sc2CatalogQueryStore_t *s,uint32_t capacity) {
    uint32_t *slots=(uint32_t *)calloc(capacity,sizeof(*slots)); if (!slots) return false;
    for (uint32_t i=0;i<s->query.entry_count;++i) { sc2CatalogQueryEntry_t const *e=&s->query.entries[i]; uint32_t at=sc2_cq_entry_hash(e->catalog,e->id)&(capacity-1); while (slots[at]) at=(at+1)&(capacity-1); slots[at]=i+1; }
    free(s->entry_hash_slots); s->entry_hash_slots=slots; s->entry_hash_capacity=capacity; s->query.entry_lookup=slots; s->query.entry_lookup_capacity=capacity; return true;
}
static int32_t sc2_cq_entry_find(sc2CatalogQueryStore_t const *s,int32_t catalog,uint32_t id) {
    if (!s->entry_hash_capacity) return -1;
    uint32_t at=sc2_cq_entry_hash(catalog,id)&(s->entry_hash_capacity-1);
    while (s->entry_hash_slots[at]) { uint32_t i=s->entry_hash_slots[at]-1; sc2CatalogQueryEntry_t const *e=&s->query.entries[i]; if (e->catalog==catalog && e->id==id) return (int32_t)i; at=(at+1)&(s->entry_hash_capacity-1); }
    return -1;
}
static bool sc2_cq_rehash_values(sc2CatalogQueryStore_t *s,uint32_t capacity) {
    uint32_t *slots=(uint32_t *)calloc(capacity,sizeof(*slots)); if (!slots) return false;
    for (uint32_t i=0;i<s->query.value_count;++i) { sc2CatalogQueryValue_t const *v=&s->query.values[i]; uint32_t key[3]={v->entry,v->path,(uint32_t)v->player}; uint32_t at=sc2_cq_hash_bytes(key,sizeof(key))&(capacity-1); while (slots[at]) at=(at+1)&(capacity-1); slots[at]=i+1; }
    free(s->value_hash_slots); s->value_hash_slots=slots; s->value_hash_capacity=capacity; s->query.value_lookup=slots; s->query.value_lookup_capacity=capacity; return true;
}
static bool sc2_cq_add_value(sc2CatalogQueryStore_t *s,uint32_t entry,uint32_t path,uint32_t text,int32_t player) {
    if (!s->value_hash_capacity && !sc2_cq_rehash_values(s,256)) return false;
    if ((s->query.value_count+1)*10>s->value_hash_capacity*7 && !sc2_cq_rehash_values(s,s->value_hash_capacity*2)) return false;
    uint32_t key[3]={entry,path,(uint32_t)player}; uint32_t at=sc2_cq_hash_bytes(key,sizeof(key))&(s->value_hash_capacity-1);
    while (s->value_hash_slots[at]) { uint32_t i=s->value_hash_slots[at]-1; sc2CatalogQueryValue_t *v=(sc2CatalogQueryValue_t *)&s->query.values[i]; if (v->entry==entry && v->path==path && v->player==player) { v->text=text; return true; } at=(at+1)&(s->value_hash_capacity-1); }
    sc2CatalogQueryValue_t *values=(sc2CatalogQueryValue_t *)s->query.values;
    if (!sc2_cq_grow((void **)&values,&s->value_capacity,s->query.value_count+1,sizeof(*values))) return false;
    s->query.values=values; uint32_t i=s->query.value_count++; values[i]=(sc2CatalogQueryValue_t){entry,path,text,player}; s->value_hash_slots[at]=i+1; return true;
}

static bool sc2_cq_store_init(sc2CatalogQueryStore_t *s) {
    if (!s) return false;
    memset(s,0,sizeof(*s));
    s->owned_strings=(char **)calloc(16,sizeof(*s->owned_strings));
    if (!s->owned_strings) return false;
    s->strings_capacity=16; s->query.string_count=1;
    s->owned_strings[0]=(char *)calloc(1,1);
    if (!s->owned_strings[0] || !sc2_cq_rehash_strings(s,128)) return false;
    s->query.strings=(char const *const *)s->owned_strings;
    return true;
}
static void sc2_cq_store_destroy(sc2CatalogQueryStore_t *s) {
    if (!s) return;
    for (uint32_t i=0;i<s->query.string_count;++i) free(s->owned_strings[i]);
    free(s->owned_strings); free((void *)s->query.entries); free((void *)s->query.fields);
    free((void *)s->query.values); free(s->query.overrides); free(s->string_hash_slots);
    free(s->entry_hash_slots); free(s->value_hash_slots); free(s->parent_ids);
    memset(s,0,sizeof(*s));
}
static bool sc2_cq_add_entry(sc2CatalogQueryStore_t *s,int32_t catalog,char const * id,char const * parent,
                             char const * scope,bool is_default,uint32_t *out) {
    uint32_t id_i=sc2_cq_intern(s,id),parent_i=sc2_cq_intern(s,parent),scope_i=sc2_cq_intern(s,scope);
    if (!id_i || !scope_i) return false;
    if (!s->entry_hash_capacity && !sc2_cq_rehash_entries(s,256)) return false;
    if ((s->query.entry_count+1)*10>s->entry_hash_capacity*7 && !sc2_cq_rehash_entries(s,s->entry_hash_capacity*2)) return false;
    int32_t found=sc2_cq_entry_find(s,catalog,id_i);
    sc2CatalogQueryEntry_t *entries=(sc2CatalogQueryEntry_t *)s->query.entries;
    if (found>=0) {
        entries[found].scope=scope_i; entries[found].flags=SC2_CATALOG_QUERY_ENTRY_DEFINED|(is_default?SC2_CATALOG_QUERY_ENTRY_DEFAULT:0);
        s->parent_ids[found]=parent_i; if (out) *out=(uint32_t)found; return true;
    }
    if (!sc2_cq_grow((void **)&entries,&s->entry_capacity,s->query.entry_count+1,sizeof(*entries)) ||
        !sc2_cq_grow((void **)&s->parent_ids,&s->parent_ids_capacity,s->query.entry_count+1,sizeof(*s->parent_ids))) return false;
    s->query.entries=entries;
    uint32_t n=s->query.entry_count++;
    entries[n]=(sc2CatalogQueryEntry_t){catalog,id_i,SC2_CATALOG_QUERY_NO_ENTRY,scope_i,
        SC2_CATALOG_QUERY_ENTRY_DEFINED|(is_default?SC2_CATALOG_QUERY_ENTRY_DEFAULT:0)};
    s->parent_ids[n]=parent_i;
    uint32_t at=sc2_cq_entry_hash(catalog,id_i)&(s->entry_hash_capacity-1);
    while (s->entry_hash_slots[at]) at=(at+1)&(s->entry_hash_capacity-1);
    s->entry_hash_slots[at]=n+1; if (out) *out=n; return true;
}
static bool sc2_cq_add_field(sc2CatalogQueryStore_t *s,uint32_t scope,uint32_t name,uint32_t type,
                             int32_t category,uint32_t flags) {
    for (uint32_t i=0;i<s->query.field_count;++i) {
        sc2CatalogQueryField_t const *f=&s->query.fields[i];
        if (f->scope==scope && f->name==name) {
            sc2CatalogQueryField_t *mutable=(sc2CatalogQueryField_t *)s->query.fields;
            mutable[i].flags|=flags; if (type) mutable[i].type=type; if (category>=0) mutable[i].type_category=category; return true;
        }
    }
    sc2CatalogQueryField_t *fields=(sc2CatalogQueryField_t *)s->query.fields;
    if (!sc2_cq_grow((void **)&fields,&s->field_capacity,s->query.field_count+1,sizeof(*fields))) return false;
    s->query.fields=fields; fields[s->query.field_count++]=(sc2CatalogQueryField_t){scope,name,type,category,flags,0,0}; return true;
}
static bool sc2_cq_xml_attr(xmlNode *node,char const * name,char *out,size_t cap) {
    if (!node || !name || !out || !cap) return false;
    xmlChar *p=xmlGetProp(node,(xmlChar *)name); if (!p) return false;
    size_t n=strlen((char const *)p); bool ok=n<cap;
    if (ok) memcpy(out,p,n+1); else out[0]='\0'; xmlFree(p); return ok;
}
static bool sc2_cq_add_schema_path(sc2CatalogQueryStore_t *s,uint32_t scope,char const *full_path,char const *value) {
    char pattern[512]; size_t in=0,out=0;
    while (full_path[in] && out+1<sizeof(pattern)) {
        if (full_path[in]=='[') {
            size_t close=in+1; while (full_path[close] && full_path[close]!=']') ++close;
            if (!full_path[close] || out+2>=sizeof(pattern)) return false;
            pattern[out++]='['; pattern[out++]=']'; in=close+1;
        } else pattern[out++]=full_path[in++];
    }
    if (full_path[in]) return false;
    pattern[out]='\0';
    size_t root_len=0; while (pattern[root_len] && pattern[root_len]!='[' && pattern[root_len]!='.') ++root_len;
    char root[192]; if (!root_len || root_len>=sizeof(root)) return false;
    memcpy(root,pattern,root_len); root[root_len]='\0';
    uint32_t path_id=sc2_cq_intern(s,pattern),root_id=sc2_cq_intern(s,root);
    if (!path_id || !root_id) return false;
    char *end=NULL; double number=strtod(value,&end);
    bool numeric=value && *value && end!=value && !*end && isfinite(number);
    int32_t category=numeric ? (strchr(value,'.') ? 3 : 7) : 1;
    uint32_t default_id=numeric ? sc2_cq_intern(s,"0") : 0;
    for (uint32_t i=0;i<s->query.field_count;++i) {
        sc2CatalogQueryField_t const *f=&s->query.fields[i];
        if (f->scope==scope && f->path_template==path_id && (f->flags&SC2_CATALOG_QUERY_SCHEMA_PATH)) return true;
    }
    sc2CatalogQueryField_t *fields=(sc2CatalogQueryField_t *)s->query.fields;
    if (!sc2_cq_grow((void **)&fields,&s->field_capacity,s->query.field_count+1,sizeof(*fields))) return false;
    s->query.fields=fields;
    fields[s->query.field_count++]=(sc2CatalogQueryField_t){scope,root_id,0,category,
        SC2_CATALOG_QUERY_SCHEMA_PATH|SC2_CATALOG_QUERY_TYPED_DEFAULT,path_id,default_id};
    return true;
}
static bool sc2_cq_has_index_child(xmlNode *node) {
    char index[192];
    for (xmlNode *c=node ? node->children : NULL;c;c=c->next)
        if (c->type==XML_ELEMENT_NODE && sc2_cq_xml_attr(c,"index",index,sizeof(index))) return true;
    return false;
}
static bool sc2_cq_path(char *out,size_t cap,char const * parent,xmlNode *node,bool root) {
    char index[192]; bool has= sc2_cq_xml_attr(node,"index",index,sizeof(index));
    size_t used=0; out[0]='\0';
    if (parent && *parent) { size_t n=strlen(parent); if (n>=cap) return false; memcpy(out,parent,n); used=n; }
    if (!root && used) { if (used+1>=cap) return false; out[used++]='.'; }
    size_t name_len=strlen((char const *)node->name);
    if (used+name_len+1>=cap) return false; memcpy(out+used,node->name,name_len); used+=name_len;
    /* SC2 serializes an unlabelled struct array row as a singleton node; the
       indexed child fields expose that array dimension in catalog paths. */
    if (!has && sc2_cq_has_index_child(node)) { if (used+3>=cap) return false; memcpy(out+used,"[0]",3); used+=3; }
    if (has) { size_t n=strlen(index); if (used+n+2>=cap) return false; out[used++]='['; memcpy(out+used,index,n); used+=n; out[used++]=']'; }
    out[used]='\0'; return true;
}
typedef struct { xmlChar const *name; uint32_t total, explicit_count, next_index; } sc2CqSiblingGroup_t;
static uint32_t sc2_cq_xml_name_hash(xmlChar const *name) {
    uint32_t h=2166136261u;
    for (xmlChar const *p=name;*p;++p) h=(h^*p)*16777619u;
    return h ? h : 1;
}
static int32_t sc2_cq_sibling_group_find(sc2CqSiblingGroup_t const *groups,uint32_t const *slots,
                                         uint32_t capacity,xmlChar const *name) {
    uint32_t at=sc2_cq_xml_name_hash(name)&(capacity-1);
    while (slots[at]) {
        uint32_t group=slots[at]-1;
        if (!strcmp((char const *)groups[group].name,(char const *)name)) return (int32_t)group;
        at=(at+1)&(capacity-1);
    }
    return -1;
}
static bool sc2_cq_name_ends_array(xmlChar const *name) {
    size_t n=strlen((char const *)name);
    return n>=5 && !strcasecmp((char const *)name+n-5,"Array");
}
static bool sc2_cq_explicit_index_used(xmlNode *parent,xmlChar const *name,uint32_t index) {
    char text[192],*end=NULL;
    for (xmlNode *s=parent ? parent->children : NULL;s;s=s->next) {
        if (s->type!=XML_ELEMENT_NODE || strcmp((char const *)s->name,(char const *)name) ||
            !sc2_cq_xml_attr(s,"index",text,sizeof(text))) continue;
        unsigned long parsed=strtoul(text,&end,10);
        if (end!=text && !*end && parsed==index) return true;
    }
    return false;
}
static bool sc2_cq_parse_fields(sc2CatalogQueryStore_t *s,uint32_t entry,xmlNode *node,char const * parent_path,bool root) {
    uint32_t child_count=0;
    for (xmlNode *c=node ? node->children : NULL;c;c=c->next)
        if (c->type==XML_ELEMENT_NODE) ++child_count;
    uint32_t group_capacity=16;
    while (group_capacity<child_count*2u) {
        if (group_capacity>UINT32_MAX/2u) return false;
        group_capacity*=2u;
    }
    sc2CqSiblingGroup_t *groups=child_count ? calloc(child_count,sizeof(*groups)) : NULL;
    uint32_t *group_slots=child_count ? calloc(group_capacity,sizeof(*group_slots)) : NULL;
    if (child_count && (!groups || !group_slots)) { free(groups); free(group_slots); return false; }
    uint32_t group_count=0;
    for (xmlNode *c=node ? node->children : NULL;c;c=c->next) {
        if (c->type!=XML_ELEMENT_NODE) continue;
        uint32_t at=sc2_cq_xml_name_hash(c->name)&(group_capacity-1);
        while (group_slots[at] && strcmp((char const *)groups[group_slots[at]-1].name,(char const *)c->name))
            at=(at+1)&(group_capacity-1);
        if (!group_slots[at]) {
            group_slots[at]=++group_count;
            groups[group_count-1].name=c->name;
        }
        sc2CqSiblingGroup_t *group=&groups[group_slots[at]-1];
        ++group->total;
        char index[192];
        if (sc2_cq_xml_attr(c,"index",index,sizeof(index))) ++group->explicit_count;
    }
    bool ok=true;
    for (xmlNode *c=node ? node->children : NULL;c;c=c->next) {
        if (c->type!=XML_ELEMENT_NODE) continue;
        char path[512],value[4096],type[64];
        if (!sc2_cq_path(path,sizeof(path),parent_path,c,root)) { ok=false; break; }
        int32_t group_i=sc2_cq_sibling_group_find(groups,group_slots,group_capacity,c->name);
        if (group_i<0) { ok=false; break; }
        sc2CqSiblingGroup_t *group=&groups[group_i];
        char explicit_index[192];
        bool has_explicit=sc2_cq_xml_attr(c,"index",explicit_index,sizeof(explicit_index));
        bool indexed=has_explicit || group->total>1 || sc2_cq_name_ends_array(c->name);
        if (indexed && !has_explicit) {
            uint32_t index=group->next_index;
            while (group->explicit_count && sc2_cq_explicit_index_used(c->parent,c->name,index)) {
                if (index==UINT32_MAX) { ok=false; break; }
                ++index;
            }
            if (!ok) break;
            if (index==UINT32_MAX) { ok=false; break; }
            group->next_index=index+1;
            size_t used=strlen(path);
            if (used>=3 && !strcmp(path+used-3,"[0]") && sc2_cq_has_index_child(c)) {
                path[used-3]='\0'; used-=3;
            }
            int written=snprintf(path+used,sizeof(path)-used,"[%u]",index);
            if (written<0 || (size_t)written>=sizeof(path)-used) { ok=false; break; }
        }
        uint32_t scope=s->query.entries[entry].scope;
        uint32_t name=sc2_cq_intern(s,(char const *)c->name);
        uint32_t flags=(sc2_cq_xml_attr(c,"index",(char[192]){0},192) || sc2_cq_has_index_child(c)) ? SC2_CATALOG_QUERY_ARRAY : 0;
        if (c->children) flags|=SC2_CATALOG_QUERY_SCOPE;
        int32_t category=c->children ? 0 : -1;
        bool has_value=sc2_cq_xml_attr(c,"value",value,sizeof(value));
        if (!has_value && !strcasecmp((char const *)c->name,"AssetArray") &&
            sc2_cq_xml_attr(c,"File",value,sizeof(value))) {
            size_t used=strlen(path);
            int written=snprintf(path+used,sizeof(path)-used,".File");
            if (written<0 || (size_t)written>=sizeof(path)-used) { ok=false; break; }
            has_value=true;
        }
        if (has_value) {
            char *end=NULL; double number=strtod(value,&end);
            if (end!=value && !*end && isfinite(number)) category=strchr(value,'.') ? 3 : 7; else category=1;
        }
        uint32_t type_i=0;
        if (sc2_cq_xml_attr(c,"type",type,sizeof(type))) type_i=sc2_cq_intern(s,type);
        else if (category==0) type_i=sc2_cq_intern(s,"struct");
        else if (category==1) type_i=sc2_cq_intern(s,"string");
        else if (category==3) type_i=sc2_cq_intern(s,"fixed");
        else if (category==7) type_i=sc2_cq_intern(s,"int");
        if (!name || !sc2_cq_add_field(s,scope,name,type_i,category,flags)) { ok=false; break; }
        if (has_value) {
            uint32_t path_i=sc2_cq_intern(s,path),text_i=sc2_cq_intern(s,value);
            if (!path_i || !sc2_cq_add_value(s,entry,path_i,text_i,SC2_CATALOG_QUERY_ANY_PLAYER) ||
                !sc2_cq_add_schema_path(s,scope,path,value)) { ok=false; break; }
        }
        if (c->children && !sc2_cq_parse_fields(s,entry,c,path,false)) { ok=false; break; }
    }
    free(groups); free(group_slots);
    return ok;
}
static bool sc2_cq_parse_doc(sc2CatalogQueryStore_t *s,int32_t catalog,char const * prefix,
        void *context,char const * root,xmlDoc *doc,sc2CatalogQueryReadDoc_t read_doc,uint32_t depth) {
    if (!doc || depth>8) return false;
    xmlNode *top=xmlDocGetRootElement(doc); if (!top) return true;
    if (!strcasecmp((char const *)top->name,"Includes")) {
        for (xmlNode *c=top->children;c;c=c->next) if (c->type==XML_ELEMENT_NODE && !strcasecmp((char const *)c->name,"Catalog")) {
            char path[1024]; if (!sc2_cq_xml_attr(c,"path",path,sizeof(path))) continue;
            xmlDoc *inc=read_doc(context,root,path); if (!inc) continue;
            bool ok=sc2_cq_parse_doc(s,catalog,prefix,context,root,inc,read_doc,depth+1); xmlFreeDoc(inc); if (!ok) return false;
        }
        return true;
    }
    for (xmlNode *n=top->children;n;n=n->next) {
        if (n->type!=XML_ELEMENT_NODE || n->name[0]!='C' || strncasecmp((char const *)n->name+1,prefix,strlen(prefix))) continue;
        char id[256],parent[256],def[16];
        if (!sc2_cq_xml_attr(n,"id",id,sizeof(id))) continue;
        bool has_parent=sc2_cq_xml_attr(n,"parent",parent,sizeof(parent));
        bool is_default=sc2_cq_xml_attr(n,"default",def,sizeof(def)) && atoi(def)!=0;
        uint32_t entry;
        if (!sc2_cq_add_entry(s,catalog,id,has_parent?parent:"",(char const *)n->name,is_default,&entry) ||
            !sc2_cq_parse_fields(s,entry,n,"",true)) return false;
    }
    return true;
}
static bool sc2_catalog_query_load_kind(sc2CatalogQueryStore_t *s,int32_t catalog,char const * prefix,
        char const * const *roots,char const * const *fallback_files,void *context,
        sc2CatalogQueryReadDoc_t read_doc) {
    if (!s || !prefix || !roots || !read_doc) return false;
    for (uint32_t r=0;roots[r];++r) {
        xmlDoc *manifest=read_doc(context,roots[r],"GameData.xml");
        if (manifest) {
            bool ok=sc2_cq_parse_doc(s,catalog,prefix,context,roots[r],manifest,read_doc,0);
            xmlFreeDoc(manifest); if (!ok) return false;
        } else if (fallback_files) {
            for (uint32_t f=0;fallback_files[f];++f) {
                xmlDoc *doc=read_doc(context,roots[r],fallback_files[f]); if (!doc) continue;
                bool ok=sc2_cq_parse_doc(s,catalog,prefix,context,roots[r],doc,read_doc,0);
                xmlFreeDoc(doc); if (!ok) return false;
            }
        }
    }
    for (uint32_t i=0;i<s->query.entry_count;++i) {
        if (s->query.entries[i].catalog!=catalog || !s->parent_ids[i]) continue;
        int32_t p=sc2_cq_entry_find(s,catalog,s->parent_ids[i]);
        if (p>=0) ((sc2CatalogQueryEntry_t *)s->query.entries)[i].parent=(uint32_t)p;
    }
    return true;
}

#endif
