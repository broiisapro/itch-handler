#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <future>
#include <string>
#include <thread>
#include <vector>

#include "itch/feed/spsc_ring.hpp"

#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define SLOWED_DOWN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define SLOWED_DOWN 1
#endif
#endif

namespace {

using itch::feed::SpscRing;
using namespace std::chrono_literals;

// 100 million, and fewer where a sanitizer makes each step many times slower. ITCH_RING_ITEMS
// overrules both.
std::uint64_t stress_items() {
  if (const char* wanted = std::getenv("ITCH_RING_ITEMS")) return std::stoull(wanted);
#ifdef SLOWED_DOWN
  return 3'000'000;
#else
  return 100'000'000;
#endif
}

// Plain numbers, not atomic ones, that belong together. Seeing half of an item, an old one or the
// next one makes them disagree.
struct Item {
  std::uint64_t number = 0;
  std::uint64_t mixed = 0;
};
std::uint64_t mix(std::uint64_t number) { return (number + 1) * 0x9E3779B97F4A7C15U; }

// How many of `count` items arrived wrong.
std::uint64_t pass_through(std::uint64_t count, std::size_t slots) {
  SpscRing<Item> ring(slots);
  std::thread producer([&] {
    for (std::uint64_t i = 0; i < count; ++i) {
      Item* const item = ring.claim();
      if (item == nullptr) return;
      item->number = i;
      item->mixed = mix(i);
      ring.publish();
    }
  });
  std::uint64_t wrong = 0;
  for (std::uint64_t i = 0; i < count; ++i) {
    Item& item = ring.peek();
    if (item.number != i || item.mixed != mix(i)) ++wrong;
    item = {};  // so that a slot that comes back too early is noticed by the producer's next user
    ring.release();
  }
  producer.join();
  return wrong;
}

TEST(Ring, StressTestPassesEveryItemOnceAndInOrder) {
  EXPECT_EQ(pass_through(stress_items(), 1024), 0U);
}

// With few slots, both sides wait and wake each other nearly all the time.
TEST(Ring, FewSlotsPassEveryItemOnceAndInOrder) {
  for (const std::size_t slots : {1U, 2U, 3U, 4U}) {
    SCOPED_TRACE(slots);
    EXPECT_EQ(pass_through(100'000, slots), 0U);
  }
}

TEST(Ring, SlotsAreUsedAgainWithTheirContent) {
  int prepared = 0;
  SpscRing<int> ring(3, [&](int& item) { item = 10 * ++prepared; });
  EXPECT_EQ(prepared, 3);
  std::vector<int*> slots;
  for (int i = 0; i < 6; ++i) {
    int* const slot = ring.claim();
    ASSERT_NE(slot, nullptr);
    EXPECT_EQ(*slot, 10 * (i % 3 + 1));
    slots.push_back(slot);
    ring.publish();
    EXPECT_EQ(&ring.peek(), slot) << "the item was copied";
    ring.release();
  }
  EXPECT_EQ(slots[0], slots[3]);
}

TEST(Ring, PeekAheadLeavesTheOldestItemInItsSlot) {
  SpscRing<int> ring(2);
  *ring.claim() = 1;
  ring.publish();
  std::thread producer([&] {
    *ring.claim() = 2;
    ring.publish();
    *ring.claim() = 3;  // waits for the release below
    ring.publish();
  });
  EXPECT_EQ(ring.peek(1), 2);
  EXPECT_EQ(ring.peek(0), 1);
  ring.release();
  EXPECT_EQ(ring.peek(0), 2);
  EXPECT_EQ(ring.peek(1), 3);
  producer.join();
}

TEST(Ring, ProducerWaitsWhileEverySlotIsInUse) {
  SpscRing<int> ring(2);
  for (int i = 0; i < 2; ++i) {
    *ring.claim() = i;
    ring.publish();
  }
  auto third = std::async(std::launch::async, [&] { return ring.claim(); });
  EXPECT_EQ(third.wait_for(50ms), std::future_status::timeout);
  int* const oldest = &ring.peek();
  ring.release();
  EXPECT_EQ(third.get(), oldest);
}

TEST(Ring, CloseWakesAProducerThatWaits) {
  SpscRing<int> ring(1);
  *ring.claim() = 1;
  ring.publish();
  auto second = std::async(std::launch::async, [&] { return ring.claim(); });
  EXPECT_EQ(second.wait_for(50ms), std::future_status::timeout);
  ring.close();
  EXPECT_EQ(second.get(), nullptr);
}

}  // namespace
