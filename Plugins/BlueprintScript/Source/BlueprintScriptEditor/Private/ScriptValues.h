#pragma once
#include "CoreMinimal.h"
class FJsonValue;
struct FEdGraphPinType;
namespace BlueprintScript::Values
{
    using Json = TSharedPtr<FJsonValue>;
    bool Pin(FString Type,FEdGraphPinType& Out);
    FString TypeOf(const FProperty* P);
    const UEnum* DefaultEnum(const FProperty* P);
    bool IsEditableDefaultStruct(const UScriptStruct& Struct);
    bool ParseEnum(const UEnum& Enum, const FString& Name, int64& Value);
    FString Literal(const Json& V);
    Json Encode(FProperty* P,const void* Data,const void* Base=nullptr);
    struct FPending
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
