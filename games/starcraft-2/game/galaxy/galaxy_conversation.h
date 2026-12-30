/* Data driven ConversationState catalog access and mutable integer state. */
typedef struct {
    char id[128];
    int32_t value;
} sc2ConversationValue_t;

static sc2ConversationValue_t *sc2_conversation_values;
static uint32_t sc2_conversation_value_count;

typedef struct {
    char conversation[48];
    char id[48];
    char kind;
    char field;
    int32_t value;
} sc2ConversationNodeValue_t;
static sc2ConversationNodeValue_t *sc2_conversation_nodes;
static uint32_t sc2_conversation_node_count;

static bool sc2_conversation_node_set(cstring_t conversation, char kind, cstring_t id, char field, int32_t value) {
    if (!conversation || !id || !*conversation || !*id || strlen(conversation) >= sizeof(sc2_conversation_nodes[0].conversation) ||
        strlen(id) >= sizeof(sc2_conversation_nodes[0].id) || strchr(conversation, ':') || strchr(id, ':')) return false;
    for (uint32_t i = 0; i < sc2_conversation_node_count; i++) {
        sc2ConversationNodeValue_t *entry = &sc2_conversation_nodes[i];
        if (entry->kind == kind && entry->field == field && !strcmp(entry->conversation, conversation) && !strcmp(entry->id, id)) {
            entry->value = value;
            return true;
        }
    }
    sc2ConversationNodeValue_t *values = realloc(sc2_conversation_nodes,
        (size_t)(sc2_conversation_node_count + 1) * sizeof(*values));
    if (!values) return false;
    sc2_conversation_nodes = values;
    sc2ConversationNodeValue_t *entry = &values[sc2_conversation_node_count++];
    strlcpy(entry->conversation, conversation, sizeof(entry->conversation));
    strlcpy(entry->id, id, sizeof(entry->id));
    entry->kind = kind;
    entry->field = field;
    entry->value = value;
    return true;
}

static int32_t sc2_conversation_node_get(cstring_t conversation, char kind, cstring_t id, char field) {
    if (!conversation || !id) return 0;
    for (uint32_t i = 0; i < sc2_conversation_node_count; i++) {
        sc2ConversationNodeValue_t const *entry = &sc2_conversation_nodes[i];
        if (entry->kind == kind && entry->field == field && !strcmp(entry->conversation, conversation) && !strcmp(entry->id, id))
            return entry->value;
    }
    return 0;
}

static void sc2_conversation_nodes_reset(cstring_t conversation) {
    if (!conversation) return;
    for (uint32_t i = 0; i < sc2_conversation_node_count;) {
        if (!strcmp(sc2_conversation_nodes[i].conversation, conversation)) {
            memmove(&sc2_conversation_nodes[i], &sc2_conversation_nodes[i + 1],
                (size_t)(sc2_conversation_node_count - i - 1) * sizeof(*sc2_conversation_nodes));
            sc2_conversation_node_count--;
        } else {
            i++;
        }
    }
}

static int32_t sc2_conversation_get(cstring_t id) {
    if (!id) return 0;
    for (uint32_t i = 0; i < sc2_conversation_value_count; i++)
        if (!strcmp(sc2_conversation_values[i].id, id)) return sc2_conversation_values[i].value;
    return 0;
}

static bool sc2_conversation_set(cstring_t id, int32_t value) {
    if (!id || strlen(id) >= sizeof(sc2_conversation_values[0].id)) return false;
    for (uint32_t i = 0; i < sc2_conversation_value_count; i++) {
        if (!strcmp(sc2_conversation_values[i].id, id)) {
            sc2_conversation_values[i].value = value;
            return true;
        }
    }
    sc2ConversationValue_t *values = realloc(sc2_conversation_values,
        (size_t)(sc2_conversation_value_count + 1) * sizeof(*values));
    if (!values) return false;
    sc2_conversation_values = values;
    sc2ConversationValue_t *entry = &values[sc2_conversation_value_count++];
    strlcpy(entry->id, id, sizeof(entry->id));
    entry->value = value;
    return true;
}

