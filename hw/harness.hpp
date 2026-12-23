// What the programs that run a file through the parser share: clocking it and reading the file.

#pragma once

#include <zlib.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>

#include "Vitch_parser.h"

namespace harness {

// One clock, with a byte or without.
inline void clock(Vitch_parser& top, bool valid, std::uint8_t data) {
  top.in_valid = valid;
  top.in_data = data;
  top.clk = 0;
  top.eval();
  top.clk = 1;
  top.eval();
}

inline void reset(Vitch_parser& top) {
  top.rst = 1;
  clock(top, false, 0);
  top.rst = 0;
}

// Calls take(byte) for every byte of a file, gzipped or not, until it returns false. Says on stderr
// when the file can't be opened or is damaged, and returns false. A gzip file that was cut off just
// ends, as it does for the C++ reader.
//
// The file is read to its end even after take() has had enough. zlib only finds damage when it gets
// there, and the damaged bytes before that can look like the end of the stream.
template <class Take>
bool for_each_byte(const char* path, Take take) {
  // gzopen reads a file that isn't gzipped as it is.
  const gzFile in = gzopen(path, "rb");
  if (in == nullptr) {
    std::cerr << "cannot open " << path << '\n';
    return false;
  }
  std::array<std::uint8_t, 1 << 16> block{};
  int size = 0;
  bool more = true;
  while ((size = gzread(in, block.data(), block.size())) > 0) {
    for (int i = 0; more && i < size; ++i) {
      more = take(block[static_cast<std::size_t>(i)]);
    }
  }
  int error = Z_OK;
  gzerror(in, &error);
  gzclose(in);
  if (error != Z_OK && error != Z_BUF_ERROR) {
    std::cerr << path << " is damaged or unreadable\n";
    return false;
  }
  return true;
}

}  // namespace harness
