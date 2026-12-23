// The packets of tests/data/mold are typed by hand. This checks them: each against the layout of
// Nasdaq's MoldUDP64 specification, their messages against the same stream written as a scenario,
// and each case against a deliberately simple listener. None of the library's network code is used.

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "itchgen/scenario.hpp"

namespace {

using itchgen::Bytes;

std::string data(const std::string& name) { return std::string(ITCH_DATA_DIR) + "/mold/" + name; }

struct Packet {
  std::string session;
  std::uint64_t sequence = 0;
  std::uint16_t count = 0;
  std::vector<Bytes> messages;

  bool is_end_of_session() const { return count == 0xFFFF; }
};

std::uint64_t big_endian(const Bytes& bytes, std::size_t at, std::size_t size) {
  std::uint64_t value = 0;
  for (std::size_t i = at; i < at + size; ++i) {
    value = value * 256 + std::to_integer<std::uint64_t>(bytes.at(i));
  }
  return value;
}

// Session in bytes 0 to 9, sequence number in 10 to 17, message count in 18 and 19, then each
// message behind its length in 2 bytes.
Packet read_packet(const Bytes& bytes) {
  Packet packet;
  for (std::size_t i = 0; i < 10; ++i) {
    packet.session += std::to_integer<char>(bytes.at(i));
  }
  packet.sequence = big_endian(bytes, 10, 8);
  packet.count = static_cast<std::uint16_t>(big_endian(bytes, 18, 2));
  std::size_t at = 20;
  for (std::uint16_t i = 0; !packet.is_end_of_session() && i < packet.count; ++i) {
    const std::size_t size = big_endian(bytes, at, 2);
    at += 2;
    EXPECT_LE(at + size, bytes.size()) << "a message is cut off";
    packet.messages.emplace_back(
        bytes.begin() + static_cast<std::ptrdiff_t>(at),
        bytes.begin() + static_cast<std::ptrdiff_t>(std::min(at + size, bytes.size())));
    at += size;
  }
  EXPECT_EQ(at, bytes.size()) << "bytes after the last message";
  return packet;
}

// A packet is written as a list of pieces of hexadecimal, one piece for each field or message.
Bytes from_hex(const YAML::Node& pieces) {
  Bytes bytes;
  for (const auto& piece : pieces) {
    const auto text = piece.as<std::string>();
    std::string digits;
    for (const char c : text) {
      if (c != ' ') {
        digits += c;
      }
    }
    EXPECT_EQ(digits.size() % 2, 0U) << text;
    for (std::size_t i = 0; i + 1 < digits.size(); i += 2) {
      bytes.push_back(static_cast<std::byte>(std::stoul(digits.substr(i, 2), nullptr, 16)));
    }
  }
  return bytes;
}

// The messages of stream.yaml, the whole stream that the packets carry.
std::vector<Bytes> whole_stream() {
  const Bytes stream = itchgen::read_scenario(data("stream.yaml"));
  std::vector<Bytes> messages;
  for (std::size_t at = 0; at + 2 <= stream.size();) {
    const std::size_t size = big_endian(stream, at, 2);
    at += 2;
    messages.emplace_back(stream.begin() + static_cast<std::ptrdiff_t>(at),
                          stream.begin() + static_cast<std::ptrdiff_t>(at + size));
    at += size;
  }
  return messages;
}

const YAML::Node& cases_file() {
  static const YAML::Node file = YAML::LoadFile(data("cases.yaml"));
  return file;
}

Packet named(const std::string& name) {
  const YAML::Node pieces = cases_file()["packets"][name];
  EXPECT_TRUE(pieces) << "no packet " << name;
  return read_packet(from_hex(pieces));
}

TEST(MoldPackets, AreLaidOutAsTheSpecificationSaysAndCarryTheStream) {
  const std::vector<Bytes> stream = whole_stream();
  ASSERT_EQ(stream.size(), 6U);
  ASSERT_GT(cases_file()["packets"].size(), 0U);
  for (const auto& entry : cases_file()["packets"]) {
    const auto name = entry.first.as<std::string>();
    SCOPED_TRACE(name);
    const Packet packet = named(name);
    EXPECT_EQ(packet.session, "ITCH      ");
    ASSERT_GE(packet.sequence, 1U);
    if (packet.messages.empty()) {
      // A heartbeat or the end of the session gives the number of the next message.
      EXPECT_TRUE(packet.count == 0 || packet.is_end_of_session());
      EXPECT_EQ(packet.sequence, stream.size() + 1);
      continue;
    }
    ASSERT_LE(packet.sequence - 1 + packet.messages.size(), stream.size());
    for (std::size_t i = 0; i < packet.messages.size(); ++i) {
      EXPECT_EQ(packet.messages[i], stream[packet.sequence - 1 + i])
          << "message " << packet.sequence + i;
    }
  }
}

struct Outcome {
  std::vector<Bytes> delivered;
  std::vector<std::uint64_t> asked;  // the first number of each request, without repeats
  bool complete = false;
};

// Takes the packets of the stream one by one. It keeps what comes early, drops what it has, and
// asks at once for the first message it misses.
Outcome listen(const YAML::Node& one) {
  Outcome outcome;
  std::map<std::uint64_t, Bytes> held;
  std::uint64_t next = 1;
  std::uint64_t sent = 1;  // the number after the last message known to have been sent
  bool ended = false;
  const auto take = [&](const Packet& packet) {
    for (std::size_t i = 0; i < packet.messages.size(); ++i) {
      if (packet.sequence + i >= next) {
        held.emplace(packet.sequence + i, packet.messages[i]);
      }
    }
    sent = std::max(sent, packet.sequence + packet.messages.size());
    ended = ended || packet.is_end_of_session();
    for (auto found = held.find(next); found != held.end(); found = held.find(next)) {
      outcome.delivered.push_back(found->second);
      held.erase(found);
      ++next;
    }
  };
  for (const auto& name : one["stream"]) {
    take(named(name.as<std::string>()));
    while (next < sent) {
      if (outcome.asked.empty() || outcome.asked.back() != next) {
        outcome.asked.push_back(next);
      }
      const YAML::Node answer = one["answers"][std::to_string(next)];
      if (!answer) {
        break;
      }
      const std::uint64_t missing = next;
      take(named(answer.as<std::string>()));
      if (next == missing) {
        break;  // an answer without the missing message: asking again would give the same
      }
    }
  }
  outcome.complete = ended && next == sent;
  return outcome;
}

std::vector<std::uint64_t> numbers(const YAML::Node& list) {
  std::vector<std::uint64_t> out;
  for (const auto& number : list) {
    out.push_back(number.as<std::uint64_t>());
  }
  return out;
}

TEST(MoldCases, SayWhatASimpleListenerDoes) {
  const std::vector<Bytes> stream = whole_stream();
  std::set<std::string> seen;
  for (const YAML::Node& one : cases_file()["cases"]) {
    const auto name = one["name"].as<std::string>();
    SCOPED_TRACE(name);
    seen.insert(name);
    EXPECT_FALSE(one["listener"].as<std::string>().empty());
    const Outcome outcome = listen(one);

    const auto delivers = one["delivers"].as<std::size_t>();
    ASSERT_LE(delivers, stream.size());
    EXPECT_EQ(
        outcome.delivered,
        std::vector<Bytes>(stream.begin(), stream.begin() + static_cast<std::ptrdiff_t>(delivers)));
    EXPECT_EQ(one["ends"].as<std::string>(), outcome.complete ? "complete" : "error");

    // Every number it must ask from, and nothing beyond those it may.
    std::vector<std::uint64_t> allowed = numbers(one["must_ask_from"]);
    const std::vector<std::uint64_t> may = numbers(one["may_ask_from"]);
    for (const std::uint64_t number : allowed) {
      EXPECT_NE(std::find(outcome.asked.begin(), outcome.asked.end(), number), outcome.asked.end())
          << "never asked from " << number;
    }
    allowed.insert(allowed.end(), may.begin(), may.end());
    for (const std::uint64_t number : outcome.asked) {
      EXPECT_NE(std::find(allowed.begin(), allowed.end(), number), allowed.end())
          << "asked from " << number;
    }
  }
  EXPECT_EQ(seen, (std::set<std::string>{"gap_at_start", "gap_in_middle", "gap_at_end", "duplicate",
                                         "two_swapped", "end_of_session_with_messages_missing",
                                         "request_never_answered"}));
}

}  // namespace
