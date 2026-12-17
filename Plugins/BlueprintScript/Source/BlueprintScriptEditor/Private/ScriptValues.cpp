#include "ScriptValues.h"
#include "Misc/PackageName.h"
#include "EdGraphSchema_K2.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

namespace BlueprintScript::Values
{
    bool Pin(FString Type,FEdGraphPinType& Out)
    {
        using K = UEdGraphSchema_K2;
        if (Type.RemoveFromEnd(TEXT("[]"))) Out.ContainerType=EPinContainerType::Array;
        else if (Type.RemoveFromStart(TEXT("BS.Set<")) && Type.RemoveFromEnd(TEXT(">"))) Out.ContainerType=EPinContainerType::Set;
        else if (Type.RemoveFromStart(TEXT("BS.Map<")) && Type.RemoveFromEnd(TEXT(">")))
        {
            FEdGraphPinType Inner;
            if (!Pin(Type,Inner) || Inner.IsContainer()) return false;
            Out.ContainerType=EPinContainerType::Map;
            Out.PinCategory=K::PC_String;
            Out.PinValueType.TerminalCategory=Inner.PinCategory;
            Out.PinValueType.TerminalSubCategory=Inner.PinSubCategory;
            Out.PinValueType.TerminalSubCategoryObject=Inner.PinSubCategoryObject;
            return true;
        }
        if (Type==TEXT("string")) Out.PinCategory=K::PC_String;
        else if (Type==TEXT("BS.Name")) Out.PinCategory=K::PC_Name;
        else if (Type==TEXT("BS.SoftObject")) { Out.PinCategory=K::PC_SoftObject; Out.PinSubCategoryObject=UObject::StaticClass(); }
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
            if (M->KeyProp->IsA<FStrProperty>() && !T.IsEmpty()) return TEXT("BS.Map<")+T+TEXT(">");
        }
        return Element(P);
    }

    FString Literal(const Json& V)
    {
        FString Text;
        FJsonSerializer::Serialize(V,TEXT(""),TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
        return Text;
    }

    Json Encode(FProperty* P,const void* Data,const void* Base)
    {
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
                Obj->SetField(*reinterpret_cast<const FString*>(H.GetKeyPtr(I)),Encode(M->ValueProp,H.GetValuePtr(I)));
            Obj->Values.KeySort([](const auto& A,const auto& B){return FCString::Strcmp(*A,*B)<0;});
            return MakeShared<FJsonValueObject>(Obj);
        }
        if (auto* S=CastField<FStructProperty>(P))
        {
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
                H.AddPair(&Key,Temp.Data);
            }
            return true;
        }
        if (auto* S=CastField<FStructProperty>(P))
        {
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
        return !Input || Decode(P,Data,Input);
    }
    void FPending::Apply(UObject* Owner) const
    {
        P->CopyCompleteValue(P->ContainerPtrToValuePtr<void>(Owner),Data);
    }
}
