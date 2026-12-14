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
runtime = replace(engine, hook, """    if (clipAdaptive(d_exportVerts, exportVertCount, outVerts, outIndices)) {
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
write("RuntimeEngine.cpp", '#include "Remesh.h"\n#include "Clip.h"\n#include <stdexcept>\n#include "SceneUpload.h"\n' + runtime)

helpers = engine[engine.index("struct ClipVert"):engine.index("} // namespace")]
helpers = replace(helpers, "inline ", "__device__ inline ", 4)
helpers = replace(helpers, "int clipPolyPlane(", "__device__ int clipPolyPlane(")
body = engine[engine.index("    const float loBound"):engine.index("bool ChunkSDFEngine::exportLastMeshOBJ")]
body = replace(body, "for (size_t t = 0; t < numTris; ++t) {", "{")
body = replace(body, "            continue;", "            return;")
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
template<bool Emit>
__device__ void clipTriangle(const ExportVertexGPU* m_hostExportScratch, unsigned t,
    ClipSink<Vertex, Emit>& outVerts, ClipSink<unsigned, Emit>& outIndices) {
""" + body
for name, device in [("sqrt", "sqrtf"), ("clamp", "clipClamp"), ("lround", "lroundf"),
                     ("fabs", "fabsf"), ("memcpy", "memcpy")]:
    code = code.replace("std::" + name, device)
write("DeviceClip.inl", code)
