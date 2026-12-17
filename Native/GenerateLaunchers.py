"""Build runtime CUDA launchers without modifying the reference test kernels."""
from pathlib import Path
import re
import sys

source, output = map(Path, sys.argv[1:])


def once(code, old, new):
    if code.count(old) != 1:
        raise ValueError("Review refinement boundary: " + old)
    return code.replace(old, new)


def specialize(file, entry, body, following=None, guard_flips=False):
    code = (source / (file + ".cu")).read_text(encoding="utf8")
    prefix = code[:code.index('extern "C" void ' + entry + '(')]
    suffix = code[code.index('extern "C" void ' + following + '('):] if following else ""
    if guard_flips:
        # Each pass observes the completed counter of the preceding pass.
        for name in ("kBuildEdgeHashTable", "kEvalFlips", "kTriVoteFlip",
                     "kVertVoteFlip", "kApplyFlips"):
            prefix, matches = re.subn(
                r"(__global__ void " + name + r"\([^)]*)\) \{",
                r"\1, const unsigned* previous) {\n    if (previous && !*previous) return;",
                prefix)
            if matches != 1:
                raise ValueError("Review flip kernel " + name)
        prefix = once(prefix, '#include "../sdf/SDFEval.cuh"', '#include "RefineEval.cuh"')
        prefix = warp_flips(device_rounds(incremental_refine(prefix)))
    if body == "RuntimeExtract":
        prefix = tracked_solver(prefix)
    path = output / (body + ".cu")
    text = prefix + '#include "' + body + '.inl"\n' + suffix
    if not path.exists() or path.read_text(encoding="utf8") != text:
        path.write_text(text, encoding="utf8")


def grouped_projection():
    # The compact passes run in aligned groups of four. Every lane gets
    # the same inputs and takes the same branches until the final store.
    a = sdf.index("SDF_HD SDF_INLINE float3 evalSDFGradient(")
    b = sdf.index("SDF_HD SDF_INLINE bool solve3x3(")
    c = sdf.index("SDF_HD SDF_INLINE float3 projectPointToSurface(")
    helpers = (sdf[a:b] + sdf[c:]).replace("const SDFSceneGPU& scene", "const GroupScene& scene")
    helpers = helpers.replace("SDF_HD SDF_INLINE", "__device__ __forceinline__")
    serial = "\n".join(f"    float d{i} = evalSDFDist(p + k{i} * h, scene);" for i in range(4))
    if helpers.count(serial) != 2:
        raise ValueError("Review four-point gradient evaluation")
    return helpers.replace(serial, """    unsigned lane=threadIdx.x & 3u;
    float3 k=lane==0 ? k0 : lane==1 ? k1 : lane==2 ? k2 : k3;
    float sample=evalSDFDist(p+k*h,scene);
    unsigned mask=groupMask();
    float d0=__shfl_sync(mask,sample,0,4);
    float d1=__shfl_sync(mask,sample,1,4);
    float d2=__shfl_sync(mask,sample,2,4);
    float d3=__shfl_sync(mask,sample,3,4);""")


