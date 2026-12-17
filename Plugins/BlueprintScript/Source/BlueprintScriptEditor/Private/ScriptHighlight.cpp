#include "ScriptHighlight.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/Text/SlateTextRun.h"

void BlueprintScript::FScriptHighlight::SetText(const FString& Source, FTextLayout& Layout)
{
    static const TSet<FString> Keywords = {
        TEXT("class"), TEXT("export"), TEXT("default"), TEXT("extends"), TEXT("implements"),
        TEXT("import"), TEXT("from"), TEXT("new"), TEXT("function"), TEXT("return"),
        TEXT("let"), TEXT("var"), TEXT("const"), TEXT("this"), TEXT("super"), TEXT("static"),
        TEXT("public"), TEXT("private"), TEXT("protected"), TEXT("interface"), TEXT("type"),
        TEXT("if"), TEXT("else"), TEXT("for"), TEXT("while"), TEXT("async"), TEXT("await"),
        TEXT("true"), TEXT("false"), TEXT("null"), TEXT("undefined"), TEXT("void"),
        TEXT("string"), TEXT("number"), TEXT("boolean"), TEXT("readonly"), TEXT("override")
    };
    const auto& Normal = static_cast<FSlateTextLayout&>(Layout).GetDefaultTextStyle();
    const auto Color = [&Normal](const TCHAR* Hex)
    {
        return FTextBlockStyle(Normal).SetColorAndOpacity(FLinearColor::FromSRGBColor(FColor::FromHex(Hex)));
    };
    const auto Keyword = Color(TEXT("99BFFF"));
    const auto Literal = Color(TEXT("F3BD91"));
    const auto Comment = Color(TEXT("83B991"));
    const auto Identifier = Color(TEXT("6FD9C4"));

    TArray<FTextRange> Ranges;
    FTextRange::CalculateLineRangesFromString(Source, Ranges);
    TArray<FTextLayout::FNewLineData> Lines;
    bool bComment = false;
    bool bTemplate = false;
    for (const FTextRange& Range : Ranges)
    {
        auto Line = MakeShared<FString>(Source.Mid(Range.BeginIndex, Range.Len()));
        const TCHAR* S = **Line;
        const int32 N = Line->Len();
        TArray<TSharedRef<IRun>> Runs;
        int32 Pending = 0;
        auto Emit = [&](int32 End, const FTextBlockStyle& Style)
        {
            Runs.Add(FSlateTextRun::Create(FRunInfo(), Line, Style, FTextRange(Pending, End)));
            Pending = End;
        };
        for (int32 I = 0; I < N;)
        {
            const int32 Start = I;
            const FTextBlockStyle* Style = nullptr;
            if (bComment || (!bTemplate && I+1 < N && S[I] == '/' && S[I+1] == '*'))
            {
                if (!bComment) I += 2;
                bComment = true;
                while (I < N && !(S[I] == '*' && I+1 < N && S[I+1] == '/')) ++I;
                if (I < N) { bComment = false; I += 2; }
                Style = &Comment;
            }
            else if (bTemplate || S[I] == '"' || S[I] == '\'' || S[I] == '`')
            {
                const TCHAR Quote = bTemplate ? '`' : S[I++];
                bTemplate = Quote == '`';
                while (I < N)
                {
                    const TCHAR C = S[I++];
                    if (C == Quote) { bTemplate = false; break; }
                    if (C == '\\' && I < N) ++I;
                }
                Style = &Literal;
            }
            else if (S[I] == '/' && I+1 < N && S[I+1] == '/')
            {
                I = N;
                Style = &Comment;
            }
            else if (FChar::IsAlnum(S[I]) || S[I] == '_' || S[I] == '@' || S[I] == '$')
            {
                ++I;
                while (I < N && (FChar::IsAlnum(S[I]) || S[I] == '_' || S[I] == '$')) ++I;
                if (FChar::IsDigit(S[Start])) Style = &Literal;
                else if (Keywords.Contains(Line->Mid(Start, I - Start))) Style = &Keyword;
                else if (FChar::IsUpper(S[Start]) || S[Start] == '@') Style = &Identifier;
            }
            else ++I;
            if (Style)
            {
                if (Pending < Start) Emit(Start, Normal);
                Emit(I, *Style);
            }
        }
        if (Pending < N || N == 0) Emit(N, Normal);
        Lines.Emplace(MoveTemp(Line), MoveTemp(Runs));
    }
    Layout.AddLines(Lines);
}
