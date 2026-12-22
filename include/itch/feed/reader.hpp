#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <system_error>

#include "itch/endian.hpp"
#include "itch/feed/source.hpp"

namespace itch::feed {

struct ReaderOptions {
  // How many bytes of the stream are asked for at a time, after unzipping. At least 1.
  std::size_t block_size = std::size_t{1} << 20;
};

// What was read so far. It is final once `end` isn't kOpen.
struct StreamReport {
  StreamEnd end = StreamEnd::kOpen;
  std::uint64_t messages = 0;
  // The size of those messages with their length prefixes, after unzipping.
  std::uint64_t bytes = 0;
  // Bytes after the last message that belong to none: the start of a message whose rest is
  // missing, or data that follows the end marker.
  std::uint64_t leftover_bytes = 0;
  // Set when `end` is kReadError.
  std::error_code error;
};

// Cuts a stream into messages. The stream is what Nasdaq publishes: messages with a 2-byte
// big-endian length in front of each, usually gzip-compressed. It is unzipped block by block, so
// memory use doesn't depend on its size.
//
//   itch::feed::Reader reader("12302019.NASDAQ_ITCH50.gz");
//   for (auto body = reader.next(); !body.empty(); body = reader.next()) { ... }
//   if (reader.report().end != itch::feed::StreamEnd::kComplete) { ... }
//
// Bad input never throws. Whole messages before the bad place are still given out, and half a
// message never is. The stream is complete when the input ends right after a message, or has a
// length of 0 as an end marker and only zero bytes after it. Without compression there is no
// checksum, so a plain file that was cut exactly between two messages can't be told from a
// complete one. Input without a single byte counts as truncated.
class Reader {
 public:
  // Takes the bytes as they are stored. Gzip is recognised by its first two bytes.
  explicit Reader(std::unique_ptr<ByteSource> source, const ReaderOptions& options = {});

  // Reads a file, or standard input when the path is "-". Throws std::system_error when the file
  // can't be opened.
  explicit Reader(const std::string& path, const ReaderOptions& options = {});

  // The next message, from its type byte on and without its length, or nothing at the end. It is
  // only valid until the next call.
  std::span<const std::byte> next() {
    if (end_ - begin_ >= kPrefix) {
      const std::size_t size = load_be16(buffer_.get() + begin_);
      if (size != 0 && end_ - begin_ - kPrefix >= size) {
        return take(size);
      }
    }
    return next_after_refill();
  }

  const StreamReport& report() const noexcept { return report_; }

  // How much of the input was read, before unzipping. Reading goes ahead of the messages, so this
  // only fits the report once the stream has ended.
  std::uint64_t input_bytes() const noexcept { return input_->bytes_read(); }

 private:
  static constexpr std::size_t kPrefix = 2;
  // The longest message that a prefix can announce, with the prefix.
  static constexpr std::size_t kLongest = kPrefix + 0xFFFF;

  std::span<const std::byte> take(std::size_t size) {
    const std::byte* body = buffer_.get() + begin_ + kPrefix;
    begin_ += kPrefix + size;
    ++report_.messages;
    report_.bytes += kPrefix + size;
    return {body, size};
  }

  std::span<const std::byte> next_after_refill();
  bool refill();
  void finish();
  void finish_at_marker();

  std::unique_ptr<ByteSource> source_;  // gives unzipped bytes
  const ByteSource* input_;             // gives the bytes as stored, and belongs to source_
  std::size_t block_size_;
  std::unique_ptr<std::byte[]> buffer_;
  std::size_t begin_ = 0;  // buffer_[begin_, end_) hasn't been given out yet
  std::size_t end_ = 0;
  StreamReport report_;
};

}  // namespace itch::feed
