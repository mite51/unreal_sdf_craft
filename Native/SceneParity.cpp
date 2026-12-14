#include "SdfNative.h"
#include "sdf_world.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <cstdio>

namespace
{
// Adaptive export uses atomic allocation, so compare triangles independently
// of emission order. Preserve winding, normals, feature classes and materials.
using Point = std::array<int,9>;
using Triangle = std::array<Point,3>;
template<class Read>
auto triangles(const uint32_t* indices,int count,Read read)
{
    std::vector<Triangle> result;
    for (int i=0;i<count;i+=3)
    {
        Triangle t{};
        for (int j=0;j<3;++j) t[j]=read(indices[i+j]);
        if (t[0][8]==8) continue;
        // The source overlaps each edge by 1.5 cm and adds skirts. Compare
        // the unchanged interior here. checkCastleEdge tests the new join.
        if (std::any_of(t.begin(),t.end(),[](const Point& p) {
            return std::abs(std::remainder(p[0],1600.))<=2 ||
                   std::abs(std::remainder(p[2],1600.))<=2;
        })) continue;
        std::rotate(t.begin(),std::min_element(t.begin(),t.end()),t.end());
        result.push_back(t);
    }
    std::sort(result.begin(),result.end());
    return result;
}
Point point(float x,float y,float z,const int8_t* normal,const uint8_t* layers)
{
    return {int(std::round(x*100)),int(std::round(y*100)),int(std::round(z*100)),
        normal[0],normal[1],normal[2],normal[3],layers[0],layers[1]};
}
}

void compareScene(SdfSession* session,const std::filesystem::path& file)
{
    SDFState save;
    if (!loadSDFState(save,file) || save.primitives.size()!=42 || save.treeLayout!=TreeLayout::Procedural)
        throw std::runtime_error("Source reader could not recover workshop history");
    SDFLandscape reference;
    reference.setState(std::move(save));
    // Both sides of the cut, both workshop partitions and the watchtower.
    for (auto [cx,cz] : {std::pair{-1,-20},{0,-20},{0,-19},{1,-19},{-1,-21}})
    {
        const int n=(cx&3)+4*(cz&3);
        SdfTileView views[16]{},stats{};
        // Build three adjacent promoted chunks together. Repeat the batch
        // for each comparison to exercise scratch reuse on both workers.
        const bool grouped=cx>=0 && cz>=-20;
        const uint16_t mask=grouped ? 0x31 : uint16_t(1<<n);
        if (auto e=SdfBuildParts(session,cx>>2,cz>>2,mask,&stats,views)) throw std::runtime_error(e);
        if (stats.AdaptiveCount!=(grouped ? 3 : 1)) throw std::runtime_error("Wrong adaptive batch size");
        for (int i=0;i<16;++i) {
            if (bool(views[i].IndexCount)!=bool(mask & (1<<i)))
                throw std::runtime_error("Stale adaptive partition");
            for (int j=0;j<views[i].IndexCount;++j)
                if (views[i].Indices[j]>=unsigned(views[i].VertexCount))
                    throw std::runtime_error("Adaptive index outside partition");
        }
        auto& chunk=views[n];
        if (!chunk.AdaptiveCount) throw std::runtime_error("Expected promoted chunk");
        std::vector<Vertex> vertices;
        std::vector<uint32_t> indices;
        auto* source=reference.terrain.find(cx,cz);
        if (!source) source=reference.terrain.generate(cx,cz);
        auto original=[&]
        {
            reference.mesh(*source,vertices,indices);
            return triangles(indices.data(),int(indices.size()),[&](int i)
            {
                const auto& v=vertices[i];
                return point(v.pos[0]+16*(cx&3),v.pos[1],v.pos[2]+16*(cz&3),v.normal,v.layers);
            });
        };
        auto expected=original();
        auto repeat=original();
        auto actual=triangles(chunk.Indices,chunk.IndexCount,[&](int i)
        {
            const auto& v=chunk.Vertices[i];
            return point(v.Position[0],v.Position[1],v.Position[2],v.Normal,v.Layers);
        });
        auto overlap=[&](const auto& other)
        {
            std::vector<Triangle> common;
            std::set_intersection(expected.begin(),expected.end(),other.begin(),other.end(),std::back_inserter(common));
            return double(common.size())/std::max(expected.size(),other.size());
        };
        const double baseline=overlap(repeat), port=overlap(actual);
        printf("Scene %d,%d source=%zu repeat=%zu runtime=%zu reference overlap=%.3f port overlap=%.3f\n",
            cx,cz,expected.size(),repeat.size(),actual.size(),baseline,port);
        // Identical input can change refinement order and packed normals on CUDA.
        // Gate topology size separately from the repeatability of signed triangles.
        if (expected.empty() || std::abs(double(actual.size())-expected.size())>.01*expected.size() ||
            port<.30 || port+.08<baseline)
            throw std::runtime_error("Adaptive triangle parity failed");
    }
}

#include "LightBricks.h"
void checkCaveMesh(SdfSession* session)
{
    SDFState state;
    state.treeLayout=TreeLayout::Procedural;
    auto box=[&](float height,float size,float depth,OperationType op)
    {
        auto b=makeDefaultSDF(SDF_BOX,{8,height,-312},STONE,op);
        b.id=int(state.primitives.size()+1);
        b.params[0]=b.params[2]=size;
        b.params[1]=depth;
        computePrimitiveAABB(b);
        state.primitives.push_back(b);
    };
    box(94,6,5,SDF_UNION);
    box(94,4,3,SDF_SUBTRACT);
    for(int test=0;test<3;test++)
    {
        if(test==1) box(98,1.6f,3,SDF_SUBTRACT);
        if(test==2) box(98,2,1,SDF_UNION);
        SdfCommand cmd{};
        cmd.Action=SdfAction::Load;
        cmd.File=L"sealed-test.sdf";
        SdfResult result{};
        if(!saveSDFState(state,cmd.File) || !SdfEdit(session,&cmd,&result)) throw std::runtime_error("Cave fixture failed");
        SdfTileView summary{},parts[16]{};
        if(auto err=SdfBuildParts(session,0,-5,1,&summary,parts)) throw std::runtime_error(err);
        auto& mesh=parts[0];
        Cave::Brick brick;
        for(int i=0;i<mesh.IndexCount;i+=3)
        {
            float q[3][3];
            for(int j=0;j<3;j++)
            {
                auto p=mesh.Vertices[mesh.Indices[i+j]].Position;
                q[j][0]=p[0]; q[j][1]=p[2]; q[j][2]=p[1];
            }
            brick.triangle(q[0],q[1],q[2]);
        }
        Cave::Field field;
        field.change({0,-20},&brick);
        field.solve();
        int sky=brick.cells[94*256+136].sky;
        printf("CSG shaft state %d sky %d\n",test,sky);
        if(sky!=(test==1?15:0)) throw std::runtime_error("Cave mesh light leak");
    }
}
