using UnrealBuildTool;

public class AllThings : ModuleRules
{
    public AllThings(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
        PrivateDependencyModuleNames.Add("BlueprintScriptRuntime");
        if (Target.Configuration == UnrealTargetConfiguration.Development)
        {
            RuntimeDependencies.Add("$(ProjectDir)/Tests/BlueprintScript/P1/ActorProbe.js", StagedFileType.UFS);
        }
    }
}
