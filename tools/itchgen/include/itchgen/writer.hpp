#pragma once

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>

#include "itchgen/encode.hpp"

namespace itchgen {

enum class Compression { kNone, kGzip };

// Writes a stream to a file as messages arrive, so a long stream never sits in memory.
// The same messages give the same file every time: the gzip header holds no time and no name.
// Every failure to write throws std::runtime_error.
class StreamWriter {
 public:
  StreamWriter(const std::filesystem::path& path, Compression compression);
  StreamWriter(const StreamWriter&) = delete;
  StreamWriter& operator=(const StreamWriter&) = delete;
  // Closes the file if close() wasn't called, and drops any error.
  ~StreamWriter();

  template <class Message>
  void write(const Message& message) {
    write_message(encode(message));
  }

  // Writes the length and then these bytes, whatever they are.
  void write_message(std::span<const std::byte> message);

  // Writes bytes as they are, with no length in front, such as a stream that stops half way.
  void write_raw(std::span<const std::byte> bytes);

  // Finishes the file. Nothing can be written afterwards.
  void close();

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}  // namespace itchgen
