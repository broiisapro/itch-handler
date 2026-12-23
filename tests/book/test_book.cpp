#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include "allocations.hpp"
#include "itch/book/book_builder.hpp"

namespace {

using itch::MessageContext;
using itch::Price4;
using itch::TopOfBookRecord;
using itch::TradeRecord;
using itch::ViolationKind;
using itch::ViolationRecord;
using itch::book::BookBuilder;
using itch::book::NullSink;
using itch::book::Order;
using itch::book::Side;

struct Recorder {
  void on_trade(const TradeRecord& trade) { trades.push_back(trade); }
  void on_quote(const TopOfBookRecord& quote) { quotes.push_back(quote); }
  void on_violation(const ViolationRecord& violation) { violations.push_back(violation); }

  std::vector<TradeRecord> trades;
  std::vector<TopOfBookRecord> quotes;
  std::vector<ViolationRecord> violations;
};

constexpr std::uint16_t kStock = 1;
constexpr std::uint16_t kOtherStock = 2;

// Sends messages one after the other. Each gets the next sequence number, and a time that is 1000
// times that number, plus `delay`.
class Book : public testing::Test {
 protected:
  template <class Message>
  void send(Message message) {
    ++sequence;
    message.timestamp = sequence * 1000 + delay;
    books.on(message, MessageContext{sequence});
  }

  void add(std::uint64_t reference, char side, std::uint32_t price, std::uint32_t shares,
           std::uint16_t locate = kStock) {
    send(itch::AddOrder{.stock_locate = locate,
                        .order_reference_number = reference,
                        .buy_sell_indicator = side,
                        .shares = shares,
                        .price = {price}});
  }
  void execute(std::uint64_t reference, std::uint32_t shares, std::uint16_t locate = kStock) {
    send(itch::OrderExecuted{.stock_locate = locate,
                             .order_reference_number = reference,
                             .executed_shares = shares,
                             .match_number = 900});
  }
  void execute_at(std::uint64_t reference, std::uint32_t shares, std::uint32_t price,
                  char printable) {
    send(itch::OrderExecutedWithPrice{.stock_locate = kStock,
                                      .order_reference_number = reference,
                                      .executed_shares = shares,
                                      .match_number = 901,
                                      .printable = printable,
                                      .execution_price = {price}});
  }
  void cancel(std::uint64_t reference, std::uint32_t shares, std::uint16_t locate = kStock) {
    send(itch::OrderCancel{
        .stock_locate = locate, .order_reference_number = reference, .cancelled_shares = shares});
  }
  void erase(std::uint64_t reference, std::uint16_t locate = kStock) {
    send(itch::OrderDelete{.stock_locate = locate, .order_reference_number = reference});
  }
  void replace(std::uint64_t reference, std::uint64_t new_reference, std::uint32_t price,
               std::uint32_t shares, std::uint16_t locate = kStock) {
    send(itch::OrderReplace{.stock_locate = locate,
                            .original_order_reference_number = reference,
                            .new_order_reference_number = new_reference,
                            .shares = shares,
                            .price = {price}});
  }
  void system_event(char code) { send(itch::SystemEvent{.event_code = code}); }
  void trading_state(char state, std::uint16_t locate = kStock) {
    send(itch::StockTradingAction{.stock_locate = locate, .trading_state = state});
  }
  void start_continuous_trading() {
    trading_state('T');
    system_event('Q');
  }

  // The orders at the best price, oldest first.
  std::vector<Order> best_queue(Side side, std::uint16_t locate = kStock) const {
    std::vector<Order> queue;
    const auto levels = books.books().levels(locate, side);
    if (!levels.empty()) {
      books.books().for_each_order(levels.back(),
                                   [&](const Order& order) { queue.push_back(order); });
    }
    return queue;
  }

  // Everything must add up after each test, also after messages that make no sense.
  void TearDown() override {
    EXPECT_EQ(books.books().find_problem(), "");
    const auto counts = books.counts();
    EXPECT_EQ(counts.orders_added - counts.orders_removed, counts.orders_resting);
    EXPECT_EQ(counts.orders_resting, books.books().size());
  }

