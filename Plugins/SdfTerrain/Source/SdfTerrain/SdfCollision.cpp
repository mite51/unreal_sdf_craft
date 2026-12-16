#include "SdfTileComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "SdfRenderData.h"
#include "Async/Async.h"
#include "Chaos/CollisionConvexMesh.h"
#include "Chaos/TriangleMeshImplicitObject.h"
#include "PhysicsEngine/PhysicsSettings.h"

namespace
{
using FShape = Chaos::FTriangleMeshImplicitObject;
using FShapePtr = Chaos::FTriangleMeshImplicitObjectPtr;

struct FCookedTerrain
{
    FShapePtr Shape;
    double WorkerMs = 0, Completed = 0;
};

// ConvertMesh already welds these points by exact position. Keep the
// cooker winding, area tests, material slot and original face numbering.
template<class Index>
FShapePtr BuildWeldedTerrain(const FSdfRenderData& Data)
{
    FShape::ParticlesType Particles;
    Particles.AddParticles(Data.Points.Num());
    auto Vertices = MakeUnique<TArray<int32>>();
    Vertices->Reserve(Data.Points.Num());
    for (int32 I=0; I<Data.Points.Num(); ++I)
    {
        Particles.SetX(I,Data.Points[I]);
        Vertices->Add(I);
    }
    TArray<Chaos::TVector<Index,3>> Triangles;
    auto Faces = MakeUnique<TArray<int32>>();
    Triangles.Reserve(Data.Faces.Num()/3);
    Faces->Reserve(Data.Faces.Num()/3);
    for (int32 I=0; I<Data.Faces.Num(); I+=3)
    {
        const int32 A=Data.Faces[I+1], B=Data.Faces[I], C=Data.Faces[I+2];
        if (A==B || A==C || B==C) continue;
        const auto& P=Data.Points[A];
        const auto& Q=Data.Points[B];
        const auto& R=Data.Points[C];
        if (((P-Q)^(P-R)).SizeSquared()<=UE_SMALL_NUMBER ||
            !Chaos::FConvexBuilder::IsValidTriangle(P,Q,R)) continue;
        Triangles.Emplace(Index(A),Index(B),Index(C));
        Faces->Add(I/3);
    }
    if (Triangles.IsEmpty()) return nullptr;
    TArray<uint16> Materials;
    Materials.SetNumZeroed(Triangles.Num());
    return FShapePtr(new FShape(MoveTemp(Particles),MoveTemp(Triangles),MoveTemp(Materials),
        MoveTemp(Faces),MoveTemp(Vertices),false));
}

bool MatchesCook(const FShape& Fast,const FShape& Original)
{
    const auto& A=Fast.Elements();
    const auto& B=Original.Elements();
    if (A.GetNumTriangles()!=B.GetNumTriangles() || A.RequiresLargeIndices()!=B.RequiresLargeIndices()) return false;
    auto Compare = [&](const auto& L,const auto& R)
    {
        for(int I=0;I<L.Num();++I)
        {
            if(Fast.GetExternalFaceIndexFromInternal(I)!=Original.GetExternalFaceIndexFromInternal(I)) return false;
            for(int J=0;J<3;++J)
                if(Fast.Particles().GetX(L[I][J])!=Original.Particles().GetX(R[I][J])) return false;
        }
        return true;
    };
    return A.RequiresLargeIndices() ? Compare(A.GetLargeIndexBuffer(),B.GetLargeIndexBuffer())
                                    : Compare(A.GetSmallIndexBuffer(),B.GetSmallIndexBuffer());
}
}

struct FSdfCook
{
    TFuture<FCookedTerrain> Future;
    double Started=0;
};

