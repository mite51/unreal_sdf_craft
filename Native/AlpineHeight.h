#pragma once
#include <source_columns.h>

namespace SourceColumns {
// Use the same world-space stencil on both sides of every tile, before
// classifying columns or uploading the terrain to the adaptive mesher.
// Keep the original surfaceAt() for deterministic forest placement.
SOURCE_HD inline float alpineHeight(float x, float z, bool& mountain)
{
    float h = sampleHeight(x,z,mountain);
    if (h <= 78.f) return h;

    // Separable binomial kernel. The center already has weight 36.
    // Linear slopes survive, but single-sample peaks and troughs soften.
    constexpr float weight[] = {1,4,6,4,1};
    float sum = 36.f*h;
    for (int dz=-2; dz<=2; ++dz)
        for (int dx=-2; dx<=2; ++dx)
        {
            if (!dx && !dz) continue;
            bool raised;
            sum += weight[dx+2]*weight[dz+2]*sampleHeight(x+dx,z+dz,raised);
        }
    return lerpf(h, sum/256.f, smoothstepf(78.f,86.f,h));
}
}
