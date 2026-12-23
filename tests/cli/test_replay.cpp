#include <gtest/gtest.h>
#include <unistd.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "itch/book/counts.hpp"
#include "itch/handler.hpp"
#include "itch_cli/replay.hpp"
#include "itch_cli/report.hpp"

namespace {

namespace fs = std::filesystem;

using itch::cli::ReplayOptions;
using itch::output::OutputWriter;
using itch::output::Summary;

constexpr itch::TimestampNs kHour = 3'600'000'000'000;

// Stands in for the books: one record for each of three messages, whatever they say.
template <class Sink>
class FakeBooks : public itch::NullHandler {
 public:
  explicit FakeBooks(Sink& sink) : sink_(sink) {}
  using NullHandler::on;

  void on(const itch::AddOrder& m, const itch::MessageContext& context) {
    ++counts_.orders_added;
    ++counts_.orders_resting;
    sink_.on_quote(
        {.ts = m.timestamp, .seq = context.sequence, .bid_size = 1, .locate = m.stock_locate});
  }
  void on(const itch::OrderExecuted& m, const itch::MessageContext& context) {
    sink_.on_trade({.ts = m.timestamp, .seq = context.sequence, .locate = m.stock_locate});
  }
  void on(const itch::OrderDelete& m, const itch::MessageContext& context) {
    const itch::ViolationRecord violation{.ts = m.timestamp,
                                          .seq = context.sequence,
                                          .locate = m.stock_locate,
                                          .kind = itch::ViolationKind::kUnknownOrder,
                                          .session = 'Q'};
    counts_.violations.add(violation);
    sink_.on_violation(violation);
  }

  const itch::book::BookCounts& counts() const { return counts_; }

 private:
  Sink& sink_;
  itch::book::BookCounts counts_;
};

using Replay = itch::cli::Replay<FakeBooks>;
static_assert(itch::Handler<Replay>);

itch::StockDirectory directory(std::uint16_t locate, std::string_view name) {
  itch::StockDirectory message;
  message.stock_locate = locate;
  message.timestamp = 3 * kHour;
  message.stock.raw.fill(' ');
  std::memcpy(message.stock.raw.data(), name.data(), name.size());
  return message;
}

template <class Message>
Message at(itch::TimestampNs ts, std::uint16_t locate) {
  Message message;
  message.timestamp = ts;
  message.stock_locate = locate;
  return message;
}

// Two stocks. For each: an add before 10:00, then an execution and a bad delete after it.
void play(Replay& replay) {
  std::uint64_t sequence = 0;
  const auto send = [&](const auto& message) {
    if (!replay.done()) {
      replay.on(message, itch::MessageContext{++sequence});
    }
  };
  send(directory(1, "AAPL"));
  send(directory(2, "MSFT"));
  send(at<itch::AddOrder>(9 * kHour, 1));
  send(at<itch::AddOrder>(9 * kHour, 2));
  send(at<itch::OrderExecuted>(10 * kHour, 1));
  send(at<itch::OrderExecuted>(10 * kHour, 2));
  send(at<itch::OrderDelete>(11 * kHour, 1));
  send(at<itch::OrderDelete>(11 * kHour, 2));
}

class CliReplay : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = fs::path(::testing::TempDir()) /
           (std::string("itch-replay-") + test->name() + "-" + std::to_string(::getpid()));
    fs::remove_all(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }

  // Plays the day above and writes the folder.
  Summary run(const ReplayOptions& options, const fs::path& folder) {
    OutputWriter writer(folder);
    Replay replay(options, writer);
    play(replay);
    const Summary summary = replay.summary(false);
    EXPECT_TRUE(writer.finish(summary)) << writer.error();
    return summary;
  }
  Summary run(const ReplayOptions& options) { return run(options, dir_); }

