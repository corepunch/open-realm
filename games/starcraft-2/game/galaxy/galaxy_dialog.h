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
static uint32_t sc2_DialogSetPositionRelative(jass_t *j) {
    int32_t d=jass_checkinteger(j,1), a=jass_checkinteger(j,2), r=jass_checkinteger(j,3);
    int32_t ra=jass_checkinteger(j,4), x=jass_checkinteger(j,5), y=jass_checkinteger(j,6);
    if(!SC2_HUD_DialogSetPositionRelative(d,a,r,ra,x,y))jass_rterror(j,"DialogSetPositionRelative: invalid dialog, reference, or anchor");
    return 0;
}
static uint32_t sc2_DialogDestroyAll(jass_t *j) {
    (void)j;
    if(!SC2_HUD_DialogDestroyAll())jass_rterror(j,"DialogDestroyAll: failed to destroy dialogs");
    return 0;
}
static uint32_t sc2_DialogSetTitle(jass_t *j) {
    int32_t d=jass_checkinteger(j,1); cstring_t title=jass_checkstring(j,2);
    if(!SC2_HUD_DialogSetTitle(d,title))jass_rterror(j,"DialogSetTitle: invalid dialog or title");
    return 0;
}
static uint32_t sc2_DialogGetOffsetX(jass_t *j) {
    int32_t value=0;
    if(!SC2_HUD_DialogGetOffset(jass_checkinteger(j,1),false,&value))jass_rterror(j,"DialogGetOffsetX: invalid dialog");
    return jass_pushinteger(j,value);
}
static uint32_t sc2_DialogGetOffsetY(jass_t *j) {
    int32_t value=0;
    if(!SC2_HUD_DialogGetOffset(jass_checkinteger(j,1),true,&value))jass_rterror(j,"DialogGetOffsetY: invalid dialog");
    return jass_pushinteger(j,value);
}
static uint32_t sc2_DialogSetSize(jass_t *j) {
    int32_t dialog = jass_checkinteger(j, 1);
    int32_t width = jass_checkinteger(j, 2), height = jass_checkinteger(j, 3);
    if (!SC2_HUD_DialogSetSize(dialog, width, height))
        jass_rterror(j, "DialogSetSize: invalid dialog or size");
    return 0;
}
static uint32_t sc2_DialogSetTransparency(jass_t *j) {
    int32_t dialog = jass_checkinteger(j, 1);
    float transparency = jass_checknumber(j, 2);
    if (!SC2_HUD_DialogSetTransparency(dialog, transparency))
        jass_rterror(j, "DialogSetTransparency: invalid dialog or transparency");
    return 0;
}
static uint32_t sc2_DialogControlFadeTransparency(jass_t *j) {
    int32_t control = jass_checkinteger(j, 1);
    sc2GGroup_t *players = sc2_player_group_arg(j, 2);
    float duration = jass_checknumber(j, 3), target = jass_checknumber(j, 4);
    if (!players) {
        jass_rterror(j, "DialogControlFadeTransparency: invalid playergroup");
        return 0;
    }
    for (int32_t i = 0; i < players->count; i++) {
        if (!SC2_HUD_DialogControlFadeTransparency(control, (uint32_t)players->items[i], duration, target)) {
            jass_rterror(j, "DialogControlFadeTransparency: invalid control, player, duration, or transparency");
            return 0;
        }
    }
    return 0;
}
static uint32_t sc2_DialogGetWidth(jass_t *j) {
    int32_t width = 0, height = 0;
    if (!SC2_HUD_DialogGetSize(jass_checkinteger(j, 1), &width, &height)) {
        jass_rterror(j, "DialogGetWidth: invalid dialog");
        return jass_pushinteger(j, 0);
    }
    return jass_pushinteger(j, width);
}
static uint32_t sc2_DialogGetHeight(jass_t *j) {
    int32_t width = 0, height = 0;
    if (!SC2_HUD_DialogGetSize(jass_checkinteger(j, 1), &width, &height)) {
        jass_rterror(j, "DialogGetHeight: invalid dialog");
        return jass_pushinteger(j, 0);
    }
    return jass_pushinteger(j, height);
}
static uint32_t sc2_DialogIsVisible(jass_t *j) {
    bool visible = false;
    if (!SC2_HUD_DialogIsVisible(jass_checkinteger(j, 1), (uint32_t)jass_checkinteger(j, 2), &visible)) {
        jass_rterror(j, "DialogIsVisible: invalid dialog or player");
        return jass_pushboolean(j, false);
    }
    return jass_pushboolean(j, visible);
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
static uint32_t sc2_DialogControlCreateInPanel(jass_t *j) {
    int32_t panel=jass_checkinteger(j,1), type=jass_checkinteger(j,2);
    int32_t id=SC2_HUD_DialogControlCreateInPanel(panel,type);
    if(!id){jass_rterror(j,"DialogControlCreateInPanel: unsupported control type or invalid panel");return 0;}
    return jass_pushinteger(j,id);
}
static uint32_t sc2_DialogControlCreateFromTemplate(jass_t *j) {
    int32_t dialog=jass_checkinteger(j,1),type=jass_checkinteger(j,2);
    cstring_t path=jass_checkstring(j,3);
    int32_t id=SC2_HUD_DialogControlCreateFromTemplate(dialog,type,path);
    if(!id){jass_rterror(j,"DialogControlCreateFromTemplate: unsupported template, type, dialog, or capacity");return 0;}
    return jass_pushinteger(j,id);
}
static uint32_t sc2_DialogControlCreateInPanelFromTemplate(jass_t *j) {
    int32_t panel=jass_checkinteger(j,1),type=jass_checkinteger(j,2);
    cstring_t path=jass_checkstring(j,3);
    int32_t id=SC2_HUD_DialogControlCreateInPanelFromTemplate(panel,type,path);
    if(!id){jass_rterror(j,"DialogControlCreateInPanelFromTemplate: unsupported template, type, panel, or capacity");return 0;}
    return jass_pushinteger(j,id);
}
static uint32_t sc2_DialogControlHookup(jass_t *j) {
    int32_t panel=jass_checkinteger(j,1),type=jass_checkinteger(j,2);
    cstring_t path=jass_checkstring(j,3);int32_t control=0;
    if(!SC2_HUD_DialogControlHookupInPanel(panel,type,path,&control)) {
        jass_rterror(j,"DialogControlHookup: unsupported panel, type, or child path");return 0;
    }
    return jass_pushinteger(j,control);
}
static uint32_t sc2_DialogControlAddItem(jass_t *j) {
    int32_t control=jass_checkinteger(j,1);sc2GGroup_t *players=sc2_player_group_arg(j,2);cstring_t text=jass_checkstring(j,3);
    if(!players){jass_rterror(j,"DialogControlAddItem: invalid playergroup");return 0;}
    for(int32_t i=0;i<players->count;i++)if(players->items[i]<0||players->items[i]>=32||
        !SC2_HUD_DialogControlAddItem(control,(uint32_t)players->items[i],text)){jass_rterror(j,"DialogControlAddItem: invalid list control, player, text, or capacity");return 0;}
    return 0;
}
static uint32_t sc2_DialogControlRemoveItem(jass_t *j) {
    int32_t control=jass_checkinteger(j,1);sc2GGroup_t *players=sc2_player_group_arg(j,2);int32_t index=jass_checkinteger(j,3);
    if(!players){jass_rterror(j,"DialogControlRemoveItem: invalid playergroup");return 0;}
    for(int32_t i=0;i<players->count;i++)if(players->items[i]<0||players->items[i]>=32||
        !SC2_HUD_DialogControlRemoveItem(control,(uint32_t)players->items[i],index)){jass_rterror(j,"DialogControlRemoveItem: invalid list control, player, or index");return 0;}
    return 0;
}
static uint32_t sc2_DialogControlRemoveAllItems(jass_t *j) {
    int32_t control=jass_checkinteger(j,1);sc2GGroup_t *players=sc2_player_group_arg(j,2);
    if(!players){jass_rterror(j,"DialogControlRemoveAllItems: invalid playergroup");return 0;}
    for(int32_t i=0;i<players->count;i++)if(players->items[i]<0||players->items[i]>=32||
        !SC2_HUD_DialogControlRemoveAllItems(control,(uint32_t)players->items[i])){jass_rterror(j,"DialogControlRemoveAllItems: invalid list control or player");return 0;}
    return 0;
}
static uint32_t sc2_DialogControlSelectItem(jass_t *j) {
    int32_t control=jass_checkinteger(j,1);sc2GGroup_t *players=sc2_player_group_arg(j,2);int32_t index=jass_checkinteger(j,3);
    if(!players){jass_rterror(j,"DialogControlSelectItem: invalid playergroup");return 0;}
    for(int32_t i=0;i<players->count;i++)if(players->items[i]<0||players->items[i]>=32||
        !SC2_HUD_DialogControlSelectItem(control,(uint32_t)players->items[i],index)){jass_rterror(j,"DialogControlSelectItem: invalid list control, player, or index");return 0;}
    return 0;
}
static uint32_t sc2_DialogControlClearSelectedItem(jass_t *j) {
    int32_t control=jass_checkinteger(j,1);sc2GGroup_t *players=sc2_player_group_arg(j,2);
    if(!players){jass_rterror(j,"DialogControlClearSelectedItem: invalid playergroup");return 0;}
    for(int32_t i=0;i<players->count;i++)if(players->items[i]<0||players->items[i]>=32||
        !SC2_HUD_DialogControlClearSelectedItem(control,(uint32_t)players->items[i])){jass_rterror(j,"DialogControlClearSelectedItem: invalid list control or player");return 0;}
    return 0;
}
static uint32_t sc2_DialogControlGetItemCount(jass_t *j) {
    int32_t count=0,selected=0,control=jass_checkinteger(j,1),player=jass_checkinteger(j,2);
    if(player<0||player>=32||!SC2_HUD_DialogControlGetItemState(control,(uint32_t)player,&count,&selected))
        jass_rterror(j,"DialogControlGetItemCount: invalid list control or player");
    return jass_pushinteger(j,count);
}
static uint32_t sc2_DialogControlGetSelectedItem(jass_t *j) {
    int32_t count=0,selected=-1,control=jass_checkinteger(j,1),player=jass_checkinteger(j,2);
    if(player<0||player>=32||!SC2_HUD_DialogControlGetItemState(control,(uint32_t)player,&count,&selected))
        jass_rterror(j,"DialogControlGetSelectedItem: invalid list control or player");
    return jass_pushinteger(j,selected);
}
static uint32_t sc2_DialogControlGetPropertyAsInt(jass_t *j) {
    int32_t control=jass_checkinteger(j,1),property=jass_checkinteger(j,2),player=jass_checkinteger(j,3),value=0;
    if(player<0||player>=32){jass_rterror(j,"DialogControlGetPropertyAsInt: invalid player");return jass_pushinteger(j,0);}
    if(property==14||property==15) {
        int32_t width=0,height=0;
        if(!SC2_HUD_DialogControlGetSize(control,(uint32_t)player,&width,&height))jass_rterror(j,"DialogControlGetPropertyAsInt: invalid control");
        value=property==14?width:height;
    } else if(property==22||property==23) {
        int32_t count=0,selected=-1;
        if(!SC2_HUD_DialogControlGetItemState(control,(uint32_t)player,&count,&selected))jass_rterror(j,"DialogControlGetPropertyAsInt: property requires a list control");
        value=property==22?count:selected;
    } else { jass_rterror(j,"DialogControlGetPropertyAsInt: unsupported property"); }
    return jass_pushinteger(j,value);
}
static uint32_t sc2_DialogControlGetPropertyAsText(jass_t *j) {
    int32_t control=jass_checkinteger(j,1),property=jass_checkinteger(j,2),player=jass_checkinteger(j,3);
    cstring_t value=NULL;
    if(player<0||player>=32||(property!=1&&property!=11)||
       !SC2_HUD_DialogControlGetText(control,(uint32_t)player,property==11,&value)) {
        jass_rterror(j,"DialogControlGetPropertyAsText: unsupported property or invalid control/player");
        return jass_pushstring(j,"");
    }
    return jass_pushstring(j,value?value:"");
}
static uint32_t sc2_DialogControlGetPropertyAsString(jass_t *j) {
    int32_t control=jass_checkinteger(j,1),property=jass_checkinteger(j,2),player=jass_checkinteger(j,3);
    cstring_t value=NULL;
    if(player<0||player>=32||(property!=4&&property!=21)||
       !SC2_HUD_DialogControlGetString(control,(uint32_t)player,property,&value)) {
        jass_rterror(j,"DialogControlGetPropertyAsString: unsupported property or invalid control/player");
        return jass_pushstring(j,"");
    }
    return jass_pushstring(j,value?value:"");
}
static uint32_t sc2_DialogControlGetPropertyAsColor(jass_t *j) {
    int32_t control=jass_checkinteger(j,1),property=jass_checkinteger(j,2),player=jass_checkinteger(j,3);
    uint32_t value=0;
    if(player<0||player>=32||property!=6||
       !SC2_HUD_DialogControlGetColor(control,(uint32_t)player,&value)) {
        jass_rterror(j,"DialogControlGetPropertyAsColor: unsupported property or invalid control/player");
        return jass_pushinteger(j,0);
    }
    return jass_pushinteger(j,(int32_t)value);
}
static uint32_t sc2_DialogControlGetPropertyAsBool(jass_t *j) {
    int32_t control=jass_checkinteger(j,1),property=jass_checkinteger(j,2),player=jass_checkinteger(j,3);bool value=false,ok=false;
    if(player>=0&&player<32&&property==12)ok=SC2_HUD_DialogControlIsVisible(control,(uint32_t)player,&value);
    else if(player>=0&&player<32&&property==13)ok=SC2_HUD_DialogControlIsEnabled(control,(uint32_t)player,&value);
    if(!ok)jass_rterror(j,"DialogControlGetPropertyAsBool: unsupported property or invalid control/player");
    return jass_pushboolean(j,value);
}
static uint32_t sc2_DialogControlDestroy(jass_t *j) {
    int32_t id=jass_checkinteger(j,1); if(!SC2_HUD_DialogControlDestroy(id))jass_rterror(j,"DialogControlDestroy: invalid control");return 0;
}
static uint32_t sc2_DialogControlDestroyAll(jass_t *j) {
    int32_t dialog=jass_checkinteger(j,1);
    if(!SC2_HUD_DialogControlDestroyAll(dialog))jass_rterror(j,"DialogControlDestroyAll: invalid dialog");
    return 0;
}
static uint32_t sc2_DialogControlGetType(jass_t *j) {
    int32_t type=0;
    if(!SC2_HUD_DialogControlGetType(jass_checkinteger(j,1),&type))jass_rterror(j,"DialogControlGetType: invalid control");
    return jass_pushinteger(j,type);
}
static uint32_t sc2_DialogControlSetSize(jass_t *j) {
    int32_t c=jass_checkinteger(j,1);sc2GGroup_t *g=sc2_player_group_arg(j,2);int32_t w=jass_checkinteger(j,3),h=jass_checkinteger(j,4);
    if(!g){jass_rterror(j,"DialogControlSetSize: invalid playergroup");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetSize(c,(uint32_t)g->items[i],w,h)){jass_rterror(j,"DialogControlSetSize: invalid control, player, or size");return 0;}return 0;
}
static uint32_t sc2_DialogControlGetDialog(jass_t *j) {
    int32_t dialog = 0;
    if (!SC2_HUD_DialogControlGetDialog(jass_checkinteger(j, 1), &dialog))
        jass_rterror(j, "DialogControlGetDialog: invalid control");
    return jass_pushinteger(j, dialog);
}
static uint32_t sc2_DialogControlGetWidth(jass_t *j) {
    int32_t width = 0, height = 0;
    if (!SC2_HUD_DialogControlGetSize(jass_checkinteger(j, 1), (uint32_t)jass_checkinteger(j, 2), &width, &height))
        jass_rterror(j, "DialogControlGetWidth: invalid control or player");
    return jass_pushinteger(j, width);
}
static uint32_t sc2_DialogControlGetHeight(jass_t *j) {
    int32_t width = 0, height = 0;
    if (!SC2_HUD_DialogControlGetSize(jass_checkinteger(j, 1), (uint32_t)jass_checkinteger(j, 2), &width, &height))
        jass_rterror(j, "DialogControlGetHeight: invalid control or player");
    return jass_pushinteger(j, height);
}
static uint32_t sc2_DialogControlIsVisible(jass_t *j) {
    bool visible = false;
    if (!SC2_HUD_DialogControlIsVisible(jass_checkinteger(j, 1), (uint32_t)jass_checkinteger(j, 2), &visible))
        jass_rterror(j, "DialogControlIsVisible: invalid control or player");
    return jass_pushboolean(j, visible);
}
static uint32_t sc2_DialogControlIsEnabled(jass_t *j) {
    bool enabled = false;
    if (!SC2_HUD_DialogControlIsEnabled(jass_checkinteger(j, 1), (uint32_t)jass_checkinteger(j, 2), &enabled))
        jass_rterror(j, "DialogControlIsEnabled: invalid control or player");
    return jass_pushboolean(j, enabled);
}
static uint32_t sc2_DialogControlSetEnabled(jass_t *j) {
    int32_t control = jass_checkinteger(j, 1);
    sc2GGroup_t *players = sc2_player_group_arg(j, 2);
    bool enabled = jass_checkboolean(j, 3);
    if (!players) {
        jass_rterror(j, "DialogControlSetEnabled: invalid playergroup");
        return 0;
    }
    for (int32_t i = 0; i < players->count; i++) {
        if (!SC2_HUD_DialogControlSetEnabled(control, (uint32_t)players->items[i], enabled)) {
            jass_rterror(j, "DialogControlSetEnabled: invalid control or player");
            return 0;
        }
    }
    return 0;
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
static uint32_t sc2_DialogControlSetPositionRelative(jass_t *j) {
    int32_t c=jass_checkinteger(j,1);sc2GGroup_t *g=sc2_player_group_arg(j,2);
    int32_t a=jass_checkinteger(j,3),r=jass_checkinteger(j,4),ra=jass_checkinteger(j,5);
    int32_t x=jass_checkinteger(j,6),y=jass_checkinteger(j,7);
    if(!g){jass_rterror(j,"DialogControlSetPositionRelative: invalid playergroup");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetPositionRelative(c,(uint32_t)g->items[i],a,r,ra,x,y)){
        jass_rterror(j,"DialogControlSetPositionRelative: invalid control, reference, player, or anchor");return 0;
    }
    return 0;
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
    if(prop!=4&&prop!=21){jass_rterror(j,"DialogControlSetPropertyAsString: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++) {
        bool ok=prop==4?SC2_HUD_DialogControlSetImage(c,(uint32_t)g->items[i],value):
            SC2_HUD_DialogControlSetText(c,(uint32_t)g->items[i],value);
        if(g->items[i]<0||g->items[i]>=32||!ok){jass_rterror(j,"DialogControlSetPropertyAsString: invalid control, player, or value");return 0;}
    }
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
static uint32_t sc2_DialogControlSetPropertyAsFixed(jass_t *j) {
    int32_t c=jass_checkinteger(j,1),p=jass_checkinteger(j,2);sc2GGroup_t *g=sc2_player_group_arg(j,3);float v=jass_checknumber(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsFixed: invalid playergroup");return 0;}
    if(p<8||p>10){jass_rterror(j,"DialogControlSetPropertyAsFixed: unsupported fixed property");return 0;}
    for(int32_t i=0;i<g->count;i++)
        if(!SC2_HUD_DialogControlSetFixed(c,(uint32_t)g->items[i],p,v)) {
            jass_rterror(j,"DialogControlSetPropertyAsFixed: invalid dynamic control, player, or value");return 0;
        }
    return 0;
}
static uint32_t sc2_DialogControlGetPropertyAsFixed(jass_t *j) {
    int32_t c=jass_checkinteger(j,1),property=jass_checkinteger(j,2),player=jass_checkinteger(j,3);
    float value=0.0f;
    if(property<8||property>10||player<0||
       !SC2_HUD_DialogControlGetFixed(c,(uint32_t)player,property,&value)) {
        jass_rterror(j,"DialogControlGetPropertyAsFixed: invalid control, property, or player");
        return jass_pushnumber(j,0.0f);
    }
    return jass_pushnumber(j,value);
}
static uint32_t sc2_DialogControlSetPropertyAsBool(jass_t *j) {
    int32_t c=jass_checkinteger(j,1),prop=jass_checkinteger(j,2);sc2GGroup_t *g=sc2_player_group_arg(j,3);bool value=jass_checkboolean(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsBool: invalid playergroup");return 0;}
    if(prop!=12&&prop!=13){jass_rterror(j,"DialogControlSetPropertyAsBool: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++) {
        bool ok=prop==12?SC2_HUD_DialogControlSetVisible(c,(uint32_t)g->items[i],value):
            SC2_HUD_DialogControlSetEnabled(c,(uint32_t)g->items[i],value);
        if(g->items[i]<0||g->items[i]>=32||!ok){jass_rterror(j,"DialogControlSetPropertyAsBool: invalid control or player");return 0;}
    }
    return 0;
}
static uint32_t sc2_DialogControlSetPropertyAsColor(jass_t *j) {
    int32_t c=jass_checkinteger(j,1),prop=jass_checkinteger(j,2);sc2GGroup_t *g=sc2_player_group_arg(j,3);uint32_t color=(uint32_t)jass_checkinteger(j,4);
    if(!g){jass_rterror(j,"DialogControlSetPropertyAsColor: invalid playergroup");return 0;}
    if(prop!=6){jass_rterror(j,"DialogControlSetPropertyAsColor: unsupported property");return 0;}
    for(int32_t i=0;i<g->count;i++)if(!SC2_HUD_DialogControlSetColor(c,(uint32_t)g->items[i],color)){jass_rterror(j,"DialogControlSetPropertyAsColor: invalid control or player");return 0;}
    return 0;
}