  Recorder seen;
  BookBuilder<Recorder> books{seen};
  std::uint64_t sequence = 0;
  std::uint64_t delay = 0;
};

// Quotes and messages that make sense

TEST_F(Book, AddsBuildBothSidesAndReportEachNewBest) {
  add(1, 'B', 100, 10);
  add(2, 'S', 105, 20);
  add(3, 'B', 99, 30);  // behind the best bid: no quote
  add(4, 'B', 100, 5);  // same price, more shares
  send(itch::AddOrderWithMpid{.stock_locate = kStock,
                              .order_reference_number = 5,
                              .buy_sell_indicator = 'S',
                              .shares = 7,
                              .price = {104}});

  ASSERT_EQ(seen.quotes.size(), 4U);
  EXPECT_EQ(seen.quotes[0].bid_px, 100U);
  EXPECT_EQ(seen.quotes[0].bid_size, 10U);
  EXPECT_EQ(seen.quotes[0].ask_px, 0U);
  EXPECT_EQ(seen.quotes[0].ask_size, 0U);
  EXPECT_EQ(seen.quotes[1].ask_px, 105U);
  EXPECT_EQ(seen.quotes[1].ask_size, 20U);
  EXPECT_EQ(seen.quotes[2].bid_size, 15U);
  EXPECT_EQ(seen.quotes[2].seq, 4U);
  EXPECT_EQ(seen.quotes[2].ts, 4000U);
  EXPECT_EQ(seen.quotes[3].ask_px, 104U);
  EXPECT_EQ(seen.quotes[3].ask_size, 7U);
  EXPECT_EQ(seen.quotes[3].locate, kStock);
  EXPECT_TRUE(seen.violations.empty());
}

TEST_F(Book, EachStockHasItsOwnBook) {
  add(1, 'B', 100, 10, kStock);
  add(2, 'S', 90, 10, kOtherStock);
  EXPECT_TRUE(seen.violations.empty());
  EXPECT_EQ(seen.quotes.back().locate, kOtherStock);
  EXPECT_EQ(seen.quotes.back().bid_size, 0U);
}

TEST_F(Book, ReplaceCreatesNewRefAndLosesPriority) {
  add(1, 'B', 100, 10);
  add(2, 'B', 100, 20);
  replace(1, 3, 100, 10);

  const std::vector<Order> expected = {
      {.reference = 2, .price = {100}, .shares = 20, .locate = kStock, .side = Side::kBuy},
      {.reference = 3, .price = {100}, .shares = 10, .locate = kStock, .side = Side::kBuy}};
  EXPECT_EQ(best_queue(Side::kBuy), expected);
  EXPECT_EQ(seen.quotes.size(), 2U) << "price and size of the best bid are the same as before";

  EXPECT_TRUE(seen.violations.empty());
  erase(1);  // the old number is gone
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].kind, ViolationKind::kUnknownOrder);
}

TEST_F(Book, ReplaceKeepsTheSideAndGivesOneQuote) {
  add(1, 'S', 105, 10);
  replace(1, 2, 107, 40);
  const std::vector<Order> expected = {
      {.reference = 2, .price = {107}, .shares = 40, .locate = kStock, .side = Side::kSell}};
  EXPECT_EQ(best_queue(Side::kSell), expected);
  ASSERT_EQ(seen.quotes.size(), 2U) << "the moment without any order isn't reported";
  EXPECT_EQ(seen.quotes[1].ask_px, 107U);
  EXPECT_EQ(seen.quotes[1].ask_size, 40U);
  EXPECT_EQ(books.counts().orders_added, 2U);
  EXPECT_EQ(books.counts().orders_removed, 1U);
}

TEST_F(Book, PartialExecuteThenCancelRemainderLeavesZero) {
  add(1, 'B', 100, 100);
  execute(1, 60);
  EXPECT_EQ(seen.quotes.back().bid_size, 40U);
  cancel(1, 40);

  EXPECT_TRUE(books.books().levels(kStock, Side::kBuy).empty());
  EXPECT_EQ(seen.quotes.back().bid_size, 0U);
  EXPECT_EQ(seen.quotes.back().bid_px, 0U);
  EXPECT_EQ(books.counts().orders_resting, 0U);
  EXPECT_TRUE(seen.violations.empty());
}

