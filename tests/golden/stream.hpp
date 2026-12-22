#pragma once

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include "itch/messages.hpp"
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

using Fields = std::map<std::string, std::string>;

inline std::uint64_t big_endian(const Bytes& message, std::size_t offset, std::size_t size) {
  std::uint64_t value = 0;
  for (std::size_t i = offset; i < offset + size; ++i) {
    value = value * 256 + std::to_integer<std::uint64_t>(message.at(i));
  }
  return value;
}

template <class Member>
std::string field_text(const Bytes& message, std::size_t offset, std::size_t size) {
  if constexpr (std::is_integral_v<Member> && !std::is_same_v<Member, char>) {
    return std::to_string(big_endian(message, offset, size));
  } else if constexpr (std::is_same_v<Member, itch::Price4> ||
                       std::is_same_v<Member, itch::Price8>) {
    return std::to_string(big_endian(message, offset, size));
  } else {
    std::string text;
    for (std::size_t i = offset; i < offset + size; ++i) {
      text += std::to_integer<char>(message.at(i));
    }
    // A single letter stays as it is. Longer text loses its padding.
    if (size > 1) {
      text.erase(text.find_last_not_of(' ') + 1);
    }
    return text;
  }
}

template <class Message>
Fields fields_of(const Bytes& bytes) {
  Fields fields{{"type", std::string(1, Message::kType)}};
  EXPECT_EQ(bytes.size(), Message::kWireSize);
  std::apply(
      [&]<class... Members>(const itch::Field<Message, Members>&... field) {
        ((fields[std::string(field.name)] = field_text<Members>(bytes, field.offset, field.size)),
         ...);
      },
      Message::kFields);
  return fields;
}

template <class... Messages>
Fields fields_of(const Bytes& bytes, itch::MessageList<Messages...>) {
  const char type = std::to_integer<char>(bytes.at(0));
  Fields fields;
  const bool known =
      ((type == Messages::kType && (fields = fields_of<Messages>(bytes), true)) || ...);
  EXPECT_TRUE(known) << "unknown type " << type;
  return fields;
}

// A message read back: its type and every field, as text.
inline Fields fields_of(const Bytes& bytes) { return fields_of(bytes, itch::AllMessages{}); }

}  // namespace golden
