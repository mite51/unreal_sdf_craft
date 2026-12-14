// Common construction shapes use the original distance helpers without
// general deformation and scaling. Keep the ordered CSG evaluator intact.
SDF_HD SDF_INLINE float refineDistance(const SDFPrimitive& shape, float3 world, float time)
{
    // Keep curved primitives on the reference path. Fused operations
    // in the inlined length calculations can change their last bits.
    if ((shape.type==SDF_BOX || shape.type==SDF_ROUNDED_BOX) &&
        shape.displacement==DISP_NONE && shape.scale.x==1.f && shape.scale.y==1.f &&
        shape.scale.z==1.f && shape.annular==0.f && shape.rounding==0.f) {
        float3 p=world-shape.position;
        const auto q=shape.rotation;
        if (q.x!=0.f || q.y!=0.f || q.z!=0.f || q.w!=1.f)
            p=invRotateVector(p,q);
        const auto* a=shape.params;
        const float3 b=make_float3(a[0],a[1],a[2]);
        return shape.type==SDF_BOX ? sdBox(p,b) : sdRoundedBox(p,b,a[3]);
    }
    return evalSinglePrimitive(shape,world,time);
}
