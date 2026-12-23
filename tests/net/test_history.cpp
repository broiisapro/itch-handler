#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "bytes.hpp"
#include "itch/net/history.hpp"

namespace {

using itch::net::History;

// Message n: 0 to 59 bytes, all of the value n.
Bytes message(std::uint64_t n) { return Bytes(n * 7 % 60, static_cast<std::byte>(n)); }

TEST(History, NumbersStartAtOne) {
  History history(1000);
  EXPECT_EQ(history.next(), 1U);
  EXPECT_FALSE(history.find(0));
  EXPECT_FALSE(history.find(1));
  history.add(text("abc"));
  history.add({});
  EXPECT_EQ(history.next(), 3U);
  EXPECT_FALSE(history.find(0));
  ASSERT_TRUE(history.find(1));
  EXPECT_EQ(copy(*history.find(1)), text("abc"));
  ASSERT_TRUE(history.find(2));
  EXPECT_TRUE(history.find(2)->empty());
  EXPECT_FALSE(history.find(3));
}

TEST(History, FindsEveryMessageWhileThereIsRoom) {
  constexpr std::uint64_t kMessages = 200'000;  // about 6 MB, so several blocks
  History history(std::size_t{100} << 20);
  for (std::uint64_t n = 1; n <= kMessages; ++n) {
    history.add(message(n));
  }
  for (std::uint64_t n = 1; n <= kMessages; ++n) {
    const auto found = history.find(n);
    ASSERT_TRUE(found) << n;
    ASSERT_EQ(copy(*found), message(n)) << n;
  }
}

TEST(History, ForgetsTheOldestWhenFull) {
  constexpr std::uint64_t kMessages = 1'000'000;  // about 33 MB with their places
  constexpr std::size_t kRoom = std::size_t{8} << 20;
  History history(kRoom);
  for (std::uint64_t n = 1; n <= kMessages; ++n) {
    history.add(message(n));
    ASSERT_TRUE(history.find(n)) << "the newest is always there";
  }
  std::uint64_t oldest = kMessages;
  std::size_t kept = 0;
  while (const auto found = history.find(oldest)) {
    ASSERT_EQ(copy(*found), message(oldest));
    kept += found->size() + sizeof(std::uint32_t);
    --oldest;
  }
  EXPECT_LE(kept, kRoom);
  EXPECT_GT(kept, kRoom - (std::size_t{3} << 20)) << "but not much less than allowed";
  for (std::uint64_t n = 1; n <= oldest; n += 997) {
    ASSERT_FALSE(history.find(n)) << "no holes: everything older is gone too";
  }
}

TEST(History, KeepsTheNewestWithoutAnyRoom) {
  History history(0);
  history.add(text("a"));
  history.add(text("b"));
  ASSERT_TRUE(history.find(2));
  EXPECT_EQ(copy(*history.find(2)), text("b"));
}

TEST(History, LongMessage) {
  History history(std::size_t{10} << 20);
  const Bytes longest(0xFFFF, std::byte{7});
  for (int i = 0; i < 40; ++i) {
    history.add(longest);
  }
  for (std::uint64_t n = 1; n <= 40; ++n) {
    ASSERT_TRUE(history.find(n));
    EXPECT_EQ(copy(*history.find(n)), longest);
  }
}

}  // namespace
