#include "itch/book/reconcile.hpp"

#include <cstdint>
#include <string>

namespace itch::book {

std::string find_problem(const BookCounts& counts, const OrderBooks& books) {
  // After this, size() is the number of orders found by walking the books.
  if (std::string problem = books.find_problem(); !problem.empty()) {
    return problem;
  }
  const std::string added = std::to_string(counts.orders_added);
  const std::string removed = std::to_string(counts.orders_removed);
  if (counts.orders_removed > counts.orders_added) {
    return removed + " orders removed, but only " + added + " added";
  }
  const std::uint64_t left = counts.orders_added - counts.orders_removed;
  if (left != books.size()) {
    return added + " orders added minus " + removed + " removed leaves " + std::to_string(left) +
           ", but " + std::to_string(books.size()) + " rest in the books";
  }
  return {};
}

}  // namespace itch::book
