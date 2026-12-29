/* Synthetic ItemDisplayInfo records for both stand-alone game fixtures. */
static handle_t make_weapon_display_dbc(uint32_t *size) {
    uint32_t displays[] = {14029, 1542, 19234, 8106, 472, 26577, 16579, 16580, 16581, 16582, 2552, 6442, 5194, 5040};
    cstring_t models[] = {"test_axe.mdx", "test_blade.MDX", "test_pick.m2", "test_bow", "test_staff", "test_sword",
        "vest", "pants", "gloves", "boots", "shield.mdx", "dagger.mdx", "mace.mdx", "saw.mdx"};
    uint32_t count = sizeof(displays) / sizeof(displays[0]);
    uint8_t *data = alloc_dbc(count, 23, 512, size), *strings = data + 20 + count * 92;
    uint32_t cursor = 1;
    FOR_LOOP(i, count) {
        uint8_t *row = data + 20 + i * 92;
        putfield(row, 0, displays[i]);
        putfield(row, 1, add_string(strings, &cursor, models[i]));
        if (displays[i] == 8106 || displays[i] == 2552 || displays[i] == 6442)
            putfield(row, 3, add_string(strings, &cursor, "fixture_tint"));
        putfield(row, 5, add_string(strings, &cursor, "fixture_icon"));
    }
    return data;
}
