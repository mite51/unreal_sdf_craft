using UnrealBuildTool;

public class SdfCraft : ModuleRules
{
    public SdfCraft(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "SdfTerrain", "InputCore", "SlateCore" });
    }
}
