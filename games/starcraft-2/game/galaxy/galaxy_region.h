/* Region geometry is an immutable expression tree; copying a region never aliases later edits. */
#define SC2_MAX_REGIONS 1024
#define SC2_MAX_REGION_NODES 8192
typedef struct { int kind, a, b, depth; float x1, y1, x2, y2; } sc2RegionNode_t;
typedef struct { int root; int32_t unit; sc2GPoint_t offset; } sc2Region_t;
static sc2RegionNode_t sc2_region_nodes[SC2_MAX_REGION_NODES];
static sc2Region_t sc2_regions[SC2_MAX_REGIONS];
static int sc2_region_n = 1, sc2_region_node_n = 1;
static struct { uint32_t id; int handle; } sc2_region_map_cache[SC2_MAX_REGIONS];
static uint32_t sc2_region_map_cache_n;
static int32_t sc2_region_playable_handle;
static int32_t sc2_region_entire_handle;

static int sc2_region_node(jass_t *j, sc2RegionNode_t node) {
    node.depth = 1 + MAX(sc2_region_nodes[node.a].depth, sc2_region_nodes[node.b].depth);
    if (sc2_region_node_n == SC2_MAX_REGION_NODES || node.depth > 64) {
        jass_rterror(j,"Galaxy region geometry capacity exceeded"); return 0;
    }
    int h = sc2_region_node_n++; sc2_region_nodes[h] = node; return h;
}
static sc2Region_t *sc2_region(jass_t *j, int arg) {
    int32_t h = (int32_t)(uintptr_t)jass_checkhandle(j,arg,"region");
    if (h <= 0 || h >= sc2_region_n) { jass_rterror(j,"Invalid Galaxy region"); return NULL; }
    return &sc2_regions[h];
}
static uint32_t sc2_region_result(jass_t *j, int root) {
    if (sc2_region_n == SC2_MAX_REGIONS) { jass_rterror(j,"Galaxy region table full"); return 0; }
    int h = sc2_region_n++; sc2_regions[h] = (sc2Region_t){ .root = root };
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)h,"region");
}
static sc2GPoint_t sc2_region_offset(sc2Region_t const *r) {
    sc2GPoint_t p = r->offset, u;
    if (r->unit && sc2_unit_location_handle(r->unit,&u)) { p.x += u.x; p.y += u.y; }
    return p;
}
static bool sc2_region_contains(int h, float x, float y) {
    if (!h) return false;
    sc2RegionNode_t const *n = &sc2_region_nodes[h];
    switch (n->kind) {
    case 1: return x >= n->x1 && y >= n->y1 && x <= n->x2 && y <= n->y2;
    case 2: return (x-n->x1)*(x-n->x1)+(y-n->y1)*(y-n->y1) <= n->x2*n->x2;
    case 3: return sc2_region_contains(n->a,x,y) || sc2_region_contains(n->b,x,y);
    case 4: return sc2_region_contains(n->a,x,y) && !sc2_region_contains(n->b,x,y);
    case 5: return sc2_region_contains(n->a,x-n->x1,y-n->y1);
    case 6: return fabsf(x-n->x1)/n->x2 + fabsf(y-n->y1)/n->y2 <= 1.0f;
    }
    return false;
}
static bool sc2_region_has_point(sc2Region_t const *r, sc2GPoint_t p) {
    if(!r)return false;
    sc2GPoint_t offset = sc2_region_offset(r);
    return sc2_region_contains(r->root,p.x-offset.x,p.y-offset.y);
}
/* Subtraction cannot enlarge bounds. Empty geometry has no bounds. */
static bool sc2_region_bounds(int h, sc2GPoint_t *lo, sc2GPoint_t *hi) {
    if (!h) return false;
    sc2RegionNode_t const *n = &sc2_region_nodes[h]; sc2GPoint_t a,b;
    if (n->kind == 1) { *lo = (sc2GPoint_t){n->x1,n->y1}; *hi = (sc2GPoint_t){n->x2,n->y2}; return true; }
    if (n->kind == 2) { *lo = (sc2GPoint_t){n->x1-n->x2,n->y1-n->x2}; *hi = (sc2GPoint_t){n->x1+n->x2,n->y1+n->x2}; return true; }
    if (n->kind == 6) { *lo=(sc2GPoint_t){n->x1-n->x2,n->y1-n->y2};*hi=(sc2GPoint_t){n->x1+n->x2,n->y1+n->y2};return true; }
    bool found = sc2_region_bounds(n->a,lo,hi);
    if (n->kind == 3 && sc2_region_bounds(n->b,&a,&b)) {
        if (!found) { *lo = a; *hi = b; found = true; }
        else { lo->x = MIN(lo->x,a.x); lo->y = MIN(lo->y,a.y); hi->x = MAX(hi->x,b.x); hi->y = MAX(hi->y,b.y); }
    }
    if (n->kind == 5 && found) { lo->x += n->x1; lo->y += n->y1; hi->x += n->x1; hi->y += n->y1; }
    return found;
}
static float sc2_region_area(int h) {
    if (!h) return 0;
    sc2RegionNode_t const *n = &sc2_region_nodes[h];
    if (n->kind == 1) return MAX(0, (n->x2 - n->x1) * (n->y2 - n->y1));
    if (n->kind == 2) return (float)M_PI * n->x2 * n->x2;
    if (n->kind == 6) return 2 * n->x2 * n->y2;
    if (n->kind == 3) return sc2_region_area(n->a) + sc2_region_area(n->b);
    if (n->kind == 4 || n->kind == 5) return sc2_region_area(n->a);
    return 0;
}
static void sc2_region_moment(int h,float dx,float dy,double *sx,double *sy,double *area) {
    if (!h) return;
    sc2RegionNode_t const *n=&sc2_region_nodes[h];
    if (n->kind==3) { sc2_region_moment(n->a,dx,dy,sx,sy,area);sc2_region_moment(n->b,dx,dy,sx,sy,area);return; }
    if (n->kind==4) { sc2_region_moment(n->a,dx,dy,sx,sy,area);return; }
    if (n->kind==5) { sc2_region_moment(n->a,dx+n->x1,dy+n->y1,sx,sy,area);return; }
    double a=0,cx=0,cy=0;
    if(n->kind==1){a=(n->x2-n->x1)*(n->y2-n->y1);cx=(n->x1+n->x2)*0.5;cy=(n->y1+n->y2)*0.5;}
    else if(n->kind==2){a=M_PI*n->x2*n->x2;cx=n->x1;cy=n->y1;}
    else if(n->kind==6){a=2*n->x2*n->y2;cx=n->x1;cy=n->y1;}
    if(a>0){*sx+=(cx+dx)*a;*sy+=(cy+dy)*a;*area+=a;}
}
static bool sc2_region_center(sc2Region_t const *r,sc2GPoint_t *p) {
    double sx=0,sy=0,a=0;sc2_region_moment(r->root,0,0,&sx,&sy,&a);if(a<=0)return false;
    sc2GPoint_t off=sc2_region_offset(r);p->x=(float)(sx/a)+off.x;p->y=(float)(sy/a)+off.y;return true;
}
static bool sc2_region_sample(int h, float *x, float *y) {
    sc2RegionNode_t const *n = &sc2_region_nodes[h];
    if (n->kind == 3) {
        float a = sc2_region_area(n->a), b = sc2_region_area(n->b);
        int child = (float)rand() / (float)RAND_MAX * (a + b) < a ? n->a : n->b;
        return sc2_region_sample(child, x, y);
    }
    if (n->kind == 4) return sc2_region_sample(n->a, x, y);
    if (n->kind == 5) {
        if (!sc2_region_sample(n->a, x, y)) return false;
        *x += n->x1; *y += n->y1;
        return true;
    }
    float u = (float)rand() / (float)RAND_MAX, v = (float)rand() / (float)RAND_MAX;
    if (n->kind == 1) { *x=n->x1+(n->x2-n->x1)*u; *y=n->y1+(n->y2-n->y1)*v; return true; }
    if (n->kind == 2) { float r=n->x2*sqrtf(u), a=2*(float)M_PI*v; *x=n->x1+r*cosf(a); *y=n->y1+r*sinf(a); return true; }
    if (n->kind == 6) { *x=n->x1+(2*u-1)*n->x2; *y=n->y1+(2*v-1)*n->y2; return fabsf(*x-n->x1)/n->x2+fabsf(*y-n->y1)/n->y2<=1; }
    return false;
}
static int sc2_region_rect(jass_t *j, int arg) {
    float x1 = jass_checknumber(j,arg), y1 = jass_checknumber(j,arg+1);
    float x2 = jass_checknumber(j,arg+2), y2 = jass_checknumber(j,arg+3);
    return sc2_region_node(j,(sc2RegionNode_t){ .kind=1, .x1=MIN(x1,x2), .y1=MIN(y1,y2), .x2=MAX(x1,x2), .y2=MAX(y1,y2) });
}
static int sc2_region_circle(jass_t *j, int arg) {
    sc2GPoint_t *point = sc2_point(j,arg); float radius = jass_checknumber(j,arg+1);
    if (!point) return 0;
    sc2GPoint_t p = *point;
    if (radius < 0) { jass_rterror(j,"Negative region radius"); return 0; }
    return sc2_region_node(j,(sc2RegionNode_t){ .kind=2, .x1=p.x, .y1=p.y, .x2=radius });
}
static uint32_t sc2_RegionEmpty(jass_t *j) { return sc2_region_result(j,0); }
static uint32_t sc2_RegionRect(jass_t *j) { return sc2_region_result(j,sc2_region_rect(j,1)); }
static uint32_t sc2_RegionCircle(jass_t *j) { return sc2_region_result(j,sc2_region_circle(j,1)); }
static uint32_t sc2_RegionAddRect(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1); if(!r)return 0; int shape = sc2_region_rect(j,3);
    r->root = sc2_region_node(j,(sc2RegionNode_t){ .kind=jass_checkboolean(j,2)?3:4, .a=r->root, .b=shape }); return 0;
}
static uint32_t sc2_RegionAddCircle(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1); if(!r)return 0; int shape = sc2_region_circle(j,3);
    r->root = sc2_region_node(j,(sc2RegionNode_t){ .kind=jass_checkboolean(j,2)?3:4, .a=r->root, .b=shape }); return 0;
}
static uint32_t sc2_RegionAddRegion(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1), *other = sc2_region(j,2);
    if(!r||!other)return 0;
    sc2GPoint_t p = sc2_region_offset(other), own = sc2_region_offset(r);
    int translated = sc2_region_node(j,(sc2RegionNode_t){ .kind=5, .a=other->root, .x1=p.x-own.x, .y1=p.y-own.y });
    r->root = sc2_region_node(j,(sc2RegionNode_t){ .kind=3, .a=r->root, .b=translated }); return 0;
}
static uint32_t sc2_RegionContainsPoint(jass_t *j) {
    sc2Region_t *r=sc2_region(j,1);sc2GPoint_t *p=sc2_point(j,2);
    return jass_pushboolean(j,sc2_region_has_point(r,p?*p:(sc2GPoint_t){0}));
}
static uint32_t sc2_region_bound_result(jass_t *j, int which) {
    if (!jass_checkhandle(j, 1, "region")) {
        fprintf(stderr, "SC2 galaxy: region bound skipped, region handle is null\n");
        return jass_pushnullhandle(j, "point");
    }
    sc2Region_t *r = sc2_region(j,1); sc2GPoint_t lo={0},hi={0},p=sc2_region_offset(r);
    if (!sc2_region_bounds(r->root,&lo,&hi)) return jass_pushnullhandle(j,"point");
    p.x += which == 0 ? lo.x : which == 1 ? hi.x : (lo.x+hi.x)*0.5f;
    p.y += which == 0 ? lo.y : which == 1 ? hi.y : (lo.y+hi.y)*0.5f;
    return sc2_point_result(j,p);
}
static uint32_t sc2_RegionGetBoundsMin(jass_t *j) { return sc2_region_bound_result(j,0); }
static uint32_t sc2_RegionGetBoundsMax(jass_t *j) { return sc2_region_bound_result(j,1); }
static uint32_t sc2_RegionGetCenter(jass_t *j) {
    if (!jass_checkhandle(j,1,"region")) return jass_pushnullhandle(j,"point");
    sc2Region_t *r=sc2_region(j,1);sc2GPoint_t p={0};
    return r&&sc2_region_center(r,&p)?sc2_point_result(j,p):jass_pushnullhandle(j,"point");
}
static uint32_t sc2_RegionGetOffset(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1);
    return sc2_point_result(j,r ? r->offset : (sc2GPoint_t){0});
}
static uint32_t sc2_RegionSetOffset(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1); sc2GPoint_t *p = sc2_point(j,2);
    if (r && p) r->offset = *p;
    return 0;
}
static uint32_t sc2_RegionSetCenter(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1); sc2GPoint_t *point=sc2_point(j,2),center;
    if(!r||!point)return 0;
    if(!sc2_region_center(r,&center)){jass_rterror(j,"Cannot center an empty region");return 0;}
    r->offset.x+=point->x-center.x;r->offset.y+=point->y-center.y;return 0;
}
static uint32_t sc2_RegionAttachToUnit(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1); sc2GPoint_t *p=sc2_point(j,3);if(!r||!p)return 0;r->unit = (int32_t)(uintptr_t)jass_checkhandle(j,2,"unit");
    r->offset = *p; return 0;
}
static uint32_t sc2_RegionGetAttachUnit(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1);
    return jass_pushlighthandle(j,(handle_t)(uintptr_t)(r ? r->unit : 0),"unit");
}
static uint32_t sc2_region_from_id(jass_t *j,uint32_t id) {
    uint32_t count=sc2_galaxy_region_shape_count?sc2_galaxy_region_shape_count(id):0;
    if (!count) return jass_pushnullhandle(j,"region");
    for (uint32_t i=0;i<sc2_region_map_cache_n;i++)
        if (sc2_region_map_cache[i].id==id)
            return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_region_map_cache[i].handle,"region");
    if (sc2_region_n >= SC2_MAX_REGIONS || sc2_region_map_cache_n >= SC2_MAX_REGIONS) {
        jass_rterror(j,"Map region handle capacity exceeded");
        return jass_pushnullhandle(j,"region");
    }
    int positives=0,negatives=0;
    for (uint32_t i=0;i<count;i++) {
        float x1,y1,x2,y2; uint8_t kind; bool positive;
        if (!sc2_galaxy_region_shape || !sc2_galaxy_region_shape(id,i,&x1,&y1,&x2,&y2,&kind,&positive)) { jass_rterror(j,"Malformed map region shape"); return jass_pushnullhandle(j,"region"); }
        sc2RegionNode_t node = {0};
        if (kind == 1) node = (sc2RegionNode_t){.kind=1,.x1=x1,.y1=y1,.x2=x2,.y2=y2};
        else if (kind == 2) node = (sc2RegionNode_t){.kind=2,.x1=x1,.y1=y1,.x2=x2};
        else if (kind == 3) node = (sc2RegionNode_t){.kind=6,.x1=x1,.y1=y1,.x2=x2,.y2=y2};
        else { jass_rterror(j,"Unknown map region shape kind"); return jass_pushnullhandle(j,"region"); }
        int shape = sc2_region_node(j,node);
        int *root = positive ? &positives : &negatives;
        *root = *root ? sc2_region_node(j,(sc2RegionNode_t){.kind=3,.a=*root,.b=shape}) : shape;
    }
    int root=negatives ? sc2_region_node(j,(sc2RegionNode_t){.kind=4,.a=positives,.b=negatives}) : positives;
    uint32_t h = sc2_region_n, result = sc2_region_result(j,root);
    sc2_region_map_cache[sc2_region_map_cache_n].id = id;
    sc2_region_map_cache[sc2_region_map_cache_n++].handle = (int)h;
    return result;
}
static uint32_t sc2_RegionFromId(jass_t *j) { return sc2_region_from_id(j,(uint32_t)jass_checkinteger(j,1)); }
static uint32_t sc2_RegionFromName(jass_t *j) {
    cstring_t name=jass_checkstring(j,1);uint32_t id=0;
    if(!sc2_galaxy_region_id_by_name||!sc2_galaxy_region_id_by_name(name,&id))return jass_pushnullhandle(j,"region");
    return sc2_region_from_id(j,id);
}
static int sc2_region_map_bounds(jass_t *j) {
    float x1,y1,x2,y2;
    if (!sc2_galaxy_map_bounds || !sc2_galaxy_map_bounds(&x1,&y1,&x2,&y2)) {
        jass_rterror(j,"Map bounds unavailable");
        return 0;
    }
    return sc2_region_node(j,(sc2RegionNode_t){.kind=1,.x1=x1,.y1=y1,.x2=x2,.y2=y2});
}
static uint32_t sc2_RegionEntireMap(jass_t *j) {
    if (sc2_region_entire_handle > 0 && sc2_region_entire_handle < sc2_region_n)
        return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_region_entire_handle,"region");
    sc2_region_entire_handle = sc2_region_n;
    return sc2_region_result(j,sc2_region_map_bounds(j));
}
static uint32_t sc2_RegionPlayableMap(jass_t *j) {
    if (sc2_region_playable_handle > 0 && sc2_region_playable_handle < sc2_region_n)
        return jass_pushlighthandle(j,(handle_t)(uintptr_t)sc2_region_playable_handle,"region");
    sc2_region_playable_handle = (int32_t)sc2_region_n;
    return sc2_region_result(j,sc2_region_map_bounds(j));
}
static uint32_t sc2_RegionPlayableMapSet(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1);
    if (r) sc2_region_playable_handle = (int32_t)(uintptr_t)jass_checkhandle(j,1,"region");
    return 0;
}
static uint32_t sc2_RegionRandomPoint(jass_t *j) {
    sc2Region_t *r = sc2_region(j,1);
    if (!r || !r->root) return sc2_point_result(j,(sc2GPoint_t){0});
    sc2GPoint_t off = sc2_region_offset(r);
    for (int i=0;i<512;i++) {
        float x,y;
        if (sc2_region_sample(r->root,&x,&y) && sc2_region_contains(r->root,x,y))
            return sc2_point_result(j,(sc2GPoint_t){x+off.x,y+off.y});
    }
    return sc2_point_result(j,(sc2GPoint_t){0});
}
static uint32_t sc2_DoodadFromId(jass_t *j) {
    uint32_t id = (uint32_t)jass_checkinteger(j,1);
    void *p = sc2_galaxy_doodad_from_id ? sc2_galaxy_doodad_from_id(id) : NULL;
    return p ? jass_pushlighthandle(j,p,"doodad") : jass_pushnullhandle(j,"doodad");
}
