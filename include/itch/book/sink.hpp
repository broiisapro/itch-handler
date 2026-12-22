#pragma once

#include <concepts>

#include "itch/records.hpp"

namespace itch::book {

// Where the books send what they find out. While the books handle one message they make these
// calls, each with a finished record that can be written to its file as it is:
//
//   void on_trade(const TradeRecord&)
//       for E and C when the order is known, and for every P, Q and B
//   void on_quote(const TopOfBookRecord&)
//       at most once per message, when the best bid or ask of a stock changed in price or size
//   void on_violation(const ViolationRecord&)
//       for each thing that is wrong, so one message can cause several
//
// Calls of one kind come in the order of the stream: `seq` never goes down. Don't rely on the order
// of calls of different kinds for the same message. The record is only valid during the call.
//
// Whatever these functions throw goes through the books to the caller of `on`. The books can't be
// used after that.
template <class S>
concept Sink = requires(S& sink, const TradeRecord& trade, const TopOfBookRecord& quote,
                        const ViolationRecord& violation) {
  { sink.on_trade(trade) } -> std::same_as<void>;
  { sink.on_quote(quote) } -> std::same_as<void>;
  { sink.on_violation(violation) } -> std::same_as<void>;
};

// Ignores everything. Derive from it to use only some of the calls.
struct NullSink {
  void on_trade(const TradeRecord&) {}
  void on_quote(const TopOfBookRecord&) {}
  void on_violation(const ViolationRecord&) {}
};

static_assert(Sink<NullSink>);

}  // namespace itch::book
