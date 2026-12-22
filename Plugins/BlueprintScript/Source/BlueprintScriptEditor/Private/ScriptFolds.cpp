#include "ScriptFolds.h"
#include "Algo/Count.h"

namespace BlueprintScript
{
    // Only the display buffer contains this suffix. Never serialize a projection.
    static const FString FoldSuffix = TEXT("  /*…*/");

    void FScriptFolds::Parse(const FString& Source)
    {
        Ends.Reset();
        TArray<int32> Stack;
        bool Comment = false;
        TCHAR Quote = 0;
        int32 Line = 0, LineStart = 0;
        TArray<int32> Regions;
        for (int32 I = 0; I < Source.Len(); ++I)
        {
            const TCHAR C = Source[I], Next = I+1 < Source.Len() ? Source[I+1] : 0;
            if (C == '\n') { ++Line; LineStart = I+1; if (Quote != '\x60') Quote = 0; continue; }
            if (Comment)
            {
                if (C == '*' && Next == '/') { Comment = false; ++I; }
                continue;
            }
            if (Quote)
            {
                if (C == '\\' && Next && Next != '\n') ++I;
                else if (C == Quote) Quote = 0;
                continue;
            }
            if (C == '/' && Next == '/')
            {
                const int32 Start = I;
                while (I+1 < Source.Len() && Source[I+1] != '\n') ++I;
                if (!Source.Mid(LineStart,Start-LineStart).TrimStart().IsEmpty()) continue;
                const FString Marker = Source.Mid(Start+2,I-Start-1).TrimStart();
                auto Matches = [&](const FString& Token)
                {
                    return Marker.StartsWith(Token,ESearchCase::CaseSensitive) &&
                        (Marker.Len()==Token.Len() || FChar::IsWhitespace(Marker[Token.Len()]));
                };
                if (Matches(TEXT("#region"))) Regions.Add(Line);
                else if (Matches(TEXT("#endregion")) && Regions.Num())
                {
                    const int32 Open = Regions.Pop();
                    if (Line > Open+1) Ends.Add(Open,Line);
                }
                continue;
            }
            if (C == '/' && Next == '*') { Comment = true; ++I; continue; }
            if (C == '"' || C == '\'' || C == '\x60') { Quote = C; continue; }
            if (C == '{' || C == '[') Stack.Add(Line);
            if ((C == '}' || C == ']') && Stack.Num())
            {
                const int32 Start = Stack.Pop();
                if (Start < Line) Ends.Add(Start,Line);
            }
        }
        // Group consecutive declarations without adding section comments to the file.
        TArray<FString> Lines;
        Source.ParseIntoArray(Lines,TEXT("\n"),false);
        int32 First = INDEX_NONE, Last = INDEX_NONE, Kind = 0;
        for (int32 I = 0; I <= Lines.Num(); ++I)
        {
            const FString S = I < Lines.Num() ? Lines[I].TrimStart() : FString();
            const int32 Type = S.StartsWith(TEXT("@BS.Property(")) ? 1 :
                (S.StartsWith(TEXT("@BS.Component(")) || S.StartsWith(TEXT("@BS.RootComponent("))) ? 2 : 0;
            if (Kind && (Type != Kind || I != Last+1))
            {
                if (Last > First+1) Ends.Add(First+1,Last);
                Kind = 0;
            }
            if (!Type || I+1 >= Lines.Num() || !Lines[I+1].TrimEnd().EndsWith(TEXT(";"))) continue;
            if (!Kind) First = I;
            Kind = Type;
            Last = ++I;
        }

    }

    void FScriptFolds::Reset(const FString& Source)
    {
        Parse(Source);
        SetDepth(1);

        TArray<FString> Lines;
        Source.ParseIntoArrayLines(Lines, false);
        for (const auto& Fold : Ends)
            if (Lines.IsValidIndex(Fold.Key) && Lines[Fold.Key].TrimStart().StartsWith(TEXT("@BS.GraphData(")))
                Closed.Add(Fold.Key);
    }

    void FScriptFolds::SetDepth(int32 Depth)
    {
        Closed.Reset();
        TArray<int32> Starts, Stack;
        Ends.GetKeys(Starts);
        Starts.Sort();
        for (int32 Start : Starts)
        {
            while (Stack.Num() && Stack.Last() <= Start) Stack.Pop();
            if (Stack.Num() >= Depth) Closed.Add(Start);
            Stack.Add(Ends[Start]);
        }
    }

    void FScriptFolds::Project(const FString& Source)
    {
        View.Reset();
        Rows.Reset();
        Hidden.Reset();
        TArray<FString> Lines;
        Source.ParseIntoArray(Lines,TEXT("\n"),false);
        if (!Lines.Num()) Lines.AddDefaulted();
        if (Source.Contains(FoldSuffix)) Closed.Reset();
        for (int32 I = 0; I < Lines.Num(); ++I)
        {
            if (I) View += TEXT("\n");
            Rows.Add(I);
            View += Lines[I];
            if (!Closed.Contains(I) || !Ends.Contains(I)) continue;
            const int32 Last = Ends[I];
            FString Body;
            while (I < Last) Body += TEXT("\n") + Lines[++I];
            Hidden.Add(MoveTemp(Body));
            View += FoldSuffix;
        }
    }

    bool FScriptFolds::Edit(const FString& Input, FString& Source)
    {
        if (Hidden.IsEmpty()) Source = Input;
        else
        {
            FString Full;
            int32 Offset = 0;
            for (const FString& Body : Hidden)
            {
                int32 Pos = Input.Find(FoldSuffix, ESearchCase::CaseSensitive, ESearchDir::FromStart, Offset);
                if (Pos < 0) return false;
                Full += Input.Mid(Offset,Pos-Offset) + Body;
                Offset = Pos + FoldSuffix.Len();
            }
            if (Input.Find(FoldSuffix, ESearchCase::CaseSensitive, ESearchDir::FromStart,Offset) >= 0) return false;
            Full += Input.Mid(Offset);
            Source = MoveTemp(Full);
        }
        // Move fold anchors with line insertions above them.
        int32 Prefix = 0, Line = 0;
        while (Prefix < Input.Len() && Prefix < View.Len() && Input[Prefix] == View[Prefix])
            if (View[Prefix++] == '\n') ++Line;
        const int32 Delta = Algo::Count(Input,'\n') - Algo::Count(View,'\n');
        TSet<int32> Moved;
        for (int32 Start : Closed) Moved.Add(Start >= SourceLine(Line) ? Start + Delta : Start);
        Parse(Source);
        Closed = MoveTemp(Moved);
        Project(Source);
        if (!Input.Equals(View,ESearchCase::CaseSensitive)) { Closed.Reset(); Project(Source); }
        return true;
    }
}
