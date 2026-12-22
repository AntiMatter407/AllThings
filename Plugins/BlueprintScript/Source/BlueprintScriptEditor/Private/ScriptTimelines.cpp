#include "ScriptTimelines.h"
#include "Curves/CurveFloat.h"
#include "Curves/CurveVector.h"
#include "Curves/CurveLinearColor.h"
#include "Engine/TimelineTemplate.h"
#include "JsonObjectConverter.h"

namespace BlueprintScript
{
    namespace
    {
        using FRows = TArray<TSharedPtr<FJsonValue>>;

        bool WriteTrack(const FTTTrackBase& Track, const UObject* Asset, TConstArrayView<FRichCurve> Curves,
            const TCHAR* Kind, FRows& Rows)
        {
            if (Track.GetTrackName().IsNone() || !Asset) return false;
            auto Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("kind"),Kind);
            Row->SetStringField(TEXT("name"),Track.GetTrackName().ToString());
            if (Track.bIsExternalCurve) Row->SetStringField(TEXT("asset"),Asset->GetPathName());
            else
            {
                FRows Data;
                for (const FRichCurve& Curve : Curves)
                {
                    const auto Description = FJsonObjectConverter::UStructToJsonObject(Curve,0,CPF_Transient | CPF_Deprecated);
                    if (!Description) return false;
                    Data.Add(MakeShared<FJsonValueObject>(Description));
                }
                Row->SetArrayField(TEXT("curves"),MoveTemp(Data));
            }
            Rows.Add(MakeShared<FJsonValueObject>(Row));
            return true;
        }

