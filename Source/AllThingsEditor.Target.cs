using UnrealBuildTool;

public class AllThingsEditorTarget : TargetRules
{
    public AllThingsEditorTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("AllThings");
        ExtraModuleNames.Add("AllThingsEditor");
    }
}
