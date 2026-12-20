#pragma once

#include "JpegColor.h"

#include <gio/gio.h>

JpegTransform LoadCmykFallback();
bool SaveCmykProfile(GFile* file, GError** error);
bool ResetCmykProfile(GError** error);
