#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "itch/endian.hpp"

namespace {

template <class... Values>
constexpr std::array<std::byte, sizeof...(Values)> bytes(Values... values) {
  return {static_cast<std::byte>(values)...};
}

// "All integer fields are big endian": the first byte sent is the most significant one. The
// 4-byte value is the one the specification spells out, 200,000.0000 as 77359400 hex.
TEST(Endian, BigEndianLoadsMatchSpecExamples) {
  EXPECT_EQ(itch::load_be32(bytes(0x77, 0x35, 0x94, 0x00).data()), 2'000'000'000U);
  EXPECT_EQ(itch::load_be16(bytes(0x01, 0x02).data()), 258U);
  EXPECT_EQ(itch::load_be32(bytes(0x01, 0x02, 0x03, 0x04).data()), 16'909'060U);
  EXPECT_EQ(itch::load_be64(bytes(0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08).data()),
            72'623'859'790'382'856U);
}

// 09:30:00.123456789 is 34,200,123,456,789 nanoseconds after midnight.
TEST(Endian, Timestamp48BitParsesNanoseconds) {
  const auto sent = bytes(0x1F, 0x1A, 0xD6, 0x35, 0xBD, 0x15);
  EXPECT_EQ(itch::load_be48(sent.data()), 34'200'123'456'789U);
}

// A byte above 7F must not turn negative and spill into the bytes above it.
TEST(Endian, HighBytesStayUnsigned) {
  const auto ones = bytes(0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF);
  EXPECT_EQ(itch::load_be16(ones.data()), 65'535U);
  EXPECT_EQ(itch::load_be32(ones.data()), 4'294'967'295U);
  EXPECT_EQ(itch::load_be48(ones.data()), 281'474'976'710'655U);
  EXPECT_EQ(itch::load_be64(ones.data()), 18'446'744'073'709'551'615U);

  const auto low = bytes(0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x80);
  EXPECT_EQ(itch::load_be16(low.data() + 6), 128U);
  EXPECT_EQ(itch::load_be32(low.data() + 4), 8'388'736U);
  EXPECT_EQ(itch::load_be48(low.data()), 128U);
  EXPECT_EQ(itch::load_be64(low.data()), 8'388'736U);
}

// Fields start at odd offsets in most messages. The sanitizer build checks these reads.
TEST(Endian, ReadsFromAnyAddress) {
  const auto sent = bytes(0xAA, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08);
  EXPECT_EQ(itch::load_be16(sent.data() + 1), 258U);
  EXPECT_EQ(itch::load_be32(sent.data() + 1), 16'909'060U);
  EXPECT_EQ(itch::load_be48(sent.data() + 1), 1'108'152'157'446U);
  EXPECT_EQ(itch::load_be64(sent.data() + 1), 72'623'859'790'382'856U);
}

}  // namespace
