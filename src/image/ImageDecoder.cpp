#include "ImageDecoder.h"

#include "ExifOrientation.h"
#include "HeifDecoder.h"
#include "ImgJPEGDecoder.h"
#include "ImgResampler.h"
#include "PngDecoder.h"

#ifdef __linux__
#include <gdk-pixbuf/gdk-pixbuf.h>
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

namespace
{
struct JpegScale
{
    unsigned int num;
    unsigned int denom;
};

constexpr std::array<JpegScale, 8> kJpegScales = {
    JpegScale{1, 8}, JpegScale{1, 4}, JpegScale{3, 8}, JpegScale{1, 2},
    JpegScale{5, 8}, JpegScale{3, 4}, JpegScale{7, 8}, JpegScale{1, 1},
};

JpegScale SelectJpegScale(int width, int height, ImageSize target, bool transpose)
{
    if (width <= 0 || height <= 0 || target.width <= 0 || target.height <= 0)
    {
        return {1, 1};
    }

    const ImageSize raw_target = transpose ? ImageSize{target.height, target.width} : target;
    ImageSize fitted{};
    if (!CalculateFitWithoutUpscaling({width, height}, raw_target, &fitted) ||
        (fitted.width == width && fitted.height == height))
    {
        return {1, 1};
    }

    for (const auto& scale : kJpegScales)
    {
        const auto scaled_w = (static_cast<std::int64_t>(width) * scale.num) / scale.denom;
        const auto scaled_h = (static_cast<std::int64_t>(height) * scale.num) / scale.denom;
        if (scaled_w >= fitted.width && scaled_h >= fitted.height)
        {
            return scale;
        }
    }
    return {1, 1};
}

struct AreaSpan
{
    int first{};
    int count{};
    std::size_t offset{};
};

struct AreaFilter
{
    std::vector<AreaSpan> spans;
    std::vector<std::uint16_t> weights;
};

constexpr std::uint32_t kAreaWeightOne = 1U << 14U;
constexpr std::uint32_t kAreaFractionBits = 8U;

AreaFilter BuildAreaFilter(int source_size, int dest_size)
{
    AreaFilter filter;
    filter.spans.reserve(static_cast<std::size_t>(dest_size));
    filter.weights.reserve(static_cast<std::size_t>(source_size + dest_size));
    for (int dst = 0; dst < dest_size; ++dst)
    {
        const auto start = static_cast<std::int64_t>(dst) * source_size;
        const auto end = static_cast<std::int64_t>(dst + 1) * source_size;
        const int first = static_cast<int>(start / dest_size);
        const int last = static_cast<int>((end - 1) / dest_size);
        const std::size_t offset = filter.weights.size();
        std::uint32_t sum{};
        std::int64_t covered{};
        for (int src = first; src <= last; ++src)
        {
            const auto src_start = static_cast<std::int64_t>(src) * dest_size;
            const auto src_end = static_cast<std::int64_t>(src + 1) * dest_size;
            covered += std::min(end, src_end) - std::max(start, src_start);
            const auto quantized =
                static_cast<std::uint32_t>((covered * kAreaWeightOne + source_size / 2) / source_size);
            const auto weight = quantized - sum;
            filter.weights.push_back(static_cast<std::uint16_t>(weight));
            sum += weight;
        }
        filter.spans.push_back({first, last - first + 1, offset});
    }
    return filter;
}

void FilterBgrRow(const std::uint8_t* src_row, const AreaFilter& horiz, int dst_w, std::uint16_t* out_row)
{
    constexpr std::uint32_t shift = 14U - kAreaFractionBits;
    constexpr std::uint32_t round = 1U << (shift - 1U);
    for (int dx = 0; dx < dst_w; ++dx)
    {
        const auto& span = horiz.spans[dx];
        const auto* weights = horiz.weights.data() + span.offset;
        std::uint32_t acc[3]{};
        for (int i = 0; i < span.count; ++i)
        {
            const auto* px = src_row + static_cast<std::size_t>(span.first + i) * 3U;
            const auto w = weights[i];
            acc[0] += px[0] * w;
            acc[1] += px[1] * w;
            acc[2] += px[2] * w;
        }
        auto* out = out_row + static_cast<std::size_t>(dx) * 3U;
        out[0] = static_cast<std::uint16_t>((acc[0] + round) >> shift);
        out[1] = static_cast<std::uint16_t>((acc[1] + round) >> shift);
        out[2] = static_cast<std::uint16_t>((acc[2] + round) >> shift);
    }
}

std::optional<ImageFrame> DownscaleBgr8(const ImageFrame& frame, ImageSize fitted)
{
    const int src_w = frame.width();
    const int src_h = frame.height();
    const int dst_w = fitted.width;
    const int dst_h = fitted.height;
    const std::size_t src_stride = frame.stride();
    const std::size_t dst_stride = static_cast<std::size_t>(dst_w) * 3U;

    const auto horiz = BuildAreaFilter(src_w, dst_w);
    const auto vert = BuildAreaFilter(src_h, dst_h);

    std::vector<std::uint16_t> hrow(dst_stride);
    std::vector<std::uint64_t> vacc(dst_stride);
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(dst_stride * static_cast<std::size_t>(dst_h));
    const auto* src_data = frame.pixels()->data();
    int cached_y = -1;
    constexpr std::uint32_t shift = 14U + kAreaFractionBits;
    constexpr std::uint64_t round = 1ULL << (shift - 1U);

    for (int dy = 0; dy < dst_h; ++dy)
    {
        std::fill(vacc.begin(), vacc.end(), 0);
        const auto& span = vert.spans[dy];
        const auto* weights = vert.weights.data() + span.offset;
        for (int i = 0; i < span.count; ++i)
        {
            const int sy = span.first + i;
            if (sy != cached_y)
            {
                FilterBgrRow(src_data + static_cast<std::size_t>(sy) * src_stride, horiz, dst_w, hrow.data());
                cached_y = sy;
            }
            const auto w = static_cast<std::uint64_t>(weights[i]);
            for (std::size_t k = 0; k < dst_stride; ++k)
            {
                vacc[k] += static_cast<std::uint64_t>(hrow[k]) * w;
            }
        }
        auto* dst_row = pixels->data() + static_cast<std::size_t>(dy) * dst_stride;
        for (std::size_t k = 0; k < dst_stride; ++k)
        {
            dst_row[k] = static_cast<std::uint8_t>((vacc[k] + round) >> shift);
        }
    }
    return ImageFrame::Create(dst_w, dst_h, dst_stride, PixelFormat::Bgr8, RowOrder::TopDown, std::move(pixels));
}

std::optional<ImageFrame> FitFrame(std::optional<ImageFrame> frame, ImageSize target)
{
    if (!frame || target.width <= 0 || target.height <= 0)
    {
        return frame;
    }

    ImageSize fitted{};
    if (!CalculateFitWithoutUpscaling({frame->width(), frame->height()}, target, &fitted) ||
        (fitted.width == frame->width() && fitted.height == frame->height()))
    {
        return frame;
    }

    if (frame->format() == PixelFormat::Bgr8)
    {
        auto resized = DownscaleBgr8(*frame, fitted);
        if (resized)
        {
            resized->SetSourceSize(frame->source_width(), frame->source_height());
            return resized;
        }
        return frame;
    }
    if (frame->format() == PixelFormat::Rgba8)
    {
        ImgResampler::Result resized;
        if (!ImgResampler::DownscaleRgba8(frame->pixels()->data(), frame->stride(), frame->width(), frame->height(),
                                          fitted.width, fitted.height, ImgResampler::AlphaMode::Straight, &resized))
        {
            return frame;
        }
        // ImgResampler outputs premultiplied alpha; restore straight alpha for ImageFrame::PixelFormat::Rgba8.
        for (std::size_t i = 0; i < resized.pixels.size(); i += 4)
        {
            const int alpha = resized.pixels[i + 3];
            if (alpha == 0)
            {
                resized.pixels[i] = resized.pixels[i + 1] = resized.pixels[i + 2] = 0;
            }
            else if (alpha < 255)
            {
                for (std::size_t c = i; c < i + 3; ++c)
                {
                    resized.pixels[c] = static_cast<std::uint8_t>(std::min(255, (resized.pixels[c] * 255 + alpha / 2) / alpha));
                }
            }
        }
        auto pixels = std::make_shared<ImageFrame::PixelBuffer>(std::move(resized.pixels));
        auto created =
            ImageFrame::Create(fitted.width, fitted.height, resized.stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
        if (created)
        {
            created->SetSourceSize(frame->source_width(), frame->source_height());
            return created;
        }
        return frame;
    }
    return frame;
}

std::optional<ImageFrame> DecodeJpeg(const unsigned char* data, std::size_t size, CmykFallback fallback,
                                     ImageSize target)
{
    ImgJPEGDecoder decoder;
    if (!decoder.Initialize(data, size))
    {
        return std::nullopt;
    }

    const auto orientation = exif::GetOrientation(decoder.exif_data(), decoder.exif_size());
    const bool transpose = orientation >= 5;
    const int source_width = transpose ? decoder.height() : decoder.width();
    const int source_height = transpose ? decoder.width() : decoder.height();
    const auto scale = SelectJpegScale(decoder.width(), decoder.height(), target, transpose);
    if (!decoder.ConfigureOutput(scale.num, scale.denom, decoder.is_cmyk()))
    {
        return std::nullopt;
    }

    const int width = decoder.output_width();
    const int height = decoder.output_height();
    constexpr int kMaxPixels = 64 * 1024 * 1024;
    if (width > kMaxPixels / height)
    {
        return std::nullopt;
    }

    const bool cmyk = decoder.is_cmyk();
    const bool gray = decoder.is_grayscale();
    const bool invert = cmyk && !decoder.has_inverted_cmyk();
    const auto& icc = decoder.icc_profile();
    const auto format = cmyk ? TYPE_CMYK_8_REV : gray ? TYPE_GRAY_8 : TYPE_BGR_8;
    auto transform = CreateSrgbTransform(icc.data(), icc.size(), format);
    if (cmyk && !transform && fallback)
    {
        transform = fallback();
    }
    if (!transform && (cmyk || !icc.empty()))
    {
        return std::nullopt;
    }

    const int stride = width * (cmyk ? 4 : 3);
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(static_cast<std::size_t>(stride) * height);
    if (!decoder.Decode(pixels->data(), stride, false))
    {
        return std::nullopt;
    }
    if (transform)
    {
        // Stage one row so the smaller BGR output can reuse the CMYK allocation.
        ImageFrame::PixelBuffer row(stride);
        for (int y = 0; y < height; ++y)
        {
            const auto* source = pixels->data() + static_cast<std::size_t>(y) * stride;
            if (gray)
            {
                // libjpeg expands grayscale into three identical channels.
                for (int x = 0; x < width; ++x)
                {
                    row[x] = source[3 * x];
                }
            }
            else if (invert)
            {
                // Normalize conventional CMYK to the Adobe-reversed samples used by TYPE_CMYK_8_REV.
                for (int x = 0; x < stride; ++x)
                {
                    row[x] = static_cast<std::uint8_t>(255 - source[x]);
                }
            }
            else
            {
                std::memcpy(row.data(), source, stride);
            }
            cmsDoTransform(transform.get(), row.data(), pixels->data() + static_cast<std::size_t>(y) * width * 3, width);
        }
        pixels->resize(static_cast<std::size_t>(width) * height * 3);
    }

    const int output_width = transpose ? height : width;
    const int output_height = transpose ? width : height;
    if (orientation > 1)
    {
        const bool flip_x = orientation == 2 || orientation == 3 || orientation == 6 || orientation == 7;
        const bool flip_y = orientation == 3 || orientation == 4 || orientation == 7 || orientation == 8;
        auto oriented = std::make_shared<ImageFrame::PixelBuffer>(pixels->size());
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const int u = transpose ? y : x;
                const int v = transpose ? x : y;
                const int dx = flip_x ? output_width - 1 - u : u;
                const int dy = flip_y ? output_height - 1 - v : v;
                std::memcpy(oriented->data() + (static_cast<std::size_t>(dy) * output_width + dx) * 3,
                            pixels->data() + (static_cast<std::size_t>(y) * width + x) * 3, 3);
            }
        }
        pixels = std::move(oriented);
    }
    auto frame = ImageFrame::Create(output_width, output_height, static_cast<std::size_t>(output_width) * 3,
                                    PixelFormat::Bgr8, RowOrder::TopDown, pixels);
    if (frame)
    {
        frame->SetSourceSize(source_width, source_height);
    }
    return FitFrame(std::move(frame), target);
}

