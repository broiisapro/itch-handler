#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>

namespace itch {

// Prices stay whole numbers in the feed's own units, so they compare and add up exactly. There is
// no conversion to a floating-point number on purpose.

// Price(4) in the specification: four decimals are implied, so 1234500 is 123.4500.
// The feed never sends more than 200,000.0000.
struct Price4 {
  static constexpr std::size_t kDecimals = 4;
  std::uint32_t raw = 0;
  friend constexpr auto operator<=>(const Price4&, const Price4&) = default;
};

// Price(8) in the specification: eight implied decimals. Only the MWCB decline levels use it.
struct Price8 {
  static constexpr std::size_t kDecimals = 8;
  std::uint64_t raw = 0;
  friend constexpr auto operator<=>(const Price8&, const Price8&) = default;
};

namespace detail {

inline std::string fixed_point_text(std::uint64_t raw, std::size_t decimals) {
  std::string text = std::to_string(raw);
  if (text.size() <= decimals) {
    text.insert(0, decimals + 1 - text.size(), '0');
  }
  text.insert(text.size() - decimals, 1, '.');
  return text;
}

}  // namespace detail

// For printing, always with every decimal: "123.4500".
inline std::string to_string(Price4 price) {
  return detail::fixed_point_text(price.raw, Price4::kDecimals);
}
inline std::string to_string(Price8 price) {
  return detail::fixed_point_text(price.raw, Price8::kDecimals);
}
inline std::ostream& operator<<(std::ostream& out, Price4 price) { return out << to_string(price); }
inline std::ostream& operator<<(std::ostream& out, Price8 price) { return out << to_string(price); }

}  // namespace itch
