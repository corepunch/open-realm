/* Data-driven CEffectCreateUnit placement search. */
#include "s_combat_placement.h"

bool SC2_CombatFindPlacement(sc2MapObject_t const *object,float x,float y,float range,
                             float *placed_x,float *placed_y) {
    if (!object || !placed_x || !placed_y || !globals.edicts) return false;
    float const radius=SC2_ObjectCollisionRadius(object,SC2_ObjectRadius(object));
    bool clear=true;
    for (uint32_t i=1;i<globals.num_edicts;i++) {
        edict_t const *ent=&globals.edicts[i];
        if (!ent->inuse || !ent->unit.initialized || !SC2_UnitAlive(&ent->unit)) continue;
        float const other=ent->collision>0.0f ? ent->collision : ent->unit.radius;
        float const dx=x-ent->s.origin2.x,dy=y-ent->s.origin2.y,clearance=radius+other;
        if (dx*dx+dy*dy<clearance*clearance) { clear=false; break; }
    }
    if (clear) { *placed_x=x; *placed_y=y; return true; }
    if (!isfinite(range) || range<=0.0f) return false;
    /* Walk each ray directly past overlapping bounds; SpawnRange caps the search. */
    enum { DIRECTIONS=24 };
    float best=range;
    bool found=false;
    for (int direction=0;direction<DIRECTIONS;direction++) {
        float const angle=(float)(2.0*M_PI*direction/DIRECTIONS);
        float const dx=cosf(angle),dy=sinf(angle);
        float distance=0.0f;
        for (uint32_t step=0;step<globals.num_edicts && distance<=best;step++) {
            float const candidate_x=x+dx*distance,candidate_y=y+dy*distance;
            float exit=distance;
            bool blocked=false;
            for (uint32_t i=1;i<globals.num_edicts;i++) {
                edict_t const *ent=&globals.edicts[i];
                if (!ent->inuse || !ent->unit.initialized || !SC2_UnitAlive(&ent->unit)) continue;
                float const other=ent->collision>0.0f ? ent->collision : ent->unit.radius;
                float const clearance=radius+other;
                float const ox=ent->s.origin2.x-x,oy=ent->s.origin2.y-y;
                float const projection=ox*dx+oy*dy;
                float const perpendicular_sq=ox*ox+oy*oy-projection*projection;
                float const remaining=clearance*clearance-perpendicular_sq;
                if (remaining<=0.0f) continue;
                float const root=sqrtf(remaining);
                if (distance<projection-root || distance>projection+root) continue;
                blocked=true;
                exit=MAX(exit,projection+root);
            }
            if (!blocked) {
                if (!found || distance<best) {
                    *placed_x=candidate_x; *placed_y=candidate_y; best=distance; found=true;
                }
                break;
            }
            distance=exit+0.01f;
        }
    }
    return found;
}
