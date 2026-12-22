#include <gtest/gtest.h>

#include <concepts>
#include <cstdint>
#include <limits>
#include <sstream>

#include "itch/price.hpp"
#include "itch/types.hpp"

namespace {

using itch::Alpha;
using itch::Price4;
using itch::Price8;

TEST(Price, PrintsEveryDecimal) {
  EXPECT_EQ(to_string(Price4{1'234'500}), "123.4500");
  EXPECT_EQ(to_string(Price4{2'000'000'000}), "200000.0000");
  EXPECT_EQ(to_string(Price8{412'345'678'901}), "4123.45678901");
}

TEST(Price, PrintsSmallValuesWithLeadingZeros) {
  EXPECT_EQ(to_string(Price4{0}), "0.0000");
  EXPECT_EQ(to_string(Price4{1}), "0.0001");
  EXPECT_EQ(to_string(Price4{9'999}), "0.9999");
  EXPECT_EQ(to_string(Price4{10'000}), "1.0000");
  EXPECT_EQ(to_string(Price8{1}), "0.00000001");
}

TEST(Price, PrintsTheLargestValues) {
  EXPECT_EQ(to_string(Price4{std::numeric_limits<std::uint32_t>::max()}), "429496.7295");
  EXPECT_EQ(to_string(Price8{std::numeric_limits<std::uint64_t>::max()}), "184467440737.09551615");
}

TEST(Price, ComparesByValue) {
  EXPECT_LT(Price4{99'999}, Price4{100'000});
  EXPECT_EQ(Price4{100'000}, Price4{100'000});
  EXPECT_GT(Price8{2}, Price8{1});
}

TEST(Price, StreamsAsText) {
  std::ostringstream out;
  out << Price4{1'234'500} << ' ' << Price8{1};
  EXPECT_EQ(out.str(), "123.4500 0.00000001");
}

// Prices never become floating-point numbers, and the two kinds never mix.
static_assert(!std::convertible_to<Price4, double>);
static_assert(!std::constructible_from<double, Price4>);
static_assert(!std::constructible_from<double, Price8>);
static_assert(!std::equality_comparable_with<Price4, Price8>);

TEST(Alpha, ViewLeavesOutThePadding) {
  EXPECT_EQ((Alpha<8>{{'A', 'A', 'P', 'L', ' ', ' ', ' ', ' '}}.view()), "AAPL");
  EXPECT_EQ((Alpha<4>{{'L', 'U', 'D', 'P'}}.view()), "LUDP");
  EXPECT_EQ((Alpha<4>{{' ', ' ', ' ', ' '}}.view()), "");
}

TEST(Alpha, ViewKeepsSpacesInsideTheText) {
  EXPECT_EQ((Alpha<4>{{' ', 'A', ' ', 'B'}}.view()), " A B");
}

TEST(Alpha, StreamsAsText) {
  std::ostringstream out;
  out << '[' << Alpha<4>{{'T', '1', ' ', ' '}} << ']';
  EXPECT_EQ(out.str(), "[T1]");
}

}  // namespace