        template <typename CurveType, typename TrackType, typename Channels>
        bool ReadTrack(const FJsonObject& Row, UTimelineTemplate& Timeline, TArray<TrackType>& Tracks,
            TObjectPtr<CurveType> TrackType::* Field, Channels GetChannels)
        {
            const FName Name(*Row.GetStringField(TEXT("name")));
            if (Name.IsNone() || !Timeline.IsNewTrackNameValid(Name)) return false;
            FString Path;
            const FRows* Data = nullptr;
            const bool bExternal = Row.TryGetStringField(TEXT("asset"),Path);
            const bool bInline = Row.TryGetArrayField(TEXT("curves"),Data);
            if (bExternal == bInline || Row.Values.Num() != 3) return false;
            CurveType* Curve = bExternal ? LoadObject<CurveType>(nullptr,*Path) : NewObject<CurveType>(&Timeline,NAME_None,RF_Transactional);
            if (!Curve) return false;
            if (bInline)
            {
                TArrayView<FRichCurve> Curves = GetChannels(*Curve);
                if (Data->Num() != Curves.Num()) return false;
                for (int32 Index = 0; Index < Data->Num(); ++Index)
                {
                    const auto Value = (*Data)[Index];
                    if (Value->Type != EJson::Object || !FJsonObjectConverter::JsonObjectToUStruct(Value->AsObject().ToSharedRef(),
                        &Curves[Index],0,CPF_Transient | CPF_Deprecated,true)) return false;
                    float Previous = -MAX_flt;
                    for (const FRichCurveKey& Key : Curves[Index].GetConstRefOfKeys())
                    {
                        if (!FMath::IsFinite(Key.Time) || Key.Time <= Previous || !FMath::IsFinite(Key.Value)) return false;
                        Previous = Key.Time;
                    }
                    const auto Keys = Curves[Index].GetConstRefOfKeys();
                    Curves[Index].SetKeys(Keys);
                }
            }
            TrackType& Track = Tracks.AddDefaulted_GetRef();
            Track.SetTrackName(Name,&Timeline);
            Track.bIsExternalCurve = bExternal;
            Track.*Field = Curve;
            return true;
        }
    }

    TSharedPtr<FJsonObject> DescribeTimeline(const UTimelineTemplate& Timeline)
    {
        if (!Timeline.MetaDataArray.IsEmpty() || !FMath::IsFinite(Timeline.TimelineLength)) return nullptr;
        auto Result = MakeShared<FJsonObject>();
        Result->SetNumberField(TEXT("length"),Timeline.TimelineLength);
        Result->SetBoolField(TEXT("lastKey"),Timeline.LengthMode == TL_LastKeyFrame);
        Result->SetBoolField(TEXT("autoplay"),Timeline.bAutoPlay);
        Result->SetBoolField(TEXT("loop"),Timeline.bLoop);
        Result->SetBoolField(TEXT("replicated"),Timeline.bReplicated);
        Result->SetBoolField(TEXT("ignoreTimeDilation"),Timeline.bIgnoreTimeDilation);
        Result->SetStringField(TEXT("tickGroup"),StaticEnum<ETickingGroup>()->GetNameStringByValue(Timeline.TimelineTickGroup));
        FRows Tracks;
        for (const auto& Track : Timeline.EventTracks)
            if (!WriteTrack(Track,Track.CurveKeys,Track.CurveKeys ? TConstArrayView<FRichCurve>(&Track.CurveKeys->FloatCurve,1) : TConstArrayView<FRichCurve>(),TEXT("event"),Tracks)) return nullptr;
        for (const auto& Track : Timeline.FloatTracks)
            if (!WriteTrack(Track,Track.CurveFloat,Track.CurveFloat ? TConstArrayView<FRichCurve>(&Track.CurveFloat->FloatCurve,1) : TConstArrayView<FRichCurve>(),TEXT("float"),Tracks)) return nullptr;
        for (const auto& Track : Timeline.VectorTracks)
            if (!WriteTrack(Track,Track.CurveVector,Track.CurveVector ? TConstArrayView<FRichCurve>(Track.CurveVector->FloatCurves,3) : TConstArrayView<FRichCurve>(),TEXT("vector"),Tracks)) return nullptr;
        for (const auto& Track : Timeline.LinearColorTracks)
            if (!WriteTrack(Track,Track.CurveLinearColor,Track.CurveLinearColor ? TConstArrayView<FRichCurve>(Track.CurveLinearColor->FloatCurves,4) : TConstArrayView<FRichCurve>(),TEXT("color"),Tracks)) return nullptr;
        if (Timeline.GetNumDisplayTracks() == Tracks.Num())
        {
            const int32 Offsets[] = {0,Timeline.EventTracks.Num(),Timeline.EventTracks.Num()+Timeline.FloatTracks.Num(),
                Timeline.EventTracks.Num()+Timeline.FloatTracks.Num()+Timeline.VectorTracks.Num()};
            FRows Ordered;
            TSet<int32> Seen;
            for (int32 Index = 0; Index < Tracks.Num(); ++Index)
            {
                const auto Track = const_cast<UTimelineTemplate&>(Timeline).GetDisplayTrackId(Index);
                if (Track.TrackType < FTTTrackBase::TT_Event || Track.TrackType > FTTTrackBase::TT_LinearColorInterp) return nullptr;
                const int32 Order = Offsets[Track.TrackType] + Track.TrackIndex;
                if (!Tracks.IsValidIndex(Order) || Seen.Contains(Order)) return nullptr;
                Seen.Add(Order);
                Ordered.Add(Tracks[Order]);
            }
            Tracks = MoveTemp(Ordered);
        }
        else if (Timeline.GetNumDisplayTracks()) return nullptr;
        Result->SetArrayField(TEXT("tracks"),MoveTemp(Tracks));
        return Result;
    }

    bool ReadTimeline(const FJsonObject& Source, UTimelineTemplate& Timeline)
    {
        double Length;
        bool bLastKey, bAutoplay, bLoop, bReplicated, bIgnoreTime;
        FString TickName;
        const FRows* Tracks = nullptr;
        if (Source.Values.Num() != 8 || !Source.TryGetNumberField(TEXT("length"),Length) || Length < 0 || Length > MAX_flt ||
            !Source.TryGetBoolField(TEXT("lastKey"),bLastKey) || !Source.TryGetBoolField(TEXT("autoplay"),bAutoplay) ||
            !Source.TryGetBoolField(TEXT("loop"),bLoop) || !Source.TryGetBoolField(TEXT("replicated"),bReplicated) ||
            !Source.TryGetBoolField(TEXT("ignoreTimeDilation"),bIgnoreTime) || !Source.TryGetStringField(TEXT("tickGroup"),TickName) ||
            !Source.TryGetArrayField(TEXT("tracks"),Tracks)) return false;
        const int64 Tick = StaticEnum<ETickingGroup>()->GetValueByNameString(TickName);
        if (Tick < 0 || Tick >= TG_MAX) return false;
        Timeline.TimelineLength = static_cast<float>(Length);
        Timeline.LengthMode = bLastKey ? TL_LastKeyFrame : TL_TimelineLength;
        Timeline.bAutoPlay = bAutoplay;
        Timeline.bLoop = bLoop;
        Timeline.bReplicated = bReplicated;
        Timeline.bIgnoreTimeDilation = bIgnoreTime;
        Timeline.TimelineTickGroup = static_cast<ETickingGroup>(Tick);
        auto Float = [](UCurveFloat& Curve) { return MakeArrayView(&Curve.FloatCurve,1); };
        for (const auto& Value : *Tracks)
        {
            if (Value->Type != EJson::Object) return false;
            const auto& Track = *Value->AsObject();
            const FString Kind = Track.GetStringField(TEXT("kind"));
            if (Kind == TEXT("event"))
            {
                if (!ReadTrack(Track,Timeline,Timeline.EventTracks,&FTTEventTrack::CurveKeys,Float)) return false;
                Timeline.AddDisplayTrack(FTTTrackId(FTTTrackBase::TT_Event,Timeline.EventTracks.Num()-1));
            }
            else if (Kind == TEXT("float"))
            {
                if (!ReadTrack(Track,Timeline,Timeline.FloatTracks,&FTTFloatTrack::CurveFloat,Float)) return false;
                Timeline.AddDisplayTrack(FTTTrackId(FTTTrackBase::TT_FloatInterp,Timeline.FloatTracks.Num()-1));
            }
            else if (Kind == TEXT("vector"))
            {
                if (!ReadTrack(Track,Timeline,Timeline.VectorTracks,&FTTVectorTrack::CurveVector,
                    [](UCurveVector& Curve) { return MakeArrayView(Curve.FloatCurves); })) return false;
                Timeline.AddDisplayTrack(FTTTrackId(FTTTrackBase::TT_VectorInterp,Timeline.VectorTracks.Num()-1));
            }
            else if (Kind == TEXT("color"))
            {
                if (!ReadTrack(Track,Timeline,Timeline.LinearColorTracks,&FTTLinearColorTrack::CurveLinearColor,
                    [](UCurveLinearColor& Curve) { return MakeArrayView(Curve.FloatCurves); })) return false;
                Timeline.AddDisplayTrack(FTTTrackId(FTTTrackBase::TT_LinearColorInterp,Timeline.LinearColorTracks.Num()-1));
            }
            else return false;
        }
        return true;
    }

    void CopyTimelineSettings(UTimelineTemplate& To, const UTimelineTemplate& From)
    {
        To.TimelineLength = From.TimelineLength;
        To.LengthMode = From.LengthMode;
        To.bAutoPlay = From.bAutoPlay;
        To.bLoop = From.bLoop;
        To.bReplicated = From.bReplicated;
        To.bIgnoreTimeDilation = From.bIgnoreTimeDilation;
        To.TimelineTickGroup = From.TimelineTickGroup;
        To.EventTracks = From.EventTracks;
        To.FloatTracks = From.FloatTracks;
        To.VectorTracks = From.VectorTracks;
        To.LinearColorTracks = From.LinearColorTracks;
        while (To.GetNumDisplayTracks() > 0) To.RemoveDisplayTrack(To.GetNumDisplayTracks()-1);
        for (int32 Index = 0; Index < From.GetNumDisplayTracks(); ++Index)
            To.AddDisplayTrack(const_cast<UTimelineTemplate&>(From).GetDisplayTrackId(Index));
        auto Refresh = [&](auto& Tracks, auto Field)
        {
            for (auto& Track : Tracks)
            {
                Track.SetTrackName(Track.GetTrackName(),&To);
                auto& Curve = Track.*Field;
                if (Curve && !Track.bIsExternalCurve && Curve->GetOuter() != &To)
                    Curve = DuplicateObject(Curve.Get(),&To,MakeUniqueObjectName(&To,Curve->GetClass(),Curve->GetFName()));
            }
        };
        Refresh(To.EventTracks,&FTTEventTrack::CurveKeys);
        Refresh(To.FloatTracks,&FTTFloatTrack::CurveFloat);
        Refresh(To.VectorTracks,&FTTVectorTrack::CurveVector);
        Refresh(To.LinearColorTracks,&FTTLinearColorTrack::CurveLinearColor);
    }
}
