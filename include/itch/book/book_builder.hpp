#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "itch/book/counts.hpp"
#include "itch/book/order_books.hpp"
#include "itch/book/reconcile.hpp"
#include "itch/book/sink.hpp"
#include "itch/handler.hpp"
#include "itch/records.hpp"

namespace itch::book {

// Rebuilds the order book of every stock from the messages of one day, and tells a Sink about each
// trade, each change of the best bid or ask, and everything that is wrong.
//
//   OutputFiles files;                      // any Sink
//   itch::book::BookBuilder books{files};   // a Handler, to be given to the decoder
//
// The books only hold displayed orders. A, F, E, C, X, D and U change them. P, Q and B are passed
// on as trades and leave the books alone.
//
// Messages that make no sense never stop it. Each is reported as a violation, and then:
//   unknown order     nothing else happens. An E or C isn't reported as a trade either, because
//                     its side and price come from the order. A U doesn't add its new order.
//   too many shares   the order is removed. The trade is reported as the message says.
//   wrong stock       the order number decides, so the order changes in the book it is in.
//   duplicate order   the order that was there first stays, and the new one is left out. A U that
//                     gives its order the number it already had is reported, but does replace it.
//   crossed book      the book stays as it is. It is reported once, by the message that crossed it,
//                     and once more if it is still crossed when that stops being normal.
//
// A crossed book is explained outside continuous trading, and while its stock isn't trading. A
// stock without a trading action message counts as halted, as the specification says. It is
// also explained while a cross is being printed. The feed sends one Q for a cross and a C with
// printable N for each order it filled, some of them after the Q and with other messages in
// between. So when a Q comes for a book whose crossing is explained, it stays explained until it is
// uncrossed, except
//   after a new order that itself crosses the book, or
//   after any order message for that stock that is more than kCrossPrinting later than the Q.
// Nothing explains the other kinds.
template <Sink S>
class BookBuilder : public NullHandler {
 public:
  // How long after its Q a cross may still be printed. The specification sets no limit, so this is
  // a choice: several times what real files take in market hours, and short enough to notice soon
  // when a message is lost.
  static constexpr TimestampNs kCrossPrinting = 10'000'000;

  // The sink must live longer than this object.
  explicit BookBuilder(S& sink) : sink_(sink), stocks_(kStocks) {}

  using NullHandler::on;

  void on(const SystemEvent& message, const MessageContext& context) {
    if (message.event_code == '\0' ||
        ViolationCounts::kSessions.find(message.event_code) == std::string_view::npos) {
      return;
    }
    session_ = message.event_code;
    if (session_ == ViolationCounts::kContinuousSession) {
      // Books that were crossed before the open have no excuse from here on.
      for (std::size_t locate = 0; locate < stocks_.size(); ++locate) {
        check_prices(static_cast<std::uint16_t>(locate), message.timestamp, context, 0);
      }
    }
  }

  void on(const StockTradingAction& message, const MessageContext& context) {
    stocks_[message.stock_locate].trading_state = message.trading_state;
    check_prices(message.stock_locate, message.timestamp, context, 0);
  }

  void on(const AddOrder& message, const MessageContext& context) {
    const bool added = add(message, context);
    check_cross(message.stock_locate, message.timestamp, context, message.order_reference_number,
                added);
  }
  void on(const AddOrderWithMpid& message, const MessageContext& context) {
    const bool added = add(message, context);
    check_cross(message.stock_locate, message.timestamp, context, message.order_reference_number,
                added);
  }

  void on(const OrderExecuted& message, const MessageContext& context) {
    const OrderBooks::Slot slot = find(message, message.order_reference_number, context);
    if (slot != OrderBooks::kNoSlot) {
      const Order order = books_.order(slot);
      report_execution(message, context, order, order.price, true);
      take_off(message, context, slot, message.executed_shares);
    }
    check_cross(message.stock_locate, message.timestamp, context, message.order_reference_number);
  }

