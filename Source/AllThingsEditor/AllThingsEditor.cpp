#include "Modules/ModuleManager.h"

class FAllThingsEditorModule final : public FDefaultModuleImpl
{
public:
    virtual void StartupModule() override
    {
        UE_LOG(LogTemp, Display, TEXT("AllThingsEditor module started"));
    }
};

IMPLEMENT_MODULE(FAllThingsEditorModule, AllThingsEditor)
