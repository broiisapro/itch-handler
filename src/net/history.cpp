#include "itch/net/history.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace itch::net {

void History::add(std::span<const std::byte> message) {
  if (blocks_.empty() ||
      blocks_.back().size() + message.size() + sizeof(std::uint32_t) > kBlockBytes) {
    if (!blocks_.empty()) {
      old_bytes_ += blocks_.back().size();
    }
    // A full block that is no longer needed is used again, with its memory.
    Block block;
    while (!blocks_.empty() && old_bytes_ + kBlockBytes > max_bytes_) {
      old_bytes_ -= blocks_.front().size();
      block = std::move(blocks_.front());
      blocks_.pop_front();
    }
    block.first = next_;
    block.bytes.clear();
    block.ends.clear();
    blocks_.push_back(std::move(block));
  }
  Block& last = blocks_.back();
  last.bytes.insert(last.bytes.end(), message.begin(), message.end());
  last.ends.push_back(static_cast<std::uint32_t>(last.bytes.size()));
  ++next_;
}

std::optional<std::span<const std::byte>> History::find(std::uint64_t sequence) const {
  if (blocks_.empty() || sequence < blocks_.front().first || sequence >= next_) {
    return std::nullopt;
  }
  const auto after = std::ranges::upper_bound(blocks_, sequence, {}, &Block::first);
  const Block& block = *std::prev(after);
  const auto index = static_cast<std::size_t>(sequence - block.first);
  const std::size_t begin = index == 0 ? 0 : block.ends[index - 1];
  return std::span(block.bytes).subspan(begin, block.ends[index] - begin);
}

}  // namespace itch::net
