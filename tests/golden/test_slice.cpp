// tests/data/slice.itch is a short made-up stream, for running the hardware parser against the C++
// decoder. It is a committed binary file, so this says where it came from:
//
//   itchgen --random 2000 --seed 1 --out tests/data/slice.itch

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "itchgen/random.hpp"

namespace {

std::string read_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  EXPECT_TRUE(in) << path;
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

TEST(Slice, IsTheStreamThatItchgenMakes) {
  const std::filesystem::path made = std::filesystem::path(testing::TempDir()) /
                                     ("golden_slice_" + std::to_string(::getpid()) + ".itch");
  {
    itchgen::StreamWriter out(made, itchgen::Compression::kNone);
    itchgen::write_random({.messages = 2000, .seed = 1}, out);
  }
  EXPECT_TRUE(read_file(std::string(ITCH_DATA_DIR) + "/slice.itch") == read_file(made))
      << "tests/data/slice.itch differs from itchgen --random 2000 --seed 1";
  std::filesystem::remove(made);
}

}  // namespace
