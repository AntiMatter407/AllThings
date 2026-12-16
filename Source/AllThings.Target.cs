using UnrealBuildTool;

public class AllThingsTarget : TargetRules
{
    public AllThingsTarget(TargetInfo Target) : base(Target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.V8;
        IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_9;
        ExtraModuleNames.Add("AllThings");
    }
}
