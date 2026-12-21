#pragma once

#include "ImageFrame.h"
#include "Result.h"

#include <functional>

// An aliasing shared_ptr keeps the mapping or pixel vector alive independently of its cache entry.
class PixelBufferLease final
{
  public:
    PixelBufferLease(std::shared_ptr<const std::uint8_t> data, std::size_t size)
        : data_(std::move(data)), size_(size)
    {
    }

    const std::uint8_t* data() const
    {
        return data_.get();
    }

    std::size_t size() const
    {
        return size_;
    }

  private:
    std::shared_ptr<const std::uint8_t> data_;
    std::size_t size_;
};

struct StoredFrameHandle
{
    int width{};
    int height{};
    int source_width{};
    int source_height{};
    std::size_t stride{};
    PixelFormat format{};
    RowOrder row_order{};
    std::size_t byte_size{};
    std::uint64_t file_size{};
    bool has_file_size{};
    std::function<Result<PixelBufferLease>()> map;
    std::string token;
    std::optional<ImageFrame> memory_frame;

    explicit StoredFrameHandle(const ImageFrame& frame)
        : width(frame.width()), height(frame.height()), source_width(frame.source_width()),
          source_height(frame.source_height()), stride(frame.stride()), format(frame.format()),
          row_order(frame.row_order()), byte_size(frame.pixels()->size()), memory_frame(frame)
    {
    }

    bool IsFileBacked() const
    {
        return !memory_frame;
    }

    Result<PixelBufferLease> MapReadOnly() const
    {
        if (memory_frame)
        {
            const auto& pixels = memory_frame->pixels();
            return Result<PixelBufferLease>::Success({{pixels, pixels->data()}, pixels->size()});
        }
        return map();
    }
};

class IPixelStore
{
  public:
    virtual ~IPixelStore() = default;
    virtual bool HasSpaceFor(std::size_t bytes) const = 0;
    virtual Result<StoredFrameHandle> Store(const ImageFrame& frame) = 0;
    virtual bool Available(const StoredFrameHandle& handle) const = 0;
    virtual void Release(const StoredFrameHandle& handle) = 0;
};
