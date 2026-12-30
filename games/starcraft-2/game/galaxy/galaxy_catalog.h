/* galaxy_catalog.h — ability, order, and catalog natives */
#include "games/starcraft-2/common/sc2_map.h"
#include "games/starcraft-2/common/sc2_catalog_query.h"
#include "games/starcraft-2/game/galaxy/galaxy_catalog_enum.h"
#include <math.h>
enum { SC2_GALAXY_CATALOG_OP_SUBTRACT=1, SC2_GALAXY_CATALOG_OP_MULTIPLY=4, SC2_GALAXY_CATALOG_OP_DIVIDE=5, SC2_GALAXY_CATALOG_OP_SET=6 };

#define MAX_GALAXY_ABILCMDS 1024
typedef struct { char ability[64]; int32_t cmd_idx; } sc2GAbilCmd_t;
static sc2GAbilCmd_t sc2_gabilcmds[MAX_GALAXY_ABILCMDS];
static int32_t sc2_gabilcmd_n = 1; /* 1-based; 0 = null */

#define MAX_GALAXY_ORDERS 1024
typedef struct { int32_t abilcmd_h, pt_h, unit_h; int player, target_type; uint32_t flags; } sc2GOrder_t;
static sc2GOrder_t sc2_gorders[MAX_GALAXY_ORDERS];
static int32_t sc2_gorder_n = 1;  /* 1-based; 0 = null */

static uint32_t sc2_AbilityClass(jass_t *j)       { return jass_pushinteger(j, 0); }
static int32_t sc2_abilcmd_id(cstring_t name, int32_t cmd) {
    if (!name || !*name) { fprintf(stderr,"AbilityCommand: empty ability id\n"); return 0; }
    for (int32_t h=1;h<sc2_gabilcmd_n;h++)
        if (sc2_gabilcmds[h].cmd_idx==cmd && !strcmp(sc2_gabilcmds[h].ability,name)) return h;
    if (sc2_gabilcmd_n>=MAX_GALAXY_ABILCMDS) {
        fprintf(stderr,"AbilityCommand: table full for '%s', command %d\n",name,cmd); return 0;
    }
    int32_t h=sc2_gabilcmd_n++;
    snprintf(sc2_gabilcmds[h].ability,sizeof(sc2_gabilcmds[h].ability),"%s",name);
    sc2_gabilcmds[h].cmd_idx=cmd;
    return h;
}
static uint32_t sc2_AbilityCommand(jass_t *j) {
    int32_t h=sc2_abilcmd_id(jass_checkstring(j,1),jass_checkinteger(j,2));
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"abilcmd");
}
static uint32_t sc2_AbilityCommandGetAbility(jass_t *j) {
    int32_t h = sc2_ev_abil(j, 1);
    return jass_pushstring(j, (h > 0 && h < sc2_gabilcmd_n) ? sc2_gabilcmds[h].ability : "");
}
static uint32_t sc2_AbilityCommandGetCommand(jass_t *j) {
    int32_t h = sc2_ev_abil(j, 1);
    return jass_pushinteger(j, (h > 0 && h < sc2_gabilcmd_n) ? sc2_gabilcmds[h].cmd_idx : 0);
}
/* Action index is a higher-level concept (e.g. cast vs auto-cast); stub as 0 for now. */
static uint32_t sc2_AbilityCommandGetAction(jass_t *j) { (void)j; return jass_pushinteger(j, 0); }
static sc2GOrder_t *sc2_order(jass_t *j) {
    int32_t h=(int32_t)(uintptr_t)jass_checkhandle(j,1,"order");
    if (h<=0 || h>=sc2_gorder_n) { jass_rterror(j,"Invalid Galaxy order"); return NULL; }
    return &sc2_gorders[h];
}
static uint32_t sc2_Order(jass_t *j) {
    if (sc2_gorder_n==MAX_GALAXY_ORDERS) { jass_rterror(j,"Galaxy order table full"); return 0; }
    int32_t h=sc2_gorder_n++; sc2_gorders[h]=(sc2GOrder_t){ .abilcmd_h=sc2_ev_abil(j,1), .player=-1 };
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"order");
}
static uint32_t sc2_OrderTargetingPoint(jass_t *j) {
    int32_t abilcmd_h = sc2_ev_abil(j, 1);
    int32_t pt_h      = (int32_t)(uintptr_t)jass_checkhandle(j, 2, "point");
    if (sc2_gorder_n < MAX_GALAXY_ORDERS) {
        int32_t h = sc2_gorder_n++;
        sc2_gorders[h] = (sc2GOrder_t){ .abilcmd_h=abilcmd_h, .pt_h=pt_h, .player=-1, .target_type=1 };
        return jass_pushlighthandle(j, (handle_t)(uintptr_t)h, "order");
    }
    fprintf(stderr, "OrderTargetingPoint: table full (%d entries)\n", MAX_GALAXY_ORDERS);
    return jass_pushnullhandle(j, "order");
}
static uint32_t sc2_OrderTargetingUnit(jass_t *j) {
    int32_t abilcmd_h = sc2_ev_abil(j, 1);
    int32_t unit_h    = (int32_t)(uintptr_t)jass_checkhandle(j, 2, "unit");
    if (sc2_gorder_n < MAX_GALAXY_ORDERS) {
        int32_t h = sc2_gorder_n++;
        sc2_gorders[h] = (sc2GOrder_t){ .abilcmd_h=abilcmd_h, .unit_h=unit_h, .player=-1, .target_type=2 };
        return jass_pushlighthandle(j, (handle_t)(uintptr_t)h, "order");
    }
    return jass_pushnullhandle(j, "order");
}
static uint32_t sc2_OrderSetPlayer(jass_t *j) { sc2_order(j)->player=sc2_player_index(j,2); return 0; }
static uint32_t sc2_OrderGetPlayer(jass_t *j) { return jass_pushinteger(j,sc2_order(j)->player); }
static uint32_t sc2_OrderSetAbilityCommand(jass_t *j) { sc2_order(j)->abilcmd_h=sc2_ev_abil(j,2); return 0; }
static uint32_t sc2_OrderGetAbilityCommand(jass_t *j) { return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_order(j)->abilcmd_h,"abilcmd"); }
static uint32_t sc2_OrderGetTargetType(jass_t *j) { return jass_pushinteger(j,sc2_order(j)->target_type); }
static uint32_t sc2_OrderSetTargetPoint(jass_t *j) {
    sc2GOrder_t *o=sc2_order(j); o->pt_h=(int32_t)(uintptr_t)jass_checkhandle(j,2,"point");
    o->target_type=1; o->unit_h=0; return 0;
}
static uint32_t sc2_OrderGetTargetPoint(jass_t *j) { return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_order(j)->pt_h,"point"); }
static uint32_t sc2_OrderSetTargetUnit(jass_t *j) {
    sc2GOrder_t *o=sc2_order(j); o->unit_h=(int32_t)(uintptr_t)jass_checkhandle(j,2,"unit");
    o->target_type=2; o->pt_h=0; return 0;
}
static uint32_t sc2_OrderGetTargetUnit(jass_t *j) { return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_order(j)->unit_h,"unit"); }
static uint32_t sc2_OrderSetFlag(jass_t *j) {
    sc2GOrder_t *o=sc2_order(j); uint32_t bit=1u<<sc2_checked_index(j,2,32);
    if (jass_checkboolean(j,3)) o->flags |= bit; else o->flags &= ~bit; return 0;
}
static uint32_t sc2_OrderGetFlag(jass_t *j) { return jass_pushboolean(j,(sc2_order(j)->flags & (1u<<sc2_checked_index(j,2,32))) != 0); }
static uint32_t sc2_OrderGetTargetPosition(jass_t *j) {
    sc2GOrder_t *o=sc2_order(j); sc2GPoint_t p;
    if (o->target_type==2) return sc2_unit_location_handle(o->unit_h,&p) ? sc2_point_result(j,p) : jass_pushnullhandle(j,"point");
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)o->pt_h,"point");
}

