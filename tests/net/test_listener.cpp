#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "bytes.hpp"
#include "itch/feed/reader.hpp"
#include "itch/net/listener.hpp"
#include "itch/net/mold.hpp"
#include "itch/net/publisher.hpp"
#include "itch/net/udp_socket.hpp"

namespace {

using namespace itch::net;
using namespace std::chrono_literals;
using itch::feed::Reader;
using itch::feed::StreamEnd;

// Message n of a test stream: 1 to 50 bytes that depend on n.
Bytes message(std::uint64_t n) {
  Bytes result(1 + n * 7 % 50, static_cast<std::byte>(n));
  result.back() = static_cast<std::byte>(n >> 8U);
  return result;
}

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

struct Heard {
  std::vector<Bytes> messages;
  itch::feed::StreamReport report;
  ListenerCounts counts;
};

Heard listen(const ListenerOptions& options, std::chrono::milliseconds pause_after_start = 0ms) {
  auto listener = std::make_unique<Listener>(options);
  const ListenerCounts& counts = listener->counts();
  Reader reader(std::move(listener));
  Heard heard;
  for (auto body = reader.next(); !body.empty(); body = reader.next()) {
    if (heard.messages.empty()) {
      std::this_thread::sleep_for(pause_after_start);
    }
    heard.messages.push_back(copy(body));
  }
  heard.report = reader.report();
  heard.counts = counts;
  return heard;
}

// The first `count` messages of the test stream, each once and in order.
void expect_messages(const Heard& heard, std::uint64_t count) {
  ASSERT_EQ(heard.messages.size(), count);
  for (std::uint64_t n = 1; n <= count; ++n) {
    ASSERT_EQ(heard.messages[n - 1], message(n)) << n;
  }
}

// Sends `messages` with the real sender to one listener, and returns what that heard.
Heard send_and_listen(std::uint64_t messages, PublisherOptions sending, ListenerOptions listening,
                      std::chrono::milliseconds pause_after_start = 0ms) {
  sending.stream_port = 0;
  sending.request_port = 0;
  const Bytes stream = stream_of(messages);
  Reader reader(std::make_unique<itch::feed::MemorySource>(stream));
  Publisher publisher(sending, reader);
  listening.stream_port = publisher.stream_port();
  listening.request_port = publisher.request_port();
  std::thread thread([&] { publisher.run(); });
  Heard heard = listen(listening, pause_after_start);
  publisher.stop();
  thread.join();
  return heard;
}

struct Rates {
  double loss;
  double reorder;
  double duplicate;
};

class ListenerAtRates : public testing::TestWithParam<Rates> {};

// 100,000 messages are about 2,000 packets.
TEST_P(ListenerAtRates, HearsExactlyWhatTheFileHolds) {
  const auto [loss, reorder, duplicate] = GetParam();
  PublisherOptions sending;
  sending.disturbance = {.loss = loss, .reorder = reorder, .duplicate = duplicate, .seed = 1};
  const Heard heard = send_and_listen(100'000, sending, {});
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 100'000);
  if (loss > 0) {
    EXPECT_GT(heard.counts.gaps, 0U);
    EXPECT_GT(heard.counts.requests, 0U);
  }
  if (duplicate > 0) {
    EXPECT_GT(heard.counts.duplicates, 0U);
  }
}

INSTANTIATE_TEST_SUITE_P(LossReorderDuplicate, ListenerAtRates,
                         testing::Values(Rates{0, 0, 0}, Rates{0.01, 0, 0}, Rates{0.1, 0, 0},
                                         Rates{0, 0.1, 0.1}, Rates{0.01, 0.1, 0.1},
                                         Rates{0.1, 0.1, 0.1}, Rates{0.4, 0.4, 0.4}));

TEST(ListenerWithPublisher, LosesPacketsByItselfWhenAsked) {
  ListenerOptions listening;
  listening.disturbance = {.loss = 0.1, .reorder = 0.1, .duplicate = 0.1, .seed = 3};
  const Heard heard = send_and_listen(100'000, {}, listening);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 100'000);
  EXPECT_GT(heard.counts.gaps, 100U);
  EXPECT_GT(heard.counts.duplicates, 100U);
}

TEST(ListenerWithPublisher, HoldsOnlySoMuch) {
  PublisherOptions sending;
  sending.disturbance = {.loss = 0.1, .reorder = 0.1, .seed = 1};
  ListenerOptions listening;
  listening.held_bytes = 5000;  // about four packets
  const Heard heard = send_and_listen(10'000, sending, listening);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 10'000);
}

TEST(ListenerWithPublisher, CatchesUpAfterAPause) {
  PublisherOptions sending;
  sending.packets_per_second = 0;  // more at once than a socket can keep
  const Heard heard = send_and_listen(1'000'000, sending, {}, 200ms);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 1'000'000);
}

TEST(ListenerWithPublisher, MessagesThatTheSenderForgotAreAnError) {
  PublisherOptions sending;
  sending.packets_per_second = 0;
  sending.history_bytes = 0;  // still the newest megabyte
  sending.disturbance = {.loss = 0.2, .seed = 1};
  ListenerOptions listening;
  listening.first_retry = 1ms;
  listening.most_requests = 5;
  const Heard heard = send_and_listen(1'000'000, sending, listening, 200ms);
  EXPECT_EQ(heard.report.end, StreamEnd::kReadError);
  EXPECT_EQ(heard.report.error, ListenerError::kMissing);
  ASSERT_LT(heard.messages.size(), 1'000'000U);
  expect_messages(heard, heard.messages.size());
  EXPECT_EQ(heard.counts.first_missing, heard.messages.size() + 1);
}

// A sender that follows a script, on a thread, once a listener has greeted it.
class FakeSender {
 public:
  explicit FakeSender(std::function<void(FakeSender&)> script)
      : thread_([this, script = std::move(script)] {
          while (!stop_ && !listener_) {
            wait_for_packet({&stream_}, 5ms);
            if (const auto received = stream_.receive(buffer_)) {
              EXPECT_EQ(read_request(received->packet), (Header{make_session(""), 0, 0}));
              listener_ = received->from;
            }
          }
          if (listener_) {
            script(*this);
          }
        }) {}

