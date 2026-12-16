using UnrealBuildTool;

public class ScriptBlueprintEditor : ModuleRules
{
    public ScriptBlueprintEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "Slate", "SlateCore",
            "UnrealEd", "Kismet", "BlueprintGraph", "ScriptBlueprintRuntime",
            "AssetRegistry", "DeveloperSettings", "InputCore", "Json", "UMG", "RenderCore"
        });
    }
}
