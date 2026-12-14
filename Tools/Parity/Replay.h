#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <vector>
#include "SdfNative.h"
#ifdef PARITY_PROFILE
#include <nvtx3/nvToolsExt.h>
struct ProfileEdit {
    explicit ProfileEdit(int i) { nvtxRangePushA(("mesh-"+std::to_string(i)).c_str()); }
    ~ProfileEdit() { nvtxRangePop(); }
};
#endif

using Clock=std::chrono::steady_clock;
inline double elapsed(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
inline void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
struct Batch { int x,z,mask,sdf; };
struct Replay {
    std::filesystem::path input;
    std::array<std::vector<Batch>,14> batches;
    using A=SdfAction;
    static constexpr A actions[]={A::Workshop,A::Cut,A::Undo,A::Load,A::Add,A::Undo,A::Undo,
                                  A::Mine,A::Mine,A::Place,A::Cut,A::Undo,A::Redo,A::Undo};
    explicit Replay(const char* folder):input(folder) {
        std::ifstream f(input/"tiles.csv");
        std::string row;
        while(std::getline(f,row)) {
            std::replace(row.begin(),row.end(),',',' ');
            std::istringstream line(row);
            Batch b{};
            int i;
            require(bool(line>>i>>b.x>>b.z>>b.mask>>b.sdf),"Missing tile fields");
            batches.at(i).push_back(b);
        }
        require(batches[0].size()==9,"Missing streaming tiles");
        for (int i=1;i<=13;++i) require(batches[i].size()==(i<10?2:1),"Missing edit batches");
    }
    SdfCommand command(int i) const {
        SdfCommand cmd{};
        cmd.Action=actions[i];
        if(i<10) {
            cmd.Origin[0]=.05f;cmd.Origin[1]=115;cmd.Origin[2]=-306.5f;cmd.Direction[1]=-1;
        } else {
            cmd.Origin[0]=16;cmd.Origin[1]=51.9f;cmd.Origin[2]=-296;cmd.Direction[2]=-1;
        }
        for(auto& b:batches[0]) {
            cmd.TileX[cmd.TileCount]=b.x;
            cmd.TileZ[cmd.TileCount++]=b.z;
        }
        return cmd;
    }
};
