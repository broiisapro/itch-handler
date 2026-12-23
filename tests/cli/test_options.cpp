#include <gtest/gtest.h>

#include <CLI/CLI.hpp>
#include <initializer_list>
#include <string>
#include <vector>

#include "itch_cli/options.hpp"

namespace {

using itch::cli::ReplayOptions;

ReplayOptions parse(std::initializer_list<std::string> arguments) {
  CLI::App app;
  ReplayOptions options;
  itch::cli::add_replay_command(app, options);
  std::vector<std::string> reversed(std::rbegin(arguments), std::rend(arguments));
  app.parse(reversed);  // CLI11 takes a vector back to front
  return options;
}

constexpr itch::TimestampNs kMinute = 60'000'000'000;

TEST(Options, InputAndOutputAlone) {
  const ReplayOptions options = parse({"replay", "day.gz", "--out", "there"});
  EXPECT_EQ(options.input, "day.gz");
  EXPECT_EQ(options.out, "there");
  EXPECT_TRUE(options.symbols.empty());
  EXPECT_FALSE(options.from);
  EXPECT_FALSE(options.until);
  EXPECT_FALSE(options.max_messages);
  EXPECT_FALSE(options.summary);
}

TEST(Options, DashMeansStandardInput) {
  EXPECT_EQ(parse({"replay", "-", "--out", "o"}).input, "-");
}

TEST(Options, EveryOption) {
  const ReplayOptions options =
      parse({"replay", "day.gz", "--out", "o", "--symbols", "AAPL,BRK.A", "--from", "09:30",
             "--until", "16:00", "--max-messages", "5000000000", "--summary", "--threads", "2",
             "--inflate", "zlib-ng"});
  EXPECT_EQ(options.symbols, (std::vector<std::string>{"AAPL", "BRK.A"}));
  EXPECT_EQ(options.from, (9 * 60 + 30) * kMinute);
  EXPECT_EQ(options.until, 16 * 60 * kMinute);
  EXPECT_EQ(options.max_messages, 5'000'000'000U);
  EXPECT_TRUE(options.summary);
  EXPECT_EQ(options.reader.threads, 2U);
  EXPECT_EQ(options.reader.inflate, itch::feed::Inflate::kZlibNg);
}

TEST(Options, WrongUsageIsRefused) {
  const std::initializer_list<std::initializer_list<std::string>> wrong = {
      {},
      {"replay"},
      {"replay", "day.gz"},
      {"replay", "--out", "o"},
      {"replay", "day.gz", "--out", "o", "--from", "9:30"},
      {"replay", "day.gz", "--out", "o", "--from", "24:00"},
      {"replay", "day.gz", "--out", "o", "--until", "12:60"},
      {"replay", "day.gz", "--out", "o", "--until", "noon"},
      {"replay", "day.gz", "--out", "o", "--from", "10:00", "--until", "10:00"},
      {"replay", "day.gz", "--out", "o", "--max-messages", "0"},
      {"replay", "day.gz", "--out", "o", "--max-messages", "-1"},
      {"replay", "day.gz", "--out", "o", "--symbols", "TOOLONGNAME"},
      {"replay", "day.gz", "--out", "o", "--symbols", "AAPL,"},
      {"replay", "day.gz", "--out", "o", "--nonsense"},
      {"replay", "day.gz", "--out", "o", "--threads", "0"},
      {"replay", "day.gz", "--out", "o", "--threads", "3"},
      {"replay", "day.gz", "--out", "o", "--inflate", "gzip"},
  };
  for (const auto& arguments : wrong) {
    std::string line;
    for (const std::string& argument : arguments) {
      line += argument + " ";
    }
    EXPECT_THROW(parse(arguments), CLI::ParseError) << line;
  }
}

}  // namespace