  void on(const OrderExecutedWithPrice& message, const MessageContext& context) {
    const OrderBooks::Slot slot = find(message, message.order_reference_number, context);
    if (slot != OrderBooks::kNoSlot) {
      report_execution(message, context, books_.order(slot), message.execution_price,
                       message.printable == 'Y');
      take_off(message, context, slot, message.executed_shares);
    }
    check_cross(message.stock_locate, message.timestamp, context, message.order_reference_number);
  }

  void on(const OrderCancel& message, const MessageContext& context) {
    const OrderBooks::Slot slot = find(message, message.order_reference_number, context);
    if (slot != OrderBooks::kNoSlot) {
      take_off(message, context, slot, message.cancelled_shares);
    }
    check_cross(message.stock_locate, message.timestamp, context, message.order_reference_number);
  }

  void on(const OrderDelete& message, const MessageContext& context) {
    const OrderBooks::Slot slot = find(message, message.order_reference_number, context);
    if (slot != OrderBooks::kNoSlot) {
      const std::uint16_t locate = books_.order(slot).locate;
      remove(slot);
      book_changed(locate, message.timestamp, context, message.order_reference_number);
    }
    check_cross(message.stock_locate, message.timestamp, context, message.order_reference_number);
  }

  void on(const OrderReplace& message, const MessageContext& context) {
    const OrderBooks::Slot slot = find(message, message.original_order_reference_number, context);
    if (slot == OrderBooks::kNoSlot) {
      check_cross(message.stock_locate, message.timestamp, context,
                  message.new_order_reference_number);
      return;
    }
    Order order = books_.order(slot);
    // Looked up while the original is still there, so using its number again is noticed too.
    if (books_.find(message.new_order_reference_number) != OrderBooks::kNoSlot) {
      report(ViolationKind::kDuplicateOrder, message.stock_locate, message.timestamp, context,
             message.new_order_reference_number);
    }
    remove(slot);
    order.reference = message.new_order_reference_number;
    order.price = message.price;
    order.shares = message.shares;
    const bool added = order.shares != 0 && books_.add(order);
    if (added) {
      ++counts_.orders_added;
    } else if (order.shares == 0) {
      ++counts_.orders_refused;
    }
    book_changed(order.locate, message.timestamp, context, order.reference);
    check_cross(order.locate, message.timestamp, context, order.reference, added);
  }

  void on(const Trade& message, const MessageContext& context) {
    report_trade({.ts = message.timestamp,
                  .seq = context.sequence,
                  .match = message.match_number,
                  .shares = message.shares,
                  .price = message.price.raw,
                  .locate = message.stock_locate,
                  .kind = Trade::kType,
                  .side = message.buy_sell_indicator,
                  .printable = 1});
  }

  void on(const CrossTrade& message, const MessageContext& context) {
    Stock& stock = stocks_[message.stock_locate];
    stock.cross_printing = stock.prices == Prices::kCrossed && is_explained(stock);
    stock.cross_time = message.timestamp;
    report_trade({.ts = message.timestamp,
                  .seq = context.sequence,
                  .match = message.match_number,
                  .shares = message.shares,
                  .price = message.cross_price.raw,
                  .locate = message.stock_locate,
                  .kind = CrossTrade::kType,
                  .printable = 1,
                  .cross_type = message.cross_type});
  }

  void on(const BrokenTrade& message, const MessageContext& context) {
    report_trade({.ts = message.timestamp,
                  .seq = context.sequence,
                  .match = message.match_number,
                  .locate = message.stock_locate,
                  .kind = BrokenTrade::kType});
  }

  BookCounts counts() const {
    BookCounts counts = counts_;
    counts.orders_resting = books_.size();
    return counts;
  }

  // Shares of a stock that traded and count towards its volume. Trades that are broken later aren't
  // taken off.
  std::uint64_t volume(std::uint16_t locate) const { return stocks_[locate].volume; }

