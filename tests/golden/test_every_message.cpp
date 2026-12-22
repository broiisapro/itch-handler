// every_message.yaml is turned into bytes, the bytes are read back field by field at the offsets
// of the message headers, and the values are compared with every_message.fields.yaml.

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "itch/messages.hpp"
#include "stream.hpp"

namespace {

using golden::Fields;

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
    EXPECT_EQ(golden::fields_of(messages[i]), expected[i]);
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
