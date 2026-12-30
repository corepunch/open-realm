TEST(galaxy, techtree_behavior_count_requires_engine_query) {
    gal_state_t state=gal_new();
    galaxy_reset();
    gal_use_natives();
    SC2_TechTreeReset();
    T_ASSERT(!gal_run(&state,
        "native int TechTreeBehaviorCount(int player, string behaviorType, int countType);"
        "void main(){TechTreeBehaviorCount(1,\"NoSuchBehavior\",4);}"));
    T_STREQ(state.errmsg,"TechTreeBehaviorCount query is unavailable or invalid");
    gal_destroy(&state);
    galaxy_reset();
}
