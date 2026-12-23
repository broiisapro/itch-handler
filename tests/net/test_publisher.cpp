#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <thread>
#include <vector>

#include "bytes.hpp"
#include "itch/feed/reader.hpp"
#include "itch/net/mold.hpp"
#include "itch/net/publisher.hpp"
#include "itch/net/udp_socket.hpp"

namespace {

using namespace itch::net;
using namespace std::chrono_literals;
using itch::feed::Reader;

// Message n of a test stream: 1 to 50 bytes, all of the value n.
Bytes message(std::uint64_t n) { return Bytes(1 + n * 7 % 50, static_cast<std::byte>(n)); }

Bytes stream_of(std::uint64_t messages) {
  Bytes stream;
  for (std::uint64_t n = 1; n <= messages; ++n) {
    const Bytes body = message(n);
    stream.push_back(std::byte{0});
    stream.push_back(static_cast<std::byte>(body.size()));
    stream.insert(stream.end(), body.begin(), body.end());
  }
  return stream;
}

PublisherOptions quick_options() {
  PublisherOptions options;
  options.stream_port = 0;
  options.request_port = 0;
  options.packets_per_second = 5000;
  options.heartbeat = 20ms;
  options.linger = 300ms;
  return options;
}

// A publisher on a thread of its own, and one socket that talks to it.
class PublisherTest : public testing::Test {
 protected:
  void start(Bytes stream, const PublisherOptions& options = quick_options()) {
    stream_ = std::move(stream);
    reader_.emplace(std::make_unique<itch::feed::MemorySource>(stream_));
    publisher_.emplace(options, *reader_);
    thread_ = std::thread([this] { outcome_ = publisher_->run(); });
  }

  Publisher::Outcome finish() {
    thread_.join();
    return *outcome_;
  }

  void TearDown() override {
    if (thread_.joinable()) {
      publisher_->stop();
      thread_.join();
    }
  }

  static Address at(std::uint16_t port) { return Address::resolve("127.0.0.1", port); }

  void greet() { socket_.send(to_bytes({make_session(""), 0, 0}), at(publisher_->stream_port())); }
  void request(std::uint64_t sequence, std::uint16_t count, std::string_view session = "ITCH") {
    socket_.send(to_bytes({make_session(session), sequence, count}),
                 at(publisher_->request_port()));
  }

  // The next packet, valid until the next call. A failure and nothing when none comes.
  std::optional<Packet> receive(std::chrono::milliseconds longest = 10s) {
    const auto end = std::chrono::steady_clock::now() + longest;
    while (std::chrono::steady_clock::now() < end) {
      if (const auto received = socket_.receive(buffer_)) {
        from_ = received->from;
        const auto packet = Packet::read(received->packet);
        EXPECT_TRUE(packet) << "not a valid packet";
        return packet;
      }
      wait_for_packet({&socket_}, 10ms);
    }
    return std::nullopt;
  }

  // Greets and reads until the end of the session.
  Messages receive_all() {
    Messages result;
    greet();
    while (const auto packet = receive()) {
      if (packet->is_end_of_session()) {
        end_sequence_ = packet->sequence();
        return result;
      }
      packet->for_each_message([&](std::uint64_t sequence, std::span<const std::byte> body) {
        result.emplace_back(sequence, copy(body));
      });
    }
    ADD_FAILURE() << "the end of the session never came";
    return result;
  }

  // The next packet with messages from the request port.
  Messages receive_answer(std::chrono::milliseconds longest = 10s) {
    Messages result;
    while (const auto packet = receive(longest)) {
      if (from_.port() == publisher_->request_port()) {
        packet->for_each_message([&](std::uint64_t sequence, std::span<const std::byte> body) {
          result.emplace_back(sequence, copy(body));
        });
        return result;
      }
      if (longest < 1s) {
        longest -= 20ms;  // about one heartbeat later
        if (longest <= 0ms) {
          break;
        }
      }
    }
    return result;
  }

  static Messages expected(std::uint64_t first, std::uint64_t last) {
    Messages result;
    for (std::uint64_t n = first; n <= last; ++n) {
      result.emplace_back(n, message(n));
    }
    return result;
  }

