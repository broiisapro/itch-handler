#include <gtest/gtest.h>
#include <sys/resource.h>
#include <unistd.h>
#include <yaml-cpp/yaml.h>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "itch/output/summary.hpp"
#include "itch/output/writer.hpp"

namespace {

namespace fs = std::filesystem;

using itch::output::OutputWriter;
using itch::output::Summary;

// An empty folder of its own for each test, removed afterwards.
class Output : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = fs::path(::testing::TempDir()) /
           (std::string("itch-output-") + test->name() + "-" + std::to_string(::getpid()));
    fs::remove_all(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }

  fs::path dir_;
};

std::string contents(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  EXPECT_TRUE(in) << file;
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Reads a record file back, checking its header on the way.
template <class Record>
std::vector<Record> read_records(const fs::path& file) {
  const std::string bytes = contents(file);
  itch::FileHeader header;
  EXPECT_GE(bytes.size(), sizeof header);
  std::memcpy(&header, bytes.data(), sizeof header);
  EXPECT_EQ(header.magic, itch::FileHeader::kMagic);
  EXPECT_EQ(header.version, itch::FileHeader::kVersion);
  EXPECT_EQ(header.kind, Record::kKind);
  EXPECT_EQ(header.record_size, sizeof(Record));
  EXPECT_EQ((bytes.size() - sizeof header) % sizeof(Record), 0U);

  std::vector<Record> records((bytes.size() - sizeof header) / sizeof(Record));
  if (!records.empty()) {
    std::memcpy(records.data(), bytes.data() + sizeof header, records.size() * sizeof(Record));
  }
  return records;
}

// Enough records to fill the buffer several times over.
constexpr std::uint64_t kMany = 100'000;

void write_some(OutputWriter& writer) {
  for (std::uint64_t i = 0; i < kMany; ++i) {
    writer.write(itch::TopOfBookRecord{.ts = i, .seq = i + 1, .bid_size = 100, .locate = 7});
  }
  writer.write(
      itch::TradeRecord{.ts = 5, .match = 42, .shares = 300, .price = 12'345, .kind = 'E'});
  writer.write(
      itch::SymbolRecord{.locate = 7, .stock = {{'S', 'P', 'Y', ' ', ' ', ' ', ' ', ' '}}});
  writer.write(itch::ViolationRecord{
      .ts = 9, .order_ref = 77, .kind = itch::ViolationKind::kCrossedBook, .session = 'Q'});
}

TEST_F(Output, EveryRecordReadsBack) {
  OutputWriter writer(dir_);
  write_some(writer);
  ASSERT_TRUE(writer.finish(Summary{})) << writer.error();

  const auto tops = read_records<itch::TopOfBookRecord>(dir_ / "tob.bin");
  ASSERT_EQ(tops.size(), kMany);
  for (std::uint64_t i = 0; i < kMany; ++i) {
    ASSERT_EQ(tops[i].ts, i);
    ASSERT_EQ(tops[i].seq, i + 1);
  }
  const auto trades = read_records<itch::TradeRecord>(dir_ / "trades.bin");
  ASSERT_EQ(trades.size(), 1U);
  EXPECT_EQ(trades[0].match, 42U);
  EXPECT_EQ(trades[0].price, 12'345U);
  EXPECT_EQ(trades[0].kind, 'E');
  const auto symbols = read_records<itch::SymbolRecord>(dir_ / "symbols.bin");
  ASSERT_EQ(symbols.size(), 1U);
  EXPECT_EQ(symbols[0].stock.view(), "SPY");
  const auto violations = read_records<itch::ViolationRecord>(dir_ / "violations.bin");
  ASSERT_EQ(violations.size(), 1U);
  EXPECT_EQ(violations[0].order_ref, 77U);
}

TEST_F(Output, NoRecordsStillGivesFilesWithHeaders) {
  OutputWriter writer(dir_);
  ASSERT_TRUE(writer.finish(Summary{})) << writer.error();
  EXPECT_TRUE(read_records<itch::TopOfBookRecord>(dir_ / "tob.bin").empty());
  EXPECT_TRUE(read_records<itch::TradeRecord>(dir_ / "trades.bin").empty());
  EXPECT_TRUE(read_records<itch::SymbolRecord>(dir_ / "symbols.bin").empty());
  EXPECT_TRUE(read_records<itch::ViolationRecord>(dir_ / "violations.bin").empty());
}

TEST_F(Output, TwoRunsGiveTheSameBytes) {
  Summary summary;
  summary.count('A');
  for (const char* run : {"one", "two"}) {
    OutputWriter writer(dir_ / run);
    write_some(writer);
    ASSERT_TRUE(writer.finish(summary)) << writer.error();
  }
  for (const char* name :
       {"tob.bin", "trades.bin", "symbols.bin", "violations.bin", "summary.json"}) {
    EXPECT_EQ(contents(dir_ / "one" / name), contents(dir_ / "two" / name)) << name;
  }
}

TEST_F(Output, SummaryCountsReadBack) {
  Summary summary;
  summary.truncated = true;
  summary.bytes_read = 1000;
  summary.messages_read = 6;
  summary.count('A');
  summary.count('A');
  summary.count('h');
  summary.unknown_messages = 1;
  summary.malformed_messages = 2;
  summary.stocks = 3;
  summary.orders_added = 2;
  summary.orders_removed = 1;
  summary.orders_resting = 1;
  summary.orders_refused = 4;
  summary.locked_books = 1;
  const itch::ViolationRecord halted{
      .kind = itch::ViolationKind::kCrossedBook, .session = 'Q', .explained = 1};
  const itch::ViolationRecord unexplained{.kind = itch::ViolationKind::kCrossedBook,
                                          .session = 'Q'};
  const itch::ViolationRecord early{.kind = itch::ViolationKind::kUnknownOrder};
  summary.add_violation(halted);
  summary.add_violation(unexplained);
  summary.add_violation(unexplained);
  summary.add_violation(early);

  OutputWriter writer(dir_);
  ASSERT_TRUE(writer.finish(summary)) << writer.error();
  const YAML::Node json = YAML::LoadFile((dir_ / "summary.json").string());

  EXPECT_TRUE(json["truncated"].as<bool>());
  EXPECT_EQ(json["bytes_read"].as<int>(), 1000);
  EXPECT_EQ(json["messages_read"].as<int>(), 6);
  EXPECT_EQ(json["messages_by_type"].size(), 23U);
  EXPECT_EQ(json["messages_by_type"]["A"].as<int>(), 2);
  EXPECT_EQ(json["messages_by_type"]["h"].as<int>(), 1);
  EXPECT_EQ(json["messages_by_type"]["H"].as<int>(), 0);
  EXPECT_EQ(json["unknown_messages"].as<int>(), 1);
  EXPECT_EQ(json["malformed_messages"].as<int>(), 2);
  EXPECT_EQ(json["stocks"].as<int>(), 3);
  EXPECT_EQ(json["orders_added"].as<int>(), 2);
  EXPECT_EQ(json["orders_removed"].as<int>(), 1);
  EXPECT_EQ(json["orders_resting"].as<int>(), 1);
  EXPECT_EQ(json["orders_refused"].as<int>(), 4);
  EXPECT_EQ(json["locked_books"].as<int>(), 1);

  const YAML::Node violations = json["violations"];
  ASSERT_EQ(violations.size(), 2U);
  EXPECT_EQ(violations[0]["kind"].as<std::string>(), "unknown_order");
  EXPECT_EQ(violations[0]["session"].as<std::string>(), "none");
  EXPECT_EQ(violations[0]["unexplained"].as<int>(), 1);
  EXPECT_EQ(violations[1]["kind"].as<std::string>(), "crossed_book");
  EXPECT_EQ(violations[1]["session"].as<std::string>(), "Q");
  EXPECT_EQ(violations[1]["explained"].as<int>(), 1);
  EXPECT_EQ(violations[1]["unexplained"].as<int>(), 2);
}

// Makes writing past a small size fail, as a full disk would.
class SmallFilesOnly {
 public:
  explicit SmallFilesOnly(rlim_t bytes) {
    old_handler_ = std::signal(SIGXFSZ, SIG_IGN);  // so write() returns an error instead
    getrlimit(RLIMIT_FSIZE, &old_limit_);
    const rlimit limit{.rlim_cur = bytes, .rlim_max = old_limit_.rlim_max};
    setrlimit(RLIMIT_FSIZE, &limit);
  }
  ~SmallFilesOnly() {
    setrlimit(RLIMIT_FSIZE, &old_limit_);
    static_cast<void>(std::signal(SIGXFSZ, old_handler_));
  }
  SmallFilesOnly(const SmallFilesOnly&) = delete;
  SmallFilesOnly& operator=(const SmallFilesOnly&) = delete;

 private:
  rlimit old_limit_{};
  void (*old_handler_)(int) = nullptr;
};

TEST_F(Output, AFullDiskWhileWritingIsReported) {
  OutputWriter writer(dir_);
  bool finished = true;
  {
    const SmallFilesOnly limit(4096);
    write_some(writer);
    finished = writer.finish(Summary{});
  }
  EXPECT_FALSE(finished);
  EXPECT_NE(writer.error().find("tob.bin"), std::string::npos) << writer.error();
  EXPECT_FALSE(fs::exists(dir_ / "summary.json"));
}

// A few records stay in the buffer until the end, so this fails only when the file is closed.
TEST_F(Output, AFullDiskAtTheEndIsReported) {
  OutputWriter writer(dir_);
  bool finished = true;
  {
    const SmallFilesOnly limit(32);
    writer.write(itch::TradeRecord{});
    finished = writer.finish(Summary{});
  }
  EXPECT_FALSE(finished);
  EXPECT_NE(writer.error().find("trades.bin"), std::string::npos) << writer.error();
  EXPECT_FALSE(fs::exists(dir_ / "summary.json"));
}

TEST_F(Output, AFolderThatCannotBeMadeIsReported) {
  fs::create_directories(dir_);
  std::ofstream(dir_ / "file") << "not a folder";
  OutputWriter writer(dir_ / "file" / "out");
  EXPECT_FALSE(writer.error().empty());
  writer.write(itch::TradeRecord{});  // ignored, not a crash
  EXPECT_FALSE(writer.finish(Summary{}));
}

TEST_F(Output, AnOldSummaryDoesNotOutliveARunThatStops) {
  {
    ASSERT_TRUE(OutputWriter(dir_).finish(Summary{}));
  }
  ASSERT_TRUE(fs::exists(dir_ / "summary.json"));
  const OutputWriter stopped(dir_);  // never finished
  EXPECT_FALSE(fs::exists(dir_ / "summary.json"));
}

}  // namespace
