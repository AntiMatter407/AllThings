#include "ScriptCollisionDefaults.h"
#include "Engine/CollisionProfile.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace BlueprintScript
{
    static bool IsPreset(FName Name)
    {
        return !Name.IsNone() && Name != UCollisionProfile::CustomCollisionProfileName;
    }

    static bool IsConfiguredChannel(int32 Channel)
    {
        return Channel >= 0 && Channel < ECC_OverlapAll_Deprecated &&
            !UCollisionProfile::Get()->ReturnChannelNameFromContainerIndex(Channel).IsNone();
    }

    static int32 ChannelIndex(const FString& Name)
    {
        const auto& Enum = *StaticEnum<ECollisionChannel>();
        const int32 Index = Enum.GetIndexByNameString(Name,EGetByNameFlags::CaseSensitive);
        const int64 Channel = Index == INDEX_NONE ? INDEX_NONE : Enum.GetValueByIndex(Index);
        return Channel >= 0 && Channel < ECC_OverlapAll_Deprecated && IsConfiguredChannel(int32(Channel)) ?
            int32(Channel) : INDEX_NONE;
    }

    FScriptCollisionDefaults::FScriptCollisionDefaults(const FBodyInstance& Body)
        : Profile(Body.GetCollisionProfileName()), Enabled(Body.GetCollisionEnabled(false)),
          ObjectType(Body.GetObjectType()), Responses(Body.GetResponseToChannels())
    {
    }

    bool FScriptCollisionDefaults::operator==(const FScriptCollisionDefaults& Other) const
    {
        if (Profile != Other.Profile) return false;
        if (IsPreset(Profile)) return true;
        if (Enabled != Other.Enabled || ObjectType != Other.ObjectType) return false;
        for (int32 Index = 0; Index < ECC_OverlapAll_Deprecated; ++Index)
        {
            const auto Channel = static_cast<ECollisionChannel>(Index);
            if (IsConfiguredChannel(Index) && Responses.GetResponse(Channel) != Other.Responses.GetResponse(Channel))
                return false;
        }
        return true;
    }

    Values::Json FScriptCollisionDefaults::Encode() const
    {
        auto Object = MakeShared<FJsonObject>();
        Object->SetStringField(TEXT("Profile"), Profile.IsNone() ? FString() : Profile.ToString());
        if (!IsPreset(Profile))
        {
            Object->SetStringField(TEXT("Enabled"), StaticEnum<ECollisionEnabled::Type>()->GetNameStringByValue(Enabled));
            Object->SetStringField(TEXT("ObjectType"), StaticEnum<ECollisionChannel>()->GetNameStringByValue(ObjectType));
            auto Channels = MakeShared<FJsonObject>();
            const auto& Defaults = FCollisionResponseContainer::GetDefaultResponseContainer();
            for (int32 Index = 0; Index < ECC_OverlapAll_Deprecated; ++Index)
            {
                if (!IsConfiguredChannel(Index)) continue;
                const auto Channel = static_cast<ECollisionChannel>(Index);
                const auto Response = Responses.GetResponse(Channel);
                if (Response != Defaults.GetResponse(Channel))
                    Channels->SetStringField(StaticEnum<ECollisionChannel>()->GetNameStringByValue(Channel),
                        StaticEnum<ECollisionResponse>()->GetNameStringByValue(Response));
            }
            if (Channels->Values.Num()) Object->SetObjectField(TEXT("Responses"), Channels);
        }
        return MakeShared<FJsonValueObject>(Object);
    }

    bool FScriptCollisionDefaults::Parse(const Values::Json& Input)
    {
        if (!Input) return true;
        if (Input->Type != EJson::Object) return false;
        const auto& Object = Input->AsObject();
        FString ProfileName;
        if (!Object->TryGetStringField(TEXT("Profile"), ProfileName) || ProfileName.Len() >= NAME_SIZE) return false;
        Profile = FName(*ProfileName);
        if (IsPreset(Profile))
        {
            FCollisionResponseTemplate Preset;
            return Object->Values.Num() == 1 && UCollisionProfile::Get()->GetProfileTemplate(Profile, Preset);
        }

        for (const auto& Field : Object->Values)
            if (Field.Key != TEXT("Profile") && Field.Key != TEXT("Enabled") &&
                Field.Key != TEXT("ObjectType") && Field.Key != TEXT("Responses")) return false;
        FString Name;
        int64 Number;
        if (!Object->TryGetStringField(TEXT("Enabled"), Name) ||
            !Values::ParseEnum(*StaticEnum<ECollisionEnabled::Type>(), Name, Number)) return false;
        Enabled = static_cast<ECollisionEnabled::Type>(Number);
        if (!Object->TryGetStringField(TEXT("ObjectType"), Name)) return false;
        const int32 Channel = ChannelIndex(Name);
        if (Channel == INDEX_NONE) return false;
        ObjectType = static_cast<ECollisionChannel>(Channel);
        if (UCollisionProfile::Get()->ConvertToObjectType(ObjectType) == ObjectTypeQuery_MAX) return false;
        Responses = FCollisionResponseContainer::GetDefaultResponseContainer();
        if (auto Channels = Object->TryGetField(TEXT("Responses")))
        {
            if (Channels->Type != EJson::Object) return false;
            for (const auto& Entry : Channels->AsObject()->Values)
            {
                const int32 ResponseChannel = ChannelIndex(FString(*Entry.Key));
                if (ResponseChannel == INDEX_NONE || Entry.Value->Type != EJson::String ||
                    !Values::ParseEnum(*StaticEnum<ECollisionResponse>(), Entry.Value->AsString(), Number)) return false;
                Responses.SetResponse(static_cast<ECollisionChannel>(ResponseChannel),static_cast<ECollisionResponse>(Number));
            }
        }
        return true;
    }

    void FScriptCollisionDefaults::Apply(FBodyInstance& Body) const
    {
        if (!IsPreset(Profile))
        {
            Body.SetCollisionEnabled(Enabled, false);
            Body.SetObjectType(ObjectType);
            Body.SetResponseToChannels(Responses);
        }
        Body.SetCollisionProfileName(Profile);
    }
}
