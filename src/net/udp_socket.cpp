#include "itch/net/udp_socket.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <memory>
#include <system_error>

namespace itch::net {
namespace {

[[noreturn]] void fail(int error, const std::string& what) {
  throw std::system_error(error, std::generic_category(), what);
}

const sockaddr* plain(const sockaddr_in& address) {
  return reinterpret_cast<const sockaddr*>(&address);
}

// Packets that arrive while the program is busy wait in this buffer. The most that systems allow
// differs, so this asks for less and less until it is accepted.
void enlarge_buffer(int descriptor) {
  for (int size = 8 << 20; size >= 1 << 18; size /= 2) {
    if (setsockopt(descriptor, SOL_SOCKET, SO_RCVBUF, &size, sizeof size) == 0) {
      return;
    }
  }
}

}  // namespace

Address Address::resolve(const std::string& host, std::uint16_t port) {
  addrinfo wanted{};
  wanted.ai_family = AF_INET;
  wanted.ai_socktype = SOCK_DGRAM;
  addrinfo* found = nullptr;
  const int result = getaddrinfo(host.c_str(), nullptr, &wanted, &found);
  if (result != 0) {
    fail(EADDRNOTAVAIL, "can't find the host '" + host + "' (" + gai_strerror(result) + ")");
  }
  const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> owner(found, &freeaddrinfo);
  Address address(*reinterpret_cast<const sockaddr_in*>(found->ai_addr));
  address.raw_.sin_port = htons(port);
  return address;
}

std::string Address::to_string() const {
  std::array<char, INET_ADDRSTRLEN> text{};
  inet_ntop(AF_INET, &raw_.sin_addr, text.data(), text.size());
  return std::string(text.data()) + ":" + std::to_string(port());
}

UdpSocket::UdpSocket(const Address& local) : descriptor_(socket(AF_INET, SOCK_DGRAM, 0)) {
  if (descriptor_ < 0) {
    fail(errno, "can't open a UDP socket");
  }
  enlarge_buffer(descriptor_);
  sockaddr_in bound{};
  socklen_t size = sizeof bound;
  if (fcntl(descriptor_, F_SETFL, O_NONBLOCK) != 0 ||
      fcntl(descriptor_, F_SETFD, FD_CLOEXEC) != 0 ||
      bind(descriptor_, plain(local.raw()), sizeof local.raw()) != 0 ||
      getsockname(descriptor_, reinterpret_cast<sockaddr*>(&bound), &size) != 0) {
    const int error = errno;
    close(descriptor_);
    fail(error, "can't use UDP " + local.to_string());
  }
  local_ = Address(bound);
}

UdpSocket::~UdpSocket() { close(descriptor_); }

bool UdpSocket::send(std::span<const std::byte> packet, const Address& to) {
  while (true) {
    if (sendto(descriptor_, packet.data(), packet.size(), 0, plain(to.raw()), sizeof to.raw()) >=
        0) {
      return true;
    }
    if (errno != EINTR) {
      return false;
    }
  }
}

std::optional<UdpSocket::Received> UdpSocket::receive(std::span<std::byte> buffer) {
  while (true) {
    sockaddr_in from{};
    socklen_t size = sizeof from;
    const ssize_t received = recvfrom(descriptor_, buffer.data(), buffer.size(), 0,
                                      reinterpret_cast<sockaddr*>(&from), &size);
    if (received >= 0) {
      return Received{buffer.first(static_cast<std::size_t>(received)), Address(from)};
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      return std::nullopt;
    }
    // Some systems report here that an earlier packet found nobody. That isn't about this one.
    if (errno != EINTR && errno != ECONNREFUSED) {
      fail(errno, "can't receive on UDP " + local_.to_string());
    }
  }
}

void wait_for_packet(std::initializer_list<const UdpSocket*> sockets,
                     std::chrono::nanoseconds longest) {
  std::array<pollfd, 4> waiting{};
  const std::size_t count = std::min(sockets.size(), waiting.size());
  std::transform(sockets.begin(), sockets.begin() + static_cast<std::ptrdiff_t>(count),
                 waiting.begin(), [](const UdpSocket* socket) {
                   return pollfd{.fd = socket->descriptor(), .events = POLLIN, .revents = 0};
                 });
  const auto rounded_up = std::chrono::ceil<std::chrono::milliseconds>(longest).count();
  poll(waiting.data(), static_cast<nfds_t>(count),
       static_cast<int>(std::clamp<decltype(rounded_up)>(rounded_up, 0, 60'000)));
}

}  // namespace itch::net
