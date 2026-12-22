#include "itch/feed/reader.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include "unzip_source.hpp"

namespace itch::feed {

Reader::Reader(std::unique_ptr<ByteSource> source, const ReaderOptions& options)
    : input_(source.get()),
      block_size_(std::max<std::size_t>(options.block_size, 1)),
      buffer_(std::make_unique_for_overwrite<std::byte[]>(kLongest + block_size_)) {
  source_ = std::make_unique<UnzipSource>(std::move(source));
}

Reader::Reader(const std::string& path, const ReaderOptions& options)
    : Reader(std::make_unique<FileSource>(path), options) {}

std::span<const std::byte> Reader::next_after_refill() {
  while (report_.end == StreamEnd::kOpen) {
    if (end_ - begin_ >= kPrefix) {
      const std::size_t size = load_be16(buffer_.get() + begin_);
      if (size == 0) {
        finish_at_marker();
        break;
      }
      if (end_ - begin_ - kPrefix >= size) {
        return take(size);
      }
    }
    if (!refill()) {
      finish();
    }
  }
  return {};
}

// Moves the unfinished message to the front of the buffer and puts the next block behind it. There
// is always room, because an unfinished message is shorter than kLongest.
bool Reader::refill() {
  const std::size_t kept = end_ - begin_;
  std::memmove(buffer_.get(), buffer_.get() + begin_, kept);
  begin_ = 0;
  end_ = kept;
  const std::size_t size = source_->read(std::span(buffer_.get() + kept, block_size_));
  end_ += size;
  return size > 0;
}

void Reader::finish() {
  report_.leftover_bytes = end_ - begin_;
  report_.end = source_->end();
  report_.error = source_->error();
  begin_ = end_ = 0;
  const bool cut_off = report_.leftover_bytes > 0 || input_->bytes_read() == 0;
  if (report_.end == StreamEnd::kComplete && cut_off) {
    report_.end = StreamEnd::kTruncated;
  }
}

// A length of 0 ends the stream. The rest is still read: the checksum comes last, and messages
// after the marker must not go unnoticed.
void Reader::finish_at_marker() {
  begin_ += kPrefix;
  std::uint64_t size = 0;
  bool only_zeros = true;
  do {
    const auto rest = std::span(buffer_.get() + begin_, end_ - begin_);
    size += rest.size();
    only_zeros =
        only_zeros && std::ranges::all_of(rest, [](std::byte b) { return b == std::byte{0}; });
    begin_ = end_;
  } while (refill());
  finish();
  if (!only_zeros) {
    report_.leftover_bytes = size;
    if (report_.end == StreamEnd::kComplete) {
      report_.end = StreamEnd::kDamaged;
    }
  }
}

}  // namespace itch::feed
