#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

enum class PixelFormat
{
    Bgr8,
    Bgra8,
    Rgba8
};

enum class RowOrder
{
    TopDown,
    BottomUp
};

class ImageFrame final
{
  public:
    using PixelBuffer = std::vector<std::uint8_t>;

    static std::optional<ImageFrame> Create(int width, int height, std::size_t stride, PixelFormat format,
                                            RowOrder row_order, std::shared_ptr<const PixelBuffer> pixels);

    int width() const
    {
        return width_;
    }

    int height() const
    {
        return height_;
    }

    int source_width() const
    {
        return source_width_ > 0 ? source_width_ : width_;
    }

    int source_height() const
    {
        return source_height_ > 0 ? source_height_ : height_;
    }

    void SetSourceSize(int width, int height)
    {
        if (width > 0 && height > 0)
        {
            source_width_ = width;
            source_height_ = height;
        }
    }

    std::size_t stride() const
    {
        return stride_;
    }

    PixelFormat format() const
    {
        return format_;
    }

    RowOrder row_order() const
    {
        return row_order_;
    }

    const std::shared_ptr<const PixelBuffer>& pixels() const
    {
        return pixels_;
    }

  private:
    ImageFrame(int width, int height, std::size_t stride, PixelFormat format, RowOrder row_order,
               std::shared_ptr<const PixelBuffer> pixels)
        : width_(width), height_(height), source_width_(width), source_height_(height), stride_(stride),
          format_(format), row_order_(row_order), pixels_(std::move(pixels))
    {
    }

    int width_{};
    int height_{};
    int source_width_{};
    int source_height_{};
    std::size_t stride_{};
    PixelFormat format_{PixelFormat::Rgba8};
    RowOrder row_order_{RowOrder::TopDown};
    std::shared_ptr<const PixelBuffer> pixels_;
};
