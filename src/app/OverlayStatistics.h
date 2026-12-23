#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

namespace OverlayStatistics
{
inline unsigned Percent(std::size_t value, std::size_t total)
{
    if (!total)
    {
        return 0;
    }
    return value >= total ? 100 : static_cast<unsigned>(100.0L * value / total);
}

inline std::size_t TargetTotal(std::size_t found, std::size_t ready, std::size_t loading, std::size_t queued,
                               std::size_t failed)
{
    // Enumeration can be ahead of the preload queue, and a cache can contain earlier selections.
    return (std::max)(found, ready + loading + queued + failed);
}

inline std::string AverageMilliseconds(std::uint64_t microseconds, std::uint64_t samples, bool french)
{
    const auto tenths = samples ? static_cast<std::uint64_t>(microseconds / (100.0L * samples) + 0.5L) : 0;
    return std::to_string(tenths / 10) + (french ? ',' : '.') + std::to_string(tenths % 10);
}

inline std::string Seconds(unsigned milliseconds, bool french)
{
    // Keep the exact 125 ms steps without rounding 0.125 to 0.12.
    auto fraction = std::to_string(1000 + milliseconds % 1000).substr(1);
    if (fraction.back() == '0')
    {
        fraction.pop_back();
    }
    return std::to_string(milliseconds / 1000) + (french ? ',' : '.') + fraction;
}
} // namespace OverlayStatistics
