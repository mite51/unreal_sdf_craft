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
    Workshop, Pick, Mine, Place, Cut, Add, Paint, Undo, Redo, Save, Load, PreviewCut, PreviewAdd, Rotate, Tilt, Raise, Lower, Grow, Shrink, Torch, QueryDirty
};

struct SdfCommand
{
    SdfAction Action;
    float Origin[3], Direction[3];
    const wchar_t* File;
    int TileCount;
    int TileX[9], TileZ[9];
    float Hour=12;
    bool Paused=false;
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