TEST_F(Book, ExecutionKeepsThePlaceInTheQueue) {
  add(1, 'S', 100, 100);
  add(2, 'S', 100, 100);
  execute(1, 99);
  ASSERT_EQ(best_queue(Side::kSell).size(), 2U);
  EXPECT_EQ(best_queue(Side::kSell)[0].reference, 1U);
  EXPECT_EQ(best_queue(Side::kSell)[0].shares, 1U);
  EXPECT_EQ(seen.quotes.back().ask_px, 100U);
  EXPECT_EQ(seen.quotes.back().ask_size, 101U) << "a change of the size alone is a new quote";
}

// Trades

TEST_F(Book, ExecutionTradesAtThePriceOfTheOrder) {
  add(1, 'S', 105, 100);
  execute(1, 30);
  ASSERT_EQ(seen.trades.size(), 1U);
  const TradeRecord& trade = seen.trades[0];
  EXPECT_EQ(trade.ts, 2000U);
  EXPECT_EQ(trade.seq, 2U);
  EXPECT_EQ(trade.match, 900U);
  EXPECT_EQ(trade.shares, 30U);
  EXPECT_EQ(trade.price, 105U);
  EXPECT_EQ(trade.locate, kStock);
  EXPECT_EQ(trade.kind, 'E');
  EXPECT_EQ(trade.side, 'S');
  EXPECT_EQ(trade.printable, 1U);
  EXPECT_EQ(trade.cross_type, 0);
  EXPECT_EQ(books.volume(kStock), 30U);
}

TEST_F(Book, ExecutionWithPriceTradesAtItsOwnPrice) {
  add(1, 'B', 100, 50);
  execute_at(1, 20, 98, 'Y');
  ASSERT_EQ(seen.trades.size(), 1U);
  EXPECT_EQ(seen.trades[0].price, 98U);
  EXPECT_EQ(seen.trades[0].kind, 'C');
  EXPECT_EQ(seen.trades[0].side, 'B');
  EXPECT_EQ(seen.trades[0].printable, 1U);
  EXPECT_EQ(best_queue(Side::kBuy)[0].price, Price4{100}) << "the rest stays where it was";
  EXPECT_EQ(books.volume(kStock), 20U);
}

TEST_F(Book, NonPrintableExecutionChangesTheBookButNotTheVolume) {
  add(1, 'B', 100, 50);
  execute_at(1, 20, 100, 'N');
  ASSERT_EQ(seen.trades.size(), 1U);
  EXPECT_EQ(seen.trades[0].printable, 0U);
  EXPECT_EQ(seen.trades[0].shares, 20U);
  EXPECT_EQ(seen.quotes.back().bid_size, 30U);
  EXPECT_EQ(books.volume(kStock), 0U);
}