  ~FakeSender() {
    stop_ = true;
    thread_.join();
  }

  ListenerOptions options() const {
    ListenerOptions options;
    options.stream_port = stream_.local().port();
    options.request_port = requests_.local().port();
    options.first_retry = 1ms;
    return options;
  }

  // Messages `first` to `last` of the test stream, in one packet.
  static Bytes packet(std::uint64_t first, std::uint64_t last, std::string_view session = "FAKE") {
    PacketBuilder builder(make_session(session), 9000);
    builder.start(first);
    for (std::uint64_t n = first; n <= last; ++n) {
      EXPECT_TRUE(builder.add(message(n)));
    }
    return copy(builder.bytes());
  }

  void send(std::uint64_t first, std::uint64_t last) { send(packet(first, last)); }
  void send(const Bytes& bytes) { stream_.send(bytes, *listener_); }
  void heartbeat(std::uint64_t next) { status(next, kHeartbeat); }
  void end(std::uint64_t next) { status(next, kEndOfSession); }

  // The next request, or nothing when the test is over.
  std::optional<Header> request() {
    while (!stop_) {
      wait_for_packet({&requests_}, 5ms);
      if (const auto received = requests_.receive(buffer_)) {
        EXPECT_EQ(received->from, *listener_);
        const auto header = read_request(received->packet);
        EXPECT_TRUE(header);
        return header;
      }
    }
    return std::nullopt;
  }
  void answer(std::uint64_t first, std::uint64_t last) {
    requests_.send(packet(first, last), *listener_);
  }

  // Answers requests for messages up to `last`, with at most `most` messages each.
  void answer_all(std::uint64_t last, std::uint64_t most) {
    while (const auto wanted = request()) {
      EXPECT_EQ(wanted->session, make_session("FAKE"));
      EXPECT_GT(wanted->count, 0);
      EXPECT_LE(wanted->sequence + wanted->count - 1, last) << "beyond what is known";
      answer(wanted->sequence, wanted->sequence + std::min<std::uint64_t>(wanted->count, most) - 1);
    }
  }

