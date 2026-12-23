#include "itch/feed/source.hpp"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>

namespace itch::feed {

std::string_view to_string(StreamEnd end) noexcept {
  switch (end) {
    case StreamEnd::kOpen:
      return "open";
    case StreamEnd::kComplete:
      return "complete";
    case StreamEnd::kTruncated:
      return "truncated";
    case StreamEnd::kDamaged:
      return "damaged";
    case StreamEnd::kReadError:
      return "read error";
  }
  return "?";
}

std::size_t MemorySource::do_read(std::span<std::byte> out) {
  const std::size_t size = std::min(out.size(), rest_.size());
  std::copy_n(rest_.begin(), size, out.begin());
  rest_ = rest_.subspan(size);
  return size;
}

FileSource::FileSource(const std::string& path)
    : descriptor_(path == "-" ? STDIN_FILENO : ::open(path.c_str(), O_RDONLY | O_CLOEXEC)) {
  if (descriptor_ < 0) {
    throw std::system_error(errno, std::generic_category(), path);
  }
}

FileSource::~FileSource() {
  if (descriptor_ != STDIN_FILENO) {
    ::close(descriptor_);
  }
}

// Returns when a read wouldn't have to wait, or when it should be given up. A plain file is always
// ready. When poll() itself fails, the read that follows says what is wrong.
void FileSource::wait_for_data() const noexcept {
  constexpr int kMilliseconds = 50;
  pollfd wanted{.fd = descriptor_, .events = POLLIN, .revents = 0};
  while (!cancelled_.load(std::memory_order_relaxed) && ::poll(&wanted, 1, kMilliseconds) == 0) {
  }
}

std::size_t FileSource::do_read(std::span<std::byte> out) {
  while (true) {
    wait_for_data();
    if (cancelled_.load(std::memory_order_relaxed)) {
      error_ = std::make_error_code(std::errc::operation_canceled);
      return 0;
    }
    const ssize_t size = ::read(descriptor_, out.data(), out.size());
    if (size >= 0) {
      return static_cast<std::size_t>(size);
    }
    if (errno != EINTR) {
      error_ = {errno, std::generic_category()};
      return 0;
    }
  }
}

}  // namespace itch::feed
