#include "HeifDecoder.h"

#include "IccTransform.h"
#include "RgbaFrame.h"

#include <libheif/heif.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <limits>
#include <string>

namespace
{
constexpr int kMaxPixels = 64 * 1024 * 1024;

struct HeifSession
{
    heif_error error = heif_init(nullptr);

    bool Ready() const
    {
        // Optional external codec plugins may fail to load when their runtime dependencies are absent;
        // built-in and successfully loaded codecs remain usable.
        return error.code == heif_error_Ok || error.code == heif_error_Plugin_loading_error;
    }

    ~HeifSession()
    {
        if (error.code == heif_error_Ok)
        {
            heif_deinit();
        }
    }
};

Result<ImageFrame> Failure(std::string message, heif_error error = {})
{
    if (error.code != heif_error_Ok)
    {
        message += " (" + std::to_string(error.code) + ", " + std::to_string(error.subcode) + ")";
        if (error.message && *error.message)
        {
            message += ": ";
            message += error.message;
        }
    }
    const bool unavailable = error.subcode == heif_suberror_Unsupported_codec ||
                             error.subcode == heif_suberror_No_matching_decoder_installed;
    const auto code = unavailable ? ErrorCode::UnsupportedFormat : ErrorCode::DecodeFailed;
    return Result<ImageFrame>::Failure({ErrorDomain::Decoder, code, error.code, std::move(message)});
}

struct Progress
{
    HeifProgress report;
    void* context;
    std::atomic<int> maximum{100};

    static void Start(heif_progress_step step, int maximum, void* user)
    {
        if (step == heif_progress_step_total)
        {
            auto& state = *static_cast<Progress*>(user);
            state.maximum = maximum > 0 ? maximum : 100;
            state.report(0, state.context);
        }
    }

    static void Update(heif_progress_step step, int value, void* user)
    {
        if (step == heif_progress_step_total)
        {
            auto& state = *static_cast<Progress*>(user);
            const int maximum = state.maximum.load();
            const auto percent = 100LL * std::clamp(value, 0, maximum) / maximum;
            state.report(static_cast<int>(percent), state.context);
        }
    }

    static void End(heif_progress_step step, void* user)
    {
        if (step == heif_progress_step_total)
        {
            auto& state = *static_cast<Progress*>(user);
            state.report(100, state.context);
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

std::optional<ImageFrame> MakeFrame(heif_image* image, const IccTransform& transform, ImageSize target)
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
    auto* source = heif_image_get_plane2(image, heif_channel_interleaved, &source_stride);
    if (!source || source_stride < stride || source_stride > (std::numeric_limits<std::size_t>::max)() / height)
    {
        return std::nullopt;
    }

    bool premultiplied = heif_image_is_premultiplied_alpha(image) != 0;
    if (transform)
    {
        // Convert the owned plane in place before fitting. Padding is outside the color transform.
        for (int y = 0; y < height; ++y)
        {
            auto* row = source + y * source_stride;
            if (premultiplied)
            {
                UnpremultiplyRgba8(row, width);
            }
            cmsDoTransform(transform.get(), row, row, width);
        }
        premultiplied = false;
    }

    // Filter directly from libheif to avoid a second full-resolution RGBA allocation.
    const auto alpha = premultiplied ? ImgResampler::AlphaMode::Premultiplied : ImgResampler::AlphaMode::Straight;
    if (auto fitted = TryDownscaleRgba(source, source_stride, {width, height}, target, alpha))
    {
        return fitted;
    }

    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(stride * height);
    for (int y = 0; y < height; ++y)
    {
        std::memcpy(pixels->data() + y * stride, source + y * source_stride, stride);
    }
    if (premultiplied)
    {
        UnpremultiplyRgba8(pixels->data(), pixels->size() / 4);
    }
    return ImageFrame::Create(width, height, stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
} // namespace

Result<ImageFrame> DecodeHeif(const void* data, std::size_t size, ImageSize target, HeifProgress callback, void* user)
{
    if (!data || !size)
    {
        return Failure("No HEIF image data.");
    }
    HeifSession session;
    if (!session.Ready())
    {
        return Failure("Initializing libheif failed", session.error);
    }

    std::unique_ptr<heif_context, decltype(&heif_context_free)> context(heif_context_alloc(), heif_context_free);
    auto* limits = context ? heif_context_get_security_limits(context.get()) : nullptr;
    if (!limits)
    {
        return Failure("Could not configure HEIF security limits.");
    }
    limits->max_image_size_pixels = kMaxPixels;
    const auto read = heif_context_read_from_memory_without_copy(context.get(), data, size, nullptr);
    if (read.code != heif_error_Ok)
    {
        return Failure("Reading HEIF container failed", read);
    }

    heif_image_handle* raw_handle{};
    const auto header = heif_context_get_primary_image_handle(context.get(), &raw_handle);
    std::unique_ptr<heif_image_handle, decltype(&heif_image_handle_release)> handle(raw_handle,
                                                                                 heif_image_handle_release);
    if (header.code != heif_error_Ok || !handle)
    {
        return Failure("Getting HEIF primary image failed", header);
    }
    if (!ValidDimensions(heif_image_handle_get_width(handle.get()), heif_image_handle_get_height(handle.get())))
    {
        return Failure("Invalid or oversized HEIF primary image.");
    }

    std::unique_ptr<heif_decoding_options, decltype(&heif_decoding_options_free)> options(
        heif_decoding_options_alloc(), heif_decoding_options_free);
    if (!options)
    {
        return Failure("Could not allocate HEIF decoding options.");
    }
    Progress progress{callback, user};
    if (callback)
    {
        options->start_progress = Progress::Start;
        options->on_progress = Progress::Update;
        options->end_progress = Progress::End;
        options->progress_user_data = &progress;
    }
    // Let libheif apply clap, irot and imir once, including the auxiliary alpha plane.
    options->ignore_transformations = 0;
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
    if (result.code != heif_error_Ok || !image)
    {
        return Failure("Decoding HEIF primary image failed", result);
    }
    auto fitted = MakeFrame(image.get(), transform, target);
    if (!fitted)
    {
        return Failure("Invalid HEIF output dimensions or pixel data.");
    }
    return Result<ImageFrame>::Success(std::move(*fitted));
}
