#include "itchgen/day.hpp"

#include <algorithm>
#include <cstddef>
#include <random>
#include <string>
#include <vector>

#include "alpha.hpp"
#include "itch/messages.hpp"

namespace itchgen {
namespace {

constexpr itch::TimestampNs kSecond = 1'000'000'000;
constexpr itch::TimestampNs kMillisecond = 1'000'000;
constexpr itch::TimestampNs kMinute = 60 * kSecond;
constexpr itch::TimestampNs kHour = 60 * kMinute;

constexpr std::uint16_t kStocks = 50;
constexpr std::uint16_t kBusy = 40;    // stock locates 1 to this one. The rest are quiet
constexpr std::uint16_t kResting = 5;  // quiet stocks with an order on each side all day
constexpr std::uint16_t kHalted = 7;
constexpr std::size_t kMostOfOneStock = 200;  // resting orders
constexpr std::uint32_t kTick = 100;          // one cent

struct Order {
  std::uint64_t reference;
  char side;
  std::uint32_t shares;
  std::uint32_t price;
};

struct Stock {
  // Buyers stay below this price and sellers above it, so a book only crosses when the script
  // says so.
  std::uint32_t middle = 0;
  std::vector<Order> orders;           // in the order they arrived
  std::vector<std::uint64_t> matches;  // of its executions, to break one of
};

class TradingDay {
 public:
  TradingDay(std::uint64_t seed, StreamWriter& out) : out_(out), random_(seed) {
    stocks_.resize(kStocks + 1);
    for (std::uint16_t locate = 1; locate <= kStocks; ++locate) {
      stocks_[locate].middle = static_cast<std::uint32_t>(20 + below(480)) * 10'000;
    }
  }

  DayCounts write() {
    start_of_day();
    before_the_open();
    opening();
    continuous_trading();
    closing();
    for (const Stock& stock : stocks_) {
      counts_.orders_resting += stock.orders.size();
    }
    return counts_;
  }

 private:
  // A number from 0 to n - 1. The standard distributions differ between libraries, so this
  // doesn't use them.
  std::uint64_t below(std::uint64_t n) { return random_() % n; }

  static itch::Alpha<8> name(std::uint16_t locate) {
    std::string digits = std::to_string(locate);
    digits.insert(0, 2 - digits.size(), '0');
    return alpha<8>("DAY" + digits);
  }

  template <class Message>
  Message about(std::uint16_t locate) {
    Message message;
    message.stock_locate = locate;
    message.timestamp = time_;
    return message;
  }

  // The same for the messages that also name their stock.
  template <class Message>
  Message naming(std::uint16_t locate) {
    auto message = about<Message>(locate);
    message.stock = name(locate);
    return message;
  }

  template <class Message>
  void send(const Message& message) {
    const Bytes bytes = encode(message);
    out_.write_message(bytes);
    ++counts_.messages;
    ++counts_.by_type[static_cast<unsigned char>(Message::kType)];
  }

  // ---- The messages that change a book ----

  void add(std::uint16_t locate, char side, std::uint32_t shares, std::uint32_t price,
           bool with_mpid = false) {
    const std::uint64_t reference = ++references_;
    const auto fill = [&](auto message) {
      message.order_reference_number = reference;
      message.buy_sell_indicator = side;
      message.shares = shares;
      message.price = {price};
      return message;
    };
    if (with_mpid) {
      auto message = fill(naming<itch::AddOrderWithMpid>(locate));
      message.attribution = alpha<4>("NSDQ");
      send(message);
    } else {
      send(fill(naming<itch::AddOrder>(locate)));
    }
    stocks_[locate].orders.push_back({reference, side, shares, price});
    ++counts_.orders_added;
  }

  // Takes shares off an order, and the order out of its book when none are left.
  void take_off(std::uint16_t locate, std::size_t at, std::uint32_t shares) {
    std::vector<Order>& orders = stocks_[locate].orders;
    orders[at].shares -= shares;
    if (orders[at].shares == 0) {
      orders.erase(orders.begin() + static_cast<std::ptrdiff_t>(at));
      ++counts_.orders_removed;
    }
  }

  void remove(std::uint16_t locate, std::size_t at) {
    auto message = about<itch::OrderDelete>(locate);
    message.order_reference_number = stocks_[locate].orders[at].reference;
    send(message);
    take_off(locate, at, stocks_[locate].orders[at].shares);
  }

