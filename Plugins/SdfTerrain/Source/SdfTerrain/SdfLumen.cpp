#include "SdfLumen.h"
#include "SdfRenderData.h"

namespace
{
template<class Indices,class ReadPosition>
void BuildVolume(FDistanceFieldVolumeData& Volume,const FBox3f& Bounds,float Pitch,
                 const Indices& Faces,ReadPosition Position)
{
    Volume.LocalSpaceMeshBounds=Bounds;

    constexpr int B=DistanceField::BrickSize, U=DistanceField::UniqueDataBrickSize;
    constexpr int Border=DistanceField::MeshDistanceFieldObjectBorder;

    auto Count=[Pitch](float Size){return FMath::Clamp(FMath::CeilToInt((Size/Pitch+2*Border)/U),1,20);};
    const auto Size=Bounds.GetSize();
    const FIntVector D(Count(Size.X),Count(Size.Y),Count(Size.Z));
    const FIntVector N=D*U+FIntVector(1);
    const FVector3f Step=Size/FVector3f(D*U-FIntVector(2*Border));
    const FVector3f Origin=Bounds.Min-Step*Border;
    const float Band=Step.Size()*DistanceField::BandSizeInVoxels;
    const float Scale=1.f/Bounds.GetExtent().GetMax();
    auto& Mip=Volume.Mips[DistanceField::NumMips-1];
    Mip.IndirectionDimensions=D;
    Mip.VolumeToVirtualUVScale=FVector3f(1.f)/(FVector3f(D*U)*Step*Scale);
    Mip.VolumeToVirtualUVAdd=FVector3f(.5f);
    Mip.DistanceFieldToVolumeScaleBias=FVector2f(2*Band*Scale,-Band*Scale);
    const int XY=N.X*N.Y;
    TArray<float> Dist;
    Dist.Init(Band,XY*N.Z);
    TArray<int8> Below;
    if(!Volume.bMostlyTwoSided) Below.SetNumZeroed(Dist.Num());

    // Rasterize crossings on all three lattice axes, retaining the subvoxel
    // intercept on either side. UE winding is clockwise from the air side.
    const int Stride[]={1,N.X,XY};
    for(int F=0;F<Faces.Num();F+=3)
    {
        auto Grid=[&](int J){return (Position(Faces[F+J])-Origin)/Step;};
        FVector3f A=Grid(0),E=Grid(1)-A,H=Grid(2)-A;
        const auto Normal=(E^H);
        for(int K=0;K<3;K++)
        {
            const int X=(K+1)%3,Y=(K+2)%3;
            const float Det=Normal[K];
            if(FMath::Abs(Det)<1.e-7f) continue;
            auto First=[&](int Axis){return FMath::Max(0,FMath::CeilToInt(A[Axis]+FMath::Min3(0.f,E[Axis],H[Axis])-.0001f));};
            auto Last=[&](int Axis){return FMath::Min(N[Axis]-1,FMath::FloorToInt(A[Axis]+FMath::Max3(0.f,E[Axis],H[Axis])+.0001f));};
            const int X0=First(X),X1=Last(X),Y0=First(Y),Y1=Last(Y);
            for(int J=Y0;J<=Y1;J++) for(int I=X0;I<=X1;I++)
            {
                float S=((I-A[X])*H[Y]-(J-A[Y])*H[X])/Det;
                float T=(E[X]*(J-A[Y])-E[Y]*(I-A[X]))/Det;
                if(S<-.0001f || T<-.0001f || S+T>1.0001f) continue;
                const float Q=A[K]+S*E[K]+T*H[K];
                const int L=FMath::Clamp(FMath::FloorToInt(Q),0,N[K]-2);
                const int Index=I*Stride[X]+J*Stride[Y]+L*Stride[K];
                Dist[Index]=FMath::Min(Dist[Index],(Q-L)*Step[K]);
                Dist[Index+Stride[K]]=FMath::Min(Dist[Index+Stride[K]],(L+1-Q)*Step[K]);
                if(K==2 && !Volume.bMostlyTwoSided) Below[Index]=Det<0?-1:1;
            }
        }
    }
    // Separable L1 transform. Contract the resulting upper bound for tracing.
    for(int K=0;K<3;K++)
    {
        const int S=Stride[K], Width=S*N[K];
        for(int Base=0;Base<Dist.Num();Base+=Width)
        {
            for(int I=Base+S;I<Base+Width;I++) Dist[I]=FMath::Min(Dist[I],Dist[I-S]+Step[K]);
            for(int I=Base+Width-S-1;I>=Base;I--) Dist[I]=FMath::Min(Dist[I],Dist[I+S]+Step[K]);
        }
    }
    if(!Volume.bMostlyTwoSided) for(int I=0;I<XY;I++)
    {
        int Sign=1;
        for(int J=I+(N.Z-1)*XY;J>=0;J-=XY)
        {
            if(Below[J]) Sign=Below[J];
            Dist[J]*=Sign;
        }
    }
    // Terrain is clipped on the horizontal chunk planes. The first
    // sample outside each cut has no vertical crossings of its own.
    // Continue the signed edge into the filter border instead of blending
    // the solid side against a positive (air) column in the adjacent brick.
    if(!Volume.bMostlyTwoSided)
    {
        for(int K=0;K<2;++K)
        {
            if(!FMath::IsNearlyEqual(Size[K],1600.f,.05f)) continue;
            const int S=Stride[K], Width=S*N[K];
            for(int Base=0;Base<Dist.Num();Base+=Width)
                for(int I=0;I<Border;++I)
                {
                    FMemory::Memcpy(&Dist[Base+I*S],&Dist[Base+Border*S],S*sizeof(float));
                    FMemory::Memcpy(&Dist[Base+Width-(I+1)*S],&Dist[Base+Width-(Border+1)*S],S*sizeof(float));
                }
        }
    }
    // Runtime volumes have one resident mip. No streaming requests or disk
    // offsets may outlive the chunk. Neighbor bricks share the last plane.
    const int Bricks=D.X*D.Y*D.Z;
    Mip.NumDistanceFieldBricks=Bricks;
    auto& Out=Volume.AlwaysLoadedMip;
    Out.SetNumUninitialized(Bricks*(sizeof(uint32)+B*B*B));
    uint8* Write=Out.GetData()+Bricks*sizeof(uint32);
    int Page=0;
    for(int Z=0;Z<D.Z;Z++) for(int Y=0;Y<D.Y;Y++) for(int X=0;X<D.X;X++)
    {
        FMemory::Memcpy(Out.GetData()+Page*sizeof(uint32),&Page,sizeof(uint32));
        ++Page;
        for(int W=0;W<B;W++) for(int V=0;V<B;V++)
        {
            const int Row=(Z*U+W)*XY+(Y*U+V)*N.X+X*U;
            for(int I=0;I<B;I++)
                *Write++=uint8(FMath::RoundToInt(127.5f+Dist[Row+I]*(127.5f*.57735f/Band)));
        }
    }
    // UE reads the finest dimensions for validity and object culling.
    for(int I=0;I<DistanceField::NumMips-1;I++) Volume.Mips[I]=Mip;
}
}

