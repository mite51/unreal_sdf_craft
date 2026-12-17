"""Specialize the runtime world while keeping the reference test oracle intact."""
from pathlib import Path
import sys

source, output = map(Path, sys.argv[1:])
world = source.read_text(encoding="utf8")


def replace(old, new):
    global world
    if world.count(old) != 1:
        raise ValueError("Review runtime world boundary: " + old)
    world = world.replace(old, new)


writer = "std::ofstream out(path);"
replace("    switch (type) {\n        case SDF_BOX:", """    switch (type) {
        case SDF_STAIRS:
            p.params[0]=p.params[1]=p.params[2]=.5f;
            p.params[3]=3; p.params[4]=1; p.params[5]=.02f;
            break;
        case SDF_BOX:""")
for next_line in ("e = {p.params[0], p.params[1], p.params[2]};", "p.params[axis] = halfExt;"):
    case = "        case SDF_BOX:\n            " + next_line
    replace(case, "        case SDF_STAIRS:\n" + case)
replace(writer, writer + " out.precision(9);")

# Workers only read a fully populated tile and halo. Leave the serial path
# available for standalone mesh calls and the original landscape telemetry.
replace('#include "sdf_world.h"', '''#include "sdf_world.h"
#include "AdaptiveWorker.h"
#include "StreamEdits.h"''')
invalidate = "            if (Chunk* c = terrain.find(cx, cz)) {"
replace(invalidate, "            if (SdfRecording) SdfRecording->emplace(cx, cz);\n" + invalidate)
prepare = "applyStateToWorldChunk(const_cast<Chunk&>(chunk));"
replace(prepare, "if (!SdfWorkerEngine) " + prepare)
replace("buildTerrainUpload(chunk.cx, chunk.cz);",
        "buildTerrainUpload(chunk.cx, chunk.cz, !SdfWorkerEngine);")
replace("    engine.meshChunk(tf,", """    auto& worker = SdfWorkerEngine ? *SdfWorkerEngine : engine;
    worker.meshChunk(tf,""")
replace("""    m_lastBuildMs = engine.lastTimings().totalMs;
    m_lastTris = (int)(outIndices.size() / 3);""",
        """    if (!SdfWorkerEngine) {
        m_lastBuildMs = engine.lastTimings().totalMs;
        m_lastTris = (int)(outIndices.size() / 3);
    }""")

if not output.exists() or output.read_text(encoding="utf8") != world:
    output.write_text(world, encoding="utf8")
