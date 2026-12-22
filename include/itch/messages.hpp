#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <tuple>
#include <type_traits>

#include "itch/price.hpp"
#include "itch/types.hpp"

// One struct for each message in the Nasdaq TotalView-ITCH 5.0 specification of 28 April 2023:
// https://nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHspecification.pdf
//
// The structs hold decoded values in the machine's own byte order. They are not laid out like the
// bytes on the wire. kFields says where each field sits in the message as sent, counted from the
// message type at offset 0.

namespace itch {

// One field: its place in the message as sent, and the struct member that holds it.
template <class Message, class Member>
struct Field {
  std::string_view name;
  std::size_t offset;
  std::size_t size;
  Member Message::* member;
};

namespace detail {

template <class Message, class Member>
consteval Field<Message, Member> field(std::string_view name, std::size_t offset, std::size_t size,
                                       Member Message::* member) {
  return {name, offset, size, member};
}

}  // namespace detail

// System event, section 1.1: a part of the day starts or ends. stock_locate is always 0.
struct SystemEvent {
  static constexpr char kType = 'S';
  static constexpr std::size_t kWireSize = 12;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  // O start of messages, S start of system hours, Q start of market hours,
  // M end of market hours, E end of system hours, C end of messages
  char event_code = ' ';

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &SystemEvent::stock_locate),
                 detail::field("tracking_number", 3, 2, &SystemEvent::tracking_number),
                 detail::field("timestamp", 5, 6, &SystemEvent::timestamp),
                 detail::field("event_code", 11, 1, &SystemEvent::event_code)};
};

// Stock directory, 1.2.1: sent for every stock at the start of the day. It gives the stock its
// locate code.
struct StockDirectory {
  static constexpr char kType = 'R';
  static constexpr std::size_t kWireSize = 39;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  char market_category = ' ';
  char financial_status_indicator = ' ';
  std::uint32_t round_lot_size = 0;
  char round_lots_only = ' ';  // Y or N
  char issue_classification = ' ';
  Alpha<2> issue_sub_type{};
  char authenticity = ' ';  // P live, T test
  char short_sale_threshold_indicator = ' ';
  char ipo_flag = ' ';
  char luld_reference_price_tier = ' ';
  char etp_flag = ' ';
  std::uint32_t etp_leverage_factor = 0;
  char inverse_indicator = ' ';

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &StockDirectory::stock_locate),
      detail::field("tracking_number", 3, 2, &StockDirectory::tracking_number),
      detail::field("timestamp", 5, 6, &StockDirectory::timestamp),
      detail::field("stock", 11, 8, &StockDirectory::stock),
      detail::field("market_category", 19, 1, &StockDirectory::market_category),
      detail::field("financial_status_indicator", 20, 1,
                    &StockDirectory::financial_status_indicator),
      detail::field("round_lot_size", 21, 4, &StockDirectory::round_lot_size),
      detail::field("round_lots_only", 25, 1, &StockDirectory::round_lots_only),
      detail::field("issue_classification", 26, 1, &StockDirectory::issue_classification),
      detail::field("issue_sub_type", 27, 2, &StockDirectory::issue_sub_type),
      detail::field("authenticity", 29, 1, &StockDirectory::authenticity),
      detail::field("short_sale_threshold_indicator", 30, 1,
                    &StockDirectory::short_sale_threshold_indicator),
      detail::field("ipo_flag", 31, 1, &StockDirectory::ipo_flag),
      detail::field("luld_reference_price_tier", 32, 1, &StockDirectory::luld_reference_price_tier),
      detail::field("etp_flag", 33, 1, &StockDirectory::etp_flag),
      detail::field("etp_leverage_factor", 34, 4, &StockDirectory::etp_leverage_factor),
      detail::field("inverse_indicator", 38, 1, &StockDirectory::inverse_indicator)};
};

// Stock trading action, 1.2.2: whether a stock trades.
struct StockTradingAction {
  static constexpr char kType = 'H';
  static constexpr std::size_t kWireSize = 25;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  char trading_state = ' ';  // H halted, P paused, Q quotation only, T trading
  char reserved = ' ';
  Alpha<4> reason{};

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &StockTradingAction::stock_locate),
                 detail::field("tracking_number", 3, 2, &StockTradingAction::tracking_number),
                 detail::field("timestamp", 5, 6, &StockTradingAction::timestamp),
                 detail::field("stock", 11, 8, &StockTradingAction::stock),
                 detail::field("trading_state", 19, 1, &StockTradingAction::trading_state),
                 detail::field("reserved", 20, 1, &StockTradingAction::reserved),
                 detail::field("reason", 21, 4, &StockTradingAction::reason)};
};

