#pragma once
#include <algorithm>
#include <cmath>

// Report intersections along center-to-center grid edges on all three axes.
template<class Visitor>
inline void forGridCrossings(const float* a,const float* b,const float* c,Visitor visit)
{
    for(int k=0;k<3;k++)
    {
        int u=(k+1)%3,v=(k+2)%3;
        float bu=b[u]-a[u],bv=b[v]-a[v],cu=c[u]-a[u],cv=c[v]-a[v];
        float det=bu*cv-bv*cu;
        if(std::abs(det)<1e-8f) continue;
        int loU=int(std::ceil(std::min({a[u],b[u],c[u]})-.5001f));
        int loV=int(std::ceil(std::min({a[v],b[v],c[v]})-.5001f));
        float hiU=std::max({a[u],b[u],c[u]})-.4999f;
        float hiV=std::max({a[v],b[v],c[v]})-.4999f;
        for(int i=loU;i<=hiU;i++) for(int j=loV;j<=hiV;j++)
        {
            float x=i+.5f-a[u],y=j+.5f-a[v];
            float s=(x*cv-y*cu)/det,t=(bu*y-bv*x)/det;
            if(s<-.0001f || t<-.0001f || s+t>1.0001f) continue;
            visit(k,u,v,i,j,a[k]+s*(b[k]-a[k])+t*(c[k]-a[k]),det);
        }
    }
}
