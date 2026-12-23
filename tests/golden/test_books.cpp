// The expected books are typed by hand. This compares them with what a deliberately simple book
// finds in the same scenario, so that a slip of the pen shows. The simple book follows the
// design's rules in the most direct way: it looks at every order each time it needs the best price.

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "stream.hpp"

namespace {

using golden::Fields;

std::uint64_t number(const Fields& message, const char* name) {
  return std::stoull(message.at(name));
}

struct Order {
  std::uint64_t locate = 0;
  char side = 'B';
  std::uint64_t price = 0;
  std::uint64_t shares = 0;
};

struct Best {
  std::uint64_t price = 0;
  std::uint64_t size = 0;  // 0: nobody
  bool operator==(const Best&) const = default;
};

struct Quote {
  Best bid;
  Best ask;
  bool operator==(const Quote&) const = default;
};

struct SimpleBook {
  std::map<std::uint64_t, Order> orders;
  std::map<std::uint64_t, std::string> names;
  std::map<std::uint64_t, std::string> states;
  std::map<std::uint64_t, Quote> quotes;
  std::map<std::uint64_t, bool> crossed;            // the crossed books: whether that is explained
  std::map<std::uint64_t, std::uint64_t> printing;  // crossed books with a cross: the time of its Q
  std::string session;
  std::vector<std::string> tob;
  std::vector<std::string> trades;
  std::vector<std::string> violations;
  std::uint64_t seq = 0;

  std::string start_of_row(const Fields& m, std::uint64_t locate) {
    return m.at("timestamp") + "," + std::to_string(seq) + "," + std::to_string(locate) + "," +
           names[locate];
  }

  void violation(const Fields& m, std::uint64_t locate, std::uint64_t reference,
                 const std::string& kind, bool explained) {
    violations.push_back(start_of_row(m, locate) + "," + std::to_string(reference) + "," + kind +
                         "," + session + "," + states[locate] + "," +
                         (explained ? "true" : "false"));
  }

  Best best(std::uint64_t locate, char side) const {
    Best best;
    for (const auto& [reference, order] : orders) {
      if (order.locate != locate || order.side != side) {
        continue;
      }
      const bool better = side == 'B' ? order.price > best.price : order.price < best.price;
      if (best.size == 0 || better) {
        best = {order.price, order.shares};
      } else if (order.price == best.price) {
        best.size += order.shares;
      }
    }
    return best;
  }

  // Whether it is normal for this book to be crossed now (DESIGN: sessions, halts and crosses).
  bool is_explained(std::uint64_t locate) {
    return session != "Q" || states[locate] != "T" || printing.contains(locate);
  }

  // A crossed book is reported by the message that crosses it, and once more when that stops being
  // normal.
  void look_for_crossing(const Fields& m, std::uint64_t locate, std::uint64_t reference) {
    const Quote& quote = quotes[locate];
    if (quote.bid.size == 0 || quote.ask.size == 0 || quote.bid.price <= quote.ask.price) {
      crossed.erase(locate);
      printing.erase(locate);
      return;
    }
    const bool explained = is_explained(locate);
    const auto before = crossed.find(locate);
    if (before == crossed.end() || (before->second && !explained)) {
      violation(m, locate, reference, "crossed_book", explained);
    }
    crossed[locate] = explained;
  }

  // While a cross is being printed: whether this order message ends that. `added` is the order it
  // put in the book, if it put one.
  void look_for_end_of_printing(const Fields& m, std::uint64_t locate, std::uint64_t reference,
                                const Order* added) {
    const auto cross = printing.find(locate);
    if (cross == printing.end()) {
      return;
    }
    const bool late = number(m, "timestamp") > cross->second + 10'000'000;  // 10 ms
    const bool crosses =
        added != nullptr && (added->side == 'B' ? added->price > best(locate, 'S').price
                                                : added->price < best(locate, 'B').price);
    if (late || crosses) {
      printing.erase(cross);
      look_for_crossing(m, locate, reference);
    }
  }

