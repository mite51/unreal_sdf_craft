#include <cuda_runtime.h>
#include "RefineEval.cuh"
#include <cstdio>
#include <initializer_list>

// Compare both paths on the same GPU samples, including transformed shapes
// and each condition that requires the general primitive evaluator.
__global__ void compareShape(SDFPrimitive shape, unsigned* failures)
{
    unsigned i=blockIdx.x*blockDim.x+threadIdx.x;
    float3 p=shape.position+make_float3((int(i%32)-16)*.125f,
        (int((i/32)%32)-16)*.125f,(int(i/1024)-16)*.125f);
    float expected=evalSinglePrimitive(shape,p,.25f);
    float actual=refineDistance(shape,p,.25f);
    if(actual!=expected) atomicAdd(failures,1u);
}

int main()
{
    // Every former box boundary should now be solid all the way across.
    // Sample both sides of each seam under the treads and the outer wall.
    const float castle[]={2.f,5.f,4.f,24.f,.8f,.026f};
    for(int i=1;i<24;++i) for(float offset:{-.01f,0.f,.01f}) {
        float z=-4.f+i/3.f+offset;
        if(sdStairs(make_float3(0,-4,z),castle)>-.30f ||
           fabsf(sdStairs(make_float3(2,-4,z),castle))>1.e-5f ||
           fabsf(sdStairs(make_float3(2.1f,-4,z),castle)-.1f)>1.e-5f)
            return 4;
    }
    unsigned* failures=nullptr;
    if(cudaMalloc(&failures,sizeof(unsigned))!=cudaSuccess ||
       cudaMemset(failures,0,sizeof(unsigned))!=cudaSuccess) return 1;
    unsigned count=0;
    int runs=0;
    for(int type=0; type<SDF_PRIM_COUNT; ++type) for(int test=0;test<8;++test)
    {
        SDFPrimitive shape{};
        shape.type=type;
        shape.position=make_float3(-16.f,52.f,-300.f);
        shape.params[0]=1.f;
        shape.params[1]=.75f;
        shape.params[2]=.625f;
        shape.params[3]=.125f;
        if(type==SDF_STAIRS) {
            shape.params[3]=6.f;
            shape.params[4]=.8f;
            shape.params[5]=.02f;
        }
        shape.rotation=test==1 ? quatFromAxisAngle(1,2,3,.8f) : quatIdentity();
        shape.scale=make_float3(1.f,test==2 ? .75f : 1.f,1.f);
        if(test==3) {shape.displacement=DISP_TWIST;shape.dispParams[0]=.75f;}
        if(test==4) shape.annular=.15f;
        if(test==5) shape.rounding=.08f;
        if(test==6) shape.position=make_float3(.2167f,-.33f,1.5789f);
        if(test==7) {
            shape.rotation=quatFromAxisAngle(3,-1,5,1.37f);
            shape.params[0]=.138f;
            shape.params[1]=.59876f;
            shape.params[2]=1.579f;
        }
        compareShape<<<128,256>>>(shape,failures);
        if(cudaGetLastError()!=cudaSuccess) return 2;
        unsigned previous=count;
        if(cudaMemcpy(&count,failures,sizeof(count),cudaMemcpyDeviceToHost)!=cudaSuccess) return 3;
        if(count!=previous)
            printf("type %d case %d: %u mismatches\n",type,test,count-previous);
        ++runs;
    }
    cudaFree(failures);
    printf("Compared %d GPU distance samples, %u mismatches\n",runs*32768,count);
    return count ? 4 : 0;
}
