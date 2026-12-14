using UnrealBuildTool;

public class SdfTerrainEditor : ModuleRules
{
    public SdfTerrainEditor(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "SdfTerrain", "UnrealEd" });
    }
}
