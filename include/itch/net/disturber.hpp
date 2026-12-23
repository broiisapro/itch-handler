#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace itch::net {

// What a network does to packets, done on purpose. The first three are chances from 0 to 1.
struct Disturbance {
  double loss = 0;
  double reorder = 0;
  double duplicate = 0;
  std::uint64_t seed = 1;
};

struct Fate {
  bool lost = false;
  bool duplicated = false;
  // It arrives after so many of the packets that follow it. 0 for at once, and at most
  // kLongestDelay. When it is duplicated too, the first copy arrives at once.
  std::uint32_t delay = 0;

  bool operator==(const Fate&) const = default;
};

inline constexpr std::uint32_t kLongestDelay = 8;

// Depends on the seed and the number alone, not on when it is asked or on what came before. So a
// run can be repeated: the same packets are lost every time.
Fate fate_of(const Disturbance& disturbance, std::uint64_t number);

// Stands between a sender and the network, or a network and its listener.
class Disturber {
 public:
  explicit Disturber(const Disturbance& disturbance) : disturbance_(disturbance) {}

  // Calls send(bytes) for everything that arrives now: this packet, unless it is lost or late, and
  // then the earlier ones that are due.
  template <class Send>
  void pass(std::uint64_t number, std::span<const std::byte> packet, Send send) {
    const Fate fate = fate_of(disturbance_, number);
    if (!fate.lost && (fate.delay == 0 || fate.duplicated)) {
      send(packet);
    }
    if (!fate.lost && fate.delay == 0 && fate.duplicated) {
      send(packet);
    }
    for (Late& late : late_) {
      if (--late.delay == 0) {
        send(std::span<const std::byte>(late.packet));
      }
    }
    std::erase_if(late_, [](const Late& late) { return late.delay == 0; });
    if (!fate.lost && fate.delay != 0) {
      late_.push_back({fate.delay, {packet.begin(), packet.end()}});
    }
  }

  // Sends what is still late, when no more packets will follow.
  template <class Send>
  void flush(Send send) {
    for (const Late& late : late_) {
      send(std::span<const std::byte>(late.packet));
    }
    late_.clear();
  }

 private:
  struct Late {
    std::uint32_t delay;
    std::vector<std::byte> packet;
  };

  Disturbance disturbance_;
  std::vector<Late> late_;  // in the order they were passed
};

}  // namespace itch::net
