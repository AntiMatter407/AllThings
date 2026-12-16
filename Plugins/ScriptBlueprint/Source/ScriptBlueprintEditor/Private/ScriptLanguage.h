#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"

namespace ScriptBlueprint
{
    inline FText Label(const TCHAR* Chinese, const TCHAR* English)
    {
        const auto Language = FInternationalization::Get().GetCurrentLanguage();
        return FText::FromString(Language->GetTwoLetterISOLanguageName() == TEXT("zh") ? Chinese : English);
    }
}
