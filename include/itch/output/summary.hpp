#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>

#include "itch/records.hpp"

namespace itch::output {

// What summary.json holds: counts of the whole stream, and nothing that differs between two runs
// over the same input.
struct Summary {
  struct Violations {
    std::uint64_t explained = 0;
    std::uint64_t unexplained = 0;
  };

  bool truncated = false;  // the stream was cut off
  std::uint64_t bytes_read = 0;
  std::uint64_t messages_read = 0;
  std::array<std::uint64_t, 256> messages_by_type{};  // indexed by the type character
  std::uint64_t unknown_messages = 0;
  std::uint64_t malformed_messages = 0;
  std::uint64_t stocks = 0;
  std::uint64_t orders_added = 0;
  std::uint64_t orders_removed = 0;
  std::uint64_t orders_resting = 0;
  std::uint64_t orders_refused = 0;  // adds without shares or a valid side, never in a book
  std::uint64_t locked_books = 0;    // times a book became locked: best bid equal to best ask
  std::map<std::pair<ViolationKind, char>, Violations> violations;  // by kind and session

  // For one message of a type that is in the specification.
  void count(char type) { ++messages_by_type[static_cast<unsigned char>(type)]; }

  void add_violation(const ViolationRecord& record) {
    Violations& counts = violations[{record.kind, record.session}];
    ++(record.explained != 0 ? counts.explained : counts.unexplained);
  }
};

// The text of summary.json. The keys always come in the same order, and every message type of the
// specification is listed, also when it never came.
std::string to_json(const Summary& summary);

}  // namespace itch::output
