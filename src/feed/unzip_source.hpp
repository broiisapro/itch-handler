#pragma once

#include <zlib.h>

#include <cstddef>
#include <memory>
#include <span>
#include <system_error>

#include "itch/feed/source.hpp"

namespace itch::feed {

// Gives the bytes of another source, unzipped when they are gzip data and unchanged when they
// aren't. Several gzip parts after each other are one stream, and zero bytes behind a part are
// padding, as the gzip program sees it.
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
  z_stream zlib_{};
  StreamEnd end_ = StreamEnd::kOpen;
};

}  // namespace itch::feed