  const Address& listener() const { return *listener_; }
  bool is_over() const { return stop_; }

 private:
  void status(std::uint64_t next, std::uint16_t count) {
    stream_.send(to_bytes({make_session("FAKE"), next, count}), *listener_);
  }

  std::array<std::byte, 65536> buffer_{};
  UdpSocket stream_{Address::resolve("127.0.0.1", 0)};
  UdpSocket requests_{Address::resolve("127.0.0.1", 0)};
  std::optional<Address> listener_;
  std::atomic<bool> stop_ = false;
  std::thread thread_;  // last, because it uses all the others
};

TEST(Listener, LatePacketIsNoReasonToAsk) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 5);
    s.send(11, 15);
    std::this_thread::sleep_for(50ms);
    s.send(6, 10);
    s.end(16);
  });
  auto options = sender.options();
  options.reorder_wait = 10s;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete);
  expect_messages(heard, 15);
  EXPECT_EQ(heard.counts.requests, 0U);
  EXPECT_EQ(heard.counts.packets, 3U);
  EXPECT_EQ(heard.counts.duplicates, 0U);
}

TEST(Listener, HeartbeatShowsThatTheLastPacketIsMissing) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 5);
    s.heartbeat(9);
    EXPECT_EQ(s.request(), (Header{make_session("FAKE"), 6, 3}));
    s.answer(6, 8);
    s.end(9);
  });
  const Heard heard = listen(sender.options());
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete);
  expect_messages(heard, 8);
}

TEST(Listener, EndOfSessionShowsItToo) {
  FakeSender sender([](FakeSender& s) {
    s.end(9);
    s.answer_all(8, 100);
  });
  const Heard heard = listen(sender.options());
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete);
  expect_messages(heard, 8);
}

// A listener that comes late asks for everything before, and gets it in small parts.
TEST(Listener, LongGapIsFilledInParts) {
  FakeSender sender([](FakeSender& s) {
    s.send(100'001, 100'010);
    s.end(100'011);
    s.answer_all(100'010, 30);
  });
  const Heard heard = listen(sender.options());
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete);
  expect_messages(heard, 100'010);
  EXPECT_EQ(heard.counts.gaps, 1U);
}

// Packets can be cut differently when they are sent again.
TEST(Listener, OverlappingPacketsGiveEachMessageOnce) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 4);
    s.send(3, 6);
    s.send(10, 14);
    s.send(12, 20);
    s.send(11, 13);
    s.send(5, 9);
    s.send(1, 20);
    s.end(21);
  });
  auto options = sender.options();
  options.reorder_wait = 10s;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete);
  expect_messages(heard, 20);
  EXPECT_EQ(heard.counts.duplicates, 2U) << "11 to 13, and the last one";
}

// The same number can start a short and a long packet.
TEST(Listener, LongerPacketReplacesAShorterOne) {
  FakeSender sender([](FakeSender& s) {
    s.send(5, 6);
    s.send(5, 12);
    s.send(5, 7);
    s.send(1, 4);
    s.end(13);
  });
  auto options = sender.options();
  options.reorder_wait = 10s;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete);
  expect_messages(heard, 12);
}

// Without room, a packet counts as lost and is asked for later. Once there is room again, it holds
// packets as before.
TEST(Listener, HoldsNoMoreThanItMayAndAsksAgainLater) {
  FakeSender sender([](FakeSender& s) {
    const auto next_beyond = [&s](std::uint64_t sequence) {
      auto wanted = s.request();
      while (wanted && wanted->sequence <= sequence) {  // asked again before the answer came
        wanted = s.request();
      }
      return wanted ? wanted->sequence : 0;
    };
    s.send(1, 5);
    s.send(11, 60);
    s.send(61, 110);  // no room, but no heartbeat is needed to know of it
    EXPECT_EQ(next_beyond(0), 6U);
    s.answer(6, 10);
    EXPECT_EQ(next_beyond(6), 61U);
    s.answer(61, 110);
    s.send(116, 120);  // room again
    s.end(121);
    EXPECT_EQ(next_beyond(61), 111U);
    s.answer(111, 115);
    EXPECT_EQ(next_beyond(111), 0U) << "nothing else was missing";
  });
  auto options = sender.options();
  options.held_bytes = 1000;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete);
  expect_messages(heard, 120);
}

