#pragma once

#include "LanguagePreference.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>

inline constexpr std::uint16_t kEnglishResourceLanguageId = 0x0409;
inline constexpr std::uint16_t kFrenchResourceLanguageId = 0x0C0C;

inline UiLanguage ResolveUiLanguage(UiLanguagePreference preference, std::uint16_t system_ui_language)
{
    constexpr std::uint16_t kPrimaryLanguageMask = 0x03FF;
    constexpr std::uint16_t kPrimaryLanguageFrench = 0x000C;
    if ((system_ui_language & kPrimaryLanguageMask) == kPrimaryLanguageFrench)
    {
        return ResolveUiLanguage(preference, UiLanguage::French);
    }

    return ResolveUiLanguage(preference, UiLanguage::English);
}

inline UiLanguagePreference ParseUiLanguagePreference(std::wstring_view value)
{
    return ParseLanguageCode(value);
}

inline std::wstring SerializeUiLanguagePreference(UiLanguagePreference preference)
{
    const std::string_view code = LanguageCode(preference);
    return {code.begin(), code.end()};
}

inline std::uint16_t ResourceLanguageId(UiLanguage language)
{
    return language == UiLanguage::French ? kFrenchResourceLanguageId : kEnglishResourceLanguageId;
}

inline std::wstring FormatUiTemplate(std::wstring_view templ, std::initializer_list<std::wstring_view> args)
{
    std::wstring result;
    result.reserve(templ.size());

    for (std::size_t i = 0; i < templ.size(); ++i)
    {
        if (templ[i] == L'{' && i + 1 < templ.size())
        {
            if (templ[i + 1] == L'{')
            {
                result.push_back(L'{');
                ++i;
                continue;
            }

            std::size_t close = i + 1;
            std::size_t index = 0;
            bool valid = false;
            while (close < templ.size() && templ[close] >= L'0' && templ[close] <= L'9')
            {
                valid = true;
                index = index * 10 + static_cast<std::size_t>(templ[close] - L'0');
                ++close;
            }
            if (valid && close < templ.size() && templ[close] == L'}' && index < args.size())
            {
                const auto arg = *(args.begin() + index);
                result.append(arg.data(), arg.size());
                i = close;
                continue;
            }
        }
        else if (templ[i] == L'}' && i + 1 < templ.size() && templ[i + 1] == L'}')
        {
            result.push_back(L'}');
            ++i;
            continue;
        }

        result.push_back(templ[i]);
    }

    return result;
}
