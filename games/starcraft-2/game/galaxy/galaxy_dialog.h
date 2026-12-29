/* Dynamic Galaxy dialogs backed by the server HUD frame serializer. */
static uint32_t sc2_DialogCreate(jass_t *j) {
    int32_t w=jass_checkinteger(j,1), h=jass_checkinteger(j,2), a=jass_checkinteger(j,3);
    int32_t x=jass_checkinteger(j,4), y=jass_checkinteger(j,5); bool modal=jass_checkboolean(j,6);
    int32_t id=SC2_HUD_DialogCreate(w,h,a,x,y,modal);
    if (!id) { jass_rterror(j,"DialogCreate: invalid geometry or dialog capacity exhausted"); return 0; }
    return jass_pushinteger(j,id);
}
static uint32_t sc2_DialogLastCreated(jass_t *j) { return jass_pushinteger(j,SC2_HUD_DialogLastCreated()); }
static uint32_t sc2_DialogDestroy(jass_t *j) {
    int32_t id=jass_checkinteger(j,1); if(!SC2_HUD_DialogDestroy(id)) jass_rterror(j,"DialogDestroy: invalid dialog"); return 0;
}
static uint32_t sc2_DialogSetPosition(jass_t *j) {
    int32_t id=jass_checkinteger(j,1), a=jass_checkinteger(j,2), x=jass_checkinteger(j,3), y=jass_checkinteger(j,4);
    if(!SC2_HUD_DialogSetPosition(id,a,x,y)) jass_rterror(j,"DialogSetPosition: invalid dialog or anchor"); return 0;
}
static uint32_t sc2_DialogSetVisible(jass_t *j) {
    int32_t id=jass_checkinteger(j,1); sc2GGroup_t *g=sc2_player_group_arg(j,2); bool v=jass_checkboolean(j,3);
    if(!g){jass_rterror(j,"DialogSetVisible: invalid playergroup");return 0;}
    for(int32_t i=0;i<g->count;i++) if(!SC2_HUD_DialogSetVisible(id,(uint32_t)g->items[i],v)){jass_rterror(j,"DialogSetVisible: invalid dialog or player");return 0;} return 0;
}
static uint32_t sc2_DialogSetImage(jass_t *j) {
    int32_t d=jass_checkinteger(j,1); cstring_t image=jass_checkstring(j,2);
    if(!SC2_HUD_DialogSetImage(d,image))jass_rterror(j,"DialogSetImage: invalid dialog or unresolved image");return 0;
}
static uint32_t sc2_DialogSetImageVisible(jass_t *j) {
    int32_t d=jass_checkinteger(j,1);bool v=jass_checkboolean(j,2);
    if(!SC2_HUD_DialogSetImageVisible(d,v))jass_rterror(j,"DialogSetImageVisible: invalid dialog");return 0;
}
static uint32_t sc2_DialogControlCreate(jass_t *j) {
    int32_t d=jass_checkinteger(j,1), t=jass_checkinteger(j,2), id=SC2_HUD_DialogControlCreate(d,t);
    if(!id){jass_rterror(j,"DialogControlCreate: unsupported control type or invalid dialog");return 0;} return jass_pushinteger(j,id);
}
static uint32_t sc2_DialogControlDestroy(jass_t *j) {
    int32_t id=jass_checkinteger(j,1); if(!SC2_HUD_DialogControlDestroy(id))jass_rterror(j,"DialogControlDestroy: invalid control");return 0;
}
static uint32_t sc2_DialogControlSetSize(jass_t *j) {
    int32_t c=jass_checkinteger(j,1);sc2GGroup_t *g=sc2_player_group_arg(j,2);int32_t w=jass_checkinteger(j,3),h=jass_checkinteger(j,4);
    if(!g){jass_rterror(j,"DialogControlSetSize: invalid playergroup");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetSize(c,(uint32_t)g->items[i],w,h)){jass_rterror(j,"DialogControlSetSize: invalid control, player, or size");return 0;}return 0;
}
static uint32_t sc2_DialogControlSetVisible(jass_t *j) {
    int32_t c=jass_checkinteger(j,1);sc2GGroup_t *g=sc2_player_group_arg(j,2);bool v=jass_checkboolean(j,3);
    if(!g){jass_rterror(j,"DialogControlSetVisible: invalid playergroup");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetVisible(c,(uint32_t)g->items[i],v)){jass_rterror(j,"DialogControlSetVisible: invalid control or player");return 0;}return 0;
}
static uint32_t sc2_DialogControlSetPosition(jass_t *j) {
    int32_t c=jass_checkinteger(j,1);sc2GGroup_t *g=sc2_player_group_arg(j,2);int32_t a=jass_checkinteger(j,3),x=jass_checkinteger(j,4),y=jass_checkinteger(j,5);
    if(!g){jass_rterror(j,"DialogControlSetPosition: invalid playergroup");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetPosition(c,(uint32_t)g->items[i],a,x,y)){jass_rterror(j,"DialogControlSetPosition: invalid control, player, or anchor");return 0;}return 0;
}
static uint32_t sc2_DialogControlSetPropertyAsText(jass_t *j) {
    int32_t c=jass_checkinteger(j,1); (void)jass_checkinteger(j,2); sc2GGroup_t *g=sc2_player_group_arg(j,3); cstring_t s=jass_checkstring(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsText: invalid playergroup");return 0;}
    int32_t prop=jass_checkinteger(j,2);
    if(prop!=1 && prop!=11){jass_rterror(j,"DialogControlSetPropertyAsText: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++) {
        bool ok=prop==1 ? SC2_HUD_DialogControlSetText(c,(uint32_t)g->items[i],s) : SC2_HUD_DialogControlSetTooltip(c,(uint32_t)g->items[i],s);
        if(!ok){jass_rterror(j,"DialogControlSetPropertyAsText: invalid control, player, or text");return 0;}
    }
    return 0;
}
static uint32_t sc2_DialogControlSetPropertyAsString(jass_t *j) {
    int32_t c=jass_checkinteger(j,1),prop=jass_checkinteger(j,2);sc2GGroup_t *g=sc2_player_group_arg(j,3);cstring_t value=jass_checkstring(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsString: invalid playergroup");return 0;}
    if(prop!=4){jass_rterror(j,"DialogControlSetPropertyAsString: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetImage(c,(uint32_t)g->items[i],value)){jass_rterror(j,"DialogControlSetPropertyAsString: invalid control, player, or image");return 0;}
    return 0;
}
static uint32_t sc2_DialogControlSetPropertyAsInt(jass_t *j) {
    int32_t c=jass_checkinteger(j,1), prop=jass_checkinteger(j,2);sc2GGroup_t *g=sc2_player_group_arg(j,3);int32_t v=jass_checkinteger(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsInt: invalid playergroup");return 0;}
    if(prop!=14 && prop!=15){jass_rterror(j,"DialogControlSetPropertyAsInt: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++) {
        bool ok=prop==14 ? SC2_HUD_DialogControlSetWidth(c,(uint32_t)g->items[i],v) : SC2_HUD_DialogControlSetHeight(c,(uint32_t)g->items[i],v);
        if(!ok){jass_rterror(j,"DialogControlSetPropertyAsInt: invalid control, player, or size");return 0;}
    }
    return 0;
}
static uint32_t sc2_DialogControlSetPropertyAsBool(jass_t *j) {
    int32_t c=jass_checkinteger(j,1),prop=jass_checkinteger(j,2);sc2GGroup_t *g=sc2_player_group_arg(j,3);bool value=jass_checkboolean(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsBool: invalid playergroup");return 0;}
    if(prop!=12){jass_rterror(j,"DialogControlSetPropertyAsBool: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetVisible(c,(uint32_t)g->items[i],value)){jass_rterror(j,"DialogControlSetPropertyAsBool: invalid control or player");return 0;}
    return 0;
}
static uint32_t sc2_DialogControlSetPropertyAsColor(jass_t *j) {
    int32_t c=jass_checkinteger(j,1),prop=jass_checkinteger(j,2);sc2GGroup_t *g=sc2_player_group_arg(j,3);uint32_t color=(uint32_t)jass_checkinteger(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsColor: invalid playergroup");return 0;}
    if(prop!=6){jass_rterror(j,"DialogControlSetPropertyAsColor: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetColor(c,(uint32_t)g->items[i],color)){jass_rterror(j,"DialogControlSetPropertyAsColor: invalid control or player");return 0;}
    return 0;
}