def incremental_refine(code):
    # Keep the complete kernel available as an audit oracle and a fallback.
    start = code.index("__global__ void kEvalEdges(")
    split = code.index("    // Project target split point", start)
    end = code.index("    // Encourage Rivara", split)
    score = code[start:split]
    score = once(score, "__global__ void kEvalEdges(", "template<bool Track>\n__global__ void kScoreEdges(")
    score = once(score, "SDFSceneGPU scene, RefinementParams params, int numEdges)",
                 "SDFSceneGPU input, RefinementParams params, int numEdges, CellReuse reuse)")
    score = once(score, "    int K = params.edgeSamples;", """    if (reuse.counters) {
        atomicAdd(reuse.counters+ProjectionCandidates,1u);
        if constexpr (Track) atomicAdd(reuse.counters+FirstEdges,1u);
    }
    [[maybe_unused]] ScoreLookup lookup;
    if constexpr (Track) {
        if (lookup.restore(mesh,reuse,e,v0,v1,p0,p1)) return;
    }
    auto scene=scoreScene<Track>(input,p0);
    int K = params.edgeSamples;""")
    score += """    if (effectiveError > params.errorThreshold) flags |= EDGE_NEEDS_SPLIT;
    if constexpr (Track) lookup.save(scene.reach,effectiveError,bestT,flags);
    mesh.d_eError[e]=effectiveError;
    mesh.d_eSplitPos[e]=pStart;
    mesh.d_eFlags[e]=flags;
}

__global__ void kProjectSplits(AdaptiveMeshGPU mesh, SDFSceneGPU input, int allowed, unsigned* counters) {
    GroupScene scene{input};
    int i=(blockIdx.x*blockDim.x+threadIdx.x)/4;
    if (i>=allowed) return;
    if (!i && !threadIdx.x && counters) atomicAdd(counters+Projected,unsigned(allowed));
    int e=mesh.d_halfEdgeValsOut[i];
    float3 p0=mesh.d_vPos[mesh.d_eV0[e]], p1=mesh.d_vPos[mesh.d_eV1[e]];
    float edgeLen=len3(p1-p0);
    auto flags=mesh.d_eFlags[e];
    float3 pStart=mesh.d_eSplitPos[e];
""" + code[split:end] + """    __syncwarp(groupMask());
    if (threadIdx.x & 3u) return;
    mesh.d_eSplitPos[e]=pProj;
    mesh.d_eFlags[e]=flags;
}

"""
    helpers = sdf[sdf.index("SDF_HD SDF_INLINE void evalSDF("):sdf.index("// Central-difference tetrahedral gradient")]
    helpers = helpers.replace("const SDFSceneGPU& scene", "TrackedScene& scene")
    helpers = helpers.replace("SDF_HD SDF_INLINE", "__device__ __forceinline__")
    code = code[:start] + '#include "Refinement.cuh"\n' + helpers + grouped_projection() + score + code[start:]
    begin = code.index("__global__ void kEvalFlips(")
    stop = code.index("__global__ void kTriVoteFlip(",begin)
    flip = once(code[begin:stop], "const unsigned* previous)", "const unsigned* previous, bool track, bool compact)")
    flip = once(flip, "    if (e >= numEdges) return;", """    if (compact) {
        if (e >= mesh.d_halfEdgeValsOut[0]) return;
        e=mesh.d_halfEdgeValsOut[e+1];
    } else if (e >= numEdges) return;
    if (track) mesh.d_edgeConfirm[e]=0;""")
    flip = once(flip, "if (edgeExistsInHash(mesh, o0, o1)) return;", """if (edgeExistsInHash(mesh, o0, o1)) {
        if (track) mesh.d_edgeConfirm[e]=1;
        return;
    }""")
    code = code[:begin] + flip + code[stop:]
    code = once(code, "unsigned int* d_flipCounter, const unsigned* previous)",
                "unsigned int* d_flipCounter, const unsigned* previous, bool track)")
    return once(code, "    atomicAdd(d_flipCounter, 1u);", """    if (track) {
        // Invalidate the diagonal and all four sides of the changed quad.
        // Two flips can touch the same outer edge.
        auto invalidate = [&](int side) {
            if (side >= 0) atomicExch(mesh.d_edgeConfirm+side,1u);
        };
        invalidate(e);
        invalidate(e_u1_o0);
        invalidate(e_o0_u0);
        invalidate(e_w1_o1);
        invalidate(e_o1_w0);
    }
    atomicAdd(d_flipCounter, 1u);""")


