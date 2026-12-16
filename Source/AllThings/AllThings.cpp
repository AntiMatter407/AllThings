#include "Modules/ModuleManager.h"

class FAllThingsModule final : public FDefaultGameModuleImpl
{
public:
    virtual void StartupModule() override
    {
        UE_LOG(LogTemp, Display, TEXT("AllThings module started"));
    }
};

IMPLEMENT_PRIMARY_GAME_MODULE(FAllThingsModule, AllThings, "AllThings");
