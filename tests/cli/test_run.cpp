#include <fcntl.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "itch/book/counts.hpp"
#include "itch/handler.hpp"
#include "itch_cli/run.hpp"
#include "itchgen/writer.hpp"

namespace {

namespace fs = std::filesystem;

// Stands in for the books: an order count and one quote for each add.
template <class Sink>
class CountingBooks : public itch::NullHandler {
 public:
  explicit CountingBooks(Sink& sink) : sink_(sink) {}
  using NullHandler::on;
  void on(const itch::AddOrder& m, const itch::MessageContext& context) {
    ++counts_.orders_added;
    sink_.on_quote({.ts = m.timestamp, .seq = context.sequence, .locate = m.stock_locate});
  }
  const itch::book::BookCounts& counts() const { return counts_; }
  std::string find_problem() const { return ""; }

 private:
  Sink& sink_;
  itch::book::BookCounts counts_;
};

// Books whose counts don't add up at the end.
template <class Sink>
class BrokenBooks : public CountingBooks<Sink> {
 public:
  using CountingBooks<Sink>::CountingBooks;
  std::string find_problem() const { return "3 orders added, 1 resting, none removed"; }
};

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
      itch::cli::run<CountingBooks>(static_cast<int>(argv.size()), argv.data(), out, err);
  return {code, out.str(), err.str()};
}

std::string contents(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

class Command : public ::testing::Test {
 protected:
  static constexpr int kAdds = 2000;

  void SetUp() override {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = fs::path(::testing::TempDir()) /
           (std::string("itch-run-") + test->name() + "-" + std::to_string(::getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    day_ = (dir_ / "day.gz").string();
    write_day(day_, itchgen::Compression::kGzip);
  }
  void TearDown() override { fs::remove_all(dir_); }

  static void write_day(const std::string& path, itchgen::Compression compression) {
    itchgen::StreamWriter stream(path, compression);
    itch::StockDirectory directory;
    directory.stock_locate = 1;
    directory.stock.raw = {'A', 'B', 'C', ' ', ' ', ' ', ' ', ' '};
    stream.write(directory);
    for (int i = 0; i < kAdds; ++i) {
      itch::AddOrder add;
      add.stock_locate = 1;
      add.timestamp = 34'200'000'000'000U + static_cast<std::uint64_t>(i);
      add.order_reference_number = static_cast<std::uint64_t>(i) * 7919U;
      add.stock = directory.stock;
      stream.write(add);
    }
    stream.close();
  }

  std::string out(const char* name = "out") const { return (dir_ / name).string(); }
  std::string summary(const char* name = "out") const {
    return contents(dir_ / name / "summary.json");
  }

  fs::path dir_;
  std::string day_;
};

TEST_F(Command, ReplaysAWholeStream) {
  const Result result = itch_command({"replay", day_, "--out", out(), "--summary"});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_NE(result.out.find("  A  2000\n"), std::string::npos) << result.out;
  EXPECT_EQ(result.out.find("truncated"), std::string::npos) << result.out;
  EXPECT_NE(summary().find("\"truncated\": false"), std::string::npos);
  EXPECT_NE(summary().find("\"messages_read\": 2001"), std::string::npos);
  EXPECT_EQ(fs::file_size(dir_ / "out" / "tob.bin"), 16U + 2000U * 48U);
}

TEST_F(Command, ACutStreamStopsCleanly) {
  fs::resize_file(day_, fs::file_size(day_) / 2);
  const Result result = itch_command({"replay", day_, "--out", out()});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out, "truncated stream: stopped cleanly\n");
  EXPECT_NE(summary().find("\"truncated\": true"), std::string::npos);
}

TEST_F(Command, DamagedDataFailsAndLeavesNoSummary) {
  std::fstream file(day_, std::ios::binary | std::ios::in | std::ios::out);
  file.seekg(-8, std::ios::end);  // the checksum at the end of the gzip stream
  const auto byte = static_cast<char>(file.get() ^ 0xFF);
  file.seekp(-8, std::ios::end);
  file.put(byte);
  file.close();

  const Result result = itch_command({"replay", day_, "--out", out()});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("damaged"), std::string::npos) << result.err;
  EXPECT_FALSE(fs::exists(dir_ / "out" / "summary.json"));
}

TEST_F(Command, StandardInputGivesTheSameFolderAsTheFile) {
  ASSERT_EQ(itch_command({"replay", day_, "--out", out("file")}).code, 0);

  const int saved = dup(STDIN_FILENO);
  const int input = open(day_.c_str(), O_RDONLY);
  ASSERT_GE(input, 0);
  dup2(input, STDIN_FILENO);
  const Result result = itch_command({"replay", "-", "--out", out("stdin")});
  dup2(saved, STDIN_FILENO);
  close(input);
  close(saved);

  ASSERT_EQ(result.code, 0) << result.err;
  for (const char* name :
       {"tob.bin", "trades.bin", "symbols.bin", "violations.bin", "summary.json"}) {
    EXPECT_EQ(contents(dir_ / "file" / name), contents(dir_ / "stdin" / name)) << name;
  }
}

TEST_F(Command, PlainAndGzippedInputGiveTheSameFolder) {
  const std::string plain = (dir_ / "day.itch").string();
  write_day(plain, itchgen::Compression::kNone);
  ASSERT_EQ(itch_command({"replay", day_, "--out", out("gz")}).code, 0);
  ASSERT_EQ(itch_command({"replay", plain, "--out", out("plain")}).code, 0);
  EXPECT_EQ(summary("gz"), summary("plain"));
  EXPECT_EQ(contents(dir_ / "gz" / "tob.bin"), contents(dir_ / "plain" / "tob.bin"));
}

TEST_F(Command, MaxMessagesIsNotACutStream) {
  const Result result = itch_command({"replay", day_, "--out", out(), "--max-messages", "10"});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out, "");
  EXPECT_NE(summary().find("\"messages_read\": 10,"), std::string::npos);
}