TSharedPtr<FSdfCook> USdfTileComponent::PrepareCook(const TSharedPtr<FSdfRenderData>& Mesh)
{
    if (!Mesh->Welded || Mesh->Faces.IsEmpty() || FParse::Param(FCommandLine::Get(),TEXT("SdfStandardCook")))
        return nullptr;
    auto Job=MakeShared<FSdfCook>();
    Job->Started=FPlatformTime::Seconds();
    // Only immutable point/index arrays are accessed here. A discarded
    // streaming job can release its component while the worker finishes.
    Job->Future=Async(EAsyncExecution::TaskGraph,[Mesh] {
        const double Start=FPlatformTime::Seconds();
        TRACE_CPUPROFILER_EVENT_SCOPE(Sdf_ChaosCook);
        FCookedTerrain Result;
        Result.Shape=Mesh->Points.Num()<TNumericLimits<uint16>::Max()
            ? BuildWeldedTerrain<uint16>(*Mesh) : BuildWeldedTerrain<int32>(*Mesh);
        Result.Completed=FPlatformTime::Seconds();
        Result.WorkerMs=(Result.Completed-Start)*1000.;
        return Result;
    });
    return Job;
}

void USdfTileComponent::BeginCook(TSharedPtr<FSdfCook> Job)
{
    SetCanEverAffectNavigation(false);
    if (!IsRegistered()) SetCollisionProfileName(TEXT("BlockAll"));
    Body = NewObject<UBodySetup>(this);
    Body->BodySetupGuid = FGuid::NewGuid();
    Body->bGenerateMirroredCollision = false;
    Body->bDoubleSidedGeometry = true;
    Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
    if (!UPhysicsSettings::Get()->bSupportUVFromHitResults && !Body->bSupportUVsAndFaceRemap)
        PendingCook=MoveTemp(Job);
    CookStarted=PendingCook ? PendingCook->Started : FPlatformTime::Seconds();
    if (!PendingCook || FParse::Param(FCommandLine::Get(),TEXT("SdfCheckCook")))
        CookStandard();
}

void USdfTileComponent::CookStandard()
{
    // A live component can disappear on the very next frame. Only staged
    // components can safely bind an asynchronous UObject callback.
    if (!IsRegistered())
        Body->CreatePhysicsMeshesAsync(FOnAsyncPhysicsCookFinished::CreateUObject(this,&USdfTileComponent::CookDone));
    else
    {
        Body->CreatePhysicsMeshes();
        CookDone(Body->bCreatedPhysicsMeshes && (Data->Faces.IsEmpty() || !Body->TriMeshGeometries.IsEmpty()));
    }
}

bool USdfTileComponent::PromoteCollision()
{
    if (Body) return Cooked;
    if (!PendingCook) PendingCook=PrepareCook(Data);
    if (PendingCook && !PendingCook->Future.IsReady()) return false;
    BeginCook(MoveTemp(PendingCook));
    if (!PollCook() && !Cooked) return false;
    if (Failed) return false;
    SetCollisionProfileName(TEXT("BlockAll"));
    return true;
}

void USdfTileComponent::ReleaseCollision()
{
    PendingCook.Reset();
    if (!Body) return;
    SetCollisionProfileName(TEXT("NoCollision"));
    if (IsPhysicsStateCreated()) DestroyPhysicsState();
    Body=nullptr;
    Cooked=false;
    CookStarted=CookFinished=WorkerMs=0;
}

bool USdfTileComponent::PollCook()
{
    if (!PendingCook) return Cooked;
    const bool Verify=FParse::Param(FCommandLine::Get(),TEXT("SdfCheckCook"));
    if (!PendingCook->Future.IsReady() || (Verify && !Cooked)) return false;
    auto Result=PendingCook->Future.Get();
    PendingCook.Reset();
    if (Verify)
    {
        WorkerMs=Result.WorkerMs;
        Failed=!Result.Shape || Body->TriMeshGeometries.Num()!=1 ||
            !MatchesCook(*Result.Shape,*Body->TriMeshGeometries[0]);
        if (Failed) UE_LOG(LogTemp,Error,TEXT("Welded terrain collision mismatch"));
        return !Failed;
    }
    if (!Result.Shape)
    {
        CookStandard();
        return Cooked;
    }
    // Install only on the game thread before enabling collision. Like UE's
    // cooker, keep the implicit shape disabled until physics attaches it.
    Result.Shape->SetDoCollide(false);
    Body->TriMeshGeometries.Add(MoveTemp(Result.Shape));
    Body->bCreatedPhysicsMeshes=true;
    // Other partitions may still be meshing for several frames before
    // the game thread polls us. Exclude that delay from cook telemetry.
    WorkerMs=Result.WorkerMs;
    CookFinished=Result.Completed;
    Cooked=true;
    return true;
}
