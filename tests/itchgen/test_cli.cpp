#include <gtest/gtest.h>
#include <zlib.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "itchgen/cli.hpp"
#include "itchgen/scenario.hpp"

namespace {

using itchgen::Bytes;

class Cli : public testing::Test {
 protected:
  void SetUp() override {
    const auto* test = testing::UnitTest::GetInstance()->current_test_info();
    folder_ =
        std::filesystem::path(testing::TempDir()) / (std::string("itchgen_cli_") + test->name());
    std::filesystem::remove_all(folder_);
    std::filesystem::create_directories(folder_);
    std::ofstream(file("good.yaml")) << "messages:\n  - {type: S, event: O}\n"
                                        "  - {type: S, event: C}\n";
  }
  void TearDown() override { std::filesystem::remove_all(folder_); }

  std::string file(const char* name) const { return (folder_ / name).string(); }

  int run(std::vector<std::string> arguments) {
    out_.str("");
    err_.str("");
    std::vector<const char*> argv = {"itchgen"};
    for (const std::string& argument : arguments) {
      argv.push_back(argument.c_str());
    }
    return itchgen::run_cli(static_cast<int>(argv.size()), argv.data(), out_, err_);
  }

  std::filesystem::path folder_;
  std::ostringstream out_;
  std::ostringstream err_;
};

Bytes read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  EXPECT_TRUE(in) << path;
  Bytes bytes;
  for (std::istreambuf_iterator<char> it(in), end; it != end; ++it) {
    bytes.push_back(static_cast<std::byte>(*it));
  }
  return bytes;
}

TEST_F(Cli, WritesAScenarioPlain) {
  ASSERT_EQ(run({"--scenario", file("good.yaml"), "--out", file("s.itch")}), 0) << err_.str();
  EXPECT_EQ(read_file(file("s.itch")), itchgen::read_scenario(file("good.yaml")));
}

TEST_F(Cli, ANameEndingInGzIsGzipped) {
  ASSERT_EQ(run({"--scenario", file("good.yaml"), "--out", file("s.itch.gz")}), 0) << err_.str();
  const Bytes packed = read_file(file("s.itch.gz"));
  ASSERT_GE(packed.size(), 2U);
  EXPECT_EQ(packed[0], std::byte{0x1F});
  EXPECT_EQ(packed[1], std::byte{0x8B});
  gzFile in = gzopen(file("s.itch.gz").c_str(), "rb");
  ASSERT_NE(in, nullptr);
  Bytes unpacked(1000);
  const int got = gzread(in, unpacked.data(), 1000);
  gzclose(in);
  ASSERT_EQ(got, 28);  // two system events of 12 bytes, each behind 2 bytes
  unpacked.resize(28);
  EXPECT_EQ(unpacked, itchgen::read_scenario(file("good.yaml")));
}

TEST_F(Cli, CutLeavesTheEndOff) {
  ASSERT_EQ(run({"--scenario", file("good.yaml"), "--out", file("s.itch"), "--cut", "5"}), 0)
      << err_.str();
  Bytes expected = itchgen::read_scenario(file("good.yaml"));
  expected.resize(expected.size() - 5);
  EXPECT_EQ(read_file(file("s.itch")), expected);
}

TEST_F(Cli, CutWorksOnTheCompressedBytes) {
  ASSERT_EQ(run({"--random", "2000", "--seed", "1", "--stocks", "3", "--out", file("whole.gz")}), 0)
      << err_.str();
  ASSERT_EQ(run({"--random", "2000", "--seed", "1", "--stocks", "3", "--out", file("cut.gz"),
                 "--cut", "100"}),
            0)
      << err_.str();
  Bytes expected = read_file(file("whole.gz"));
  expected.resize(expected.size() - 100);
  EXPECT_EQ(read_file(file("cut.gz")), expected);
}

TEST_F(Cli, RefusesToCutMoreThanThereIs) {
  EXPECT_EQ(run({"--scenario", file("good.yaml"), "--out", file("s.itch"), "--cut", "29"}), 1);
  EXPECT_NE(err_.str().find("28"), std::string::npos) << err_.str();
}

