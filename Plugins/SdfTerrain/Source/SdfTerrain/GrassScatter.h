#pragma once
#include "SdfNative.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace SdfGrass {
// Closer roots fill the gaps between clumps without changing the broad
// world-space patches that choose short, medium and long grass.
constexpr float Spacing=.35f;
struct Seed { float X,Y,Z,SlopeX,SlopeY; uint32_t Hash; float Coverage=0; }; // tile-local metres, Z up
inline uint32_t hash(int x,int y,uint32_t salt=0) {
    uint32_t h=uint32_t(x)*0x9E3779B9u ^ uint32_t(y)*0x85EBCA6Bu ^ salt;
    h^=h>>16; h*=0x7FEB352Du; h^=h>>15; h*=0x846CA68Bu; return h^(h>>16);
}
inline float unit(uint32_t h) { return float(h>>8)*(1.f/16777216.f); }

// Use the published triangles, including edits, rather than a second height
// function. Jitter comes from world cells, so seams and rebuilds stay stable.
inline std::vector<Seed> scatter(const SdfTileView& mesh,int tileX,int tileY,int part) {
    const float ox=tileX*64.f, oy=tileY*64.f, x0=ox+(part%4)*16, y0=oy+(part/4)*16;
    const int gx0=int(std::floor(x0/Spacing)), gy0=int(std::floor(y0/Spacing));
    const int nx=int(std::ceil((x0+16)/Spacing))-gx0, ny=int(std::ceil((y0+16)/Spacing))-gy0;
    struct Cell { Seed P; float Coverage=0; bool Valid=false; };
    std::vector<Cell> cells(nx*ny);
    for(int y=0;y<ny;++y) for(int x=0;x<nx;++x) {
        auto& c=cells[x+y*nx]; const uint32_t h=hash(x+gx0,y+gy0);
        c.P={(x+gx0+.12f+.76f*unit(h))*Spacing-ox,
             (y+gy0+.12f+.76f*unit(hash(x+gx0,y+gy0,93)))*Spacing-oy,-1.e9f,0,0,h};
        c.Valid=c.P.X+ox>=x0 && c.P.X+ox<x0+16 && c.P.Y+oy>=y0 && c.P.Y+oy<y0+16;
    }
    auto cover=[](const SdfVertex& v) {
        if(v.Layers[1]==8 || v.Layers[0]>4 || v.Layers[1]==2) return 0.f;
        if(v.UV[0]<-1.5f) return (v.Blend[0]/255.f)*(1-v.Blend[1]/255.f);
        return v.Layers[0]==0 || (v.Layers[1]==1 && v.UV[0]<0) ? 1.f : 0.f;
    };
    for(int i=0;i+2<mesh.IndexCount;i+=3) {
        const auto& a=mesh.Vertices[mesh.Indices[i]];
        const auto& b=mesh.Vertices[mesh.Indices[i+1]];
        const auto& c=mesh.Vertices[mesh.Indices[i+2]];
        if(a.Layers[1]==8 || a.Normal[1]+b.Normal[1]+c.Normal[1]<180) continue;
        float ax=a.Position[0], ay=a.Position[2], az=a.Position[1];
        float ex=b.Position[0]-ax, ey=b.Position[2]-ay, ez=b.Position[1]-az;
        float fx=c.Position[0]-ax, fy=c.Position[2]-ay, fz=c.Position[1]-az;
        float det=ex*fy-ey*fx;
        if(std::abs(det)<1.e-7f) continue;
        float sx=(ez*fy-ey*fz)/det, sy=(ex*fz-ez*fx)/det;
        bool gentle=1.f/std::sqrt(1+sx*sx+sy*sy)>.70f;
        int xmin=std::max(0,int(std::floor((std::min({ax,b.Position[0],c.Position[0]})+ox)/Spacing))-gx0);
        int xmax=std::min(nx-1,int(std::floor((std::max({ax,b.Position[0],c.Position[0]})+ox)/Spacing))-gx0);
        int ymin=std::max(0,int(std::floor((std::min({ay,b.Position[2],c.Position[2]})+oy)/Spacing))-gy0);
        int ymax=std::min(ny-1,int(std::floor((std::max({ay,b.Position[2],c.Position[2]})+oy)/Spacing))-gy0);
        for(int y=ymin;y<=ymax;++y) for(int x=xmin;x<=xmax;++x) {
            auto& cell=cells[x+y*nx]; if(!cell.Valid) continue;
            float dx=cell.P.X-ax, dy=cell.P.Y-ay;
            float u=(dx*fy-dy*fx)/det, v=(ex*dy-ey*dx)/det;
            if(u<-.00001f || v<-.00001f || u+v>1.00001f) continue;
            float z=az+u*ez+v*fz;
            if(z<cell.P.Z) continue;
            cell.P.Z=z; cell.P.SlopeX=sx; cell.P.SlopeY=sy;
            cell.Coverage=gentle ? (1-u-v)*cover(a)+u*cover(b)+v*cover(c) : 0;
        }
    }
    std::vector<Seed> out;
    for(const auto& c:cells) if(c.Valid && unit(hash(int(c.P.Hash),0,719))<c.Coverage*.92f) {
        auto seed=c.P; seed.Coverage=c.Coverage; out.push_back(seed);
    }
    return out;
}
}
