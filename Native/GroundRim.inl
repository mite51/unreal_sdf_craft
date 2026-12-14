// Included after the clipper's interpolation helpers on both CPU and CUDA.
#ifdef __CUDACC__
#define RIM_INLINE __device__ inline
#else
#define RIM_INLINE inline
#endif

RIM_INLINE bool editedInterval(unsigned long long mask,float a,float b)
{
    if (!mask || b<0 || a>16) return false;
    int first=a<=0 ? 0 : (a>=16 ? 63 : int(a*4));
    int last=b>=16 ? 63 : int(b*4);
    return (mask & (~0ull<<first) & (~0ull>>(63-last)))!=0;
}

// Keep both sides of a carved bank on the overlapping clip planes. Fitting
// only the grass triangles there can pull them away from the shared cut.
RIM_INLINE bool touchesEdit(const GroundRim& rim,float x0,float x1,float z0,float z1)
{
    return (x0<=.015f && editedInterval(rim.edited[0],z0,z1)) ||
           (x1>=15.985f && editedInterval(rim.edited[1],z0,z1)) ||
           (z0<=.015f && editedInterval(rim.edited[2],x0,x1)) ||
           (z1>=15.985f && editedInterval(rim.edited[3],x0,x1));
}

RIM_INLINE int rimSide(const ClipVert& a, const ClipVert& b)
{
    if (a.pos[0]==0 && b.pos[0]==0) return 0;
    if (a.pos[0]==16 && b.pos[0]==16) return 1;
    if (a.pos[2]==0 && b.pos[2]==0) return 2;
    if (a.pos[2]==16 && b.pos[2]==16) return 3;
    return -1;
}

// Both adjacent meshes must follow the same piecewise linear edge, even
// when refinement gave them different vertex counts. Also insert every
// crossed lattice corner so a long edge cannot cut across a change of slope.
RIM_INLINE int fitGroundRim(const GroundRim& rim, const ClipVert* polygon, int count, ClipVert* fitted)
{
    int n=0;
    for (int i=0;i<count;++i) {
        const ClipVert& a=polygon[i];
        const ClipVert& b=polygon[(i+1)%count];
        if (n>=12) return 0;
        ClipVert& p=fitted[n++];
        p=a;
        int side=rimSide(a,a);
        if (side<0) continue;
        float t=a.pos[side<2 ? 2 : 0];
        int k=t<16 ? int(t) : 15;
        const float* h=rim.height[side];
        float y=h[k]+(h[k+1]-h[k])*(t-k);
        // A blended cut can retain the terrain material below the surface.
        // Keep the original closure there rather than filling the excavation.
        if (fabsf(y-a.pos[1])>.06f) return 0;
        p.pos[1]=y;
        side=rimSide(a,b);
        if (side<0) continue;
        int axis=side<2 ? 2 : 0;
        float from=a.pos[axis], to=b.pos[axis];
        int step=from<to ? 1 : -1;
        int knot=step>0 ? int(from)+1 : int(ceilf(from))-1;
        for (;step*(to-knot)>0;knot+=step) {
            if (n>=12) return 0;
            ClipVert v=lerpClipVert(a,b,(knot-from)/(to-from));
            v.pos[axis]=float(knot);
            v.pos[1]=rim.height[side][knot];
            fitted[n++]=v;
        }
    }
    return n;
}

template<class Vertices, class Indices>
RIM_INLINE void emitGroundRim(const ClipVert* p, int n, bool inserted,
                              Vertices& vertices, Indices& indices)
{
    unsigned base=unsigned(vertices.size());
    for (int i=0;i<n;++i) vertices.push_back(toVulkanVertex(p[i]));
    if (inserted) {
        // An ordinary fan rooted on a subdivided edge would leave the
        // original chord and a vertical sliver. Fan from inside instead.
        ClipVert center=p[0];
        for (int i=1;i<n;++i) center=lerpClipVert(center,p[i],1.f/(i+1));
        vertices.push_back(toVulkanVertex(center));
    }
    for (int i=inserted ? 0 : 1;i<(inserted ? n : n-1);++i) {
        indices.push_back(inserted ? base+n : base);
        indices.push_back(base+i);
        indices.push_back(base+(i+1)%n);
    }
}
#undef RIM_INLINE
