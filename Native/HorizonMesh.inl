// Included only in the generated CPU terrain mesher so the cap packing,
// material spread and smooth lattice normals match the full-resolution path.
bool meshHorizon(const World& world,int ox,int oz,std::vector<Vertex>& vertices,
                 std::vector<uint32_t>& indices)
{
    constexpr int side=64, pitch=side+1;
    constexpr float tolerance=.18f;
    float heights[pitch*pitch]{};
    struct Surface { uint8_t top,finish; };
    Surface surfaces[side*side];
    auto height=[&](int x,int z)->float& { return heights[z*pitch+x]; };
    auto surface=[&](int x,int z)->Surface& { return surfaces[z*side+x]; };
    for(int z=0;z<side;++z) for(int x=0;x<side;++x)
    {
        const int wx=ox+x,wz=oz+z;
        const auto shape=world.columnShape(wx,wz);
        if(shape.shapedY<0) return false;
        const auto mat=world.getBlock(wx,shape.shapedY,wz);
        if(mat==AIR) return false;
        surface(x,z)={blockInfo(mat).top,columnFinish(world,wx,wz)};
        for(int k=0;k<4;++k)
        {
            auto& h=height(x+(k&1),z+(k>>1));
            const float y=shape.shapedY+shape.h[k];
            // A vertical step requires the regular mesher's side walls.
            if(h && h!=y) return false;
            h=y;
        }
    }
    // The full mesher emits walls for steps against neighboring columns.
    // Check the outer halo as well as the interior before omitting them.
    auto agrees=[&](int x,int z,int a,int b){
        const auto s=world.columnShape(ox+x,oz+z);
        auto matches=[&](int k){
            return s.shapedY+s.h[k]==height(x+(k&1),z+(k>>1));
        };
        return s.shapedY>=0 && matches(a) && matches(b);
    };
    for(int i=0;i<side;++i)
        if(!agrees(-1,i,1,3) || !agrees(side,i,0,2) ||
           !agrees(i,-1,2,3) || !agrees(i,side,0,1)) return false;
    auto lattice=[&](int x,int z) {
        return world.find(x>>4,z>>4)->cornerH[(z&15)*CORNERS+(x&15)];
    };
    auto point=[&](int x,int z){return Vec3(float(x),height(x,z),float(z));};
    vertices.clear();
    indices.clear();
    // Each pair of adjacent patches makes the same decision on its shared
    // edge. Always preserve every metre along a tile boundary, even when
    // both tiles are distant. No skirts, overlap or T-junctions.
    for(int z=0;z<side;z+=2) for(int x=0;x<side;x+=2)
    {
        const auto material=surface(x,z);
        auto vertex=[&](int dx,int dz,Vec3 face,uint8_t finish){
            const int wx=ox+x+dx,wz=oz+z+dz;
            const Vec3 n=normalize({(lattice(wx-1,wz)-lattice(wx+1,wz))*.5f,1,
                                    (lattice(wx,wz-1)-lattice(wx,wz+1))*.5f});
            uint8_t grass,snow;
            float cap;
            cornerSpread(world,wx,wz,0,0,0,0,grass,snow,cap);
            const auto f=sdfFinishInfo(finish);
            return makeVert(point(x+dx,z+dz),dot(face,n)>.4226f?n:face,-2,cap,
                            material.top,finish,f.fringeDepth,f.texture,grass,snow);
        };
        constexpr int u[]={0,0,0,1,2,2,2,1,1}, v[]={0,1,2,2,2,1,0,0,1};
        auto h=[&](int i){return height(x+u[i],z+v[i]);};
        auto triangle=[&](int a,int b,int c){
            auto p=[&](int i){return point(x+u[i],z+v[i]);};
            const auto face=normalize(cross(p(b)-p(a),p(c)-p(a)));
            const auto finish=face.y>=sdfFinishInfo(material.finish).minNormalY ? material.finish : 0;
            auto at=[&](int i){ return vertex(u[i],v[i],face,finish); };
            emitTri(vertices,indices,at(a),at(b),at(c));
        };
        int ring[8],count=0;
        for(int i=0;i<8;i+=2)
        {
            ring[count++]=i;
            const int mx=x+u[i+1],mz=z+v[i+1];
            if(mx==0 || mx==side || mz==0 || mz==side ||
               std::abs(h(i+1)-.5f*(h(i)+h((i+2)%8)))>tolerance)
                ring[count++]=i+1;
        }
        const int diagonal=std::abs(h(0)-h(4))<std::abs(h(2)-h(6)) ? 0 : 2;
        if(count==4 && std::abs(h(8)-.5f*(h(diagonal)+h(diagonal+4)))<=tolerance)
        {
            triangle(diagonal,diagonal+2,diagonal+4);
            triangle(diagonal,diagonal+4,(diagonal+6)%8);
        }
        else for(int i=0;i<count;++i) triangle(8,ring[i],ring[(i+1)%count]);
    }
    return true;
}
