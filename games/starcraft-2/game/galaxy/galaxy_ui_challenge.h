static uint32_t sc2_UISetChallengeMode(jass_t *j) {
    sc2GGroup_t *players=sc2_player_group_arg(j,1);
    bool enabled=jass_checkboolean(j,2);
    if(!players){jass_rterror(j,"UISetChallengeMode: invalid playergroup");return 0;}
    for(int32_t i=0;i<players->count;i++) {
        int32_t player=players->items[i];
        if(player<0||player>=32||!SC2_HUD_SetChallengeMode((uint32_t)player,enabled)) {
            jass_rterror(j,"UISetChallengeMode: invalid player or unavailable challenge layout");return 0;
        }
    }
    return 0;
}

static uint32_t sc2_UISetChallengeScoreText(jass_t *j) {
    sc2GGroup_t *players=sc2_player_group_arg(j,1);
    cstring_t challenge=jass_checkstring(j,2),text=jass_checkstring(j,3);
    if(!players||!challenge||!*challenge||strlen(challenge)>=64||!text||strlen(text)>=256) {
        jass_rterror(j,"UISetChallengeScoreText: invalid playergroup, challenge name, or text");return 0;
    }
    for(int32_t i=0;i<players->count;i++) {
        int32_t player=players->items[i];
        if(player<0||player>=32||
           !sc2_bank_challenge_text_set(j,player,challenge,text)||
           !SC2_HUD_SetChallengeScoreText((uint32_t)player,challenge,text)) {
            jass_rterror(j,"UISetChallengeScoreText: could not store score text or player state");return 0;
        }
    }
    return 0;
}

static uint32_t sc2_UISetChallengeHighScore(jass_t *j) {
    sc2GGroup_t *players=sc2_player_group_arg(j,1);
    cstring_t challenge=jass_checkstring(j,2);
    int32_t score=jass_checkinteger(j,3);
    if(!players||!challenge||!*challenge||strlen(challenge)>=64) {
        jass_rterror(j,"UISetChallengeHighScore: invalid playergroup or challenge name");
        return 0;
    }
    for(int32_t i=0;i<players->count;i++) {
        int32_t player=players->items[i];
        if(player<0||player>=32||!sc2_bank_challenge_score_set(j,player,challenge,score)) {
            jass_rterror(j,"UISetChallengeHighScore: could not save challenge score");
            return 0;
        }
    }
    return 0;
}

static uint32_t sc2_UIGetChallengeHighScore(jass_t *j) {
    int32_t player=jass_checkinteger(j,1),score=0;
    cstring_t challenge=jass_checkstring(j,2);
    if(!sc2_bank_challenge_score_get(j,player,challenge,&score)) {
        jass_rterror(j,"UIGetChallengeHighScore: could not load challenge score");
        return jass_pushinteger(j,0);
    }
    return jass_pushinteger(j,score);
}