// Reg SHO short sale price test restricted indicator, 1.2.3.
struct RegShoRestriction {
  static constexpr char kType = 'Y';
  static constexpr std::size_t kWireSize = 20;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  char reg_sho_action = ' ';  // 0 none, 1 in effect after a price drop today, 2 still in effect

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &RegShoRestriction::stock_locate),
                 detail::field("tracking_number", 3, 2, &RegShoRestriction::tracking_number),
                 detail::field("timestamp", 5, 6, &RegShoRestriction::timestamp),
                 detail::field("stock", 11, 8, &RegShoRestriction::stock),
                 detail::field("reg_sho_action", 19, 1, &RegShoRestriction::reg_sho_action)};
};

// Market participant position, 1.2.4.
struct MarketParticipantPosition {
  static constexpr char kType = 'L';
  static constexpr std::size_t kWireSize = 26;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<4> mpid{};
  Alpha<8> stock{};
  char primary_market_maker = ' ';  // Y or N
  char market_maker_mode = ' ';
  char market_participant_state = ' ';

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &MarketParticipantPosition::stock_locate),
      detail::field("tracking_number", 3, 2, &MarketParticipantPosition::tracking_number),
      detail::field("timestamp", 5, 6, &MarketParticipantPosition::timestamp),
      detail::field("mpid", 11, 4, &MarketParticipantPosition::mpid),
      detail::field("stock", 15, 8, &MarketParticipantPosition::stock),
      detail::field("primary_market_maker", 23, 1,
                    &MarketParticipantPosition::primary_market_maker),
      detail::field("market_maker_mode", 24, 1, &MarketParticipantPosition::market_maker_mode),
      detail::field("market_participant_state", 25, 1,
                    &MarketParticipantPosition::market_participant_state)};
};

// Market-wide circuit breaker decline levels, 1.2.5.1: the levels for today. stock_locate is
// always 0.
struct MwcbDeclineLevel {
  static constexpr char kType = 'V';
  static constexpr std::size_t kWireSize = 35;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Price8 level_1{};
  Price8 level_2{};
  Price8 level_3{};

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &MwcbDeclineLevel::stock_locate),
                 detail::field("tracking_number", 3, 2, &MwcbDeclineLevel::tracking_number),
                 detail::field("timestamp", 5, 6, &MwcbDeclineLevel::timestamp),
                 detail::field("level_1", 11, 8, &MwcbDeclineLevel::level_1),
                 detail::field("level_2", 19, 8, &MwcbDeclineLevel::level_2),
                 detail::field("level_3", 27, 8, &MwcbDeclineLevel::level_3)};
};

// Market-wide circuit breaker status, 1.2.5.2: a level was breached. stock_locate is always 0.
struct MwcbStatus {
  static constexpr char kType = 'W';
  static constexpr std::size_t kWireSize = 12;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  char breached_level = ' ';  // 1, 2 or 3

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &MwcbStatus::stock_locate),
                 detail::field("tracking_number", 3, 2, &MwcbStatus::tracking_number),
                 detail::field("timestamp", 5, 6, &MwcbStatus::timestamp),
                 detail::field("breached_level", 11, 1, &MwcbStatus::breached_level)};
};

// Quoting period update, 1.2.6: when an IPO is expected to open for quotation. stock_locate is
// always 0 here too, so only the name says which stock it is.
struct QuotingPeriodUpdate {
  static constexpr char kType = 'K';
  static constexpr std::size_t kWireSize = 28;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  std::uint32_t ipo_quotation_release_time = 0;  // seconds since midnight, 0 when cancelled
  char ipo_quotation_release_qualifier = ' ';    // A anticipated, C cancelled or postponed
  Price4 ipo_price{};

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &QuotingPeriodUpdate::stock_locate),
                 detail::field("tracking_number", 3, 2, &QuotingPeriodUpdate::tracking_number),
                 detail::field("timestamp", 5, 6, &QuotingPeriodUpdate::timestamp),
                 detail::field("stock", 11, 8, &QuotingPeriodUpdate::stock),
                 detail::field("ipo_quotation_release_time", 19, 4,
                               &QuotingPeriodUpdate::ipo_quotation_release_time),
                 detail::field("ipo_quotation_release_qualifier", 23, 1,
                               &QuotingPeriodUpdate::ipo_quotation_release_qualifier),
                 detail::field("ipo_price", 24, 4, &QuotingPeriodUpdate::ipo_price)};
};

