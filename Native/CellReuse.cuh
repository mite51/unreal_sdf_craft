#pragma once
#include "CellReuse.h"
#include <math_constants.h>

// Include every sample used by the solver, even off-cell projection iterates,
// gradient probes and rejected crease candidates. A later operation outside
// this radius passes the original evaluator's early-out at every sample.
struct TrackedScene {
    const SDFSceneGPU& source;
    float3 origin;
    float reach = 0;
};
__device__ inline float maxAxis(float3 v) {
    return fmaxf(v.x, fmaxf(v.y, v.z));
}
__device__ inline SDFEvalResult evalUnifiedSDF(float3 p, TrackedScene& scene) {
    auto r = evalUnifiedSDF(p, scene.source);
    float3 delta = p - scene.origin;
    float radius = maxAxis(make_float3(fabsf(delta.x), fabsf(delta.y), fabsf(delta.z))) + fabsf(r.dist);
    // Limit the range where a 0.05 block roundoff margin is conservative.
    if (!isFinite3(p) || !(radius < 1024.f)) radius = CUDART_INF_F;
    scene.reach = fmaxf(scene.reach, radius);
    return r;
}
__device__ inline bool sameBits(float3 a, float3 b) {
    return __float_as_uint(a.x)==__float_as_uint(b.x) &&
           __float_as_uint(a.y)==__float_as_uint(b.y) &&
           __float_as_uint(a.z)==__float_as_uint(b.z);
}

// Stage 1 leaves vertex votes idle until the first flip pass. Carry cell
// identity into the first edge evaluation without allocating another array.
constexpr unsigned PriorCell = 1u << 16, WrittenCell = 1u << 17;
constexpr unsigned CellSlotMask = CellSlots-1;
static_assert(CellSlots == (1u << 16));

// Only single-sheet cells are eligible. Marking and the manifold decider
// always run on the new scene. With one sheet all crossing edges participate.
struct CellSolve {
    SolvedCell* output = nullptr;
    const SolvedCell* hit = nullptr;
    __device__ bool begin(CellReuse reuse, int4 xyz, float3 origin,
                          AdaptiveMeshGPU& mesh, unsigned index) {
        if (reuse.scores) mesh.d_vertVote[index]=0;
        if ((!reuse.previous && !reuse.next) || xyz.x>=1024 || xyz.y>=1024 || xyz.z>=1024) return false;
        unsigned key = 1u + xyz.x + (xyz.y << 10) + (xyz.z << 20);
        unsigned slot = (key * 2654435761u) >> 16;
        if (reuse.next && atomicCAS(&reuse.next[slot].key, 0u, key)==0u)
            output = reuse.next + slot;
        if (reuse.scores) mesh.d_vertVote[index] = slot | (output ? WrittenCell : 0);
        if (!reuse.previous) return false;
        const auto& old = reuse.previous[slot];
        if (old.key != key) return false;
        float gap = fmaxf(maxAxis(reuse.lo - origin), maxAxis(origin - reuse.hi));
        if (!(gap > old.reach + reuse.padding + 0.10f)) return false;
        if (reuse.scores) mesh.d_vertVote[index] |= PriorCell;
        hit = &old;
        if (reuse.counters) atomicAdd(reuse.counters+CellsReused, 1u);
        if (reuse.verify) return false;
        mesh.d_vPos[index] = old.position;
        mesh.d_vNormal[index] = old.normal;
        mesh.d_vPrimID[index] = old.material;
        mesh.d_vFeature[index] = VERT_SMOOTH;
        if (output) save(old.reach, mesh, index);
        return true;
    }
    __device__ void save(float reach, const AdaptiveMeshGPU& mesh, unsigned index) {
        if (!output) return;
        output->reach = reach;
        output->position = mesh.d_vPos[index];
        output->normal = mesh.d_vNormal[index];
        output->material = mesh.d_vPrimID[index];
    }
    __device__ void finish(CellReuse reuse, float reach, const AdaptiveMeshGPU& mesh, unsigned index) {
        if (hit && (!sameBits(hit->position, mesh.d_vPos[index]) ||
                    !sameBits(hit->normal, mesh.d_vNormal[index]) ||
                    hit->material != mesh.d_vPrimID[index]))
            atomicAdd(reuse.counters+CellErrors, 1u);
        save(reach, mesh, index);
    }
};
