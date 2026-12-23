#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <system_error>

#include "bytes.hpp"
#include "itch/net/udp_socket.hpp"

namespace {

using namespace itch::net;
using namespace std::chrono_literals;

TEST(UdpSocket, SendsAndReceives) {
  UdpSocket a(Address::resolve("127.0.0.1", 0));
  UdpSocket b(Address::resolve("localhost", 0));
  ASSERT_NE(a.local().port(), 0);
  ASSERT_NE(a.local().port(), b.local().port());
  std::array<std::byte, 2000> buffer{};
  EXPECT_FALSE(b.receive(buffer)) << "and it doesn't wait";

  ASSERT_TRUE(a.send(text("hello"), b.local()));
  wait_for_packet({&a, &b}, 5s);
  const auto received = b.receive(buffer);
  ASSERT_TRUE(received);
  EXPECT_EQ(copy(received->packet), text("hello"));
  EXPECT_EQ(received->from, a.local());
  EXPECT_FALSE(b.receive(buffer));
  EXPECT_FALSE(a.receive(buffer));
}

TEST(UdpSocket, WaitingEndsWhenTheTimeIsOver) {
  UdpSocket socket(Address::resolve("127.0.0.1", 0));
  const auto start = std::chrono::steady_clock::now();
  wait_for_packet({&socket}, 20ms);
  EXPECT_GE(std::chrono::steady_clock::now() - start, 19ms);
}

TEST(UdpSocket, AddressInUseThrows) {
  UdpSocket socket(Address::resolve("127.0.0.1", 0));
  EXPECT_THROW(UdpSocket{socket.local()}, std::system_error);
}

TEST(UdpSocket, UnknownHostThrows) {
  EXPECT_THROW(Address::resolve("no.such.host.invalid", 1), std::system_error);
  EXPECT_THROW(Address::resolve("", 1), std::system_error);
}

TEST(UdpSocket, AddressAsText) {
  EXPECT_EQ(Address::resolve("127.0.0.1", 26400).to_string(), "127.0.0.1:26400");
}

}  // namespace