// Limit up, limit down auction collar, 1.2.7: the range in which a paused stock can reopen.
struct LuldAuctionCollar {
  static constexpr char kType = 'J';
  static constexpr std::size_t kWireSize = 35;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  Price4 auction_collar_reference_price{};
  Price4 upper_auction_collar_price{};
  Price4 lower_auction_collar_price{};
  std::uint32_t auction_collar_extension = 0;

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &LuldAuctionCollar::stock_locate),
                 detail::field("tracking_number", 3, 2, &LuldAuctionCollar::tracking_number),
                 detail::field("timestamp", 5, 6, &LuldAuctionCollar::timestamp),
                 detail::field("stock", 11, 8, &LuldAuctionCollar::stock),
                 detail::field("auction_collar_reference_price", 19, 4,
                               &LuldAuctionCollar::auction_collar_reference_price),
                 detail::field("upper_auction_collar_price", 23, 4,
                               &LuldAuctionCollar::upper_auction_collar_price),
                 detail::field("lower_auction_collar_price", 27, 4,
                               &LuldAuctionCollar::lower_auction_collar_price),
                 detail::field("auction_collar_extension", 31, 4,
                               &LuldAuctionCollar::auction_collar_extension)};
};

// Operational halt, 1.2.8: a halt on one of Nasdaq's markets only.
struct OperationalHalt {
  static constexpr char kType = 'h';
  static constexpr std::size_t kWireSize = 21;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  char market_code = ' ';              // Q Nasdaq, B BX, X PSX
  char operational_halt_action = ' ';  // H halted, T trading again

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &OperationalHalt::stock_locate),
      detail::field("tracking_number", 3, 2, &OperationalHalt::tracking_number),
      detail::field("timestamp", 5, 6, &OperationalHalt::timestamp),
      detail::field("stock", 11, 8, &OperationalHalt::stock),
      detail::field("market_code", 19, 1, &OperationalHalt::market_code),
      detail::field("operational_halt_action", 20, 1, &OperationalHalt::operational_halt_action)};
};

// Add order without a market participant, 1.3.1.
struct AddOrder {
  static constexpr char kType = 'A';
  static constexpr std::size_t kWireSize = 36;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t order_reference_number = 0;
  char buy_sell_indicator = ' ';  // B or S
  std::uint32_t shares = 0;
  Alpha<8> stock{};
  Price4 price{};

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &AddOrder::stock_locate),
                 detail::field("tracking_number", 3, 2, &AddOrder::tracking_number),
                 detail::field("timestamp", 5, 6, &AddOrder::timestamp),
                 detail::field("order_reference_number", 11, 8, &AddOrder::order_reference_number),
                 detail::field("buy_sell_indicator", 19, 1, &AddOrder::buy_sell_indicator),
                 detail::field("shares", 20, 4, &AddOrder::shares),
                 detail::field("stock", 24, 8, &AddOrder::stock),
                 detail::field("price", 32, 4, &AddOrder::price)};
};

// Add order with a market participant, 1.3.2.
struct AddOrderWithMpid {
  static constexpr char kType = 'F';
  static constexpr std::size_t kWireSize = 40;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t order_reference_number = 0;
  char buy_sell_indicator = ' ';  // B or S
  std::uint32_t shares = 0;
  Alpha<8> stock{};
  Price4 price{};
  Alpha<4> attribution{};

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &AddOrderWithMpid::stock_locate),
      detail::field("tracking_number", 3, 2, &AddOrderWithMpid::tracking_number),
      detail::field("timestamp", 5, 6, &AddOrderWithMpid::timestamp),
      detail::field("order_reference_number", 11, 8, &AddOrderWithMpid::order_reference_number),
      detail::field("buy_sell_indicator", 19, 1, &AddOrderWithMpid::buy_sell_indicator),
      detail::field("shares", 20, 4, &AddOrderWithMpid::shares),
      detail::field("stock", 24, 8, &AddOrderWithMpid::stock),
      detail::field("price", 32, 4, &AddOrderWithMpid::price),
      detail::field("attribution", 36, 4, &AddOrderWithMpid::attribution)};
};

