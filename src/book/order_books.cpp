#include "itch/book/order_books.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace itch::book {

std::string OrderBooks::find_problem() const {
  std::size_t walked = 0;
  for (std::size_t index = 0; index < stocks_.size(); ++index) {
    const auto locate = static_cast<std::uint16_t>(index);
    for (const Side side : {Side::kBuy, Side::kSell}) {
      const std::span<const Level> all = levels(locate, side);
      for (std::size_t i = 0; i < all.size(); ++i) {
        const Level& level = all[i];
        const auto problem = [&](const std::string& what) {
          return "stock locate " + std::to_string(locate) +
                 (side == Side::kBuy ? ", bid " : ", ask ") + to_string(level.price) + ": " + what;
        };
        if (i > 0 && !is_worse(side, all[i - 1].price, level.price)) {
          return problem("not better than the level before it");
        }

        std::uint64_t orders = 0;
        std::uint64_t shares = 0;
        Slot previous = kNoSlot;
        for (Slot slot = level.first; slot != kNoSlot; slot = nodes_[slot].next) {
          const Node& node = nodes_[slot];
          const std::string name = "order " + std::to_string(node.order.reference);
          if (node.previous != previous) {
            return problem(name + " isn't linked to the one before it");
          }
          if (node.order.locate != locate || node.order.side != side ||
              node.order.price != level.price) {
            return problem(name + " belongs to another level");
          }
          if (node.order.shares == 0) {
            return problem(name + " has no shares");
          }
          if (find(node.order.reference) != slot) {
            return problem(name + " isn't in the map");
          }
          shares += node.order.shares;
          ++orders;
          previous = slot;
        }
        if (level.last != previous) {
          return problem("the last order isn't the end of the queue");
        }
        if (orders == 0 || orders != level.orders) {
          return problem("counts " + std::to_string(level.orders) + " orders, but has " +
                         std::to_string(orders));
        }
        if (shares != level.shares) {
          return problem("counts " + std::to_string(level.shares) + " shares, but has " +
                         std::to_string(shares));
        }
        walked += orders;
      }
    }
  }
  if (walked != size()) {
    return "the books hold " + std::to_string(walked) + " orders, but the map has " +
           std::to_string(size());
  }
  return {};
}

}  // namespace itch::book
