#include "itch/net/disturber.hpp"

namespace itch::net {
namespace {

// The numbers of SplitMix64, a small random generator whose output n can be calculated directly.
constexpr std::uint64_t kStep = 0x9E3779B97F4A7C15U;

constexpr std::uint64_t mix(std::uint64_t value) {
  value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9U;
  value = (value ^ (value >> 27U)) * 0x94D049BB133111EBU;
  return value ^ (value >> 31U);
}

// 53 random bits as a number from 0 to just below 1.
constexpr bool happens(double chance, std::uint64_t random) {
  return static_cast<double>(random >> 11U) * 0x1p-53 < chance;
}

}  // namespace

Fate fate_of(const Disturbance& disturbance, std::uint64_t number) {
  const std::uint64_t start = mix(mix(disturbance.seed + kStep) ^ number);
  const auto random = [start](std::uint64_t n) { return mix(start + n * kStep); };
  Fate fate;
  fate.lost = happens(disturbance.loss, random(1));
  fate.duplicated = happens(disturbance.duplicate, random(2));
  if (happens(disturbance.reorder, random(3))) {
    fate.delay = 1 + static_cast<std::uint32_t>(random(4) % kLongestDelay);
  }
  return fate;
}

}  // namespace itch::net
