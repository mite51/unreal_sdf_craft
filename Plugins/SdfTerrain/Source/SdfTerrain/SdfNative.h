#pragma once
#include <cstdint>

inline constexpr int SdfMaxGenerationRadius = 20;

struct SdfVertex
{
    float Position[3];
    int8_t Normal[4];
    float UV[2];
    uint8_t Blend[4], Layers[4];
};

struct SdfTileView
{
    const SdfVertex* Vertices;
    const uint32_t* Indices;
    int VertexCount, IndexCount, Generated, Resident;
    double SourceMs, MeshMs, AssembleMs;
    int TreeVertices;
    double AdaptiveMs, KernelMs;
    int AdaptiveCount, AdaptiveWorkers;
};

static_assert(sizeof(SdfTileView)==88, "Preserve Win64 tile and tree layout");

enum class SdfAction : int32_t
{
    Workshop, Pick, Mine, Place, Cut, Add, Paint, Undo, Redo, Save, Load, PreviewCut, PreviewAdd, Rotate, Tilt, Raise, Lower, Grow, Shrink, Torch, QueryDirty,
    Watermill, PlacePart, MinePart
};

// Stable save IDs. Anchors use whole metres in Unreal XYZ, Z up.
enum class MillPart : int32_t
{
    Wall, Window, Entry, LoftDoors, Post, Beam, Brace, Floor, Plinth, Corner, Steps,
    Gable, RoofSlope, Ridge, Dormer, Chimney, Lantern, Hoist, Wheel, AxleSupport,
    Bridge, Market, Pavers, Riverbank, RoofHigh, RoofBase,
    StairFlight, Partition, Rail, Masonry, ArrowLoop, Standard, Arch, Citadel, Deck, Count
};

enum class MillForm : int32_t { Legacy, Unit, Assembly, Hole, House, Panel, Vacancy };

struct SdfBlock
{
    MillPart Part{};
    int32_t X=0,Y=0,Z=0,Turn=0;
    // Ownership in the ordered native SDF history, independent of grid identity.
    int32_t First=0,Count=0;
    MillForm Form=MillForm::Legacy;
    int32_t Detail=0; // Local panel trim and door quadrant.
    bool IsPanelSlot() const { return Form==MillForm::Panel || Form==MillForm::Vacancy; }
    bool IsPanelType() const
    {
        using P=MillPart;
        return Part==P::Wall || Part==P::Window || Part==P::Entry ||
               Part==P::Post || Part==P::Beam || Part==P::Gable ||
               (Part>=P::StairFlight && Part<=P::Arch) || Part==P::Deck;
    }
    bool SameCell(const SdfBlock& b) const { return X==b.X && Y==b.Y && Z==b.Z; }
    void SelectForm()
    {
        using P=MillPart;
        Form=(Part==P::Wall || Part==P::Window || Part==P::Entry || (Part>=P::Post && Part<=P::Steps) ||
              Part==P::Ridge || Part==P::Chimney || Part==P::Lantern || Part==P::Pavers ||
              Part==P::RoofSlope || Part==P::RoofHigh || Part==P::RoofBase) ? MillForm::Unit : MillForm::Assembly;
    }
    bool operator==(const SdfBlock& b) const
    {
        return Detail==b.Detail && Form==b.Form && Part==b.Part && X==b.X && Y==b.Y && Z==b.Z && Turn==b.Turn;
    }
    bool Conflicts(const SdfBlock& b) const
    {
        if (Form==MillForm::Vacancy || b.Form==MillForm::Vacancy) return false;
        if (Form==MillForm::Panel || b.Form==MillForm::Panel)
            return SameCell(b) && Form!=MillForm::House && b.Form!=MillForm::House;
        if (Form==MillForm::Hole || b.Form==MillForm::Hole) return false;
        if (Form==MillForm::Unit || b.Form==MillForm::Unit)
            return Form==b.Form && SameCell(b);
        // Structural panels share a slot. Trim, beams and posts may meet there.
        if (Part<=MillPart::LoftDoors && b.Part<=MillPart::LoftDoors)
        {
            if (Z+3<=b.Z || b.Z+3<=Z) return false;
            if (Turn%2!=b.Turn%2) return X==b.X && Y==b.Y;
            return Turn%2 ? X==b.X && Y+2>b.Y && b.Y+2>Y
                          : Y==b.Y && X+2>b.X && b.X+2>X;
        }
        if (Part!=b.Part || Z!=b.Z) return false;
        if (Part==MillPart::Floor) return X+2>b.X && b.X+2>X && Y+2>b.Y && b.Y+2>Y;
        return X==b.X && Y==b.Y && (Part!=MillPart::RoofSlope || Turn==b.Turn);
    }
};

// A cut masks all earlier shapes in the cell. A later fill occupies it again.
inline bool MillCanPlace(const SdfBlock* blocks,int count,SdfBlock& target)
{
    const SdfBlock* hole=nullptr;
    for(int i=count-1;i>=0;--i)
    {
        const auto& b=blocks[i];
        if(b.Form==MillForm::Panel && b.SameCell(target)) return false;
        if(b.Form==MillForm::Hole && b.SameCell(target)) { hole=&b; break; }
    }
    if(hole)
    {
        for(int i=count-1;i>=0 && blocks[i].First>hole->First;--i)
            if(blocks[i].SameCell(target) && blocks[i].Form!=MillForm::Hole) return false;
        if(hole->Part==target.Part && hole->Turn==target.Turn) { target=*hole; return true; }
        return target.Form==MillForm::Unit || target.Form==MillForm::Panel;
    }
    if(target.Form==MillForm::Hole) return false;
    for(int i=0;i<count;++i)
        if(blocks[i].Conflicts(target)) return false;
    return true;
}