// Order executed, 1.4.1: all or part of an order traded at its own price.
struct OrderExecuted {
  static constexpr char kType = 'E';
  static constexpr std::size_t kWireSize = 31;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t order_reference_number = 0;
  std::uint32_t executed_shares = 0;
  std::uint64_t match_number = 0;

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &OrderExecuted::stock_locate),
      detail::field("tracking_number", 3, 2, &OrderExecuted::tracking_number),
      detail::field("timestamp", 5, 6, &OrderExecuted::timestamp),
      detail::field("order_reference_number", 11, 8, &OrderExecuted::order_reference_number),
      detail::field("executed_shares", 19, 4, &OrderExecuted::executed_shares),
      detail::field("match_number", 23, 8, &OrderExecuted::match_number)};
};

// Order executed with price, 1.4.2: all or part of an order traded at another price.
struct OrderExecutedWithPrice {
  static constexpr char kType = 'C';
  static constexpr std::size_t kWireSize = 36;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t order_reference_number = 0;
  std::uint32_t executed_shares = 0;
  std::uint64_t match_number = 0;
  char printable = ' ';  // Y or N. N: a later bulk print counts these shares
  Price4 execution_price{};

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &OrderExecutedWithPrice::stock_locate),
                 detail::field("tracking_number", 3, 2, &OrderExecutedWithPrice::tracking_number),
                 detail::field("timestamp", 5, 6, &OrderExecutedWithPrice::timestamp),
                 detail::field("order_reference_number", 11, 8,
                               &OrderExecutedWithPrice::order_reference_number),
                 detail::field("executed_shares", 19, 4, &OrderExecutedWithPrice::executed_shares),
                 detail::field("match_number", 23, 8, &OrderExecutedWithPrice::match_number),
                 detail::field("printable", 31, 1, &OrderExecutedWithPrice::printable),
                 detail::field("execution_price", 32, 4, &OrderExecutedWithPrice::execution_price)};
};

// Order cancel, 1.4.3: some of an order's shares are taken off.
struct OrderCancel {
  static constexpr char kType = 'X';
  static constexpr std::size_t kWireSize = 23;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t order_reference_number = 0;
  std::uint32_t cancelled_shares = 0;

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &OrderCancel::stock_locate),
      detail::field("tracking_number", 3, 2, &OrderCancel::tracking_number),
      detail::field("timestamp", 5, 6, &OrderCancel::timestamp),
      detail::field("order_reference_number", 11, 8, &OrderCancel::order_reference_number),
      detail::field("cancelled_shares", 19, 4, &OrderCancel::cancelled_shares)};
};

// Order delete, 1.4.4: all remaining shares are taken off.
struct OrderDelete {
  static constexpr char kType = 'D';
  static constexpr std::size_t kWireSize = 19;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t order_reference_number = 0;

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &OrderDelete::stock_locate),
      detail::field("tracking_number", 3, 2, &OrderDelete::tracking_number),
      detail::field("timestamp", 5, 6, &OrderDelete::timestamp),
      detail::field("order_reference_number", 11, 8, &OrderDelete::order_reference_number)};
};

// Order replace, 1.4.5: a new order takes the place of an old one. Side and stock stay the same.
struct OrderReplace {
  static constexpr char kType = 'U';
  static constexpr std::size_t kWireSize = 35;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t original_order_reference_number = 0;
  std::uint64_t new_order_reference_number = 0;
  std::uint32_t shares = 0;
  Price4 price{};

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &OrderReplace::stock_locate),
      detail::field("tracking_number", 3, 2, &OrderReplace::tracking_number),
      detail::field("timestamp", 5, 6, &OrderReplace::timestamp),
      detail::field("original_order_reference_number", 11, 8,
                    &OrderReplace::original_order_reference_number),
      detail::field("new_order_reference_number", 19, 8, &OrderReplace::new_order_reference_number),
      detail::field("shares", 27, 4, &OrderReplace::shares),
      detail::field("price", 31, 4, &OrderReplace::price)};
};

