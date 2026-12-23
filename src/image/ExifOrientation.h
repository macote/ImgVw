#pragma once

#include <cstddef>

namespace exif
{
// TIFF and JPEG use the same eight orientations. Width and height are the stored dimensions.
class PixelMapping
{
  public:
    PixelMapping(unsigned orientation, int width, int height)
        : transpose_(orientation >= 5 && orientation <= 8),
          flip_x_(orientation == 2 || orientation == 3 || orientation == 6 || orientation == 7),
          flip_y_(orientation == 3 || orientation == 4 || orientation == 7 || orientation == 8),
          width_(transpose_ ? height : width), height_(transpose_ ? width : height)
    {
    }

    int width() const
    {
        return width_;
    }

    int height() const
    {
        return height_;
    }

    std::size_t Index(int x, int y) const
    {
        const int u = transpose_ ? y : x;
        const int v = transpose_ ? x : y;
        const int dx = flip_x_ ? width_ - 1 - u : u;
        const int dy = flip_y_ ? height_ - 1 - v : v;
        return static_cast<std::size_t>(dy) * width_ + dx;
    }

  private:
    bool transpose_;
    bool flip_x_;
    bool flip_y_;
    int width_;
    int height_;
};

unsigned int GetOrientation(const unsigned char* data, std::size_t size);
}