  // The locate codes of the records in one file, in order.
  template <class Record>
  std::vector<int> locates(const char* name) const {
    std::ifstream in(dir_ / name, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    std::vector<int> found;
    for (std::size_t at = sizeof(itch::FileHeader); at + sizeof(Record) <= bytes.size();
         at += sizeof(Record)) {
      Record record;
      std::memcpy(&record, bytes.data() + at, sizeof record);
      found.push_back(record.locate);
    }
    return found;
  }
  std::vector<int> quotes() const { return locates<itch::TopOfBookRecord>("tob.bin"); }
  std::vector<int> trades() const { return locates<itch::TradeRecord>("trades.bin"); }
  std::vector<int> symbols() const { return locates<itch::SymbolRecord>("symbols.bin"); }
  std::vector<int> violations() const { return locates<itch::ViolationRecord>("violations.bin"); }

  fs::path dir_;
};

using Locates = std::vector<int>;

TEST_F(CliReplay, WithoutOptionsEverythingIsWritten) {
  const Summary summary = run({});
  EXPECT_EQ(symbols(), (Locates{1, 2}));
  EXPECT_EQ(quotes(), (Locates{1, 2}));
  EXPECT_EQ(trades(), (Locates{1, 2}));
  EXPECT_EQ(violations(), (Locates{1, 2}));

  EXPECT_EQ(summary.messages_read, 8U);
  EXPECT_EQ(summary.messages_by_type['R'], 2U);
  EXPECT_EQ(summary.messages_by_type['A'], 2U);
  // each message with the 2 bytes of its length
  EXPECT_EQ(summary.bytes_read, 2U * (39 + 36 + 31 + 19) + 8U * 2);
  EXPECT_EQ(summary.stocks, 2U);
  EXPECT_EQ(summary.orders_added, 2U);
  EXPECT_EQ(summary.orders_resting, 2U);
  ASSERT_EQ(summary.violations.size(), 1U);
  EXPECT_EQ(summary.violations.at({itch::ViolationKind::kUnknownOrder, 'Q'}).unexplained, 2U);
}

TEST_F(CliReplay, SymbolsLimitWhatIsWrittenAndNotWhatTheBooksSee) {
  const Summary summary = run({.symbols = {"MSFT"}});
  EXPECT_EQ(symbols(), (Locates{2}));
  EXPECT_EQ(quotes(), (Locates{2}));
  EXPECT_EQ(trades(), (Locates{2}));
  EXPECT_EQ(violations(), (Locates{2}));
  EXPECT_EQ(summary.stocks, 2U);
  EXPECT_EQ(summary.orders_added, 2U);
  EXPECT_EQ(summary.messages_read, 8U);
}

TEST_F(CliReplay, FromLimitsWhatIsWrittenAndKeepsTheNames) {
  const Summary summary = run({.from = 10 * kHour});
  EXPECT_EQ(symbols(), (Locates{1, 2}));
  EXPECT_EQ(quotes(), Locates{});
  EXPECT_EQ(trades(), (Locates{1, 2}));  // exactly at the time counts
  EXPECT_EQ(violations(), (Locates{1, 2}));
  EXPECT_EQ(summary.orders_added, 2U);
}

TEST_F(CliReplay, UntilStopsBeforeTheFirstMessageAtThatTime) {
  const Summary summary = run({.until = 10 * kHour});
  EXPECT_EQ(quotes(), (Locates{1, 2}));
  EXPECT_EQ(trades(), Locates{});
  EXPECT_EQ(summary.messages_read, 4U);
  EXPECT_FALSE(summary.truncated);
}

TEST_F(CliReplay, MaxMessagesStopsAfterThatMany) {
  const Summary summary = run({.max_messages = 3});
  EXPECT_EQ(quotes(), (Locates{1}));
  EXPECT_EQ(summary.messages_read, 3U);
}

TEST_F(CliReplay, UnknownAndMalformedMessagesAreCounted) {
  OutputWriter writer(dir_);
  Replay replay({.max_messages = 2}, writer);
  const std::array<std::byte, 5> body{std::byte{'z'}};
  replay.on_unknown('z', body, {1});
  EXPECT_FALSE(replay.done());
  replay.on_malformed('A', body, {2});
  EXPECT_TRUE(replay.done());
  const Summary summary = replay.summary(false);
  EXPECT_EQ(summary.messages_read, 2U);
  EXPECT_EQ(summary.unknown_messages, 1U);
  EXPECT_EQ(summary.malformed_messages, 1U);
  EXPECT_EQ(summary.messages_by_type['A'], 0U);
  EXPECT_EQ(summary.bytes_read, 14U);
}

TEST_F(CliReplay, TwoRunsGiveIdenticalFolders) {
  run({.symbols = {"AAPL"}}, dir_ / "one");
  run({.symbols = {"AAPL"}}, dir_ / "two");
  int files = 0;
  for (const auto& entry : fs::directory_iterator(dir_ / "one")) {
    std::ifstream one(entry.path(), std::ios::binary);
    std::ifstream two(dir_ / "two" / entry.path().filename(), std::ios::binary);
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(one), {}),
              std::string(std::istreambuf_iterator<char>(two), {}))
        << entry.path();
    ++files;
  }
  EXPECT_EQ(files, 5);
}

TEST(Report, SaysTheExactLinesOthersRead) {
  Summary summary;
  summary.count('A');
  summary.messages_read = 1;
  summary.truncated = true;
  std::ostringstream out;
  itch::cli::report(out, summary, 0, true);
  const std::string text = out.str();
  EXPECT_NE(text.find("truncated stream: stopped cleanly\n"), std::string::npos) << text;
  EXPECT_NE(text.find("unexplained invariant violations (continuous session): 0\n"),
            std::string::npos)
      << text;
  EXPECT_NE(text.find("  A  1\n"), std::string::npos) << text;
}

TEST(Report, WithoutSummaryOnlyACutStreamIsMentioned) {
  Summary summary;
  std::ostringstream quiet;
  itch::cli::report(quiet, summary, 3, false);
  EXPECT_EQ(quiet.str(), "");
  summary.truncated = true;
  std::ostringstream cut;
  itch::cli::report(cut, summary, 3, false);
  EXPECT_EQ(cut.str(), "truncated stream: stopped cleanly\n");
}

}  // namespace
