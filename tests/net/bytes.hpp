#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

using Bytes = std::vector<std::byte>;
using Messages = std::vector<std::pair<std::uint64_t, Bytes>>;  // sequence number, message

inline Bytes text(std::string_view characters) {
  Bytes result(characters.size());
  std::ranges::transform(characters, result.begin(),
                         [](char c) { return static_cast<std::byte>(c); });
  return result;
}

template <class Range>
Bytes copy(const Range& range) {
  return Bytes(range.begin(), range.end());
}
