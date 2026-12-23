#pragma once

#include <netinet/in.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>

namespace itch::net {

// An IPv4 address with a port.
class Address {
 public:
  Address() = default;
  explicit Address(const sockaddr_in& raw) : raw_(raw) {}

  // `host` is a name or a number. Throws std::system_error when it can't be found.
  static Address resolve(const std::string& host, std::uint16_t port);

  std::uint16_t port() const { return ntohs(raw_.sin_port); }
  std::string to_string() const;
  const sockaddr_in& raw() const { return raw_; }

  bool operator==(const Address& other) const {
    return raw_.sin_addr.s_addr == other.raw_.sin_addr.s_addr &&
           raw_.sin_port == other.raw_.sin_port;
  }

 private:
  sockaddr_in raw_{};
};

// A UDP socket. Neither sending nor receiving ever waits.
class UdpSocket {
 public:
  // Port 0 picks a free one. Throws std::system_error when the address can't be used.
  explicit UdpSocket(const Address& local);
  ~UdpSocket();
  UdpSocket(const UdpSocket&) = delete;
  UdpSocket& operator=(const UdpSocket&) = delete;

  const Address& local() const { return local_; }

  // Returns false when the system didn't take the packet, for example because its buffer is full.
  // To the other side that is a lost packet like any other.
  bool send(std::span<const std::byte> packet, const Address& to);

  struct Received {
    std::span<const std::byte> packet;  // in the caller's buffer
    Address from;
  };
  // Nothing when no packet is waiting. Throws std::system_error when the socket is broken.
  std::optional<Received> receive(std::span<std::byte> buffer);

  int descriptor() const { return descriptor_; }

 private:
  int descriptor_;
  Address local_;
};

// Waits until one of the sockets has a packet, a signal comes, or the time is over.
void wait_for_packet(std::initializer_list<const UdpSocket*> sockets,
                     std::chrono::nanoseconds longest);

}  // namespace itch::net