def device_rounds(code):
    # Keep the original kernel indexing and early-outs. Host launch bounds
    # cover the maximum possible mesh, while the scalar bodies see live sizes.
    limits = {
        "numEdges": ["kEvalEdges", "kScoreEdges", "kConfirmSplits", "kBuildEdgeHashTable",
                     "kEvalFlips", "kVertVoteFlip", "kApplyFlips"],
        "numTris": ["kEvalTriInteriors", "kTriVoteSplit", "kTriVoteFlip", "kAccumulateOhtakeDualPlanes"],
        "numVerts": ["kZeroVertexAccumulators", "kSolveOhtakeVertices"],
        "numEdgesOld": ["kApplySplits"],
        "allowed": ["kProjectSplits"],
    }
    for limit, kernels in limits.items():
        for name in kernels:
            start = code.index("__global__ void " + name + "(")
            body = code.index("{", start)
            end = code.index("\n}", body)
            signature = code[start:body].rstrip()
            item = code[body+1:end]
            if ("int " + limit not in signature or item.count("blockIdx.x") != 1
                    or "__syncthreads" in item or "gridDim" in item):
                raise ValueError("Review round kernel " + name)
            assignment = limit + "=state->" + limit.removeprefix("num").lower() + ";"
            if name == "kApplySplits":
                assignment = ("numEdgesOld=state->edges; numVertsOld=state->verts; "
                              "numTrisOld=state->tris; allowedSplits=state->allowed;")
            head = signature[:-1] + """, const DeviceRounds* state) {
    if (state) {
        if (!state->active()) return;
        """ + assignment + """
    }"""
            # Keep the four-lane projector compact even with a large triangle
            # budget. Whole warp strides preserve every shuffle group.
            if name == "kProjectSplits":
                item = """
    auto run=[&](unsigned block) {""" + item.replace("blockIdx.x","block") + """
    };
    for (unsigned b=blockIdx.x; b*blockDim.x<unsigned(allowed)*4u; b+=gridDim.x)
        run(b);"""
            code = code[:start] + head + item + code[end:]
    return code


def warp_flips(code):
    # Derive both implementations from the same mesh tests and scoring
    # formula. Only the second pass has a compact list and spare lanes.
    start = code.index("__global__ void kEvalFlips(")
    end = code.index("__global__ void kTriVoteFlip(",start)
    scalar = code[start:end]
    a = scalar.index("    int e = blockIdx.x")
    b = scalar.index("    uint8_t fl",a)
    header = once(scalar[:a],"kEvalFlips(","kWarpFlips(")
    header = once(header,", bool track, bool compact","")
    body = scalar[b:scalar.rindex("\n}")]
    body = once(body,"if (track) mesh.d_edgeConfirm[e]=1;", "if (!threadIdx.x) mesh.d_edgeConfirm[e]=1;")
    # Reject slivers before submitting any field queries.
    a = body.index("    float3 nRef0 =")
    b = body.index("    // Guard against creating severe slivers",a)
    c = body.index("    // 1. SDF error comparison",b)
    d = body.index("    float3 cOld0 =",c)
    e = body.index("    float3 nOld0 =",d)
    normals = body[a:b] + body[e:]
    for i,center in enumerate(("cNew0","cNew1","cOld0","cOld1")):
        normals = once(normals, f"evalSDFGradient({center}, scene, 1e-4f)", f"samples.normal({4*i})")
    split = normals.index("    float3 nOld0 =")
    body = body[:a] + body[b:c] + body[d:e] + """
    FlipSamples samples(scene,pu0,pu1,po0,po1,cNew0,cNew1,cOld0,cOld1);
""" + normals[:split] + """
    float oldErr = fabsf(samples.distance(16))
                 + 0.5f * (fabsf(samples.distance(17)) + fabsf(samples.distance(18)));
    float newErr = fabsf(samples.distance(19))
                 + 0.5f * (fabsf(samples.distance(20)) + fabsf(samples.distance(21)));

""" + normals[split:]
    body = once(body, "    // 3. Material seam", "    if (threadIdx.x) return;\n    // 3. Material seam")
    warp = header + """
    auto evaluate=[&](unsigned e) {
    if (!threadIdx.x) {
        mesh.d_edgeConfirm[e]=0;
        mesh.d_flipGain[e]=0.f;
    }
""" + body + """
    };
    for (unsigned i=blockIdx.x; i<mesh.d_halfEdgeValsOut[0]; i+=gridDim.x)
        evaluate(mesh.d_halfEdgeValsOut[i+1]);
}

"""
    return code[:end] + '#include "FlipSamples.cuh"\n' + warp + code[end:]


