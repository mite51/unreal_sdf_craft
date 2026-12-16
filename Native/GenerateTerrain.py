"""Specialize the pinned column mesher for the runtime CPU and CUDA paths."""
from pathlib import Path
import sys

source, output = map(Path, sys.argv[1:3])
device = "--device" in sys.argv


def replace(code, old, new, count=1):
    if code.count(old) != count:
        raise ValueError(f"Review terrain specialization at {old}")
    return code.replace(old, new)


def write(name, text):
    path = output / name
    if not path.exists() or path.read_text() != text:
        path.write_text(text)


if not device:
    world = replace((source / "world.cpp").read_text(), '"source_columns.h"', '"AlpineHeight.h"')
    write("RuntimeColumns.cpp", replace(world, "sampleHeight(", "alpineHeight(", 2))

    # CPU and CUDA both call this host placement pass before stamping voxels.
    # Filter only the final bush candidates so surviving sites keep their keys.
    placement = (source / "trees/tree_placement.cpp").read_text()
    placement = replace(placement, "if (!shaded) out.push_back",
                        "if (!shaded && ForestEdge::allowsShrub(x, z, forest, trees)) out.push_back")
    write("RuntimePlacement.cpp", '#include "ForestEdge.h"\n' + placement)

    # Planting sites are one block above the floor of the shaped cap.
    # Extend only the first live trunk span, preserving the canopy, voxel
    # ownership, cut faces and shared LODs even after a damaged tree remesh.
    bark = (source / "trees/tree_mesher.cpp").read_text()
    bark = replace(bark, "float groundMin = t.root.y;", "float groundMin = t.root.y - 1.0f;")
    bark = replace(bark, "if (s.kind == SEG_TRUNK && s.parent < 0 && i == 0) a.c.y = std::min(a.c.y, groundMin - 0.15f);",
                   """if (s.kind == SEG_TRUNK && s.parent < 0 && i == 0) {
                    float drop = std::max(0.f, a.c.y - groundMin + 0.15f);
                    a.c.y -= drop;
                    a.arc -= drop;
                }""")
    # Bush stems use the visual twig path, unlike tree trunks.
    bark = replace(bark, """for (uint32_t i = 0; i + 1 < s.nodeCount; ++i)
                    emitPiece(i, 0, 1, sides, frames.at(t, s, i, 0.0f), frames.at(t, s, i, 1.0f));""",
                   """for (uint32_t i = 0; i + 1 < s.nodeCount; ++i) {
                    Ring start = frames.at(t, s, i, 0.0f);
                    if (s.parent < 0 && i == 0) start.c.y = groundMin - 0.15f;
                    emitPiece(i, 0, 1, sides, start, frames.at(t, s, i, 1.0f));
                }""")
    # The large-tree mesher marks longitudinal cuts with projection 3.
    # Continue the adjacent cap's ring coordinates down the entire split.
    bark = replace(bark, "        if (unifiedBase) emitLargeTreeWood(world, chunk, t, groundMin, skip, verts, idx, stats);",
                   """        if (unifiedBase) {
            const size_t first = verts.size();
            emitLargeTreeWood(world, chunk, t, groundMin, skip, verts, idx, stats);
            const float scale = 0.46f / t.baseRadius;
            for (size_t i = first; i < verts.size(); ++i) {
                Vertex& v = verts[i];
                if (v.layers[2] != 3) continue;
                v.uv[0] = 0.5f + (v.pos[0] + w.origin.x - t.root.x) * scale;
                v.uv[1] = 0.5f + (v.pos[2] + w.origin.z - t.root.z) * scale;
            }
        }""")
    write("RuntimeBark.cpp", bark)

mesh = (source if device else source / "terrain_mesh.cpp").read_text()
# Ground edges are now shared. Keep actual cliffs and mined walls, but
# don't extrude a second surface below an otherwise continuous cap.
start = mesh.index("                        // Watertight chunk-perimeter")
end = mesh.index("                    }\n\n                    // Bottom face", start)
mesh = mesh[:start] + mesh[end:]
mesh = replace(mesh, "                        bool emittedWall = false;\n", "")
mesh = replace(mesh, "                            emittedWall = true;\n", "")

# All caps sharing a corner must see the same coverage. U=-2 marks these
# caps, where V is unused by the wall fringe. Keep V=1 away from sand.
mesh = replace(mesh, "uint8_t& outGrass, uint8_t& outSnow)",
               "uint8_t& outGrass, uint8_t& outSnow, float& outV)")
start = mesh.index("    bool canGrass =")
end = mesh.index("\n}", start)
mesh = mesh[:start] + """    int grass = 0, snow = 0, sand = 0;
    for (int dz = -1; dz <= 0; ++dz)
        for (int dx = -1; dx <= 0; ++dx) {
            int x = wx + cornerX + dx, z = wz + cornerZ + dz;
            uint8_t f = columnFinish(world, x, z);
            grass += f == 1;
            snow += f == 2;
            if (!f) {
                int y = columnShapedY(world, x, z);
                sand += y >= 0 && world.getBlock(x, y, z) == SAND;
            }
        }
    outGrass = uint8_t((grass * 255 + 2) / 4);
    outSnow = uint8_t((snow * 255 + 2) / 4);
    outV = 1.f - sand * .25f;""" + mesh[end:]
mesh = replace(mesh, "uint8_t bg[4], bs[4];", "uint8_t bg[4], bs[4]; float capV[4];")
mesh = replace(mesh, "bg[k], bs[k]);", "bg[k], bs[k], capV[k]);")
for i in range(3):
    mesh = replace(mesh, f"pickN(tri[{i}]), -1.0f, 1.0f, bi.top, effFin",
                   f"pickN(tri[{i}]), -2.0f, capV[tri[{i}]], bi.top, effFin")
if not device:
    mesh += '\n#include "HorizonMesh.inl"\n'
write("RuntimeColumns.inl" if device else "RuntimeTerrain.cpp", mesh)
