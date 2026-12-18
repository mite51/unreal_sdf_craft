#include "GrassScatter.h"
#include <cstdio>
#include <stdexcept>

static void check(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
struct Ground {
    std::vector<SdfVertex> Vertices;
    std::vector<uint32_t> Indices;
    void quad(float x0,float z0,float x1,float z1,float height,int layer=0,float slope=0) {
        uint32_t base=uint32_t(Vertices.size());
        for(int i=0;i<4;++i) {
            SdfVertex v{};
            v.Position[0]=(i==1 || i==2)?x1:x0;
            v.Position[2]=i>=2?z1:z0;
            v.Position[1]=height+slope*v.Position[0];
            v.Normal[1]=127; v.Layers[0]=uint8_t(layer);
            v.UV[0]=-2; v.Blend[0]=layer==0 ? 255 : 0;
            Vertices.push_back(v);
        }
        for(auto i:{0,1,2,0,2,3}) Indices.push_back(base+i);
    }
    std::vector<SdfGrass::Seed> scatter(int tx=0,int ty=0,int part=0) {
        SdfTileView mesh{}; mesh.Vertices=Vertices.data(); mesh.Indices=Indices.data();
        mesh.VertexCount=int(Vertices.size()); mesh.IndexCount=int(Indices.size());
        return SdfGrass::scatter(mesh,tx,ty,part);
    }
};
int main() {
    try {
        Ground ground; ground.quad(0,0,16,16,7);
        auto a=ground.scatter(),b=ground.scatter();
        check(a.size()>1800 && a.size()<2100,"Unexpected scatter density");
        check(a.size()==b.size(),"Unstable scatter count");
        for(size_t i=0;i<a.size();++i) {
            check(a[i].X==b[i].X && a[i].Y==b[i].Y && a[i].Hash==b[i].Hash,"Seeds moved on rebuild");
            check(a[i].X>=0 && a[i].X<16 && a[i].Y>=0 && a[i].Y<16 && a[i].Z==7,"Seed outside its surface");
        }
        auto negative=ground.scatter(-2,-3);
        check(!negative.empty(),"Negative world coordinates lost grass");
        Ground cut; cut.quad(0,0,8,16,7); cut.quad(12,0,16,16,7);
        auto mined=cut.scatter();
        check(mined.size()<a.size(),"Cut retained its grass");
        for(auto p:mined) check(p.X<8 || p.X>=12,"Grass floated over a cut");
        ground.quad(0,0,8,16,9,8);
        for(auto p:ground.scatter()) check(p.X>=8,"Grass grew through a covering roof");
        Ground slope; slope.quad(0,0,16,16,4,0,.4f);
        for(auto p:slope.scatter()) check(std::abs(p.Z-(4+.4f*p.X))<.00001f,"Grass detached from slope");
        Ground cliff; cliff.quad(0,0,16,16,4,0,2);
        check(cliff.scatter().empty(),"Grass grew on steep cliffs");
        Ground snow; snow.quad(0,0,16,16,4,9);
        check(snow.scatter().empty(),"Grass grew on snow");
        Ground neighbors; neighbors.quad(0,0,32,16,4);
        auto left=neighbors.scatter(),right=neighbors.scatter(0,0,1);
        check(!left.empty() && !right.empty(),"Missing chunk boundary grass");
        for(auto p:left) check(p.X<16,"Left chunk crossed border");
        for(auto p:right) check(p.X>=16,"Right chunk crossed border");
        puts("Grass: deterministic scatter, negative coordinates, chunk borders, cuts, roofs, slopes and snow passed.");
    } catch(const std::exception& e) { std::fprintf(stderr,"%s\n",e.what()); return 1; }
}
