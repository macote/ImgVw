#include "CmykProfile.h"

#include <cerrno>
#include <glib/gstdio.h>

extern "C" GResource* imgvw_get_resource();

namespace
{
char* ProfilePath()
{
    const auto* config = g_get_user_config_dir();
    if (!g_path_is_absolute(config))
    {
        return g_build_filename(g_get_home_dir(), ".config", "imgvw", "default.icc", nullptr);
    }
    return g_build_filename(config, "imgvw", "default.icc", nullptr);
}

GBytes* ReadProfile(GFile* file, GError** error)
{
    if (g_file_query_file_type(file, G_FILE_QUERY_INFO_NONE, nullptr) != G_FILE_TYPE_REGULAR)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "Select a regular ICC profile file.");
        return nullptr;
    }
    g_autoptr(GFileInputStream) stream = g_file_read(file, nullptr, error);
    if (!stream)
    {
        return nullptr;
    }
    g_autoptr(GByteArray) bytes = g_byte_array_new();
    guint8 chunk[65536];
    while (true)
    {
        const auto count = g_input_stream_read(G_INPUT_STREAM(stream), chunk, sizeof(chunk), nullptr, error);
        if (count < 0)
        {
            return nullptr;
        }
        if (count == 0)
        {
            return g_byte_array_free_to_bytes(g_steal_pointer(&bytes));
        }
        if (bytes->len + count > kMaxIccBytes)
        {
            g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "ICC profiles must be at most 16 MiB.");
            return nullptr;
        }
        g_byte_array_append(bytes, chunk, static_cast<guint>(count));
    }
}

IccTransform FromBytes(GBytes* bytes)
{
    return CreateSrgbTransform(g_bytes_get_data(bytes, nullptr), g_bytes_get_size(bytes), TYPE_CMYK_8_REV);
}
} // namespace

IccTransform LoadCmykFallback()
{
    g_autofree char* path = ProfilePath();
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_autoptr(GBytes) saved = ReadProfile(file, nullptr);
    if (saved)
    {
        auto transform = FromBytes(saved);
        if (transform)
        {
            return transform;
        }
    }
    auto bundled = LinuxColorProfiles{}.BundledCmykProfile();
    return bundled ? CreateSrgbTransform(bundled->data(), bundled->size(), TYPE_CMYK_8_REV) : IccTransform{};
}

bool SaveCmykProfile(GFile* file, GError** error)
{
    g_autoptr(GBytes) bytes = ReadProfile(file, error);
    if (!bytes)
    {
        return false;
    }
    if (!FromBytes(bytes))
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Choose a valid CMYK input or output profile.");
        return false;
    }
    g_autofree char* path = ProfilePath();
    g_autofree char* directory = g_path_get_dirname(path);
    if (g_mkdir_with_parents(directory, 0700) != 0)
    {
        const int code = errno;
        g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(code), g_strerror(code));
        return false;
    }
    return g_file_set_contents_full(path, static_cast<const char*>(g_bytes_get_data(bytes, nullptr)),
                                    g_bytes_get_size(bytes), G_FILE_SET_CONTENTS_CONSISTENT, 0600, error);
}

bool ResetCmykProfile(GError** error)
{
    g_autofree char* path = ProfilePath();
    if (g_unlink(path) == 0 || errno == ENOENT)
    {
        return true;
    }
    const int code = errno;
    g_set_error_literal(error, G_FILE_ERROR, g_file_error_from_errno(code), g_strerror(code));
    return false;
}

Result<PixelBufferLease> LinuxColorProfiles::BundledCmykProfile() const
{
    g_autoptr(GError) error = nullptr;
    auto* resource = g_resource_lookup_data(imgvw_get_resource(), "/io/github/macote/ImgVw/color/CGATS21_CRPC5.icc",
                                            G_RESOURCE_LOOKUP_FLAGS_NONE, &error);
    if (!resource)
    {
        return Result<PixelBufferLease>::Failure(
            {ErrorDomain::ColorManagement, ErrorCode::NotFound, error->code, error->message});
    }
    std::shared_ptr<GBytes> bytes(resource, g_bytes_unref);
    auto* data = static_cast<const std::uint8_t*>(g_bytes_get_data(bytes.get(), nullptr));
    return Result<PixelBufferLease>::Success({{bytes, data}, g_bytes_get_size(bytes.get())});
}

Result<void> LinuxColorProfiles::Save(const std::string& uri)
{
    g_autoptr(GFile) file = g_file_new_for_uri(uri.c_str());
    g_autoptr(GError) error = nullptr;
    if (!SaveCmykProfile(file, &error))
    {
        return Result<void>::Failure({ErrorDomain::ColorManagement, ErrorCode::IoFailure, error->code, error->message});
    }
    return Result<void>::Success();
}

Result<void> LinuxColorProfiles::Reset()
{
    g_autoptr(GError) error = nullptr;
    if (!ResetCmykProfile(&error))
    {
        return Result<void>::Failure({ErrorDomain::ColorManagement, ErrorCode::IoFailure, error->code, error->message});
    }
    return Result<void>::Success();
}