  void execute(std::uint16_t locate, std::size_t at, std::uint32_t shares) {
    auto message = about<itch::OrderExecuted>(locate);
    message.order_reference_number = stocks_[locate].orders[at].reference;
    message.executed_shares = shares;
    message.match_number = ++matches_;
    stocks_[locate].matches.push_back(message.match_number);
    send(message);
    take_off(locate, at, shares);
  }

  void execute_at(std::uint16_t locate, std::size_t at, std::uint32_t shares, std::uint32_t price,
                  char printable) {
    auto message = about<itch::OrderExecutedWithPrice>(locate);
    message.order_reference_number = stocks_[locate].orders[at].reference;
    message.executed_shares = shares;
    message.match_number = ++matches_;
    message.printable = printable;
    message.execution_price = {price};
    send(message);
    take_off(locate, at, shares);
  }

  // The order that trades first on one side: the best price, and there the one that came first.
  // The number of orders when that side is empty.
  std::size_t first_in_line(std::uint16_t locate, char side) const {
    const std::vector<Order>& orders = stocks_[locate].orders;
    std::size_t best = orders.size();
    for (std::size_t i = 0; i < orders.size(); ++i) {
      if (orders[i].side != side) {
        continue;
      }
      if (best == orders.size() || (side == 'B' ? orders[i].price > orders[best].price
                                                : orders[i].price < orders[best].price)) {
        best = i;
      }
    }
    return best;
  }

  std::uint32_t price_for(std::uint16_t locate, char side) {
    const auto away = static_cast<std::uint32_t>(1 + below(50)) * kTick;
    return side == 'B' ? stocks_[locate].middle - away : stocks_[locate].middle + away;
  }

  std::uint32_t lots() { return static_cast<std::uint32_t>(1 + below(10)) * 100; }
  char any_side() { return below(2) == 0 ? 'B' : 'S'; }

  // The two numbers are drawn one after the other: the order in which a compiler evaluates the
  // arguments of a call differs, and the day mustn't.
  void add_order(std::uint16_t locate, char side, bool with_mpid = false) {
    const std::uint32_t shares = lots();
    const std::uint32_t price = price_for(locate, side);
    add(locate, side, shares, price, with_mpid);
  }

  void add_any(std::uint16_t locate, bool with_mpid = false) {
    add_order(locate, any_side(), with_mpid);
  }

  // ---- Random activity ----

  // A busy stock that is trading.
  std::uint16_t any_stock() {
    if (!halted_) {
      return static_cast<std::uint16_t>(1 + below(kBusy));
    }
    const auto locate = static_cast<std::uint16_t>(1 + below(kBusy - 1));
    return locate >= kHalted ? static_cast<std::uint16_t>(locate + 1) : locate;
  }

  // One message about a busy stock. Before the open nothing executes.
  void something_happens(bool market_open) {
    const std::uint16_t locate = any_stock();
    const std::size_t resting = stocks_[locate].orders.size();
    std::uint64_t pick = below(1000);
    if (resting == 0 || (pick < 440 && resting < kMostOfOneStock)) {
      add_any(locate, resting != 0 && pick >= 420);
      return;
    }
    const std::size_t at = below(resting);
    const Order order = stocks_[locate].orders[at];
    // What would execute or trade adds an order before the open, so the books fill up for it.
    if (!market_open && (pick < 530 || pick >= 975)) {
      add_any(locate);
      return;
    }
    if (pick < 530) {
      const std::size_t first = first_in_line(locate, order.side);
      const Order next = stocks_[locate].orders[first];
      const std::uint32_t shares =
          below(2) == 0 ? next.shares : static_cast<std::uint32_t>(1 + below(next.shares));
      if (pick < 520) {
        execute(locate, first, shares);
      } else {
        // A price one cent better for whoever came to take the order.
        const std::uint32_t price = next.side == 'B' ? next.price + kTick : next.price - kTick;
        execute_at(locate, first, shares, price, below(4) == 0 ? 'N' : 'Y');
      }
    } else if (pick < 580 && order.shares > 1) {
      auto message = about<itch::OrderCancel>(locate);
      message.order_reference_number = order.reference;
      message.cancelled_shares = static_cast<std::uint32_t>(1 + below(order.shares - 1));
      send(message);
      take_off(locate, at, message.cancelled_shares);
    } else if (pick < 920) {
      remove(locate, at);
    } else if (pick < 975) {
      replace(locate, at);
    } else if (pick < 988) {
      hidden_trade(locate);
    } else if (pick < 989 && !stocks_[locate].matches.empty()) {
      broken_trade(locate);
    } else {
      something_rare(locate, below(6));
    }
  }

