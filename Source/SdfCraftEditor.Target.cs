using UnrealBuildTool;

public class SdfCraftEditorTarget : TargetRules
{
    public SdfCraftEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("SdfCraft");
    }
}
