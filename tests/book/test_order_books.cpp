#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "allocations.hpp"
#include "itch/book/order_books.hpp"

namespace {

using itch::Price4;
using itch::book::Level;
using itch::book::Order;
using itch::book::OrderBooks;
using itch::book::Side;

std::vector<std::uint64_t> queue_of(const OrderBooks& books, const Level& level) {
  std::vector<std::uint64_t> references;
  books.for_each_order(level, [&](const Order& order) { references.push_back(order.reference); });
  return references;
}

using References = std::vector<std::uint64_t>;

TEST(OrderBooks, BestPriceIsLastOnBothSides) {
  OrderBooks books;
  std::uint64_t reference = 0;
  for (const std::uint32_t price : {100U, 300U, 200U}) {
    books.add({.reference = ++reference, .price = {price}, .shares = 1, .side = Side::kBuy});
    books.add({.reference = ++reference, .price = {price}, .shares = 1, .side = Side::kSell});
  }
  EXPECT_EQ(books.levels(0, Side::kBuy).back().price, Price4{300});
  EXPECT_EQ(books.levels(0, Side::kSell).back().price, Price4{100});
  EXPECT_EQ(books.find_problem(), "");
}

// Every price of a deep side, there or missing, from the best one to beyond the worst one.
TEST(OrderBooks, EveryPriceOfADeepSideIsFound) {
  for (const Side side : {Side::kBuy, Side::kSell}) {
    for (std::uint32_t levels = 0; levels <= 40; ++levels) {
      for (std::uint32_t price = 1; price <= 2 * levels + 1; ++price) {
        OrderBooks books;
        for (std::uint32_t i = 1; i <= levels; ++i) {
          books.add({.reference = i, .price = {2 * i}, .shares = 1, .side = side});
        }
        books.add({.reference = 1000, .price = {price}, .shares = 1, .side = side});
        ASSERT_EQ(books.levels(0, side).size(), levels + price % 2);
        ASSERT_EQ(books.find_problem(), "") << levels << " levels, price " << price;
      }
    }
  }
}

TEST(OrderBooks, OrdersAtAPriceKeepTheirTurn) {
  OrderBooks books;
  for (std::uint64_t reference = 1; reference <= 5; ++reference) {
    books.add({.reference = reference, .price = {100}, .shares = 10});
  }
  books.reduce(books.find(2), 9);  // fewer shares, same place
  books.remove(books.find(3));     // from the middle
  books.remove(books.find(1));     // from the front
  books.remove(books.find(5));     // from the back
  books.add({.reference = 6, .price = {100}, .shares = 10});

  const Level& level = books.levels(0, Side::kBuy).back();
  EXPECT_EQ(queue_of(books, level), (References{2, 4, 6}));
  EXPECT_EQ(level.shares, 21U);
  EXPECT_EQ(level.orders, 3U);
  EXPECT_EQ(books.find_problem(), "");
}

TEST(OrderBooks, SecondOrderWithTheSameNumberIsRefused) {
  OrderBooks books;
  const Order first{.reference = 7, .price = {100}, .shares = 10, .locate = 1};
  EXPECT_TRUE(books.add(first));
  EXPECT_FALSE(books.add({.reference = 7, .price = {200}, .shares = 20, .locate = 2}));
  EXPECT_EQ(books.order(books.find(7)), first);
  EXPECT_TRUE(books.levels(2, Side::kBuy).empty());

  // The refused order must not have used up a slot.
  EXPECT_TRUE(books.add({.reference = 8, .price = {100}, .shares = 5, .locate = 1}));
  EXPECT_EQ(books.size(), 2U);
  EXPECT_EQ(books.find_problem(), "");
}

TEST(OrderBooks, SharesOfALevelDoNotOverflow) {
  OrderBooks books;
  books.add({.reference = 1, .price = {100}, .shares = 0xFFFFFFFF});
  books.add({.reference = 2, .price = {100}, .shares = 0xFFFFFFFF});
  EXPECT_EQ(books.levels(0, Side::kBuy).back().shares, 0x1FFFFFFFEU);
}

TEST(OrderBooks, FirstAndLastStockLocateHaveABook) {
  OrderBooks books;
  books.add({.reference = 1, .price = {100}, .shares = 1, .locate = 0});
  books.add({.reference = 2, .price = {100}, .shares = 1, .locate = 0xFFFF});
  EXPECT_EQ(books.levels(0, Side::kBuy).size(), 1U);
  EXPECT_EQ(books.levels(0xFFFF, Side::kBuy).size(), 1U);
  EXPECT_EQ(books.find_problem(), "");
}

// The same thing written in the most obvious way.
struct SimpleBooks {
  using Queue = std::list<Order>;
  std::map<std::pair<std::uint16_t, Side>, std::map<std::uint32_t, Queue>> sides;
  std::map<std::uint64_t, Order> orders;

