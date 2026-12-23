#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "itch/endian.hpp"

// MoldUDP64, the protocol that carries the feed over UDP, after Nasdaq's "MoldUDP64 Protocol
// Specification", version 1.00. Every packet starts with the same 20 bytes, big-endian:
//
//   0  10  session
//  10   8  sequence number of the first message in the packet
//  18   2  how many messages follow
//
// and each message has its length in 2 bytes in front. A request to send messages again is the
// header alone: the first message wanted, and how many.
namespace itch::net {

inline constexpr std::size_t kHeaderBytes = 20;
inline constexpr std::size_t kLengthBytes = 2;

// Our choice: with the headers of IP and UDP it fits in one Ethernet frame, with room to spare.
inline constexpr std::size_t kMaxPacketBytes = 1399;

inline constexpr std::uint16_t kHeartbeat = 0;
inline constexpr std::uint16_t kEndOfSession = 0xFFFF;

using Session = std::array<char, 10>;

// Pads with spaces on the right, and cuts off what doesn't fit.
Session make_session(std::string_view name);

struct Header {
  Session session{};
  // Of the next message to come, in a heartbeat and at the end of the session.
  std::uint64_t sequence = 0;
  std::uint16_t count = 0;

  bool operator==(const Header&) const = default;
};

std::array<std::byte, kHeaderBytes> to_bytes(const Header& header);

// A request is a header and nothing else. Nothing comes back when the size is wrong.
std::optional<Header> read_request(std::span<const std::byte> bytes);

// A packet of the stream, read from bytes that belong to the caller and must outlive it.
class Packet {
 public:
  // Nothing comes back when the bytes aren't exactly one packet: too few for the header or for
  // the messages it announces, too many, or sequence numbers beyond 64 bits.
  static std::optional<Packet> read(std::span<const std::byte> bytes);

  const Session& session() const { return header_.session; }
  std::uint64_t sequence() const { return header_.sequence; }
  bool is_heartbeat() const { return header_.count == kHeartbeat; }
  bool is_end_of_session() const { return header_.count == kEndOfSession; }

  // 0 for a heartbeat and for the end of the session.
  std::uint16_t messages() const { return is_end_of_session() ? std::uint16_t{0} : header_.count; }

  // Calls use(sequence number, bytes) for each message. A message can be empty.
  template <class Use>
  void for_each_message(Use use) const {
    std::size_t at = 0;
    for (std::uint16_t i = 0; i < messages(); ++i) {
      const std::size_t size = load_be16(blocks_.data() + at);
      use(header_.sequence + i, blocks_.subspan(at + kLengthBytes, size));
      at += kLengthBytes + size;
    }
  }

 private:
  Packet(const Header& header, std::span<const std::byte> blocks)
      : header_(header), blocks_(blocks) {}

  Header header_;
  std::span<const std::byte> blocks_;  // the messages, each with its length
};

// Fills one packet after the other. Memory is only allocated once.
class PacketBuilder {
 public:
  // `max_bytes` is the size that no packet exceeds. It is at least kHeaderBytes.
  explicit PacketBuilder(const Session& session, std::size_t max_bytes = kMaxPacketBytes);

  // Forgets the messages and starts a packet whose first message has this number.
  void start(std::uint64_t sequence);

  // Returns false and changes nothing when the message doesn't fit. If the packet is still empty
  // then, the message doesn't fit in any packet.
  bool add(std::span<const std::byte> message);

  std::uint16_t messages() const { return header_.count; }

  // The packet so far: a heartbeat while it has no messages. Valid until the next change.
  std::span<const std::byte> bytes() const { return bytes_; }

 private:
  Header header_;
  std::size_t max_bytes_;
  std::vector<std::byte> bytes_;
};

}  // namespace itch::net
