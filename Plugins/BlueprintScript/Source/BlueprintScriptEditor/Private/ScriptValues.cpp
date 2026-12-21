#include "ScriptValues.h"
#include "Misc/PackageName.h"
#include "Misc/OutputDeviceNull.h"
#include "Engine/UserDefinedEnum.h"
#include "StructUtils/UserDefinedStruct.h"
#include "EdGraphSchema_K2.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/ReplicatedState.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

namespace BlueprintScript::Values
{
    static FString AssetType(const TCHAR* Kind, const UObject& Type)
    {
        return FString::Printf(TEXT("BS.%s<\"%s\">"), Kind, *Type.GetPathName());
    }

    static FString TypePath(const FString& Type, const TCHAR* Kind)
    {
        const FString Prefix = FString::Printf(TEXT("BS.%s<\""), Kind);
        return Type.StartsWith(Prefix, ESearchCase::CaseSensitive) && Type.EndsWith(TEXT("\">")) ?
            Type.Mid(Prefix.Len(), Type.Len()-Prefix.Len()-2) : FString();
    }

    bool Pin(FString Type,FEdGraphPinType& Out)
    {
        using K = UEdGraphSchema_K2;
        if (Type.RemoveFromEnd(TEXT("[]"))) Out.ContainerType=EPinContainerType::Array;
        else if (Type.RemoveFromStart(TEXT("BS.Set<")) && Type.RemoveFromEnd(TEXT(">"))) Out.ContainerType=EPinContainerType::Set;
        else if (Type.RemoveFromStart(TEXT("BS.Map<")) && Type.RemoveFromEnd(TEXT(">")))
        {
            FString KeyType;
            if (int32 Comma; Type.FindLastChar(',',Comma))
            {
                KeyType = Type.Mid(Comma+1).TrimStartAndEnd();
                Type.LeftInline(Comma);
                Type.TrimEndInline();
            }
            FEdGraphPinType Inner;
            if (!Pin(Type,Inner) || Inner.IsContainer()) return false;
            Out.ContainerType=EPinContainerType::Map;
            if (KeyType.IsEmpty() || KeyType == TEXT("string")) Out.PinCategory=K::PC_String;
            else if (KeyType == TEXT("BS.Name")) Out.PinCategory=K::PC_Name;
            else if (KeyType == TEXT("BS.int32")) Out.PinCategory=K::PC_Int;
            else return false;
            Out.PinValueType.TerminalCategory=Inner.PinCategory;
            Out.PinValueType.TerminalSubCategory=Inner.PinSubCategory;
            Out.PinValueType.TerminalSubCategoryObject=Inner.PinSubCategoryObject;
            return true;
        }
        if (Type==TEXT("string")) Out.PinCategory=K::PC_String;
        else if (Type==TEXT("BS.Name")) Out.PinCategory=K::PC_Name;
        else if (Type==TEXT("BS.SoftObject")) { Out.PinCategory=K::PC_SoftObject; Out.PinSubCategoryObject=UObject::StaticClass(); }
        else if (const FString Path = TypePath(Type,TEXT("Enum")); !Path.IsEmpty())
        {
            Out.PinCategory=K::PC_Byte;
            Out.PinSubCategoryObject=LoadObject<UEnum>(nullptr,*Path, nullptr, LOAD_NoWarn);
            if (!Out.PinSubCategoryObject.IsValid()) return false;
        }
        else if (const FString StructPath = TypePath(Type,TEXT("Struct")); !StructPath.IsEmpty())
        {
            Out.PinCategory=K::PC_Struct;
            Out.PinSubCategoryObject=LoadObject<UScriptStruct>(nullptr,*StructPath, nullptr, LOAD_NoWarn);
            if (!Out.PinSubCategoryObject.IsValid()) return false;
        }
        else if (const FString ObjectPath = TypePath(Type,TEXT("Object")); !ObjectPath.IsEmpty())
        {
            Out.PinCategory=K::PC_Object;
            Out.PinSubCategoryObject=LoadObject<UClass>(nullptr,*ObjectPath, nullptr, LOAD_NoWarn);
            if (!Out.PinSubCategoryObject.IsValid()) return false;
        }
        else if (const FString ClassPath = TypePath(Type,TEXT("Class")); !ClassPath.IsEmpty())
        {
            Out.PinCategory=K::PC_Class;
            Out.PinSubCategoryObject=LoadObject<UClass>(nullptr,*ClassPath, nullptr, LOAD_NoWarn);
            if (!Out.PinSubCategoryObject.IsValid()) return false;
        }
        else if (Type==TEXT("BS.int32")) Out.PinCategory=K::PC_Int;
        else if (Type==TEXT("boolean")) Out.PinCategory=K::PC_Boolean;
        else if (Type==TEXT("BS.float") || Type==TEXT("number"))
        {
            Out.PinCategory=K::PC_Real;
            Out.PinSubCategory=Type==TEXT("number") ? K::PC_Double : K::PC_Float;
        }
        else
        {
            Out.PinCategory=K::PC_Struct;
            if (Type==TEXT("BS.Vector")) Out.PinSubCategoryObject=TBaseStructure<FVector>::Get();
            else if (Type==TEXT("BS.Rotator")) Out.PinSubCategoryObject=TBaseStructure<FRotator>::Get();
            else if (Type==TEXT("BS.LinearColor")) Out.PinSubCategoryObject=TBaseStructure<FLinearColor>::Get();
            else return false;
        }
        return true;
    }

