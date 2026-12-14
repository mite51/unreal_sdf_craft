"""Specialize the pinned reference clipper without changing the test oracle."""
from pathlib import Path
import sys

source, output = map(Path, sys.argv[1:])
engine = source.read_text(encoding="utf-8")


def replace(code, old, new, count=1):
    if code.count(old) != count:
        raise ValueError(f"Review adaptive clipper boundary: {old}")
    return code.replace(old, new)


def write(name, text):
    path = output / name
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


hook = "    m_hostExportScratch.resize(exportVertCount);"
runtime = replace(engine, hook, """    GroundRim rim{};
    // Allow for surface approximation error on both sides of a smooth cut.
    rim.smoothSeal=std::clamp(2.f*params.errorThreshold,0.015f,0.16f);
    const float x=terrain.chunkOriginX, z=terrain.chunkOriginZ;
    for (const auto& p:primitives)
        rim.mark(p.aabbMin.x-x,p.aabbMin.z-z,p.aabbMax.x-x,p.aabbMax.z-z);
    for (const auto& v:voxelOps)
        rim.mark(v.center.x-x-.5f,v.center.z-z-.5f,v.center.x-x+.5f,v.center.z-z+.5f);
    const float* grid=terrain.cornerH+TERRAIN_HALO*(TERRAIN_GRID_CORNERS+1);
    for (int k=0;k<=16;++k) {
        rim.height[0][k]=grid[k*TERRAIN_GRID_CORNERS];
        rim.height[1][k]=grid[k*TERRAIN_GRID_CORNERS+16];
        rim.height[2][k]=grid[k];
        rim.height[3][k]=grid[16*TERRAIN_GRID_CORNERS+k];
    }
    if (clipAdaptive(d_exportVerts, exportVertCount, rim, outVerts, outIndices)) {
        job.commit();
        return;
    }
""" + hook)
runtime = replace(runtime, "    unsigned int exportVertCount = 0;", "")
hook = "    float cellSize = std::clamp"
runtime = replace(runtime, hook, """    RemeshJob job;
    unsigned int exportVertCount = 0;
    const auto* exported = computeMetrics ? nullptr :
        job.lookup(terrain,yMin,yMax,voxelOps,primitives,params,exportVertCount);
    if (!exported) {
""" + hook)
hook = "    checkCuda(cudaGetLastError(), \"after Stage1\");"
runtime = replace(runtime, hook, hook + "\n    const int coarse = m_mesh.numVerts;")
hook = "    if (exportVertCount < 3) return;"
runtime = replace(runtime, hook, """    exported = d_exportVerts;
    job.stage(exported, exportVertCount, coarse);
    }
""" + hook)
runtime = replace(runtime, "clipAdaptive(d_exportVerts,", "clipAdaptive(exported,")
runtime = replace(runtime, "m_hostExportScratch.data(), d_exportVerts,", "m_hostExportScratch.data(), exported,")
hook = '              "cpy exportVerts D2H");'
runtime = replace(runtime, hook, hook + "\n    job.commit();")
start = runtime.index("    // Upload terrain heightfield")
stop = runtime.index("    int activeBlocks = 0;", start)
original = replace(runtime[start:stop], "    SDFSceneGPU scene{};\n", "")
runtime = runtime[:start] + """    SDFSceneGPU scene{};
    if (!uploadScene(scene, terrain, voxelOps, primitives)) {
""" + original + "    }\n" + runtime[stop:]
# A failed grow must never leave an engine advertising unallocated storage.
# Reset the affected engine so the caller can retry with one worker.
runtime = replace(runtime, '        std::cerr << "[MineCraftSDF CUDA] " << msg << ": " << cudaGetErrorString(err) << std::endl;',
                  """        cudaGetLastError();
        if (err == cudaErrorMemoryAllocation) throw std::bad_alloc();
        throw std::runtime_error(std::string(msg) + ": " + cudaGetErrorString(err));""")
for ptr in ("m_mesh.d_cubTemp", "d_voxelOps", "d_primitives"):
    runtime = replace(runtime, f"if ({ptr}) cudaFree({ptr});",
                      f"if ({ptr}) {{ cudaFree({ptr}); {ptr} = nullptr; }}")
runtime = replace(runtime, "    bool computeMetrics)\n{", "    bool computeMetrics) try\n{")
runtime = replace(runtime, "bool ChunkSDFEngine::exportLastMeshOBJ",
                  "catch (...) { freeAll(); throw; }\n\nbool ChunkSDFEngine::exportLastMeshOBJ")
