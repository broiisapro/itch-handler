#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

#include "itchgen/random.hpp"

// The stream is checked by a second, small reading of it here, with sizes and offsets typed from
// the specification.

namespace {

using itchgen::Bytes;

Bytes generate(const itchgen::RandomOptions& options) {
  const std::filesystem::path path =
      std::filesystem::path(testing::TempDir()) /
      ("itchgen_random_" +
       std::string(testing::UnitTest::GetInstance()->current_test_info()->name()));
  {
    itchgen::StreamWriter out(path, itchgen::Compression::kNone);
    itchgen::write_random(options, out);
    out.close();
  }
  std::ifstream in(path, std::ios::binary);
  Bytes bytes;
  for (std::istreambuf_iterator<char> it(in), end; it != end; ++it) {
    bytes.push_back(static_cast<std::byte>(*it));
  }
  std::filesystem::remove(path);
  return bytes;
}

std::uint64_t number(const Bytes& message, std::size_t offset, std::size_t size) {
  std::uint64_t value = 0;
  for (std::size_t i = offset; i < offset + size; ++i) {
    value = value * 256 + std::to_integer<std::uint64_t>(message.at(i));
  }
  return value;
}

const std::map<char, std::size_t> kSizes = {
    {'S', 12}, {'R', 39}, {'H', 25}, {'Y', 20}, {'L', 26}, {'V', 35}, {'W', 12}, {'K', 28},
    {'J', 35}, {'h', 21}, {'A', 36}, {'F', 40}, {'E', 31}, {'C', 36}, {'X', 23}, {'D', 19},
    {'U', 35}, {'P', 44}, {'Q', 40}, {'B', 19}, {'I', 50}, {'N', 20}, {'O', 48}};

struct Order {
  std::uint64_t locate;
  char side;
  std::uint64_t price;
  std::uint64_t shares;
};

// Replays the stream and fails on anything a book would complain about.
struct Checker {
  std::map<std::uint64_t, Order> orders;
  std::map<std::uint64_t, std::multiset<std::uint64_t>> bids;
  std::map<std::uint64_t, std::multiset<std::uint64_t>> asks;
  std::set<std::uint64_t> stocks;
  std::set<std::uint64_t> matches;
  std::set<std::uint64_t> references;  // every order number ever used
  std::map<char, std::uint64_t> count;
  std::uint64_t unknown = 0;
  std::uint64_t wrong_length = 0;
  std::uint64_t last_time = 0;
  std::string events;

  void add(std::uint64_t ref, const Order& order) {
    EXPECT_TRUE(references.insert(ref).second) << "order number used twice: " << ref;
    EXPECT_TRUE(stocks.contains(order.locate)) << "order before the stock directory";
    EXPECT_GT(order.shares, 0U);
    EXPECT_TRUE(order.side == 'B' || order.side == 'S');
    orders[ref] = order;
    (order.side == 'B' ? bids : asks)[order.locate].insert(order.price);
    const auto& bid = bids[order.locate];
    const auto& ask = asks[order.locate];
    if (!bid.empty() && !ask.empty()) {
      EXPECT_LT(*bid.rbegin(), *ask.begin()) << "locked or crossed book, stock " << order.locate;
    }
  }

  void take(std::uint64_t ref, std::uint64_t locate, std::uint64_t shares) {
    const auto found = orders.find(ref);
    ASSERT_NE(found, orders.end()) << "unknown order " << ref;
    Order& order = found->second;
    EXPECT_EQ(order.locate, locate);
    ASSERT_LE(shares, order.shares) << "more shares than order " << ref << " has";
    order.shares -= shares;
    if (order.shares == 0) {
      auto& side = (order.side == 'B' ? bids : asks)[order.locate];
      side.erase(side.find(order.price));
      orders.erase(found);
    }
  }

