#include "BuildGameFlowCommandlet.h"

#include "Components/StateTreeComponentSchema.h"
#include "AllThings/GameFlow/AllThingsGameFlowTask.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "StateTreeCompiler.h"
#include "StateTreeCompilerLog.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "UObject/SavePackage.h"

int32 UBuildGameFlowCommandlet::Main(const FString& Params)
{
    const FString PackageName = TEXT("/Game/GameFlow/ST_GameFlow");
    FString Filename;
    if (!FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, FPackageName::GetAssetPackageExtension()))
    {
        return 1;
    }
    if (FPaths::FileExists(Filename))
    {
        UE_LOG(LogTemp, Display, TEXT("Keeping existing game flow asset: %s"), *Filename);
        return 0;
    }

    UPackage* Package = CreatePackage(*PackageName);
    UStateTree* Tree = NewObject<UStateTree>(Package, TEXT("ST_GameFlow"), RF_Public | RF_Standalone);
    UStateTreeEditorData* Data = NewObject<UStateTreeEditorData>(Tree, NAME_None, RF_Transactional);
    Tree->EditorData = Data;
    Data->Schema = NewObject<UStateTreeComponentSchema>(Data, NAME_None, RF_Transactional);

    UStateTreeState& Root = Data->AddRootState();
    UStateTreeState& Construction = Root.AddChildState(TEXT("Construction"));
    UStateTreeState& Simulation = Root.AddChildState(TEXT("Simulation"));
    UStateTreeState& Settlement = Root.AddChildState(TEXT("Settlement"));
    Construction.AddTask<FAllThingsGameFlowTask>().GetInstanceData().Phase = EAllThingsPhase::Construction;
    Simulation.AddTask<FAllThingsGameFlowTask>().GetInstanceData().Phase = EAllThingsPhase::Simulation;
    Settlement.AddTask<FAllThingsGameFlowTask>().GetInstanceData().Phase = EAllThingsPhase::Settlement;

    Construction.AddTransition(EStateTreeTransitionTrigger::OnEvent, TAG_AllThings_StartSimulation,
        EStateTreeTransitionType::GotoState, &Simulation);
    Simulation.AddTransition(EStateTreeTransitionTrigger::OnEvent, TAG_AllThings_EndSimulation,
        EStateTreeTransitionType::GotoState, &Settlement);
    Settlement.AddTransition(EStateTreeTransitionTrigger::OnEvent, TAG_AllThings_Retry,
        EStateTreeTransitionType::GotoState, &Construction);

    FStateTreeCompilerLog Log;
    if (!FStateTreeCompiler(Log).Compile(Tree))
    {
        Log.DumpToLog(Tree, LogTemp);
        return 1;
    }

    FSavePackageArgs SaveArgs;
    SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
    return UPackage::SavePackage(Package, Tree, *Filename, SaveArgs) ? 0 : 1;
}