TEST_F(Book, TradesOutsideTheBookLeaveItAlone) {
  add(1, 'B', 100, 50);
  add(2, 'S', 101, 50);
  const std::size_t quotes = seen.quotes.size();

  // The numbers match an order on purpose.
  send(itch::Trade{.stock_locate = kStock,
                   .order_reference_number = 1,
                   .buy_sell_indicator = 'B',
                   .shares = 10,
                   .price = {100},
                   .match_number = 1});
  send(itch::CrossTrade{.stock_locate = kStock,
                        .shares = 5'000'000'000,
                        .cross_price = {101},
                        .match_number = 2,
                        .cross_type = 'O'});
  send(itch::BrokenTrade{.stock_locate = kStock, .match_number = 1});

  EXPECT_EQ(seen.quotes.size(), quotes);
  EXPECT_EQ(best_queue(Side::kBuy)[0].shares, 50U);
  EXPECT_EQ(best_queue(Side::kSell)[0].shares, 50U);
  EXPECT_TRUE(seen.violations.empty());

  ASSERT_EQ(seen.trades.size(), 3U);
  EXPECT_EQ(seen.trades[0].kind, 'P');
  EXPECT_EQ(seen.trades[0].side, 'B');
  EXPECT_EQ(seen.trades[0].price, 100U);
  EXPECT_EQ(seen.trades[0].printable, 1U);
  EXPECT_EQ(seen.trades[1].kind, 'Q');
  EXPECT_EQ(seen.trades[1].side, 0);
  EXPECT_EQ(seen.trades[1].shares, 5'000'000'000U);
  EXPECT_EQ(seen.trades[1].price, 101U);
  EXPECT_EQ(seen.trades[1].cross_type, 'O');
  EXPECT_EQ(seen.trades[1].printable, 1U);
  EXPECT_EQ(seen.trades[2].kind, 'B');
  EXPECT_EQ(seen.trades[2].match, 1U);
  EXPECT_EQ(seen.trades[2].shares, 0U);
  EXPECT_EQ(seen.trades[2].printable, 0U);
  EXPECT_EQ(books.volume(kStock), 5'000'000'010U);
}

// Messages that make no sense

TEST_F(Book, ExecuteMoreThanRemainingIsFlaggedNotWrapped) {
  start_continuous_trading();
  add(1, 'B', 100, 10);
  execute(1, 11);

  ASSERT_EQ(seen.violations.size(), 1U);
  const ViolationRecord& violation = seen.violations[0];
  EXPECT_EQ(violation.kind, ViolationKind::kTooManyShares);
  EXPECT_EQ(violation.order_ref, 1U);
  EXPECT_EQ(violation.ts, 4000U);
  EXPECT_EQ(violation.seq, 4U);
  EXPECT_EQ(violation.locate, kStock);
  EXPECT_EQ(violation.session, 'Q');
  EXPECT_EQ(violation.trading_state, 'T');
  EXPECT_EQ(violation.explained, 0U);

  EXPECT_EQ(books.books().size(), 0U);
  EXPECT_EQ(seen.quotes.back().bid_size, 0U);
  ASSERT_EQ(seen.trades.size(), 1U);
  EXPECT_EQ(seen.trades[0].shares, 11U) << "as the message says";
  EXPECT_EQ(books.counts().violations.unexplained_in_continuous_session(), 1U);
}

TEST_F(Book, CancelAndPricedExecutionOfTooManySharesAreFlaggedToo) {
  add(1, 'B', 100, 10);
  add(2, 'B', 100, 10);
  cancel(1, 0xFFFFFFFF);
  execute_at(2, 11, 100, 'Y');
  ASSERT_EQ(seen.violations.size(), 2U);
  EXPECT_EQ(seen.violations[0].kind, ViolationKind::kTooManyShares);
  EXPECT_EQ(seen.violations[1].kind, ViolationKind::kTooManyShares);
  EXPECT_EQ(books.books().size(), 0U);
}

TEST_F(Book, UnknownOrderIsFlaggedForEveryTypeAndChangesNothing) {
  add(1, 'B', 100, 10);
  execute(9, 1);
  execute_at(9, 1, 100, 'Y');
  cancel(9, 1);
  erase(9);
  replace(9, 10, 100, 1);

  ASSERT_EQ(seen.violations.size(), 5U);
  for (const ViolationRecord& violation : seen.violations) {
    EXPECT_EQ(violation.kind, ViolationKind::kUnknownOrder);
    EXPECT_EQ(violation.order_ref, 9U);
    EXPECT_EQ(violation.explained, 0U);
  }
  EXPECT_EQ(seen.quotes.size(), 1U);
  EXPECT_TRUE(seen.trades.empty());
  EXPECT_EQ(books.books().size(), 1U) << "the new half of the replace isn't added";
}

TEST_F(Book, WrongStockIsFlaggedForEveryTypeAndTheOrderStillChanges) {
  add(1, 'B', 100, 10);
  execute(1, 1, kOtherStock);
  cancel(1, 1, kOtherStock);
  replace(1, 2, 101, 5, kOtherStock);
  erase(2, kOtherStock);

  ASSERT_EQ(seen.violations.size(), 4U);
  for (const ViolationRecord& violation : seen.violations) {
    EXPECT_EQ(violation.kind, ViolationKind::kWrongStock);
    EXPECT_EQ(violation.locate, kOtherStock);
  }
  EXPECT_EQ(seen.trades[0].locate, kStock) << "the stock of the order";
  ASSERT_EQ(seen.quotes.size(), 5U);
  for (const TopOfBookRecord& quote : seen.quotes) {
    EXPECT_EQ(quote.locate, kStock);
  }
  EXPECT_EQ(books.books().size(), 0U);
}

TEST_F(Book, DuplicateOrderIsFlaggedAndTheFirstOneStays) {
  add(1, 'B', 100, 10);
  add(1, 'S', 200, 99);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].kind, ViolationKind::kDuplicateOrder);
  EXPECT_EQ(seen.violations[0].order_ref, 1U);
  EXPECT_EQ(best_queue(Side::kBuy)[0].shares, 10U);
  EXPECT_TRUE(best_queue(Side::kSell).empty());
  EXPECT_EQ(books.counts().orders_added, 1U);
}

