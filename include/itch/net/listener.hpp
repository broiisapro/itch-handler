#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

#include "itch/feed/source.hpp"
#include "itch/net/disturber.hpp"
#include "itch/net/mold.hpp"
#include "itch/net/udp_socket.hpp"

namespace itch::net {

// Why a listener gave up. As an std::error_code, each has a message for people.
enum class ListenerError : std::uint8_t {
  kNoAnswer = 1,    // no packet ever came
  kSilent,          // packets stopped before the end of the session
  kMissing,         // messages were lost, and asking for them again didn't help
  kSessionChanged,  // packets of another session came
  kEmptyMessage,    // a message without content, which a stream of ITCH can't hold
  kWrongEnd,        // the end of the session is marked before a message that exists
};

const std::error_category& listener_category() noexcept;
inline std::error_code make_error_code(ListenerError error) noexcept {
  return {static_cast<int>(error), listener_category()};
}

struct ListenerOptions {
  // Where the sender is. Requests go to the same host.
  std::string host = "127.0.0.1";
  std::uint16_t stream_port = 26400;
  std::uint16_t request_port = 26401;
  // What to do to arriving packets with messages, on purpose.
  Disturbance disturbance;
  // How long nothing may come from the sender. It sends a heartbeat every second.
  std::chrono::milliseconds patience{5000};
  // A gap is often only a late packet, so it gets this long before the first request.
  std::chrono::milliseconds reorder_wait{2};
  // The time before asking a second time. It doubles each time, up to half a second.
  std::chrono::milliseconds first_retry{20};
  // How often to ask for the same messages before giving up.
  int most_requests = 15;
  // How much to keep of what came after a gap. No more is asked for than there is room for.
  std::size_t held_bytes = std::size_t{64} << 20;
};

struct ListenerCounts {
  std::uint64_t packets = 0;     // with messages
  std::uint64_t duplicates = 0;  // of those: had nothing new
  std::uint64_t gaps = 0;
  std::uint64_t requests = 0;
  // The messages that never came, after kMissing.
  std::uint64_t first_missing = 0;
  std::uint64_t last_missing = 0;
};

// Receives a stream of MoldUDP64 packets and gives out what a file would hold: every message
// once, in order, with its length in front. So a feed::Reader reads it like a file:
//
//   feed::Reader reader(std::make_unique<net::Listener>(options));
//
// Gaps are found by the sequence numbers, also with the help of heartbeats and of the end of the
// session. What came after a gap is held until the gap is filled. There is never a silent hole:
// when messages stay missing, everything before them is given out, then the stream ends with
// kReadError and error() says why.
//
// It greets the sender first, as Publisher describes, and ignores packets from anywhere else.
class Listener final : public feed::ByteSource {
 public:
  // Throws std::system_error when the host can't be found or no socket can be opened.
  explicit Listener(const ListenerOptions& options);

  feed::StreamEnd end() const noexcept override {
    return error_ ? feed::StreamEnd::kReadError : feed::StreamEnd::kComplete;
  }
  std::error_code error() const noexcept override { return error_; }
  // Ends a wait for packets within a twentieth of a second, with the error operation_canceled.
  void cancel() noexcept override { cancelled_.store(true, std::memory_order_relaxed); }

  const ListenerCounts& counts() const noexcept { return counts_; }

 private:
  using Clock = std::chrono::steady_clock;

  // Messages that are missing, from the key in gaps_ to just before `end`.
  struct Gap {
    std::uint64_t end = 0;
    Clock::time_point due;  // for the next request
    int requests = 0;
  };

  std::size_t do_read(std::span<std::byte> out) override;
  bool receive(std::size_t enough);
  void take(std::span<const std::byte> bytes, bool is_answer);
  void take_messages(std::span<const std::byte> bytes);
  void expect(std::uint64_t next);
  void forget_requests(std::uint64_t begin, std::uint64_t end);
  bool fill(std::uint64_t begin, std::uint64_t end);
  void give_out(const Packet& packet);
  void ask();
  void greet();
  void wait();
  bool complete() const { return end_ && next_ >= *end_; }
  bool is_beyond_end(std::uint64_t next) const { return end_ && next > *end_; }

  ListenerOptions options_;
  Address sender_;
  Address resender_;
  UdpSocket socket_;
  std::vector<std::byte> buffer_;
  Disturber stream_disturber_;
  Disturber answer_disturber_;
  std::uint64_t answers_ = 0;

  std::optional<Session> session_;    // from the first packet
  std::optional<std::uint64_t> end_;  // the number after the last message
  std::uint64_t next_ = 1;            // of the next message to give out
  // The highest number that is known to come next. Every message from next_ to here is either in
  // a gap or held.
  std::uint64_t known_ = 1;
  std::map<std::uint64_t, Gap> gaps_;                     // by the first missing message
  std::map<std::uint64_t, std::vector<std::byte>> held_;  // packets, by their first message
  std::size_t held_size_ = 0;
  std::vector<std::byte> ready_;  // ready_[given_, end) can be given out
  std::size_t given_ = 0;

  Clock::time_point now_;  // read once in every round
  Clock::time_point last_heard_;
  Clock::time_point next_greeting_;
  // Relaxed is enough: it is only a wish to stop, and no other data comes with it.
  std::atomic<bool> cancelled_{false};
  std::error_code error_;
  ListenerCounts counts_;
};

}  // namespace itch::net

template <>
struct std::is_error_code_enum<itch::net::ListenerError> : std::true_type {};
