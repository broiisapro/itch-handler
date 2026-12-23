#include "checks.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <ostream>
#include <sstream>
#include <vector>

#include "gzip.hpp"
#include "itch/feed/replay.hpp"
#include "itchgen/encode.hpp"

namespace {

using itch::MessageContext;
using itch::feed::Inflate;
using itch::feed::StreamEnd;
using Bytes = std::vector<std::byte>;
using Body = std::span<const std::byte>;

template <class... Messages>
std::size_t size_of_type(char type, itch::MessageList<Messages...>) {
  std::size_t size = 0;
  ((Messages::kType == type ? void(size = Messages::kWireSize) : void()), ...);
  return size;
}

struct DecoderCheck {
  template <class Message>
  void on(const Message& message, const MessageContext&) {
    ++calls;
    if (!std::ranges::equal(itchgen::encode(message), sent)) problem = "a field has a wrong value";
  }
  void on_unknown(char type, Body body, const MessageContext&) {
    ++calls;
    if (size_of_type(type, itch::AllMessages{}) != 0) problem = "a known type is called unknown";
    check_body(type, body);
  }
  void on_malformed(char type, Body body, const MessageContext&) {
    ++calls;
    const std::size_t size = size_of_type(type, itch::AllMessages{});
    if (size == 0 || size == body.size()) problem = "a good or unknown message is called malformed";
    check_body(type, body);
  }
  void check_body(char type, Body body) {
    if (body.data() != sent.data() || body.size() != sent.size()) problem = "not the whole body";
    if (type != std::to_integer<char>(sent[0])) problem = "the wrong type";
  }

  Body sent;
  int calls = 0;
  std::string problem;
};

// What reading a stream gives: the whole messages with their lengths, and how it ended.
struct Outcome {
  Bytes messages;
  std::uint64_t count = 0;
  StreamEnd end = StreamEnd::kOpen;
  std::uint64_t leftover = 0;
  bool operator==(const Outcome&) const = default;
};

std::ostream& operator<<(std::ostream& out, const Outcome& outcome) {
  return out << outcome.count << " messages, " << outcome.messages.size() << " bytes, "
             << outcome.leftover << " left over, " << outcome.end;
}

// The rules of the format once more, for a stream that is in memory and not compressed.
Outcome read_simply(Body stream) {
  Outcome outcome;
  while (stream.size() >= 2) {
    const std::size_t size =
        std::to_integer<std::size_t>(stream[0]) * 256 + std::to_integer<std::size_t>(stream[1]);
    if (size == 0) {
      const Body rest = stream.subspan(2);
      const bool padding = std::ranges::count(rest, std::byte{0}) == std::ssize(rest);
      outcome.end = padding ? StreamEnd::kComplete : StreamEnd::kDamaged;
      outcome.leftover = padding ? 0 : rest.size();
      return outcome;
    }
    if (stream.size() < 2 + size) break;
    outcome.messages.insert(outcome.messages.end(), stream.begin(),
                            stream.begin() + static_cast<std::ptrdiff_t>(2 + size));
    ++outcome.count;
    stream = stream.subspan(2 + size);
  }
  outcome.leftover = stream.size();
  outcome.end = stream.empty() ? StreamEnd::kComplete : StreamEnd::kTruncated;
  return outcome;
}

Outcome read(Body input, std::size_t block_size, unsigned threads = 1,
             Inflate inflate = Inflate::kZlib) {
  itch::feed::Reader reader(std::make_unique<itch::feed::MemorySource>(input),
                            {.block_size = block_size, .threads = threads, .inflate = inflate});
  Outcome outcome;
  for (Body body = reader.next(); !body.empty(); body = reader.next()) {
    outcome.messages.push_back(static_cast<std::byte>(body.size() >> 8));
    outcome.messages.push_back(static_cast<std::byte>(body.size() & 0xFF));
    outcome.messages.insert(outcome.messages.end(), body.begin(), body.end());
  }
  const auto& report = reader.report();
  outcome.count = report.messages;
  outcome.end = report.end;
  outcome.leftover = report.leftover_bytes;
  if (report.bytes != outcome.messages.size() || !reader.next().empty()) {
    outcome.end = StreamEnd::kOpen;  // never right, so the comparison fails
  }
  return outcome;
}

std::string difference(const char* what, const Outcome& expected, const Outcome& actual) {
  if (expected == actual) return {};
  std::ostringstream text;
  text << what << ": expected " << expected << "; got " << actual;
  return text.str();
}

}  // namespace

std::string check_decoder(Body body) {
  if (body.empty()) return {};
  DecoderCheck check;
  check.sent = body;
  itch::feed::decode(body, MessageContext{1}, check);
  if (check.calls != 1) return "not exactly one call";
  return check.problem;
}

std::string check_reader(Body input) {
  constexpr std::size_t kLarge = std::size_t{1} << 16;
  const std::size_t small = 1 + input.size() % 97;

  const Outcome as_is = read(input, kLarge);
  if (as_is.end == StreamEnd::kOpen || as_is.end == StreamEnd::kReadError) {
    return "the stream has no proper end";
  }
  std::string problem = difference("small blocks", as_is, read(input, small));
  if (!problem.empty()) return problem;

  problem = difference("two threads", as_is, read(input, small, 2));
  if (!problem.empty()) return problem;
  problem = difference("zlib-ng", as_is, read(input, small, 1, Inflate::kZlibNg));
  if (!problem.empty()) return problem;

  Outcome expected = read_simply(input);
  const bool is_gzip =
      input.size() >= 2 && input[0] == std::byte{0x1F} && input[1] == std::byte{0x8B};
  if (!is_gzip && !input.empty()) {
    problem = difference("plain", expected, as_is);
    if (!problem.empty()) return problem;
  }

  const Bytes zipped = gzip(input);
  problem = difference("gzip", expected, read(zipped, small));
  if (!problem.empty()) return problem;

  const std::size_t half = input.size() / 2;
  Bytes parts = gzip(input.first(half));
  const Bytes second = gzip(input.subspan(half));
  parts.insert(parts.end(), second.begin(), second.end());
  problem = difference("two gzip parts", expected, read(parts, small));
  if (!problem.empty()) return problem;

  // The checksum starts 8 bytes before the end.
  Bytes wrong = zipped;
  wrong[wrong.size() - 8] ^= std::byte{1};
  expected.end = StreamEnd::kDamaged;
  Outcome damaged = read(wrong, small);
  problem = difference("wrong checksum", expected, damaged);
  if (!problem.empty()) return problem;

  // Cut at a place that depends on the input. The messages must be the first ones, and the end
  // must never look complete.
  const std::size_t sum = std::to_integer<std::size_t>(zipped[zipped.size() - 8]) * 256 +
                          std::to_integer<std::size_t>(zipped[zipped.size() - 7]);
  const Outcome cut = read(Body(zipped).first(sum % zipped.size()), small);
  if (cut.end != StreamEnd::kTruncated) {
    return "a cut gzip file is called " + std::string(to_string(cut.end));
  }
  if (cut.messages.size() > expected.messages.size() ||
      !std::equal(cut.messages.begin(), cut.messages.end(), expected.messages.begin())) {
    return "a cut gzip file gives other messages";
  }
  return {};
}