void FSdfLumen::BuildTree(FStaticMeshLODResources& LOD,TConstArrayView<uint32> Indices,const FBox& Bounds)
{
    // UE's static mesh proxy reads both representations from LOD0. The
    // resource destructor owns them, including when a mined mesh retires.
    const FBox3f Box=FBox3f(Bounds).ExpandBy(6.f);
    auto Volume=MakeUnique<FDistanceFieldVolumeData>();
    Volume->AssetName=TEXT("SdfTree");
    // Leaf clusters are open sheets. A solid sign scan would extend their
    // interiors down to the bottom of the tree bounds.
    Volume->bMostlyTwoSided=true;
    BuildVolume(*Volume,Box,FMath::Max(14.f,Box.GetSize().GetMax()/68.f),Indices,
        [&](uint32 I){return LOD.VertexBuffers.PositionVertexBuffer.VertexPosition(I);});
    auto Cards=MakeUnique<FCardRepresentationData>();
    auto& Data=Cards->MeshCardsBuildData;
    Data.Bounds=FBox(Box);
    Data.bMostlyTwoSided=true;
    MeshCardRepresentation::SetCardsFromBounds(Data,ELumenCardDilationMode::DilateOneTexel);
    LOD.DistanceFieldData=Volume.Release();
    LOD.CardRepresentationData=Cards.Release();
}

FSdfLumen::FSdfLumen(const FSdfRenderData& Mesh)
{
    // The collision triangles are the final ordered terrain, without foliage.
    FBox3f Bounds(ForceInit);
    for (const auto& P:Mesh.Points) Bounds+=P;
    Bounds=Bounds.ExpandBy(3.f);
    Cards.MeshCardsBuildData.Bounds=FBox(Bounds);
    MeshCardRepresentation::SetCardsFromBounds(Cards.MeshCardsBuildData,ELumenCardDilationMode::DilateOneTexel);
    if(Mesh.Adaptive)
    {
        // Outer faces alone miss workshop walls behind the lip of a hill.
        // Cluster each facing into four depth slices with tight capture bounds.
        // Six outer and at most 24 interior cards fit UE's 32-bit lookup mask.
        FBox3f Clusters[6][4];
        for(auto& Direction:Clusters) for(auto& Box:Direction) Box.Init();
        for(int F=0;F<Mesh.Faces.Num();F+=3)
        {
            const auto A=Mesh.Points[Mesh.Faces[F]],B=Mesh.Points[Mesh.Faces[F+1]],C=Mesh.Points[Mesh.Faces[F+2]];
            const auto Normal=(C-A)^(B-A);
            const auto Abs=Normal.GetAbs();
            int Axis=Abs.X>Abs.Y?0:1;
            if(Abs.Z>Abs[Axis]) Axis=2;
            const float Depth=((A[Axis]+B[Axis]+C[Axis])/3.f-Bounds.Min[Axis])/Bounds.GetSize()[Axis];
            auto& Box=Clusters[2*Axis+int(Normal[Axis]>0)][FMath::Clamp(int(Depth*4),0,3)];
            Box+=A; Box+=B; Box+=C;
        }
        for(int Dir=0;Dir<6;Dir++) for(const auto& Box:Clusters[Dir])
        {
            if(!Box.IsValid || Box.GetSize().GetMax()<40) continue;
            FMeshCardsBuildData Slice;
            Slice.Bounds=FBox(Box.ExpandBy(8.f));
            MeshCardRepresentation::SetCardsFromBounds(Slice,ELumenCardDilationMode::DilateOneTexel);
            Cards.MeshCardsBuildData.CardBuildData.Add(Slice.CardBuildData[Dir]);
        }
    }
    Volume.AssetName=TEXT("SdfTerrain");
    // Put a sampling column exactly on both edges of a full 16 m
    // partition. Keep the padded card bounds and vertical extent.
    for(int K=0;K<2;++K)
        if(FMath::IsNearlyEqual(Bounds.GetSize()[K],1606.f,.05f))
        {
            Bounds.Min[K]+=3.f;
            Bounds.Max[K]-=3.f;
        }
    BuildVolume(Volume,Bounds,Mesh.Adaptive?20.f:40.f,Mesh.Faces,
        [&](int32 I){return Mesh.Points[I];});
}
