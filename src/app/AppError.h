#pragma once

#include <cstdint>
#include <string>

enum class ErrorDomain
{
    None,
    Application,
    FileSystem,
    Decoder,
    ColorManagement,
    Platform
};

enum class ErrorCode
{
    None,
    InvalidArgument,
    NotFound,
    AccessDenied,
    UnsupportedFormat,
    DecodeFailed,
    IoFailure,
    Cancelled
};

struct AppError
{
    ErrorDomain domain{ErrorDomain::None};
    ErrorCode code{ErrorCode::None};
    std::int64_t native_code{};
    std::string message;
};
