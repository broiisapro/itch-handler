// Whole streams through the reader, the decoder and the books: the scenarios of tests/golden, whose
// results were worked out by hand, and a long made-up day.

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "itch/book/book_builder.hpp"
#include "itch/book/reconcile.hpp"
#include "itch/feed/replay.hpp"
#include "itchgen/random.hpp"
#include "itchgen/scenario.hpp"

namespace {

using itch::MessageContext;
using itch::book::BookBuilder;
using itch::book::BookCounts;
using itch::book::NullSink;

using Rows = std::vector<std::string>;

std::string text(char letter) { return letter == 0 ? "" : std::string(1, letter); }
std::string text(bool value) { return value ? "true" : "false"; }

std::string kind_text(itch::ViolationKind kind) {
  switch (kind) {
    case itch::ViolationKind::kUnknownOrder:
      return "unknown_order";
    case itch::ViolationKind::kTooManyShares:
      return "too_many_shares";
    case itch::ViolationKind::kWrongStock:
      return "wrong_stock";
    case itch::ViolationKind::kCrossedBook:
      return "crossed_book";
    case itch::ViolationKind::kDuplicateOrder:
      return "duplicate_order";
  }
  return "unknown kind";
}

// Writes the records as rows of the expected files. tests/golden/README.md describes them.
struct RowSink {
  template <class Record>
  std::string start(const Record& record) const {
    const auto name = names.find(record.locate);
    return std::to_string(record.ts) + "," + std::to_string(record.seq) + "," +
           std::to_string(record.locate) + "," + (name == names.end() ? "" : name->second) + ",";
  }
  static std::string side(std::uint32_t price, std::uint64_t size) {
    return (size == 0 ? "" : std::to_string(price)) + "," + std::to_string(size);
  }

  void on_quote(const itch::TopOfBookRecord& quote) {
    quotes.push_back(start(quote) + side(quote.bid_px, quote.bid_size) + "," +
                     side(quote.ask_px, quote.ask_size));
  }
  void on_trade(const itch::TradeRecord& trade) {
    trades.push_back(start(trade) + text(trade.kind) + "," + std::to_string(trade.match) + "," +
                     std::to_string(trade.shares) + "," +
                     (trade.kind == 'B' ? "" : std::to_string(trade.price)) + "," +
                     text(trade.side) + "," + text(trade.printable != 0) + "," +
                     text(trade.cross_type));
  }
  void on_violation(const itch::ViolationRecord& violation) {
    violations.push_back(start(violation) + std::to_string(violation.order_ref) + "," +
                         kind_text(violation.kind) + "," + text(violation.session) + "," +
                         text(violation.trading_state) + "," + text(violation.explained != 0));
  }

  std::map<std::uint16_t, std::string> names;
  Rows quotes;
  Rows trades;
  Rows violations;
};

// Passes everything on to the books and can leave out one delete, as a faulty program would.
struct Feed {
  template <class Message>
  void on(const Message& message, const MessageContext& context) {
    books.on(message, context);
  }
  void on(const itch::StockDirectory& message, const MessageContext&) {
    sink.names[message.stock_locate] = message.stock.view();
  }
  void on(const itch::OrderDelete& message, const MessageContext& context) {
    if (++deletes != skipped_delete) {
      books.on(message, context);
    }
  }

  void on_unknown(char type, std::span<const std::byte>, const MessageContext&) {
    ADD_FAILURE() << "unknown type " << type;
  }
  void on_malformed(char type, std::span<const std::byte>, const MessageContext&) {
    ADD_FAILURE() << "wrong length for type " << type;
  }

