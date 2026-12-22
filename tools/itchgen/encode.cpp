#include "itchgen/encode.hpp"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

namespace itchgen {
namespace {

constexpr std::uint64_t kLargestTimestamp = (std::uint64_t{1} << 48) - 1;

// Builds one message field by field. All numbers go out most significant byte first.
class Message {
 public:
  // Every message starts with these: type, stock locate, tracking number and timestamp.
  template <class Struct>
  explicit Message(const Struct& message) {
    if (message.timestamp > kLargestTimestamp) {
      throw std::out_of_range("timestamp " + std::to_string(message.timestamp) +
                              " doesn't fit in 6 bytes");
    }
    bytes_.reserve(Struct::kWireSize);
    character(Struct::kType);
    number(message.stock_locate, 2);
    number(message.tracking_number, 2);
    number(message.timestamp, 6);
  }

  Message& character(char value) {
    bytes_.push_back(static_cast<std::byte>(value));
    return *this;
  }

  template <std::size_t N>
  Message& text(const itch::Alpha<N>& value) {
    for (const char c : value.raw) {
      character(c);
    }
    return *this;
  }

  Message& u32(std::uint32_t value) { return number(value, 4); }
  Message& u64(std::uint64_t value) { return number(value, 8); }
  Message& price(itch::Price4 value) { return number(value.raw, 4); }
  Message& price(itch::Price8 value) { return number(value.raw, 8); }

  Bytes done() { return std::move(bytes_); }

 private:
  Message& number(std::uint64_t value, int size) {
    for (int shift = 8 * (size - 1); shift >= 0; shift -= 8) {
      bytes_.push_back(static_cast<std::byte>((value >> shift) & 0xFF));
    }
    return *this;
  }

  Bytes bytes_;
};

}  // namespace

// In the order of the specification: section 1.1 to 1.8.

Bytes encode(const itch::SystemEvent& m) { return Message(m).character(m.event_code).done(); }

Bytes encode(const itch::StockDirectory& m) {
  return Message(m)
      .text(m.stock)
      .character(m.market_category)
      .character(m.financial_status_indicator)
      .u32(m.round_lot_size)
      .character(m.round_lots_only)
      .character(m.issue_classification)
      .text(m.issue_sub_type)
      .character(m.authenticity)
      .character(m.short_sale_threshold_indicator)
      .character(m.ipo_flag)
      .character(m.luld_reference_price_tier)
      .character(m.etp_flag)
      .u32(m.etp_leverage_factor)
      .character(m.inverse_indicator)
      .done();
}

Bytes encode(const itch::StockTradingAction& m) {
  return Message(m)
      .text(m.stock)
      .character(m.trading_state)
      .character(m.reserved)
      .text(m.reason)
      .done();
}

Bytes encode(const itch::RegShoRestriction& m) {
  return Message(m).text(m.stock).character(m.reg_sho_action).done();
}

Bytes encode(const itch::MarketParticipantPosition& m) {
  return Message(m)
      .text(m.mpid)
      .text(m.stock)
      .character(m.primary_market_maker)
      .character(m.market_maker_mode)
      .character(m.market_participant_state)
      .done();
}

Bytes encode(const itch::MwcbDeclineLevel& m) {
  return Message(m).price(m.level_1).price(m.level_2).price(m.level_3).done();
}

Bytes encode(const itch::MwcbStatus& m) { return Message(m).character(m.breached_level).done(); }

Bytes encode(const itch::QuotingPeriodUpdate& m) {
  return Message(m)
      .text(m.stock)
      .u32(m.ipo_quotation_release_time)
      .character(m.ipo_quotation_release_qualifier)
      .price(m.ipo_price)
      .done();
}

Bytes encode(const itch::LuldAuctionCollar& m) {
  return Message(m)
      .text(m.stock)
      .price(m.auction_collar_reference_price)
      .price(m.upper_auction_collar_price)
      .price(m.lower_auction_collar_price)
      .u32(m.auction_collar_extension)
      .done();
}

Bytes encode(const itch::OperationalHalt& m) {
  return Message(m)
      .text(m.stock)
      .character(m.market_code)
      .character(m.operational_halt_action)
      .done();
}

Bytes encode(const itch::AddOrder& m) {
  return Message(m)
      .u64(m.order_reference_number)
      .character(m.buy_sell_indicator)
      .u32(m.shares)
      .text(m.stock)
      .price(m.price)
      .done();
}

Bytes encode(const itch::AddOrderWithMpid& m) {
  return Message(m)
      .u64(m.order_reference_number)
      .character(m.buy_sell_indicator)
      .u32(m.shares)
      .text(m.stock)
      .price(m.price)
      .text(m.attribution)
      .done();
}

Bytes encode(const itch::OrderExecuted& m) {
  return Message(m).u64(m.order_reference_number).u32(m.executed_shares).u64(m.match_number).done();
}

Bytes encode(const itch::OrderExecutedWithPrice& m) {
  return Message(m)
      .u64(m.order_reference_number)
      .u32(m.executed_shares)
      .u64(m.match_number)
      .character(m.printable)
      .price(m.execution_price)
      .done();
}

Bytes encode(const itch::OrderCancel& m) {
  return Message(m).u64(m.order_reference_number).u32(m.cancelled_shares).done();
}

Bytes encode(const itch::OrderDelete& m) { return Message(m).u64(m.order_reference_number).done(); }

Bytes encode(const itch::OrderReplace& m) {
  return Message(m)
      .u64(m.original_order_reference_number)
      .u64(m.new_order_reference_number)
      .u32(m.shares)
      .price(m.price)
      .done();
}

Bytes encode(const itch::Trade& m) {
  return Message(m)
      .u64(m.order_reference_number)
      .character(m.buy_sell_indicator)
      .u32(m.shares)
      .text(m.stock)
      .price(m.price)
      .u64(m.match_number)
      .done();
}

Bytes encode(const itch::CrossTrade& m) {
  return Message(m)
      .u64(m.shares)
      .text(m.stock)
      .price(m.cross_price)
      .u64(m.match_number)
      .character(m.cross_type)
      .done();
}

Bytes encode(const itch::BrokenTrade& m) { return Message(m).u64(m.match_number).done(); }

Bytes encode(const itch::NetOrderImbalance& m) {
  return Message(m)
      .u64(m.paired_shares)
      .u64(m.imbalance_shares)
      .character(m.imbalance_direction)
      .text(m.stock)
      .price(m.far_price)
      .price(m.near_price)
      .price(m.current_reference_price)
      .character(m.cross_type)
      .character(m.price_variation_indicator)
      .done();
}

Bytes encode(const itch::RetailPriceImprovement& m) {
  return Message(m).text(m.stock).character(m.interest_flag).done();
}

Bytes encode(const itch::DirectListingPriceDiscovery& m) {
  return Message(m)
      .text(m.stock)
      .character(m.open_eligibility_status)
      .price(m.minimum_allowable_price)
      .price(m.maximum_allowable_price)
      .price(m.near_execution_price)
      .u64(m.near_execution_time)
      .price(m.lower_price_range_collar)
      .price(m.upper_price_range_collar)
      .done();
}

void append_bytes(Bytes& stream, std::span<const std::byte> message) {
  if (message.size() > 0xFFFF) {
    throw std::length_error("a message of " + std::to_string(message.size()) +
                            " bytes doesn't fit behind a 2-byte length");
  }
  stream.push_back(static_cast<std::byte>(message.size() >> 8));
  stream.push_back(static_cast<std::byte>(message.size() & 0xFF));
  stream.insert(stream.end(), message.begin(), message.end());
}

}  // namespace itchgen
