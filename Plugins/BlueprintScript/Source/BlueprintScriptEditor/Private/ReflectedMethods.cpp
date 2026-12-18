#include "ReflectedMethods.h"

namespace BlueprintScript
{
    // Keep source offsets intact while skipping comments, quoted strings and nested expressions.
    struct FMethodScanner
    {
        const FString& S;
        int32 I = 0;

        bool At(TCHAR C) const { return I < S.Len() && S[I] == C; }

        bool SkipLiteral()
        {
            if (At('/') && I+1 < S.Len() && S[I+1] == '/')
            {
                while (I < S.Len() && !At('\n')) ++I;
            }
            else if (At('/') && I+1 < S.Len() && S[I+1] == '*')
            {
                I += 2;
                while (I < S.Len() && !(At('*') && I+1 < S.Len() && S[I+1] == '/')) ++I;
                I = FMath::Min(I + 2, S.Len());
            }
            else if (At('\'') || At('"') || At('`'))
            {
                const TCHAR Quote = S[I++];
                while (I < S.Len())
                {
                    const TCHAR C = S[I++];
                    if (C == Quote) break;
                    if (C == '\\' && I < S.Len()) ++I;
                    else if (Quote == '`' && C == '$' && At('{')) Group('{', '}');
                }
            }
            else return false;
            return true;
        }

        bool Group(TCHAR Open, TCHAR Close)
        {
            if (!At(Open)) return false;
            int32 Depth = 0;
            while (I < S.Len())
            {
                if (SkipLiteral()) continue;
                const TCHAR C = S[I++];
                if (C == Open) ++Depth;
                if (C == Close && --Depth == 0) return true;
            }
            return false;
        }

        void Space()
        {
            while (I < S.Len())
            {
                if (FChar::IsWhitespace(S[I])) ++I;
                else if (!(At('/') && SkipLiteral())) break;
            }
        }

        FString Word()
        {
            const int32 Start = I;
            while (I < S.Len() && (FChar::IsAlnum(S[I]) || At('_') || At('$'))) ++I;
            return S.Mid(Start, I - Start);
        }

        bool Method()
        {
            static const TSet<FString> Tags = {
                TEXT("Override"), TEXT("Bind"), TEXT("Function"), TEXT("Event"), TEXT("Implement"), TEXT("Graph"), TEXT("GraphEvent")
            };
            bool bReflected = false;
            while (At('@'))
            {
                ++I;
                FString Owner = Word();
                while (At('.'))
                {
                    ++I;
                    const FString Name = Word();
                    bReflected |= Owner.Equals(TEXT("BS")) && Tags.Contains(Name);
                    Owner = Name;
                }
                Space();
                if (At('(') && !Group('(', ')')) return false;
                Space();
            }
            if (!bReflected) return false;
            while (I < S.Len() && !At('('))
            {
                if (Word().IsEmpty()) return false;
                Space();
            }
            if (!Group('(', ')')) return false;
            Space();
            if (At(':'))
            {
                ++I;
                Space();
                if (At('{') && !Group('{', '}')) return false;
                while (I < S.Len() && !At('{') && !At(';') && !At('}') && !At('@')) ++I;
            }
            return Group('{', '}');
        }
    };

    TArray<FMethodSlice> FindReflectedMethods(const FString& Source)
    {
        FMethodScanner Scan{Source};
        TArray<FMethodSlice> Result;
        while (Scan.I < Source.Len())
        {
            if (Scan.SkipLiteral()) continue;
            if (!Scan.At('@')) { ++Scan.I; continue; }
            int32 Start = Scan.I;
            while (Start > 0 && (Source[Start-1] == ' ' || Source[Start-1] == '\t')) --Start;
            if (Scan.Method()) Result.Add({Start, Scan.I - Start});
        }
        return Result;
    }
}
