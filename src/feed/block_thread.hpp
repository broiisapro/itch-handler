#pragma once

#include <cstddef>
#include <exception>
#include <memory>
#include <thread>

#include "block.hpp"
#include "itch/feed/source.hpp"
#include "itch/feed/spsc_ring.hpp"

namespace itch::feed::detail {

// Reads a source on a thread of its own, some blocks ahead of whoever uses them.
class BlockThread {
 public:
  // `input` is where `source` gets its bytes from, and belongs to it.
  BlockThread(std::unique_ptr<ByteSource> source, const ByteSource& input, std::size_t room,
              std::size_t capacity);
  // Stops the thread, also in the middle of the stream, and waits until it has ended.
  ~BlockThread();
  BlockThread(const BlockThread&) = delete;
  BlockThread& operator=(const BlockThread&) = delete;

  // Waits for the block after the current one. The current one stays valid until advance(), so the
  // end of it can be copied over. Throws what the source has thrown, each time. Must not be called
  // after a block of size 0.
  Block& next();
  // Makes the block from next() the current one, and gives the one before it back to the thread.
  void advance();

 private:
  struct Item {
    Block block;
    std::exception_ptr failure;
  };
  // One in use, one ready, and two for the thread, so that a slow read or a slow handler doesn't
  // stop the other side at once.
  static constexpr std::size_t kBlocks = 4;

  void run(const ByteSource& input, std::size_t room, std::size_t capacity) noexcept;

  std::unique_ptr<ByteSource> source_;
  SpscRing<Item> ring_;
  bool has_current_ = false;
  std::thread thread_;  // the last member, because it uses the others
};

}  // namespace itch::feed::detail
