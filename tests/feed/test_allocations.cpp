#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <vector>

#include "gzip.hpp"
#include "itch/feed/replay.hpp"
#include "wire.hpp"

// Counts every allocation of this program that goes through new. The nothrow versions are here too:
// AddressSanitizer brings its own, and what they allocate can't be freed by the delete below.
namespace {
std::atomic<std::uint64_t> allocations{0};
}

void* operator new(std::size_t size) {
  ++allocations;
  if (void* p = std::malloc(size == 0 ? 1 : size)) return p;
  throw std::bad_alloc();
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  ++allocations;
  return std::malloc(size == 0 ? 1 : size);
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }

namespace {

TEST(Decoder, NothingIsAllocatedPerMessage) {
  std::vector<std::byte> stream;
  for (int i = 0; i < 50'000; ++i) {
    append_message(stream, wire("'D' 0001 0000 000000000001 0000000000000007"));
    append_message(stream, wire("'?' 01 02 03"));  // unknown
    append_message(stream, wire("'D' 01"));        // malformed
  }
  const auto zipped = gzip(stream);
  for (const unsigned threads : {1U, 2U}) {
    SCOPED_TRACE(threads);
    itch::feed::Reader reader(std::make_unique<itch::feed::MemorySource>(zipped),
                              {.threads = threads});
    itch::NullHandler handler;

    const std::uint64_t before = allocations;
    EXPECT_GT(before, 0U) << "the counter doesn't work";
    itch::feed::replay(reader, handler);
    EXPECT_EQ(allocations - before, 0U);
    EXPECT_EQ(reader.report().messages, 150'000U);
  }
}

}  // namespace
