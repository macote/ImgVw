#pragma once

struct SamplePixel
{
    int red;
    int green;
    int blue;
    int alpha;
};

struct RasterSample
{
    const char* name;
    int width;
    int height;
    SamplePixel first;
    SamplePixel last;
};

// First and last pixels of the initial frame/page, after orientation and before composition.
inline constexpr RasterSample kRasterSamples[] = {
    {"top-down.bmp", 1, 2, {255, 0, 0, 255}, {0, 0, 255, 255}},
    {"first-frame.gif", 2, 1, {255, 0, 0, 255}, {0, 0, 0, 0}},
    {"pages-le.tif", 2, 1, {255, 0, 0, 255}, {0, 0, 255, 128}},
    {"pages-be.tiff", 1, 2, {255, 0, 0, 255}, {0, 0, 255, 128}},
    {"big-le.tif", 2, 1, {255, 0, 0, 255}, {0, 0, 255, 128}},
    {"big-be.tiff", 2, 1, {255, 0, 0, 255}, {0, 0, 255, 128}},
    {"sizes.ico", 256, 256, {0, 0, 255, 128}, {0, 0, 255, 128}},
    {"masked.ico", 2, 2, {255, 0, 0, 255}, {0, 0, 0, 0}},
    {"fallback.ico", 1, 1, {255, 0, 0, 255}, {255, 0, 0, 255}},
};
