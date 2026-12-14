// Isolate the exact CPU tree passes called by the GPU64 source benchmark.
// Match the hillside origin, one-chunk halo and Z-major traversal.
#include "world.h"
#include "trees/tree_mesher.h"
#include <chrono>
#include <cstdio>

int main()
{
    using Clock = std::chrono::steady_clock;
    World world;
    for (int z=-21; z<=-12; ++z)
        for (int x=-1; x<=8; ++x) world.generate(x,z);
    std::vector<Vertex> verts;
    std::vector<uint32_t> indices;
    puts("iteration,bark_ms,canopy_ms,bark_vertices,canopy_vertices,indices");
    for (int run=-3; run<40; ++run)
    {
        double bark = 0, canopy = 0;
        size_t wood = 0, leaves = 0, count = 0;
        for (int z=-20; z<-12; ++z)
            for (int x=0; x<8; ++x)
            {
                const auto& chunk = *world.find(x,z);
                verts.clear();
                indices.clear();
                auto start = Clock::now();
                emitTreeBark(world,chunk,nullptr,verts,indices);
                auto middle = Clock::now();
                auto split = verts.size();
                emitTreeCanopy(world,chunk,nullptr,verts,indices);
                auto end = Clock::now();
                bark += std::chrono::duration<double,std::milli>(middle-start).count();
                canopy += std::chrono::duration<double,std::milli>(end-middle).count();
                wood += split;
                leaves += verts.size()-split;
                count += indices.size();
            }
        printf("%d,%.4f,%.4f,%zu,%zu,%zu\n",run,bark,canopy,wood,leaves,count);
    }
}