  const OrderBooks& books() const { return books_; }

  // For the end of a stream: whether the counts and the books agree. Empty when they do. Slow.
  std::string find_problem() const { return book::find_problem(counts(), books_); }

 private:
  static constexpr std::size_t kStocks = std::size_t{std::numeric_limits<std::uint16_t>::max()} + 1;

  enum class Prices : std::uint8_t { kApart, kLocked, kCrossed };

  struct Stock {
    std::uint64_t bid_size = 0;
    std::uint64_t ask_size = 0;
    Price4 bid{};
    Price4 ask{};
    std::uint64_t volume = 0;
    TimestampNs cross_time = 0;  // of the last Q
    char trading_state = 0;
    Prices prices = Prices::kApart;
    bool crossing_explained = false;
    bool cross_printing = false;  // only while the book is crossed
  };

  // Whether the order is in the book now because of this message.
  template <class Message>
  bool add(const Message& message, const MessageContext& context) {
    const bool buys = message.buy_sell_indicator == 'B';
    if (message.shares == 0 || (!buys && message.buy_sell_indicator != 'S')) {
      ++counts_.orders_refused;
      return false;
    }
    if (!books_.add({.reference = message.order_reference_number,
                     .price = message.price,
                     .shares = message.shares,
                     .locate = message.stock_locate,
                     .side = buys ? Side::kBuy : Side::kSell})) {
      report(ViolationKind::kDuplicateOrder, message.stock_locate, message.timestamp, context,
             message.order_reference_number);
      return false;
    }
    ++counts_.orders_added;
    book_changed(message.stock_locate, message.timestamp, context, message.order_reference_number);
    return true;
  }

  // The order that a message is about. Reports it when there is none, or when it's an order of
  // another stock.
  template <class Message>
  OrderBooks::Slot find(const Message& message, std::uint64_t reference,
                        const MessageContext& context) {
    const OrderBooks::Slot slot = books_.find(reference);
    if (slot == OrderBooks::kNoSlot) {
      report(ViolationKind::kUnknownOrder, message.stock_locate, message.timestamp, context,
             reference);
    } else if (books_.order(slot).locate != message.stock_locate) {
      report(ViolationKind::kWrongStock, message.stock_locate, message.timestamp, context,
             reference);
    }
    return slot;
  }

  template <class Message>
  void take_off(const Message& message, const MessageContext& context, OrderBooks::Slot slot,
                std::uint32_t shares) {
    const std::uint16_t locate = books_.order(slot).locate;
    const std::uint32_t open = books_.order(slot).shares;
    if (shares > open) {
      report(ViolationKind::kTooManyShares, message.stock_locate, message.timestamp, context,
             message.order_reference_number);
    }
    if (shares >= open) {
      remove(slot);
    } else {
      books_.reduce(slot, shares);
    }
    book_changed(locate, message.timestamp, context, message.order_reference_number);
  }

  void remove(OrderBooks::Slot slot) {
    books_.remove(slot);
    ++counts_.orders_removed;
  }

  template <class Message>
  void report_execution(const Message& message, const MessageContext& context, const Order& order,
                        Price4 price, bool printable) {
    report_trade({.ts = message.timestamp,
                  .seq = context.sequence,
                  .match = message.match_number,
                  .shares = message.executed_shares,
                  .price = price.raw,
                  .locate = order.locate,
                  .kind = Message::kType,
                  .side = order.side == Side::kBuy ? 'B' : 'S',
                  .printable = static_cast<std::uint8_t>(printable ? 1 : 0)});
  }

  void report_trade(const TradeRecord& trade) {
    if (trade.printable != 0) {
      stocks_[trade.locate].volume += trade.shares;
    }
    sink_.on_trade(trade);
  }

