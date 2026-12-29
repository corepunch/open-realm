/* Dynamic dialog overrides for base-layout frames; included after HUD state declarations. */
static sc2DynamicDialogControl_t *sc2_hud_dynamic_control_for_frame(uint32_t number) {
    uint32_t first = dynamic_frame_base + SC2_MAX_DIALOGS;
    if (!dynamic_frame_base || number < first || number >= first + SC2_MAX_DIALOG_CONTROLS) return NULL;
    sc2DynamicDialogControl_t *control = &dynamic_dialog_controls[number - first];
    return control->live && control->frame.number == number ? control : NULL;
}

/* Applies player-specific dynamic properties once; the reserved frame ranges map directly to slots. */
static void sc2_hud_apply_dynamic_state(uiFrame_t *out, sc2BaseFrame_t const *frame) {
    if (hud_active_player >= SC2_DIALOG_PLAYER_MAX) return;
    bool enabled = true;
    uint32_t index = frame->number < SC2_MAX_FRAMES ? dialog_control_by_frame[frame->number] : 0;
    if (index && dialog_controls[index - 1].enabled_set[hud_active_player])
        enabled = dialog_controls[index - 1].enabled[hud_active_player];

    sc2DynamicDialogControl_t const *control = sc2_hud_dynamic_control_for_frame(frame->number);
    sc2DynamicPlayerState_t const *state = control ? control->players : NULL;
    for (; state && state->player != hud_active_player; state = state->next) {}
    if (state) {
        if (state->value_set) out->value = state->value;
        if (state->enabled_set) enabled = state->enabled;
    }
    if (!enabled) { out->onclick = NULL; out->hotkey = 0; }
}

static float sc2_hud_dialog_transparency(sc2DynamicPlayerState_t *state, uint32_t now) {
    if (!state || !state->transparency_set) return 0.0f;
    if (!state->transparency_fading || !state->transparency_duration) return state->transparency_to;
    uint32_t elapsed = now - state->transparency_start;
    if (elapsed >= state->transparency_duration) {
        state->transparency_fading = false;
        if (dialog_fades[state->player]) dialog_fades[state->player]--;
        return state->transparency_to;
    }
    float progress = (float)elapsed / (float)state->transparency_duration;
    return state->transparency_from + (state->transparency_to - state->transparency_from) * progress;
}
