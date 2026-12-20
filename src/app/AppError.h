#pragma once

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

struct AppError
{
    ErrorDomain domain{ErrorDomain::None};
    int code{};
    std::string message;
};