  RowSink sink;
  BookBuilder<RowSink> books{sink};
  std::uint64_t deletes = 0;
  std::uint64_t skipped_delete = 0;  // 0: none
};

std::string path(const std::string& name) { return std::string(ITCH_GOLDEN_DIR) + "/" + name; }

void replay_scenario(const std::string& name, Feed& feed) {
  const itchgen::Bytes stream = itchgen::read_scenario(path(name + ".yaml"));
  itch::feed::Reader reader(std::make_unique<itch::feed::MemorySource>(stream));
  EXPECT_EQ(itch::feed::replay(reader, feed).end, itch::feed::StreamEnd::kComplete);
}

Rows expected_rows(const std::string& file) {
  std::ifstream in(path(file));
  EXPECT_TRUE(in) << "no file " << file;
  std::string line;
  std::getline(in, line);  // the names of the columns
  Rows rows;
  while (std::getline(in, line)) {
    rows.push_back(line);
  }
  return rows;
}

std::vector<std::string> scenarios() {
  std::vector<std::string> names;
  for (const auto& entry : std::filesystem::directory_iterator(ITCH_GOLDEN_DIR)) {
    if (entry.is_directory() && entry.path().extension() == ".expected") {
      names.push_back(entry.path().stem().string());
    }
  }
  std::sort(names.begin(), names.end());
  return names;
}

class Scenario : public testing::TestWithParam<std::string> {};

TEST_P(Scenario, GivesTheExpectedRows) {
  Feed feed;
  replay_scenario(GetParam(), feed);
  EXPECT_EQ(feed.sink.quotes, expected_rows(GetParam() + ".expected/tob.csv"));
  EXPECT_EQ(feed.sink.trades, expected_rows(GetParam() + ".expected/trades.csv"));
  EXPECT_EQ(feed.sink.violations, expected_rows(GetParam() + ".expected/violations.csv"));
  EXPECT_EQ(feed.books.find_problem(), "");
}

INSTANTIATE_TEST_SUITE_P(Golden, Scenario, testing::ValuesIn(scenarios()),
                         [](const auto& info) { return info.param; });

TEST(Scenarios, AreAllFound) { EXPECT_GE(scenarios().size(), 12U); }

// The counts say what the messages asked for. Here one delete was counted but never reached the
// books, for each delete in turn.
TEST(Reconcile, OneSkippedDeleteIsNoticed) {
  std::uint64_t skipped = 0;
  for (const std::string& name : scenarios()) {
    Feed complete;
    replay_scenario(name, complete);
    for (std::uint64_t skip = 1; skip <= complete.deletes; ++skip) {
      Feed faulty;
      faulty.skipped_delete = skip;
      replay_scenario(name, faulty);
      if (faulty.books.counts().orders_removed == complete.books.counts().orders_removed) {
        continue;  // a delete of an order that isn't there changes nothing
      }
      ++skipped;
      EXPECT_NE(find_problem(complete.books.counts(), faulty.books.books()), "")
          << name << ", delete " << skip;
    }
  }
  EXPECT_GT(skipped, 0U);
}

TEST(Reconcile, SaysWhatDoesNotAddUp) {
  NullSink sink;
  BookBuilder books{sink};
  for (std::uint64_t reference = 1; reference <= 3; ++reference) {
    books.on(itch::AddOrder{.order_reference_number = reference,
                            .buy_sell_indicator = 'B',
                            .shares = 10,
                            .price = {100}},
             MessageContext{reference});
  }
  EXPECT_EQ(books.find_problem(), "");

  BookCounts counts = books.counts();
  counts.orders_removed = 1;
  EXPECT_EQ(find_problem(counts, books.books()),
            "3 orders added minus 1 removed leaves 2, but 3 rest in the books");
  counts.orders_removed = 4;
  EXPECT_EQ(find_problem(counts, books.books()), "4 orders removed, but only 3 added");
}

TEST(Reconcile, AMadeUpDayAddsUp) {
  const std::filesystem::path file =
      std::filesystem::temp_directory_path() / ("itch_book_day_" + std::to_string(getpid()));
  {
    itchgen::StreamWriter out(file, itchgen::Compression::kNone);
    itchgen::write_random({.messages = 300'000, .seed = 7, .stocks = 50}, out);
    out.close();
  }
  NullSink sink;
  BookBuilder books{sink};
  itch::feed::Reader reader(file.string());
  EXPECT_EQ(itch::feed::replay(reader, books).messages, 300'000U);
  std::filesystem::remove(file);

  EXPECT_EQ(books.find_problem(), "");
  const BookCounts counts = books.counts();
  EXPECT_GT(counts.orders_removed, 0U);
  EXPECT_GT(counts.orders_resting, 0U);
  EXPECT_EQ(counts.orders_refused, 0U);
  EXPECT_EQ(counts.locked_books, 0U);
  for (const itch::ViolationKind kind : itch::book::ViolationCounts::kKinds) {
    for (const char session : itch::book::ViolationCounts::kSessions) {
      EXPECT_EQ(counts.violations.explained(kind, session), 0U);
      EXPECT_EQ(counts.violations.unexplained(kind, session), 0U);
    }
  }
}

}  // namespace