  void message(const Bytes& m) {
    const char type = std::to_integer<char>(m.at(0));
    if (!kSizes.contains(type)) {
      ++unknown;
      return;
    }
    if (m.size() != kSizes.at(type)) {
      ++wrong_length;
      return;
    }
    ++count[type];
    const std::uint64_t locate = number(m, 1, 2);
    const std::uint64_t time = number(m, 5, 6);
    EXPECT_GE(time, last_time) << "time goes backwards";
    last_time = time;
    switch (type) {
      case 'S':
        events += std::to_integer<char>(m.at(11));
        break;
      case 'R':
        EXPECT_TRUE(stocks.insert(locate).second);
        break;
      case 'A':
      case 'F':
        add(number(m, 11, 8),
            {locate, std::to_integer<char>(m.at(19)), number(m, 32, 4), number(m, 20, 4)});
        break;
      case 'E':
      case 'C':
        EXPECT_TRUE(matches.insert(number(m, 23, 8)).second);
        take(number(m, 11, 8), locate, number(m, 19, 4));
        break;
      case 'X':
        take(number(m, 11, 8), locate, number(m, 19, 4));
        break;
      case 'D': {
        const auto found = orders.find(number(m, 11, 8));
        ASSERT_NE(found, orders.end());
        take(number(m, 11, 8), locate, found->second.shares);
        break;
      }
      case 'U': {
        const auto found = orders.find(number(m, 11, 8));
        ASSERT_NE(found, orders.end());
        Order order = found->second;
        take(number(m, 11, 8), locate, order.shares);
        order.shares = number(m, 27, 4);
        order.price = number(m, 31, 4);
        add(number(m, 19, 8), order);
        break;
      }
      case 'P':
        EXPECT_TRUE(matches.insert(number(m, 36, 8)).second);
        break;
      case 'Q':
        EXPECT_TRUE(matches.insert(number(m, 31, 8)).second);
        break;
      case 'B':
        EXPECT_TRUE(matches.contains(number(m, 11, 8))) << "broke a trade that never happened";
        break;
      default:
        break;
    }
  }

  std::uint64_t valid() const {
    std::uint64_t total = 0;
    for (const auto& [type, n] : count) {
      total += n;
    }
    return total;
  }
};

Checker check(const Bytes& stream) {
  Checker checker;
  std::size_t at = 0;
  while (at + 2 <= stream.size() && !testing::Test::HasFailure()) {
    const std::size_t size = std::to_integer<std::size_t>(stream[at]) * 256 +
                             std::to_integer<std::size_t>(stream[at + 1]);
    at += 2;
    if (at + size > stream.size() || size == 0) {
      ADD_FAILURE() << "bad length at byte " << at;
      break;
    }
    checker.message(Bytes(stream.begin() + static_cast<std::ptrdiff_t>(at),
                          stream.begin() + static_cast<std::ptrdiff_t>(at + size)));
    at += size;
  }
  return checker;
}

TEST(Random, IsAValidDayWithEveryTypeOfMessage) {
  const Checker day = check(generate({.messages = 100'000, .seed = 1, .stocks = 20}));
  EXPECT_EQ(day.valid(), 100'000U);
  EXPECT_EQ(day.unknown, 0U);
  EXPECT_EQ(day.wrong_length, 0U);
  EXPECT_EQ(day.events, "OSQMEC");
  EXPECT_EQ(day.stocks.size(), 20U);
  EXPECT_EQ(day.count.size(), 23U) << "a message type never appeared";
  // The busy types are really busy.
  EXPECT_GT(day.count.at('A'), 30'000U);
  EXPECT_GT(day.count.at('D'), 20'000U);
  EXPECT_GT(day.count.at('E'), 3'000U);
  EXPECT_GT(day.count.at('U'), 2'000U);
}

TEST(Random, TheSmallestStreamIsTheStartAndEndOfTheDay) {
  const std::uint64_t fewest = itchgen::fewest_messages(3);
  EXPECT_EQ(fewest, 19U);  // O, 3 R, 3 H, S, V, Q, 3 crosses, M, 3 crosses, E, C
  const Checker day = check(generate({.messages = fewest, .seed = 5, .stocks = 3}));
  EXPECT_EQ(day.valid(), fewest);
  EXPECT_EQ(day.events, "OSQMEC");
  EXPECT_THROW(generate({.messages = fewest - 1, .seed = 5, .stocks = 3}), std::invalid_argument);
}

TEST(Random, RefusesNoStocksAndTooMany) {
  EXPECT_THROW(generate({.messages = 1'000'000, .seed = 1, .stocks = 0}), std::invalid_argument);
  EXPECT_THROW(generate({.messages = 1'000'000, .seed = 1, .stocks = 10'000}),
               std::invalid_argument);
}

TEST(Random, TheSeedDecidesTheStream) {
  const itchgen::RandomOptions options{.messages = 5'000, .seed = 7, .stocks = 5};
  const Bytes first = generate(options);
  EXPECT_EQ(first, generate(options));
  itchgen::RandomOptions other = options;
  other.seed = 8;
  EXPECT_NE(first, generate(other));
}

TEST(Random, AddsBrokenMessagesOnTopOfTheValidOnes) {
  const Checker day = check(generate({.messages = 10'000,
                                      .seed = 3,
                                      .stocks = 5,
                                      .unknown_every = 1'000,
                                      .wrong_length_every = 2'500}));
  EXPECT_EQ(day.valid(), 10'000U);
  EXPECT_EQ(day.unknown, 10U);
  EXPECT_EQ(day.wrong_length, 4U);
}

}  // namespace