  void replace(std::uint16_t locate, std::size_t at) {
    std::vector<Order>& orders = stocks_[locate].orders;
    const Order old = orders[at];
    auto message = about<itch::OrderReplace>(locate);
    message.original_order_reference_number = old.reference;
    message.new_order_reference_number = ++references_;
    message.shares = lots();
    message.price = {price_for(locate, old.side)};
    send(message);
    // The new order joins the back of the queue.
    orders.erase(orders.begin() + static_cast<std::ptrdiff_t>(at));
    orders.push_back(
        {message.new_order_reference_number, old.side, message.shares, message.price.raw});
    ++counts_.orders_removed;
    ++counts_.orders_added;
  }

  void hidden_trade(std::uint16_t locate) {
    auto message = naming<itch::Trade>(locate);
    message.buy_sell_indicator = 'B';
    message.shares = lots();
    message.price = {stocks_[locate].middle};
    message.match_number = ++matches_;
    send(message);
  }

  void broken_trade(std::uint16_t locate) {
    std::vector<std::uint64_t>& matches = stocks_[locate].matches;
    const std::size_t at = below(matches.size());
    auto message = about<itch::BrokenTrade>(locate);
    message.match_number = matches[at];
    matches.erase(matches.begin() + static_cast<std::ptrdiff_t>(at));  // only once
    send(message);
  }

  void imbalance(std::uint16_t locate, char cross_type) {
    const std::uint32_t price = stocks_[locate].middle;
    auto message = naming<itch::NetOrderImbalance>(locate);
    message.paired_shares = lots();
    message.imbalance_shares = lots();
    message.imbalance_direction = 'B';
    message.far_price = {price};
    message.near_price = {price};
    message.current_reference_price = {price};
    message.cross_type = cross_type;
    message.price_variation_indicator = 'L';
    send(message);
  }

  void no_short_sale_restriction(std::uint16_t locate) {
    auto message = naming<itch::RegShoRestriction>(locate);
    message.reg_sho_action = '0';
    send(message);
  }

  // Messages that never touch a book.
  void something_rare(std::uint16_t locate, std::uint64_t which) {
    const std::uint32_t price = stocks_[locate].middle;
    const std::uint32_t dollar = 10'000;
    switch (which) {
      case 0: {
        auto message = naming<itch::RetailPriceImprovement>(locate);
        message.interest_flag = 'A';
        send(message);
        break;
      }
      case 1:
        no_short_sale_restriction(locate);
        break;
      case 2:
        market_maker(locate);
        break;
      case 3: {
        auto message = naming<itch::LuldAuctionCollar>(locate);
        message.auction_collar_reference_price = {price};
        message.upper_auction_collar_price = {price + dollar};
        message.lower_auction_collar_price = {price - dollar};
        send(message);
        break;
      }
      case 4: {
        auto message = naming<itch::OperationalHalt>(locate);
        message.market_code = 'Q';
        message.operational_halt_action = 'T';
        send(message);
        break;
      }
      default: {
        auto message = naming<itch::DirectListingPriceDiscovery>(locate);
        message.open_eligibility_status = 'N';
        message.minimum_allowable_price = {price - dollar};
        message.maximum_allowable_price = {price + dollar};
        message.near_execution_price = {price};
        message.near_execution_time = time_;
        message.lower_price_range_collar = {price - dollar};
        message.upper_price_range_collar = {price + dollar};
        send(message);
        break;
      }
    }
  }

  void market_maker(std::uint16_t locate) {
    auto message = naming<itch::MarketParticipantPosition>(locate);
    message.mpid = alpha<4>("NSDQ");
    message.primary_market_maker = 'N';
    message.market_maker_mode = 'N';
    message.market_participant_state = 'A';
    send(message);
  }