// Answers that don't fit would be thrown away and asked for again and again.
TEST(Listener, AsksForNoMoreThanThereIsRoomFor) {
  std::set<std::uint64_t> asked_for;
  {
    FakeSender sender([&asked_for](FakeSender& s) {
      for (std::uint64_t first = 11; first <= 191; first += 10) {
        s.send(first, first + 4);
      }
      s.end(196);
      const auto start = std::chrono::steady_clock::now();
      while (std::chrono::steady_clock::now() - start < 100ms) {
        if (const auto wanted = s.request()) {
          asked_for.insert(wanted->sequence);
        }
      }
      s.answer_all(195, 100);
    });
    auto options = sender.options();
    options.held_bytes = 6000;  // 19 small packets are held, and then two large ones fit
    options.first_retry = 20ms;
    const Heard heard = listen(options);
    EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
    expect_messages(heard, 195);
  }
  EXPECT_GE(asked_for.size(), 2U);
  EXPECT_LE(asked_for.size(), 3U);
}

TEST(Listener, AnswerWithoutRoomIsNotCountedAsNoAnswer) {
  FakeSender sender([](FakeSender& s) {
    const auto request_for = [&s](std::uint64_t sequence) {
      auto wanted = s.request();
      while (wanted && wanted->sequence != sequence) {
        wanted = s.request();
      }
    };
    s.send(1, 5);
    s.send(11, 15);
    s.heartbeat(21);
    request_for(16);
    s.send(21, 65);  // these take all the room
    s.send(66, 110);
    s.send(111, 155);
    s.answer(16, 20);  // no room
    s.answer(6, 10);
    s.end(156);
    request_for(16);  // the first of two requests stays without an answer
    request_for(16);
    s.answer(16, 20);
  });
  auto options = sender.options();
  options.held_bytes = 3000;
  options.first_retry = 200ms;
  options.most_requests = 2;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 155);
}

// Messages 6 and 7 come one by one, each only after the last request that was left for it, and 13
// to 17 never. So the listener has given up on the second gap before the first one is filled.
TEST(Listener, GivesUpOnlyWhenAllBeforeTheHoleWasGivenOut) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 5);
    s.send(8, 12);
    s.send(18, 22);
    std::map<std::uint64_t, int> requests;
    while (const auto wanted = s.request()) {
      if (++requests[wanted->sequence] == 3 && wanted->sequence < 8) {
        s.answer(wanted->sequence, wanted->sequence);
      }
    }
  });
  auto options = sender.options();
  options.first_retry = 200ms;  // requests after 0, 200 and 600 ms, and it gives up after 1100
  options.most_requests = 3;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.error, ListenerError::kMissing);
  expect_messages(heard, 12);
  EXPECT_EQ(heard.counts.first_missing, 13U);
  EXPECT_EQ(heard.counts.last_missing, 17U);
}

TEST(Listener, SenderThatNeverAnswersIsAnError) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 5);
    s.send(8, 9);
    while (s.request()) {
      s.heartbeat(10);  // it isn't silent
    }
  });
  auto options = sender.options();
  options.most_requests = 4;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kReadError);
  EXPECT_EQ(heard.report.error, ListenerError::kMissing);
  expect_messages(heard, 5);
  EXPECT_EQ(heard.counts.first_missing, 6U);
  EXPECT_EQ(heard.counts.last_missing, 7U);
  EXPECT_EQ(heard.counts.requests, 4U);
}

