#pragma once

#include <cstddef>
#include <cstdint>

namespace CachePolicy
{
inline constexpr std::size_t kDefaultWorkers = 2;
inline constexpr std::uint64_t kFreeSpaceReserve = 500ULL * 1024 * 1024;

inline constexpr bool Fits(std::uint64_t available, std::uint64_t bytes, std::uint64_t reserve = kFreeSpaceReserve)
{
    return available > reserve && bytes <= available - reserve;
}
} // namespace CachePolicy
