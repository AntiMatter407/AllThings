using UnrealBuildTool;

public class AllThingsEditor : ModuleRules
{
    public AllThingsEditor(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "UnrealEd", "AllThings",
            "BlueprintScriptEditor", "BlueprintScriptRuntime", "Kismet", "KismetCompiler", "BlueprintGraph", "AnimGraph",
            "Slate", "SlateCore", "AssetRegistry", "DeveloperSettings", "EnhancedInput", "InputCore", "Json", "JsonUtilities",
            "UMG", "RenderCore", "Projects", "GameplayStateTreeModule", "PropertyBindingUtils", "StateTreeEditorModule", "StateTreeModule" });
    }
}