TEST(Listener, NobodyThereIsAnError) {
  ListenerOptions options;
  options.stream_port = UdpSocket(Address::resolve("127.0.0.1", 0)).local().port();
  options.patience = 100ms;
  const auto start = std::chrono::steady_clock::now();
  const Heard heard = listen(options);
  EXPECT_GE(std::chrono::steady_clock::now() - start, 100ms);
  EXPECT_EQ(heard.report.end, StreamEnd::kReadError);
  EXPECT_EQ(heard.report.error, ListenerError::kNoAnswer);
  EXPECT_TRUE(heard.messages.empty());
}

TEST(Listener, GreetsAgainUntilTheSenderIsThere) {
  UdpSocket place(Address::resolve("127.0.0.1", 0));  // hears the greetings, but says nothing
  ListenerOptions options;
  options.stream_port = place.local().port();
  options.patience = 700ms;
  listen(options);
  std::array<std::byte, 100> buffer{};
  int greetings = 0;
  while (place.receive(buffer)) {
    ++greetings;
  }
  EXPECT_GE(greetings, 2);
  EXPECT_LE(greetings, 10);
}

TEST(Listener, SilenceBeforeTheEndIsAnError) {
  FakeSender sender([](FakeSender& s) { s.send(1, 5); });
  auto options = sender.options();
  options.patience = 300ms;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kReadError);
  EXPECT_EQ(heard.report.error, ListenerError::kSilent);
  expect_messages(heard, 5);
}

TEST(Listener, HeartbeatsAreNoSilence) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 5);
    for (int i = 0; i < 15; ++i) {  // longer than the patience
      std::this_thread::sleep_for(100ms);
      s.heartbeat(6);
    }
    s.end(6);
  });
  auto options = sender.options();
  options.patience = 1s;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 5);
}

TEST(Listener, AnotherSessionIsAnError) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 5);
    s.send(FakeSender::packet(6, 7, "NEXT DAY"));
  });
  const Heard heard = listen(sender.options());
  EXPECT_EQ(heard.report.end, StreamEnd::kReadError);
  EXPECT_EQ(heard.report.error, ListenerError::kSessionChanged);
  expect_messages(heard, 5);
}

void expect_wrong_end(std::function<void(FakeSender&)> script, std::uint64_t messages) {
  FakeSender sender(std::move(script));
  auto options = sender.options();
  options.reorder_wait = 10s;  // so nothing is asked for
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kReadError);
  EXPECT_EQ(heard.report.error, ListenerError::kWrongEnd) << heard.report.error.message();
  expect_messages(heard, messages);
}

// Messages 11 to 15 must not disappear without a word.
TEST(Listener, EndBelowMessagesThatArrivedIsAnError) {
  expect_wrong_end(
      [](FakeSender& s) {
        s.send(1, 5);
        s.send(11, 15);
        s.end(6);
      },
      5);
}

TEST(Listener, EndBelowMessagesThatWereGivenOutIsAnError) {
  expect_wrong_end(
      [](FakeSender& s) {
        s.send(1, 5);
        s.end(4);
      },
      5);
}

TEST(Listener, EndBelowTheNumberOfAHeartbeatIsAnError) {
  expect_wrong_end(
      [](FakeSender& s) {
        s.send(1, 5);
        s.heartbeat(9);
        s.end(6);
      },
      5);
}

// While 6 and 7 are missing, the listener is still there to notice what comes after the end.
TEST(Listener, AnythingBeyondTheEndIsAnError) {
  const auto after_the_end = [](std::function<void(FakeSender&)> next) {
    return [next = std::move(next)](FakeSender& s) {
      s.send(1, 5);
      s.end(8);
      next(s);
    };
  };
  expect_wrong_end(after_the_end([](FakeSender& s) { s.send(8, 9); }), 5);
  expect_wrong_end(after_the_end([](FakeSender& s) { s.send(6, 9); }), 5);
  expect_wrong_end(after_the_end([](FakeSender& s) { s.heartbeat(9); }), 5);
  expect_wrong_end(after_the_end([](FakeSender& s) { s.end(9); }), 5);
}

