#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "bytes.hpp"
#include "itch/net/disturber.hpp"

namespace {

using namespace itch::net;

// Which packets arrive, in order. Packet `n` holds its own number.
std::vector<int> arrivals(const Disturbance& disturbance, int packets, bool flush = true) {
  std::vector<int> result;
  const auto send = [&](std::span<const std::byte> packet) {
    ASSERT_EQ(packet.size(), 2U);
    result.push_back(std::to_integer<int>(packet[0]) * 256 + std::to_integer<int>(packet[1]));
  };
  Disturber disturber(disturbance);
  for (int n = 0; n < packets; ++n) {
    const Bytes packet{static_cast<std::byte>(n / 256), static_cast<std::byte>(n % 256)};
    disturber.pass(static_cast<std::uint64_t>(n), packet, send);
  }
  if (flush) {
    disturber.flush(send);
  }
  return result;
}

std::vector<int> all(int packets) {
  std::vector<int> result(static_cast<std::size_t>(packets));
  for (int n = 0; n < packets; ++n) {
    result[static_cast<std::size_t>(n)] = n;
  }
  return result;
}

TEST(Disturber, ChangesNothingByDefault) { EXPECT_EQ(arrivals({}, 1000), all(1000)); }

TEST(Disturber, LosesAboutAsManyAsAsked) {
  const auto arrived = arrivals({.loss = 0.1, .seed = 7}, 20'000);
  EXPECT_GT(arrived.size(), 17'700U);
  EXPECT_LT(arrived.size(), 18'300U);
  EXPECT_TRUE(std::ranges::is_sorted(arrived));
  EXPECT_TRUE(arrivals({.loss = 1}, 1000).empty());
}

TEST(Disturber, SameSeedSameLosses) {
  const Disturbance disturbance{.loss = 0.1, .reorder = 0.1, .duplicate = 0.1, .seed = 7};
  Disturbance other = disturbance;
  other.seed = 8;
  EXPECT_EQ(arrivals(disturbance, 5000), arrivals(disturbance, 5000));
  EXPECT_NE(arrivals(disturbance, 5000), arrivals(other, 5000));
}

TEST(Disturber, FateDoesNotDependOnTheOrderOfTheQuestions) {
  const Disturbance disturbance{.loss = 0.3, .reorder = 0.3, .duplicate = 0.3, .seed = 3};
  std::vector<Fate> forwards;
  std::vector<Fate> backwards;
  for (std::uint64_t n = 0; n < 1000; ++n) {
    forwards.push_back(fate_of(disturbance, n));
    backwards.push_back(fate_of(disturbance, 999 - n));
  }
  std::ranges::reverse(backwards);
  EXPECT_EQ(forwards, backwards);
}

// More loss must not change which packets are late, so the three can be tried one by one.
TEST(Disturber, TheThreeAreIndependent) {
  const Disturbance one{.reorder = 0.2, .duplicate = 0.2, .seed = 5};
  Disturbance two = one;
  two.loss = 0.5;
  int lost_and_late = 0;
  for (std::uint64_t n = 0; n < 10'000; ++n) {
    EXPECT_EQ(fate_of(one, n).delay, fate_of(two, n).delay);
    EXPECT_EQ(fate_of(one, n).duplicated, fate_of(two, n).duplicated);
    lost_and_late += fate_of(two, n).lost && fate_of(two, n).delay > 0 ? 1 : 0;
  }
  EXPECT_GT(lost_and_late, 850);  // half of a fifth
  EXPECT_LT(lost_and_late, 1150);
}

TEST(Disturber, LatePacketsArriveOnceAndNotTooLate) {
  auto arrived = arrivals({.reorder = 0.1, .seed = 7}, 10'000);
  EXPECT_FALSE(std::ranges::is_sorted(arrived));
  int highest = -1;
  int late = 0;
  for (const int n : arrived) {
    EXPECT_GE(n, highest - static_cast<int>(kLongestDelay));
    late += n < highest ? 1 : 0;
    highest = std::max(highest, n);
  }
  EXPECT_GT(late, 850);
  EXPECT_LT(late, 1150);
  std::ranges::sort(arrived);
  EXPECT_EQ(arrived, all(10'000));
}

TEST(Disturber, LateMeansFromOneToEightPacketsLater) {
  std::vector<int> times(kLongestDelay + 2);
  for (std::uint64_t n = 0; n < 8000; ++n) {
    const std::uint32_t delay = fate_of({.reorder = 1}, n).delay;
    ASSERT_GE(delay, 1U);
    ASSERT_LE(delay, kLongestDelay);
    ++times[delay];
  }
  for (std::uint32_t delay = 1; delay <= kLongestDelay; ++delay) {
    EXPECT_GT(times[delay], 850) << delay;
  }
}

TEST(Disturber, LatePacketArrivesAfterExactlySoManyOthers) {
  const Disturbance disturbance{.reorder = 0.01, .seed = 1};
  std::uint64_t first = 0;
  while (fate_of(disturbance, first).delay == 0) {
    ++first;
  }
  const std::uint32_t delay = fate_of(disturbance, first).delay;
  Disturber disturber(disturbance);
  std::uint32_t others = 0;
  bool arrived = false;
  disturber.pass(first, text("late"), [&](auto) { FAIL() << "it isn't due yet"; });
  // Number 0 is on time, or it would be the first late one itself.
  while (!arrived && others < 100) {
    ++others;
    disturber.pass(0, text("other"), [&](std::span<const std::byte> packet) {
      arrived = arrived || copy(packet) == text("late");
    });
  }
  EXPECT_EQ(others, delay);
}

TEST(Disturber, FlushSendsWhatIsStillLate) {
  const Disturbance disturbance{.reorder = 1, .seed = 7};
  EXPECT_LT(arrivals(disturbance, 100, false).size(), 100U);
  EXPECT_EQ(arrivals(disturbance, 100, true).size(), 100U);

  Disturber disturber(disturbance);
  int sent = 0;
  const auto count = [&](auto) { ++sent; };
  disturber.pass(1, text("a"), count);
  disturber.flush(count);
  disturber.flush(count);
  EXPECT_EQ(sent, 1) << "and only once";
}

TEST(Disturber, DuplicatesArriveTwice) {
  auto arrived = arrivals({.duplicate = 1}, 100);
  ASSERT_EQ(arrived.size(), 200U);
  for (std::size_t i = 0; i < arrived.size(); ++i) {
    EXPECT_EQ(arrived[i], static_cast<int>(i / 2));
  }
  // The second copy of a late one is what comes late.
  arrived = arrivals({.reorder = 1, .duplicate = 1}, 100);
  EXPECT_EQ(arrived.size(), 200U);
  EXPECT_EQ(arrived[0], 0);
  EXPECT_FALSE(std::ranges::is_sorted(arrived));
}

}  // namespace
