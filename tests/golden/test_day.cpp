// The made-up trading day, replayed by the `itch` program. What the replay counts must be what the
// generator says it wrote. The expected side comes only from the generator: the program is run
// from outside, and nothing here is linked with it.

#include <gtest/gtest.h>
#include <unistd.h>
#include <yaml-cpp/yaml.h>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "itchgen/day.hpp"

namespace {

std::string quoted(const std::filesystem::path& path) { return "\"" + path.string() + "\""; }

class ReplayOfADay : public testing::TestWithParam<std::uint64_t> {};

TEST_P(ReplayOfADay, FindsWhatTheGeneratorSaysItWrote) {
  // The process number keeps apart the runs of two builds that test at the same time.
  const std::filesystem::path folder =
      std::filesystem::path(testing::TempDir()) /
      ("golden_day_" + std::to_string(GetParam()) + "_" + std::to_string(::getpid()));
  std::filesystem::remove_all(folder);
  std::filesystem::create_directories(folder);

  itchgen::DayCounts wrote;
  {
    itchgen::StreamWriter out(folder / "day.itch.gz", itchgen::Compression::kGzip);
    wrote = itchgen::write_day(GetParam(), out);
  }
  const std::string command = quoted(ITCH_PROGRAM) + " replay " + quoted(folder / "day.itch.gz") +
                              " --out " + quoted(folder / "out") + " --summary > " +
                              quoted(folder / "said.txt");
  ASSERT_EQ(std::system(command.c_str()), 0) << command;

  std::ifstream in(folder / "said.txt");
  const std::string said{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  EXPECT_NE(said.find("unexplained invariant violations (continuous session): 0\n"),
            std::string::npos)
      << said;

  // summary.json is JSON, which a YAML reader takes too.
  const YAML::Node summary = YAML::LoadFile((folder / "out" / "summary.json").string());
  const auto count = [&](const char* name) { return summary[name].as<std::uint64_t>(); };
  EXPECT_FALSE(summary["truncated"].as<bool>());
  EXPECT_EQ(count("messages_read"), wrote.messages);
  EXPECT_EQ(count("unknown_messages"), 0U);
  EXPECT_EQ(count("malformed_messages"), 0U);
  EXPECT_EQ(count("stocks"), wrote.stocks);
  EXPECT_EQ(count("orders_added"), wrote.orders_added);
  EXPECT_EQ(count("orders_removed"), wrote.orders_removed);
  EXPECT_EQ(count("orders_resting"), wrote.orders_resting);
  EXPECT_EQ(count("orders_refused"), 0U);
  EXPECT_EQ(count("locked_books"), 0U);

  ASSERT_EQ(summary["messages_by_type"].size(), 23U);
  for (const auto& entry : summary["messages_by_type"]) {
    const auto type = static_cast<unsigned char>(entry.first.as<std::string>().at(0));
    EXPECT_EQ(entry.second.as<std::uint64_t>(), wrote.by_type[type]) << entry.first;
  }

  std::uint64_t explained = 0;
  for (const auto& violation : summary["violations"]) {
    EXPECT_EQ(violation["kind"].as<std::string>(), "crossed_book");
    EXPECT_EQ(violation["unexplained"].as<std::uint64_t>(), 0U);
    explained += violation["explained"].as<std::uint64_t>();
  }
  EXPECT_EQ(explained, wrote.explained_crossed_books);
  EXPECT_EQ(explained, 1U);
  std::filesystem::remove_all(folder);
}

INSTANTIATE_TEST_SUITE_P(Seeds, ReplayOfADay, testing::Values(1, 2, 3, 2019, 123'456'789));

}  // namespace
