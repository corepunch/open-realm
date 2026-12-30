#ifndef SC2_GALAXY_CATALOG_ENUM_H
#define SC2_GALAXY_CATALOG_ENUM_H

#include <ctype.h>
#include <string.h>

static bool sc2_catalog_enum_value_for_scope(jass_t *j,char const *scope,char const *field,
                                             char const *value,int32_t *out) {
    if (!scope || scope[0]!='C' || !scope[1] || !field || !*field || !value || !*value) return false;
    char const *field_name=strrchr(field,'.'); field_name=field_name ? field_name+1 : field;
    size_t field_len=strcspn(field_name,"[");
    size_t scope_len=strlen(scope+1),value_len=strlen(value);
    if (!scope_len || scope_len+field_len+value_len+4>=256) return false;
    char name[256]; size_t at=0;
    memcpy(name,"c_",2); at=2;
    for (size_t i=0;i<scope_len;++i) name[at++]=(char)(i ? scope[i+1] : tolower((unsigned char)scope[i+1]));
    memcpy(name+at,field_name,field_len); at+=field_len;
    memcpy(name+at,value,value_len); at+=value_len; name[at]='\0';
    return jass_globalinteger(j,name,out);
}

#endif
