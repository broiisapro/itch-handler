#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace itch::feed {

// How a stream ended.
enum class StreamEnd : std::uint8_t {
  kOpen,       // it hasn't yet
  kComplete,   // after a whole message, and every checksum was right
  kTruncated,  // the rest is missing, as after a partial download
  kDamaged,    // the bytes can't be right: bad compressed data or a wrong checksum
  kReadError,  // the operating system couldn't read the input
};

// "complete", "truncated" and so on, for messages to people.
std::string_view to_string(StreamEnd end) noexcept;
inline std::ostream& operator<<(std::ostream& out, StreamEnd end) { return out << to_string(end); }

// Where bytes come from.
class ByteSource {
 public:
  ByteSource() = default;
  ByteSource(const ByteSource&) = delete;
  ByteSource& operator=(const ByteSource&) = delete;
  virtual ~ByteSource() = default;

  // Puts the next bytes in `out`, which must not be empty, and returns how many there were. It can
  // be fewer than fit. 0 means that nothing will come any more, and end() says why.
  std::size_t read(std::span<std::byte> out) {
    const std::size_t size = do_read(out);
    bytes_read_ += size;
    return size;
  }

  // How many bytes read() has given out.
  std::uint64_t bytes_read() const noexcept { return bytes_read_; }

  // Only means something once read() has returned 0. It is never kOpen then.
  virtual StreamEnd end() const noexcept { return StreamEnd::kComplete; }

  // What went wrong when end() is kReadError.
  virtual std::error_code error() const noexcept { return {}; }

  // Asks for the read that is going on, and every later one, to give up soon. The only function
  // that another thread may call at the same time as read(). A source that can wait for a long
  // time, such as a pipe, should support it. The others can ignore it.
  virtual void cancel() noexcept {}

 private:
  virtual std::size_t do_read(std::span<std::byte> out) = 0;

  std::uint64_t bytes_read_ = 0;
};

// Reads from memory that belongs to the caller.
class MemorySource final : public ByteSource {
 public:
  explicit MemorySource(std::span<const std::byte> bytes) noexcept : rest_(bytes) {}

 private:
  std::size_t do_read(std::span<std::byte> out) override;

  std::span<const std::byte> rest_;
};

// Reads a file, or standard input when the path is "-".
class FileSource final : public ByteSource {
 public:
  // Throws std::system_error when the file can't be opened.
  explicit FileSource(const std::string& path);
  ~FileSource() override;

  StreamEnd end() const noexcept override {
    return error_ ? StreamEnd::kReadError : StreamEnd::kComplete;
  }
  std::error_code error() const noexcept override { return error_; }
  // Ends a wait for data within a twentieth of a second, with the error operation_canceled.
  void cancel() noexcept override { cancelled_.store(true, std::memory_order_relaxed); }

 private:
  std::size_t do_read(std::span<std::byte> out) override;
  void wait_for_data() const noexcept;

  int descriptor_;
  // Relaxed is enough: it is only a wish to stop, and no other data comes with it.
  std::atomic<bool> cancelled_{false};
  std::error_code error_;
};

}  // namespace itch::feed