// Trade against a hidden order, 1.5.1. It never changes the displayed book.
struct Trade {
  static constexpr char kType = 'P';
  static constexpr std::size_t kWireSize = 44;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t order_reference_number = 0;  // always 0 since December 2010
  char buy_sell_indicator = ' ';             // always B since July 2014
  std::uint32_t shares = 0;
  Alpha<8> stock{};
  Price4 price{};
  std::uint64_t match_number = 0;

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &Trade::stock_locate),
                 detail::field("tracking_number", 3, 2, &Trade::tracking_number),
                 detail::field("timestamp", 5, 6, &Trade::timestamp),
                 detail::field("order_reference_number", 11, 8, &Trade::order_reference_number),
                 detail::field("buy_sell_indicator", 19, 1, &Trade::buy_sell_indicator),
                 detail::field("shares", 20, 4, &Trade::shares),
                 detail::field("stock", 24, 8, &Trade::stock),
                 detail::field("price", 32, 4, &Trade::price),
                 detail::field("match_number", 36, 8, &Trade::match_number)};
};

// Cross trade, 1.5.2: the result of an auction. Shares have 8 bytes here and can be 0.
struct CrossTrade {
  static constexpr char kType = 'Q';
  static constexpr std::size_t kWireSize = 40;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t shares = 0;
  Alpha<8> stock{};
  Price4 cross_price{};
  std::uint64_t match_number = 0;
  char cross_type = ' ';  // O opening, C closing, H IPO, halted or paused

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &CrossTrade::stock_locate),
                 detail::field("tracking_number", 3, 2, &CrossTrade::tracking_number),
                 detail::field("timestamp", 5, 6, &CrossTrade::timestamp),
                 detail::field("shares", 11, 8, &CrossTrade::shares),
                 detail::field("stock", 19, 8, &CrossTrade::stock),
                 detail::field("cross_price", 27, 4, &CrossTrade::cross_price),
                 detail::field("match_number", 31, 8, &CrossTrade::match_number),
                 detail::field("cross_type", 39, 1, &CrossTrade::cross_type)};
};

// Broken trade, 1.5.3: an earlier execution no longer counts. It never changes the book.
struct BrokenTrade {
  static constexpr char kType = 'B';
  static constexpr std::size_t kWireSize = 19;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t match_number = 0;

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &BrokenTrade::stock_locate),
                 detail::field("tracking_number", 3, 2, &BrokenTrade::tracking_number),
                 detail::field("timestamp", 5, 6, &BrokenTrade::timestamp),
                 detail::field("match_number", 11, 8, &BrokenTrade::match_number)};
};

// Net order imbalance indicator (NOII), 1.6: what an auction would look like now.
struct NetOrderImbalance {
  static constexpr char kType = 'I';
  static constexpr std::size_t kWireSize = 50;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  std::uint64_t paired_shares = 0;
  std::uint64_t imbalance_shares = 0;
  char imbalance_direction = ' ';  // B buy, S sell, N none, O too few orders, P paused
  Alpha<8> stock{};
  Price4 far_price{};
  Price4 near_price{};
  Price4 current_reference_price{};
  char cross_type = ' ';  // as in CrossTrade, and A extended trading close
  char price_variation_indicator = ' ';

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &NetOrderImbalance::stock_locate),
      detail::field("tracking_number", 3, 2, &NetOrderImbalance::tracking_number),
      detail::field("timestamp", 5, 6, &NetOrderImbalance::timestamp),
      detail::field("paired_shares", 11, 8, &NetOrderImbalance::paired_shares),
      detail::field("imbalance_shares", 19, 8, &NetOrderImbalance::imbalance_shares),
      detail::field("imbalance_direction", 27, 1, &NetOrderImbalance::imbalance_direction),
      detail::field("stock", 28, 8, &NetOrderImbalance::stock),
      detail::field("far_price", 36, 4, &NetOrderImbalance::far_price),
      detail::field("near_price", 40, 4, &NetOrderImbalance::near_price),
      detail::field("current_reference_price", 44, 4, &NetOrderImbalance::current_reference_price),
      detail::field("cross_type", 48, 1, &NetOrderImbalance::cross_type),
      detail::field("price_variation_indicator", 49, 1,
                    &NetOrderImbalance::price_variation_indicator)};
};

// Retail price improvement indicator, 1.7.
struct RetailPriceImprovement {
  static constexpr char kType = 'N';
  static constexpr std::size_t kWireSize = 20;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  char interest_flag = ' ';  // B buy side, S sell side, A both, N none

