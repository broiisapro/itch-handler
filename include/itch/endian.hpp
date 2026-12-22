#pragma once

#include <cstddef>
#include <cstdint>

namespace itch {

// Reads big-endian unsigned integers. `p` needs no alignment, and the caller makes sure that
// enough bytes follow it: 2, 4, 6 or 8.

constexpr std::uint16_t load_be16(const std::byte* p) noexcept {
  return static_cast<std::uint16_t>((std::to_integer<unsigned>(p[0]) << 8) |
                                    std::to_integer<unsigned>(p[1]));
}

constexpr std::uint32_t load_be32(const std::byte* p) noexcept {
  return (std::to_integer<std::uint32_t>(p[0]) << 24) |
         (std::to_integer<std::uint32_t>(p[1]) << 16) |
         (std::to_integer<std::uint32_t>(p[2]) << 8) | std::to_integer<std::uint32_t>(p[3]);
}

// The feed's timestamps are the only 6-byte integers. Written as 4 and then 2 bytes, this compiles
// to two reads. Clang turns 2 and then 4 into six.
constexpr std::uint64_t load_be48(const std::byte* p) noexcept {
  return (std::uint64_t{load_be32(p)} << 16) | load_be16(p + 4);
}

constexpr std::uint64_t load_be64(const std::byte* p) noexcept {
  return (std::uint64_t{load_be32(p)} << 32) | load_be32(p + 4);
}

}  // namespace itch
