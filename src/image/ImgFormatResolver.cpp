#include "ImgFormatResolver.h"

#include "ImgFormatDetector.h"
#include "ImgHeaderProbe.h"
#include "ImgItemHelper.h"

ImgItem::Format ImgFormatResolver::Resolve(const std::wstring& filepath)
{
    const auto extensionformat = ImgItemHelper::GetImgFormatFromExtension(filepath);
    if (extensionformat == ImgItem::Format::Unsupported)
    {
        return ImgItem::Format::Unsupported;
    }

    return ResolveSelected(filepath);
}

// Only explicitly selected or already admitted paths may be probed without a supported suffix.
ImgItem::Format ImgFormatResolver::ResolveSelected(const std::wstring& filepath)
{
    const auto probe = ImgHeaderProbe::ReadPrefix(filepath);
    if (probe.Succeeded())
    {
        const auto detectedformat =
            ImgFormatDetector::ToImgItemFormat(ImgFormatDetector::Detect(probe.bytes.data(), probe.bytes.size()));
        if (detectedformat != ImgItem::Format::Unsupported)
        {
            return detectedformat;
        }
    }

    // Keep an explicit selection in the list even when no decoder recognizes it.
    // The worker publishes a failure for that path, so navigation still reaches its siblings.
    const auto extension = ImgItemHelper::GetImgFormatFromExtension(filepath);
    return extension == ImgItem::Format::Unsupported ? ImgItem::Format::Other : extension;
}
