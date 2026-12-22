#pragma once
#include "CoreMinimal.h"
class FJsonValue;
struct FEdGraphPinType;
namespace BlueprintScript::Values
{
    using Json = TSharedPtr<FJsonValue>;
    BLUEPRINTSCRIPTEDITOR_API bool Pin(FString Type,FEdGraphPinType& Out);
    BLUEPRINTSCRIPTEDITOR_API FString TypeOf(const FProperty* P);
    BLUEPRINTSCRIPTEDITOR_API const UEnum* DefaultEnum(const FProperty* P);
    BLUEPRINTSCRIPTEDITOR_API bool IsEditableDefaultStruct(const UScriptStruct& Struct);
    BLUEPRINTSCRIPTEDITOR_API bool ParseEnum(const UEnum& Enum, const FString& Name, int64& Value);
    BLUEPRINTSCRIPTEDITOR_API FString Literal(const Json& V);
    BLUEPRINTSCRIPTEDITOR_API Json Encode(FProperty* P,const void* Data,const void* Base=nullptr);
    struct BLUEPRINTSCRIPTEDITOR_API FPending
    {
        FProperty* P;
        void* Data;
        explicit FPending(FProperty* In);
        FPending(const FPending&) = delete;
        ~FPending();
        bool Parse(const Json& Input,const void* Base=nullptr);
        void Apply(void* Owner) const;
    };
}