TEST(Listener, SameEndTwiceIsFine) {
  FakeSender sender([](FakeSender& s) {
    s.send(1, 5);
    s.end(8);
    s.heartbeat(8);
    s.end(8);
    s.send(6, 7);
  });
  auto options = sender.options();
  options.reorder_wait = 10s;
  const Heard heard = listen(options);
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 7);
}

// Sends one message, and then nothing but heartbeats for as long as the test runs.
void send_heartbeats_only(FakeSender& s) {
  s.send(1, 1);
  while (!s.is_over()) {
    s.heartbeat(2);
    std::this_thread::sleep_for(20ms);
  }
}

TEST(Listener, ReaderWithTwoThreadsCanBeDestroyedWhileItWaits) {
  FakeSender sender(send_heartbeats_only);
  std::optional<Reader> reader;
  reader.emplace(std::make_unique<Listener>(sender.options()),
                 itch::feed::ReaderOptions{.block_size = 1, .threads = 2});
  EXPECT_EQ(copy(reader->next()), message(1));
  const auto start = std::chrono::steady_clock::now();
  reader.reset();
  EXPECT_LT(std::chrono::steady_clock::now() - start, 1s);
}

TEST(Listener, CancelEndsThisReadAndEveryLaterOne) {
  FakeSender sender(send_heartbeats_only);
  Listener listener(sender.options());
  std::array<std::byte, 100> bytes{};
  EXPECT_EQ(listener.read(bytes), 2 + message(1).size());
  std::thread other([&] {
    std::this_thread::sleep_for(50ms);
    listener.cancel();
  });
  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(listener.read(bytes), 0U);
  EXPECT_LT(std::chrono::steady_clock::now() - start, 1s);
  other.join();
  EXPECT_EQ(listener.end(), StreamEnd::kReadError);
  EXPECT_EQ(listener.error(), std::errc::operation_canceled);
  EXPECT_EQ(listener.read(bytes), 0U);
}

// In a stream of messages with their lengths, a length of 0 would look like the end.
TEST(Listener, EmptyMessageIsAnError) {
  FakeSender sender([](FakeSender& s) {
    PacketBuilder builder(make_session("FAKE"));
    builder.start(1);
    builder.add(message(1));
    builder.add({});
    builder.add(message(3));
    s.send(copy(builder.bytes()));
    s.end(4);
  });
  const Heard heard = listen(sender.options());
  EXPECT_EQ(heard.report.end, StreamEnd::kReadError);
  EXPECT_EQ(heard.report.error, ListenerError::kEmptyMessage);
  expect_messages(heard, 1);
}

TEST(Listener, StrangersAndBrokenPacketsAreIgnored) {
  FakeSender sender([](FakeSender& s) {
    UdpSocket stranger(Address::resolve("127.0.0.1", 0));
    s.send(1, 5);
    stranger.send(FakeSender::packet(6, 7, "OTHER"), s.listener());
    stranger.send(FakeSender::packet(6, 7), s.listener());
    std::mt19937_64 random{1};
    for (int i = 0; i < 100; ++i) {
      Bytes junk = FakeSender::packet(6, 9);
      junk.resize(random() % junk.size());  // cut off, so never valid
      s.send(junk);
    }
    s.send(6, 9);
    s.end(10);
  });
  const Heard heard = listen(sender.options());
  EXPECT_EQ(heard.report.end, StreamEnd::kComplete) << heard.report.error.message();
  expect_messages(heard, 9);
  EXPECT_EQ(heard.counts.packets, 2U);
}

TEST(Listener, ErrorsHaveMessagesForPeople) {
  for (const auto error :
       {ListenerError::kNoAnswer, ListenerError::kSilent, ListenerError::kMissing,
        ListenerError::kSessionChanged, ListenerError::kEmptyMessage, ListenerError::kWrongEnd}) {
    const std::error_code code = error;
    EXPECT_GT(code.message().size(), 20U);
    EXPECT_EQ(code.message().find("nknown"), std::string::npos) << code.message();
  }
}

TEST(Listener, UnknownHostThrows) {
  ListenerOptions options;
  options.host = "no.such.host.invalid";
  EXPECT_THROW(Listener{options}, std::system_error);
}

}  // namespace