struct SdfPartHit
{
    float Point[3],Normal[3]; // Unreal XYZ in metres
    int32_t Index=-1;
    int32_t Cell[3]{};
};

struct SdfPartLine { float A[3],B[3]; };

struct SdfCommand
{
    SdfAction Action;
    float Origin[3], Direction[3];
    const wchar_t* File;
    int TileCount;
    int TileX[9], TileZ[9];
    float Hour=12;
    bool Paused=false;
    SdfBlock Block{};
    const SdfBlock* InitialBlocks=nullptr;
    int32_t InitialCount=0;
};

struct SdfLamp
{
    float X,Y,Z,Nx,Ny,Nz;
};

struct SdfResult
{
    uint16_t Chunks[9];
    int DirtyMask, PrimitiveCount, VoxelCount;
    float Hit[3], Floor;
    bool HasHit;
    char Message[96];
    int LampCount;
    SdfLamp Lamps[128];
    float Hour;
    bool Paused,Valid;
    // Occupies the two former padding bytes. Populated by Pick before edits.
    uint8_t Material,Finish;
};
static_assert(sizeof(SdfResult)==3232, "Preserve the Win64 edit result layout");

struct SdfTree
{
    int X,Y,Z,Slot,Turns,Cells;
    uint32_t Seed;
    uint64_t Damage;
    float Height, Tint[3];
    SdfTileView Near,Far;
};

struct SdfGuide
{
    float A[3],B[3],Radius;
    int Kind;
};
struct SdfTransfer
{
    // One shared D3D12 resource per batch. Each chunk has five consecutive
    // streams: float3 positions, packed basis, four half2 UVs, BGRA, uint32 indices.
    void* Resource;
    void* Fence;
    uint64_t Ready;
    uint32_t Offset[16], Bytes, SourceBytes, HostMeshBytes, CheckBytes, Slot;
    uint16_t Mask, Columns;
    bool* Submitted;
};
struct SdfWindow
{
    uint16_t Masks[4];
    float Height;
    int Sources;
};
struct SdfSession;
struct SdfPacingStats
{
    uint32_t TargetUs, Rounds, RequestedUs;
};
#ifdef SdfCuda_EXPORTS
#define SDF_NATIVE __declspec(dllexport)
#else
#define SDF_NATIVE __declspec(dllimport)
#endif

extern "C"
{
    // Borrowed data expires on the next forest operation on this session.
    SDF_NATIVE const char* SdfCatalog(SdfSession*,const SdfTree** Trees,int* Count);
    SDF_NATIVE const char* SdfForest(SdfSession*,int X,int Z,const SdfTree** Trees,int* Count);
    SDF_NATIVE const char* SdfForestRegion(SdfSession*,int X,int Z,uint16_t Mask,const SdfTree** Trees,int* Count);
    SDF_NATIVE int SdfVisibleChunks(SdfSession*,int X,int Z);
    SDF_NATIVE int SdfGuides(SdfSession*,const SdfGuide** Guides,int X,int Z,float* Biome);
    SDF_NATIVE const char* SdfRecipe(SdfSession*,int Slot,uint32_t Seed,const wchar_t* Output,SdfTree* Tree);
    SDF_NATIVE SdfSession* SdfCreate(int Device);
    // Call between jobs. Retain generated sources in the interactive window.
    SDF_NATIVE void SdfSetStreamWindow(SdfSession*,int TileX,int TileZ,int Radius);
    SDF_NATIVE const char* SdfBenchmarkWindow(SdfSession*,int X,int Z,int Edit,int Parity,SdfWindow*);
    // Single game-thread publisher. May run concurrently with a mesh job.
    SDF_NATIVE bool SdfTryLimitFrame(SdfSession*);
    SDF_NATIVE void SdfGpuFrame(SdfSession*,float GpuMs,SdfPacingStats* Stats);
    SDF_NATIVE bool SdfEdit(SdfSession* Session, const SdfCommand* Command, SdfResult* Result);
    // Copy before issuing the next edit on the session.
    SDF_NATIVE int SdfGetBlocks(SdfSession* Session,const SdfBlock** Blocks);
    SDF_NATIVE bool SdfTracePart(SdfSession*, const float* Eye,const float* Dir,SdfPartHit* Hit);
    SDF_NATIVE int SdfPartOutline(const SdfBlock*,SdfPartLine*,int Capacity);
    SDF_NATIVE int SdfPrimitiveOutline(SdfSession*,int Id,SdfPartLine*,int Capacity,bool* Cut);
    SDF_NATIVE int SdfTransferTile(SdfSession*,void* Device,int X,int Z,const SdfTileView* Parts,bool Verify,SdfTransfer* Out);
    // Skip leases already returned to this edit but not yet handed to D3D12.
    SDF_NATIVE int SdfTransferEditTile(SdfSession*,void* Device,int X,int Z,const SdfTileView* Parts,bool Verify,uint32_t HeldSlots,SdfTransfer* Out);
    SDF_NATIVE void SdfDestroy(SdfSession* Session);
    // Selected chunks have independent, zero-based indices and tile-local positions.
    SDF_NATIVE const char* SdfBuildParts(SdfSession*, int X, int Z, uint16_t Mask, SdfTileView* Summary, SdfTileView* Parts);
    // An empty successful result requests full resolution for this tile.
    SDF_NATIVE const char* SdfBuildHorizon(SdfSession*,int X,int Z,SdfTileView* View);
    // One caller per session. Views remain valid until the next build.
    SDF_NATIVE const char* SdfBuild(SdfSession* Session, int X, int Z, SdfTileView* View);
}
