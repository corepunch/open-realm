#ifndef SC2_CATALOG_QUERY_H
#define SC2_CATALOG_QUERY_H

/* Flat map-owned view of authored catalog data. Parsers can discard each XML
 * document after interning its entry, schema and leaf-value strings here. */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include <limits.h>
#include <ctype.h>
#include <string.h>

typedef struct {
    int32_t catalog;              /* Galaxy catalog enum */
    uint32_t id;                  /* interned entry id */
    uint32_t parent;              /* entry index, UINT32_MAX when absent */
    uint32_t scope;               /* interned schema scope */
    uint32_t flags;
} sc2CatalogQueryEntry_t;
typedef struct {
    uint32_t scope;               /* interned schema scope */
    uint32_t name;                /* interned field name */
    uint32_t type;                /* interned field type name */
    int32_t type_category;        /* c_catalogFieldType* value */
    uint32_t flags;
    uint32_t path_template;       /* canonical full path, [] wildcards */
    uint32_t default_text;       /* typed empty default when no authored value */
} sc2CatalogQueryField_t;
typedef struct {
    uint32_t entry;               /* owning entry index */
    uint32_t path;                /* interned full field path */
    uint32_t text;                /* interned authored value */
    int32_t player;               /* -1 means player agnostic */
} sc2CatalogQueryValue_t;
typedef struct {
    uint32_t entry;
    char const *path;
    int32_t player;
    char const *text;             /* stable, map-owned string */
} sc2CatalogQueryOverride_t;
typedef struct { int32_t player,catalog; char from[128],to[128]; } sc2CatalogLinkReplacement_t;

static inline cstring_t sc2_catalog_link_replacement_get(sc2CatalogLinkReplacement_t const *items,
        uint32_t count,int32_t player,int32_t catalog,cstring_t id) {
    if (!id) return "";
    for (uint32_t i=0;i<count;++i)
        if (items[i].player==player && items[i].catalog==catalog && !strcmp(items[i].from,id)) return items[i].to;
    return id;
}
static inline bool sc2_catalog_link_replacement_update(sc2CatalogLinkReplacement_t *items,
        uint32_t *count,uint32_t capacity,int32_t player,int32_t catalog,cstring_t from,cstring_t to) {
    if (!items || !count || !from || !*from || !to || strlen(from)>=sizeof(items[0].from) || strlen(to)>=sizeof(items[0].to)) return false;
    for (uint32_t i=0;i<*count;++i) if (items[i].player==player && items[i].catalog==catalog && !strcmp(items[i].from,from)) {
        if (!*to) { memmove(&items[i],&items[i+1],(size_t)(*count-i-1)*sizeof(*items)); --*count; }
        else snprintf(items[i].to,sizeof(items[i].to),"%s",to);
        return true;
    }
    if (!*to) return true;
    if (*count>=capacity) return false;
    items[*count].player=player; items[*count].catalog=catalog;
    snprintf(items[*count].from,sizeof(items[*count].from),"%s",from);
    snprintf(items[*count].to,sizeof(items[*count].to),"%s",to);
    ++*count;
    return true;
}

static inline bool sc2_catalog_reference_parts(cstring_t reference,char *catalog,size_t catalog_capacity,
        char *entry,size_t entry_capacity,char *field,size_t field_capacity) {
    char const *first=reference?strchr(reference,','):NULL,*second=first?strchr(first+1,','):NULL;
    if (!first || !second || first==reference || second==first+1 || !second[1]) return false;
    size_t nc=(size_t)(first-reference),ne=(size_t)(second-first-1),nf=strlen(second+1);
    if (nc>=catalog_capacity || ne>=entry_capacity || nf>=field_capacity) return false;
    memcpy(catalog,reference,nc); catalog[nc]='\0'; memcpy(entry,first+1,ne); entry[ne]='\0';
    memcpy(field,second+1,nf+1); return true;
}
typedef struct {
    sc2CatalogQueryEntry_t const *entries;
    uint32_t entry_count;
    sc2CatalogQueryField_t const *fields;
    uint32_t field_count;
    sc2CatalogQueryValue_t const *values;
    uint32_t value_count;
    sc2CatalogQueryOverride_t *overrides;
    uint32_t override_count, override_capacity;
    char const *const *strings;   /* index zero is the empty string */
    uint32_t string_count;
    uint32_t const *string_lookup; uint32_t string_lookup_capacity;
    uint32_t const *entry_lookup; uint32_t entry_lookup_capacity;
    uint32_t const *value_lookup; uint32_t value_lookup_capacity;
} sc2CatalogQuery_t;