  static constexpr auto kFields =
      std::tuple{detail::field("stock_locate", 1, 2, &RetailPriceImprovement::stock_locate),
                 detail::field("tracking_number", 3, 2, &RetailPriceImprovement::tracking_number),
                 detail::field("timestamp", 5, 6, &RetailPriceImprovement::timestamp),
                 detail::field("stock", 11, 8, &RetailPriceImprovement::stock),
                 detail::field("interest_flag", 19, 1, &RetailPriceImprovement::interest_flag)};
};

// Direct listing with capital raise price discovery, 1.8.
struct DirectListingPriceDiscovery {
  static constexpr char kType = 'O';
  static constexpr std::size_t kWireSize = 48;

  std::uint16_t stock_locate = 0;
  std::uint16_t tracking_number = 0;
  TimestampNs timestamp = 0;
  Alpha<8> stock{};
  char open_eligibility_status = ' ';  // Y or N
  Price4 minimum_allowable_price{};
  Price4 maximum_allowable_price{};
  Price4 near_execution_price{};
  std::uint64_t near_execution_time = 0;  // the specification doesn't give the unit
  Price4 lower_price_range_collar{};
  Price4 upper_price_range_collar{};

  static constexpr auto kFields = std::tuple{
      detail::field("stock_locate", 1, 2, &DirectListingPriceDiscovery::stock_locate),
      detail::field("tracking_number", 3, 2, &DirectListingPriceDiscovery::tracking_number),
      detail::field("timestamp", 5, 6, &DirectListingPriceDiscovery::timestamp),
      detail::field("stock", 11, 8, &DirectListingPriceDiscovery::stock),
      detail::field("open_eligibility_status", 19, 1,
                    &DirectListingPriceDiscovery::open_eligibility_status),
      detail::field("minimum_allowable_price", 20, 4,
                    &DirectListingPriceDiscovery::minimum_allowable_price),
      detail::field("maximum_allowable_price", 24, 4,
                    &DirectListingPriceDiscovery::maximum_allowable_price),
      detail::field("near_execution_price", 28, 4,
                    &DirectListingPriceDiscovery::near_execution_price),
      detail::field("near_execution_time", 32, 8,
                    &DirectListingPriceDiscovery::near_execution_time),
      detail::field("lower_price_range_collar", 40, 4,
                    &DirectListingPriceDiscovery::lower_price_range_collar),
      detail::field("upper_price_range_collar", 44, 4,
                    &DirectListingPriceDiscovery::upper_price_range_collar)};
};

template <class... Messages>
struct MessageList {
  static constexpr std::size_t kCount = sizeof...(Messages);
};

// Every message, in the order of the specification.
using AllMessages =
    MessageList<SystemEvent, StockDirectory, StockTradingAction, RegShoRestriction,
                MarketParticipantPosition, MwcbDeclineLevel, MwcbStatus, QuotingPeriodUpdate,
                LuldAuctionCollar, OperationalHalt, AddOrder, AddOrderWithMpid, OrderExecuted,
                OrderExecutedWithPrice, OrderCancel, OrderDelete, OrderReplace, Trade, CrossTrade,
                BrokenTrade, NetOrderImbalance, RetailPriceImprovement,
                DirectListingPriceDiscovery>;

namespace detail {

// How many bytes a member's type takes in the message as sent.
template <class Member>
constexpr bool size_fits(std::size_t size) {
  if constexpr (std::is_same_v<Member, std::uint64_t>) {
    return size == 8 || size == 6;  // 6 for timestamps
  } else {
    return size == sizeof(Member);
  }
}

// The fields follow each other without a gap, from the byte after the type to the last one.
template <class Message>
constexpr bool layout_is_complete() {
  return std::apply(
      []<class... Members>(const Field<Message, Members>&... fields) {
        std::size_t end = sizeof(Message::kType);
        const bool chained =
            ((fields.offset == end && size_fits<Members>(fields.size) && (end += fields.size)) &&
             ...);
        return chained && end == Message::kWireSize;
      },
      Message::kFields);
}

template <class... Messages>
constexpr bool every_layout_is_complete(MessageList<Messages...>) {
  return (layout_is_complete<Messages>() && ...);
}

}  // namespace detail

static_assert(AllMessages::kCount == 23);
static_assert(detail::every_layout_is_complete(AllMessages{}));

}  // namespace itch
