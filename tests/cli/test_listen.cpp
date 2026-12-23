// `itch listen` against the real sender, running in this process.
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "itch/book/book_builder.hpp"
#include "itch/feed/reader.hpp"
#include "itch/messages.hpp"
#include "itch/net/publisher.hpp"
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

std::string contents(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Sends a file on two neighbouring ports, which is what `listen` expects, until it goes away.
class Sender {
 public:
  explicit Sender(const std::string& file) : reader_(file) {
    std::mt19937 random(std::random_device{}());
    std::uniform_int_distribution<std::uint16_t> ports(30'000, 60'000);
    for (int attempt = 0; !publisher_; ++attempt) {
      itch::net::PublisherOptions options;
      options.stream_port = ports(random);
      options.request_port = static_cast<std::uint16_t>(options.stream_port + 1);
      try {
        publisher_ = std::make_unique<itch::net::Publisher>(options, reader_);
      } catch (const std::system_error&) {
        if (attempt == 100) {
          throw;
        }
      }
    }
    thread_ = std::thread([this] { publisher_->run(); });
  }
  ~Sender() {
    publisher_->stop();
    thread_.join();
  }

  std::string url() const { return "udp://127.0.0.1:" + std::to_string(publisher_->stream_port()); }

 private:
  itch::feed::Reader reader_;
  std::unique_ptr<itch::net::Publisher> publisher_;
  std::thread thread_;
};

// A directory entry, then orders that are added, partly deleted: enough for some thousand packets.
class Listen : public ::testing::Test {
 protected:
  static constexpr std::uint64_t kOrders = 40'000;

  void SetUp() override {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = fs::path(::testing::TempDir()) /
           (std::string("itch-listen-") + test->name() + "-" + std::to_string(::getpid()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    day_ = (dir_ / "day.gz").string();
    itchgen::StreamWriter stream(day_, itchgen::Compression::kGzip);
    itch::StockDirectory directory;
    directory.stock_locate = 1;
    directory.stock.raw = {'A', 'B', 'C', ' ', ' ', ' ', ' ', ' '};
    stream.write(directory);
    for (std::uint64_t i = 1; i <= kOrders; ++i) {
      itch::AddOrder add;
      add.stock_locate = 1;
      add.timestamp = 34'200'000'000'000U + i;
      add.order_reference_number = i;
      add.buy_sell_indicator = 'B';
      add.shares = 100;
      add.stock = directory.stock;
      add.price.raw = static_cast<std::uint32_t>(10'000 + i % 100);
      stream.write(add);
      if (i % 2 == 0) {
        itch::OrderDelete gone;
        gone.stock_locate = 1;
        gone.timestamp = add.timestamp;
        gone.order_reference_number = i;
        stream.write(gone);
      }
    }
    stream.close();
  }
  void TearDown() override { fs::remove_all(dir_); }

  std::string folder(const char* name) const { return (dir_ / name).string(); }

  void expect_the_same_files(const char* one, const char* other) const {
    for (const char* file :
         {"tob.bin", "trades.bin", "symbols.bin", "violations.bin", "summary.json"}) {
      EXPECT_FALSE(contents(dir_ / one / file).empty()) << file;
      EXPECT_EQ(contents(dir_ / one / file), contents(dir_ / other / file)) << file;
    }
  }

  fs::path dir_;
  std::string day_;
};

TEST_F(Listen, WritesTheSameFilesAsReplayDespiteLostPackets) {
  ASSERT_EQ(itch_command({"replay", day_, "--out", folder("file")}).code, 0);
  const Sender sender(day_);
  const Result result =
      itch_command({"listen", "--mold", sender.url(), "--loss", "0.05", "--out", folder("udp")});
  ASSERT_EQ(result.code, 0) << result.err;
  // Something was lost and asked for again, or this test shows nothing.
  EXPECT_TRUE(std::regex_search(
      result.out, std::regex("received [0-9]+ packets: [1-9][0-9]* gaps filled by [1-9]")))
      << result.out;
  expect_the_same_files("file", "udp");
}

TEST_F(Listen, TakesTheSameOptionsAsReplayForWhatIsWritten) {
  const Sender sender(day_);
  const Result result =
      itch_command({"listen", "--mold", sender.url(), "--out", folder("udp"), "--max-messages",
                    "100", "--symbols", "ABC,NOPE", "--summary"});
  ASSERT_EQ(result.code, 0) << result.err;
  EXPECT_NE(result.out.find("messages read: 100 "), std::string::npos) << result.out;
  EXPECT_EQ(result.err, "itch: no directory message for: NOPE\n");
}

// Everything that carries messages is dropped, also what is sent again.
TEST_F(Listen, MessagesThatNeverComeFailAndAreNamed) {
  const Sender sender(day_);
  const Result result =
      itch_command({"listen", "--mold", sender.url(), "--loss", "1", "--out", folder("udp")});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("messages were lost"), std::string::npos) << result.err;
  EXPECT_TRUE(std::regex_search(result.err, std::regex("messages 1 to [0-9]+ never came")))
      << result.err;
  EXPECT_FALSE(fs::exists(dir_ / "udp" / "summary.json"));
  // Gaps that stayed open must not be called filled.
  EXPECT_TRUE(
      std::regex_search(result.out, std::regex("[1-9][0-9]* gaps found, [1-9][0-9]* requests")))
      << result.out;
  EXPECT_EQ(result.out.find("filled"), std::string::npos) << result.out;
}

// Stopping early leaves whatever was still missing further on, so nothing is claimed there either.
TEST_F(Listen, AnEarlyStopDoesNotSayTheGapsWereFilled) {
  const Sender sender(day_);
  const Result result = itch_command(
      {"listen", "--mold", sender.url(), "--out", folder("udp"), "--max-messages", "100"});
  ASSERT_EQ(result.code, 0) << result.err;
  EXPECT_NE(result.out.find(" gaps found, "), std::string::npos) << result.out;
  EXPECT_EQ(result.out.find("filled"), std::string::npos) << result.out;
}

TEST_F(Listen, NobodySendingFails) {
  // A port that was free a moment ago, and has nothing behind it now.
  std::string url;
  {
    const Sender sender(day_);
    url = sender.url();
  }
  const Result result = itch_command({"listen", "--mold", url, "--out", folder("udp")});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("nobody answered"), std::string::npos) << result.err;
  EXPECT_FALSE(fs::exists(dir_ / "udp" / "summary.json"));
}

TEST_F(Listen, AHostThatCannotBeFoundFails) {
  const Result result = itch_command(
      {"listen", "--mold", "udp://no.such.host.invalid:26400", "--out", folder("udp")});
  EXPECT_EQ(result.code, 1);
  EXPECT_NE(result.err.find("cannot listen"), std::string::npos) << result.err;
}

TEST_F(Listen, WrongUsageExitsWithTwo) {
  const std::string out = folder("udp");
  EXPECT_EQ(itch_command({"listen", "--out", out}).code, 2);
  EXPECT_EQ(itch_command({"listen", "--mold", "udp://127.0.0.1:26400"}).code, 2);
  for (const char* url : {"127.0.0.1:26400", "tcp://127.0.0.1:26400", "udp://:26400",
                          "udp://127.0.0.1", "udp://127.0.0.1:", "udp://127.0.0.1:0",
                          "udp://127.0.0.1:65535", "udp://127.0.0.1:+80", "udp://127.0.0.1:80x"}) {
    EXPECT_EQ(itch_command({"listen", "--mold", url, "--out", out}).code, 2) << url;
  }
  for (const char* loss : {"-0.1", "1.5", "some"}) {
    EXPECT_EQ(
        itch_command({"listen", "--mold", "udp://127.0.0.1:26400", "--out", out, "--loss", loss})
            .code,
        2)
        << loss;
  }
}

}  // namespace