static void sc2_conversation_reset(cstring_t state_id) {
    char prefix[80];
    size_t length;
    if (!state_id || !*state_id) return;
    if (snprintf(prefix, sizeof(prefix), "%s|", state_id) >= (int)sizeof(prefix)) return;
    length = strlen(prefix);
    for (uint32_t i = 0; i < sc2_conversation_value_count;) {
        if (!strncmp(sc2_conversation_values[i].id, prefix, length)) {
            memmove(&sc2_conversation_values[i], &sc2_conversation_values[i + 1],
                (size_t)(sc2_conversation_value_count - i - 1) * sizeof(*sc2_conversation_values));
            sc2_conversation_value_count--;
        } else {
            i++;
        }
    }
}

/* A single-index bank load clears one exact value; group reset uses the group| prefix above. */
static void sc2_conversation_value_clear(cstring_t id) {
    for (uint32_t i = 0; i < sc2_conversation_value_count; i++) {
        if (!strcmp(sc2_conversation_values[i].id, id)) {
            memmove(&sc2_conversation_values[i], &sc2_conversation_values[i + 1],
                (size_t)(sc2_conversation_value_count - i - 1) * sizeof(*sc2_conversation_values));
            sc2_conversation_value_count--;
            return;
        }
    }
}

static void sc2_conversation_values_clear(void) {
    free(sc2_conversation_values);
    sc2_conversation_values = NULL;
    sc2_conversation_value_count = 0;
    free(sc2_conversation_nodes);
    sc2_conversation_nodes = NULL;
    sc2_conversation_node_count = 0;
}

static uint32_t sc2_ConversationDataStateIndexCount(jass_t *j) {
    cstring_t state_id = jass_checkstring(j, 1);
    uint32_t count = sc2_galaxy_conversation_index_count ? sc2_galaxy_conversation_index_count(state_id) : 0;
    return jass_pushinteger(j, (int32_t)count);
}

static uint32_t sc2_ConversationDataStateIndex(jass_t *j) {
    cstring_t state_id = jass_checkstring(j, 1);
    int32_t index = jass_checkinteger(j, 2);
    cstring_t id = index >= 0 && sc2_galaxy_conversation_index
        ? sc2_galaxy_conversation_index(state_id, (uint32_t)index) : NULL;
    return jass_pushstring(j, id ? id : "");
}

static uint32_t sc2_ConversationDataStateSetValue(jass_t *j) {
    cstring_t id = jass_checkstring(j, 1);
    int32_t value = jass_checkinteger(j, 2);
    int32_t old_value = id ? sc2_conversation_get(id) : 0;
    if (!id || !sc2_conversation_set(id, value)) jass_rterror(j, "ConversationDataStateSetValue: allocation failed");
    else if (old_value != value) {
        sc2GalaxyEvent_t event = {0};
        snprintf(event.data.trigger.text, sizeof(event.data.trigger.text), "%s", id);
        galaxy_emit_event(j, SC2_GALAXY_EVENT_TRIGGER_CONVERSATION_STATE, &event);
    }
    return 0;
}

static uint32_t sc2_ConversationDataStateGetValue(jass_t *j) {
    return jass_pushinteger(j, sc2_conversation_get(jass_checkstring(j, 1)));
}

static uint32_t sc2_ConversationDataResetStateValues(jass_t *j) {
    sc2_conversation_reset(jass_checkstring(j, 1));
    return 0;
}

static cstring_t sc2_conversation_bank_key(cstring_t state_index) {
    cstring_t separator = state_index ? strchr(state_index, '|') : NULL;
    return separator ? separator + 1 : state_index;
}

static uint32_t sc2_ConversationDataSaveStateValues(jass_t *j) {
    cstring_t state_id = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank_id = sc2_bank_id(j, 2);
    uint32_t count = sc2_galaxy_conversation_index_count
        ? sc2_galaxy_conversation_index_count(state_id) : 0;
    for (uint32_t i = 1; bank_id && i <= count; i++) {
        cstring_t id = sc2_galaxy_conversation_index(state_id, i);
        if (!id) continue;
        cstring_t key = sc2_conversation_bank_key(id);
        sc2BankValue_t *value = sc2_bank_value(j, bank_id, section, key, SC2_BANK_INT, true);
        if (value) snprintf(value->value, sizeof(value->value), "%d", sc2_conversation_get(id));
    }
    return 0;
}

