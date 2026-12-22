#pragma once

#include <cstdint>

#include "itchgen/writer.hpp"

namespace itchgen {

struct RandomOptions {
  std::uint64_t messages = 0;  // valid messages in the stream, all of them counted
  std::uint64_t seed = 0;
  std::uint16_t stocks = 100;  // 1 to 9999
  // Extra broken messages: one after every so many valid ones. 0 for none.
  std::uint64_t unknown_every = 0;       // a type that doesn't exist
  std::uint64_t wrong_length_every = 0;  // an order delete that is one byte short
};

// The fewest messages a stream with this many stocks can have: the start and end of the day.
std::uint64_t fewest_messages(std::uint16_t stocks);

// Throws std::invalid_argument for options that no stream can meet. write_random checks them too:
// this is for finding out before a file is opened.
void check_options(const RandomOptions& options);

// Writes a made-up day that is valid from the first message to the last: every order named is in
// the book, no more shares are taken than it has left, and no book is ever locked or crossed.
// The same options give the same bytes on every machine.
// Throws std::invalid_argument for options that no stream can meet.
void write_random(const RandomOptions& options, StreamWriter& out);

}  // namespace itchgen