    static FString Element(const FProperty* P)
    {
        if (const auto* Enum = DefaultEnum(P)) return AssetType(TEXT("Enum"),*Enum);
        if (const auto* Class = CastField<FClassProperty>(P)) return AssetType(TEXT("Class"),*Class->MetaClass);
        if (const auto* Object = CastField<FObjectProperty>(P)) return AssetType(TEXT("Object"),*Object->PropertyClass);
        if (P->IsA<FStrProperty>()) return TEXT("string");
        if (P->IsA<FNameProperty>()) return TEXT("BS.Name");
        if (P->IsA<FIntProperty>()) return TEXT("BS.int32");
        if (P->IsA<FFloatProperty>()) return TEXT("BS.float");
        if (P->IsA<FDoubleProperty>()) return TEXT("number");
        if (P->IsA<FBoolProperty>()) return TEXT("boolean");
        if (auto* S=CastField<FSoftObjectProperty>(P))
            if (S->PropertyClass==UObject::StaticClass()) return TEXT("BS.SoftObject");
        if (auto* S=CastField<FStructProperty>(P))
        {
            if (S->Struct==TBaseStructure<FVector>::Get()) return TEXT("BS.Vector");
            if (S->Struct==TBaseStructure<FRotator>::Get()) return TEXT("BS.Rotator");
            if (S->Struct==TBaseStructure<FLinearColor>::Get()) return TEXT("BS.LinearColor");
            return AssetType(TEXT("Struct"),*S->Struct);
        }
        return {};
    }

    FString TypeOf(const FProperty* P)
    {
        if (!P || P->ArrayDim!=1) return {};
        if (auto* A=CastField<FArrayProperty>(P))
        {
            FString T=Element(A->Inner);
            if (!T.IsEmpty()) return T+TEXT("[]");
        }
        if (auto* S=CastField<FSetProperty>(P))
        {
            FString T=Element(S->ElementProp);
            if (T==TEXT("string") || T==TEXT("BS.Name") || T==TEXT("BS.int32")) return TEXT("BS.Set<")+T+TEXT(">");
        }
        if (auto* M=CastField<FMapProperty>(P))
        {
            FString T=Element(M->ValueProp);
            if (!T.IsEmpty())
            {
                if (M->KeyProp->IsA<FStrProperty>()) return TEXT("BS.Map<")+T+TEXT(">");
                if (M->KeyProp->IsA<FNameProperty>()) return TEXT("BS.Map<")+T+TEXT(", BS.Name>");
                if (M->KeyProp->IsA<FIntProperty>()) return TEXT("BS.Map<")+T+TEXT(", BS.int32>");
            }
        }
        return Element(P);
    }

