// What is special about reading with two threads: errors in either of them, and stopping early.
// The tests in test_reader.cpp and test_block_edges.cpp run with two threads as well.

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "gzip.hpp"
#include "itch/feed/replay.hpp"
#include "wire.hpp"

namespace {

using itch::feed::ByteSource;
using itch::feed::MemorySource;
using itch::feed::Reader;
using itch::feed::StreamEnd;
using Bytes = std::vector<std::byte>;
using namespace std::chrono_literals;

Bytes deletes(std::size_t count) {
  Bytes stream;
  for (std::size_t i = 0; i < count; ++i) {
    append_message(stream, wire("'D' 0001 0000 000000000001 0000000000000007"));
  }
  return stream;
}

// Throws once its bytes have been read.
class ThrowingSource final : public ByteSource {
 public:
  explicit ThrowingSource(std::span<const std::byte> bytes) : bytes_(bytes) {}

 private:
  std::size_t do_read(std::span<std::byte> out) override {
    const std::size_t size = bytes_.read(out);
    if (size == 0) throw std::runtime_error("the source broke");
    return size;
  }
  MemorySource bytes_;
};

// Never ends.
class EndlessSource final : public ByteSource {
 public:
  explicit EndlessSource(Bytes part) : part_(std::move(part)) {}

 private:
  std::size_t do_read(std::span<std::byte> out) override {
    const std::size_t size = std::min(out.size(), part_.size() - at_);
    std::copy_n(part_.data() + at_, size, out.data());
    at_ = (at_ + size) % part_.size();
    return size;
  }
  Bytes part_;
  std::size_t at_ = 0;
};

TEST(Reader, pipeline_ErrorInTheUnzipThreadArrivesAfterTheMessagesBeforeIt) {
  constexpr std::size_t kMessages = 5'000;
  const Bytes stream = deletes(kMessages);
  for (const unsigned threads : {1U, 2U}) {
    for (const std::size_t block_size : {std::size_t{1000}, std::size_t{1} << 20}) {
      SCOPED_TRACE(std::to_string(threads) + " threads, blocks of " + std::to_string(block_size));
      Reader reader(std::make_unique<ThrowingSource>(stream),
                    {.block_size = block_size, .threads = threads});
      for (std::size_t i = 0; i < kMessages; ++i) ASSERT_FALSE(reader.next().empty());
      for (int i = 0; i < 2; ++i) {
        try {
          reader.next();
          ADD_FAILURE() << "nothing was thrown";
        } catch (const std::runtime_error& error) {
          EXPECT_STREQ(error.what(), "the source broke");
        }
      }
      EXPECT_EQ(reader.report().messages, kMessages);
      EXPECT_EQ(reader.report().end, StreamEnd::kOpen);
    }
  }
}

struct ThrowingHandler : itch::NullHandler {
  using NullHandler::on;
  void on(const itch::OrderDelete&, const itch::MessageContext& context) {
    if (context.sequence == 1'000) throw std::runtime_error("the handler broke");
  }
};

TEST(Reader, pipeline_ErrorInTheHandlerEndsBothThreads) {
  const auto run = [] {
    Reader reader(std::make_unique<EndlessSource>(deletes(1'000)),
                  {.block_size = 4096, .threads = 2});
    ThrowingHandler handler;
    itch::feed::replay(reader, handler);
  };
  EXPECT_THROW(run(), std::runtime_error);
}

TEST(Reader, pipeline_CanBeDestroyedAtAnyMessage) {
  const Bytes zipped = gzip(deletes(200));
  for (std::size_t messages = 0; messages <= 201; ++messages) {
    Reader endless(std::make_unique<EndlessSource>(deletes(10)), {.block_size = 64, .threads = 2});
    Reader whole(std::make_unique<MemorySource>(zipped), {.block_size = 64, .threads = 2});
    for (std::size_t i = 0; i < messages; ++i) {
      ASSERT_FALSE(endless.next().empty());
      ASSERT_EQ(whole.next().empty(), i >= 200);
    }
  }
}

// A pipe that stays open and silent, like a download that hangs.
TEST(Reader, pipeline_StopsWhileItWaitsForAQuietPipe) {
  int ends[2];
  ASSERT_EQ(::pipe(ends), 0);
  const Bytes stream = deletes(1);
  ASSERT_EQ(::write(ends[1], stream.data(), stream.size()), static_cast<ssize_t>(stream.size()));
  std::promise<void> stopped;
  // Ends the pipe after a while, so that a reader that can't be stopped fails the test and doesn't
  // hang it.
  std::thread rescue([&, done = stopped.get_future()] {
    done.wait_for(10s);
    ::close(ends[1]);
  });
  const auto start = std::chrono::steady_clock::now();
  {
    Reader reader("/dev/fd/" + std::to_string(ends[0]), {.threads = 2});
    EXPECT_FALSE(reader.next().empty());
  }
  EXPECT_LT(std::chrono::steady_clock::now() - start, 5s);
  stopped.set_value();
  rescue.join();
  ::close(ends[0]);
}

// Not a promise of the interface to callers with one thread, but of the source itself.
TEST(Reader, CancelledFileGivesAnErrorAndNotAnEnd) {
  itch::feed::FileSource source("/dev/null");
  source.cancel();
  std::byte byte{};
  EXPECT_EQ(source.read({&byte, 1}), 0U);
  EXPECT_EQ(source.end(), StreamEnd::kReadError);
  EXPECT_EQ(source.error(), std::errc::operation_canceled);
}

}  // namespace
