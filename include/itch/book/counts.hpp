#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "itch/records.hpp"

namespace itch::book {

// How often each kind of violation happened in each part of the day.
class ViolationCounts {
 public:
  // The values of ViolationRecord::session, in the order of the day. 0 is before any system event.
  static constexpr std::string_view kSessions{"\0OSQMEC", 7};
  // The values of ViolationRecord::kind.
  static constexpr std::array kKinds = {ViolationKind::kUnknownOrder, ViolationKind::kTooManyShares,
                                        ViolationKind::kWrongStock, ViolationKind::kCrossedBook,
                                        ViolationKind::kDuplicateOrder};
  // Continuous trading: from the start of market hours to their end.
  static constexpr char kContinuousSession = 'Q';

  // An unknown session counts as "before any system event", so nothing is ever left out.
  constexpr void add(const ViolationRecord& violation) noexcept {
    Cell& cell = cells_[index(violation.kind)][index(violation.session)];
    ++(violation.explained != 0 ? cell.explained : cell.unexplained);
  }

  constexpr std::uint64_t explained(ViolationKind kind, char session) const noexcept {
    return cells_[index(kind)][index(session)].explained;
  }
  constexpr std::uint64_t unexplained(ViolationKind kind, char session) const noexcept {
    return cells_[index(kind)][index(session)].unexplained;
  }

  // All kinds together, in continuous trading. A correct replay of a whole day gives 0.
  constexpr std::uint64_t unexplained_in_continuous_session() const noexcept {
    std::uint64_t sum = 0;
    for (const ViolationKind kind : kKinds) {
      sum += unexplained(kind, kContinuousSession);
    }
    return sum;
  }

 private:
  struct Cell {
    std::uint64_t explained = 0;
    std::uint64_t unexplained = 0;
  };

  static constexpr std::size_t index(ViolationKind kind) noexcept {
    return static_cast<std::size_t>(kind) - 1;
  }
  static constexpr std::size_t index(char session) noexcept {
    const std::size_t found = kSessions.find(session);
    return found == std::string_view::npos ? 0 : found;
  }

  std::array<std::array<Cell, kSessions.size()>, kKinds.size()> cells_{};
};

// What the books counted from the start of the stream until now.
struct BookCounts {
  std::uint64_t orders_added = 0;    // by A, F and the new half of U
  std::uint64_t orders_removed = 0;  // by D, the old half of U, and E, C or X down to no shares
  std::uint64_t orders_resting = 0;  // still in a book. Always orders_added - orders_removed
  // Adds and replaces that can't rest in a book, because they have no shares or their side is
  // neither B nor S.
  std::uint64_t orders_refused = 0;
  // How often the best bid of a stock became equal to its best ask. That isn't a violation.
  std::uint64_t locked_books = 0;
  ViolationCounts violations;
};

}  // namespace itch::book