enum { SC2_CATALOG_QUERY_ARRAY=1u, SC2_CATALOG_QUERY_SCOPE=2u,
       SC2_CATALOG_QUERY_ENTRY_DEFINED=1u, SC2_CATALOG_QUERY_ENTRY_DEFAULT=2u,
       SC2_CATALOG_QUERY_SCHEMA_PATH=4u, SC2_CATALOG_QUERY_TYPED_DEFAULT=8u };
#define SC2_CATALOG_QUERY_NO_ENTRY UINT32_MAX
#define SC2_CATALOG_QUERY_ANY_PLAYER (-1)

static inline char const *sc2_catalog_query_string(sc2CatalogQuery_t const *q,uint32_t i) {
    return q && q->strings && i<q->string_count && q->strings[i] ? q->strings[i] : "";
}
static inline uint32_t sc2_catalog_query_hash(uint32_t const *words,uint32_t count) {
    uint32_t h=2166136261u; for (uint32_t i=0;i<count;++i) { h=(h^(words[i]&255u))*16777619u; h=(h^((words[i]>>8)&255u))*16777619u; h=(h^((words[i]>>16)&255u))*16777619u; h=(h^(words[i]>>24))*16777619u; } return h ? h : 1;
}
static inline uint32_t sc2_catalog_query_string_index(sc2CatalogQuery_t const *q,char const *text) {
    if (!q || !text || !*text) return 0;
    if (q->string_lookup && q->string_lookup_capacity) {
        uint32_t h=2166136261u; for (char const *p=text;*p;++p) h=(h^(unsigned char)*p)*16777619u;
        uint32_t at=(h ? h : 1)&(q->string_lookup_capacity-1);
        while (q->string_lookup[at]) { uint32_t i=q->string_lookup[at]; if (i<q->string_count && !strcmp(sc2_catalog_query_string(q,i),text)) return i; at=(at+1)&(q->string_lookup_capacity-1); }
        return UINT32_MAX;
    }
    for (uint32_t i=1;i<q->string_count;++i) if (!strcmp(sc2_catalog_query_string(q,i),text)) return i;
    return UINT32_MAX;
}
static inline int32_t sc2_catalog_query_entry_index(sc2CatalogQuery_t const *q,int32_t catalog,char const *id) {
    if (!q || !id) return -1;
    if (q->entry_lookup && q->entry_lookup_capacity) {
        uint32_t key[2]={(uint32_t)catalog,sc2_catalog_query_string_index(q,id)};
        if (key[1]==UINT32_MAX || !key[1]) return -1;
        uint32_t at=sc2_catalog_query_hash(key,2)&(q->entry_lookup_capacity-1);
        while (q->entry_lookup[at]) { uint32_t i=q->entry_lookup[at]-1; if (i<q->entry_count && q->entries[i].catalog==catalog && q->entries[i].id==key[1]) return (int32_t)i; at=(at+1)&(q->entry_lookup_capacity-1); }
        return -1;
    }
    for (uint32_t i=0;i<q->entry_count;++i) if (q->entries[i].catalog==catalog && !strcmp(sc2_catalog_query_string(q,q->entries[i].id),id)) return (int32_t)i;
    return -1;
}
static inline uint32_t sc2_catalog_query_entry_count(sc2CatalogQuery_t const *q,int32_t catalog) {
    uint32_t n=0;
    /* Retail's native contract includes unresolved references in enumeration;
       callers use CatalogEntryIsValid to distinguish them. */
    if (q) for (uint32_t i=0;i<q->entry_count;++i) n+=(q->entries[i].catalog==catalog);
    return n;
}
static inline char const *sc2_catalog_query_entry_get(sc2CatalogQuery_t const *q,int32_t catalog,uint32_t index) {
    /* Galaxy CatalogEntryGet is one-based; index 0 and out-of-range values
       return the empty entry. */
    if (!q || !index) return "";
    --index;
    for (uint32_t i=0;i<q->entry_count;++i) if (q->entries[i].catalog==catalog) {
        if (!index--) return sc2_catalog_query_string(q,q->entries[i].id);
    }
    return "";
}
static inline bool sc2_catalog_query_entry_valid(sc2CatalogQuery_t const *q,int32_t catalog,char const *id) {
    int32_t i=sc2_catalog_query_entry_index(q,catalog,id);
    return i>=0 && (q->entries[i].flags&SC2_CATALOG_QUERY_ENTRY_DEFINED)!=0;
}
static inline bool sc2_catalog_query_entry_default(sc2CatalogQuery_t const *q,int32_t catalog,char const *id) {
    int32_t i=sc2_catalog_query_entry_index(q,catalog,id);
    return i>=0 && (q->entries[i].flags&SC2_CATALOG_QUERY_ENTRY_DEFAULT)!=0;
}
static inline char const *sc2_catalog_query_entry_parent(sc2CatalogQuery_t const *q,int32_t catalog,char const *id) {
    int32_t i=sc2_catalog_query_entry_index(q,catalog,id);
    if (i<0) return "";
    uint32_t p=q->entries[i].parent;
    return p<q->entry_count ? sc2_catalog_query_string(q,q->entries[p].id) : "";
}
static inline char const *sc2_catalog_query_entry_scope(sc2CatalogQuery_t const *q,int32_t catalog,char const *id) {
    int32_t i=sc2_catalog_query_entry_index(q,catalog,id);
    return i<0 ? "" : sc2_catalog_query_string(q,q->entries[i].scope);
}
static inline uint32_t sc2_catalog_query_field_count(sc2CatalogQuery_t const *q,char const *scope) {
    uint32_t n=0;
    if (q && scope) for (uint32_t i=0;i<q->field_count;++i)
        n+=!strcmp(sc2_catalog_query_string(q,q->fields[i].scope),scope);
    return n;
}
static inline int32_t sc2_catalog_query_field_index(sc2CatalogQuery_t const *q,char const *scope,char const *name) {
    if (!q || !scope || !name) return -1;
    for (uint32_t i=0;i<q->field_count;++i)
        if (!(q->fields[i].flags&SC2_CATALOG_QUERY_SCHEMA_PATH) &&
            !strcmp(sc2_catalog_query_string(q,q->fields[i].scope),scope) &&
            !strcmp(sc2_catalog_query_string(q,q->fields[i].name),name)) return (int32_t)i;
    return -1;
}
static inline char const *sc2_catalog_query_field_get(sc2CatalogQuery_t const *q,char const *scope,uint32_t index) {
    if (!q || !scope) return "";
    for (uint32_t i=0;i<q->field_count;++i) if (!(q->fields[i].flags&SC2_CATALOG_QUERY_SCHEMA_PATH) && !strcmp(sc2_catalog_query_string(q,q->fields[i].scope),scope)) {
        if (!index--) return sc2_catalog_query_string(q,q->fields[i].name);
    }
    return "";
}
static inline bool sc2_catalog_query_field_exists(sc2CatalogQuery_t const *q,char const *scope,char const *name) {
    return sc2_catalog_query_field_index(q,scope,name)>=0;
}
static inline bool sc2_catalog_query_field_is_array(sc2CatalogQuery_t const *q,char const *scope,char const *name) {
    int32_t i=sc2_catalog_query_field_index(q,scope,name);
    return i>=0 && (q->fields[i].flags&SC2_CATALOG_QUERY_ARRAY)!=0;
}
static inline bool sc2_catalog_query_field_is_scope(sc2CatalogQuery_t const *q,char const *scope,char const *name) {
    int32_t i=sc2_catalog_query_field_index(q,scope,name);
    return i>=0 && (q->fields[i].flags&SC2_CATALOG_QUERY_SCOPE)!=0;
}
static inline char const *sc2_catalog_query_field_type(sc2CatalogQuery_t const *q,char const *scope,char const *name) {
    int32_t i=sc2_catalog_query_field_index(q,scope,name);
    return i<0 ? "" : sc2_catalog_query_string(q,q->fields[i].type);
}
static inline int32_t sc2_catalog_query_field_type_category(sc2CatalogQuery_t const *q,char const *scope,char const *name) {
    int32_t i=sc2_catalog_query_field_index(q,scope,name);
    return i<0 ? -1 : q->fields[i].type_category;
}
static inline int32_t sc2_catalog_query_resolve_entry(sc2CatalogQuery_t const *q,int32_t catalog,char const *id) {
    return sc2_catalog_query_entry_index(q,catalog,id);
}
static inline int32_t sc2_catalog_query_value_index(sc2CatalogQuery_t const *q,uint32_t entry,char const *path,int32_t player) {
    if (q && q->value_lookup && q->value_lookup_capacity) {
        uint32_t p=sc2_catalog_query_string_index(q,path);
        if (p==UINT32_MAX) return -1;
        uint32_t key[3]={entry,p,(uint32_t)player}; uint32_t at=sc2_catalog_query_hash(key,3)&(q->value_lookup_capacity-1);
        while (q->value_lookup[at]) { uint32_t i=q->value_lookup[at]-1; if (i<q->value_count && q->values[i].entry==entry && q->values[i].path==p && q->values[i].player==player) return (int32_t)i; at=(at+1)&(q->value_lookup_capacity-1); }
        return -1;
    }
    if (!q || !path) return -1;
    for (uint32_t i=0;i<q->value_count;++i) if (q->values[i].entry==entry && q->values[i].player==player && !strcmp(sc2_catalog_query_string(q,q->values[i].path),path)) return (int32_t)i;
    return -1;
}
static inline bool sc2_catalog_query_path_matches(char const *pattern,char const *path) {
    if (!pattern || !path) return false;
    while (*pattern && *path) {
        if (pattern[0]=='[' && pattern[1]==']') {
            if (*path!='[') return false;
            char const *end=strchr(path,']'); if (!end || end==path+1) return false;
            pattern+=2; path=end+1; continue;
        }
        if (*pattern++!=*path++) return false;
    }
    return !*pattern && !*path;
}
static inline char const *sc2_catalog_query_typed_default(sc2CatalogQuery_t const *q,uint32_t entry,char const *path) {
    if (!q || entry>=q->entry_count || !path) return "";
    uint32_t scope=q->entries[entry].scope;
    for (uint32_t i=0;i<q->field_count;++i) {
        sc2CatalogQueryField_t const *f=&q->fields[i];
        if (f->scope==scope && (f->flags&SC2_CATALOG_QUERY_SCHEMA_PATH) &&
            (f->flags&SC2_CATALOG_QUERY_TYPED_DEFAULT) &&
            sc2_catalog_query_path_matches(sc2_catalog_query_string(q,f->path_template),path)) {
            for (uint32_t v=0;v<q->value_count;++v)
                if (q->values[v].entry<q->entry_count && q->entries[q->values[v].entry].scope==scope &&
                    !strcmp(sc2_catalog_query_string(q,q->values[v].path),path))
                    return sc2_catalog_query_string(q,f->default_text);
        }
    }
    return "";
}
static inline char const *sc2_catalog_query_field_value(sc2CatalogQuery_t const *q,int32_t catalog,char const *id,char const *path,int32_t player) {
    int32_t entry=sc2_catalog_query_resolve_entry(q,catalog,id);
    if (entry<0 || !path) return "";
    for (uint32_t depth=0;depth<q->entry_count;++depth) {
        for (uint32_t i=0;i<q->override_count;++i) {
            sc2CatalogQueryOverride_t const *o=&q->overrides[i];
            if (o->entry==(uint32_t)entry && o->path && !strcmp(o->path,path) && o->player==player) return o->text ? o->text : "";
        }
        int32_t vi=sc2_catalog_query_value_index(q,(uint32_t)entry,path,player);
        if (vi<0) vi=sc2_catalog_query_value_index(q,(uint32_t)entry,path,SC2_CATALOG_QUERY_ANY_PLAYER);
        if (vi>=0) return sc2_catalog_query_string(q,q->values[vi].text);
        uint32_t parent=q->entries[entry].parent;
        if (parent>=q->entry_count) break;
        entry=(int32_t)parent;
    }
    return sc2_catalog_query_typed_default(q,(uint32_t)sc2_catalog_query_entry_index(q,catalog,id),path);
}
static inline bool sc2_catalog_query_value_for_player(sc2CatalogQueryValue_t const *v,int32_t player) {
    return v->player==player || v->player==SC2_CATALOG_QUERY_ANY_PLAYER;
}
static inline char const *sc2_catalog_query_field_value_default(sc2CatalogQuery_t const *q,int32_t catalog,char const *id,char const *path) {
    int32_t entry=sc2_catalog_query_entry_index(q,catalog,id); if (entry<0 || !path) return "";
    for (uint32_t depth=0;depth<q->entry_count;++depth) {
        int32_t vi=sc2_catalog_query_value_index(q,(uint32_t)entry,path,SC2_CATALOG_QUERY_ANY_PLAYER);
        if (vi>=0) return sc2_catalog_query_string(q,q->values[vi].text);
        uint32_t parent=q->entries[entry].parent; if (parent>=q->entry_count) break; entry=(int32_t)parent;
    }
    return sc2_catalog_query_typed_default(q,(uint32_t)sc2_catalog_query_entry_index(q,catalog,id),path);
}
static inline uint32_t sc2_catalog_query_field_value_count(sc2CatalogQuery_t const *q,int32_t catalog,char const *id,char const *path,int32_t player) {
    if (!q || !path || !*path) return 0;
    if (*sc2_catalog_query_field_value(q,catalog,id,path,player)) return 1;
    int32_t initial=sc2_catalog_query_entry_index(q,catalog,id); if (initial<0) return 0;
    size_t base_len=strlen(path); uint32_t count=0;
    for (uint32_t i=0;i<q->value_count;++i) {
        sc2CatalogQueryValue_t const *v=&q->values[i];
        if (!sc2_catalog_query_value_for_player(v,player)) continue;
        char const *candidate=sc2_catalog_query_string(q,v->path);
        if (strncmp(candidate,path,base_len) || candidate[base_len]!='[') continue;
        char const *close=strchr(candidate+base_len+1,']');
        if (!close || (close[1] && close[1]!='.')) continue;
        bool belongs=false; uint32_t at=(uint32_t)initial;
        for (uint32_t depth=0;depth<q->entry_count;++depth) {
            if (at==v->entry) { belongs=true; break; }
            uint32_t parent=q->entries[at].parent; if (parent>=q->entry_count) break; at=parent;
        }
        if (!belongs) continue;
        bool seen=false;
        for (uint32_t j=0;j<i && !seen;++j) {
            sc2CatalogQueryValue_t const *prior=&q->values[j]; if (!sc2_catalog_query_value_for_player(prior,player)) continue;
            char const *p=sc2_catalog_query_string(q,prior->path);
            if (strncmp(p,path,base_len) || p[base_len]!='[') continue;
            char const *pc=strchr(p+base_len+1,']'); if (!pc || (pc[1] && pc[1]!='.')) continue;
            if ((uint32_t)(pc-(p+base_len))==(uint32_t)(close-(candidate+base_len)) && !strncmp(p+base_len, candidate+base_len, (size_t)(close-(candidate+base_len))+1)) {
                uint32_t chain=(uint32_t)initial;
                for (uint32_t d=0;d<q->entry_count;++d) { if (chain==prior->entry) { seen=true; break; } uint32_t parent=q->entries[chain].parent; if(parent>=q->entry_count) break; chain=parent; }
            }
        }
        if (!seen) ++count;
    }
    return count;
}
static inline bool sc2_catalog_query_field_value_as_int(sc2CatalogQuery_t const *q,int32_t catalog,char const *id,char const *path,int32_t player,int32_t *out) {
    char const *s=sc2_catalog_query_field_value(q,catalog,id,path,player);
    if (!out || !s || !*s) return false;
    while (isspace((unsigned char)*s)) ++s;
    char *end=NULL; long value=strtol(s,&end,10);
    if (end==s || value<INT32_MIN || value>INT32_MAX) return false;
    while (isspace((unsigned char)*end)) ++end;
    if (*end) return false;
    *out=(int32_t)value; return true;
}
static inline bool sc2_catalog_query_field_value_set(sc2CatalogQuery_t *q,int32_t catalog,char const *id,char const *path,int32_t player,char const *value) {
    int32_t entry=sc2_catalog_query_resolve_entry(q,catalog,id);
    if (entry<0 || !path || !value) return false;
    char root[128]; size_t n=0;
    while (path[n] && path[n]!='[' && path[n]!='.' && n+1<sizeof(root)) { root[n]=path[n]; ++n; }
    if (path[n] && path[n]!='[' && path[n]!='.') return false;
    root[n]='\0';
    if (!n || sc2_catalog_query_field_index(q,sc2_catalog_query_string(q,q->entries[entry].scope),root)<0 || !q->overrides) return false;
    for (uint32_t i=0;i<q->override_count;++i) {
        sc2CatalogQueryOverride_t *o=&q->overrides[i];
        if (o->entry==(uint32_t)entry && o->path && !strcmp(o->path,path) && o->player==player) { o->text=value; return true; }
    }
    if (q->override_count>=q->override_capacity) return false;
    q->overrides[q->override_count++]=(sc2CatalogQueryOverride_t){(uint32_t)entry,path,player,value};
    return true;
}
enum {
    SC2_CATALOG_QUERY_OP_ADD=0, SC2_CATALOG_QUERY_OP_SUBTRACT=1,
    SC2_CATALOG_QUERY_OP_ADD_BASE_MULTIPLY=2, SC2_CATALOG_QUERY_OP_SUBTRACT_BASE_MULTIPLY=3,
    SC2_CATALOG_QUERY_OP_MULTIPLY=4, SC2_CATALOG_QUERY_OP_DIVIDE=5,
    SC2_CATALOG_QUERY_OP_SET=6
};
static inline bool sc2_catalog_query_field_value_modify(sc2CatalogQuery_t *q,int32_t catalog,char const *id,
        char const *path,int32_t player,char const *rhs,int32_t operation,char *owned_text,size_t owned_size) {
    if (!rhs || !owned_text || !owned_size) return false;
    if (operation==SC2_CATALOG_QUERY_OP_SET) {
        if (strlen(rhs)>=owned_size) return false;
        strcpy(owned_text,rhs);
        return sc2_catalog_query_field_value_set(q,catalog,id,path,player,owned_text);
    }
    if (operation<SC2_CATALOG_QUERY_OP_ADD || operation>SC2_CATALOG_QUERY_OP_SET) return false;
    char const *base_text=sc2_catalog_query_field_value_default(q,catalog,id,path);
    char const *current=sc2_catalog_query_field_value(q,catalog,id,path,player);
    if (!*current) current=base_text;
    if (!*current) return false;
    char *end_a=NULL,*end_base=NULL,*end_b=NULL;
    double a=strtod(current,&end_a),base=strtod(base_text,&end_base),b=strtod(rhs,&end_b);
    if (end_a==current || *end_a || end_b==rhs || *end_b || !isfinite(a) || !isfinite(b)) return false;
    if ((operation==SC2_CATALOG_QUERY_OP_ADD_BASE_MULTIPLY || operation==SC2_CATALOG_QUERY_OP_SUBTRACT_BASE_MULTIPLY) &&
        (end_base==base_text || *end_base || !isfinite(base))) return false;
    double result;
    switch (operation) {
        case SC2_CATALOG_QUERY_OP_ADD: result=a+b; break;
        case SC2_CATALOG_QUERY_OP_SUBTRACT: result=a-b; break;
        case SC2_CATALOG_QUERY_OP_ADD_BASE_MULTIPLY: result=a+(base*b); break;
        case SC2_CATALOG_QUERY_OP_SUBTRACT_BASE_MULTIPLY: result=a-(base*b); break;
        case SC2_CATALOG_QUERY_OP_MULTIPLY: result=a*b; break;
        case SC2_CATALOG_QUERY_OP_DIVIDE: if (b==0.0) return false; result=a/b; break;
        default: return false;
    }
    if (!isfinite(result)) return false;
    int n=snprintf(owned_text,owned_size,"%.9g",result);
    return n>=0 && (size_t)n<owned_size && sc2_catalog_query_field_value_set(q,catalog,id,path,player,owned_text);
}
#endif
