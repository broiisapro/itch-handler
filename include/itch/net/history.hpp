#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

namespace itch::net {

// The latest messages of a stream, found by their sequence numbers. The oldest ones go when there
// are more than `max_bytes`, in blocks, so memory use doesn't depend on the length of the stream.
class History {
 public:
  explicit History(std::size_t max_bytes) : max_bytes_(max_bytes) {}

  // Adds message number next().
  void add(std::span<const std::byte> message);

  // The number of the next message to be added. The first one is 1.
  std::uint64_t next() const { return next_; }

  // Nothing when the message is gone or hasn't been added yet. Valid until the next add().
  std::optional<std::span<const std::byte>> find(std::uint64_t sequence) const;

 private:
  static constexpr std::size_t kBlockBytes = std::size_t{1} << 20;

  struct Block {
    std::uint64_t first = 0;
    std::vector<std::byte> bytes;
    std::vector<std::uint32_t> ends;  // where each message ends in `bytes`

    std::size_t size() const { return bytes.size() + ends.size() * sizeof(std::uint32_t); }
  };

  std::size_t max_bytes_;
  std::size_t old_bytes_ = 0;  // in all blocks but the last
  std::uint64_t next_ = 1;
  std::deque<Block> blocks_;
};

}  // namespace itch::net
