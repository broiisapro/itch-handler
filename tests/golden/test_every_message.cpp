// every_message.yaml is turned into bytes, the bytes are read back field by field at the offsets
// of the message headers, and the values are compared with every_message.fields.yaml.

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include "itch/messages.hpp"
#include "stream.hpp"

namespace {

using Fields = std::map<std::string, std::string>;

std::uint64_t big_endian(const golden::Bytes& message, std::size_t offset, std::size_t size) {
  std::uint64_t value = 0;
  for (std::size_t i = offset; i < offset + size; ++i) {
    value = value * 256 + std::to_integer<std::uint64_t>(message.at(i));
  }
  return value;
}

template <class Member>
std::string field_text(const golden::Bytes& message, std::size_t offset, std::size_t size) {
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
Fields fields_of(const golden::Bytes& bytes) {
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
Fields fields_of(const golden::Bytes& bytes, itch::MessageList<Messages...>) {
  const char type = std::to_integer<char>(bytes.at(0));
  Fields fields;
  const bool known =
      ((type == Messages::kType && (fields = fields_of<Messages>(bytes), true)) || ...);
  EXPECT_TRUE(known) << "unknown type " << type;
  return fields;
}

std::vector<Fields> expected_fields() {
  std::vector<Fields> entries;
  for (const YAML::Node& entry : YAML::LoadFile(golden::path("every_message.fields.yaml"))) {
    Fields fields;
    for (const auto& field : entry) {
      EXPECT_TRUE(fields.emplace(field.first.Scalar(), field.second.Scalar()).second)
          << "twice: " << field.first.Scalar();
    }
    entries.push_back(fields);
  }
  return entries;
}

TEST(EveryMessage, EveryFieldIsTheExpectedOne) {
  const std::vector<golden::Bytes> messages = golden::messages_of("every_message.yaml");
  const std::vector<Fields> expected = expected_fields();
  ASSERT_EQ(messages.size(), expected.size());
  for (std::size_t i = 0; i < messages.size(); ++i) {
    SCOPED_TRACE("message " + std::to_string(i + 1));
    EXPECT_EQ(fields_of(messages[i], itch::AllMessages{}), expected[i]);
  }
}

TEST(EveryMessage, NoTypeIsMissing) {
  std::set<std::string> types;
  for (const Fields& fields : expected_fields()) {
    types.insert(fields.at("type"));
  }
  EXPECT_EQ(types.size(), itch::AllMessages::kCount);
}

}  // namespace
