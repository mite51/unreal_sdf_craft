"""MSVC Release audit builds using existing CUDA and renderer objects."""
from pathlib import Path
import os, shutil, subprocess, sys

here=Path(__file__).resolve().parent
root=here.parents[1]
src=root.parent/'minecraft_sdf'
build=root/'Intermediate/Parity/Reference'
native=root/'Intermediate/Native-12.8'
work=root/'Intermediate/Parity'
work.mkdir(exist_ok=True)
cuda=Path(os.environ['CUDA_PATH'])
vk=Path(os.environ['VULKAN_SDK'])
win=['kernel32','user32','gdi32','winspool','shell32','ole32','oleaut32','uuid','comdlg32','advapi32']
def compile(files,incs,args,objects,libs,output):
    cmd=['cl','/nologo','/EHsc','/std:c++17','/O2','/Ob2','/DNDEBUG','/DNOMINMAX','/D_CRT_SECURE_NO_WARNINGS']
    cmd+=['/I'+str(p) for p in [here,cuda/'include',*incs]]
    if 'profile' in sys.argv: cmd.append('/DPARITY_PROFILE')
    cmd+=args+list(map(str,files))+['/link','/out:'+output,'/libpath:'+str(cuda/'lib/x64')]
    cmd+=list(map(str,objects))+list(map(str,libs))+[s+'.lib' for s in win]
    subprocess.run(cmd,cwd=work,check=True)
def once(s,key,value):
    if s.count(key)!=1: raise RuntimeError('Review hook '+key)
    return s.replace(key,value)
def world(file,hook):
    text=file.read_text(encoding='utf8')
    text=once(text,hook,'    audit::field(tf,yMin,yMax,vOps,prims,refineParams);\n'+hook)
    dest=work/'MeasuredWorld.cpp'
    dest.write_text('#include "Capture.h"\n'+text,encoding='utf8')
    return dest
plugin=root/'Plugins/SdfTerrain/Source/SdfTerrain'
if 'capture' in sys.argv or 'poll' in sys.argv:
    tile=(root/'Native/Tile.cpp').read_text(encoding='utf8')
    obj=native/'SdfCuda.dir/Release'
    objects=[obj/(name+'.obj') for name in 'Device Interop Geometry Clip Remesh RuntimeEngine RuntimeTreeCache source_jobs tree_prefab tree_prefab_io'.split()]
    for target,names in [('WorldCore','world terrain_mesh tree_species tree_skeleton tree_placement tree_voxelize tree_mesher oak_wood tree_canopy'),
                         ('Adaptive','sdf_editor sdf_scenes FlexiPolish'),('RuntimeRefine','RuntimeRefine RuntimeExtract RuntimeExport')]:
        objects.extend(native/'Reference'/(target+'.dir/Release')/(name+'.obj') for name in names.split())
    ref=root/'Native/Reference/src'
    if 'poll' in sys.argv:
        for label in ['Sleep','Yield']:
            folder=work/label
            folder.mkdir(exist_ok=True)
            variant=tile if label=='Sleep' else once(tile,
                'std::this_thread::sleep_for(std::chrono::milliseconds(1));','std::this_thread::yield();')
            source=work/(label+'Tile.cpp')
            source.write_text(variant,encoding='utf8')
            compile([source],[ref,ref/'trees',ref/'mesh',root/'Native',native/'Reference',plugin],
                ['/MT','/LD','/DSdfCuda_EXPORTS'],objects+[obj/'RuntimeWorld.obj'],
                ['cudadevrt.lib','cudart_static.lib'],str(folder/'SdfCuda.dll'))
            shutil.copy2(work/'Native.exe',folder)
        sys.exit(0)
    tile=once(tile,'        if (output) { view->Vertices=nullptr;', '''        audit::tile(land,x,z,mask,generated,view->SourceMs,meshMs,view->AdaptiveMs,kernelMs);
        if (output) { view->Vertices=nullptr;''')
    tile=once(tile,'        result->PrimitiveCount =', '''        if (cmd.Action==A::Workshop) { audit::step=0; audit::action(land,0); }
        else if (result->DirtyMask) { ++audit::step; audit::action(land,int(cmd.Action)); }
        result->PrimitiveCount =''')
    (work/'MeasuredTile.cpp').write_text(once(tile,'using Clock =','#include "Capture.h"\nusing Clock ='),encoding='utf8')
    runtime=world(native/'RuntimeWorld.cpp','    worker.meshChunk(tf,')
    compile(['MeasuredTile.cpp',runtime],[ref,ref/'trees',ref/'mesh',root/'Native',native/'Reference',plugin],
            ['/MT','/LD','/DSdfCuda_EXPORTS'],objects,['cudadevrt.lib','cudart_static.lib'],'SdfCuda.dll')
    clone=work/'Windows'
    shutil.copytree(root/'Saved/Packages/Shipping/Windows',clone,dirs_exist_ok=True,ignore=shutil.ignore_patterns('Saved'))
    shutil.copy2(work/'SdfCuda.dll',clone/'SdfCraft/Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll')
