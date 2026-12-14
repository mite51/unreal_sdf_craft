#pragma once

// A complete warp handles one follow-up candidate. Four gradient stencils
// occupy lanes 0..15. Lanes 16..21 supply the six distance terms.
// All lanes participate in shuffles, including those without a query.
struct FlipSamples {
    float value;

    __device__ __forceinline__ FlipSamples(const SDFSceneGPU& scene,
            float3 pu0,float3 pu1,float3 po0,float3 po1,
            float3 cNew0,float3 cNew1,float3 cOld0,float3 cOld1) {
        const unsigned lane=threadIdx.x;
        const unsigned corner=lane&3u;
        const float3 delta=make_float3(corner==0 || corner==3 ? 1.f : -1.f,
                                       corner>=2 ? 1.f : -1.f,
                                       corner==1 || corner==3 ? 1.f : -1.f);
        const float3 center=lane<4 ? cNew0 : lane<8 ? cNew1 : lane<12 ? cOld0 : cOld1;
        float3 p=center+delta*1e-4f;
        if (lane==16) p=mix3(pu0,pu1,0.5f);
        if (lane==17) p=cOld0;
        if (lane==18) p=cOld1;
        if (lane==19) p=mix3(po0,po1,0.5f);
        if (lane==20) p=cNew0;
        if (lane==21) p=cNew1;
        value=lane<22 ? evalSDFDist(p,scene) : 0.f;
    }

    __device__ __forceinline__ float distance(int i) const {
        return __shfl_sync(0xffffffffu,value,i);
    }
    __device__ __forceinline__ float3 normal(int base) const {
        const float3 k0=make_float3( 1.f,-1.f,-1.f);
        const float3 k1=make_float3(-1.f,-1.f, 1.f);
        const float3 k2=make_float3(-1.f, 1.f,-1.f);
        const float3 k3=make_float3( 1.f, 1.f, 1.f);
        return normalize3(k0*distance(base)+k1*distance(base+1)+
                          k2*distance(base+2)+k3*distance(base+3));
    }
};
