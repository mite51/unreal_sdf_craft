#include "SdfCoordinates.h"
#include "../BasinGrid.h"
#include "terrain_mesh.h"
#include <cstring>
#include <cstdio>

using namespace SdfTerrain;
static_assert(ChunkIndex<16>(-1) == -1 && ChunkIndex<16>(-16) == -1);
static_assert(ChunkIndex<64>(-65) == -2 && ChunkIndex<64>(64) == 1);
constexpr Point Far = PositionCm({-4000000000.25, 2.5, 4000000000.75});
static_assert(Far.Y == 400000000075.0 && Far.Z == 250.0);
static_assert(SourceBlocks(Far).X == -4000000000.25);
static_assert(Direction({0, 1, 0}).Z == 1);
static_assert(ReverseWinding({0, 1, 2}).B == 2);

static int checkBasinMerge()
{
    // A floor across the source, two overlapping waterline barriers,
    // and a reversed floor tied at the same height. The last barrier must win even when
    // its intersection fraction is exactly the default value of 0.5.
    BasinGrid all(5,5), first(5,5), second(5,5), combined(5,5);
    auto emit=[&](BasinGrid& part,const float* a,const float* b,const float* c) {
        all.triangle(a,b,c);
        part.triangle(a,b,c);
    };
    const float a[]={0,0,18}, b[]={0,6,18}, c[]={6,0,18};
    const float d[]={1.75f,0,19}, e[]={1.75f,4,19}, f0[]={1.75f,0,23};
    const float g[]={2,0,19}, h[]={2,4,19}, i0[]={2,0,23};
    emit(first,a,b,c);
    emit(first,d,e,f0);
    emit(second,g,h,i0);
    emit(second,a,c,b);
    combined.merge(first);
    combined.merge(second);
    combined.fill();
    all.fill();
    if(!all.surface || first.rim[2]==.5f || combined.rim[2]!=.5f || all.rim!=combined.rim ||
       all.floorHit!=combined.floorHit || all.cells!=combined.cells || all.surface!=combined.surface)
        return 2;
    return 0;
}

int main()
{
    if(checkBasinMerge()) return 2;
    World forward, reverse;
    for (int z = -1; z <= 1; ++z)
        for (int x = -1; x <= 1; ++x)
        {
            forward.generate(-4+x, -24+z);
            reverse.generate(-4-x, -24-z);
        }
    std::vector<Vertex> a, b;
    std::vector<uint32_t> ia, ib;
    TerrainMesh::meshChunk(forward, *forward.find(-4, -24), a, ia);
    TerrainMesh::meshChunk(reverse, *reverse.find(-4, -24), b, ib);
    if (ia.empty() || ia != ib || a.empty() || a.size() != b.size() ||
        std::memcmp(a.data(), b.data(), a.size()*sizeof(Vertex)) != 0)
        return 1;
    std::puts("PASS CPU mesh generation order and source coordinate checks");
}
