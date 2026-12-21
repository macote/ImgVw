#pragma once

#include "AppServices.h"
#include "IccTransform.h"

#include <gio/gio.h>

IccTransform LoadCmykFallback();
bool SaveCmykProfile(GFile* file, GError** error);
bool ResetCmykProfile(GError** error);

class LinuxColorProfiles final : public IColorProfileStore, public IResourceProvider
{
  public:
    Result<void> Save(const std::string& uri) override;
    Result<void> Reset() override;
    Result<PixelBufferLease> BundledCmykProfile() const override;
};
