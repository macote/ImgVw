#pragma once

#include "ImageFrame.h"
#include "ImageGeometry.h"
#include "ImgBuffer.h"

// The viewer's 24-bit DIB has no alpha channel. Composite straight sRGB over black once, after fitting.
inline void WriteRgbaBitmap(const ImageFrame& frame, ImgBuffer& buffer)
{
    std::size_t stride{};
    if (!CalculatePackedStride(frame.width(), 3, 4, &stride))
    {
        throw std::overflow_error("Invalid RGBA display stride.");
    }
    ImageFrame::PixelBuffer bgr(stride * frame.height());
    for (int y = 0; y < frame.height(); ++y)
    {
        const auto* src = frame.pixels()->data() + y * frame.stride();
        auto* dest = bgr.data() + y * stride;
        for (int x = 0; x < frame.width(); ++x, src += 4, dest += 3)
        {
            for (int c = 0; c < 3; ++c)
            {
                dest[c] = static_cast<BYTE>((src[2 - c] * src[3] + 127) / 255);
            }
        }
    }
    buffer.WriteData(frame.width(), frame.height(), static_cast<int>(stride), bgr.data());
}
