TEST(galaxy, vm_bit_shifts_cover_int32_edges) {
    gal_state_t s = gal_new();
    T_ASSERT(gal_run(&s,
        "native void TestFail(string msg);\n"
        "void main() {\n"
        "    if ((1 << 31) != (-2147483647 - 1)) { TestFail(\"sign-bit shift\"); }\n"
        "    if ((-1 << 1) != -2) { TestFail(\"negative left shift\"); }\n"
        "    if ((-1 >> 1) != -1) { TestFail(\"negative right shift\"); }\n"
        "    if ((-2147483647 - 1 >> 31) != -1) { TestFail(\"right shift sign extension\"); }\n"
        "    if ((17 << 0) != 17 || (1 << 30) != 1073741824) { TestFail(\"shift boundary\"); }\n"
        "}"));
    gal_destroy(&s);
}

TEST(galaxy, vm_bit_shifts_reject_out_of_range_counts) {
    gal_state_t s = gal_new();
    T_ASSERT(!gal_run(&s,
        "void main() { int value = 1 << 32; }"));
    T_ASSERT(strstr(s.errmsg, "shift count") != NULL);
    gal_destroy(&s);

    s = gal_new();
    T_ASSERT(!gal_run(&s,
        "void main() { int value = 1 >> -1; }"));
    T_ASSERT(strstr(s.errmsg, "shift count") != NULL);
    gal_destroy(&s);
}