TEST_F(Book, ReplaceWithANumberInUseIsFlaggedAndOnlyRemoves) {
  add(1, 'B', 100, 10);
  add(2, 'B', 99, 20);
  replace(1, 2, 101, 5);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].kind, ViolationKind::kDuplicateOrder);
  EXPECT_EQ(seen.violations[0].order_ref, 2U);
  EXPECT_EQ(books.books().size(), 1U);
  EXPECT_EQ(best_queue(Side::kBuy)[0].shares, 20U);
}

TEST_F(Book, ReplaceWithItsOwnNumberIsFlaggedAndReplaces) {
  add(1, 'B', 100, 10);
  replace(1, 1, 101, 5);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].kind, ViolationKind::kDuplicateOrder);
  EXPECT_EQ(best_queue(Side::kBuy)[0].price, Price4{101});
}

TEST_F(Book, OrdersThatCannotRestAreCountedAndLeftOut) {
  add(1, 'B', 100, 0);
  add(2, 'x', 100, 10);
  add(3, 'S', 100, 10);
  replace(3, 4, 100, 0);
  EXPECT_EQ(books.counts().orders_refused, 3U);
  EXPECT_EQ(books.books().size(), 0U);
}

// Crossed and locked books

TEST_F(Book, CrossedBookInContinuousTradingIsUnexplained) {
  start_continuous_trading();
  add(1, 'S', 100, 10);
  add(2, 'B', 101, 10);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].kind, ViolationKind::kCrossedBook);
  EXPECT_EQ(seen.violations[0].order_ref, 2U);
  EXPECT_EQ(seen.violations[0].explained, 0U);
  EXPECT_EQ(books.counts().violations.unexplained_in_continuous_session(), 1U);
}

TEST_F(Book, CrossedBookIsExplainedWhileTheStockIsNotTrading) {
  start_continuous_trading();
  std::uint64_t reference = 0;
  for (const char state : {'H', 'P', 'Q'}) {
    trading_state(state);
    add(++reference, 'S', 100, 10);
    add(++reference, 'B', 101, 10);
    ASSERT_FALSE(seen.violations.empty()) << state;
    EXPECT_EQ(seen.violations.back().trading_state, state);
    EXPECT_EQ(seen.violations.back().explained, 1U) << state;
    erase(reference - 1);
    erase(reference);
  }
  EXPECT_EQ(seen.violations.size(), 3U);
  EXPECT_EQ(books.counts().violations.unexplained_in_continuous_session(), 0U);
}

TEST_F(Book, CrossedBookIsExplainedWithoutATradingActionForTheStock) {
  trading_state('T', kOtherStock);
  system_event('Q');
  add(1, 'S', 100, 10);
  add(2, 'B', 101, 10);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].trading_state, 0);
  EXPECT_EQ(seen.violations[0].explained, 1U);
}

TEST_F(Book, CrossedBookIsExplainedOutsideMarketHours) {
  trading_state('T');
  std::uint64_t reference = 0;
  for (const char session : {'O', 'S', 'M', 'E', 'C'}) {
    system_event(session);
    add(++reference, 'S', 100, 10);
    add(++reference, 'B', 101, 10);
    ASSERT_FALSE(seen.violations.empty()) << session;
    EXPECT_EQ(seen.violations.back().session, session);
    EXPECT_EQ(seen.violations.back().explained, 1U) << session;
    erase(reference - 1);
    erase(reference);
  }
  EXPECT_EQ(seen.violations.size(), 5U);
}

