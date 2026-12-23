#pragma once

#include <cstddef>
#include <string_view>

#include "itch/types.hpp"

namespace itchgen {

// Text as a message holds it: cut to the field, or padded with spaces.
template <std::size_t N>
itch::Alpha<N> alpha(std::string_view text) {
  itch::Alpha<N> out;
  out.raw.fill(' ');
  text.copy(out.raw.data(), N);
  return out;
}

}  // namespace itchgen
