using UnrealBuildTool;

public class AllThingsEditor : ModuleRules
{
    public AllThingsEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "UnrealEd", "AllThings" });
    }
}
