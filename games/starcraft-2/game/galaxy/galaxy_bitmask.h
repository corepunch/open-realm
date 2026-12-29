/* Native Galaxy bitmasks, bounded to the retail 128-bit domain. */
#ifndef SC2_GALAXY_BITMASK_H
#define SC2_GALAXY_BITMASK_H
#define SC2_BITMASK_WORDS 4
#define SC2_BITMASK_BITS 128
typedef struct sc2BitMask_s { uint32_t words[SC2_BITMASK_WORDS]; } sc2BitMask_t;
static sc2BitMask_t *sc2_bitmask_arg(jass_t *j, int index) {
    sc2BitMask_t *mask = jass_checkhandle(j, index, "bitmask");
    if (!mask) jass_rterror(j, "Invalid Galaxy bitmask");
    return mask;
}
static uint32_t sc2_BitMaskMakeDefaultMask(jass_t *j) {
    if (!jass_newhandle(j, sizeof(sc2BitMask_t), "bitmask")) {
        jass_rterror(j, "Galaxy bitmask allocation failed"); return 0;
    }
    return 1;
}
static uint32_t sc2_BitMaskSetIndex(jass_t *j) {
    sc2BitMask_t *mask = sc2_bitmask_arg(j, 1); int32_t index = jass_checkinteger(j, 2);
    bool on = jass_checkboolean(j, 3);
    if (!mask || jass_rterror_pending(j)) return 0;
    if (index < 0 || index >= SC2_BITMASK_BITS) { jass_rterror(j, "BitMaskSetIndex index is outside 0..127"); return 0; }
    uint32_t bit = 1u << ((uint32_t)index & 31u);
    if (on) mask->words[(uint32_t)index >> 5] |= bit; else mask->words[(uint32_t)index >> 5] &= ~bit;
    return 0;
}
static uint32_t sc2_BitMaskIsEqual(jass_t *j) {
    sc2BitMask_t *a = sc2_bitmask_arg(j, 1), *b = sc2_bitmask_arg(j, 2);
    if (!a || !b || jass_rterror_pending(j)) return jass_pushboolean(j, false);
    return jass_pushboolean(j, memcmp(a, b, sizeof(*a)) == 0);
}
static uint32_t sc2_BitMaskTrueIndex(jass_t *j) {
    sc2BitMask_t *mask = sc2_bitmask_arg(j, 1); int32_t index = jass_checkinteger(j, 2);
    if (!mask || jass_rterror_pending(j)) return jass_pushboolean(j, false);
    if (index < 0 || index >= SC2_BITMASK_BITS) { jass_rterror(j, "BitMaskTrueIndex index is outside 0..127"); return jass_pushboolean(j, false); }
    return jass_pushboolean(j, (mask->words[(uint32_t)index >> 5] & (1u << ((uint32_t)index & 31u))) != 0);
}
static uint32_t sc2_BitMaskFalseIndex(jass_t *j) {
    sc2BitMask_t *mask = sc2_bitmask_arg(j, 1); int32_t index = jass_checkinteger(j, 2);
    if (!mask || jass_rterror_pending(j)) return jass_pushboolean(j, false);
    if (index < 0 || index >= SC2_BITMASK_BITS) { jass_rterror(j, "BitMaskFalseIndex index is outside 0..127"); return jass_pushboolean(j, false); }
    return jass_pushboolean(j, (mask->words[(uint32_t)index >> 5] & (1u << ((uint32_t)index & 31u))) == 0);
}
static uint32_t sc2_BitMaskReset(jass_t *j) { sc2BitMask_t *mask=sc2_bitmask_arg(j,1); if(mask) memset(mask,0,sizeof(*mask)); return 0; }
static uint32_t sc2_BitMaskCountOnBits(jass_t *j) {
    sc2BitMask_t *mask=sc2_bitmask_arg(j,1); uint32_t count=0;
    if (!mask || jass_rterror_pending(j)) return jass_pushinteger(j,0);
    for(uint32_t i=0;i<SC2_BITMASK_WORDS;i++) { uint32_t v=mask->words[i]; while(v) { v &= v-1; count++; } }
    return jass_pushinteger(j,(int32_t)count);
}
static uint32_t sc2_BitMaskAddBitMask(jass_t *j) {
    sc2BitMask_t *a=sc2_bitmask_arg(j,1), *b=sc2_bitmask_arg(j,2); if(!a||!b||jass_rterror_pending(j))return 0;
    for(uint32_t i=0;i<SC2_BITMASK_WORDS;i++)a->words[i]|=b->words[i]; return 0;
}
static uint32_t sc2_BitMaskAndBitMask(jass_t *j) {
    sc2BitMask_t *a=sc2_bitmask_arg(j,1), *b=sc2_bitmask_arg(j,2); if(!a||!b||jass_rterror_pending(j))return 0;
    for(uint32_t i=0;i<SC2_BITMASK_WORDS;i++)a->words[i]&=b->words[i]; return 0;
}
static uint32_t sc2_BitMaskOrBitMask(jass_t *j) { return sc2_BitMaskAddBitMask(j); }
static uint32_t sc2_BitMaskXorBitMask(jass_t *j) {
    sc2BitMask_t *a=sc2_bitmask_arg(j,1), *b=sc2_bitmask_arg(j,2); if(!a||!b||jass_rterror_pending(j))return 0;
    for(uint32_t i=0;i<SC2_BITMASK_WORDS;i++)a->words[i]^=b->words[i]; return 0;
}
static uint32_t sc2_BitMaskInvert(jass_t *j) {
    sc2BitMask_t *mask=sc2_bitmask_arg(j,1); if(!mask)return 0;
    for(uint32_t i=0;i<SC2_BITMASK_WORDS;i++)mask->words[i]=~mask->words[i]; return 0;
}
static uint32_t sc2_bitmask_shift(jass_t *j, bool left) {
    sc2BitMask_t *mask=sc2_bitmask_arg(j,1); int32_t count=jass_checkinteger(j,2);
    if(!mask||jass_rterror_pending(j))return 0;
    if(count<0){jass_rterror(j,"BitMask shift count cannot be negative");return 0;}
    sc2BitMask_t shifted={{0}};
    if(count<SC2_BITMASK_BITS) for(uint32_t i=0;i<SC2_BITMASK_BITS;i++) {
        uint32_t word=i>>5, bit=i&31u;
        if(mask->words[word]&(1u<<bit)) {
            uint32_t target=left?i+(uint32_t)count:(i>=(uint32_t)count?i-(uint32_t)count:SC2_BITMASK_BITS);
            if(target<SC2_BITMASK_BITS) shifted.words[target>>5]|=1u<<(target&31u);
        }
    }
    *mask=shifted; return 0;
}
static uint32_t sc2_BitMaskLeftShift(jass_t *j) { return sc2_bitmask_shift(j,true); }
static uint32_t sc2_BitMaskRightShift(jass_t *j) { return sc2_bitmask_shift(j,false); }
#endif
