/* galaxy_sound.h — sound and soundtrack natives */

#define MAX_GALAXY_SOUNDS 256  /* links; bounds SoundLink handles retained by live Galaxy scripts */
typedef struct { char id[96]; int32_t asset; float length; bool length_queried, length_ready; } sc2GSound_t;
static sc2GSound_t sc2_gsounds[MAX_GALAXY_SOUNDS];
static int32_t sc2_gsound_n = 1;

static void sc2_sounds_reset(void) {
    memset(sc2_gsounds, 0, sizeof(sc2_gsounds));
    sc2_gsound_n = 1;
}

static sc2GSound_t *sc2_sound_link(jass_t *j, int32_t arg) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, arg, "soundlink");
    if (h <= 0 || h >= sc2_gsound_n) { jass_rterror(j, "SoundLink: invalid soundlink handle"); return NULL; }
    return &sc2_gsounds[h];
}

static uint32_t sc2_SoundLink(jass_t *j) {
    cstring_t id = jass_checkstring(j, 1);
    int32_t asset = jass_checkinteger(j, 2), h;
    if (!id || !*id || strlen(id) >= sizeof(sc2_gsounds[0].id) || asset < -1 ||
        sc2_gsound_n >= MAX_GALAXY_SOUNDS) {
        jass_rterror(j, "SoundLink: invalid ID, asset index, or handle capacity");
        return jass_pushnullhandle(j, "soundlink");
    }
    h = sc2_gsound_n++;
    snprintf(sc2_gsounds[h].id, sizeof(sc2_gsounds[h].id), "%s", id);
    sc2_gsounds[h].asset = asset;
    return jass_pushlighthandle(j, (handle_t)(uintptr_t)h, "soundlink");
}
static uint32_t sc2_SoundLinkAsset(jass_t *j) {
    sc2GSound_t *sound = sc2_sound_link(j, 1);
    return jass_pushinteger(j, sound ? sound->asset : -1);
}
static uint32_t sc2_SoundLinkId(jass_t *j) {
    sc2GSound_t *sound = sc2_sound_link(j, 1);
    return jass_pushstring(j, sound ? sound->id : "");
}
/* SoundPlay(soundlink, bool looping, bool is3d, bool stopIfDeath, int mask) */
static uint32_t sc2_SoundPlay(jass_t *j) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, 1, "soundlink");
    if (h > 0 && h < sc2_gsound_n && sc2_galaxy_on_sound)
        sc2_galaxy_on_sound(sc2_gsounds[h].id, sc2_gsounds[h].asset);
    return jass_pushnullhandle(j, "sound");
}
/* SoundPlayAtPoint(soundlink, int mask, point, float height) */
static uint32_t sc2_SoundPlayAtPoint(jass_t *j) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, 1, "soundlink");
    if (h > 0 && h < sc2_gsound_n && sc2_galaxy_on_sound)
        sc2_galaxy_on_sound(sc2_gsounds[h].id, sc2_gsounds[h].asset);
    return jass_pushnullhandle(j, "sound");
}
/* SoundPlayOnUnit(soundlink, int mask, unit) */
static uint32_t sc2_SoundPlayOnUnit(jass_t *j) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j, 1, "soundlink");
    if (h > 0 && h < sc2_gsound_n && sc2_galaxy_on_sound)
        sc2_galaxy_on_sound(sc2_gsounds[h].id, sc2_gsounds[h].asset);
    return jass_pushnullhandle(j, "sound");
}
static uint32_t sc2_SoundPlayScene(jass_t *j)     { return jass_pushnullhandle(j, "sound"); }
static uint32_t sc2_SoundPlaySceneFile(jass_t *j) { return jass_pushnullhandle(j, "sound"); }
static uint32_t sc2_SoundStop(jass_t *j)          { (void)j; return jass_pushnull(j); }
static uint32_t sc2_SoundWait(jass_t *j) {
    float secs = jass_checknumber(j, 2);
    if (secs > 0.0f) jass_sleep(j, (uint32_t)(secs * 1000.0f));
    return jass_pushnull(j);
}
static float sc2_sound_length(jass_t *j, int arg) {
    sc2GSound_t *sound = sc2_sound_link(j, arg);
    if (!sound) return 0.0f;
    if (!sound->length_ready && sc2_galaxy_sound_length) {
        sound->length = sc2_galaxy_sound_length(sound->id, sound->asset);
        sound->length_ready = true;
    }
    return sound->length_ready ? sound->length : 0.0f;
}
static uint32_t sc2_SoundLengthQuery(jass_t *j) {
    sc2GSound_t *sound = sc2_sound_link(j, 1);
    if (!sound) return 0;
    sound->length_queried = true;
    sound->length_ready = false;
    return 0;
}
static uint32_t sc2_SoundLengthQueryWait(jass_t *j) {
    (void)j;
    for (int32_t i = 1; i < sc2_gsound_n; i++) {
        sc2GSound_t *sound = &sc2_gsounds[i];
        if (!sound->length_queried || sound->length_ready) continue;
        sound->length = sc2_galaxy_sound_length
            ? sc2_galaxy_sound_length(sound->id, sound->asset) : 0.0f;
        sound->length_ready = true;
    }
    return 0;
}
static uint32_t sc2_SoundLengthSync(jass_t *j) {
    return jass_pushnumber(j, sc2_sound_length(j, 1));
}
static uint32_t sc2_SoundtrackPlay(jass_t *j)     { (void)j; return jass_pushnull(j); }
static uint32_t sc2_SoundtrackPause(jass_t *j)    { (void)j; return jass_pushnull(j); }
static uint32_t sc2_SoundtrackDefault(jass_t *j)  { (void)j; return jass_pushnull(j); }
static uint32_t sc2_SoundChannelSetVolume(jass_t *j) { (void)j; return jass_pushnull(j); }
