#include "RgbaFrame.h"

#include <algorithm>

void UnpremultiplyRgba8(std::uint8_t* pixels, std::size_t count)
{
    for (std::size_t i = 0; i < count * 4; i += 4)
    {
        const int alpha = pixels[i + 3];
        if (alpha == 0)
        {
            pixels[i] = pixels[i + 1] = pixels[i + 2] = 0;
        }
        else if (alpha < 255)
        {
            for (std::size_t c = i; c < i + 3; ++c)
            {
                const int straight = (pixels[c] * 255 + alpha / 2) / alpha;
                pixels[c] = static_cast<std::uint8_t>((std::min)(255, straight));
            }
        }
    }
}

std::optional<ImageFrame> TryDownscaleRgba(const std::uint8_t* pixels, std::size_t stride, ImageSize source,
                                           ImageSize target, ImgResampler::AlphaMode alpha)
{
    ImageSize fitted{};
    if (!CalculateFitWithoutUpscaling(source, target, &fitted) ||
        (fitted.width == source.width && fitted.height == source.height))
    {
        return std::nullopt;
    }

    ImgResampler::Result resized;
    if (!ImgResampler::DownscaleRgba8(pixels, stride, source.width, source.height, fitted.width, fitted.height,
                                      alpha, &resized))
    {
        return std::nullopt;
    }
    UnpremultiplyRgba8(resized.pixels.data(), resized.pixels.size() / 4);
    auto output = std::make_shared<ImageFrame::PixelBuffer>(std::move(resized.pixels));
    auto frame = ImageFrame::Create(fitted.width, fitted.height, resized.stride, PixelFormat::Rgba8,
                                    RowOrder::TopDown, std::move(output));
    if (frame)
    {
        frame->SetSourceSize(source.width, source.height);
    }
    return frame;
}

std::optional<ImageFrame> FitRgbaFrame(std::optional<ImageFrame> frame, ImageSize target)
{
    if (frame && frame->format() == PixelFormat::Rgba8)
    {
        auto resized = TryDownscaleRgba(frame->pixels()->data(), frame->stride(), {frame->width(), frame->height()},
                                        target, ImgResampler::AlphaMode::Straight);
        if (resized)
        {
            resized->SetSourceSize(frame->source_width(), frame->source_height());
            return resized;
        }
    }
    return frame;
}
