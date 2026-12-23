#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <unordered_map>
#include <vector>

#include "allocations.hpp"
#include "itch/book/order_table.hpp"

namespace {

using itch::book::OrderTable;

TEST(OrderTable, FindsWhatWasInserted) {
  OrderTable table;
  EXPECT_EQ(table.find(7), OrderTable::kNoSlot);
  EXPECT_TRUE(table.insert(7, 70));
  EXPECT_EQ(table.find(7), 70U);
  EXPECT_EQ(table.size(), 1U);
}

TEST(OrderTable, SecondInsertOfANumberChangesNothing) {
  OrderTable table;
  EXPECT_TRUE(table.insert(7, 70));
  EXPECT_FALSE(table.insert(7, 71));
  EXPECT_EQ(table.find(7), 70U);
  EXPECT_EQ(table.size(), 1U);
}

TEST(OrderTable, EraseOfAMissingNumberChangesNothing) {
  OrderTable table;
  table.insert(7, 70);
  table.erase(8);
  EXPECT_EQ(table.size(), 1U);
  table.erase(7);
  table.erase(7);
  EXPECT_EQ(table.size(), 0U);
  EXPECT_EQ(table.find(7), OrderTable::kNoSlot);
}

TEST(OrderTable, AnyNumberIsAnOrderNumber) {
  OrderTable table;
  const std::uint64_t largest = std::numeric_limits<std::uint64_t>::max();
  EXPECT_EQ(table.find(0), OrderTable::kNoSlot) << "0 isn't there from the start";
  EXPECT_TRUE(table.insert(0, 1));
  EXPECT_TRUE(table.insert(largest, 0));
  EXPECT_EQ(table.find(0), 1U);
  EXPECT_EQ(table.find(largest), 0U);
  table.erase(0);
  EXPECT_EQ(table.find(0), OrderTable::kNoSlot);
  EXPECT_EQ(table.find(largest), 0U);
}

// Compares with std::unordered_map after every step, for tables that stay small and nearly full, so
// that entries often share a place, and for one that has to grow many times.
TEST(OrderTable, RandomStepsMatchAStandardMap) {
  for (const std::size_t typical_size : {400U, 511U, 20'000U}) {
    std::mt19937_64 random{typical_size};
    OrderTable table;
    std::unordered_map<std::uint64_t, OrderTable::Slot> expected;
    std::vector<std::uint64_t> present;
    std::uint64_t next = 0;
    for (std::uint32_t step = 0; step < 300'000; ++step) {
      const bool insert = present.size() < typical_size &&
                          (present.empty() || random() % (2 * typical_size) >= present.size());
      if (insert) {
        next += 1 + random() % 8;  // like real order numbers: rising, with gaps
        ASSERT_TRUE(table.insert(next, step));
        expected[next] = step;
        present.push_back(next);
      } else {
        const std::size_t chosen = random() % present.size();
        const std::uint64_t reference = present[chosen];
        table.erase(reference);
        expected.erase(reference);
        present[chosen] = present.back();
        present.pop_back();
        ASSERT_EQ(table.find(reference), OrderTable::kNoSlot);
      }
      ASSERT_EQ(table.size(), expected.size());
      if (!present.empty()) {
        const std::uint64_t reference = present[random() % present.size()];
        ASSERT_EQ(table.find(reference), expected.at(reference)) << "step " << step;
      }
      if (step % 5'000 == 0) {
        for (const auto& [reference, slot] : expected) {
          ASSERT_EQ(table.find(reference), slot) << "step " << step;
        }
      }
    }
  }
}

TEST(OrderTable, NoMemoryIsAllocatedOnceWarm) {
  OrderTable table;
  const auto one_round = [&](std::uint64_t first) {
    for (std::uint64_t i = 0; i < 10'000; ++i) {
      table.insert(first + i, 1);
    }
    for (std::uint64_t i = 0; i < 10'000; ++i) {
      table.erase(first + i);
    }
  };
  one_round(1);
  const std::uint64_t before = allocation_count();
  one_round(1'000'000);
  EXPECT_EQ(allocation_count(), before);
}

}  // namespace
