#include "unzip_source.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace itch::feed {

namespace {

constexpr std::size_t kBufferSize = std::size_t{256} << 10;
constexpr std::byte kGzipMagic[] = {std::byte{0x1F}, std::byte{0x8B}};

uInt zlib_size(std::size_t size) {
  return static_cast<uInt>(std::min<std::size_t>(size, std::numeric_limits<uInt>::max()));
}

}  // namespace

UnzipSource::UnzipSource(std::unique_ptr<ByteSource> input)
    : input_(std::move(input)), buffer_(std::make_unique_for_overwrite<std::byte[]>(kBufferSize)) {
  // The largest window, and 16 more to accept only gzip. zlib then checks each part's checksum and
  // size by itself.
  const int result = inflateInit2(&zlib_, MAX_WBITS + 16);
  if (result == Z_MEM_ERROR) {
    throw std::bad_alloc();
  }
  if (result != Z_OK) {
    throw std::runtime_error("zlib can't be used: the library doesn't match its header");
  }
}

UnzipSource::~UnzipSource() { inflateEnd(&zlib_); }

std::size_t UnzipSource::do_read(std::span<std::byte> out) {
  if (mode_ == Mode::kUndecided) {
    decide();
  }
  return mode_ == Mode::kPlain ? read_plain(out) : read_gzip(out);
}

// A plain stream can't start like gzip does: its first message would be 8,075 bytes long.
void UnzipSource::decide() {
  while (buffered_ < std::size(kGzipMagic) && !input_ended_) {
    fill();
  }
  const auto start = std::span(buffer_.get(), buffered_).first(std::min<std::size_t>(buffered_, 2));
  mode_ = std::ranges::equal(start, kGzipMagic) ? Mode::kInsidePart : Mode::kPlain;
}

// Adds to the buffer, which must have room.
void UnzipSource::fill() {
  const std::size_t size =
      input_->read(std::span(buffer_.get() + buffered_, kBufferSize - buffered_));
  buffered_ += size;
  input_ended_ = size == 0;
}

void UnzipSource::finish_input(StreamEnd end_if_all_was_read) {
  end_ = input_->end() == StreamEnd::kComplete ? end_if_all_was_read : input_->end();
}

std::size_t UnzipSource::read_plain(std::span<std::byte> out) {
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

std::size_t UnzipSource::read_gzip(std::span<std::byte> out) {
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
        inflateReset(&zlib_);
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
std::size_t UnzipSource::unzip(std::span<std::byte> out) {
  zlib_.next_in = reinterpret_cast<Bytef*>(buffer_.get() + begin_);
  zlib_.avail_in = zlib_size(buffered_ - begin_);
  zlib_.next_out = reinterpret_cast<Bytef*>(out.data());
  zlib_.avail_out = zlib_size(out.size());
  const uInt in_before = zlib_.avail_in;
  const uInt out_before = zlib_.avail_out;
  const int result = inflate(&zlib_, Z_NO_FLUSH);
  const std::size_t used = in_before - zlib_.avail_in;
  const std::size_t written = out_before - zlib_.avail_out;
  begin_ += used;

  switch (result) {
    case Z_STREAM_END:
      mode_ = Mode::kBetweenParts;
      break;
    case Z_OK:
    case Z_BUF_ERROR:  // no progress was possible, which isn't an error
      if (input_ended_ && used == 0 && written == 0) {
        finish_input(StreamEnd::kTruncated);
      }
      break;
    case Z_MEM_ERROR:
      throw std::bad_alloc();
    default:
      end_ = StreamEnd::kDamaged;
      break;
  }
  return written;
}

}  // namespace itch::feed