  // Random activity until `until`, with `gap` between messages on average.
  void trade_until(itch::TimestampNs until, itch::TimestampNs gap, bool market_open) {
    for (;;) {
      const itch::TimestampNs next = time_ + 1 + below(2 * gap);
      if (next >= until) {
        break;
      }
      time_ = next;
      something_happens(market_open);
    }
    time_ = until;
  }

  // ---- The parts of the day ----

  void system_event(char code) {
    auto message = about<itch::SystemEvent>(0);
    message.event_code = code;
    send(message);
  }

  void trading_state(std::uint16_t locate, char state, const char* reason) {
    auto message = naming<itch::StockTradingAction>(locate);
    message.trading_state = state;
    message.reason = alpha<4>(reason);
    send(message);
  }

  void cross(std::uint16_t locate, char type, std::uint64_t shares, std::uint32_t price) {
    auto message = naming<itch::CrossTrade>(locate);
    message.shares = shares;
    message.cross_price = {price};
    message.match_number = ++matches_;
    message.cross_type = type;
    send(message);
  }

  void start_of_day() {
    time_ = 3 * kHour;
    system_event('O');
    for (std::uint16_t locate = 1; locate <= kStocks; ++locate) {
      time_ += kMillisecond;
      auto message = naming<itch::StockDirectory>(locate);
      message.market_category = 'Q';
      message.financial_status_indicator = 'N';
      message.round_lot_size = 100;
      message.round_lots_only = 'N';
      message.issue_classification = 'C';
      message.issue_sub_type = alpha<2>("Z");
      message.authenticity = 'T';  // a test stock, not a real one
      message.short_sale_threshold_indicator = 'N';
      message.ipo_flag = 'N';
      message.luld_reference_price_tier = '1';
      message.etp_flag = 'N';
      message.inverse_indicator = 'N';
      send(message);
      ++counts_.stocks;
      trading_state(locate, 'T', "");
      no_short_sale_restriction(locate);
      if (locate <= kBusy) {
        market_maker(locate);
      }
    }
    auto levels = about<itch::MwcbDeclineLevel>(0);
    levels.level_1 = {500'000'000'000};  // 5000.00000000
    levels.level_2 = {450'000'000'000};
    levels.level_3 = {400'000'000'000};
    send(levels);
  }

  void before_the_open() {
    time_ = 4 * kHour;
    system_event('S');
    for (std::uint16_t locate = 1; locate <= kBusy; ++locate) {
      time_ += kMillisecond;
      add_order(locate, 'B');
      add_order(locate, 'S');
    }
    trade_until(8 * kHour, 5 * kSecond, false);
    for (std::uint16_t locate = kBusy + 1; locate <= kBusy + kResting; ++locate) {
      add(locate, 'B', 100, stocks_[locate].middle - 10 * kTick);
      add(locate, 'S', 100, stocks_[locate].middle + 10 * kTick);
    }
    trade_until(9 * kHour + 28 * kMinute, 5 * kSecond, false);
    for (std::uint16_t locate = 1; locate <= kBusy; ++locate) {
      imbalance(locate, 'O');
    }
  }

  // The opening or closing auction of every stock. In a busy one it fills the first orders in line
  // on one side, at their price, and some that were never on the screen. The fills come before the
  // Q and aren't printable, because the Q counts them.
  void auction(char type, char side) {
    const itch::TimestampNs start = time_;
    for (std::uint16_t locate = 1; locate <= kStocks; ++locate) {
      time_ = start + locate * kMillisecond;
      if (locate > kBusy) {
        cross(locate, type, 0, 0);
        continue;
      }
      if (first_in_line(locate, side) == stocks_[locate].orders.size()) {
        add_order(locate, side);
      }
      const std::uint32_t price = stocks_[locate].orders[first_in_line(locate, side)].price;
      std::uint64_t filled = 0;
      for (int fills = 0; fills < 2; ++fills) {
        const std::size_t at = first_in_line(locate, side);
        if (at == stocks_[locate].orders.size() || stocks_[locate].orders[at].price != price) {
          break;
        }
        const std::uint32_t shares = stocks_[locate].orders[at].shares;
        execute_at(locate, at, shares, price, 'N');
        filled += shares;
      }
      cross(locate, type, filled + lots(), price);
    }
  }

  void opening() {
    time_ = 9 * kHour + 30 * kMinute;
    system_event('Q');
    auction('O', 'B');
  }

  void continuous_trading() {
    constexpr itch::TimestampNs kGap = 290 * kMillisecond;  // about 80,000 messages
    time_ = 9 * kHour + 30 * kMinute + kSecond;

    trade_until(11 * kHour, kGap, true);
    halt();
    trade_until(11 * kHour + 2 * kMinute, kGap, true);
    orders_that_cross();
    trade_until(11 * kHour + 5 * kMinute, kGap, true);
    trading_state(kHalted, 'Q', "T1");
    imbalance(kHalted, 'H');
    trade_until(11 * kHour + 10 * kMinute, kGap, true);
    reopening();

    trade_until(12 * kHour, kGap, true);
    once_a_day();
    trade_until(15 * kHour + 50 * kMinute, kGap, true);
    for (std::uint16_t locate = 1; locate <= kBusy; ++locate) {
      imbalance(locate, 'C');
    }
    trade_until(16 * kHour - kSecond, kGap, true);
  }

  void halt() {
    halted_ = true;
    trading_state(kHalted, 'H', "T1");
  }

  // Orders still arrive in a halted stock, and nothing matches them, so its book crosses.
  void orders_that_cross() {
    const std::uint32_t ask = stocks_[kHalted].middle + kTick;
    add(kHalted, 'S', 1000, ask);
    add(kHalted, 'B', 100, ask + kTick);
    ++counts_.explained_crossed_books;  // once: the second order finds it crossed already
    add(kHalted, 'B', 200, ask + kTick);
  }

  // The halt ends with a cross at the best ask. Its fills come after the Q, all in the same
  // nanosecond: first the two buyers, which uncross the book, then the sellers.
  void reopening() {
    const std::uint32_t price = stocks_[kHalted].middle + kTick;
    cross(kHalted, 'H', 300, price);
    trading_state(kHalted, 'T', "T3");
    for (int buyer = 0; buyer < 2; ++buyer) {
      const std::size_t at = first_in_line(kHalted, 'B');
      execute_at(kHalted, at, stocks_[kHalted].orders[at].shares, price, 'N');
    }
    std::uint32_t left = 300;
    while (left != 0) {
      const std::size_t at = first_in_line(kHalted, 'S');
      const std::uint32_t shares = std::min(left, stocks_[kHalted].orders[at].shares);
      execute_at(kHalted, at, shares, price, 'N');
      left -= shares;
    }
    halted_ = false;
  }

  // The rarest messages, so that every type is in every day.
  void once_a_day() {
    for (std::uint64_t which = 0; which < 6; ++which) {
      something_rare(1, which);
    }
    hidden_trade(2);
    if (!stocks_[3].matches.empty()) {
      broken_trade(3);
    }
    auto quoting = about<itch::QuotingPeriodUpdate>(0);  // this one has no stock locate
    quoting.stock = name(4);
    quoting.ipo_quotation_release_time = 43'200;  // 12:00:00
    quoting.ipo_quotation_release_qualifier = 'A';
    quoting.ipo_price = {stocks_[4].middle};
    send(quoting);
    auto breached = about<itch::MwcbStatus>(0);
    breached.breached_level = '1';
    send(breached);
  }

  void closing() {
    time_ = 16 * kHour;
    system_event('M');
    auction('C', 'S');
    time_ = 16 * kHour + 5 * kMinute;
    for (std::uint16_t locate = 1; locate <= kBusy; ++locate) {
      while (!stocks_[locate].orders.empty()) {
        time_ += kMillisecond;
        remove(locate, stocks_[locate].orders.size() - 1);
      }
    }
    time_ = 20 * kHour;
    system_event('E');
    time_ += 5 * kMinute;
    system_event('C');
  }

  StreamWriter& out_;
  std::mt19937_64 random_;     // the standard fixes its output, so every machine gets the same
  std::vector<Stock> stocks_;  // by stock locate
  DayCounts counts_;
  itch::TimestampNs time_ = 0;
  std::uint64_t references_ = 0;
  std::uint64_t matches_ = 0;
  bool halted_ = false;
};

}  // namespace

DayCounts write_day(std::uint64_t seed, StreamWriter& out) { return TradingDay(seed, out).write(); }

}  // namespace itchgen
