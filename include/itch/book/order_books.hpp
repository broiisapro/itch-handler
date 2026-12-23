#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include "itch/book/order_table.hpp"
#include "itch/price.hpp"

namespace itch::book {

enum class Side : std::uint8_t { kBuy = 0, kSell = 1 };

struct Order {
  std::uint64_t reference = 0;
  Price4 price{};
  std::uint32_t shares = 0;  // still open
  std::uint16_t locate = 0;
  Side side = Side::kBuy;
  friend constexpr bool operator==(const Order&, const Order&) = default;
};

// All orders of one stock and side at one price.
struct Level {
  Price4 price{};
  std::uint32_t orders = 0;
  std::uint64_t shares = 0;
  // The ends of the queue: slots in OrderBooks. The first one is the oldest order.
  std::uint32_t first = 0;
  std::uint32_t last = 0;
};

// Every resting order, and the price levels of every stock. It only stores: whether a message makes
// sense is decided by the caller.
//
// Orders live in slots that are used again, and one table finds the slot of an order number.
// Order numbers are unique for the whole day, so the stocks can share it. The orders at a price are
// linked in the order they arrived. The levels of a side are a sorted vector with the best price at
// the end, because nearly every change happens there.
//
// Memory is only allocated when there are more orders, or more levels on a side, than ever before.
class OrderBooks {
 public:
  using Slot = OrderTable::Slot;
  static constexpr Slot kNoSlot = OrderTable::kNoSlot;

  OrderBooks() : stocks_(std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1) {}

  // kNoSlot when the order isn't in a book. A slot stays valid until its order is removed.
  Slot find(std::uint64_t reference) const { return slots_.find(reference); }

  const Order& order(Slot slot) const { return nodes_[slot].order; }

  // Puts the order at the back of the queue at its price. The order needs at least one share.
  // Returns false and changes nothing when its number is already in a book.
  bool add(const Order& order) {
    assert(order.shares > 0);
    const Slot slot = free_ == kNoSlot ? static_cast<Slot>(nodes_.size()) : free_;
    if (!slots_.insert(order.reference, slot)) {
      return false;
    }
    if (slot == free_) {
      free_ = nodes_[slot].next;
    } else {
      nodes_.emplace_back();
    }

    std::vector<Level>& levels = side_levels(order);
    auto level = find_level(levels, order.side, order.price);
    if (level == levels.end() || level->price != order.price) {
      level = levels.insert(level, Level{.price = order.price, .first = slot, .last = kNoSlot});
    } else {
      nodes_[level->last].next = slot;
    }
    nodes_[slot] = {.order = order, .previous = level->last, .next = kNoSlot};
    level->last = slot;
    level->shares += order.shares;
    ++level->orders;
    return true;
  }

  // Takes shares off an order, which keeps its place in the queue. The order must have more than
  // that: use remove() to take off all of them.
  void reduce(Slot slot, std::uint32_t shares) {
    Order& order = nodes_[slot].order;
    assert(shares < order.shares);
    order.shares -= shares;
    level_of(order)->shares -= shares;
  }

  void remove(Slot slot) {
    const Node node = nodes_[slot];
    const auto level = level_of(node.order);
    (node.previous == kNoSlot ? level->first : nodes_[node.previous].next) = node.next;
    (node.next == kNoSlot ? level->last : nodes_[node.next].previous) = node.previous;
    level->shares -= node.order.shares;
    if (--level->orders == 0) {
      side_levels(node.order).erase(level);
    }
    slots_.erase(node.order.reference);
    nodes_[slot].next = free_;
    free_ = slot;
  }

  // Sorted by price, with the best one at the end. Valid until the next change.
  std::span<const Level> levels(std::uint16_t locate, Side side) const {
    return stocks_[locate].sides[static_cast<std::size_t>(side)];
  }

  // Calls visit(const Order&) for the orders of a level, oldest first.
  template <class Visitor>
  void for_each_order(const Level& level, Visitor&& visit) const {
    for (Slot slot = level.first; slot != kNoSlot; slot = nodes_[slot].next) {
      visit(nodes_[slot].order);
    }
  }

  // The number of orders in all books.
  std::size_t size() const { return slots_.size(); }

  // Walks every queue of every level of every stock and compares what it finds with the totals of
  // the levels, with the order of the prices and with the table. Returns the first difference in
  // words, or nothing when all is well. Slow: for tests and for the end of a stream.
  std::string find_problem() const;

 private:
  struct Node {
    Order order;
    Slot previous = kNoSlot;
    Slot next = kNoSlot;  // in the queue, or the next free slot
  };
  struct Stock {
    std::array<std::vector<Level>, 2> sides;
  };

  static bool is_worse(Side side, Price4 left, Price4 right) {
    return side == Side::kBuy ? left < right : left > right;
  }

  // The level with this price, or the place where it belongs. It is nearly always close to the best
  // price, at the end. So this steps back from there, twice as far each time, until it has passed
  // the price, and then searches the last step. A search that starts in the middle would read
  // memory that hasn't been used for a long time.
  static std::vector<Level>::iterator find_level(std::vector<Level>& levels, Side side,
                                                 Price4 price) {
    const auto worse = [side](const Level& level, Price4 wanted) {
      return is_worse(side, level.price, wanted);
    };
    std::ptrdiff_t end = std::ssize(levels);
    std::ptrdiff_t begin = end;
    for (std::ptrdiff_t step = 1; begin > 0; step *= 2) {
      begin = std::max<std::ptrdiff_t>(end - step, 0);
      if (worse(levels[static_cast<std::size_t>(begin)], price)) {
        break;
      }
      end = begin;
    }
    return std::lower_bound(levels.begin() + begin, levels.begin() + end, price, worse);
  }

  std::vector<Level>& side_levels(const Order& order) {
    return stocks_[order.locate].sides[static_cast<std::size_t>(order.side)];
  }

  // Of an order that is in a book, so the level exists.
  std::vector<Level>::iterator level_of(const Order& order) {
    return find_level(side_levels(order), order.side, order.price);
  }

  OrderTable slots_;
  std::vector<Node> nodes_;
  Slot free_ = kNoSlot;
  std::vector<Stock> stocks_;  // by stock locate
};

}  // namespace itch::book