TEST_F(Book, CrossedBookIsReportedOnceUntilItIsUncrossed) {
  start_continuous_trading();
  add(1, 'S', 100, 10);
  add(2, 'B', 101, 10);
  add(3, 'B', 102, 10);  // still crossed
  EXPECT_EQ(seen.violations.size(), 1U);
  erase(1);
  add(4, 'S', 100, 10);  // crossed again
  EXPECT_EQ(seen.violations.size(), 2U);
}

TEST_F(Book, CrossedBookIsReportedAgainWhenTradingResumes) {
  start_continuous_trading();
  trading_state('H');
  add(1, 'S', 100, 10);
  add(2, 'B', 101, 10);
  trading_state('T');
  ASSERT_EQ(seen.violations.size(), 2U);
  EXPECT_EQ(seen.violations[0].explained, 1U);
  EXPECT_EQ(seen.violations[1].explained, 0U);
  EXPECT_EQ(seen.violations[1].seq, sequence);
  EXPECT_EQ(seen.violations[1].order_ref, 0U) << "no order did this";
}

TEST_F(Book, CrossedBookIsReportedAgainWhenTheMarketOpens) {
  trading_state('T');
  trading_state('H', kOtherStock);
  for (const std::uint16_t locate : {kStock, kOtherStock}) {
    add(10U + locate, 'S', 100, 10, locate);
    add(20U + locate, 'B', 101, 10, locate);
  }
  ASSERT_EQ(seen.violations.size(), 2U);
  system_event('Q');
  ASSERT_EQ(seen.violations.size(), 3U) << "the halted stock is still explained";
  EXPECT_EQ(seen.violations[2].locate, kStock);
  EXPECT_EQ(seen.violations[2].explained, 0U);
}

// A cross is printed as one Q and a C with printable N for each order it filled, and other messages
// can come in between. Until the last C the book still holds orders that have already traded.
class ReopeningBook : public Book {
 protected:
  // A halted stock with an ask at 100 and three bids above it, up to its Q and the H that resumes
  // it.
  void SetUp() override {
    start_continuous_trading();
    halt_and_cross();
  }
  void halt_and_cross() {
    trading_state('H');
    add(1, 'S', 100, 10);
    add(2, 'B', 105, 10);
    add(3, 'B', 104, 10);
    add(4, 'B', 103, 10);
    cross();
    cross_time = sequence * 1000 + delay;
    trading_state('T');
    ASSERT_EQ(seen.violations.size(), 1U) << "the one from the halt";
    ASSERT_EQ(seen.violations[0].explained, 1U);
  }
  void cross(std::uint16_t locate = kStock) {
    send(itch::CrossTrade{.stock_locate = locate,
                          .shares = 30,
                          .cross_price = {103},
                          .match_number = 5,
                          .cross_type = 'H'});
  }
  // Gives the next message this time after the Q, in nanoseconds.
  void wait_until(std::uint64_t after_cross) {
    delay = cross_time + after_cross - (sequence + 1) * 1000;
  }
  void replace_elsewhere() { replace(3, 9, 50, 10); }
  // The message that was just sent must have caused the second violation.
  void expect_unexplained(std::uint64_t reference) const {
    ASSERT_EQ(seen.violations.size(), 2U);
    EXPECT_EQ(seen.violations[1].kind, ViolationKind::kCrossedBook);
    EXPECT_EQ(seen.violations[1].explained, 0U);
    EXPECT_EQ(seen.violations[1].seq, sequence);
    EXPECT_EQ(seen.violations[1].order_ref, reference);
    EXPECT_EQ(seen.violations[1].locate, kStock);
  }

  std::uint64_t cross_time = 0;
};

TEST_F(ReopeningBook, StaysExplainedUntilTheCrossIsPrinted) {
  execute_at(2, 10, 103, 'N');
  execute_at(3, 10, 103, 'N');
  execute_at(4, 10, 103, 'N');
  EXPECT_EQ(seen.violations.size(), 1U);

  add(5, 'B', 101, 10);  // nothing excuses the next crossing
  expect_unexplained(5);
}