def tracked_solver(code):
    # Overload just the solver's helpers. Scouting, topology, refinement and
    # export keep the normal evaluator, as does the entire reference binary.
    original = (source.parent / "sdf/SDFEval.cuh").read_text(encoding="utf8")
    start = original.index("SDF_HD SDF_INLINE void evalSDF(")
    end = original.index("SDF_HD SDF_INLINE bool solve3x3(")
    projection = original.index("SDF_HD SDF_INLINE float3 projectPointToSurface(")
    helpers = original[start:end] + original[projection:]
    if helpers.count("const SDFSceneGPU& scene") != 5:
        raise ValueError("Review solver sample tracking")
    helpers = helpers.replace("const SDFSceneGPU& scene", "TrackedScene& scene")
    helpers = helpers.replace("SDF_HD SDF_INLINE", "__device__ __forceinline__")
    hook = "__global__ void kSolveCoarseVertices("
    code = once(code, hook, '#include "CellReuse.cuh"\n' + helpers + "\n" + hook)
    code = once(code, "SDFSceneGPU scene, int numActiveBlocks, int baseMode) {",
                "SDFSceneGPU input, int numActiveBlocks, int baseMode, CellReuse reuse) {")
    code = once(code, "    float cubeVal[8];", """    if (reuse.scores && numComps > 1)
        for (unsigned i=0; i<numComps; ++i) mesh.d_vertVote[vBase+i]=0;
    CellSolve solved;
    TrackedScene scene{input, getCornerPos(g, xyz.x, xyz.y, xyz.z)};
    if (numComps == 1 && solved.begin(reuse, xyz, scene.origin, mesh, vBase)) return;
    float cubeVal[8];""")
    hook = "        mesh.d_vFeature[vIdx] = VERT_SMOOTH;"
    return once(code, hook, hook + "\n        solved.finish(reuse, scene.reach, mesh, vIdx);")


def runtime_header(name, text):
    path = output / "Runtime/sdf" / name
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_text(encoding="utf8") != text:
        path.write_text(text, encoding="utf8")


# Extend only the runtime headers. Existing primitive IDs and the packed
# primitive layout are shared by the unmodified reference tests and the DLL.
types = (source.parent / "sdf/SDFTypes.cuh").read_text(encoding="utf8")
types = once(types, "    SDF_PRIM_COUNT\n", "    SDF_STAIRS,\n    SDF_PRIM_COUNT\n")
types = once(types, '"Rounded Cone"', '"Rounded Cone", "Stairs"')
types = once(types, "        case SDF_ELLIPSOID:", "        case SDF_STAIRS:\n        case SDF_ELLIPSOID:")
runtime_header("SDFTypes.cuh", types)
sdf = (source.parent / "sdf/SDFEval.cuh").read_text(encoding="utf8")
hook = "SDF_EVAL_QUAL float evalSinglePrimitive("
sdf = once(sdf, hook, '#include "Stairs.inl"\n' + hook)
sdf = once(sdf, "        case SDF_SPHERE:", "        case SDF_STAIRS: d_prim = sdStairs(p, prim.params); break;\n        case SDF_SPHERE:")
runtime_header("SDFEval.cuh", sdf)
sdf = once(sdf, '#include "SDFTypes.cuh"', '#include "../sdf/SDFTypes.cuh"')
hook = "SDF_EVAL_QUAL SDFEvalResult evalUnifiedSDF("
sdf = once(sdf, hook, '#include "RefineShapes.inl"\n' + hook)
sdf = once(sdf, "float d_prim = evalSinglePrimitive(prim, p, scene.time);",
           "float d_prim = refineDistance(prim, p, scene.time);")
header = output / "RefineEval.cuh"
if not header.exists() or header.read_text(encoding="utf8") != sdf:
    header.write_text(sdf, encoding="utf8")

specialize("AdaptiveRefine", "launchStage2And3Refine", "RuntimeRefine", guard_flips=True)
specialize("CoarseDualMesh", "launchStage1ScoutAndExtract", "RuntimeExtract")
specialize("VulkanExport", "launchStage4VulkanExport", "RuntimeExport", "launchStage5Metrics")
