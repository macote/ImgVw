#pragma once

#include <string_view>

enum class UiLanguagePreference
{
    System,
    English,
    French
};

enum class UiLanguage
{
    English,
    French
};

inline constexpr const char* LanguageCode(UiLanguagePreference preference)
{
    switch (preference)
    {
    case UiLanguagePreference::English:
        return "en";
    case UiLanguagePreference::French:
        return "fr";
    default:
        return "system";
    }
}

template <typename Char>
inline UiLanguagePreference ParseLanguageCode(std::basic_string_view<Char> value)
{
    if (value.size() == 2)
    {
        if ((value[0] == 'e' || value[0] == 'E') && (value[1] == 'n' || value[1] == 'N'))
        {
            return UiLanguagePreference::English;
        }
        if ((value[0] == 'f' || value[0] == 'F') && (value[1] == 'r' || value[1] == 'R'))
        {
            return UiLanguagePreference::French;
        }
    }
    return UiLanguagePreference::System;
}

inline UiLanguage ResolveUiLanguage(UiLanguagePreference preference, UiLanguage system_language)
{
    if (preference == UiLanguagePreference::English)
    {
        return UiLanguage::English;
    }
    if (preference == UiLanguagePreference::French)
    {
        return UiLanguage::French;
    }

    return system_language;
}
