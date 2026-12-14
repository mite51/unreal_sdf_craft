#pragma once
#include "TriangleGrid.h"
#include <vector>

// Water occupies one bounded component of air below a fixed head. Terrain
// triangles close edges directly so a wall thinner than a cell can still seal.
struct BasinGrid
{
    static constexpr int Depth=21;
    int width,height,plane;
    std::vector<unsigned char> cells;
    // Fraction of each horizontal edge crossed by terrain at the waterline.
    std::vector<float> rim;
    float floorHit=-1.e30f;
    bool open=false;
    int surface=0;
    static constexpr unsigned char Wet=64,Absent=128;
    void exclude(int x,int y)
    {
        for(int z=0;z<Depth;z++) cells[x+width*y+plane*z]=Absent;
    }
    BasinGrid(int w,int h):width(w),height(h),plane(w*h),cells(plane*Depth),rim(plane*2,.5f) {}

    void triangle(const float* a,const float* b,const float* c)
    {
        forGridCrossings(a,b,c,[&](int k,int u,int v,int i,int j,float hit,float det)
        {
            // Clockwise collision faces. The closest face below the source
            // must point up, otherwise a buried spring would fill solid rock.
            if(k==2 && i==width/2 && j==height/2 && hit<Depth-.5f && hit>floorHit)
            {
                floorHit=hit;
                open=det<0;
            }
            int q[3]; q[u]=i; q[v]=j;
            q[k]=int(std::floor(hit-.5f));
            if(q[0]<0 || q[0]>=width || q[1]<0 || q[1]>=height || q[2]<0 || q[2]>=Depth) return;
            const int col=q[0]+q[1]*width;
            cells[col+q[2]*plane]|=1<<k;
            if(q[2]==Depth-1 && k<2) rim[2*col+k]=hit-q[k]-.5f;
        });
    }

    // Combine unfilled per-chunk crossings in the same order as triangle().
    // The nearest floor wins, while the last crossing owns each rim edge.
    void merge(const BasinGrid& part)
    {
        if(part.floorHit>floorHit) {floorHit=part.floorHit; open=part.open;}
        for(int i=0;i<plane*Depth;++i) cells[i]|=part.cells[i];
        for(int i=0;i<plane;++i)
        {
            const auto top=part.cells[i+plane*(Depth-1)];
            if(top&1) rim[i*2]=part.rim[i*2];
            if(top&2) rim[i*2+1]=part.rim[i*2+1];
        }
    }

    void fill()
    {
        if(!open) return;
        const int start=width/2+height/2*width+plane*(Depth-1);
        if(cells[start]&Absent) return;
        std::vector<int> queue{start};
        cells[start]|=Wet;
        const int steps[]={1,width,plane};
        const int sizes[]={width,height,Depth};
        for(size_t head=0;head<queue.size();++head)
        {
            const int a=queue[head];
            const int xyz[]={a%width,(a%plane)/width,a/plane};
            if(xyz[2]==Depth-1) ++surface;
            for(int k=0;k<3;k++) for(int sign:{-1,1})
            {
                if(xyz[k]+sign<0 || xyz[k]+sign>=sizes[k]) continue;
                int b=a+sign*steps[k];
                if((cells[b]&(Wet|Absent)) || (cells[std::min(a,b)]&(1<<k))) continue;
                cells[b]|=Wet;
                queue.push_back(b);
            }
        }
    }

    bool wet(int x,int y,int z=Depth-1) const
    {
        return x>=0 && x<width && y>=0 && y<height && z>=0 && z<Depth
            && (cells[x+y*width+z*plane]&Wet)!=0;
    }
};
