/* Local campaign progress uses the same validated, player-scoped bank files as Galaxy Bank. */
#ifndef SC2_GALAXY_CAMPAIGN_H
#define SC2_GALAXY_CAMPAIGN_H

typedef struct {
    bool campaign_mode, story_mode, saves_enabled, completed_saves_enabled;
} sc2CampaignPlayer_t;
static sc2CampaignPlayer_t sc2_campaign_players[SC2_GALAXY_HOST_PLAYERS];

static void sc2_campaign_reset(void) { memset(sc2_campaign_players,0,sizeof(sc2_campaign_players)); }
static void sc2_campaign_mode(jass_t *j, bool story, int group_arg, bool enabled) {
    sc2GGroup_t *group=sc2_player_group_arg(j,group_arg);
    if (!group || jass_rterror_pending(j)) return;
    for (int i=0;i<group->count;i++) if(group->items[i]<0||group->items[i]>=SC2_GALAXY_HOST_PLAYERS){jass_rterror(j,"Campaign mode player outside host capacity");return;}
    for (int i=0;i<group->count;i++) {
        int p=group->items[i];
        if (story) sc2_campaign_players[p].story_mode=enabled;
        else sc2_campaign_players[p].campaign_mode=enabled;
    }
}
static uint32_t sc2_CampaignMode(jass_t *j) { sc2_campaign_mode(j,false,1,jass_checkboolean(j,2)); return 0; }
static uint32_t sc2_StoryMode(jass_t *j) { sc2_campaign_mode(j,true,1,jass_checkboolean(j,2)); return 0; }

