/* Synthetic ItemDisplayInfo records for both stand-alone game fixtures. */
static handle_t make_weapon_display_dbc(uint32_t *size) {
    uint32_t displays[] = {14029, 1542, 19234, 8106, 472, 26577};
    cstring_t models[] = {"test_axe.mdx", "test_blade.MDX", "test_pick.m2", "test_bow", "test_staff", "test_sword"};
    uint8_t *data = alloc_dbc(6, 23, 192, size), *strings = data + 20 + 6 * 92;
    uint32_t cursor = 1;
    FOR_LOOP(i, 6) {
        uint8_t *row = data + 20 + i * 92;
        putfield(row, 0, displays[i]);
        putfield(row, 1, add_string(strings, &cursor, models[i]));
        putfield(row, 5, add_string(strings, &cursor, "fixture_icon"));
    }
    return data;
}
