#pragma once

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string_view>

namespace itch {

// Nanoseconds since midnight, New York time.
using TimestampNs = std::uint64_t;

// A text field of N characters, kept as sent: left-justified and padded with spaces.
template <std::size_t N>
struct Alpha {
  std::array<char, N> raw{};

  // The text without the padding. It points into this object, so it must not outlive it.
  constexpr std::string_view view() const noexcept {
    std::size_t size = N;
    while (size > 0 && raw[size - 1] == ' ') {
      --size;
    }
    return {raw.data(), size};
  }

  friend constexpr auto operator<=>(const Alpha&, const Alpha&) = default;
};

template <std::size_t N>
std::ostream& operator<<(std::ostream& out, const Alpha<N>& text) {
  return out << text.view();
}

}  // namespace itch
