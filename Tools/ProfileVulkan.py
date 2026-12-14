"""Time GPU64's forced rebuild using existing VS2022 Release objects, without touching the reference."""
import os
import shutil
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
src = root.parent / "minecraft_sdf"
build = src / "build"
work = root / "Intermediate/VulkanProfile"
work.mkdir(parents=True, exist_ok=True)
text = (src / "benchmarks/runtime_terrain_bench.cpp").read_text()
def inject(anchor, replacement):
    global text
    if text.count(anchor) != 1:
        raise RuntimeError(f"Source changed at {anchor}")
    text = text.replace(anchor, replacement)

inject("auto rebuild=[&]", "double treeMs=0, uploadMs=0, gpuMs=0; int uploads=0; auto rebuild=[&]")
inject("gpu->build(land,renderer,jobs);", "auto g=Clock::now(); gpu->build(land,renderer,jobs); gpuMs+=elapsed(g);")
inject("TerrainMesh::meshGeneratedTrees(land.terrain,c,vertices,indices);",
       "auto t=Clock::now(); TerrainMesh::meshGeneratedTrees(land.terrain,c,vertices,indices); treeMs+=elapsed(t); t=Clock::now();")
inject("renderer.createMesh(vertices,indices);\n                    }\n                    c.terrainResident=true;",
       "renderer.createMesh(vertices,indices); uploadMs+=elapsed(t); uploads+=c.mesh!=nullptr;\n                    }\n                    c.terrainResident=true;")
inject("start=Clock::now();rebuild(originX,originZ,true);frame(originX,originZ);\n            if(k>=0)bulk.push_back(elapsed(start));",
       r'''treeMs=uploadMs=gpuMs=0; uploads=0;
            start=Clock::now();rebuild(originX,originZ,true);
            auto draw=Clock::now();frame(originX,originZ);
            double total=elapsed(start), frameMs=elapsed(draw);
            if(k>=0){
                bulk.push_back(total);
                printf("PROFILE,%d,%d,%.5f,%.5f,%.5f,%.5f,%.5f\n",k,uploads,gpuMs,treeMs,uploadMs,frameMs,total);
            }''')
(work / "profile.cpp").write_text(text)
cuda = Path(os.environ["CUDA_PATH"])
vulkan = Path(os.environ["VULKAN_SDK"])
objects = sorted((build / "RuntimeTerrainBench.dir/Release").glob("*.obj"))
if not objects:
    raise RuntimeError("Build the reference Release benchmark first")
includes = [src/"src", build/"generated", src/"third_party", src/"third_party/imgui",
            src/"third_party/imgui/backends", src/"third_party/glfw/include", cuda/"include", vulkan/"Include"]
libraries = [build/"Release"/(lib+".lib") for lib in ("terrain_gpu","tree_prefab","sdf_engine","sdf_ui")]
libraries += [build/"third_party/glfw/src/Release/glfw3.lib", vulkan/"Lib/vulkan-1.lib",cuda/"lib/x64/cudart.lib"]
args = ['cl','/nologo','/EHsc','/std:c++17','/MD','/O2','/DNDEBUG','/DNOMINMAX','/DVK_USE_PLATFORM_WIN32_KHR',
        '/D_CRT_SECURE_NO_WARNINGS',f'/DASSET_DIR="{(src/"assets").as_posix()}"']
args += ['/I'+str(path) for path in includes]
args += ['profile.cpp','/link','/out:profile.exe'] + [str(obj) for obj in objects if obj.stem in {"renderer","sdf_scenes","sdf_world","sprites","terrain_mesh"}]
args += [str(lib) for lib in libraries] + ['user32.lib','gdi32.lib','shell32.lib','advapi32.lib','ole32.lib']
subprocess.run(args, cwd=work, check=True)
shutil.copy2(build/"Release/cudart64_12.dll", work)
output = root / "Saved/vulkan-profile.log"
with output.open("w") as log:
    subprocess.run([work/"profile.exe","gpu64","hillside","40"], cwd=src, stdout=log, stderr=subprocess.STDOUT, check=True)
print(output)