static uint32_t sc2_ConversationDataLoadStateValues(jass_t *j) {
    cstring_t state_id = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank_id = sc2_bank_id(j, 2);
    uint32_t count = sc2_galaxy_conversation_index_count
        ? sc2_galaxy_conversation_index_count(state_id) : 0;
    sc2_conversation_reset(state_id);
    for (uint32_t i = 1; bank_id && i <= count; i++) {
        cstring_t id = sc2_galaxy_conversation_index(state_id, i);
        if (!id) continue;
        cstring_t key = sc2_conversation_bank_key(id);
        sc2BankValue_t *value = sc2_bank_value(j, bank_id, section, key, SC2_BANK_INT, false);
        if (value) {
            char *end;
            long loaded = strtol(value->value, &end, 10);
            if (end != value->value && *end == '\0' && loaded >= INT32_MIN && loaded <= INT32_MAX)
                sc2_conversation_set(id, (int32_t)loaded);
        }
    }
    return 0;
}

static uint32_t sc2_ConversationDataSaveStateValue(jass_t *j) {
    cstring_t state_index = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank_id = sc2_bank_id(j, 2);
    if (bank_id && state_index) {
        cstring_t key = sc2_conversation_bank_key(state_index);
        sc2BankValue_t *value = sc2_bank_value(j, bank_id, section, key, SC2_BANK_INT, true);
        if (value) snprintf(value->value, sizeof(value->value), "%d", sc2_conversation_get(state_index));
    }
    return 0;
}

static uint32_t sc2_ConversationDataLoadStateValue(jass_t *j) {
    cstring_t state_index = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank_id = sc2_bank_id(j, 2);
    if (!bank_id || !state_index) return 0;
    sc2BankValue_t *value = sc2_bank_value(j, bank_id, section, sc2_conversation_bank_key(state_index), SC2_BANK_INT, false);
    if (jass_rterror_pending(j)) return 0;
    int32_t loaded = 0;
    if (value) {
        char *end;
        long parsed = strtol(value->value, &end, 10);
        if (end == value->value || *end != '\0' || parsed < INT32_MIN || parsed > INT32_MAX) {
            jass_rterror(j, "ConversationDataLoadStateValue: malformed integer value");
            return 0;
        }
        loaded = (int32_t)parsed;
        if (!sc2_conversation_set(state_index, loaded)) {
            jass_rterror(j, "ConversationDataLoadStateValue: allocation failed");
            return 0;
        }
    } else {
        sc2_conversation_value_clear(state_index);
    }
    return 0;
}

static uint32_t sc2_ConversationDataResetNodeState(jass_t *j) {
    sc2_conversation_nodes_reset(jass_checkstring(j, 1));
    return 0;
}

static uint32_t sc2_ConversationDataChoiceSetState(jass_t *j) {
    if (!sc2_conversation_node_set(jass_checkstring(j, 1), 'C', jass_checkstring(j, 2), 'S', jass_checkinteger(j, 3)))
        jass_rterror(j, "ConversationDataChoiceSetState: invalid ID or allocation failed");
    return 0;
}

static uint32_t sc2_ConversationDataChoiceGetState(jass_t *j) {
    return jass_pushinteger(j, sc2_conversation_node_get(jass_checkstring(j, 1), 'C', jass_checkstring(j, 2), 'S'));
}

static uint32_t sc2_ConversationDataChoiceSetPicked(jass_t *j) {
    if (!sc2_conversation_node_set(jass_checkstring(j, 1), 'C', jass_checkstring(j, 2), 'P', jass_checkboolean(j, 3) ? 1 : 0))
        jass_rterror(j, "ConversationDataChoiceSetPicked: invalid ID or allocation failed");
    return 0;
}

static uint32_t sc2_ConversationDataChoiceGetPicked(jass_t *j) {
    return jass_pushboolean(j, sc2_conversation_node_get(jass_checkstring(j, 1), 'C', jass_checkstring(j, 2), 'P') != 0);
}