#ifdef __linux__
std::optional<ImageFrame> DecodePixbuf(const void* data, std::size_t size)
{
    if (size > G_MAXSSIZE)
    {
        return std::nullopt;
    }
    g_autoptr(GInputStream) stream = g_memory_input_stream_new_from_data(data, size, nullptr);
    g_autoptr(GdkPixbuf) image = gdk_pixbuf_new_from_stream(stream, nullptr, nullptr);
    if (!image)
    {
        return std::nullopt;
    }
    const int width = gdk_pixbuf_get_width(image);
    const int height = gdk_pixbuf_get_height(image);
    if (width <= 0 || height <= 0 || width > (64 * 1024 * 1024) / height)
    {
        return std::nullopt;
    }

    const auto stride = static_cast<std::size_t>(width) * 4;
    auto pixels = std::make_shared<ImageFrame::PixelBuffer>(stride * height);
    const auto* source = gdk_pixbuf_read_pixels(image);
    const auto pitch = static_cast<std::size_t>(gdk_pixbuf_get_rowstride(image));
    const bool alpha = gdk_pixbuf_get_has_alpha(image);
    for (int y = 0; y < height; ++y)
    {
        auto* row = pixels->data() + y * stride;
        const auto* input = source + y * pitch;
        if (alpha)
        {
            std::memcpy(row, input, stride);
            continue;
        }
        for (int x = 0; x < width; ++x)
        {
            std::memcpy(row + 4 * x, input + 3 * x, 3);
            row[4 * x + 3] = 255;
        }
    }
    return ImageFrame::Create(width, height, stride, PixelFormat::Rgba8, RowOrder::TopDown, pixels);
}
#endif

