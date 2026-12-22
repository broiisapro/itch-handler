#pragma once

#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Turns bytes typed by hand into a message. Hexadecimal digits come in pairs, 'quotes' hold text,
// and spaces between them mean nothing: wire("'D' 0001 0002 000000000003 0000000000000004").
inline std::vector<std::byte> wire(std::string_view typed) {
  const auto digit = [](char c) -> unsigned {
    if (c >= '0' && c <= '9') return static_cast<unsigned>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<unsigned>(c - 'a') + 10U;
    if (c >= 'A' && c <= 'F') return static_cast<unsigned>(c - 'A') + 10U;
    throw std::invalid_argument(std::string("not a hexadecimal digit: ") + c);
  };
  std::vector<std::byte> bytes;
  for (std::size_t i = 0; i < typed.size(); ++i) {
    if (typed[i] == ' ') continue;
    if (typed[i] == '\'') {
      const std::size_t close = typed.find('\'', i + 1);
      if (close == std::string_view::npos) throw std::invalid_argument("quote without an end");
      for (const char c : typed.substr(i + 1, close - i - 1)) {
        bytes.push_back(static_cast<std::byte>(c));
      }
      i = close;
      continue;
    }
    if (i + 1 == typed.size()) throw std::invalid_argument("half a byte at the end");
    bytes.push_back(static_cast<std::byte>(digit(typed[i]) * 16U + digit(typed[i + 1])));
    ++i;
  }
  return bytes;
}

// Puts the 2-byte length in front of a message and adds both to a stream.
inline void append_message(std::vector<std::byte>& stream, std::span<const std::byte> body) {
  stream.push_back(static_cast<std::byte>(body.size() >> 8));
  stream.push_back(static_cast<std::byte>(body.size() & 0xFF));
  stream.insert(stream.end(), body.begin(), body.end());
}
