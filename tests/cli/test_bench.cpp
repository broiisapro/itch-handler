#include <gtest/gtest.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "itch/book/book_builder.hpp"
#include "itch_cli/bench.hpp"
#include "itch_cli/run.hpp"
#include "itchgen/writer.hpp"

namespace {

namespace fs = std::filesystem;

struct Result {
  int code = 0;
  std::string out;
  std::string err;
};

Result itch_command(const std::vector<std::string>& arguments) {
  std::vector<const char*> argv = {"itch"};
  for (const std::string& argument : arguments) {
    argv.push_back(argument.c_str());
  }
  std::ostringstream out;
  std::ostringstream err;
  const int code =
      itch::cli::run<itch::book::BookBuilder>(static_cast<int>(argv.size()), argv.data(), out, err);
  return {code, out.str(), err.str()};
}

bool has_line(const std::string& text, const std::string& pattern) {
  std::istringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    if (std::regex_match(line, std::regex(pattern))) {
      return true;
    }
  }
  return false;
}

// A directory entry, then orders that are added and deleted again: 1 + 2 * kOrders messages.
class Bench : public ::testing::Test {
 protected:
  static constexpr int kOrders = 5000;
  static constexpr const char* kMessages = "10001";

  void SetUp() override {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = fs::path(::testing::TempDir()) /
           (std::string("itch-bench-") + test->name() + "-" + std::to_string(::getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    day_ = (dir_ / "day.gz").string();
    itchgen::StreamWriter stream(day_, itchgen::Compression::kGzip);
    itch::StockDirectory directory;
    directory.stock_locate = 1;
    directory.stock.raw = {'A', 'B', 'C', ' ', ' ', ' ', ' ', ' '};
    stream.write(directory);
    for (int i = 0; i < kOrders; ++i) {
      itch::AddOrder add;
      add.stock_locate = 1;
      add.order_reference_number = static_cast<std::uint64_t>(i) + 1;
      add.buy_sell_indicator = 'B';
      add.shares = 100;
      add.price = {1'000'000};
      add.stock = directory.stock;
      stream.write(add);
      itch::OrderDelete remove;
      remove.stock_locate = 1;
      remove.order_reference_number = add.order_reference_number;
      stream.write(remove);
    }
    stream.close();
  }
  void TearDown() override { fs::remove_all(dir_); }

  fs::path dir_;
  std::string day_;
};

TEST(Median, OfOddAndEvenCounts) {
  EXPECT_EQ(itch::cli::median({3.0, 1.0, 2.0}), 2.0);
  EXPECT_EQ(itch::cli::median({4.0, 1.0, 3.0, 2.0}), 2.5);
  EXPECT_EQ(itch::cli::median({7.0}), 7.0);
}

TEST_F(Bench, PrintsATableForEveryModeAsked) {
  const Result result =
      itch_command({"bench", "--input", day_, "--mode", "decode,book,e2e", "--repetitions", "3"});
  ASSERT_EQ(result.code, 0) << result.err;
  for (const char* label : {"machine: .+", "compiler: .+", "flags: .+", "commit: .+"}) {
    EXPECT_TRUE(has_line(result.out, label)) << label << '\n' << result.out;
  }
  const std::string number = R"( +[0-9]+\.[0-9]+)";
  const std::string figures = std::string(" +") + kMessages + number + number + number + number;
  // Only e2e reads the file, so only it has threads and a library.
  EXPECT_TRUE(has_line(result.out, "decode +- +-" + figures)) << result.out;
  EXPECT_TRUE(has_line(result.out, "book +- +-" + figures)) << result.out;
  EXPECT_TRUE(has_line(result.out, "e2e +1 +zlib" + figures)) << result.out;
  // every run is listed, for whoever wants the raw figures
  for (const std::string label : {"decode", "book", "e2e threads=1 inflate=zlib"}) {
    EXPECT_TRUE(has_line(result.out, label + ":" + number + number + number)) << result.out;
  }
}

TEST_F(Bench, EveryCombinationOfThreadsAndLibraryHasItsOwnRow) {
  const Result result =
      itch_command({"bench", "--input", day_, "--mode", "decode,e2e", "--repetitions", "2",
                    "--threads", "1,2", "--inflate", "zlib,zlib-ng"});
  ASSERT_EQ(result.code, 0) << result.err;
  const std::string number = R"( +[0-9]+\.[0-9]+)";
  for (const std::string threads : {"1", "2"}) {
    for (const std::string inflate : {"zlib", "zlib-ng"}) {
      EXPECT_TRUE(has_line(result.out, "e2e +" + threads + " +" + inflate + " +" + kMessages +
                                           number + number + number + number))
          << result.out;
      EXPECT_TRUE(has_line(
          result.out, "e2e threads=" + threads + " inflate=" + inflate + ":" + number + number))
          << result.out;
    }
  }
  // Decoding from memory doesn't depend on either, so it is measured once.
  EXPECT_EQ(result.out.find("decode "), result.out.rfind("decode ")) << result.out;
}

TEST_F(Bench, CountsAreTheOnesReplayAndStatsGive) {
  const std::string out = (dir_ / "out").string();
  ASSERT_EQ(itch_command({"replay", day_, "--out", out}).code, 0);
  std::ifstream file(dir_ / "out" / "summary.json");
  const std::string summary{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  EXPECT_NE(summary.find(std::string("\"messages_read\": ") + kMessages), std::string::npos);

  const Result stats = itch_command({"stats", day_});
  ASSERT_EQ(stats.code, 0) << stats.err;
  EXPECT_TRUE(has_line(stats.out, "  R  1")) << stats.out;
  EXPECT_TRUE(has_line(stats.out, "  A  5000")) << stats.out;
  EXPECT_TRUE(has_line(stats.out, "  D  5000")) << stats.out;
  EXPECT_TRUE(has_line(stats.out, std::string("messages read: ") + kMessages + " .*")) << stats.out;
}

TEST_F(Bench, MaxMessagesLimitsEveryMode) {
  const Result result = itch_command({"bench", "--input", day_, "--mode", "e2e,decode",
                                      "--repetitions", "1", "--max-messages", "100"});
  ASSERT_EQ(result.code, 0) << result.err;
  EXPECT_TRUE(has_line(result.out, "e2e +1 +zlib +100 .*")) << result.out;
  EXPECT_TRUE(has_line(result.out, "decode +- +- +100 .*")) << result.out;
  EXPECT_FALSE(has_line(result.out, "book +.*")) << result.out;
}

TEST_F(Bench, ACutStreamIsSaidToBeCut) {
  fs::resize_file(day_, fs::file_size(day_) / 2);
  const Result bench = itch_command({"bench", "--input", day_, "--repetitions", "1"});
  EXPECT_EQ(bench.code, 0) << bench.err;
  EXPECT_TRUE(has_line(bench.out, "truncated stream: stopped cleanly")) << bench.out;
  const Result stats = itch_command({"stats", day_});
  EXPECT_EQ(stats.code, 0) << stats.err;
  EXPECT_TRUE(has_line(stats.out, "truncated stream: stopped cleanly")) << stats.out;
}

TEST_F(Bench, AMissingOrEmptyInputFails) {
  const std::string none = (dir_ / "none.gz").string();
  EXPECT_EQ(itch_command({"bench", "--input", none}).code, 1);
  EXPECT_EQ(itch_command({"stats", none}).code, 1);
  const std::string empty = (dir_ / "empty").string();
  std::ofstream{empty};
  EXPECT_EQ(itch_command({"bench", "--input", empty}).code, 1);
}

TEST_F(Bench, WrongUsageExitsWithTwo) {
  EXPECT_EQ(itch_command({"bench"}).code, 2);
  EXPECT_EQ(itch_command({"bench", "--input", "-"}).code, 2);  // it is read more than once
  EXPECT_EQ(itch_command({"bench", "--input", day_, "--mode", "fast"}).code, 2);
  EXPECT_EQ(itch_command({"bench", "--input", day_, "--mode", "decode,"}).code, 2);
  EXPECT_EQ(itch_command({"bench", "--input", day_, "--repetitions", "0"}).code, 2);
  EXPECT_EQ(itch_command({"bench", "--input", day_, "--threads", "0"}).code, 2);
  EXPECT_EQ(itch_command({"bench", "--input", day_, "--threads", "1,3"}).code, 2);
  EXPECT_EQ(itch_command({"bench", "--input", day_, "--threads", "1,"}).code, 2);
  EXPECT_EQ(itch_command({"bench", "--input", day_, "--inflate", "zlib,gzip"}).code, 2);
  EXPECT_EQ(itch_command({"stats"}).code, 2);
}

}  // namespace
