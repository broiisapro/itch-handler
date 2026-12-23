#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "itch/feed/source.hpp"

// Included by one .cpp file for each unzip library. Their headers can't be used in the same file.

namespace itch::feed::detail {

inline constexpr std::size_t kBufferSize = std::size_t{256} << 10;
inline constexpr std::byte kGzipMagic[] = {std::byte{0x1F}, std::byte{0x8B}};
// zlib's largest window, and 16 more to accept only gzip. The library then checks the checksum and
// size of each part by itself.
inline constexpr int kGzipOnly = 15 + 16;

// The largest part of a size that fits the counters of a stream.
inline std::uint32_t fitting_size(std::size_t size) {
  return static_cast<std::uint32_t>(
      std::min<std::size_t>(size, std::numeric_limits<std::uint32_t>::max()));
}

// What a call to the library did.
enum class Step {
  kProgress,   // all is well, though perhaps nothing could be done without more input or room
  kEndOfPart,  // a gzip part is over, and its checksum and size were right
  kNoMemory,
  kBadData,
};

// Turns the result of a function of the library into a Step. The numbers are the same in all
// libraries with zlib's interface.
constexpr Step step_from(int result) {
  switch (result) {
    case 0:   // Z_OK
    case -5:  // Z_BUF_ERROR: no progress was possible, which isn't an error
      return Step::kProgress;
    case 1:  // Z_STREAM_END
      return Step::kEndOfPart;
    case -4:  // Z_MEM_ERROR
      return Step::kNoMemory;
    default:
      return Step::kBadData;
  }
}

// Gives the bytes of another source, unzipped when they are gzip data and unchanged when they
// aren't. Several gzip parts after each other are one stream, and zero bytes behind a part are
// padding, as the gzip program sees it.
//
// Library is one of the libraries with zlib's interface. It has a Stream with zlib's fields, and
// start(), step(), restart() and stop(), which call the functions of that library.
template <class Library>
class UnzipSource final : public ByteSource {
 public:
  explicit UnzipSource(std::unique_ptr<ByteSource> input);
  ~UnzipSource() override;

  StreamEnd end() const noexcept override { return end_; }
  std::error_code error() const noexcept override { return input_->error(); }
  void cancel() noexcept override { input_->cancel(); }

 private:
  enum class Mode { kUndecided, kPlain, kInsidePart, kBetweenParts };

  std::size_t do_read(std::span<std::byte> out) override;
  std::size_t read_plain(std::span<std::byte> out);
  std::size_t read_gzip(std::span<std::byte> out);
  std::size_t unzip(std::span<std::byte> out);
  void decide();
  void fill();
  void finish_input(StreamEnd end_if_all_was_read);

  std::unique_ptr<ByteSource> input_;
  bool input_ended_ = false;
  std::unique_ptr<std::byte[]> buffer_;
  std::size_t begin_ = 0;  // buffer_[begin_, buffered_) hasn't been used yet
  std::size_t buffered_ = 0;
  Mode mode_ = Mode::kUndecided;
  typename Library::Stream stream_{};
  StreamEnd end_ = StreamEnd::kOpen;
};

template <class Library>
UnzipSource<Library>::UnzipSource(std::unique_ptr<ByteSource> input)
    : input_(std::move(input)), buffer_(std::make_unique_for_overwrite<std::byte[]>(kBufferSize)) {
  switch (Library::start(stream_)) {
    case Step::kProgress:
      return;
    case Step::kNoMemory:
      throw std::bad_alloc();
    default:
      throw std::runtime_error("the unzip library can't be used: it doesn't match its header");
  }
}

template <class Library>
UnzipSource<Library>::~UnzipSource() {
  Library::stop(stream_);
}

template <class Library>
std::size_t UnzipSource<Library>::do_read(std::span<std::byte> out) {
  if (mode_ == Mode::kUndecided) {
    decide();
  }
  return mode_ == Mode::kPlain ? read_plain(out) : read_gzip(out);
}

// A plain stream can't start like gzip does: its first message would be 8,075 bytes long.
template <class Library>
void UnzipSource<Library>::decide() {
  while (buffered_ < std::size(kGzipMagic) && !input_ended_) {
    fill();
  }
  const auto start = std::span(buffer_.get(), buffered_).first(std::min<std::size_t>(buffered_, 2));
  mode_ = std::ranges::equal(start, kGzipMagic) ? Mode::kInsidePart : Mode::kPlain;
}

// Adds to the buffer, which must have room.
template <class Library>
void UnzipSource<Library>::fill() {
  const std::size_t size =
      input_->read(std::span(buffer_.get() + buffered_, kBufferSize - buffered_));
  buffered_ += size;
  input_ended_ = size == 0;
}

template <class Library>
void UnzipSource<Library>::finish_input(StreamEnd end_if_all_was_read) {
  end_ = input_->end() == StreamEnd::kComplete ? end_if_all_was_read : input_->end();
}

template <class Library>
std::size_t UnzipSource<Library>::read_plain(std::span<std::byte> out) {
  if (begin_ < buffered_) {
    const std::size_t size = std::min(out.size(), buffered_ - begin_);
    std::copy_n(buffer_.get() + begin_, size, out.begin());
    begin_ += size;
    return size;
  }
  const std::size_t size = input_ended_ ? 0 : input_->read(out);
  if (size == 0) {
    input_ended_ = true;
    finish_input(StreamEnd::kComplete);
  }
  return size;
}

template <class Library>
std::size_t UnzipSource<Library>::read_gzip(std::span<std::byte> out) {
  std::size_t written = 0;
  while (written < out.size() && end_ == StreamEnd::kOpen) {
    if (begin_ == buffered_ && !input_ended_) {
      begin_ = buffered_ = 0;
      fill();
    }
    if (mode_ == Mode::kBetweenParts) {
      while (begin_ < buffered_ && buffer_[begin_] == std::byte{0}) {
        ++begin_;
      }
      if (begin_ < buffered_) {
        Library::restart(stream_);
        mode_ = Mode::kInsidePart;
      } else if (input_ended_) {
        finish_input(StreamEnd::kComplete);
      }
      continue;
    }
    written += unzip(out.subspan(written));
  }
  return written;
}

// One step inside a gzip part. zlib can hold back output that didn't fit, so the input only counts
// as cut off when it has ended and a step changes nothing any more.
template <class Library>
std::size_t UnzipSource<Library>::unzip(std::span<std::byte> out) {
  stream_.next_in = reinterpret_cast<unsigned char*>(buffer_.get() + begin_);
  stream_.avail_in = fitting_size(buffered_ - begin_);
  stream_.next_out = reinterpret_cast<unsigned char*>(out.data());
  stream_.avail_out = fitting_size(out.size());
  const std::uint32_t in_before = stream_.avail_in;
  const std::uint32_t out_before = stream_.avail_out;
  const Step step = Library::step(stream_);
  const std::size_t used = in_before - stream_.avail_in;
  const std::size_t written = out_before - stream_.avail_out;
  begin_ += used;

  switch (step) {
    case Step::kEndOfPart:
      mode_ = Mode::kBetweenParts;
      break;
    case Step::kProgress:
      if (input_ended_ && used == 0 && written == 0) {
        finish_input(StreamEnd::kTruncated);
      }
      break;
    case Step::kNoMemory:
      throw std::bad_alloc();
    case Step::kBadData:
      end_ = StreamEnd::kDamaged;
      break;
  }
  return written;
}

}  // namespace itch::feed::detail
