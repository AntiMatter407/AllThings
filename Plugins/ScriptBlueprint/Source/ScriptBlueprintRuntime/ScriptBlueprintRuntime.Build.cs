using UnrealBuildTool;

public class ScriptBlueprintRuntime : ModuleRules
{
    public ScriptBlueprintRuntime(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "Projects", "ScriptEnv", "PapiQuickjs" });
        if (Target.Configuration == UnrealTargetConfiguration.Development)
        {
            RuntimeDependencies.Add("$(PluginDir)/Tests/P1/ActorProbe.js", StagedFileType.UFS);
        }
    }
}
