#pragma once

#include "LanguagePreference.h"
#include "SlideShowStateMachine.h"

#include <glib.h>

UiLanguage LanguageForLocale(const char* locale);
UiLanguagePreference ParseLanguage(const char* code);

struct Settings
{
    UiLanguagePreference language{UiLanguagePreference::System};
    unsigned interval{SlideShowStateMachine::kDefaultInterval};

    bool Load(GError** error);
    bool SaveLanguage(GError** error) const;
    bool SaveInterval(GError** error) const;

  private:
    bool Save(bool save_language, GError** error) const;
};