static uint32_t sc2_CatalogEntryClass(jass_t *j) {
    int32_t catalog = jass_checkinteger(j, 1);
    cstring_t entry = jass_checkstring(j, 2);
    cstring_t scope = SC2_MapCatalogEntryScope(catalog, entry);
    int32_t class_id = 0;
    char name[256];
    if (!scope || !*scope || !SC2_MapCatalogEntryValid(catalog, entry))
        return jass_pushinteger(j, 0);
    snprintf(name, sizeof(name), "c_classId%s", scope);
    (void)jass_globalinteger(j, name, &class_id);
    return jass_pushinteger(j, class_id);
}
static uint32_t sc2_CatalogEntryCount(jass_t *j)  { return jass_pushinteger(j,(int32_t)SC2_MapCatalogEntryCount(jass_checkinteger(j,1))); }
static uint32_t sc2_CatalogEntryGet(jass_t *j) { int32_t i=jass_checkinteger(j,2); return jass_pushstring(j,i<0 ? "" : SC2_MapCatalogEntryGet(jass_checkinteger(j,1),(uint32_t)i)); }
static uint32_t sc2_CatalogEntryIsDefault(jass_t *j) { return jass_pushboolean(j,SC2_MapCatalogEntryDefault(jass_checkinteger(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogEntryIsValid(jass_t *j){ return jass_pushboolean(j,SC2_MapCatalogEntryValid(jass_checkinteger(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogEntryParent(jass_t *j) { return jass_pushstring(j,SC2_MapCatalogEntryParent(jass_checkinteger(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogEntryScope(jass_t *j)  { return jass_pushstring(j,SC2_MapCatalogEntryScope(jass_checkinteger(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogFieldCount(jass_t *j)  { return jass_pushinteger(j,(int32_t)SC2_MapCatalogFieldCount(jass_checkstring(j,1))); }
static uint32_t sc2_CatalogFieldExists(jass_t *j) { return jass_pushboolean(j,SC2_MapCatalogFieldExists(jass_checkstring(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogFieldGet(jass_t *j) { int32_t i=jass_checkinteger(j,2); return jass_pushstring(j,i<0 ? "" : SC2_MapCatalogFieldGet(jass_checkstring(j,1),(uint32_t)i)); }
static uint32_t sc2_CatalogFieldIsArray(jass_t *j){ return jass_pushboolean(j,SC2_MapCatalogFieldIsArray(jass_checkstring(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogFieldIsScope(jass_t *j){ return jass_pushboolean(j,SC2_MapCatalogFieldIsScope(jass_checkstring(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogFieldType(jass_t *j)   { return jass_pushstring(j,SC2_MapCatalogFieldType(jass_checkstring(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogFieldTypeCategory(jass_t *j) { return jass_pushinteger(j,SC2_MapCatalogFieldTypeCategory(jass_checkstring(j,1),jass_checkstring(j,2))); }
static uint32_t sc2_CatalogFieldValueCount(jass_t *j){ return jass_pushinteger(j,(int32_t)SC2_MapCatalogFieldValueCount(jass_checkinteger(j,1),jass_checkstring(j,2),jass_checkstring(j,3),jass_checkinteger(j,4))); }
static uint32_t sc2_CatalogFieldValueGet(jass_t *j){
    int32_t catalog=jass_checkinteger(j,1); cstring_t entry=jass_checkstring(j,2);
    cstring_t field=jass_checkstring(j,3); int32_t player=jass_checkinteger(j,4);
    cstring_t value=SC2_MapCatalogFieldValue(catalog,entry,field,player);
    return jass_pushstring(j,value);
}
static bool sc2_catalog_enum_value(jass_t *j,int32_t catalog,cstring_t entry,cstring_t field,
                                   cstring_t value,int32_t *out) {
    return sc2_catalog_enum_value_for_scope(j,SC2_MapCatalogEntryScope(catalog,entry),field,value,out);
}
static int32_t sc2_catalog_field_value_as_int(jass_t *j,int32_t catalog,cstring_t entry,
                                               cstring_t field,int32_t player) {
    cstring_t text=SC2_MapCatalogFieldValue(catalog,entry,field,player);
    if (!text || !*text) return 0;
    while (isspace((unsigned char)*text)) ++text;
    char *end=NULL; long number=strtol(text,&end,10);
    if (end!=text && number>=INT32_MIN && number<=INT32_MAX) {
        while (isspace((unsigned char)*end)) ++end;
        if (!*end) return (int32_t)number;
    }
    int32_t value=0;
    if (sc2_catalog_enum_value(j,catalog,entry,field,text,&value)) return value;
    jass_rterror(j,"CatalogFieldValueGetAsInt: value is not numeric or a declared catalog enum");
    return 0;
}
static uint32_t sc2_CatalogFieldValueGetAsInt(jass_t *j) {
    return jass_pushinteger(j,sc2_catalog_field_value_as_int(j,jass_checkinteger(j,1),jass_checkstring(j,2),jass_checkstring(j,3),jass_checkinteger(j,4)));
}
static uint32_t sc2_CatalogFieldValueSet(jass_t *j){ return jass_pushboolean(j,SC2_MapCatalogFieldValueSet(jass_checkinteger(j,1),jass_checkstring(j,2),jass_checkstring(j,3),jass_checkinteger(j,4),jass_checkstring(j,5))); }
static bool sc2_catalog_reference_parse(jass_t *j,cstring_t reference,int32_t *catalog,
                                        char *entry,size_t entry_capacity,
                                        char *field,size_t field_capacity) {
    char catalog_name[96], global_name[128];
    if (!sc2_catalog_reference_parts(reference,catalog_name,sizeof(catalog_name),entry,entry_capacity,field,field_capacity)) return false;
    snprintf(global_name,sizeof(global_name),"c_gameCatalog%s",catalog_name);
    if (!jass_globalinteger(j,global_name,catalog)) return false;
    return true;
}
static uint32_t sc2_CatalogReferenceGet(jass_t *j) {
    char entry[256],field[1024]; int32_t catalog;
    if (!sc2_catalog_reference_parse(j,jass_checkstring(j,1),&catalog,entry,sizeof(entry),field,sizeof(field)))
        return jass_pushstring(j,"");
    return jass_pushstring(j,SC2_MapCatalogFieldValue(catalog,entry,field,jass_checkinteger(j,2)));
}
static uint32_t sc2_CatalogReferenceCount(jass_t *j) {
    char entry[256],field[1024]; int32_t catalog;
    uint32_t count=sc2_catalog_reference_parse(j,jass_checkstring(j,1),&catalog,entry,sizeof(entry),field,sizeof(field))
        ? SC2_MapCatalogFieldValueCount(catalog,entry,field,jass_checkinteger(j,2)) : 0;
    return jass_pushinteger(j,(int32_t)count);
}
static uint32_t sc2_CatalogReferenceGetAsInt(jass_t *j) {
    char entry[256],field[1024]; int32_t catalog;
    int32_t value=sc2_catalog_reference_parse(j,jass_checkstring(j,1),&catalog,entry,sizeof(entry),field,sizeof(field))
        ? sc2_catalog_field_value_as_int(j,catalog,entry,field,jass_checkinteger(j,2)) : 0;
    return jass_pushinteger(j,value);
}
static bool sc2_catalog_value_modify(int32_t catalog,cstring_t entry,cstring_t path,
                                     int32_t player,cstring_t rhs,int32_t operation);
static uint32_t sc2_CatalogReferenceModify(jass_t *j) {
    char entry[256],field[1024]; int32_t catalog;
    bool ok=sc2_catalog_reference_parse(j,jass_checkstring(j,1),&catalog,entry,sizeof(entry),field,sizeof(field)) &&
        sc2_catalog_value_modify(catalog,entry,field,jass_checkinteger(j,2),jass_checkstring(j,3),jass_checkinteger(j,4));
    return jass_pushboolean(j,ok);
}
static uint32_t sc2_CatalogReferenceSet(jass_t *j) {
    char entry[256],field[1024]; int32_t catalog;
    bool ok=sc2_catalog_reference_parse(j,jass_checkstring(j,1),&catalog,entry,sizeof(entry),field,sizeof(field)) &&
        SC2_MapCatalogFieldValueSet(catalog,entry,field,jass_checkinteger(j,2),jass_checkstring(j,3));
    return jass_pushboolean(j,ok);
}
static uint32_t sc2_CatalogLinkReplace(jass_t *j) {
    (void)SC2_MapCatalogLinkReplace(jass_checkinteger(j,1),jass_checkinteger(j,2),jass_checkstring(j,3),jass_checkstring(j,4));
    return 0;
}
static uint32_t sc2_CatalogLinkReplacement(jass_t *j) {
    return jass_pushstring(j,SC2_MapCatalogLinkReplacement(jass_checkinteger(j,1),jass_checkinteger(j,2),jass_checkstring(j,3)));
}
static uint32_t sc2_CatalogFieldValueModify(jass_t *j) {
    int32_t catalog=jass_checkinteger(j,1),player=jass_checkinteger(j,4),operation=jass_checkinteger(j,6);
    cstring_t entry=jass_checkstring(j,2),path=jass_checkstring(j,3),rhs=jass_checkstring(j,5);
    return jass_pushboolean(j,sc2_catalog_value_modify(catalog,entry,path,player,rhs,operation));
}
static bool sc2_catalog_value_modify(int32_t catalog,cstring_t entry,cstring_t path,int32_t player,cstring_t rhs,int32_t operation) {
    if (!entry || !path || !rhs) return false;
    if (operation==SC2_GALAXY_CATALOG_OP_SET) return SC2_MapCatalogFieldValueSet(catalog,entry,path,player,rhs);
    if (operation<0 || operation>5) return false;
    cstring_t base_text=SC2_MapCatalogFieldValueDefault(catalog,SC2_MapCatalogLinkReplacement(player,catalog,entry),path);
    cstring_t current=SC2_MapCatalogFieldValue(catalog,entry,path,player);
    if (!current || !*current) current=base_text;
    if (!current || !*current) return false;
    if (!base_text) base_text="";
    char *end_a=NULL,*end_base=NULL,*end_b=NULL; double a=strtod(current,&end_a),base=strtod(base_text,&end_base),b=strtod(rhs,&end_b);
    if (end_a==current || *end_a || end_b==rhs || *end_b || !isfinite(a) || !isfinite(b)) return false;
    if ((operation==2 || operation==3) && (!base_text || end_base==base_text || *end_base || !isfinite(base))) return false;
    double result;
    switch (operation) {
        case 0: result=a+b; break;
        case 1: result=a-b; break;
        case 2: result=a+(base*b); break;
        case 3: result=a-(base*b); break;
        case 4: result=a*b; break;
        case 5: if (b==0.0) return false; result=a/b; break;
        default: return false;
    }
    if (!isfinite(result)) return false;
    char value[64]; snprintf(value,sizeof(value),"%.9g",result);
    return SC2_MapCatalogFieldValueSet(catalog,entry,path,player,value);
}
