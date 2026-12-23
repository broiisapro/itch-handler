#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "itch/feed/reader.hpp"
#include "itch/net/disturber.hpp"
#include "itch/net/history.hpp"
#include "itch/net/mold.hpp"
#include "itch/net/udp_socket.hpp"

namespace itch::net {

struct PublisherOptions {
  std::string host = "127.0.0.1";
  std::uint16_t stream_port = 26400;   // 0 picks a free one
  std::uint16_t request_port = 26401;  // the same
  Session session = make_session("ITCH");
  // UDP doesn't tell a sender that it is too fast. 0 for no limit.
  double packets_per_second = 20'000;
  // How much of the stream can be asked for again.
  std::size_t history_bytes = std::size_t{256} << 20;
  Disturbance disturbance;
  std::chrono::milliseconds heartbeat{1000};
  // After the end of the stream, how long nobody must have asked for anything before run() returns.
  std::chrono::milliseconds linger{5000};
};

struct PublisherCounts {
  std::uint64_t messages = 0;
  std::uint64_t packets = 0;           // of the stream, each counted once, also when lost
  std::uint64_t requests = 0;          // to send messages again
  std::uint64_t requests_refused = 0;  // of those: another session, or messages it doesn't have
};

// Sends a stream as MoldUDP64 packets to one listener, and sends messages again on request.
//
// Nasdaq sends to a multicast group, which a container on a Mac can't do. So the listener speaks
// first here: a request for 0 messages, sent to the stream port, is a greeting. The stream starts
// with the first one and goes to whoever greeted last. A greeting is answered with a heartbeat,
// so the listener learns the session and the next sequence number even if a packet gets lost.
//
// Requests go to the other port. The answer is one packet, to the address that asked, with as many
// of the messages as fit. A request for messages that aren't there gets no answer.
//
// The disturbance applies to packets with messages. Which packets of the stream it hits depends
// only on the seed. Packets sent again have a pattern of their own, because their order depends on
// what was asked.
class Publisher {
 public:
  enum class Outcome : std::uint8_t {
    kFinished,        // all was sent, also when the input was cut off after a whole message
    kStopped,         // by stop()
    kBadInput,        // damaged or unreadable, as the reader's report says
    kMessageTooLong,  // for one packet
  };

  // Opens both ports. Throws std::system_error when it can't. The reader must outlive this.
  Publisher(const PublisherOptions& options, feed::Reader& reader);

  std::uint16_t stream_port() const { return stream_.local().port(); }
  std::uint16_t request_port() const { return requests_.local().port(); }

  // Waits for a listener, sends the stream, then marks the end of the session until nobody asks
  // any more. After bad input it returns without that mark, so no listener takes it for the end.
  Outcome run();

  // Makes run() return soon. Can be called from another thread and from a signal handler.
  void stop() noexcept { stopped_ = true; }

  const PublisherCounts& counts() const { return counts_; }

 private:
  using Clock = std::chrono::steady_clock;
  enum class Next : std::uint8_t { kPacket, kEnd, kTooLong };

  bool serve();
  void answer(const Header& request, const Address& from);
  void send_status(std::uint16_t count);
  Next fill_packet();
  void send_packet();

  PublisherOptions options_;
  feed::Reader& reader_;
  UdpSocket stream_;
  UdpSocket requests_;
  std::optional<Address> listener_;
  History history_;
  PacketBuilder packet_;
  PacketBuilder answer_;
  std::span<const std::byte> waiting_;  // read, but didn't fit in the last packet
  Disturber stream_disturber_;
  Disturber answer_disturber_;
  std::uint64_t answers_ = 0;
  bool ended_ = false;
  std::vector<std::byte> buffer_;
  PublisherCounts counts_;
  std::atomic<bool> stopped_ = false;
};

}  // namespace itch::net