  void changed(const Fields& m, std::uint64_t locate, std::uint64_t reference) {
    const Quote now{best(locate, 'B'), best(locate, 'S')};
    if (now == quotes[locate]) {
      return;
    }
    quotes[locate] = now;
    const auto side = [](const Best& one) {
      return (one.size == 0 ? "" : std::to_string(one.price)) + "," + std::to_string(one.size);
    };
    tob.push_back(start_of_row(m, locate) + "," + side(now.bid) + "," + side(now.ask));
    look_for_crossing(m, locate, reference);
  }

  void trade(const Fields& m, std::uint64_t locate, const std::string& match,
             const std::string& shares, const std::string& price, const std::string& side,
             bool printable, const std::string& cross_type) {
    trades.push_back(start_of_row(m, locate) + "," + m.at("type") + "," + match + "," + shares +
                     "," + price + "," + side + "," + (printable ? "true" : "false") + "," +
                     cross_type);
  }

  // The order a message names, or orders.end() after recording that there is none.
  std::map<std::uint64_t, Order>::iterator find(const Fields& m, const char* name) {
    const std::uint64_t reference = number(m, name);
    const auto found = orders.find(reference);
    if (found == orders.end()) {
      violation(m, number(m, "stock_locate"), reference, "unknown_order", false);
    } else if (found->second.locate != number(m, "stock_locate")) {
      violation(m, number(m, "stock_locate"), reference, "wrong_stock", false);
    }
    return found;
  }

  void take_off(const Fields& m, std::map<std::uint64_t, Order>::iterator order,
                std::uint64_t shares) {
    const std::uint64_t reference = order->first;
    const std::uint64_t locate = order->second.locate;
    if (shares > order->second.shares) {
      violation(m, number(m, "stock_locate"), reference, "too_many_shares", false);
    }
    if (shares >= order->second.shares) {
      orders.erase(order);
    } else {
      order->second.shares -= shares;
    }
    changed(m, locate, reference);
  }

