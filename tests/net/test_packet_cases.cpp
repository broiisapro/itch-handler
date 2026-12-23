// The packets in tests/data/mold were typed by hand from the specification, without a look at this
// library. Here a made-up sender sends exactly those bytes to the real listener.

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "bytes.hpp"
#include "itch/feed/reader.hpp"
#include "itch/net/listener.hpp"
#include "itch/net/mold.hpp"
#include "itch/net/udp_socket.hpp"
#include "itchgen/scenario.hpp"

namespace {

using namespace itch::net;
using namespace std::chrono_literals;

std::string data(const std::string& name) { return std::string(ITCH_DATA_DIR) + "/mold/" + name; }

const YAML::Node& cases_file() {
  static const YAML::Node file = YAML::LoadFile(data("cases.yaml"));
  return file;
}

// A packet is written as a list of pieces of hexadecimal.
Bytes packet(const YAML::Node& name) {
  std::string digits;
  for (const auto& piece : cases_file()["packets"][name.as<std::string>()]) {
    for (const char c : piece.as<std::string>()) {
      if (c != ' ') {
        digits += c;
      }
    }
  }
  Bytes bytes;
  for (std::size_t i = 0; i + 1 < digits.size(); i += 2) {
    bytes.push_back(static_cast<std::byte>(std::stoul(digits.substr(i, 2), nullptr, 16)));
  }
  EXPECT_GE(bytes.size(), kHeaderBytes);
  return bytes;
}

// Sends the packets of a case to the first listener that greets, then answers its requests.
class Sender {
 public:
  explicit Sender(const YAML::Node& one) {
    for (const auto& name : one["stream"]) {
      packets_.push_back(packet(name));
    }
    for (const auto& answer : one["answers"]) {
      answers_[answer.first.as<std::uint64_t>()] = packet(answer.second);
    }
    thread_ = std::thread([this] { run(); });
  }

  ListenerOptions options() const {
    ListenerOptions options;
    options.stream_port = stream_.local().port();
    options.request_port = requests_.local().port();
    options.first_retry = 50ms;
    options.most_requests = 4;
    return options;
  }

  // Where each request started. Ends the sender.
  std::set<std::uint64_t> finish() {
    stop_ = true;
    thread_.join();
    return asked_from_;
  }

 private:
  void run() {
    std::array<std::byte, 2000> buffer{};
    std::optional<Address> listener;
    while (!stop_) {
      wait_for_packet({&stream_, &requests_}, 5ms);
      const auto greeting = stream_.receive(buffer);
      if (greeting && !listener) {
        listener = greeting->from;
        for (const Bytes& bytes : packets_) {
          stream_.send(bytes, *listener);
        }
      }
      if (const auto request = requests_.receive(buffer)) {
        const auto header = read_request(request->packet);
        ASSERT_TRUE(header);
        EXPECT_EQ(header->session, make_session("ITCH"));
        asked_from_.insert(header->sequence);
        const auto answer = answers_.find(header->sequence);
        if (answer != answers_.end()) {
          requests_.send(answer->second, request->from);
        }
      }
    }
  }

  std::vector<Bytes> packets_;
  std::map<std::uint64_t, Bytes> answers_;
  std::set<std::uint64_t> asked_from_;
  UdpSocket stream_{Address::resolve("127.0.0.1", 0)};
  UdpSocket requests_{Address::resolve("127.0.0.1", 0)};
  std::atomic<bool> stop_ = false;
  std::thread thread_;
};

TEST(PacketCases, ListenerDoesWhatEachCaseSays) {
  // As a file holds them: every message behind its length.
  const Bytes stream = itchgen::read_scenario(data("stream.yaml"));
  constexpr std::size_t kMessageBytes = 2 + 12;  // all six are system events
  ASSERT_EQ(stream.size(), 6 * kMessageBytes);

  int cases = 0;
  for (const YAML::Node& one : cases_file()["cases"]) {
    SCOPED_TRACE(one["name"].as<std::string>());
    ++cases;
    Sender sender(one);
    itch::feed::Reader reader(std::make_unique<Listener>(sender.options()));
    Bytes heard;
    for (auto body = reader.next(); !body.empty(); body = reader.next()) {
      heard.push_back(static_cast<std::byte>(body.size() >> 8U));
      heard.push_back(static_cast<std::byte>(body.size() & 0xFFU));
      heard.insert(heard.end(), body.begin(), body.end());
    }
    const std::set<std::uint64_t> asked_from = sender.finish();

    const auto size =
        static_cast<std::ptrdiff_t>(one["delivers"].as<std::size_t>() * kMessageBytes);
    EXPECT_EQ(heard, Bytes(stream.begin(), stream.begin() + size));
    if (one["ends"].as<std::string>() == "complete") {
      EXPECT_EQ(reader.report().end, itch::feed::StreamEnd::kComplete);
    } else {
      EXPECT_EQ(reader.report().end, itch::feed::StreamEnd::kReadError);
      EXPECT_EQ(reader.report().error, ListenerError::kMissing);
    }

    std::set<std::uint64_t> allowed;
    for (const auto& number : one["must_ask_from"]) {
      allowed.insert(number.as<std::uint64_t>());
      EXPECT_TRUE(asked_from.contains(number.as<std::uint64_t>())) << "never asked from " << number;
    }
    for (const auto& number : one["may_ask_from"]) {
      allowed.insert(number.as<std::uint64_t>());
    }
    for (const std::uint64_t number : asked_from) {
      EXPECT_TRUE(allowed.contains(number)) << "asked from " << number;
    }
  }
  EXPECT_EQ(cases, 7);
}

}  // namespace