  // Reports the best bid and ask if they aren't what they were.
  void book_changed(std::uint16_t locate, TimestampNs time, const MessageContext& context,
                    std::uint64_t reference) {
    const std::span<const Level> bids = books_.levels(locate, Side::kBuy);
    const std::span<const Level> asks = books_.levels(locate, Side::kSell);
    const Level bid = bids.empty() ? Level{} : bids.back();
    const Level ask = asks.empty() ? Level{} : asks.back();
    Stock& stock = stocks_[locate];
    if (bid.price == stock.bid && ask.price == stock.ask && bid.shares == stock.bid_size &&
        ask.shares == stock.ask_size) {
      return;
    }
    stock.bid = bid.price;
    stock.ask = ask.price;
    stock.bid_size = bid.shares;
    stock.ask_size = ask.shares;
    sink_.on_quote({.ts = time,
                    .seq = context.sequence,
                    .bid_size = bid.shares,
                    .ask_size = ask.shares,
                    .bid_px = bid.price.raw,
                    .ask_px = ask.price.raw,
                    .locate = locate});
    check_prices(locate, time, context, reference);
  }

  // Whether it would be normal for the book of this stock to be crossed now.
  bool is_explained(const Stock& stock) const {
    return session_ != ViolationCounts::kContinuousSession || stock.trading_state != 'T' ||
           stock.cross_printing;
  }

  // Comes after every order message. While a cross is being printed, it decides whether that still
  // explains the crossed book. `added` says that the message put the order in the book.
  void check_cross(std::uint16_t locate, TimestampNs time, const MessageContext& context,
                   std::uint64_t reference, bool added = false) {
    Stock& stock = stocks_[locate];
    if (!stock.cross_printing) {
      return;
    }
    const bool too_late = time > stock.cross_time + kCrossPrinting;
    if (too_late || (added && crosses(books_.order(books_.find(reference)), stock))) {
      stock.cross_printing = false;
      check_prices(locate, time, context, reference);
    }
  }

  static bool crosses(const Order& order, const Stock& stock) {
    return order.side == Side::kBuy ? order.price > stock.ask : order.price < stock.bid;
  }

  // Needed after a change of the best bid or ask, and of anything that explains a crossed book.
  void check_prices(std::uint16_t locate, TimestampNs time, const MessageContext& context,
                    std::uint64_t reference) {
    Stock& stock = stocks_[locate];
    const Prices before = stock.prices;
    stock.prices = Prices::kApart;
    if (stock.bid_size == 0 || stock.ask_size == 0 || stock.bid < stock.ask) {
      stock.cross_printing = false;
      return;
    }
    if (stock.bid == stock.ask) {
      stock.cross_printing = false;
      stock.prices = Prices::kLocked;
      if (before != Prices::kLocked) {
        ++counts_.locked_books;
      }
      return;
    }
    stock.prices = Prices::kCrossed;
    const bool explained = is_explained(stock);
    if (before != Prices::kCrossed || (stock.crossing_explained && !explained)) {
      report(ViolationKind::kCrossedBook, locate, time, context, reference, explained);
    }
    stock.crossing_explained = explained;
  }

  void report(ViolationKind kind, std::uint16_t locate, TimestampNs time,
              const MessageContext& context, std::uint64_t reference, bool explained = false) {
    const ViolationRecord violation{.ts = time,
                                    .seq = context.sequence,
                                    .order_ref = reference,
                                    .locate = locate,
                                    .kind = kind,
                                    .session = session_,
                                    .trading_state = stocks_[locate].trading_state,
                                    .explained = static_cast<std::uint8_t>(explained ? 1 : 0)};
    counts_.violations.add(violation);
    sink_.on_violation(violation);
  }

  S& sink_;
  OrderBooks books_;
  std::vector<Stock> stocks_;  // by stock locate
  BookCounts counts_;
  char session_ = 0;  // the code of the last system event
};

static_assert(Handler<BookBuilder<NullSink>>);

}  // namespace itch::book