static int sc2_campaign_bank(jass_t *j, int player) {
    return sc2_bank_open_named(j,"campaign-progress",player);
}
static bool sc2_campaign_id_valid(jass_t *j, cstring_t campaign) {
    if (!campaign || !*campaign || strlen(campaign)>=64) {
        jass_rterror(j,"CampaignProgress campaign ID must contain 1 to 63 bytes"); return false;
    }
    return true;
}
static bool sc2_campaign_write(jass_t *j, sc2GGroup_t *group, cstring_t campaign, cstring_t key, int type, cstring_t value, bool completed) {
    if (!group || !sc2_campaign_id_valid(j,campaign) || !key || !value) return false;
    if (!*key || strlen(key)>=64 || strlen(value)>=256) { jass_rterror(j,"CampaignProgress key or value exceeds local bank limits"); return false; }
    for (int i=0;i<group->count;i++) {
        int p=group->items[i]; char path[1024];
        if(p<0||p>=SC2_GALAXY_HOST_PLAYERS){jass_rterror(j,"CampaignProgress player outside host capacity");return false;}
        if(!sc2_bank_path(j,"campaign-progress",p,path,sizeof(path))) return false;
    }
    for (int i=0;i<group->count;i++) {
        int p=group->items[i];
        sc2CampaignPlayer_t *state=&sc2_campaign_players[p];
        if (!completed && !state->saves_enabled) continue;
        int bank=sc2_campaign_bank(j,p); if (!bank) return false;
        sc2BankValue_t *campaign_mode=sc2_bank_value(j,bank,"_session","campaignMode",SC2_BANK_FLAG,true);
        sc2BankValue_t *story_mode=sc2_bank_value(j,bank,"_session","storyMode",SC2_BANK_FLAG,true);
        sc2BankValue_t *campaign_saves=sc2_bank_value(j,bank,"_session","campaignSavesEnabled",SC2_BANK_FLAG,true);
        sc2BankValue_t *completed_saves=sc2_bank_value(j,bank,"_session","completedSavesEnabled",SC2_BANK_FLAG,true);
        if (!campaign_mode || !story_mode || !campaign_saves || !completed_saves) return false;
        campaign_mode->value[0]=state->campaign_mode?'1':'0'; campaign_mode->value[1]=0;
        story_mode->value[0]=state->story_mode?'1':'0'; story_mode->value[1]=0;
        campaign_saves->value[0]=state->saves_enabled?'1':'0'; campaign_saves->value[1]=0;
        completed_saves->value[0]=state->completed_saves_enabled?'1':'0'; completed_saves->value[1]=0;
        sc2BankValue_t *record=sc2_bank_value(j,bank,campaign,key,type,true);
        if (!record) return false;
        strlcpy(record->value,value,sizeof(record->value));
        if (!sc2_bank_save_id(j,bank)) return false;
    }
    return true;
}
static uint32_t sc2_CampaignProgressSetText(jass_t *j) {
    sc2_campaign_write(j,sc2_player_group_arg(j,1),jass_checkstring(j,2),"text",SC2_BANK_TEXT,jass_checkstring(j,3),false); return 0;
}
static uint32_t sc2_CampaignProgressSetImageFilePath(jass_t *j) {
    sc2_campaign_write(j,sc2_player_group_arg(j,1),jass_checkstring(j,2),"image",SC2_BANK_STRING,jass_checkstring(j,3),false); return 0;
}
static uint32_t sc2_CampaignProgressSetTutorialFinished(jass_t *j) {
    int value=jass_checkboolean(j,3); char text[2]={(char)('0'+value),0};
    sc2_campaign_write(j,sc2_player_group_arg(j,1),jass_checkstring(j,2),"tutorialFinished",SC2_BANK_FLAG,text,false); return 0;
}
static uint32_t sc2_CampaignProgressSetCampaignFinished(jass_t *j) {
    sc2GGroup_t *group=sc2_player_group_arg(j,1); cstring_t campaign=jass_checkstring(j,2); bool finished=jass_checkboolean(j,3);
    int value=finished; char text[2]={(char)('0'+value),0};
    sc2_campaign_write(j,group,campaign,"campaignFinished",SC2_BANK_FLAG,text,true); return 0;
}
static uint32_t sc2_CampaignProgressEnableCampaignSaves(jass_t *j) {
    sc2GGroup_t *group=sc2_player_group_arg(j,1); bool enabled=jass_checkboolean(j,2);
    if (!group) return 0;
    for (int i=0;i<group->count;i++) if(group->items[i]<0||group->items[i]>=SC2_GALAXY_HOST_PLAYERS){jass_rterror(j,"CampaignProgress player outside host capacity");return 0;}
    for (int i=0;i<group->count;i++) sc2_campaign_players[group->items[i]].saves_enabled=enabled;
    return 0;
}
static uint32_t sc2_CampaignProgressEnableCampaignCompletedSaves(jass_t *j) {
    sc2GGroup_t *group=sc2_player_group_arg(j,1); bool enabled=jass_checkboolean(j,2);
    if (!group) return 0;
    for (int i=0;i<group->count;i++) if(group->items[i]<0||group->items[i]>=SC2_GALAXY_HOST_PLAYERS){jass_rterror(j,"CampaignProgress player outside host capacity");return 0;}
    for (int i=0;i<group->count;i++) sc2_campaign_players[group->items[i]].completed_saves_enabled=enabled;
    return 0;
}
static uint32_t sc2_CampaignProgressDeleteCampaignSave(jass_t *j) {
    sc2GGroup_t *group=sc2_player_group_arg(j,1); if (!group) return 0;
    for (int i=0;i<group->count;i++) {
        int p=group->items[i]; char path[1024];
        if(p<0||p>=SC2_GALAXY_HOST_PLAYERS){jass_rterror(j,"CampaignProgress player outside host capacity");return 0;}
        if(!sc2_bank_path(j,"campaign-progress",p,path,sizeof(path))) return 0;
    }
    for (int i=0;i<group->count;i++) {
        int p=group->items[i];
        char path[1024]; if(!sc2_bank_path(j,"campaign-progress",p,path,sizeof(path))) return 0;
        for(int bank=0;bank<SC2_BANK_MAX;bank++) if(sc2_banks[bank].live&&sc2_banks[bank].player==p&&!strcmp(sc2_banks[bank].name,"campaign-progress")) {
            if(sc2_bank_last==bank+1) sc2_bank_last=0;
            free(sc2_banks[bank].values); memset(&sc2_banks[bank],0,sizeof(sc2_banks[bank])); sc2_banks[bank].retired=true; break;
        }
        if(remove(path)!=0 && errno!=ENOENT){jass_rterror(j,"CampaignProgressDeleteCampaignSave could not remove local bank");return 0;}
    }
    return 0;
}

#endif
