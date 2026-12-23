// `itch dump`: the expected lines here are written by hand from the values put into the stream.
#include <gtest/gtest.h>
#include <unistd.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <sstream>
#include <string>
#include <vector>

#include "itch/book/book_builder.hpp"
#include "itch/messages.hpp"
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

// One of each kind of value: numbers, one character, padded text and both price sizes.
void write_day(itchgen::StreamWriter& stream) {
  itch::StockDirectory directory;
  directory.stock_locate = 7;
  directory.tracking_number = 2;
  directory.timestamp = 14'400'000'000'000;
  directory.stock.raw = {'B', 'R', 'K', '.', 'A', ' ', ' ', ' '};
  directory.market_category = 'Q';
  directory.round_lot_size = 100;
  directory.round_lots_only = 'N';
  directory.issue_classification = 'C';
  directory.issue_sub_type.raw = {'Z', ' '};
  directory.authenticity = 'P';
  directory.etp_leverage_factor = 0;
  stream.write(directory);

  itch::MwcbDeclineLevel levels;
  levels.timestamp = 14'400'000'000'001;
  levels.level_1.raw = 300'000'000'000;
  levels.level_2.raw = 280'000'000'000;
  levels.level_3.raw = 1;
  stream.write(levels);

  itch::AddOrder add;
  add.stock_locate = 7;
  add.timestamp = 34'200'000'000'000;
  add.order_reference_number = 18'446'744'073'709'551'615U;
  add.buy_sell_indicator = 'B';
  add.shares = 4'294'967'295U;
  add.stock = directory.stock;
  add.price.raw = 3'396'800'000;
  stream.write(add);

  itch::OrderExecuted executed;
  executed.stock_locate = 7;
  executed.timestamp = 34'200'000'000'001;
  executed.order_reference_number = 10;
  executed.executed_shares = 25;
  executed.match_number = 77;
  stream.write(executed);

  itch::OrderDelete gone;
  gone.stock_locate = 7;
  gone.timestamp = 34'200'000'000'002;
  gone.order_reference_number = 10;
  stream.write(gone);
}

constexpr const char* kStock =
    "seq=1 type=R stock_locate=7 tracking_number=2 timestamp=14400000000000 stock=BRK.A "
    "market_category=Q financial_status_indicator= round_lot_size=100 round_lots_only=N "
    "issue_classification=C issue_sub_type=Z authenticity=P short_sale_threshold_indicator= "
    "ipo_flag= luld_reference_price_tier= etp_flag= etp_leverage_factor=0 inverse_indicator=\n";
constexpr const char* kLevels =
    "seq=2 type=V stock_locate=0 tracking_number=0 timestamp=14400000000001 level_1=300000000000 "
    "level_2=280000000000 level_3=1\n";
constexpr const char* kAdd =
    "seq=3 type=A stock_locate=7 tracking_number=0 timestamp=34200000000000 "
    "order_reference_number=18446744073709551615 buy_sell_indicator=B shares=4294967295 "
    "stock=BRK.A price=3396800000\n";
constexpr const char* kExecuted =
    "seq=4 type=E stock_locate=7 tracking_number=0 timestamp=34200000000001 "
    "order_reference_number=10 executed_shares=25 match_number=77\n";
constexpr const char* kDelete =
    "seq=5 type=D stock_locate=7 tracking_number=0 timestamp=34200000000002 "
    "order_reference_number=10\n";

class Dump : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = fs::path(::testing::TempDir()) /
           (std::string("itch-dump-") + test->name() + "-" + std::to_string(::getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    day_ = (dir_ / "day.gz").string();
    itchgen::StreamWriter stream(day_, itchgen::Compression::kGzip);
    write_day(stream);
    stream.close();
  }
  void TearDown() override { fs::remove_all(dir_); }

  fs::path dir_;
  std::string day_;
};

