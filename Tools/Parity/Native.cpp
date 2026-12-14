#include "Replay.h"
#include <memory>
#include <cstdio>

int main(int argc,char** argv) try {
    require(argc==3,"Native.exe capture output.csv");
    Replay replay(argv[1]);
    std::ofstream log(argv[2]);
    log.exceptions(std::ios::failbit|std::ios::badbit);
    log<<"edit,action,generated,source_ms,mesh_ms,adaptive_ms,kernel_ms,assemble_ms,vertices\n";
    std::unique_ptr<SdfSession,decltype(&SdfDestroy)> session(SdfCreate(0),SdfDestroy);
    const SdfTree* trees=nullptr;
    int count=0;
    if(auto err=SdfCatalog(session.get(),&trees,&count)) throw std::runtime_error(err);
    auto file=replay.input/"step1.sdf";
    for(int i=0;i<=13;i++) {
        auto cmd=replay.command(i);
        cmd.File=file.c_str();
        SdfResult result{};
        require(SdfEdit(session.get(),&cmd,&result),result.Message);
        int generated=0,vertices=0;
        double source=0,mesh=0,adaptive=0,kernel=0,assemble=0;
#ifdef PARITY_PROFILE
        ProfileEdit tag(i);
#endif
        for(auto b:replay.batches[i]) {
            SdfTileView tile{},parts[16]{};
            if(i) for(int t=0;t<9;++t) if(cmd.TileX[t]==b.x && cmd.TileZ[t]==b.z)
                require(result.Chunks[t]==b.mask,"Native edit changed different chunks");
            if(auto err=SdfBuildParts(session.get(),b.x,b.z,b.mask,&tile,parts)) throw std::runtime_error(err);
            generated+=tile.Generated;
            vertices+=tile.VertexCount;
            source+=tile.SourceMs;
            mesh+=tile.MeshMs;
            adaptive+=tile.AdaptiveMs;
            kernel+=tile.KernelMs;
            assemble+=tile.AssembleMs;
        }
        log<<i<<','<<int(cmd.Action)<<','<<generated<<','<<source<<','<<mesh<<','<<adaptive<<','
           <<kernel<<','<<assemble<<','<<vertices<<'\n';
    }
    return 0;
} catch (const std::exception& e) {fprintf(stderr,"%s\n",e.what());return 1;}
