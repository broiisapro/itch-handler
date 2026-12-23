#pragma once

#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace itch::feed {

// Hands items from one thread to another, in order, through a fixed number of slots. Exactly one
// thread may call the functions of the producer and one those of the consumer.
//
// The items stay in their slots: the producer fills one in place, and the consumer uses it in
// place. So a large item, such as a block of a file, is never copied, and its memory is used again.
//
//   producer                                   consumer
//   while (Item* item = ring.claim()) {        while (true) {
//     fill(*item);                               Item& item = ring.peek();
//     ring.publish();                            if (use(item) == kDone) break;
//   }                                            ring.release();
//                                              }
//                                              ring.close();
//
// Two counters say it all: how many items were published, and how many were released. Each is
// written by one side only. A side sleeps when it has nothing to do. The end of the items isn't
// something the ring knows about: the producer publishes an item that says so. Join the producer
// before the ring is destroyed: it may still be waking the consumer when the last item is seen.
//
// Why release and acquire are enough. What one thread hands to the other is the content of a slot,
// and each counter protects one direction:
//   published_  The producer fills a slot and then stores the counter with release. The consumer
//               loads it with acquire, so when it sees the new number, it sees the filled slot.
//   released_   The consumer finishes with a slot and then stores the counter with release. The
//               producer loads it with acquire, so everything the consumer did with the slot comes
//               before the producer fills it again.
// Nobody has to agree on the order of the two counters, which is what sequential consistency would
// add. An old value of either only makes a side think that it has to wait, and wait() returns once
// the value isn't the old one any more.
template <class T>
class SpscRing {
 public:
  explicit SpscRing(std::size_t slots) : slots_(slots) { assert(slots > 0); }

  // Calls prepare(T&) for each slot, for example to allocate its memory.
  template <class Prepare>
  SpscRing(std::size_t slots, Prepare prepare) : SpscRing(slots) {
    for (T& item : slots_) {
      prepare(item);
    }
  }

  std::size_t slots() const noexcept { return slots_.size(); }

  // Producer: the slot to fill next. Waits while all are in use. Null once the consumer has closed
  // the ring, but that is only looked at when there would be a wait, so some slots may still be
  // given out after it.
  T* claim() noexcept {
    while (written_ - released_seen_ == slots_.size()) {
      const std::uint64_t released = released_.load(std::memory_order_acquire);
      if ((released & kClosed) != 0) {
        return nullptr;
      }
      if (released == released_seen_) {
        // Relaxed: this only decides whether to sleep. The load above reads it again, with acquire.
        released_.wait(released, std::memory_order_relaxed);
      }
      released_seen_ = released;
    }
    return &slot(written_);
  }

  // Producer: gives the slot from claim() to the consumer.
  void publish() noexcept {
    published_.store(++written_, std::memory_order_release);
    published_.notify_one();
  }

  // Consumer: the oldest item that wasn't released yet, or the one that is `ahead` items after it.
  // Waits until it is there, so `ahead` must be less than the number of slots.
  T& peek(std::size_t ahead = 0) noexcept {
    assert(ahead < slots_.size());
    while (published_seen_ - read_ <= ahead) {
      const std::uint64_t published = published_.load(std::memory_order_acquire);
      if (published == published_seen_) {
        published_.wait(published, std::memory_order_relaxed);  // relaxed for the same reason
      }
      published_seen_ = published;
    }
    return slot(read_ + ahead);
  }

  // Consumer: gives the oldest slot back. It must have been seen with peek().
  void release() noexcept {
    assert(read_ < published_seen_);
    released_.store(++read_, std::memory_order_release);
    released_.notify_one();
  }

  // Consumer: no more items are wanted. The producer stops at the next claim() that would wait.
  void close() noexcept {
    // Release isn't needed, because no slot is handed over, but the store must not lose the count.
    released_.store(read_ | kClosed, std::memory_order_release);
    released_.notify_one();
  }

 private:
  // Marks released_ as closed. The count itself never gets this far.
  static constexpr std::uint64_t kClosed = std::uint64_t{1} << 63;
  // Data that different threads write is kept this far apart, so that they don't take each other's
  // cache lines. It is 128 bytes on Apple's processors and 64 on most others.
  static constexpr std::size_t kLine = 128;

  T& slot(std::uint64_t number) noexcept {
    return slots_[static_cast<std::size_t>(number % slots_.size())];
  }

  std::vector<T> slots_;

  // Written by the producer. The last two are its own: they save a look at the consumer's counter
  // while there is room for sure.
  alignas(kLine) std::atomic<std::uint64_t> published_{0};
  std::uint64_t written_ = 0;
  std::uint64_t released_seen_ = 0;

  // Written by the consumer, in the same way.
  alignas(kLine) std::atomic<std::uint64_t> released_{0};
  std::uint64_t read_ = 0;
  std::uint64_t published_seen_ = 0;
};

}  // namespace itch::feed