TEST_F(Dump, EveryMessageAsOneLine) {
  const Result result = itch_command({"dump", day_});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out, std::string(kStock) + kLevels + kAdd + kExecuted + kDelete);
  EXPECT_EQ(result.err, "");
}

// The numbers stay those of the whole stream, so a line can be found again.
TEST_F(Dump, OnlyTheTypesAskedFor) {
  const Result result = itch_command({"dump", day_, "--types", "A,E,D"});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out, std::string(kAdd) + kExecuted + kDelete);
}

TEST_F(Dump, UnknownAndMalformedMessagesAndOddBytesStayOnOneLine) {
  const std::string odd = (dir_ / "odd.gz").string();
  {
    itchgen::StreamWriter stream(odd, itchgen::Compression::kGzip);
    const std::array<std::byte, 3> unknown{std::byte{'z'}, std::byte{1}, std::byte{2}};
    stream.write_message(unknown);
    const std::array<std::byte, 2> short_delete{std::byte{'D'}, std::byte{0}};
    stream.write_message(short_delete);
    const std::array<std::byte, 1> unprintable{std::byte{'\n'}};
    stream.write_message(unprintable);
    itch::AddOrder add;
    add.buy_sell_indicator = '\n';
    add.stock.raw = {'A', ' ', '\\', '\0', ' ', ' ', ' ', ' '};
    stream.write(add);
    stream.close();
  }
  const Result result = itch_command({"dump", odd});
  EXPECT_EQ(result.code, 0) << result.err;
  EXPECT_EQ(result.out,
            "seq=1 type=z unknown_bytes=3\n"
            "seq=2 type=D malformed_bytes=2\n"
            "seq=3 type=\\x0a unknown_bytes=1\n"
            "seq=4 type=A stock_locate=0 tracking_number=0 timestamp=0 order_reference_number=0 "
            "buy_sell_indicator=\\x0a shares=0 stock=A\\x20\\x5c\\x00 price=0\n");
  EXPECT_EQ(itch_command({"dump", odd, "--types", "D"}).out, "seq=2 type=D malformed_bytes=2\n");
}

// The notes go to stderr, so that stdout holds nothing but the dump.
TEST_F(Dump, ACutStreamIsSaidOnStderr) {
  const std::string plain = (dir_ / "day.bin").string();
  {
    itchgen::StreamWriter stream(plain, itchgen::Compression::kNone);
    write_day(stream);
    stream.close();
  }
  fs::resize_file(plain, fs::file_size(plain) - 1);
  const Result result = itch_command({"dump", plain});
  EXPECT_EQ(result.code, 0);
  EXPECT_EQ(result.out, std::string(kStock) + kLevels + kAdd + kExecuted);
  EXPECT_EQ(result.err, "truncated stream: stopped cleanly\n");
}

TEST_F(Dump, AFileThatIsNotThereOrNotItchFails) {
  EXPECT_EQ(itch_command({"dump", (dir_ / "none").string()}).code, 1);
  const std::string empty = (dir_ / "empty").string();
  std::ofstream{empty};
  const Result result = itch_command({"dump", empty});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("no whole message"), std::string::npos) << result.err;
}

TEST_F(Dump, AnOutputThatCannotBeWrittenFails) {
  std::ostringstream out;
  std::ostringstream err;
  out.setstate(std::ios::badbit);
  const std::array<const char*, 3> argv{"itch", "dump", day_.c_str()};
  EXPECT_EQ(itch::cli::run<itch::book::BookBuilder>(3, argv.data(), out, err), 1);
  EXPECT_NE(err.str().find("cannot write"), std::string::npos) << err.str();
}

TEST_F(Dump, WrongUsageExitsWithTwo) {
  EXPECT_EQ(itch_command({"dump"}).code, 2);
  for (const char* types : {"", "A,", "AE", "a", "A,z"}) {
    EXPECT_EQ(itch_command({"dump", day_, "--types", types}).code, 2) << types;
  }
}

}  // namespace