TEST_F(Command, AFileWithNoWholeMessageIsRefused) {
  // Text, nothing at all, and zeros, which read as the marker that ends a stream.
  for (const std::string& content :
       {std::string("hello, this is not ITCH\n"), std::string(), std::string(64, '\0')}) {
    const fs::path file = dir_ / "not-itch";
    std::ofstream(file, std::ios::binary) << content;
    const Result result = itch_command({"replay", file.string(), "--out", out()});
    EXPECT_EQ(result.code, 1) << content;
    EXPECT_EQ(result.err, "itch: no whole message in " + file.string() +
                              ": not an ITCH file, or cut off at the very start\n");
    EXPECT_EQ(result.out, "");
    EXPECT_FALSE(fs::exists(dir_ / "out" / "summary.json"));
  }
}

TEST_F(Command, AStreamCutOffAfterSomeMessagesStillSucceeds) {
  const std::string plain = (dir_ / "day.bin").string();
  write_day(plain, itchgen::Compression::kNone);
  fs::resize_file(plain, fs::file_size(plain) / 2);
  const Result result = itch_command({"replay", plain, "--out", out()});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out, "truncated stream: stopped cleanly\n");
  EXPECT_NE(summary().find("\"truncated\": true"), std::string::npos);
}

// The first message is read before --until leaves it out, so the file is known to hold one.
TEST_F(Command, AnUntilBeforeTheFirstMessageIsNotAnEmptyFile) {
  const Result result = itch_command({"replay", day_, "--out", out(), "--until", "00:00"});
  EXPECT_EQ(result.code, 0) << result.err;
}

// Long enough to be read in several blocks, so that a second thread has something to run ahead on.
TEST_F(Command, EveryWayOfReadingGivesTheSameFiles) {
  const std::string big = (dir_ / "big.gz").string();
  {
    itchgen::StreamWriter stream(big, itchgen::Compression::kGzip);
    itch::AddOrder add;
    add.stock_locate = 1;
    for (std::uint64_t i = 1; i <= 100'000; ++i) {
      add.timestamp = 34'200'000'000'000U + i;
      add.order_reference_number = i * 7919U;
      stream.write(add);
    }
    stream.close();
  }
  ASSERT_EQ(itch_command({"replay", big, "--out", out("plain")}).code, 0);
  for (const char* threads : {"1", "2"}) {
    for (const char* inflate : {"zlib", "zlib-ng"}) {
      const Result result =
          itch_command({"replay", big, "--out", out(), "--threads", threads, "--inflate", inflate});
      ASSERT_EQ(result.code, 0) << result.err;
      for (const char* file :
           {"tob.bin", "trades.bin", "symbols.bin", "violations.bin", "summary.json"}) {
        EXPECT_EQ(contents(dir_ / "out" / file), contents(dir_ / "plain" / file))
            << threads << ' ' << inflate << ' ' << file;
      }
    }
  }
}

TEST_F(Command, NamesThatAreNotInTheStreamAreSaid) {
  const Result result =
      itch_command({"replay", day_, "--out", out(), "--symbols", "NOPE,ABC,abc,NOPE"});
  EXPECT_EQ(result.code, 0);
  // Each name once, on one line. Names are matched exactly, so "abc" is not "ABC".
  EXPECT_EQ(result.err, "itch: no directory message for: NOPE, abc\n");
  EXPECT_EQ(fs::file_size(dir_ / "out" / "tob.bin"), 16U + 2000U * 48U);
}

TEST_F(Command, NothingIsSaidWhenEveryNameIsThere) {
  EXPECT_EQ(itch_command({"replay", day_, "--out", out(), "--symbols", "ABC"}).err, "");
  EXPECT_EQ(itch_command({"replay", day_, "--out", out()}).err, "");
}

TEST_F(Command, BooksThatDoNotAddUpFailAndLeaveNoSummary) {
  const std::string folder = out();
  const std::vector<const char*> argv = {"itch", "replay", day_.c_str(), "--out", folder.c_str()};
  std::ostringstream out_text;
  std::ostringstream err;
  EXPECT_EQ(itch::cli::run<BrokenBooks>(static_cast<int>(argv.size()), argv.data(), out_text, err),
            1);
  EXPECT_EQ(err.str(), "itch: the books don't add up: 3 orders added, 1 resting, none removed\n");
  EXPECT_FALSE(fs::exists(dir_ / "out" / "summary.json"));
}

TEST_F(Command, AMissingInputFails) {
  const Result result = itch_command({"replay", (dir_ / "none.gz").string(), "--out", out()});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("none.gz"), std::string::npos) << result.err;
  EXPECT_FALSE(fs::exists(dir_ / "out"));
}

TEST_F(Command, AnUnusableOutputFolderFails) {
  const Result result = itch_command({"replay", day_, "--out", day_ + "/below-a-file"});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("below-a-file"), std::string::npos) << result.err;
}

TEST_F(Command, WrongUsageExitsWithTwo) {
  EXPECT_EQ(itch_command({}).code, 2);
  EXPECT_EQ(itch_command({"replay", day_}).code, 2);
  EXPECT_EQ(itch_command({"replay", day_, "--out", out(), "--from", "x"}).code, 2);
  EXPECT_EQ(itch_command({"nonsense"}).code, 2);
}

TEST_F(Command, HelpIsNotAFailure) {
  const Result result = itch_command({"replay", "--help"});
  EXPECT_EQ(result.code, 0);
  EXPECT_NE(result.out.find("--max-messages"), std::string::npos) << result.out;
}

}  // namespace
