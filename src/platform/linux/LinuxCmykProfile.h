#pragma once

#include "IccTransform.h"

#include <gio/gio.h>

IccTransform LoadCmykFallback();
bool SaveCmykProfile(GFile* file, GError** error);
bool ResetCmykProfile(GError** error);
