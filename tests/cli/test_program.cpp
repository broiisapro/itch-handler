// The program with the real books, on a few messages whose outcome is worked out by hand.

#include <gtest/gtest.h>
#include <unistd.h>

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "itch/book/book_builder.hpp"
#include "itch_cli/run.hpp"
#include "itchgen/writer.hpp"

namespace {

namespace fs = std::filesystem;

template <class Record>
std::vector<Record> records(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  std::vector<Record> found;
  for (std::size_t at = sizeof(itch::FileHeader); at + sizeof(Record) <= bytes.size();
       at += sizeof(Record)) {
    Record record;
    std::memcpy(&record, bytes.data() + at, sizeof record);
    found.push_back(record);
  }
  return found;
}

TEST(Program, RebuildsABookAndWritesWhatHappened) {
  const fs::path dir =
      fs::path(::testing::TempDir()) / ("itch-program-" + std::to_string(::getpid()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string input = (dir / "few.gz").string();
  {
    itchgen::StreamWriter stream(input, itchgen::Compression::kGzip);
    itch::StockDirectory directory;
    directory.stock_locate = 1;
    directory.stock.raw = {'A', 'B', 'C', ' ', ' ', ' ', ' ', ' '};
    stream.write(directory);

    itch::SystemEvent open;
    open.timestamp = 34'200'000'000'000;
    open.event_code = 'Q';
    stream.write(open);

    itch::AddOrder buy;
    buy.stock_locate = 1;
    buy.timestamp = open.timestamp + 1;
    buy.order_reference_number = 10;
    buy.buy_sell_indicator = 'B';
    buy.shares = 300;
    buy.price = {1'000'000};
    buy.stock = directory.stock;
    stream.write(buy);

    itch::OrderExecuted executed;
    executed.stock_locate = 1;
    executed.timestamp = open.timestamp + 2;
    executed.order_reference_number = 10;
    executed.executed_shares = 100;
    executed.match_number = 77;
    stream.write(executed);

    itch::OrderDelete unknown;
    unknown.stock_locate = 1;
    unknown.timestamp = open.timestamp + 3;
    unknown.order_reference_number = 999;
    stream.write(unknown);
    stream.close();
  }

  const std::string out_dir = (dir / "out").string();
  const std::vector<const char*> argv = {"itch",  "replay",        input.c_str(),
                                         "--out", out_dir.c_str(), "--summary"};
  std::ostringstream out;
  std::ostringstream err;
  ASSERT_EQ(
      itch::cli::run<itch::book::BookBuilder>(static_cast<int>(argv.size()), argv.data(), out, err),
      0)
      << err.str();

  const auto quotes = records<itch::TopOfBookRecord>(dir / "out" / "tob.bin");
  ASSERT_EQ(quotes.size(), 2U);
  EXPECT_EQ(quotes[0].bid_px, 1'000'000U);
  EXPECT_EQ(quotes[0].bid_size, 300U);
  EXPECT_EQ(quotes[0].ask_size, 0U);
  EXPECT_EQ(quotes[1].bid_size, 200U);
  const auto trades = records<itch::TradeRecord>(dir / "out" / "trades.bin");
  ASSERT_EQ(trades.size(), 1U);
  EXPECT_EQ(trades[0].shares, 100U);
  EXPECT_EQ(trades[0].price, 1'000'000U);
  EXPECT_EQ(trades[0].match, 77U);
  const auto violations = records<itch::ViolationRecord>(dir / "out" / "violations.bin");
  ASSERT_EQ(violations.size(), 1U);
  EXPECT_EQ(violations[0].kind, itch::ViolationKind::kUnknownOrder);
  EXPECT_EQ(violations[0].order_ref, 999U);
  EXPECT_NE(out.str().find("unexplained invariant violations (continuous session): 1\n"),
            std::string::npos)
      << out.str();
  fs::remove_all(dir);
}

}  // namespace
