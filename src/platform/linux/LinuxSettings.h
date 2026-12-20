#pragma once

#include <glib.h>

struct LinuxSettings
{
    unsigned interval{1750};
    bool show_path{};
    int width{900};
    int height{600};

    bool Load(GError** error);
    bool Save(GError** error) const;
};
