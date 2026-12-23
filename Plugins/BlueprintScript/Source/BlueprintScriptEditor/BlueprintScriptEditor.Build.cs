using UnrealBuildTool;

public class BlueprintScriptEditor : ModuleRules
{
    public BlueprintScriptEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[]
        {
            "Core", "CoreUObject", "Engine", "Slate", "SlateCore",
            "UnrealEd", "Kismet", "KismetCompiler", "BlueprintGraph", "AnimGraph", "BlueprintScriptRuntime",
            "AssetRegistry", "DeveloperSettings", "InputCore", "Json", "JsonUtilities", "UMG", "RenderCore", "Projects"
        });
    }
}
