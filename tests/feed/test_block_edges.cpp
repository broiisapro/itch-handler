#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "gzip.hpp"
#include "itch/feed/replay.hpp"
#include "itchgen/encode.hpp"
#include "samples.hpp"
#include "wire.hpp"

namespace {

using itch::MessageContext;
using itch::feed::StreamEnd;
using Bytes = std::vector<std::byte>;
using Body = std::span<const std::byte>;

// One call to the handler. A message is kept as the bytes the test encoder makes of it, so a field
// with a wrong value makes a difference.
struct Call {
  enum Kind { kMessage, kUnknown, kMalformed } kind;
  char type;
  std::uint64_t sequence;
  Bytes bytes;
  bool operator==(const Call&) const = default;
};

struct Recorder {
  template <class Message>
  void on(const Message& message, const MessageContext& context) {
    calls.push_back({Call::kMessage, Message::kType, context.sequence, itchgen::encode(message)});
  }
  void on_unknown(char type, Body body, const MessageContext& context) {
    calls.push_back({Call::kUnknown, type, context.sequence, {body.begin(), body.end()}});
  }
  void on_malformed(char type, Body body, const MessageContext& context) {
    calls.push_back({Call::kMalformed, type, context.sequence, {body.begin(), body.end()}});
  }
  std::vector<Call> calls;
};

struct Stream {
  Bytes bytes;
  std::vector<Call> calls;  // what reading it must give
};

void append(Stream& stream, Call::Kind kind, const Bytes& message) {
  itchgen::append_bytes(stream.bytes, message);
  stream.calls.push_back(
      {kind, std::to_integer<char>(message[0]), stream.calls.size() + 1, message});
}

// All 23 messages twice, with an unknown type and a wrong length between them.
Stream every_message() {
  Stream stream;
  std::uint8_t next = 0;
  for (const Bytes& message : one_of_each(next)) append(stream, Call::kMessage, message);
  append(stream, Call::kUnknown, wire("'z' 0024 'A' 0001"));
  append(stream, Call::kMalformed, wire("'D' 0013 'D' 0001"));
  for (const Bytes& message : one_of_each(next)) append(stream, Call::kMessage, message);
  return stream;
}

// Gives the first part in one read and everything else in the next ones.
class SplitSource final : public itch::feed::ByteSource {
 public:
  SplitSource(Body bytes, std::size_t split)
      : first_(bytes.first(split)), second_(bytes.subspan(split)) {}

 private:
  std::size_t do_read(std::span<std::byte> out) override {
    Body& part = first_.empty() ? second_ : first_;
    const std::size_t size = std::min(out.size(), part.size());
    std::copy_n(part.begin(), size, out.begin());
    part = part.subspan(size);
    return size;
  }
  Body first_;
  Body second_;
};

// `make` gives a new source each time, because the stream is read with one thread and with two.
template <class Make>
void expect_calls(Make make, std::size_t block_size, const Stream& stream) {
  for (const unsigned threads : {1U, 2U}) {
    SCOPED_TRACE(threads);
    itch::feed::Reader reader(make(), {.block_size = block_size, .threads = threads});
    Recorder recorder;
    const auto& report = itch::feed::replay(reader, recorder);
    EXPECT_EQ(report.end, StreamEnd::kComplete);
    EXPECT_EQ(report.bytes, stream.bytes.size());
    EXPECT_EQ(report.messages, stream.calls.size());
    // Not EXPECT_EQ: it would print both lists.
    EXPECT_TRUE(recorder.calls == stream.calls);
  }
}

auto whole(const Bytes& bytes) {
  return [&bytes] { return std::make_unique<itch::feed::MemorySource>(bytes); };
}
auto in_two_parts(const Bytes& bytes, std::size_t split) {
  return [&bytes, split] { return std::make_unique<SplitSource>(bytes, split); };
}

constexpr std::size_t kOnePiece = std::size_t{1} << 20;

TEST(BlockEdges, OnePieceGivesTheMessagesThatWereEncoded) {
  const Stream stream = every_message();
  ASSERT_EQ(stream.calls.size(), 2U * 23U + 2U);
  expect_calls(whole(stream.bytes), kOnePiece, stream);
}

TEST(BlockEdges, EveryBlockSizeGivesTheSameCalls) {
  const Stream stream = every_message();
  const Bytes zipped = gzip(stream.bytes);
  for (std::size_t block_size = 1; block_size <= 70; ++block_size) {
    SCOPED_TRACE(block_size);
    expect_calls(whole(stream.bytes), block_size, stream);
    expect_calls(whole(zipped), block_size, stream);
  }
}

// A block that ends at each byte of the stream, so inside every field and length of every message.
TEST(BlockEdges, SplitAtEveryPositionGivesTheSameCalls) {
  const Stream stream = every_message();
  for (std::size_t split = 0; split <= stream.bytes.size(); ++split) {
    SCOPED_TRACE(split);
    expect_calls(in_two_parts(stream.bytes, split), kOnePiece, stream);
    // The same edge, made by the size of the first block.
    expect_calls(whole(stream.bytes), split + 1, stream);
  }
}

// The compressed bytes arrive in two parts, split inside the header, the data and the checksum.
TEST(BlockEdges, SplitAtEveryPositionOfTheGzipDataGivesTheSameCalls) {
  const Stream stream = every_message();
  const Bytes zipped = gzip(stream.bytes);
  for (std::size_t split = 0; split <= zipped.size(); ++split) {
    SCOPED_TRACE(split);
    expect_calls(in_two_parts(zipped, split), kOnePiece, stream);
  }
}

}  // namespace
