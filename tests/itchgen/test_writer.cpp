#include <gtest/gtest.h>
#include <zlib.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "itch/messages.hpp"
#include "itchgen/encode.hpp"
#include "itchgen/writer.hpp"

namespace {

using itchgen::Bytes;
using itchgen::Compression;
using itchgen::StreamWriter;

class Writer : public testing::Test {
 protected:
  void SetUp() override {
    const auto* test = testing::UnitTest::GetInstance()->current_test_info();
    folder_ = std::filesystem::path(testing::TempDir()) / (std::string("itchgen_") + test->name());
    std::filesystem::remove_all(folder_);
    std::filesystem::create_directories(folder_);
  }
  void TearDown() override { std::filesystem::remove_all(folder_); }

  std::filesystem::path file(const char* name) const { return folder_ / name; }

  std::filesystem::path folder_;
};

Bytes read_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  EXPECT_TRUE(in) << path;
  Bytes bytes;
  for (std::istreambuf_iterator<char> it(in), end; it != end; ++it) {
    bytes.push_back(static_cast<std::byte>(*it));
  }
  return bytes;
}

// Reads a gzip file with zlib's own reader. It fails the test on damaged or cut-off data.
Bytes gunzip(const std::filesystem::path& path) {
  Bytes bytes;
  gzFile in = gzopen(path.c_str(), "rb");
  EXPECT_NE(in, nullptr);
  if (in == nullptr) {
    return bytes;
  }
  std::vector<std::byte> block(4096);
  int got = 0;
  while ((got = gzread(in, block.data(), static_cast<unsigned>(block.size()))) > 0) {
    bytes.insert(bytes.end(), block.begin(), block.begin() + got);
  }
  EXPECT_EQ(got, 0);
  EXPECT_EQ(gzclose(in), Z_OK);
  return bytes;
}

// Enough messages to fill the writer's buffer several times over, and the same bytes built in
// memory to compare with.
Bytes write_many(const std::filesystem::path& path, Compression compression) {
  Bytes expected;
  StreamWriter writer(path, compression);
  itch::OrderDelete message;
  for (std::uint64_t i = 0; i < 20'000; ++i) {
    message.order_reference_number = i * 0x9E3779B97F4A7C15;  // doesn't compress well
    message.timestamp = i;
    writer.write(message);
    itchgen::append(expected, message);
  }
  writer.close();
  return expected;
}

TEST_F(Writer, WritesAPlainStream) {
  const Bytes expected = write_many(file("plain"), Compression::kNone);
  ASSERT_EQ(expected.size(), 20'000U * 21);
  EXPECT_EQ(read_file(file("plain")), expected);
}

TEST_F(Writer, WritesAGzippedStream) {
  const Bytes expected = write_many(file("zipped.gz"), Compression::kGzip);
  EXPECT_EQ(gunzip(file("zipped.gz")), expected);
}

// RFC 1952: ID1 ID2, deflate, no flags (so no file name and no comment), MTIME 0, XFL,
// and 255 for an unknown operating system, so a Mac and a Linux machine write the same.
TEST_F(Writer, TheGzipHeaderHoldsNothingThatChanges) {
  write_many(file("a.gz"), Compression::kGzip);
  const Bytes bytes = read_file(file("a.gz"));
  ASSERT_GE(bytes.size(), 10U);
  const Bytes expected = {std::byte{0x1F}, std::byte{0x8B}, std::byte{8}, std::byte{0},
                          std::byte{0},    std::byte{0},    std::byte{0}, std::byte{0},
                          std::byte{0},    std::byte{0xFF}};
  EXPECT_EQ(Bytes(bytes.begin(), bytes.begin() + 10), expected);
}

TEST_F(Writer, TwoRunsGiveIdenticalFiles) {
  write_many(file("first.gz"), Compression::kGzip);
  write_many(file("second_with_another_name.gz"), Compression::kGzip);
  EXPECT_EQ(read_file(file("first.gz")), read_file(file("second_with_another_name.gz")));
}

TEST_F(Writer, WritesBytesAsTheyAreAndWithALength) {
  const Bytes three = {std::byte{'z'}, std::byte{1}, std::byte{2}};
  StreamWriter writer(file("odd"), Compression::kNone);
  writer.write_message(three);
  writer.write_raw(three);
  writer.close();
  const Bytes expected = {std::byte{0}, std::byte{3},   std::byte{'z'}, std::byte{1},
                          std::byte{2}, std::byte{'z'}, std::byte{1},   std::byte{2}};
  EXPECT_EQ(read_file(file("odd")), expected);
}

TEST_F(Writer, AnEmptyStreamIsAValidGzipFile) {
  StreamWriter(file("empty.gz"), Compression::kGzip).close();
  EXPECT_FALSE(read_file(file("empty.gz")).empty());
  EXPECT_TRUE(gunzip(file("empty.gz")).empty());
}

TEST_F(Writer, ClosesByItself) {
  Bytes expected;
  {
    StreamWriter writer(file("unclosed.gz"), Compression::kGzip);
    writer.write(itch::OrderDelete{});
    itchgen::append(expected, itch::OrderDelete{});
  }
  EXPECT_EQ(gunzip(file("unclosed.gz")), expected);
}

TEST_F(Writer, SaysWhichFileItCannotOpen) {
  const auto path = file("no_such_folder") / "x";
  try {
    StreamWriter writer(path, Compression::kNone);
    FAIL() << "opened a file in a folder that doesn't exist";
  } catch (const std::runtime_error& error) {
    EXPECT_NE(std::string(error.what()).find(path.string()), std::string::npos) << error.what();
  }
}

TEST_F(Writer, RefusesToWriteAfterClosing) {
  StreamWriter writer(file("closed"), Compression::kNone);
  writer.close();
  EXPECT_THROW(writer.write(itch::OrderDelete{}), std::runtime_error);
  writer.close();  // closing twice is fine
}

}  // namespace
