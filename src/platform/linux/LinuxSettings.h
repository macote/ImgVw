#pragma once

#include "SlideShowStateMachine.h"

#include <glib.h>

struct LinuxSettings
{
    unsigned interval{SlideShowStateMachine::kDefaultInterval};

    bool Load(GError** error);
    bool Save(GError** error) const;
};
