using UnrealBuildTool;

public class SdfCraftTarget : TargetRules
{
    public SdfCraftTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("SdfCraft");
    }
}
