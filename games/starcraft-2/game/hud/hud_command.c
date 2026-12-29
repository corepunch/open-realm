/* Native CUnit.CardLayouts selects the card; CButton supplies its artwork and hotkey. */
#include "hud.h"

static char sc2_command_click[SC2_COMMAND_SLOTS][160];
static char sc2_command_tip[SC2_COMMAND_SLOTS][512];

static bool sc2_hud_command_position(sc2CardButton_t const *card,uint32_t *position) {
    if (!card || !position) return false;
    uint32_t row=card->row,column=card->column;
    if (!card->row_present || !card->column_present) {
        *position=card->index;
        return *position<SC2_COMMAND_SLOTS;
    }
    if (row>=3u || column>=5u) return false;
    *position=row*5u+column;
    return *position<SC2_COMMAND_SLOTS;
}

static bool sc2_hud_card_visible(edict_t const *unit,sc2CardButton_t const *card) {
    if (!unit || !card || !card->abilcmd[0]) return true;
    char ability[64],command[64];
    if (sscanf(card->abilcmd,"%63[^,],%63s",ability,command)!=2) return true;
    sc2TechAction_t const *action=NULL;
    sc2TechLookupStatus_t const status=SC2_MapTechActionByAbilCmd(unit->unit.type,ability,command,&action);
    return status!=SC2_TECH_LOOKUP_FOUND || !action ||
        SC2_TechTreeActionVisibleForProducer(unit,action);
}

void SC2_HUD_PrepareCommandPanel(sc2BaseFrame_t *frames, uint32_t count, sc2BaseFrame_t *root, edict_t *client, edict_t const *unit) {
    if (!frames || !root) return;
    sc2CardButton_t const *cards=NULL;
    uint32_t card_count=0;
    if (unit && client && client->client &&
        SC2_MapUnitCardView(unit->unit.type,client->client->command_card,&cards,&card_count)!=SC2_TECH_LOOKUP_FOUND) {
        cards=NULL; card_count=0;
    }
    for (uint32_t i=0;i<count;i++) {
        sc2BaseFrame_t *btn=&frames[i]; int slot;
        if (btn->sc2_type!=SC2_FRAMETYPE_COMMAND_BUTTON || btn->parent_index!=root->number) continue;
        if (!btn->name || sscanf(btn->name,"CommandButton%2d",&slot)!=1 || slot>=SC2_COMMAND_SLOTS) continue;
        btn->type=FT_FRAME; btn->image=0; btn->onclick=NULL; btn->tooltip=NULL; btn->hotkey=0;
        /* Empty slots remain geometry carriers: later buttons anchor to them. */
        for (uint32_t j=0;j<count;j++) if (frames[j].parent_index==btn->number) {
            frames[j].ui_flags|=SC2_UIFLAG_HIDDEN;
            if (frames[j].sc2_type==SC2_FRAMETYPE_IMAGE) frames[j].image=0;
        }
        for (uint32_t n=0;n<card_count;n++) {
            sc2CardButton_t const *card=&cards[n];
            uint32_t position=0;
            if (!*card->face || !sc2_hud_command_position(card,&position) || position!=(uint32_t)slot) continue;
            if (!sc2_hud_card_visible(unit,card)) continue;
            sc2ButtonFace_t face;
            if (!SC2_MapButtonFace(card->face,&face)) { fprintf(stderr,"SC2 HUD: unresolved button '%s' for '%s'\n",card->face,unit->unit.type); continue; }
            uint32_t player=client && client->client ? client->client->ps.number : 0;
            bool enabled=(card->submenu[0] || SC2_CommandEnabled(unit,card->abilcmd,NULL)) && SC2_HUD_CommandAllowed(player,0);
            bool hidden=false;
            for (int a=0;a<unit->unit.abil_n;a++) {
                size_t len=strlen(unit->unit.abils[a].link);
                if (!strncmp(card->abilcmd,unit->unit.abils[a].link,len) && card->abilcmd[len]==',' && unit->unit.abils[a].hidden) hidden=true;
            }
            if (hidden) continue;
            btn->type=FT_COMMANDBUTTON; btn->image=GI_ImageIndex(&gi, face.icon);
            btn->color=enabled ? COLOR32_WHITE : (color32_t){96,96,96,255};
            cstring_t name=SC2_HUD_Localized(face.name), key=SC2_HUD_Localized(face.hotkey);
            snprintf(sc2_command_tip[slot],sizeof(sc2_command_tip[slot]),"%s%s",name,enabled ? "" : " (unavailable)");
            btn->tooltip=sc2_command_tip[slot];
            snprintf(sc2_command_click[slot],sizeof(sc2_command_click[slot]),"cardbutton %u",card->index);
            btn->onclick=enabled ? sc2_command_click[slot] : NULL;
            btn->hotkey=enabled && SC2_HUD_CommandAllowed(player,1) && strlen(key)==1 ? (uint8_t)key[0] : 0;
            break;
        }
    }
}
