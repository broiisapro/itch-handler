#pragma once

#include <array>
#include <cstdint>

#include "itchgen/writer.hpp"

namespace itchgen {

// What write_day put into its stream, counted as it wrote. A replay of the stream should find the
// same.
struct DayCounts {
  std::uint64_t messages = 0;
  std::array<std::uint64_t, 256> by_type{};  // indexed by the type character
  std::uint64_t stocks = 0;
  std::uint64_t orders_added = 0;    // by A, F and the new half of U
  std::uint64_t orders_removed = 0;  // by D, the old half of U, and E, C or X down to no shares
  std::uint64_t orders_resting = 0;
  // Times a book was crossed while that is normal. It is never crossed otherwise, and never locked.
  std::uint64_t explained_crossed_books = 0;
};

// Writes a whole made-up trading day of 50 stocks, DAY01 to DAY50: the start of the day, orders
// before the open, an opening cross, continuous trading, one stock halted and reopened with a
// cross, a closing cross and the end of the day. The last ten stocks are quiet. Every type of
// message appears.
// The same seed gives the same bytes on every machine.
DayCounts write_day(std::uint64_t seed, StreamWriter& out);

}  // namespace itchgen