static uint32_t sc2_ConversationDataChoiceSetPickedCount(jass_t *j) {
    if (!sc2_conversation_node_set(jass_checkstring(j, 1), 'C', jass_checkstring(j, 2), 'N', jass_checkinteger(j, 3)))
        jass_rterror(j, "ConversationDataChoiceSetPickedCount: invalid ID or allocation failed");
    return 0;
}

static uint32_t sc2_ConversationDataChoiceGetPickedCount(jass_t *j) {
    return jass_pushinteger(j, sc2_conversation_node_get(jass_checkstring(j, 1), 'C', jass_checkstring(j, 2), 'N'));
}

static uint32_t sc2_ConversationDataLineSetPickedCount(jass_t *j) {
    if (!sc2_conversation_node_set(jass_checkstring(j, 1), 'L', jass_checkstring(j, 2), 'N', jass_checkinteger(j, 3)))
        jass_rterror(j, "ConversationDataLineSetPickedCount: invalid ID or allocation failed");
    return 0;
}

static uint32_t sc2_ConversationDataLineGetPickedCount(jass_t *j) {
    return jass_pushinteger(j, sc2_conversation_node_get(jass_checkstring(j, 1), 'L', jass_checkstring(j, 2), 'N'));
}

static uint32_t sc2_ConversationDataSaveNodeState(jass_t *j) {
    cstring_t conversation = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank_id = sc2_bank_id(j, 2);
    for (uint32_t i = 0; bank_id && conversation && i < sc2_conversation_node_count; i++) {
        sc2ConversationNodeValue_t const *entry = &sc2_conversation_nodes[i];
        if (strcmp(entry->conversation, conversation)) continue;
        char key[64];
        int written = snprintf(key, sizeof(key), "%s:%c:%s:%c", conversation, entry->kind, entry->id, entry->field);
        if (written < 0 || written >= (int)sizeof(key)) { jass_rterror(j, "ConversationDataSaveNodeState: node ID too long for bank key"); continue; }
        int type = entry->field == 'P' ? 1 : 2;
        sc2BankValue_t *value = sc2_bank_value(j, bank_id, section, key, type, true);
        if (value) snprintf(value->value, sizeof(value->value), "%d", entry->value);
    }
    return 0;
}

static uint32_t sc2_ConversationDataLoadNodeState(jass_t *j) {
    cstring_t conversation = jass_checkstring(j, 1);
    cstring_t section = jass_checkstring(j, 3);
    int bank_id = sc2_bank_id(j, 2);
    char prefix[56];
    if (!conversation) return 0;
    snprintf(prefix, sizeof(prefix), "%s:", conversation);
    sc2_conversation_nodes_reset(conversation);
    if (!bank_id) return 0;
    sc2Bank_t *bank = &sc2_banks[bank_id - 1];
    for (int i = 0; i < bank->count; i++) {
        sc2BankValue_t const *value = &bank->values[i];
        size_t prefix_length = strlen(prefix);
        if (strcmp(value->section, section) || strncmp(value->key, prefix, prefix_length)) continue;
        cstring_t serialized = value->key + prefix_length;
        if ((serialized[0] != 'C' && serialized[0] != 'L') || serialized[1] != ':') continue;
        cstring_t id_start = serialized + 2;
        cstring_t id_end = strrchr(id_start, ':');
        if (!id_end || id_end == id_start || !id_end[1] || id_end[2] || (id_end[1] != 'S' && id_end[1] != 'P' && id_end[1] != 'N')) continue;
        char id[48];
        size_t id_length = (size_t)(id_end - id_start);
        if (id_length >= sizeof(id)) continue;
        memcpy(id, id_start, id_length);
        id[id_length] = '\0';
        char *end;
        long loaded = strtol(value->value, &end, 10);
        if (end == value->value || *end || loaded < INT32_MIN || loaded > INT32_MAX) continue;
        sc2_conversation_node_set(conversation, serialized[0], id, id_end[1], (int32_t)loaded);
    }
    return 0;
}