  UdpSocket socket_{Address::resolve("127.0.0.1", 0)};
  std::array<std::byte, 65536> buffer_{};
  Address from_;
  std::uint64_t end_sequence_ = 0;
  Bytes stream_;
  std::optional<Reader> reader_;
  std::optional<Publisher> publisher_;
  std::optional<Publisher::Outcome> outcome_;
  std::thread thread_;
};

TEST_F(PublisherTest, SendsTheWholeStreamInOrder) {
  start(stream_of(5000));
  EXPECT_EQ(receive_all(), expected(1, 5000));
  EXPECT_EQ(end_sequence_, 5001U) << "the next number, as in a heartbeat";
  EXPECT_EQ(finish(), Publisher::Outcome::kFinished);
  EXPECT_EQ(publisher_->counts().messages, 5000U);
  EXPECT_GE(publisher_->counts().packets, 5000U * 27 / 1400);
  EXPECT_LE(publisher_->counts().packets, 5000U * 28 / 1300) << "packets are full";
}

TEST_F(PublisherTest, SendsNothingBeforeAGreeting) {
  start(stream_of(10));
  EXPECT_FALSE(receive(50ms));
  socket_.send(to_bytes({make_session("ITCH"), 1, 5}), at(publisher_->stream_port()));
  EXPECT_FALSE(receive(50ms)) << "a request at the wrong port is no greeting";
  EXPECT_EQ(receive_all(), expected(1, 10));
}

TEST_F(PublisherTest, AnswersAGreetingWithAHeartbeat) {
  start(stream_of(10));
  greet();
  const auto packet = receive();
  ASSERT_TRUE(packet);
  EXPECT_TRUE(packet->is_heartbeat());
  EXPECT_EQ(packet->session(), make_session("ITCH"));
  EXPECT_EQ(packet->sequence(), 1U);
}

TEST_F(PublisherTest, HeartbeatsComeWhileTheStreamIsSlow) {
  auto options = quick_options();
  options.packets_per_second = 2;  // half a second between two packets
  start(stream_of(200), options);
  greet();
  int heartbeats = 0;
  std::uint64_t next = 1;
  while (next < 100) {
    const auto packet = receive();
    ASSERT_TRUE(packet);
    if (packet->is_heartbeat()) {
      ++heartbeats;
      EXPECT_EQ(packet->sequence(), next);
    }
    next = packet->sequence() + packet->messages();
  }
  EXPECT_GE(heartbeats, 5);
}

TEST_F(PublisherTest, KeepsToItsSpeed) {
  auto options = quick_options();
  options.packets_per_second = 100;
  const auto before = std::chrono::steady_clock::now();
  start(stream_of(1500), options);  // about 30 packets
  EXPECT_EQ(receive_all(), expected(1, 1500));
  EXPECT_GE(std::chrono::steady_clock::now() - before, 200ms);
}

TEST_F(PublisherTest, SendsMessagesAgain) {
  start(stream_of(5000));
  receive_all();
  request(17, 3);
  EXPECT_EQ(receive_answer(), expected(17, 19));
  request(1, 1);
  EXPECT_EQ(receive_answer(), expected(1, 1));
  request(4999, 100);
  EXPECT_EQ(receive_answer(), expected(4999, 5000)) << "as many as there are";
}

TEST_F(PublisherTest, AnswerIsOnePacketWithWhatFits) {
  start(stream_of(5000));
  receive_all();
  request(100, 1000);
  const Messages answer = receive_answer();
  ASSERT_GT(answer.size(), 30U);
  ASSERT_LT(answer.size(), 100U);
  EXPECT_EQ(answer, expected(100, 99 + answer.size()));
  EXPECT_TRUE(receive_answer(100ms).empty());
}

TEST_F(PublisherTest, RefusesWhatItCannotAnswer) {
  start(stream_of(100));
  receive_all();
  request(1, 5, "OTHER");
  request(0, 5);
  request(101, 5);
  request(~std::uint64_t{0}, 5);
  EXPECT_TRUE(receive_answer(200ms).empty());
  request(1, 5);
  EXPECT_EQ(receive_answer(), expected(1, 5)) << "and goes on working";
  EXPECT_EQ(finish(), Publisher::Outcome::kFinished);
  EXPECT_EQ(publisher_->counts().requests, 5U);
  EXPECT_EQ(publisher_->counts().requests_refused, 4U);
}

TEST_F(PublisherTest, AnyBytesFromOutsideAreHarmless) {
  start(stream_of(100));
  const Bytes junk[] = {{}, text("x"), Bytes(20, std::byte{0xFF}), Bytes(9000, std::byte{1})};
  for (const Bytes& bytes : junk) {
    socket_.send(bytes, at(publisher_->stream_port()));
    socket_.send(bytes, at(publisher_->request_port()));
  }
  EXPECT_EQ(receive_all(), expected(1, 100));
}

TEST_F(PublisherTest, StaysAsLongAsSomebodyAsks) {
  start(stream_of(100));
  receive_all();
  for (int i = 0; i < 6; ++i) {  // twice as long as `linger`
    std::this_thread::sleep_for(100ms);
    request(1, 2);
    ASSERT_EQ(receive_answer(), expected(1, 2)) << i;
  }
  EXPECT_EQ(finish(), Publisher::Outcome::kFinished);
}

TEST_F(PublisherTest, StreamGoesToWhoeverGreetedLast) {
  auto options = quick_options();
  options.packets_per_second = 100;
  start(stream_of(3000), options);
  greet();
  ASSERT_TRUE(receive());
  UdpSocket second(Address::resolve("127.0.0.1", 0));
  second.send(to_bytes({make_session(""), 0, 0}), at(publisher_->stream_port()));
  std::vector<std::byte> buffer(2000);
  bool ended = false;
  for (int i = 0; i < 1000 && !ended; ++i) {
    wait_for_packet({&second}, 10ms);
    while (const auto received = second.receive(buffer)) {
      const auto packet = Packet::read(received->packet);
      ended = packet && packet->is_end_of_session();
    }
  }
  EXPECT_TRUE(ended);
}

// The first number of each packet of the stream that arrives, without asking for anything again.
class DisturbedPublisherTest : public PublisherTest {
 protected:
  std::vector<std::uint64_t> packets_with_seed(std::uint64_t seed) {
    auto options = quick_options();
    options.disturbance = {.loss = 0.1, .reorder = 0.1, .duplicate = 0.1, .seed = seed};
    options.linger = 1ms;
    start(stream_of(20'000), options);
    std::vector<std::uint64_t> result;
    greet();
    while (const auto packet = receive()) {
      if (packet->is_end_of_session()) {
        break;
      }
      if (!packet->is_heartbeat()) {
        result.push_back(packet->sequence());
      }
    }
    EXPECT_EQ(finish(), Publisher::Outcome::kFinished);
    while (socket_.receive(buffer_)) {  // more marks of the end
    }
    return result;
  }
};

TEST_F(DisturbedPublisherTest, SameSeedSamePackets) {
  const auto first = packets_with_seed(7);
  const std::uint64_t packets = publisher_->counts().packets;
  EXPECT_EQ(packets_with_seed(7), first);
  EXPECT_NE(packets_with_seed(8), first);

  const std::set<std::uint64_t> different(first.begin(), first.end());
  EXPECT_LT(different.size(), packets * 95 / 100) << "some are lost";
  EXPECT_GT(different.size(), packets * 80 / 100);
  EXPECT_GT(first.size(), different.size()) << "some come twice";
  EXPECT_FALSE(std::ranges::is_sorted(first)) << "some come late";
}

TEST_F(PublisherTest, LatePacketsStillComeBeforeTheEnd) {
  auto options = quick_options();
  options.disturbance = {.reorder = 1, .seed = 1};
  start(stream_of(2000), options);
  Messages received = receive_all();
  EXPECT_FALSE(std::ranges::is_sorted(received));
  std::ranges::sort(received);
  EXPECT_EQ(received, expected(1, 2000));
}

TEST_F(PublisherTest, AnswersAreDisturbedToo) {
  auto options = quick_options();
  options.disturbance = {.loss = 0.5, .seed = 1};
  start(stream_of(2000), options);
  receive_all();
  int answered = 0;
  for (int i = 0; i < 40; ++i) {
    request(1, 1);
    answered += receive_answer(40ms).empty() ? 0 : 1;
  }
  EXPECT_GT(answered, 5);
  EXPECT_LT(answered, 35);
}

TEST_F(PublisherTest, InputCutOffInAMessageStillEndsTheSession) {
  Bytes stream = stream_of(100);
  stream.pop_back();
  start(stream);
  EXPECT_EQ(receive_all(), expected(1, 99));
  EXPECT_EQ(finish(), Publisher::Outcome::kFinished);
  EXPECT_EQ(reader_->report().end, itch::feed::StreamEnd::kTruncated);
}

TEST_F(PublisherTest, DamagedInputNeverLooksLikeTheEnd) {
  Bytes stream = stream_of(100);
  stream.insert(stream.end(), {std::byte{0}, std::byte{0}, std::byte{1}});
  start(stream);
  greet();
  EXPECT_EQ(finish(), Publisher::Outcome::kBadInput);
  Messages received;
  while (const auto packet = receive(50ms)) {
    EXPECT_FALSE(packet->is_end_of_session());
    packet->for_each_message([&](std::uint64_t sequence, std::span<const std::byte> body) {
      received.emplace_back(sequence, copy(body));
    });
  }
  EXPECT_EQ(received, expected(1, 100)) << "what was good is still sent";
}

TEST_F(PublisherTest, MessageThatFitsInNoPacketIsAnError) {
  Bytes stream = stream_of(3);
  stream.push_back(std::byte{0x10});
  stream.push_back(std::byte{0});
  stream.resize(stream.size() + 0x1000);
  start(stream);
  greet();
  EXPECT_EQ(finish(), Publisher::Outcome::kMessageTooLong);
}

TEST_F(PublisherTest, StopsWhileWaitingAndWhileSending) {
  start(stream_of(10));
  publisher_->stop();
  EXPECT_EQ(finish(), Publisher::Outcome::kStopped);

  auto options = quick_options();
  options.packets_per_second = 1;
  start(stream_of(5000), options);
  greet();
  ASSERT_TRUE(receive());
  publisher_->stop();
  EXPECT_EQ(finish(), Publisher::Outcome::kStopped);
}

}  // namespace
