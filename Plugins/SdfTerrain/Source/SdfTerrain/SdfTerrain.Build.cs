using UnrealBuildTool;

public class SdfTerrain : ModuleRules
{
    public SdfTerrain(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "Projects", "RHI", "RenderCore", "PhysicsCore", "Chaos", "ChaosCore", "InputCore", "Niagara", "ProceduralMeshComponent" });
        PrivateDependencyModuleNames.Add("D3D12RHI");
        AddEngineThirdPartyPrivateStaticDependencies(target, "DX12");
        if (target.bBuildEditor) PrivateDependencyModuleNames.Add("MeshUtilities");
        RuntimeDependencies.Add("$(PluginDir)/Binaries/Win64/SdfCuda.dll");
    }
}