    FString Literal(const Json& V)
    {
        FString Text;
        FJsonSerializer::Serialize(V,TEXT(""),TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
        return Text;
    }

    const UEnum* DefaultEnum(const FProperty* P)
    {
        if (auto* Byte = CastField<FByteProperty>(P)) return Byte->Enum;
        if (auto* Enum = CastField<FEnumProperty>(P)) return Enum->GetEnum();
        return nullptr;
    }

    bool IsEditableDefaultStruct(const UScriptStruct& Struct)
    {
        return Struct.IsChildOf(FTickFunction::StaticStruct()) || &Struct == FRepMovement::StaticStruct();
    }

    bool ParseEnum(const UEnum& Enum, const FString& Name, int64& Value)
    {
        int32 Index = Enum.GetIndexByNameString(Name, EGetByNameFlags::CaseSensitive);
        if (Enum.IsA<UUserDefinedEnum>() && Index == INDEX_NONE)
        {
            for (int32 Candidate = 0; Candidate < Enum.NumEnums()-1; ++Candidate)
                if (Enum.GetDisplayNameTextByIndex(Candidate).ToString().Equals(Name,ESearchCase::CaseSensitive))
                {
                    if (Index != INDEX_NONE) return false;
                    Index = Candidate;
                }
        }
        if (Index == INDEX_NONE || Enum.HasMetaData(TEXT("Hidden"),Index) || Name.EndsWith(TEXT("_MAX"))) return false;
        Value = Enum.GetValueByIndex(Index);
        return true;
    }

    Json Encode(FProperty* P,const void* Data,const void* Base)
    {
        if (auto* Object = CastField<FObjectProperty>(P))
        {
            if (auto* Asset = Object->GetObjectPropertyValue(Data)) return MakeShared<FJsonValueString>(Asset->GetPathName());
            return MakeShared<FJsonValueNull>();
        }
        if (const auto* Enum = DefaultEnum(P))
        {
            const auto* Numeric = P->IsA<FByteProperty>() ? CastFieldChecked<FByteProperty>(P) :
                CastFieldChecked<FEnumProperty>(P)->GetUnderlyingProperty();
            const int64 Value = Numeric->GetSignedIntPropertyValue(Data);
            return MakeShared<FJsonValueString>(Enum->IsA<UUserDefinedEnum>() ?
                Enum->GetDisplayNameTextByValue(Value).ToString() : Enum->GetNameStringByValue(Value));
        }
        if (auto* A=CastField<FArrayProperty>(P))
        {
            FScriptArrayHelper H(A,Data);
            TArray<Json> Items;
            for (int32 I=0; I<H.Num(); ++I) Items.Add(Encode(A->Inner,H.GetRawPtr(I)));
            return MakeShared<FJsonValueArray>(Items);
        }
        if (auto* S=CastField<FSetProperty>(P))
        {
            FScriptSetHelper H(S,Data);
            TArray<Json> Items;
            for (int32 I=0; I<H.GetMaxIndex(); ++I) if (H.IsValidIndex(I)) Items.Add(Encode(S->ElementProp,H.GetElementPtr(I)));
            Items.Sort([](const Json& A,const Json& B){return Literal(A)<Literal(B);});
            return MakeShared<FJsonValueArray>(Items);
        }
        if (auto* M=CastField<FMapProperty>(P))
        {
            FScriptMapHelper H(M,Data);
            auto Obj=MakeShared<FJsonObject>();
            for (int32 I=0; I<H.GetMaxIndex(); ++I) if (H.IsValidIndex(I))
            {
                auto Key = Encode(M->KeyProp,H.GetKeyPtr(I));
                const FString Name = Key->Type == EJson::String ? Key->AsString() : LexToString(int32(Key->AsNumber()));
                Obj->SetField(Name,Encode(M->ValueProp,H.GetValuePtr(I)));
            }
            Obj->Values.KeySort([](const auto& A,const auto& B){return FCString::Strcmp(*A,*B)<0;});
            return MakeShared<FJsonValueObject>(Obj);
        }
        if (auto* S=CastField<FStructProperty>(P))
        {
            if (S->Struct->IsA<UUserDefinedStruct>())
            {
                auto Fields = MakeShared<FJsonObject>();
                for (TFieldIterator<FProperty> It(S->Struct); It; ++It)
                {
                    const void* FieldData = It->ContainerPtrToValuePtr<void>(Data);
                    if (Base && It->Identical(FieldData,It->ContainerPtrToValuePtr<void>(Base))) continue;
                    const FString AuthoredName = S->Struct->GetAuthoredNameForField(*It);
                    if (!TypeOf(*It).IsEmpty()) Fields->SetField(AuthoredName,Encode(*It,FieldData));
                    else
                    {
                        FString Text;
                        It->ExportTextItem_Direct(Text,FieldData,nullptr,nullptr,PPF_None);
                        Fields->SetStringField(AuthoredName,Text);
                    }
                }
                return MakeShared<FJsonValueObject>(Fields);
            }
            if (S->Struct!=TBaseStructure<FVector>::Get() && S->Struct!=TBaseStructure<FRotator>::Get() &&
                S->Struct!=TBaseStructure<FLinearColor>::Get())
            {
                FString Text;
                S->ExportTextItem_Direct(Text,Data,nullptr,nullptr,PPF_None);
                return MakeShared<FJsonValueString>(Text);
            }
            auto Obj=MakeShared<FJsonObject>();
            for (TFieldIterator<FProperty> It(S->Struct); It; ++It)
            {
                const void* V=It->ContainerPtrToValuePtr<void>(Data);
                if (!It->Identical(V,Base?It->ContainerPtrToValuePtr<void>(Base):nullptr)) Obj->SetField(It->GetName(),Encode(*It,V));
            }
            return MakeShared<FJsonValueObject>(Obj);
        }
        if (auto* S=CastField<FSoftObjectProperty>(P))
        {
            auto Path=S->GetPropertyValue(Data).ToSoftObjectPath();
            if (Path.IsNull()) return MakeShared<FJsonValueNull>();
            return MakeShared<FJsonValueString>(Path.ToString());
        }
        if (auto* N=CastField<FNameProperty>(P))
        {
            FName Name=N->GetPropertyValue(Data);
            return MakeShared<FJsonValueString>(Name.IsNone()?FString():Name.ToString());
        }
        if (auto* S=CastField<FStrProperty>(P)) return MakeShared<FJsonValueString>(S->GetPropertyValue(Data));
        if (auto* B=CastField<FBoolProperty>(P)) return MakeShared<FJsonValueBoolean>(B->GetPropertyValue(Data));
        auto* N=CastFieldChecked<FNumericProperty>(P);
        return MakeShared<FJsonValueNumber>(N->IsInteger()?double(N->GetSignedIntPropertyValue(Data)):N->GetFloatingPointPropertyValue(Data));
    }

    static bool Decode(FProperty* P,void* Data,const Json& V)
    {
        if (!V) return false;
        if (auto* Object = CastField<FObjectProperty>(P))
        {
            if (V->IsNull())
            {
                Object->SetObjectPropertyValue(Data,nullptr);
                return true;
            }
            if (V->Type != EJson::String || !FPackageName::IsValidObjectPath(V->AsString())) return false;
            auto* Asset = LoadObject<UObject>(nullptr,*V->AsString(),nullptr,LOAD_NoWarn);
            if (!Asset || !Asset->IsA(Object->PropertyClass)) return false;
            if (auto* Class = CastField<FClassProperty>(P))
            {
                auto* Value = Cast<UClass>(Asset);
                if (!Value || !Value->IsChildOf(Class->MetaClass) ||
                    (Value->HasAnyFlags(RF_Transient) && !Value->HasAnyClassFlags(CLASS_Native))) return false;
            }
            else if (!Asset->IsAsset() || Asset->HasAnyFlags(RF_Transient)) return false;
            Object->SetObjectPropertyValue(Data,Asset);
            return true;
        }
        if (const auto* Enum = DefaultEnum(P))
        {
            int64 Value = 0;
            if (V->Type != EJson::String || !ParseEnum(*Enum,V->AsString(),Value)) return false;
            auto* Numeric = P->IsA<FByteProperty>() ? CastFieldChecked<FByteProperty>(P) :
                CastFieldChecked<FEnumProperty>(P)->GetUnderlyingProperty();
            Numeric->SetIntPropertyValue(Data,Value);
            return true;
        }
        if (auto* A=CastField<FArrayProperty>(P))
        {
            if (V->Type!=EJson::Array) return false;
            FScriptArrayHelper H(A,Data);
            for (auto& Item : V->AsArray()) if (!Decode(A->Inner,H.GetRawPtr(H.AddValue()),Item)) return false;
            return true;
        }
        if (auto* S=CastField<FSetProperty>(P))
        {
            if (V->Type!=EJson::Array) return false;
            FScriptSetHelper H(S,Data);
            for (auto& Item : V->AsArray())
            {
                FPending Temp(S->ElementProp);
                if (!Temp.Parse(Item) || H.FindElementIndex(Temp.Data)!=INDEX_NONE) return false;
                H.AddElement(Temp.Data);
            }
            return true;
        }
        if (auto* M=CastField<FMapProperty>(P))
        {
            if (V->Type!=EJson::Object) return false;
            FScriptMapHelper H(M,Data);
            for (auto& Pair : V->AsObject()->Values)
            {
                FPending Temp(M->ValueProp);
                if (!Temp.Parse(Pair.Value)) return false;
                const FString Key(*Pair.Key);
                FPending DecodedKey(M->KeyProp);
                Json InputKey = MakeShared<FJsonValueString>(Key);
                if (M->KeyProp->IsA<FIntProperty>())
                {
                    int32 Number = 0;
                    if (!LexTryParseString(Number,*Key) || LexToString(Number) != Key) return false;
                    InputKey = MakeShared<FJsonValueNumber>(Number);
                }
                if (!DecodedKey.Parse(InputKey) || H.FindValueFromHash(DecodedKey.Data)) return false;
                H.AddPair(DecodedKey.Data,Temp.Data);
            }
            return true;
        }
        if (auto* S=CastField<FStructProperty>(P))
        {
            if (S->Struct->IsA<UUserDefinedStruct>() && V->Type == EJson::Object)
            {
                for (const auto& Entry : V->AsObject()->Values)
                {
                    FProperty* Field = nullptr;
                    for (TFieldIterator<FProperty> It(S->Struct); It; ++It)
                        if (S->Struct->GetAuthoredNameForField(*It).Equals(*Entry.Key,ESearchCase::CaseSensitive))
                        {
                            if (Field) return false;
                            Field = *It;
                        }
                    if (!Field) return false;
                    void* Destination = Field->ContainerPtrToValuePtr<void>(Data);
                    if (!TypeOf(Field).IsEmpty())
                    {
                        if (!Decode(Field,Destination,Entry.Value)) return false;
                    }
                    else
                    {
                        if (Entry.Value->Type != EJson::String) return false;
                        FOutputDeviceNull Errors;
                        const TCHAR* End = Field->ImportText_Direct(*Entry.Value->AsString(),Destination,nullptr,PPF_None,&Errors);
                        if (!End || *End) return false;
                    }
                }
                return true;
            }
            if (S->Struct!=TBaseStructure<FVector>::Get() && S->Struct!=TBaseStructure<FRotator>::Get() &&
                S->Struct!=TBaseStructure<FLinearColor>::Get())
            {
                if (V->Type != EJson::String || V->AsString().Contains(TEXT("\r")) ||
                    V->AsString().Contains(TEXT("\n"))) return false;
                FOutputDeviceNull Errors;
                const TCHAR* End = S->ImportText_Direct(*V->AsString(),Data,nullptr,PPF_None,&Errors);
                return End && *End == 0;
            }
            if (V->Type!=EJson::Object) return false;
            for (auto& Pair : V->AsObject()->Values)
            {
                auto* Field=S->Struct->FindPropertyByName(FName(*Pair.Key));
                if (!Field || !Field->GetName().Equals(*Pair.Key,ESearchCase::CaseSensitive) ||
                    !Decode(Field,Field->ContainerPtrToValuePtr<void>(Data),Pair.Value)) return false;
            }
            return true;
        }
        if (auto* S=CastField<FSoftObjectProperty>(P))
        {
            if (V->IsNull()) return true;
            if (V->Type!=EJson::String || !FPackageName::IsValidObjectPath(V->AsString())) return false;
            S->SetPropertyValue(Data,FSoftObjectPtr(FSoftObjectPath(V->AsString())));
            return true;
        }
        if (auto* N=CastField<FNameProperty>(P))
        {
            if (V->Type!=EJson::String || V->AsString().Len()>=NAME_SIZE) return false;
            N->SetPropertyValue(Data,FName(*V->AsString()));
            return true;
        }
        if (auto* S=CastField<FStrProperty>(P))
        {
            if (V->Type!=EJson::String) return false;
            S->SetPropertyValue(Data,V->AsString());
            return true;
        }
        if (auto* B=CastField<FBoolProperty>(P))
        {
            if (V->Type!=EJson::Boolean) return false;
            B->SetPropertyValue(Data,V->AsBool());
            return true;
        }
        auto* N=CastField<FNumericProperty>(P);
        if (!N || V->Type!=EJson::Number || !FMath::IsFinite(V->AsNumber())) return false;
        double Number=V->AsNumber();
        if (N->IsInteger())
        {
            if (Number<MIN_int32 || Number>MAX_int32 || int32(Number)!=Number) return false;
            N->SetIntPropertyValue(Data,int64(Number));
        }
        else
        {
            if (P->IsA<FFloatProperty>() && FMath::Abs(Number)>MAX_flt) return false;
            N->SetFloatingPointPropertyValue(Data,Number);
        }
        return true;
    }

    FPending::FPending(FProperty* In):P(In),Data(P->AllocateAndInitializeValue()) {}
    FPending::~FPending() { P->DestroyAndFreeValue(Data); }
    bool FPending::Parse(const Json& Input,const void* Base)
    {
        if (Base && (!Input || P->IsA<FStructProperty>())) P->CopyCompleteValue(Data,Base);
        return !Input || (Input->IsNull() && (P->IsA<FStructProperty>() || DefaultEnum(P))) || Decode(P,Data,Input);
    }
    void FPending::Apply(void* Owner) const
    {
        P->CopyCompleteValue(P->ContainerPtrToValuePtr<void>(Owner),Data);
    }
}
