#pragma once

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <vector>

#include "itchgen/scenario.hpp"

// What the tests in this folder share.

namespace golden {

using itchgen::Bytes;

// A file of this folder.
inline std::string path(const std::string& name) {
  return std::string(ITCH_GOLDEN_DIR) + "/" + name;
}

// The messages of a scenario, each without its length.
inline std::vector<Bytes> messages_of(const std::string& scenario) {
  const Bytes stream = itchgen::read_scenario(path(scenario));
  std::vector<Bytes> messages;
  std::size_t at = 0;
  while (at + 2 <= stream.size()) {
    const std::size_t size = std::to_integer<std::size_t>(stream[at]) * 256 +
                             std::to_integer<std::size_t>(stream[at + 1]);
    at += 2;
    if (size == 0 || at + size > stream.size()) {
      ADD_FAILURE() << scenario << ": a length that isn't a whole message";
      break;
    }
    messages.emplace_back(stream.begin() + static_cast<std::ptrdiff_t>(at),
                          stream.begin() + static_cast<std::ptrdiff_t>(at + size));
    at += size;
  }
  return messages;
}

}  // namespace golden