TEST_F(Cli, SaysWhereTheScenarioIsWrongAndWritesNothing) {
  std::ofstream(file("bad.yaml"))
      << "stocks: {ABC: 1}\nmessages:\n"
         "  - {type: A, stock: ABC, ref: 1, side: B, shares: 1, price: 1.23456}\n";
  EXPECT_EQ(run({"--scenario", file("bad.yaml"), "--out", file("s.itch")}), 1);
  EXPECT_NE(err_.str().find("bad.yaml:3: "), std::string::npos) << err_.str();
  EXPECT_FALSE(std::filesystem::exists(file("s.itch")));
}

TEST_F(Cli, SaysWhenAFileCannotBeReadOrWritten) {
  EXPECT_EQ(run({"--scenario", file("none.yaml"), "--out", file("s.itch")}), 1);
  EXPECT_NE(err_.str().find("none.yaml"), std::string::npos) << err_.str();
  // A file can't be written where a folder already is.
  std::filesystem::create_directory(file("taken"));
  EXPECT_EQ(run({"--scenario", file("good.yaml"), "--out", file("taken")}), 1);
  EXPECT_NE(err_.str().find("taken"), std::string::npos) << err_.str();
}

TEST_F(Cli, CreatesTheFolderOfTheOutputFile) {
  ASSERT_EQ(run({"--random", "1000", "--seed", "1", "--out", file("new/folder/x.itch.gz")}), 0)
      << err_.str();
  EXPECT_TRUE(std::filesystem::is_regular_file(file("new/folder/x.itch.gz")));
}

// One line that says which folder, not the text of a C++ exception.
TEST_F(Cli, SaysWhichFolderItCannotCreate) {
  EXPECT_EQ(run({"--scenario", file("good.yaml"), "--out", file("good.yaml/new/s.itch")}), 1);
  const std::string said = err_.str();
  EXPECT_EQ(said.find("itchgen: can't create the folder " + file("good.yaml/new") + ": "), 0U)
      << said;
  EXPECT_EQ(said.find('\n'), said.size() - 1) << said;
}

// A mistake on the command line must not cost the file that is already there.
TEST_F(Cli, LeavesAnExistingFileAloneWhenTheOptionsCannotBeMet) {
  std::ofstream(file("kept")) << "precious";
  EXPECT_EQ(run({"--random", "5", "--seed", "1", "--out", file("kept")}), 1);
  EXPECT_EQ(run({"--random", "1000", "--seed", "1", "--stocks", "0", "--out", file("kept")}), 1);
  EXPECT_EQ(read_file(file("kept")).size(), 8U);
}

TEST_F(Cli, NeedsExactlyOneSourceAnOutputAndForRandomASeed) {
  EXPECT_NE(run({"--out", file("s")}), 0);
  EXPECT_NE(run({"--scenario", file("good.yaml")}), 0);
  EXPECT_NE(run({"--random", "1000", "--out", file("s")}), 0);
  EXPECT_NE(
      run({"--random", "1000", "--seed", "1", "--scenario", file("good.yaml"), "--out", file("s")}),
      0);
  EXPECT_NE(run({"--scenario", file("good.yaml"), "--seed", "1", "--out", file("s")}), 0);
  EXPECT_NE(run({"--random", "-1", "--seed", "1", "--out", file("s")}), 0);
  EXPECT_FALSE(std::filesystem::exists(file("s")));
}

TEST_F(Cli, HelpIsNotAnError) {
  EXPECT_EQ(run({"--help"}), 0);
  EXPECT_NE(out_.str().find("--scenario"), std::string::npos) << out_.str();
}

TEST_F(Cli, SaysWhatItWrote) {
  ASSERT_EQ(run({"--random", "500", "--seed", "1", "--stocks", "3", "--out", file("s")}), 0)
      << err_.str();
  EXPECT_NE(out_.str().find("500 messages"), std::string::npos) << out_.str();
}

}  // namespace
