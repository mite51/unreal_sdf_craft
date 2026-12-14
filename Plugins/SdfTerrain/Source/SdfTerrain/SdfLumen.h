#pragma once

#include "CoreMinimal.h"
#include "DistanceFieldAtlas.h"
#include "MeshCardBuild.h"

struct FSdfRenderData;
struct FStaticMeshLODResources;
struct FSdfLumen
{
    FDistanceFieldVolumeData Volume;
    FCardRepresentationData Cards;
    static void BuildTree(FStaticMeshLODResources& LOD,TConstArrayView<uint32> Indices,const FBox& Bounds);
    explicit FSdfLumen(const FSdfRenderData& Mesh);
};
