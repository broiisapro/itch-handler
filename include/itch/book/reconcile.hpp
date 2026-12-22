#pragma once

#include <string>

#include "itch/book/counts.hpp"
#include "itch/book/order_books.hpp"

namespace itch::book {

// Checks at the end of a stream that nothing got lost: the orders that were added, minus those that
// were removed, must be the ones that rest in the books. The first two were counted message by
// message. The last is counted again here by walking every book, which also checks all its totals.
//
// Returns the first difference in words, or nothing when everything adds up.
std::string find_problem(const BookCounts& counts, const OrderBooks& books);

}  // namespace itch::book
