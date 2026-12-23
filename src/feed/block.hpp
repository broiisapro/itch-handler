#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <system_error>

#include "itch/feed/source.hpp"

namespace itch::feed::detail {

// A piece of the unzipped stream, with room in front of it. The reader puts the start of a message
// there when the block before this one ends in the middle of it.
struct Block {
  std::unique_ptr<std::byte[]> memory;  // `room` bytes, then the piece
  std::size_t size = 0;                 // of the piece; 0 means that the stream is over
  std::uint64_t input_bytes = 0;        // how much of the input was read by then, before unzipping
  StreamEnd end = StreamEnd::kOpen;     // these two only count when size is 0
  std::error_code error;

  void allocate(std::size_t room, std::size_t capacity) {
    memory = std::make_unique_for_overwrite<std::byte[]>(room + capacity);
  }

  // Reads the next piece. `input` is where `source` gets its bytes from.
  void fill(ByteSource& source, const ByteSource& input, std::size_t room, std::size_t capacity) {
    size = source.read(std::span(memory.get() + room, capacity));
    input_bytes = input.bytes_read();
    if (size == 0) {
      end = source.end();
      error = source.error();
    }
  }
};

}  // namespace itch::feed::detail