  void add(const Order& order) {
    orders[order.reference] = order;
    sides[{order.locate, order.side}][order.price.raw].push_back(order);
  }
  void reduce(std::uint64_t reference, std::uint32_t shares) {
    Order& order = orders.at(reference);
    order.shares -= shares;
    for (Order& queued : sides.at({order.locate, order.side}).at(order.price.raw)) {
      if (queued.reference == reference) {
        queued.shares -= shares;
      }
    }
  }
  void remove(std::uint64_t reference) {
    const Order order = orders.at(reference);
    orders.erase(reference);
    auto& levels = sides.at({order.locate, order.side});
    Queue& queue = levels.at(order.price.raw);
    queue.remove_if([&](const Order& queued) { return queued.reference == reference; });
    if (queue.empty()) {
      levels.erase(order.price.raw);
    }
  }
};

// Compares one side of one stock, with every order in every queue.
std::string difference(const OrderBooks& books, const SimpleBooks& simple, std::uint16_t locate,
                       Side side) {
  std::vector<Level> levels(books.levels(locate, side).begin(), books.levels(locate, side).end());
  if (side == Side::kSell) {
    std::reverse(levels.begin(), levels.end());
  }
  const auto found = simple.sides.find({locate, side});
  const std::size_t expected_levels = found == simple.sides.end() ? 0 : found->second.size();
  if (levels.size() != expected_levels) {
    return "number of levels";
  }
  if (expected_levels == 0) {
    return {};
  }
  auto level = levels.begin();
  for (const auto& [price, queue] : found->second) {
    std::uint64_t shares = 0;
    auto expected = queue.begin();
    bool same_queue = true;
    books.for_each_order(*level, [&](const Order& order) {
      same_queue = same_queue && expected != queue.end() && order == *expected;
      if (expected != queue.end()) {
        shares += expected->shares;
        ++expected;
      }
    });
    if (!same_queue || expected != queue.end()) {
      return "orders at " + std::to_string(price);
    }
    if (level->price.raw != price || level->orders != queue.size() || level->shares != shares) {
      return "totals at " + std::to_string(price);
    }
    ++level;
  }
  return {};
}

TEST(OrderBooks, AMillionRandomStepsMatchTheSimpleVersion) {
  constexpr std::uint16_t kStocks = 3;
  constexpr std::size_t kTypicalOrders = 200;
  std::mt19937_64 random{20191230};
  const auto below = [&](std::uint64_t limit) { return random() % limit; };

  OrderBooks books;
  SimpleBooks simple;
  References resting;
  std::uint64_t next_reference = 1;

  for (int step = 0; step < 1'000'000; ++step) {
    std::uint16_t locate = 0;
    Side side = Side::kBuy;
    if (below(2 * kTypicalOrders) >= resting.size()) {
      const Order order{.reference = next_reference++,
                        .price = {static_cast<std::uint32_t>(100 + below(20))},
                        .shares = static_cast<std::uint32_t>(1 + below(500)),
                        .locate = static_cast<std::uint16_t>(below(kStocks)),
                        .side = below(2) == 0 ? Side::kBuy : Side::kSell};
      ASSERT_TRUE(books.add(order));
      simple.add(order);
      resting.push_back(order.reference);
      locate = order.locate;
      side = order.side;
    } else {
      const std::size_t chosen = below(resting.size());
      const std::uint64_t reference = resting[chosen];
      const OrderBooks::Slot slot = books.find(reference);
      ASSERT_NE(slot, OrderBooks::kNoSlot);
      const Order order = books.order(slot);
      ASSERT_EQ(order, simple.orders.at(reference));
      locate = order.locate;
      side = order.side;
      const auto shares = static_cast<std::uint32_t>(below(order.shares));
      if (shares > 0 && below(3) == 0) {
        books.reduce(slot, shares);
        simple.reduce(reference, shares);
      } else {
        books.remove(slot);
        simple.remove(reference);
        ASSERT_EQ(books.find(reference), OrderBooks::kNoSlot);
        resting[chosen] = resting.back();
        resting.pop_back();
      }
    }
    // The other sides were compared when they last changed, so a step that wrongly touches them is
    // found by the full comparison below.
    ASSERT_EQ(difference(books, simple, locate, side), "") << "step " << step;
    ASSERT_EQ(books.size(), resting.size());
    if (step % 1000 == 0) {
      for (std::uint16_t stock = 0; stock < kStocks; ++stock) {
        ASSERT_EQ(difference(books, simple, stock, Side::kBuy), "") << "step " << step;
        ASSERT_EQ(difference(books, simple, stock, Side::kSell), "") << "step " << step;
      }
    }
  }
  EXPECT_EQ(books.find_problem(), "");
}

TEST(OrderBooks, NoMemoryIsAllocatedOnceWarm) {
  OrderBooks books;
  const auto one_round = [&](std::uint64_t first_reference) {
    for (std::uint64_t i = 0; i < 10'000; ++i) {
      books.add({.reference = first_reference + i,
                 .price = {static_cast<std::uint32_t>(100 + i % 50)},
                 .shares = 10,
                 .locate = static_cast<std::uint16_t>(i % 7),
                 .side = i % 2 == 0 ? Side::kBuy : Side::kSell});
    }
    for (std::uint64_t i = 0; i < 10'000; ++i) {
      const OrderBooks::Slot slot = books.find(first_reference + i);
      books.reduce(slot, 3);
      books.remove(slot);
    }
  };
  one_round(1);
  const std::uint64_t before = allocation_count();
  ASSERT_GT(before, 0U);
  one_round(1'000'000);
  EXPECT_EQ(allocation_count(), before);
}

}  // namespace