std::optional<ImageFrame> DecodeFrame(const void* data, std::size_t size, CmykFallback fallback, ImageSize target)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    if (bytes && size >= 2 && bytes[0] == 0xff && bytes[1] == 0xd8)
    {
        return DecodeJpeg(bytes, size, fallback, target);
    }
    if (bytes && size >= 12 && std::memcmp(bytes + 4, "ftyp", 4) == 0)
    {
        return FitFrame(DecodeHeif(data, size), target);
    }
#ifdef __linux__
    if (bytes && size >= 6 &&
        (!std::memcmp(bytes, "BM", 2) || !std::memcmp(bytes, "GIF87a", 6) || !std::memcmp(bytes, "GIF89a", 6) ||
         !std::memcmp(bytes, "II*\0", 4) || !std::memcmp(bytes, "MM\0*", 4) || !std::memcmp(bytes, "\0\0\1\0", 4)))
    {
        return FitFrame(DecodePixbuf(data, size), target);
    }
#endif
    return FitFrame(DecodePng(data, size), target);
}
} // namespace

Result<ImageFrame> DecodeImage(const void* data, std::size_t size, CmykFallback fallback, ImageSize target)
{
    if (!data || !size)
    {
        return Result<ImageFrame>::Failure(
            {ErrorDomain::Decoder, ErrorCode::InvalidArgument, 0, "No image data."});
    }
    auto frame = DecodeFrame(data, size, fallback, target);
    if (!frame)
    {
        return Result<ImageFrame>::Failure(
            {ErrorDomain::Decoder, ErrorCode::DecodeFailed, 0, "Invalid, unsupported or oversized image."});
    }
    return Result<ImageFrame>::Success(std::move(*frame));
}
