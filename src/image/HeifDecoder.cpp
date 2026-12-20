#include "HeifDecoder.h"

#include "IccTransform.h"

#include <libheif/heif.h>

#include <algorithm>
#include <cstring>

namespace
{
constexpr int kMaxPixels = 64 * 1024 * 1024;

struct HeifSession
{
    bool initialized = heif_init(nullptr).code == heif_error_Ok;

    ~HeifSession()
    {
        if (initialized)
        {
            heif_deinit();
        }
    }
};

bool ValidDimensions(int width, int height)
{
    return width > 0 && height > 0 && width <= kMaxPixels / height;
}

IccTransform EmbeddedTransform(const heif_image_handle* handle)
{
    const auto size = heif_image_handle_get_raw_color_profile_size(handle);
    if (!size || size > kMaxIccBytes)
    {
        return {};
    }

    std::vector<std::uint8_t> profile(size);
    if (heif_image_handle_get_raw_color_profile(handle, profile.data()).code != heif_error_Ok)
    {
        return {};
    }
    return CreateSrgbTransform(profile.data(), profile.size(), TYPE_RGBA_8);
}

std::optional<ImageFrame> CopyRgba(heif_image* image, const IccTransform& transform)
{
    // Use decoded dimensions, including the container's crop, rotation and mirror transforms.
    const auto width = heif_image_get_primary_width(image);
    const auto height = heif_image_get_primary_height(image);
    if (!ValidDimensions(width, height))
    {
        return std::nullopt;
    }

    const std::size_t stride = width * 4;
    std::size_t source_stride{};
    const auto* source = heif_image_get_plane_readonly2(image, heif_channel_interleaved, &source_stride);
    if (!source || source_stride < stride)
    {
        return std::nullopt;
    }

    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(stride * height);
    for (int y = 0; y < height; ++y)
    {
        std::memcpy(pixels->data() + y * stride, source + y * source_stride, stride);
    }

    // ImageFrame's RGBA format uses straight alpha.
    if (heif_image_is_premultiplied_alpha(image))
    {
        for (std::size_t i = 0; i < pixels->size(); i += 4)
        {
            const int alpha = (*pixels)[i + 3];
            if (alpha == 0)
            {
                (*pixels)[i] = (*pixels)[i + 1] = (*pixels)[i + 2] = 0;
            }
            else if (alpha < 255)
            {
                for (std::size_t channel = i; channel < i + 3; ++channel)
                {
                    auto& value = (*pixels)[channel];
                    value = static_cast<std::uint8_t>(std::min(255, (value * 255 + alpha / 2) / alpha));
                }
            }
        }
    }
    if (transform)
    {
        // Transform straight RGB in place and keep the original alpha for GTK compositing.
        cmsDoTransform(transform.get(), pixels->data(), pixels->data(), static_cast<cmsUInt32Number>(width * height));
    }
    return ImageFrame::Create(width, height, stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
} // namespace

std::optional<ImageFrame> DecodeHeif(const void* data, std::size_t size)
{
    HeifSession session;
    if (!session.initialized || !data || !size)
    {
        return std::nullopt;
    }

    std::unique_ptr<heif_context, decltype(&heif_context_free)> context(heif_context_alloc(), heif_context_free);
    auto* limits = context ? heif_context_get_security_limits(context.get()) : nullptr;
    if (!limits)
    {
        return std::nullopt;
    }
    limits->max_image_size_pixels = kMaxPixels;
    if (heif_context_read_from_memory_without_copy(context.get(), data, size, nullptr).code != heif_error_Ok)
    {
        return std::nullopt;
    }

    heif_image_handle* raw_handle{};
    const auto header = heif_context_get_primary_image_handle(context.get(), &raw_handle);
    std::unique_ptr<heif_image_handle, decltype(&heif_image_handle_release)> handle(raw_handle,
                                                                                 heif_image_handle_release);
    if (header.code != heif_error_Ok || !handle ||
        !ValidDimensions(heif_image_handle_get_width(handle.get()), heif_image_handle_get_height(handle.get())))
    {
        return std::nullopt;
    }

    std::unique_ptr<heif_decoding_options, decltype(&heif_decoding_options_free)> options(
        heif_decoding_options_alloc(), heif_decoding_options_free);
    if (!options)
    {
        return std::nullopt;
    }
    // Version 10 added passthrough. Avoid double conversion when using an older runtime.
    IccTransform transform;
    if (options->version >= 10)
    {
        transform = EmbeddedTransform(handle.get());
        options->output_image_nclx_profile_passthrough = transform ? 1 : 0;
    }
    options->convert_hdr_to_8bit = 1;
    options->color_conversion_options.preferred_chroma_upsampling_algorithm = heif_chroma_upsampling_bilinear;
    if (transform)
    {
        options->color_conversion_options.only_use_preferred_chroma_algorithm = 1;
    }

    heif_image* raw_image{};
    const auto result = heif_decode_image(handle.get(), &raw_image, heif_colorspace_RGB, heif_chroma_interleaved_RGBA,
                                          options.get());
    std::unique_ptr<heif_image, decltype(&heif_image_release)> image(raw_image, heif_image_release);
    return result.code == heif_error_Ok && image ? CopyRgba(image.get(), transform) : std::nullopt;
}
