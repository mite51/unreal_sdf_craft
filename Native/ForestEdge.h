#pragma once

#include "trees/tree_placement.h"
#include "world.h"
#include <cstdlib>
#include <cstring>

namespace ForestEdge {
// The original shrub distribution peaks at this woodland contour.
constexpr float Density = 0.15f;
constexpr float Range = 8.f;
constexpr int TreeRange = 12;
static_assert(TreeRange <= TREE_REACH, "Placement must include all neighboring trunks");

inline bool nearBoundary(int x, int z, float forest)
{
    const bool inside = forest >= Density;
    constexpr float d = Range * 0.70710678f;
    constexpr float offsets[][2] = {
        {Range,0}, {-Range,0}, {0,Range}, {0,-Range}, {d,d}, {d,-d}, {-d,d}, {-d,-d}
    };
    for (const auto& offset : offsets)
        if ((forestDensity(x + offset[0], z + offset[1]) >= Density) != inside)
            return true;
    return false;
}

// A contour can pass through bare ground where no trees survived. Use the
// placement pass's border of accepted trunks, independent of loaded chunks.
template<class Trees>
bool allowsShrub(int x, int z, float forest, const Trees& trees)
{
    // Source comparisons rely on the original planting sites for the whole run.
    static const bool legacy = [] {
        const char* value = std::getenv("SDF_LEGACY_SHRUBS");
        return value && std::strcmp(value, "1") == 0;
    }();
    if (legacy) return true;
    if (!nearBoundary(x, z, forest)) return false;
    int nearby = 0;
    for (const auto& tree : trees) {
        const int dx = tree.c.x - x, dz = tree.c.z - z;
        if (dx*dx + dz*dz <= TreeRange*TreeRange && ++nearby == 2)
            return true;
    }
    return false;
}
}