  void message(const Fields& m) {
    ++seq;
    const std::string& type = m.at("type");
    const std::uint64_t locate = number(m, "stock_locate");
    if (type == "S") {
      session = m.at("event_code");
      if (session == "Q") {
        for (const auto& [stock, quote] : quotes) {
          look_for_crossing(m, stock, 0);
        }
      }
    } else if (type == "R") {
      names[locate] = m.at("stock");
    } else if (type == "H") {
      states[locate] = m.at("trading_state");
      look_for_crossing(m, locate, 0);
    } else if (type == "A" || type == "F") {
      const std::uint64_t reference = number(m, "order_reference_number");
      orders[reference] = {locate, m.at("buy_sell_indicator")[0], number(m, "price"),
                           number(m, "shares")};
      changed(m, locate, reference);
      look_for_end_of_printing(m, locate, reference, &orders[reference]);
    } else if (type == "E" || type == "C") {
      const auto order = find(m, "order_reference_number");
      if (order == orders.end()) {
        return;
      }
      const bool own_price = type == "E";
      trade(m, order->second.locate, m.at("match_number"), m.at("executed_shares"),
            own_price ? std::to_string(order->second.price) : m.at("execution_price"),
            std::string(1, order->second.side), own_price || m.at("printable") == "Y", "");
      const std::uint64_t reference = order->first;
      take_off(m, order, number(m, "executed_shares"));
      look_for_end_of_printing(m, locate, reference, nullptr);
    } else if (type == "X") {
      const auto order = find(m, "order_reference_number");
      if (order != orders.end()) {
        take_off(m, order, number(m, "cancelled_shares"));
      }
      look_for_end_of_printing(m, locate, number(m, "order_reference_number"), nullptr);
    } else if (type == "D") {
      const auto order = find(m, "order_reference_number");
      if (order != orders.end()) {
        take_off(m, order, order->second.shares);
      }
      look_for_end_of_printing(m, locate, number(m, "order_reference_number"), nullptr);
    } else if (type == "U") {
      const auto order = find(m, "original_order_reference_number");
      if (order == orders.end()) {
        return;
      }
      Order next = order->second;
      orders.erase(order);
      next.price = number(m, "price");
      next.shares = number(m, "shares");
      const std::uint64_t reference = number(m, "new_order_reference_number");
      orders[reference] = next;
      changed(m, next.locate, reference);
      look_for_end_of_printing(m, next.locate, reference, &orders[reference]);
    } else if (type == "P") {
      trade(m, locate, m.at("match_number"), m.at("shares"), m.at("price"),
            m.at("buy_sell_indicator"), true, "");
    } else if (type == "Q") {
      // A cross for a book whose crossing is explained starts, or starts again, the time in which
      // its fills are printed.
      if (crossed.contains(locate) && is_explained(locate)) {
        printing[locate] = number(m, "timestamp");
      } else {
        printing.erase(locate);
      }
      trade(m, locate, m.at("match_number"), m.at("shares"), m.at("cross_price"), "", true,
            m.at("cross_type"));
    } else if (type == "B") {
      trade(m, locate, m.at("match_number"), "0", "", "", false, "");
    }
  }
};

// The rows of an expected file, after checking its first line.
std::vector<std::string> rows(const std::string& file, const std::string& header) {
  std::ifstream in(golden::path(file));
  EXPECT_TRUE(in) << "no file " << file;
  std::string line;
  std::getline(in, line);
  EXPECT_EQ(line, header) << file;
  std::vector<std::string> out;
  while (std::getline(in, line)) {
    out.push_back(line);
  }
  return out;
}

// Every scenario that has a folder of expected books next to it.
std::vector<std::string> scenarios() {
  std::vector<std::string> names;
  for (const auto& entry : std::filesystem::directory_iterator(golden::path(""))) {
    if (entry.is_directory() && entry.path().extension() == ".expected") {
      names.push_back(entry.path().stem().string());
    }
  }
  std::sort(names.begin(), names.end());
  return names;
}

class ExpectedBooks : public testing::TestWithParam<std::string> {};

TEST_P(ExpectedBooks, MatchASimpleBook) {
  SimpleBook book;
  for (const golden::Bytes& bytes : golden::messages_of(GetParam() + ".yaml")) {
    book.message(golden::fields_of(bytes));
  }
  const std::string folder = GetParam() + ".expected/";
  EXPECT_EQ(rows(folder + "tob.csv", "ts,seq,locate,stock,bid_price,bid_size,ask_price,ask_size"),
            book.tob);
  EXPECT_EQ(rows(folder + "trades.csv",
                 "ts,seq,locate,stock,kind,match,shares,price,side,printable,cross_type"),
            book.trades);
  EXPECT_EQ(rows(folder + "violations.csv",
                 "ts,seq,locate,stock,order_ref,kind,session,trading_state,explained"),
            book.violations);
}

INSTANTIATE_TEST_SUITE_P(All, ExpectedBooks, testing::ValuesIn(scenarios()),
                         [](const auto& info) { return info.param; });

TEST(ExpectedBooksList, HasEveryScenarioAskedFor) {
  const std::vector<std::string> names = scenarios();
  EXPECT_GE(names.size(), 12U);
  EXPECT_TRUE(std::binary_search(names.begin(), names.end(), "replace_and_execute"));
  // A scenario without its folder would never be checked. every_message is about fields.
  for (const auto& entry : std::filesystem::directory_iterator(golden::path(""))) {
    const std::string name = entry.path().stem().string();
    if (entry.path().extension() == ".yaml" && name != "every_message" &&
        name != "every_message.fields") {
      EXPECT_TRUE(std::binary_search(names.begin(), names.end(), name)) << name;
    }
  }
}

}  // namespace