# Runtime refinement may have already accumulated its single elapsed span.
runtime = replace(runtime, "m_timings.totalMs = m_timings.scoutMs",
                  "m_timings.totalMs += m_timings.scoutMs")
# Natural ground meets the adjacent chunk at an exact lattice edge. Keep
# the small overlap and inward seals for walls, overhangs and excavations.
def ground_edges(code):
    code = replace(code, "    const float loBound = -0.015f;\n    const float hiBound = 16.015f;\n", "")
    code = replace(code, "    const float skirtDepth = 0.16f;\n", "")
    hook = "                Vertex vA2 = vA;"
    code = replace(code, hook, """                // Keep the deep seal at sharp features. Smooth cuts such as
                // the stream bed need only the two meshes' error allowance.
                const float skirtDepth = ca.feature || cb.feature ? 0.16f : rim.smoothSeal;
                // The seal faces across the join, so don't project the
                // upward-facing turf or its lighting down inside the solid.
                for (int axis=0;axis<3;++axis)
                    vA.normal[axis]=vB.normal[axis]=int8_t(127*planeOut[axis]);
                if (vA.layers[1]<=2) vA.layers[1]=vA.blend[0]=vA.blend[1]=0;
                if (vB.layers[1]<=2) vB.layers[1]=vB.blend[0]=vB.blend[1]=0;
""" + hook)
    hook = "        // Fast path (>92% of triangles)"
    code = replace(code, hook, """        const bool ground = (e0.normal[3] & 1) && e0.normal[1]>0 && e1.normal[1]>0 && e2.normal[1]>0
            && !touchesEdit(rim,minX,maxX,minZ,maxZ);
        const float loBound = ground ? 0.f : -0.015f;
        const float hiBound = ground ? 16.f : 16.015f;
""" + hook)
    hook = "        if (cnt < 3) continue;"
    return replace(code, hook, hook + """
        if (ground) {
            int fitted=fitGroundRim(rim,bufA,cnt,bufB);
            if (fitted) {
                emitGroundRim(bufB,fitted,fitted>cnt,outVerts,outIndices);
                continue;
            }
        }""")

runtime = ground_edges(runtime)
runtime = replace(runtime, "} // namespace\n\nChunkSDFEngine::ChunkSDFEngine()",
                  '#include "GroundRim.inl"\n} // namespace\n\nChunkSDFEngine::ChunkSDFEngine()')
write("RuntimeEngine.cpp", '#include "Remesh.h"\n#include "Clip.h"\n#include <stdexcept>\n#include "SceneUpload.h"\n' + runtime)

helpers = engine[engine.index("struct ClipVert"):engine.index("} // namespace")]
helpers = replace(helpers, "inline ", "__device__ inline ", 4)
helpers = replace(helpers, "int clipPolyPlane(", "__device__ int clipPolyPlane(")
body = engine[engine.index("    const float loBound"):engine.index("bool ChunkSDFEngine::exportLastMeshOBJ")]
body = replace(body, "for (size_t t = 0; t < numTris; ++t) {", "{")
body = ground_edges(body)
body = replace(body, "            continue;", "            return;", 2)
body = replace(body, "hiBound) continue;", "hiBound) return;")
body = replace(body, "if (cnt < 3) continue;", "if (cnt < 3) return;")
# The counting pass has no backing store. Reconstruct skirt endpoints locally.
for i in "ij":
    body = replace(body, f"outVerts[base + (uint32_t){i}]", f"toVulkanVertex(bufA[{i}])")
for op in ("min", "max"):
    for axis in (0, 2):
        a, b, c = (f"e{i}.pos[{axis}]" for i in range(3))
        body = replace(body, f"std::{op}({{{a}, {b}, {c}}})", f"f{op}f({a}, f{op}f({b}, {c}))")
code = helpers + """
#include "GroundRim.inl"
template<bool Emit>
__device__ void clipTriangle(const ExportVertexGPU* m_hostExportScratch, unsigned t, const GroundRim& rim,
    ClipSink<Vertex, Emit>& outVerts, ClipSink<unsigned, Emit>& outIndices) {
""" + body
for name, device in [("sqrt", "sqrtf"), ("clamp", "clipClamp"), ("lround", "lroundf"),
                     ("fabs", "fabsf"), ("memcpy", "memcpy")]:
    code = code.replace("std::" + name, device)
write("DeviceClip.inl", code)
