#include "block_thread.hpp"

#include <utility>

namespace itch::feed::detail {

BlockThread::BlockThread(std::unique_ptr<ByteSource> source, const ByteSource& input,
                         std::size_t room, std::size_t capacity)
    : source_(std::move(source)),
      ring_(kBlocks, [&](Item& item) { item.block.allocate(room, capacity); }),
      thread_([this, &input, room, capacity] { run(input, room, capacity); }) {}

BlockThread::~BlockThread() {
  ring_.close();
  source_->cancel();
  thread_.join();
}

Block& BlockThread::next() {
  Item& item = ring_.peek(has_current_ ? 1 : 0);
  if (item.failure) {
    std::rethrow_exception(item.failure);
  }
  return item.block;
}

void BlockThread::advance() {
  if (has_current_) {
    ring_.release();
  }
  has_current_ = true;
}

void BlockThread::run(const ByteSource& input, std::size_t room, std::size_t capacity) noexcept {
  while (Item* item = ring_.claim()) {
    try {
      item->block.fill(*source_, input, room, capacity);
    } catch (...) {
      item->failure = std::current_exception();
    }
    // Looked at before publish(), because the item belongs to the other thread after it.
    const bool last = item->failure != nullptr || item->block.size == 0;
    ring_.publish();
    if (last) {
      return;
    }
  }
}

}  // namespace itch::feed::detail