TEST_F(ReopeningBook, MessagesThatDoNotCrossTheBookKeepTheExcuse) {
  add(5, 'B', 50, 10);
  add(6, 'S', 200, 10);
  send(itch::AddOrderWithMpid{.stock_locate = kStock,
                              .order_reference_number = 7,
                              .buy_sell_indicator = 'S',
                              .shares = 1,
                              .price = {200}});
  replace(6, 8, 190, 10);
  execute(2, 1);
  execute_at(2, 1, 103, 'Y');
  cancel(2, 1);
  erase(3);
  EXPECT_EQ(seen.violations.size(), 1U);
  execute_at(2, 7, 103, 'N');
  execute_at(4, 10, 103, 'N');
  EXPECT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(best_queue(Side::kBuy)[0].price, Price4{50});
}

TEST_F(ReopeningBook, NewOrderAtTheBestPriceOfTheOtherSideKeepsTheExcuse) {
  add(5, 'B', 100, 10);
  add(6, 'S', 105, 10);
  EXPECT_EQ(seen.violations.size(), 1U);
}

TEST_F(ReopeningBook, NewBidAboveTheBestAskEndsTheExcuse) {
  add(5, 'B', 101, 10);  // not a new best bid
  expect_unexplained(5);
  execute_at(2, 10, 103, 'N');  // still crossed, and already reported
  EXPECT_EQ(seen.violations.size(), 2U);
}

TEST_F(ReopeningBook, NewAskBelowTheBestBidEndsTheExcuse) {
  send(itch::AddOrderWithMpid{.stock_locate = kStock,
                              .order_reference_number = 5,
                              .buy_sell_indicator = 'S',
                              .shares = 10,
                              .price = {104}});
  expect_unexplained(5);
}

TEST_F(ReopeningBook, ReplaceThatCrossesEndsTheExcuse) {
  replace(3, 9, 101, 10);
  expect_unexplained(9);
}

// The order that is there already crosses the book, but this message didn't add it.
TEST_F(ReopeningBook, RefusedOrderKeepsTheExcuse) {
  add(2, 'B', 110, 10);
  add(5, 'B', 110, 0);
  ASSERT_EQ(seen.violations.size(), 2U);
  EXPECT_EQ(seen.violations[1].kind, ViolationKind::kDuplicateOrder);
}

TEST_F(ReopeningBook, ExcuseLastsTenMillisecondsForEveryOrderMessage) {
  const std::vector<std::pair<std::uint64_t, std::function<void()>>> messages = {
      {9, [&] { add(9, 'S', 200, 1); }},
      {9,
       [&] {
         send(itch::AddOrderWithMpid{.stock_locate = kStock,
                                     .order_reference_number = 9,
                                     .buy_sell_indicator = 'S',
                                     .shares = 1,
                                     .price = {200}});
       }},
      {2, [&] { execute(2, 1); }},
      {2, [&] { execute_at(2, 10, 103, 'N'); }},
      {2, [&] { cancel(2, 1); }},
      {3, [&] { erase(3); }},
      {9, [&] { replace_elsewhere(); }}};
  for (const auto& [reference, message] : messages) {
    for (const std::uint64_t late : {0U, 1U}) {
      // The same scene again, with an empty book.
      for (const Side side : {Side::kBuy, Side::kSell}) {
        while (!best_queue(side).empty()) {
          erase(best_queue(side)[0].reference);
        }
      }
      seen = {};
      halt_and_cross();
      wait_until(10'000'000 + late);
      message();
      if (late == 0) {
        EXPECT_EQ(seen.violations.size(), 1U) << "exactly 10 ms, message about " << reference;
      } else {
        expect_unexplained(reference);
      }
    }
  }
}

TEST_F(ReopeningBook, AMessageForAnotherStockChangesNothing) {
  add(9, 'B', 50, 10, kOtherStock);
  erase(9, kOtherStock);
  EXPECT_EQ(seen.violations.size(), 1U);
}

