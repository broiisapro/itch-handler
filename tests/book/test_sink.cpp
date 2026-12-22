#include <gtest/gtest.h>

#include <cstdint>

#include "itch/book/counts.hpp"
#include "itch/book/sink.hpp"

namespace {

using itch::ViolationKind;
using itch::book::ViolationCounts;

struct NoViolations {
  void on_trade(const itch::TradeRecord&) {}
  void on_quote(const itch::TopOfBookRecord&) {}
};
static_assert(!itch::book::Sink<NoViolations>);

struct OnlyQuotes : itch::book::NullSink {
  void on_quote(const itch::TopOfBookRecord& quote) { last = quote; }
  itch::TopOfBookRecord last;
};
static_assert(itch::book::Sink<OnlyQuotes>);

TEST(ViolationCounts, EveryKindSessionAndExplanationHasItsOwnCount) {
  ViolationCounts counts;
  std::uint64_t times = 0;
  for (const ViolationKind kind : ViolationCounts::kKinds) {
    for (const char session : ViolationCounts::kSessions) {
      for (const std::uint8_t explained : {std::uint8_t{0}, std::uint8_t{1}}) {
        ++times;
        for (std::uint64_t i = 0; i < times; ++i) {
          counts.add({.kind = kind, .session = session, .explained = explained});
        }
      }
    }
  }

  std::uint64_t expected = 0;
  for (const ViolationKind kind : ViolationCounts::kKinds) {
    for (const char session : ViolationCounts::kSessions) {
      EXPECT_EQ(counts.unexplained(kind, session), ++expected);
      EXPECT_EQ(counts.explained(kind, session), ++expected);
    }
  }
  EXPECT_EQ(expected, 5U * 7U * 2U);
}

TEST(ViolationCounts, OnlyUnexplainedOnesInMarketHoursCountAsContinuous) {
  ViolationCounts counts;
  counts.add({.kind = ViolationKind::kCrossedBook, .session = 'Q', .explained = 1});
  counts.add({.kind = ViolationKind::kUnknownOrder, .session = 'S', .explained = 0});
  counts.add({.kind = ViolationKind::kUnknownOrder, .session = 'M', .explained = 0});
  EXPECT_EQ(counts.unexplained_in_continuous_session(), 0U);

  for (const ViolationKind kind : ViolationCounts::kKinds) {
    counts.add({.kind = kind, .session = 'Q', .explained = 0});
  }
  EXPECT_EQ(counts.unexplained_in_continuous_session(), 5U);
}

TEST(ViolationCounts, UnknownSessionIsNotLost) {
  ViolationCounts counts;
  counts.add({.kind = ViolationKind::kWrongStock, .session = 'x', .explained = 0});
  EXPECT_EQ(counts.unexplained(ViolationKind::kWrongStock, '\0'), 1U);
}

}  // namespace
