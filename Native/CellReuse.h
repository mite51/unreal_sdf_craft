#pragma once
#include <cuda_runtime.h>

// Sparse, direct-mapped table. Active block order and scan offsets can change
// between launches, so only a complete lattice coordinate can identify a hit.
struct SolvedCell {
    unsigned key;
    float reach;
    float3 position, normal;
    int material;
};
constexpr unsigned CellSlots = 65536;
// Both endpoints refer to single-sheet cells in this version. A pair of
// distinct 16-bit slots is never zero. Direction matters to seam bisection.
struct EdgeScore {
    unsigned pair;
    float reach, error, t;
    unsigned flags;
};
constexpr unsigned ScoreSlots = 65536;
enum ReuseCounter : unsigned {
    CellsReused, CellErrors, ScoresReused, FirstEdges, ProjectionCandidates,
    Projected, FlipsReused, FlipCandidates, ScoreErrors, ProjectionErrors,
    FlipErrors, ReuseCounterCount
};
struct CellReuse {
    const EdgeScore* priorScores = nullptr;
    EdgeScore* scores = nullptr;
    const SolvedCell* previous = nullptr;
    SolvedCell* next = nullptr;
    float3 lo{}, hi{};
    float padding = 0;
    unsigned* counters = nullptr;
    bool verify = false;
};
inline thread_local CellReuse SdfCells{};