TEST_F(ReopeningBook, AnOrderMessageThatUncrossesIsFine) {
  erase(1);
  EXPECT_EQ(seen.violations.size(), 1U);
}

TEST_F(ReopeningBook, ALockedBookIsUncrossedToo) {
  replace(4, 5, 100, 10);
  seen = {};
  trading_state('H');
  add(6, 'B', 106, 10);
  cross();
  trading_state('T');
  for (const std::uint64_t reference : {6U, 2U, 3U}) {
    execute_at(reference, 10, 103, 'N');
  }
  ASSERT_EQ(books.counts().locked_books, 1U);
  seen = {};
  add(7, 'B', 101, 10);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].explained, 0U);
}

TEST_F(Book, ACrossOnABookThatIsNotCrossedExcusesNothing) {
  start_continuous_trading();
  add(1, 'S', 100, 10);
  send(itch::CrossTrade{.stock_locate = kStock, .shares = 1, .cross_type = 'H'});
  add(2, 'B', 101, 10);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].explained, 0U);
}

TEST_F(Book, ACrossDoesNotExcuseABookThatWasAlreadyUnexplained) {
  start_continuous_trading();
  add(1, 'S', 100, 10);
  add(2, 'B', 102, 10);
  add(3, 'B', 101, 10);
  send(itch::CrossTrade{.stock_locate = kStock, .shares = 1, .cross_type = 'H'});
  execute_at(2, 10, 101, 'N');  // a new best bid, still crossed
  add(4, 'B', 102, 10);         // would end an excuse, if there were one
  ASSERT_EQ(seen.violations.size(), 1U) << "once is enough";
  EXPECT_EQ(seen.violations[0].explained, 0U);
}

TEST_F(Book, UnknownSystemEventDoesNotEndContinuousTrading) {
  start_continuous_trading();
  system_event('x');
  system_event('\0');
  add(1, 'S', 100, 10);
  add(2, 'B', 101, 10);
  ASSERT_EQ(seen.violations.size(), 1U);
  EXPECT_EQ(seen.violations[0].session, 'Q');
  EXPECT_EQ(seen.violations[0].explained, 0U);
}

TEST_F(Book, LockedBookIsCountedOnceAndIsNoViolation) {
  start_continuous_trading();
  add(1, 'S', 100, 10);
  add(2, 'B', 100, 10);
  add(3, 'B', 100, 10);  // still locked
  EXPECT_EQ(books.counts().locked_books, 1U);
  erase(1);
  EXPECT_EQ(books.counts().locked_books, 1U);
  add(4, 'S', 100, 10);
  EXPECT_EQ(books.counts().locked_books, 2U);
  EXPECT_TRUE(seen.violations.empty());
}

TEST(BookMemory, NoMemoryIsAllocatedOnceWarm) {
  NullSink sink;
  BookBuilder books{sink};
  std::uint64_t reference = 0;
  const auto one_round = [&] {
    const std::uint64_t first = reference + 1;
    for (int i = 0; i < 5'000; ++i) {
      books.on(itch::AddOrder{.order_reference_number = ++reference,
                              .buy_sell_indicator = i % 2 == 0 ? 'B' : 'S',
                              .shares = 100,
                              .price = {static_cast<std::uint32_t>(100 + i % 40)}},
               MessageContext{});
    }
    const std::uint64_t last = reference;
    for (std::uint64_t old = first; old <= last; ++old) {
      books.on(itch::OrderExecuted{.order_reference_number = old, .executed_shares = 1},
               MessageContext{});
      books.on(itch::OrderReplace{.original_order_reference_number = old,
                                  .new_order_reference_number = ++reference,
                                  .shares = 10,
                                  .price = {static_cast<std::uint32_t>(100 + old % 40)}},
               MessageContext{});
      books.on(itch::OrderDelete{.order_reference_number = reference}, MessageContext{});
    }
  };
  one_round();
  const std::uint64_t before = allocation_count();
  one_round();
  EXPECT_EQ(allocation_count(), before);
  EXPECT_EQ(books.counts().orders_resting, 0U);
  EXPECT_EQ(books.counts().violations.unexplained(ViolationKind::kUnknownOrder, 0), 0U);
}

}  // namespace
