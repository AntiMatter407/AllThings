using UnrealBuildTool;

public class BlueprintScriptRuntime : ModuleRules
{
    public BlueprintScriptRuntime(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.AddRange(new[] { "Projects", "Json", "ScriptEnv", "PapiQuickjs" });
        RuntimeDependencies.Add("$(PluginDir)/Content/Runtime/dispatch.js", StagedFileType.UFS);
    }
}
