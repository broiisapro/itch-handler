#include "itch/net/mold.hpp"

#include <algorithm>
#include <limits>

namespace itch::net {
namespace {

constexpr std::size_t kSequenceAt = 10;
constexpr std::size_t kCountAt = 18;

template <class Integer>
void store_be(Integer value, std::byte* out) {
  for (std::size_t i = sizeof(Integer); i-- > 0;) {
    out[i] = static_cast<std::byte>(value & 0xFFU);
    value = static_cast<Integer>(value >> 8U);
  }
}

// The caller makes sure that kHeaderBytes follow.
Header read_header(const std::byte* bytes) {
  Header header;
  std::transform(bytes, bytes + header.session.size(), header.session.begin(),
                 [](std::byte b) { return static_cast<char>(b); });
  header.sequence = load_be64(bytes + kSequenceAt);
  header.count = load_be16(bytes + kCountAt);
  return header;
}

}  // namespace

Session make_session(std::string_view name) {
  Session session;
  session.fill(' ');
  std::ranges::copy(name.substr(0, session.size()), session.begin());
  return session;
}

std::array<std::byte, kHeaderBytes> to_bytes(const Header& header) {
  std::array<std::byte, kHeaderBytes> bytes;
  std::ranges::transform(header.session, bytes.begin(),
                         [](char c) { return static_cast<std::byte>(c); });
  store_be(header.sequence, bytes.data() + kSequenceAt);
  store_be(header.count, bytes.data() + kCountAt);
  return bytes;
}

std::optional<Header> read_request(std::span<const std::byte> bytes) {
  if (bytes.size() != kHeaderBytes) {
    return std::nullopt;
  }
  return read_header(bytes.data());
}

std::optional<Packet> Packet::read(std::span<const std::byte> bytes) {
  if (bytes.size() < kHeaderBytes) {
    return std::nullopt;
  }
  const Packet packet(read_header(bytes.data()), bytes.subspan(kHeaderBytes));
  if (packet.messages() > std::numeric_limits<std::uint64_t>::max() - packet.sequence()) {
    return std::nullopt;
  }
  std::span<const std::byte> rest = packet.blocks_;
  for (std::uint16_t i = 0; i < packet.messages(); ++i) {
    if (rest.size() < kLengthBytes) {
      return std::nullopt;
    }
    const std::size_t block = kLengthBytes + load_be16(rest.data());
    if (rest.size() < block) {
      return std::nullopt;
    }
    rest = rest.subspan(block);
  }
  if (!rest.empty()) {
    return std::nullopt;
  }
  return packet;
}

PacketBuilder::PacketBuilder(const Session& session, std::size_t max_bytes)
    : header_{.session = session}, max_bytes_(std::max(max_bytes, kHeaderBytes)) {
  bytes_.reserve(max_bytes_);
  start(0);
}

void PacketBuilder::start(std::uint64_t sequence) {
  header_.sequence = sequence;
  header_.count = 0;
  bytes_.resize(kHeaderBytes);
  std::ranges::copy(to_bytes(header_), bytes_.begin());
}

bool PacketBuilder::add(std::span<const std::byte> message) {
  if (message.size() > std::numeric_limits<std::uint16_t>::max() ||
      kLengthBytes + message.size() > max_bytes_ - bytes_.size() ||
      header_.count == kEndOfSession - 1) {
    return false;
  }
  const std::size_t at = bytes_.size();
  bytes_.resize(at + kLengthBytes);
  store_be(static_cast<std::uint16_t>(message.size()), bytes_.data() + at);
  bytes_.insert(bytes_.end(), message.begin(), message.end());
  ++header_.count;
  store_be(header_.count, bytes_.data() + kCountAt);
  return true;
}

}  // namespace itch::net
