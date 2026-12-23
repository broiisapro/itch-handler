#include "itch/feed/reader.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include "block.hpp"
#include "block_thread.hpp"
#include "unzip_source.hpp"

namespace itch::feed {

Reader::Reader(std::unique_ptr<ByteSource> source, const ReaderOptions& options)
    : block_size_(std::max<std::size_t>(options.block_size, 1)), input_(source.get()) {
  source_ = options.inflate == Inflate::kZlibNg ? detail::unzip_with_zlib_ng(std::move(source))
                                                : detail::unzip_with_zlib(std::move(source));
  if (options.threads > 1) {
    thread_ =
        std::make_unique<detail::BlockThread>(std::move(source_), *input_, kLongest, block_size_);
  } else {
    block_ = std::make_unique<detail::Block>();
    block_->allocate(kLongest, block_size_);
    buffer_ = block_->memory.get();
  }
}

Reader::Reader(const std::string& path, const ReaderOptions& options)
    : Reader(std::make_unique<FileSource>(path), options) {}

Reader::~Reader() = default;

std::span<const std::byte> Reader::next_after_refill() {
  while (report_.end == StreamEnd::kOpen) {
    if (end_ - begin_ >= kPrefix) {
      const std::size_t size = load_be16(buffer_ + begin_);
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

// Goes to the next block, with the unfinished message in front of it. Every block has kLongest
// bytes of room there, which is always enough, because an unfinished message is shorter than that.
// The rest of the stream isn't copied after unzipping.
bool Reader::refill() {
  const std::size_t kept = end_ - begin_;
  const std::byte* const rest = buffer_ + begin_;
  detail::Block& next = thread_ ? thread_->next() : *block_;
  std::byte* const memory = next.memory.get();
  if (kept > 0) {
    std::memmove(memory + kLongest - kept, rest, kept);
  }
  buffer_ = memory;
  begin_ = kLongest - kept;
  end_ = kLongest;
  if (thread_) {
    thread_->advance();
  } else {
    next.fill(*source_, *input_, kLongest, block_size_);
  }
  end_ += next.size;
  input_bytes_ = next.input_bytes;
  source_end_ = next.end;
  source_error_ = next.error;
  return next.size > 0;
}

void Reader::finish() {
  report_.leftover_bytes = end_ - begin_;
  report_.end = source_end_;
  report_.error = source_error_;
  begin_ = end_ = 0;
  const bool cut_off = report_.leftover_bytes > 0 || input_bytes_ == 0;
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
    const auto rest = std::span(buffer_ + begin_, end_ - begin_);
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
