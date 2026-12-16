#pragma once
#include "TriangleGrid.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <vector>

namespace Cave
{
using Key=std::pair<int,int>;
struct Seed { int x,y,z; };
struct Light { unsigned char sky,torch; };
struct Brick
{
    static constexpr int Count=256*128;
    unsigned char blocked[Count]{};
    Light cells[Count]{};
    int roof[256]{};
    Brick* adjacent[4]{};
    bool updating=false;

    // Project final triangles onto the three families of center-to-center
    // rays. A wall thinner than one cell still cuts the transport edge.
    void triangle(const float* a,const float* b,const float* c)
    {
        forGridCrossings(a,b,c,[&](int k,int u,int v,int i,int j,float hit,float)
        {
            int q[3]; q[u]=i; q[v]=j;
            int low=int(std::floor(hit-.5f));
            for(int side=0;side<2;side++)
            {
                q[k]=low+side;
                if(unsigned(q[0])>=16 || unsigned(q[1])>=16 || unsigned(q[2])>=128) continue;
                int col=q[0]+16*q[1];
                blocked[col+256*q[2]]|=1<<(2*k+side);
                if(k==2) roof[col]=std::max(roof[col],low+1);
            }
        });
    }
};
struct Cell
{
    Brick* b;
    int i;
    bool openSky() const { return i/256>=b->roof[i%256]; }
    Cell next(int d) const
    {
        static constexpr int step[]={1,-1,16,-16,256,-256};
        int j=i+step[d];
        Brick* other=b;
        if(d<4)
        {
            int mask=d<2?15:240;
            if((i&mask)==((d&1)?0:mask))
            {
                other=b->adjacent[d];
                j-=16*step[d];
            }
        }
        if(!other || unsigned(j)>=Brick::Count || (b->blocked[i]&(1<<d)) ||
           (other->blocked[j]&(1<<(d^1)))) return {nullptr,0};
        return {other,j};
    }
};
struct Field
{
    std::map<Key,Brick*> live;
    std::set<Key> dirty;
    std::vector<Seed> sources;
    void change(Key k,Brick* b)
    {
        if(b) live[k]=b; else live.erase(k);
        // Both channels die before crossing a second neighbor.
        for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) dirty.emplace(k.first+x,k.second+y);
    }
    void solve()
    {
        std::vector<Cell> queue;
        std::vector<Brick*> changed;
        changed.reserve(dirty.size());
        for(const auto& k:dirty)
        {
            auto found=live.find(k);
            if(found==live.end()) continue;
            Brick* b=found->second;
            changed.push_back(b);
            b->updating=true;
            int x=k.first,y=k.second;
            int d=0;
            for(Key neighbor:{Key{x+1,y},Key{x-1,y},Key{x,y+1},Key{x,y-1}})
            {
                auto it=live.find(neighbor);
                b->adjacent[d++]=it==live.end()?nullptr:it->second;
            }
            for(int i=0;i<Brick::Count;i++)
                b->cells[i]={static_cast<unsigned char>(i/256>=b->roof[i%256]?15:0),0};
        }
        for(auto* b:changed)
        {
            // Seed only the lip of each skylit column and unchanged borders.
            for(int d=0;d<4;d++)
            {
                for(int col=0;col<256;col++)
                {
                    int mask=d<2?15:240;
                    bool edge=(col&mask)==((d&1)?0:mask);
                    Brick* other=edge?b->adjacent[d]:b;
                    if(!other) continue;
                    int step=d<2?1:16;
                    int target=col+step*((d&1)?-1:1)*(edge?-15:1);
                    if(!other->updating)
                    {
                        for(int z=0;z<128;z++)
                        {
                            int i=target+z*256;
                            auto l=other->cells[i];
                            if(l.torch || (l.sky && z<b->roof[col])) queue.push_back({other,i});
                        }
                    }
                    for(int z=b->roof[col];z<other->roof[target];z++) queue.push_back({b,col+256*z});
                }
            }
        }
        for(auto p:sources)
        {
            auto it=live.find({p.x>>4,p.y>>4});
            if(it==live.end() || !it->second->updating || unsigned(p.z)>=128) continue;
            Cell c{it->second,(p.x&15)+16*(p.y&15)+256*p.z};
            c.b->cells[c.i].torch=13;
            queue.push_back(c);
        }
        for(size_t head=0;head<queue.size();head++)
        {
            Cell c=queue[head];
            Light l=c.b->cells[c.i];
            for(int d=0;d<6;d++)
            {
                Cell n=c.next(d);
                if(!n.b || !n.b->updating) continue;
                auto& v=n.b->cells[n.i];
                if(v.sky+1>=l.sky && v.torch+1>=l.torch) continue;
                // The atlas is diffuse fill. Let the shadowed point light
                // illuminate the opening without flooding the outside wall
                // from around its lip. Outdoor lamps still light open cells.
                const bool sky=v.sky+1<l.sky;
                const bool torch=v.torch+1<l.torch && (c.openSky() || !n.openSky());
                if (!sky && !torch) continue;
                if(sky) v.sky=l.sky-1;
                if(torch) v.torch=l.torch-1;
                queue.push_back(n);
            }
        }
        // Do not keep pointers to bricks that can be evicted between solves.
        for(auto* b:changed) b->updating=false;
        dirty.clear();
    }
};
}
