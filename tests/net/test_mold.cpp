#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "itch/net/mold.hpp"

namespace {

using namespace itch::net;
using Bytes = std::vector<std::byte>;

Bytes bytes(std::initializer_list<int> values) {
  Bytes result;
  for (const int value : values) {
    result.push_back(static_cast<std::byte>(value));
  }
  return result;
}

Bytes text(std::string_view characters) {
  Bytes result(characters.size());
  std::ranges::transform(characters, result.begin(),
                         [](char c) { return static_cast<std::byte>(c); });
  return result;
}

template <class Range>
Bytes copy(const Range& range) {
  return Bytes(range.begin(), range.end());
}

using Messages = std::vector<std::pair<std::uint64_t, Bytes>>;

Messages messages_of(const Packet& packet) {
  Messages result;
  packet.for_each_message([&](std::uint64_t sequence, std::span<const std::byte> message) {
    result.emplace_back(sequence, copy(message));
  });
  return result;
}

// These packets were typed by hand from the tables in the specification: session at 0 with 10
// characters, sequence number at 10 with 8 bytes, message count at 18 with 2 bytes, then for each
// message its length in 2 bytes, not counting themselves, and its data. All big-endian.

// "Downstream Packet" with messages 0x0102030405060708 ("abc"), the next (empty) and one more ("Z")
const Bytes kThreeMessages = bytes({
    '0',  '0',  '0',  '0',  '0',  '1',  '2',  '3',  '4', 'A',  // session
    0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,            // sequence number
    0x00, 0x03,                                                // message count
    0x00, 0x03, 'a',  'b',  'c',                               // message block
    0x00, 0x00,                                                // "can be zero length"
    0x00, 0x01, 'Z',
});

// "A Heartbeat packet is a MoldUDP64 packet with a Message Count of zero", next is message 258
const Bytes kHeartbeatPacket = bytes({
    'S', 'E', 'S', 'S', 'I', 'O', 'N', ' ', ' ', ' ',  //
    0,   0,   0,   0,   0,   0,   1,   2,              //
    0,   0,
});

// "Message Count of 0xFFFF (hex, or 65535 in decimal) denotes end of session"
const Bytes kEndPacket = bytes({
    'S',  'E',  'S', 'S', 'I', 'O', 'N', ' ', ' ', ' ',  //
    0,    0,    0,   0,   0,   0,   1,   2,              //
    0xFF, 0xFF,
});

// "Request Packet" for 1,000 messages from number 65,536 on
const Bytes kRequestPacket = bytes({
    'S',  'E',  'S', 'S', 'I', 'O', 'N', ' ', ' ', ' ',  // session
    0,    0,    0,   0,   0,   1,   0,   0,              // first requested sequence number
    0x03, 0xE8,                                          // requested message count
});

TEST(Mold, ReadsMessages) {
  const auto packet = Packet::read(kThreeMessages);
  ASSERT_TRUE(packet);
  EXPECT_EQ(packet->session(), make_session("000001234A"));
  EXPECT_EQ(packet->sequence(), 0x0102030405060708U);
  EXPECT_EQ(packet->messages(), 3);
  EXPECT_FALSE(packet->is_heartbeat());
  EXPECT_FALSE(packet->is_end_of_session());
  const Messages expected{{0x0102030405060708U, text("abc")},
                          {0x0102030405060709U, {}},
                          {0x010203040506070AU, text("Z")}};
  EXPECT_EQ(messages_of(*packet), expected);
}

TEST(Mold, BuildsMessages) {
  PacketBuilder builder(make_session("000001234A"));
  builder.start(0x0102030405060708U);
  EXPECT_TRUE(builder.add(text("abc")));
  EXPECT_TRUE(builder.add({}));
  EXPECT_TRUE(builder.add(text("Z")));
  EXPECT_EQ(builder.messages(), 3);
  EXPECT_EQ(copy(builder.bytes()), kThreeMessages);
}

TEST(Mold, Heartbeat) {
  const auto packet = Packet::read(kHeartbeatPacket);
  ASSERT_TRUE(packet);
  EXPECT_TRUE(packet->is_heartbeat());
  EXPECT_FALSE(packet->is_end_of_session());
  EXPECT_EQ(packet->sequence(), 258U);
  EXPECT_EQ(messages_of(*packet), Messages{});
  EXPECT_EQ(copy(to_bytes({make_session("SESSION"), 258, kHeartbeat})), kHeartbeatPacket);

  PacketBuilder builder(make_session("SESSION"));
  builder.start(258);
  EXPECT_EQ(copy(builder.bytes()), kHeartbeatPacket) << "a packet without messages is a heartbeat";
}

TEST(Mold, EndOfSession) {
  const auto packet = Packet::read(kEndPacket);
  ASSERT_TRUE(packet);
  EXPECT_TRUE(packet->is_end_of_session());
  EXPECT_FALSE(packet->is_heartbeat());
  EXPECT_EQ(packet->sequence(), 258U);
  EXPECT_EQ(packet->messages(), 0) << "0xFFFF is a mark and not a number of messages";
  EXPECT_EQ(messages_of(*packet), Messages{});
  EXPECT_EQ(copy(to_bytes({make_session("SESSION"), 258, kEndOfSession})), kEndPacket);
}

TEST(Mold, Request) {
  const Header expected{make_session("SESSION"), 65536, 1000};
  EXPECT_EQ(read_request(kRequestPacket), expected);
  EXPECT_EQ(copy(to_bytes(expected)), kRequestPacket);
}

TEST(Mold, RequestOfAnyOtherSizeIsRefused) {
  Bytes longer = kRequestPacket;
  longer.push_back(std::byte{0});
  EXPECT_FALSE(read_request(longer));
  for (std::size_t size = 0; size < kRequestPacket.size(); ++size) {
    EXPECT_FALSE(read_request(std::span(kRequestPacket).first(size))) << size;
  }
}

TEST(Mold, SessionIsPaddedAndCut) {
  EXPECT_EQ(make_session(""), (Session{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}));
  EXPECT_EQ(make_session("AB"), (Session{'A', 'B', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}));
  EXPECT_EQ(make_session("0123456789X"),
            (Session{'0', '1', '2', '3', '4', '5', '6', '7', '8', '9'}));
}

// Each part gets its own memory, so that a sanitizer notices a read past the end.
TEST(Mold, PacketOfTheWrongSizeIsRefused) {
  for (std::size_t size = 0; size < kThreeMessages.size(); ++size) {
    const Bytes part(kThreeMessages.begin(),
                     kThreeMessages.begin() + static_cast<std::ptrdiff_t>(size));
    EXPECT_FALSE(Packet::read(part)) << size;
  }
  for (const Bytes* whole : {&kThreeMessages, &kHeartbeatPacket, &kEndPacket}) {
    Bytes longer = *whole;
    longer.push_back(std::byte{0});
    EXPECT_FALSE(Packet::read(longer));
  }
}

TEST(Mold, SequenceNumbersMustFitIn64Bits) {
  constexpr std::uint64_t kLast = std::numeric_limits<std::uint64_t>::max();
  PacketBuilder builder(make_session("S"));
  builder.start(kLast - 2);
  builder.add(text("a"));
  builder.add(text("b"));
  EXPECT_TRUE(Packet::read(builder.bytes())) << "and the next number still exists";
  builder.add(text("c"));
  EXPECT_FALSE(Packet::read(builder.bytes()));
}

TEST(Mold, PacketIsNeverLargerThanAllowed) {
  PacketBuilder builder(make_session("S"), kHeaderBytes + 2 * (kLengthBytes + 5));
  builder.start(1);
  EXPECT_TRUE(builder.add(text("12345")));
  EXPECT_FALSE(builder.add(text("123456")));
  EXPECT_EQ(builder.messages(), 1) << "nothing changes when it doesn't fit";
  EXPECT_TRUE(builder.add(text("12345")));
  EXPECT_FALSE(builder.add({})) << "the length needs room too";
  const auto packet = Packet::read(builder.bytes());
  ASSERT_TRUE(packet);
  EXPECT_EQ(messages_of(*packet), (Messages{{1, text("12345")}, {2, text("12345")}}));

  builder.start(3);
  EXPECT_FALSE(builder.add(text("1234567890123")));
  EXPECT_EQ(builder.messages(), 0) << "too large for any packet";
}

TEST(Mold, PacketOfTheUsualSizeFitsInAnEthernetFrame) {
  PacketBuilder builder(make_session("S"));
  builder.start(1);
  while (builder.add(text("x"))) {
  }
  EXPECT_LT(builder.bytes().size(), 1400U);
  EXPECT_GT(builder.bytes().size(), 1390U);
}

TEST(Mold, MessageCountStaysBelowTheEndMark) {
  PacketBuilder builder(make_session("S"), 1'000'000);
  builder.start(1);
  for (int i = 0; i < 0xFFFE; ++i) {
    ASSERT_TRUE(builder.add({})) << i;
  }
  EXPECT_FALSE(builder.add({}));
  const auto packet = Packet::read(builder.bytes());
  ASSERT_TRUE(packet);
  EXPECT_EQ(packet->messages(), 0xFFFE);
}

TEST(Mold, MessageLengthFitsInTwoBytes) {
  PacketBuilder builder(make_session("S"), 1'000'000);
  builder.start(1);
  EXPECT_FALSE(builder.add(Bytes(0x10000)));
  EXPECT_TRUE(builder.add(Bytes(0xFFFF)));
  const auto packet = Packet::read(builder.bytes());
  ASSERT_TRUE(packet);
  EXPECT_EQ(messages_of(*packet), (Messages{{1, Bytes(0xFFFF)}}));
}

TEST(Mold, RandomPacketsComeBackTheSame) {
  std::mt19937_64 random{1};
  PacketBuilder builder(make_session("RANDOM"));
  for (int round = 0; round < 2'000; ++round) {
    const std::uint64_t first = random() >> 1U;
    Messages expected;
    builder.start(first);
    for (std::uint64_t wanted = random() % 40; wanted > 0; --wanted) {
      Bytes message(random() % 60);
      std::ranges::generate(message, [&] { return static_cast<std::byte>(random()); });
      if (!builder.add(message)) {
        break;
      }
      expected.emplace_back(first + expected.size(), message);
    }
    const Bytes own = copy(builder.bytes());
    const auto packet = Packet::read(own);
    ASSERT_TRUE(packet);
    ASSERT_EQ(messages_of(*packet), expected);
  }
}

// Any bytes at all: whatever is accepted uses up exactly the bytes that are there.
TEST(Mold, RandomBytesAreReadSafely) {
  std::mt19937_64 random{2};
  int accepted = 0;
  for (int round = 0; round < 200'000; ++round) {
    Bytes any(random() % 40);
    std::ranges::generate(any, [&] { return static_cast<std::byte>(random() % 4); });
    if (any.size() >= kHeaderBytes) {
      any[18] = std::byte{0};
    }
    if (const auto packet = Packet::read(any)) {
      ++accepted;
      std::size_t used = kHeaderBytes;
      packet->for_each_message([&](std::uint64_t, std::span<const std::byte> message) {
        used += kLengthBytes + message.size();
      });
      ASSERT_EQ(used, any.size());
    }
  }
  EXPECT_GT(accepted, 100);
}

}  // namespace