profile='profile' in sys.argv
suffix='Profile.exe' if profile else '.exe'
if profile or 'vulkan' in sys.argv or 'route' in sys.argv:
    original=world(src/'src/sdf_world.cpp','    engine.meshChunk(tf,')
    main=(src/'src/main.cpp').read_text(encoding='utf8')
    (work/'Frustum.inl').write_text(main[main.index('struct Frustum {'):main.index('void addLine(')],encoding='utf8')
    bench=build/'RuntimeTerrainBench.dir/Release'
    objects=[bench/(n+'.obj') for n in 'renderer sprites sdf_scenes terrain_mesh'.split()]
    extra=[src/'src/sdf_editor.cpp',src/'src/trees/forest_renderer.cpp']
    libs=[build/'Release'/(n+'.lib') for n in ['terrain_gpu','tree_prefab','sdf_engine','sdf_ui']]
    libs.extend([build/'third_party/glfw/src/Release/glfw3.lib',vk/'Lib/vulkan-1.lib','cudart.lib','cudadevrt.lib','cudart_static.lib'])
    third=src/'third_party'
    route='route' in sys.argv
    if route:
        # Keep the original async scheduler. Only substitute the square
        # footprint for the source disk and omit its unused CPU branch.
        remesh=main[main.index('void remeshChunk('):main.index('bool neighboursReady(')]
        stream=main[main.index('bool streamChunks('):]
        stream=stream[:stream.index('\n}')+2]
        stream=once(stream,'    if(!app.gpuTerrain)return streamCpuChunks(app);','')
        stream=stream[:stream.index('    std::set<std::pair<int,int>> seen;')]+"""
    const int tx=ccx>>2,tz=ccz>>2;
    for(int z=-app.radius;z<=app.radius;z++)for(int x=-app.radius;x<=app.radius;x++)
        targets.emplace_back(tx+x,tz+z);
    auto dist=[&](auto k){
        if(k.first==tx && k.second==tz)return 0.f;
        float dx=(k.first+.5f)*64-app.camPos.x,dz=(k.second+.5f)*64-app.camPos.z;
        return dx*dx+dz*dz;
    };
    std::stable_sort(targets.begin(),targets.end(),[&](auto a,auto b){return dist(a)<dist(b);});
"""+stream[stream.index('    // Full 64-block render chunks'):]
        (work/'Stream.inl').write_text(remesh+stream,encoding='utf8')
    compile([here/('Route.cpp' if route else 'Vulkan.cpp'),src/'src/sdf_world.cpp' if route else original,*extra],[src/'src',plugin,work,build/'generated',third,third/'imgui',third/'imgui/backends',
           third/'glfw/include',vk/'Include'],['/MD','/DVK_USE_PLATFORM_WIN32_KHR',f'/DASSET_DIR="{(src/"assets").as_posix()}"'],objects,libs,('Route' if route else 'Vulkan')+suffix)
    if not profile: shutil.copy2(build/'Release/cudart64_12.dll',work)
if profile or 'native' in sys.argv:
    compile([here/'Native.cpp'],[plugin],['/MT'],[],[native/'Release/SdfCuda.lib'],'Native'+suffix)
    # A separate folder ensures the loader uses the production DLL.
    (work/'stock').mkdir(exist_ok=True)
    shutil.copy2(work/('Native'+suffix),work/'stock')
    if not profile: shutil.copy2(root/'Plugins/SdfTerrain/Binaries/Win64/SdfCuda.dll',work/'stock')

if 'arrival' in sys.argv:
    # The stock --profile-trees option disables VSync. Measure the ordinary
    # --forest-arrival branch in a private translation unit with VSync intact.
    release=build
    main=(src/'src/main.cpp').read_text(encoding='utf8')
    hook='                arrivals.emplace_back(ms, treeChunks);'
    main=once(main,hook,hook+'''
                if (visibleTerrain && firstTileMs < 0) firstTileMs = ms;
                if (loaded) {
                    if(!app.renderer.vsyncEnabled()) throw std::runtime_error("VSync disabled");
                    std::printf("Startup terrain_ms=%.3f setup_ms=%.3f vsync=1\\n",firstTileMs,setupFromLaunch);
                    double last=0;
                    for(auto [stamp,count]:arrivals) {
                        std::printf("FRAME,%.4f,%u\\n",stamp-last,count);
                        last=stamp;
                    }
                }''')
    file=work/'Arrival.cpp'
    file.write_text(main,encoding='utf8')
    objects=[release/'MineCraftSDF.dir/Release'/(name+'.obj') for name in
        'renderer sprites sdf_scenes terrain_mesh sdf_editor sdf_world forest_renderer tree_prefab_preview'.split()]
    libs=[release/'Release'/(n+'.lib') for n in ['terrain_gpu','tree_prefab','sdf_engine','sdf_ui']]
    libs.extend([release/'third_party/glfw/src/Release/glfw3.lib',vk/'Lib/vulkan-1.lib','cudart.lib','cudadevrt.lib','cudart_static.lib'])
    third=src/'third_party'
    compile([file],[src/'src',release/'generated',third,third/'imgui',third/'imgui/backends',
            third/'glfw/include',vk/'Include'],['/MD','/DVK_USE_PLATFORM_WIN32_KHR',
            f'/DASSET_DIR="{(src/"assets").as_posix()}"',f'/DTREE_PREFAB_DIR="{(release/"tree-prefabs/Release").as_posix()}"'],
            objects,libs,'Arrival.exe')
    shutil.copy2(release/'Release/cudart64_12.dll',work)
