#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "itch/feed/decoder.hpp"
#include "itch/feed/reader.hpp"
#include "itch/feed/replay.hpp"
#include "wire.hpp"

namespace {

// The bytes below are typed from the field tables of the TotalView-ITCH 5.0 specification of
// 28 April 2023, one group for each field. Neighbouring fields have different values, so a field
// read from the wrong place gives a wrong value.

using Body = std::span<const std::byte>;

struct Refused {
  bool known_type;
  char type;
  std::vector<std::byte> body;
};

template <class List>
struct CallOf;
template <class... Messages>
struct CallOf<itch::MessageList<Messages...>> {
  using type = std::variant<Messages..., Refused>;
};

struct Recorder {
  template <class Message>
  void on(const Message& message, const itch::MessageContext& context) {
    calls.emplace_back(message);
    sequences.push_back(context.sequence);
  }
  void on_unknown(char type, Body body, const itch::MessageContext& context) {
    calls.emplace_back(Refused{false, type, {body.begin(), body.end()}});
    sequences.push_back(context.sequence);
  }
  void on_malformed(char type, Body body, const itch::MessageContext& context) {
    calls.emplace_back(Refused{true, type, {body.begin(), body.end()}});
    sequences.push_back(context.sequence);
  }
  std::vector<CallOf<itch::AllMessages>::type> calls;
  std::vector<std::uint64_t> sequences;
};

// Decodes one message and expects exactly one call, with a `Call`.
template <class Call>
Call decoded(Body body) {
  Recorder recorder;
  itch::feed::decode(body, itch::MessageContext{77}, recorder);
  if (recorder.calls.size() != 1 || !std::holds_alternative<Call>(recorder.calls[0])) {
    throw std::runtime_error("expected one call with the right kind of message");
  }
  EXPECT_EQ(recorder.sequences[0], 77U);
  return std::get<Call>(recorder.calls[0]);
}

template <class Message>
Message decoded(std::string_view typed) {
  return decoded<Message>(Body(wire(typed)));
}

TEST(Decoder, SystemEvent) {
  const auto m = decoded<itch::SystemEvent>("'S' 0000 0102 0A2D0EA39BA1 'Q'");
  EXPECT_EQ(m.stock_locate, 0);
  EXPECT_EQ(m.tracking_number, 0x0102);
  EXPECT_EQ(m.timestamp, 0x0A2D0EA39BA1U);
  EXPECT_EQ(m.event_code, 'Q');
}

TEST(Decoder, StockDirectory) {
  const auto m = decoded<itch::StockDirectory>(
      "'R' 1F2E 0304 0A5188705801 'ZVZZT   ' 'G' 'D' 00000064 'N' 'C' 'Z ' 'T' 'Y' 'n' '2' 'E' "
      "00000003 'I'");
  EXPECT_EQ(m.stock_locate, 0x1F2E);
  EXPECT_EQ(m.tracking_number, 0x0304);
  EXPECT_EQ(m.timestamp, 0x0A5188705801U);
  EXPECT_EQ(m.stock.view(), "ZVZZT");
  EXPECT_EQ(m.market_category, 'G');
  EXPECT_EQ(m.financial_status_indicator, 'D');
  EXPECT_EQ(m.round_lot_size, 100U);
  EXPECT_EQ(m.round_lots_only, 'N');
  EXPECT_EQ(m.issue_classification, 'C');
  EXPECT_EQ(m.issue_sub_type.view(), "Z");
  EXPECT_EQ(m.authenticity, 'T');
  EXPECT_EQ(m.short_sale_threshold_indicator, 'Y');
  EXPECT_EQ(m.ipo_flag, 'n');
  EXPECT_EQ(m.luld_reference_price_tier, '2');
  EXPECT_EQ(m.etp_flag, 'E');
  EXPECT_EQ(m.etp_leverage_factor, 3U);
  EXPECT_EQ(m.inverse_indicator, 'I');
}

TEST(Decoder, StockTradingAction) {
  const auto m =
      decoded<itch::StockTradingAction>("'H' 0011 0022 100000000033 'AAPL    ' 'P' 'r' 'LUDP'");
  EXPECT_EQ(m.stock_locate, 0x11);
  EXPECT_EQ(m.tracking_number, 0x22);
  EXPECT_EQ(m.timestamp, 0x100000000033U);
  EXPECT_EQ(m.stock.view(), "AAPL");
  EXPECT_EQ(m.trading_state, 'P');
  EXPECT_EQ(m.reserved, 'r');
  EXPECT_EQ(m.reason.view(), "LUDP");
}

TEST(Decoder, RegShoRestriction) {
  const auto m = decoded<itch::RegShoRestriction>("'Y' 0012 0023 100000000034 'BRK.B   ' '1'");
  EXPECT_EQ(m.stock_locate, 0x12);
  EXPECT_EQ(m.tracking_number, 0x23);
  EXPECT_EQ(m.timestamp, 0x100000000034U);
  EXPECT_EQ(m.stock.view(), "BRK.B");
  EXPECT_EQ(m.reg_sho_action, '1');
}

TEST(Decoder, MarketParticipantPosition) {
  const auto m = decoded<itch::MarketParticipantPosition>(
      "'L' 0013 0024 100000000035 'NITE' 'MSFT    ' 'Y' 'N' 'A'");
  EXPECT_EQ(m.stock_locate, 0x13);
  EXPECT_EQ(m.tracking_number, 0x24);
  EXPECT_EQ(m.timestamp, 0x100000000035U);
  EXPECT_EQ(m.mpid.view(), "NITE");
  EXPECT_EQ(m.stock.view(), "MSFT");
  EXPECT_EQ(m.primary_market_maker, 'Y');
  EXPECT_EQ(m.market_maker_mode, 'N');
  EXPECT_EQ(m.market_participant_state, 'A');
}

TEST(Decoder, MwcbDeclineLevelHasEightDecimals) {
  // 3000.12345678, 2800.5 and 2580.00000001 dollars.
  const auto m = decoded<itch::MwcbDeclineLevel>(
      "'V' 0000 0025 100000000036 00000045DA21194E 000000413447E080 0000003C11FF9401");
  EXPECT_EQ(m.stock_locate, 0);
  EXPECT_EQ(m.tracking_number, 0x25);
  EXPECT_EQ(m.timestamp, 0x100000000036U);
  EXPECT_EQ(m.level_1.raw, 300'012'345'678U);
  EXPECT_EQ(m.level_2.raw, 280'050'000'000U);
  EXPECT_EQ(m.level_3.raw, 258'000'000'001U);
  EXPECT_EQ(to_string(m.level_1), "3000.12345678");
}

TEST(Decoder, MwcbStatus) {
  const auto m = decoded<itch::MwcbStatus>("'W' 0000 0026 100000000037 '2'");
  EXPECT_EQ(m.stock_locate, 0);
  EXPECT_EQ(m.tracking_number, 0x26);
  EXPECT_EQ(m.timestamp, 0x100000000037U);
  EXPECT_EQ(m.breached_level, '2');
}

TEST(Decoder, QuotingPeriodUpdate) {
  // 10:50:00 is 39,000 seconds after midnight. The price is 17.5000.
  const auto m = decoded<itch::QuotingPeriodUpdate>(
      "'K' 0000 0027 100000000038 'NEWCO   ' 00009858 'A' 0002AB98");
  EXPECT_EQ(m.stock_locate, 0);
  EXPECT_EQ(m.tracking_number, 0x27);
  EXPECT_EQ(m.timestamp, 0x100000000038U);
  EXPECT_EQ(m.stock.view(), "NEWCO");
  EXPECT_EQ(m.ipo_quotation_release_time, 39'000U);
  EXPECT_EQ(m.ipo_quotation_release_qualifier, 'A');
  EXPECT_EQ(m.ipo_price.raw, 175'000U);
}

TEST(Decoder, LuldAuctionCollar) {
  // 10.0000, between 9.5000 and 10.5000.
  const auto m = decoded<itch::LuldAuctionCollar>(
      "'J' 0014 0028 100000000039 'HALTD   ' 000186A0 00019A28 00017318 00000002");
  EXPECT_EQ(m.stock_locate, 0x14);
  EXPECT_EQ(m.tracking_number, 0x28);
  EXPECT_EQ(m.timestamp, 0x100000000039U);
  EXPECT_EQ(m.stock.view(), "HALTD");
  EXPECT_EQ(m.auction_collar_reference_price.raw, 100'000U);
  EXPECT_EQ(m.upper_auction_collar_price.raw, 105'000U);
  EXPECT_EQ(m.lower_auction_collar_price.raw, 95'000U);
  EXPECT_EQ(m.auction_collar_extension, 2U);
}

TEST(Decoder, OperationalHalt) {
  const auto m = decoded<itch::OperationalHalt>("'h' 0015 0029 10000000003A 'INTC    ' 'X' 'T'");
  EXPECT_EQ(m.stock_locate, 0x15);
  EXPECT_EQ(m.tracking_number, 0x29);
  EXPECT_EQ(m.timestamp, 0x10000000003AU);
  EXPECT_EQ(m.stock.view(), "INTC");
  EXPECT_EQ(m.market_code, 'X');
  EXPECT_EQ(m.operational_halt_action, 'T');
}

TEST(Decoder, AddOrder) {
  const auto m = decoded<itch::AddOrder>(
      "'A' 0016 002A 10000000003B 0102030405060708 'B' 0000012C 'AAPL    ' 0012D644");
  EXPECT_EQ(m.stock_locate, 0x16);
  EXPECT_EQ(m.tracking_number, 0x2A);
  EXPECT_EQ(m.timestamp, 0x10000000003BU);
  EXPECT_EQ(m.order_reference_number, 0x0102030405060708U);
  EXPECT_EQ(m.buy_sell_indicator, 'B');
  EXPECT_EQ(m.shares, 300U);
  EXPECT_EQ(m.stock.view(), "AAPL");
  EXPECT_EQ(m.price.raw, 1'234'500U);
}

TEST(Decoder, AddOrderWithMpid) {
  const auto m = decoded<itch::AddOrderWithMpid>(
      "'F' 0017 002B 10000000003C 1112131415161718 'S' 00000190 'MSFT    ' 0018CBA8 'GSCO'");
  EXPECT_EQ(m.stock_locate, 0x17);
  EXPECT_EQ(m.tracking_number, 0x2B);
  EXPECT_EQ(m.timestamp, 0x10000000003CU);
  EXPECT_EQ(m.order_reference_number, 0x1112131415161718U);
  EXPECT_EQ(m.buy_sell_indicator, 'S');
  EXPECT_EQ(m.shares, 400U);
  EXPECT_EQ(m.stock.view(), "MSFT");
  EXPECT_EQ(m.price.raw, 1'625'000U);
  EXPECT_EQ(m.attribution.view(), "GSCO");
}

TEST(Decoder, OrderExecuted) {
  const auto m = decoded<itch::OrderExecuted>(
      "'E' 0018 002C 10000000003D 2122232425262728 000001F4 3132333435363738");
  EXPECT_EQ(m.stock_locate, 0x18);
  EXPECT_EQ(m.tracking_number, 0x2C);
  EXPECT_EQ(m.timestamp, 0x10000000003DU);
  EXPECT_EQ(m.order_reference_number, 0x2122232425262728U);
  EXPECT_EQ(m.executed_shares, 500U);
  EXPECT_EQ(m.match_number, 0x3132333435363738U);
}

TEST(Decoder, OrderExecutedWithPrice) {
  const auto m = decoded<itch::OrderExecutedWithPrice>(
      "'C' 0019 002D 10000000003E 4142434445464748 00000258 5152535455565758 'N' 000F4240");
  EXPECT_EQ(m.stock_locate, 0x19);
  EXPECT_EQ(m.tracking_number, 0x2D);
  EXPECT_EQ(m.timestamp, 0x10000000003EU);
  EXPECT_EQ(m.order_reference_number, 0x4142434445464748U);
  EXPECT_EQ(m.executed_shares, 600U);
  EXPECT_EQ(m.match_number, 0x5152535455565758U);
  EXPECT_EQ(m.printable, 'N');
  EXPECT_EQ(m.execution_price.raw, 1'000'000U);
}

TEST(Decoder, OrderCancel) {
  const auto m = decoded<itch::OrderCancel>("'X' 001A 002E 10000000003F 6162636465666768 000002BC");
  EXPECT_EQ(m.stock_locate, 0x1A);
  EXPECT_EQ(m.tracking_number, 0x2E);
  EXPECT_EQ(m.timestamp, 0x10000000003FU);
  EXPECT_EQ(m.order_reference_number, 0x6162636465666768U);
  EXPECT_EQ(m.cancelled_shares, 700U);
}

TEST(Decoder, OrderDelete) {
  const auto m = decoded<itch::OrderDelete>("'D' 001B 002F 100000000040 7172737475767778");
  EXPECT_EQ(m.stock_locate, 0x1B);
  EXPECT_EQ(m.tracking_number, 0x2F);
  EXPECT_EQ(m.timestamp, 0x100000000040U);
  EXPECT_EQ(m.order_reference_number, 0x7172737475767778U);
}

TEST(Decoder, OrderReplace) {
  const auto m = decoded<itch::OrderReplace>(
      "'U' 001C 0030 100000000041 8182838485868788 9192939495969798 00000320 00002710");
  EXPECT_EQ(m.stock_locate, 0x1C);
  EXPECT_EQ(m.tracking_number, 0x30);
  EXPECT_EQ(m.timestamp, 0x100000000041U);
  EXPECT_EQ(m.original_order_reference_number, 0x8182838485868788U);
  EXPECT_EQ(m.new_order_reference_number, 0x9192939495969798U);
  EXPECT_EQ(m.shares, 800U);
  EXPECT_EQ(m.price.raw, 10'000U);
}

TEST(Decoder, Trade) {
  const auto m = decoded<itch::Trade>(
      "'P' 001D 0031 100000000042 A1A2A3A4A5A6A7A8 'B' 00000384 'GOOG    ' 00CC16C0 "
      "B1B2B3B4B5B6B7B8");
  EXPECT_EQ(m.stock_locate, 0x1D);
  EXPECT_EQ(m.tracking_number, 0x31);
  EXPECT_EQ(m.timestamp, 0x100000000042U);
  EXPECT_EQ(m.order_reference_number, 0xA1A2A3A4A5A6A7A8U);
  EXPECT_EQ(m.buy_sell_indicator, 'B');
  EXPECT_EQ(m.shares, 900U);
  EXPECT_EQ(m.stock.view(), "GOOG");
  EXPECT_EQ(m.price.raw, 13'375'168U);
  EXPECT_EQ(m.match_number, 0xB1B2B3B4B5B6B7B8U);
}

TEST(Decoder, CrossTradeHasEightByteShares) {
  const auto m = decoded<itch::CrossTrade>(
      "'Q' 001E 0032 100000000043 0000000123456789 'SPY     ' 00311AA8 C1C2C3C4C5C6C7C8 'O'");
  EXPECT_EQ(m.stock_locate, 0x1E);
  EXPECT_EQ(m.tracking_number, 0x32);
  EXPECT_EQ(m.timestamp, 0x100000000043U);
  EXPECT_EQ(m.shares, 0x123456789U);
  EXPECT_EQ(m.stock.view(), "SPY");
  EXPECT_EQ(m.cross_price.raw, 3'218'088U);
  EXPECT_EQ(m.match_number, 0xC1C2C3C4C5C6C7C8U);
  EXPECT_EQ(m.cross_type, 'O');
}

TEST(Decoder, BrokenTrade) {
  const auto m = decoded<itch::BrokenTrade>("'B' 001F 0033 100000000044 D1D2D3D4D5D6D7D8");
  EXPECT_EQ(m.stock_locate, 0x1F);
  EXPECT_EQ(m.tracking_number, 0x33);
  EXPECT_EQ(m.timestamp, 0x100000000044U);
  EXPECT_EQ(m.match_number, 0xD1D2D3D4D5D6D7D8U);
}

TEST(Decoder, NetOrderImbalance) {
  const auto m = decoded<itch::NetOrderImbalance>(
      "'I' 0020 0034 100000000045 0000000200000001 0000000300000002 'S' 'TSLA    ' 00000BB8 "
      "00000FA0 00001388 'C' 'L'");
  EXPECT_EQ(m.stock_locate, 0x20);
  EXPECT_EQ(m.tracking_number, 0x34);
  EXPECT_EQ(m.timestamp, 0x100000000045U);
  EXPECT_EQ(m.paired_shares, 0x200000001U);
  EXPECT_EQ(m.imbalance_shares, 0x300000002U);
  EXPECT_EQ(m.imbalance_direction, 'S');
  EXPECT_EQ(m.stock.view(), "TSLA");
  EXPECT_EQ(m.far_price.raw, 3'000U);
  EXPECT_EQ(m.near_price.raw, 4'000U);
  EXPECT_EQ(m.current_reference_price.raw, 5'000U);
  EXPECT_EQ(m.cross_type, 'C');
  EXPECT_EQ(m.price_variation_indicator, 'L');
}

TEST(Decoder, RetailPriceImprovement) {
  const auto m = decoded<itch::RetailPriceImprovement>("'N' 0021 0035 100000000046 'QQQ     ' 'A'");
  EXPECT_EQ(m.stock_locate, 0x21);
  EXPECT_EQ(m.tracking_number, 0x35);
  EXPECT_EQ(m.timestamp, 0x100000000046U);
  EXPECT_EQ(m.stock.view(), "QQQ");
  EXPECT_EQ(m.interest_flag, 'A');
}

TEST(Decoder, DirectListingPriceDiscovery) {
  const auto m = decoded<itch::DirectListingPriceDiscovery>(
      "'O' 0022 0036 100000000047 'DLCR    ' 'Y' 00001770 00001B58 00001F40 E1E2E3E4E5E6E7E8 "
      "00002328 00002AF8");
  EXPECT_EQ(m.stock_locate, 0x22);
  EXPECT_EQ(m.tracking_number, 0x36);
  EXPECT_EQ(m.timestamp, 0x100000000047U);
  EXPECT_EQ(m.stock.view(), "DLCR");
  EXPECT_EQ(m.open_eligibility_status, 'Y');
  EXPECT_EQ(m.minimum_allowable_price.raw, 6'000U);
  EXPECT_EQ(m.maximum_allowable_price.raw, 7'000U);
  EXPECT_EQ(m.near_execution_price.raw, 8'000U);
  EXPECT_EQ(m.near_execution_time, 0xE1E2E3E4E5E6E7E8U);
  EXPECT_EQ(m.lower_price_range_collar.raw, 9'000U);
  EXPECT_EQ(m.upper_price_range_collar.raw, 11'000U);
}

TEST(Decoder, PriceIsFixedPoint4DecimalsNotFloat) {
  // 0.1 has no exact floating-point value, and 200,000.0000 is the highest price in the feed.
  const auto price_of = [](const std::string& price) {
    return decoded<itch::OrderReplace>(
               "'U' 0001 0000 000000000001 0000000000000001 0000000000000002 00000064" + price)
        .price;
  };
  static_assert(std::is_same_v<decltype(itch::OrderReplace::price.raw), std::uint32_t>);
  EXPECT_EQ(price_of("000003E8").raw, 1'000U);
  EXPECT_EQ(to_string(price_of("000003E8")), "0.1000");
  EXPECT_EQ(price_of("00000001").raw, 1U);
  EXPECT_EQ(to_string(price_of("00000001")), "0.0001");
  EXPECT_EQ(price_of("77359400").raw, 2'000'000'000U);
  EXPECT_EQ(to_string(price_of("77359400")), "200000.0000");
  // Above the largest signed number.
  EXPECT_EQ(price_of("FFFFFFFF").raw, 4'294'967'295U);
}

// The size of every message in the specification.
struct TypeAndSize {
  char type;
  std::size_t size;
};
constexpr TypeAndSize kSizes[] = {{'S', 12}, {'R', 39}, {'H', 25}, {'Y', 20}, {'L', 26}, {'V', 35},
                                  {'W', 12}, {'K', 28}, {'J', 35}, {'h', 21}, {'A', 36}, {'F', 40},
                                  {'E', 31}, {'C', 36}, {'X', 23}, {'D', 19}, {'U', 35}, {'P', 44},
                                  {'Q', 40}, {'B', 19}, {'I', 50}, {'N', 20}, {'O', 48}};
static_assert(std::size(kSizes) == 23);

TEST(Decoder, EveryOtherLengthOfAKnownTypeIsMalformed) {
  for (const TypeAndSize& known : kSizes) {
    for (std::size_t length = 1; length <= known.size + 2; ++length) {
      SCOPED_TRACE(std::string("type ") + known.type + ", length " + std::to_string(length));
      // Allocated with exactly this size, so AddressSanitizer sees any read past the end.
      std::vector<std::byte> body(length, std::byte{0x2A});
      body[0] = static_cast<std::byte>(known.type);
      if (length == known.size) {
        Recorder recorder;
        itch::feed::decode(body, itch::MessageContext{1}, recorder);
        ASSERT_EQ(recorder.calls.size(), 1U);
        EXPECT_FALSE(std::holds_alternative<Refused>(recorder.calls[0]));
        continue;
      }
      const auto refused = decoded<Refused>(Body(body));
      EXPECT_TRUE(refused.known_type);
      EXPECT_EQ(refused.type, known.type);
      EXPECT_EQ(refused.body, body);
    }
  }
}

TEST(Decoder, EveryOtherTypeIsUnknown) {
  int unknown = 0;
  for (int value = 0; value < 256; ++value) {
    const char type = static_cast<char>(value);
    if (std::ranges::any_of(kSizes, [&](const TypeAndSize& known) { return known.type == type; })) {
      continue;
    }
    SCOPED_TRACE(value);
    std::vector<std::byte> body(12, std::byte{0x2A});
    body[0] = static_cast<std::byte>(value);
    const auto refused = decoded<Refused>(Body(body));
    EXPECT_FALSE(refused.known_type);
    EXPECT_EQ(refused.type, type);
    EXPECT_EQ(refused.body, body);
    ++unknown;
  }
  EXPECT_EQ(unknown, 256 - 23);
}

TEST(Decoder, UnknownTypeSkippedByLength) {
  std::vector<std::byte> stream;
  append_message(stream, wire("'D' 0001 0000 000000000001 0000000000000007"));
  // Looks like a delete message from its second byte on. Only the length says where it ends.
  const auto unknown = wire("'z' 0013 'D' 0001 0000 000000000001 0000000000000008");
  append_message(stream, unknown);
  append_message(stream, wire("'D' 0001 0000 000000000002 0000000000000009"));

  itch::feed::Reader reader(std::make_unique<itch::feed::MemorySource>(stream));
  Recorder recorder;
  const itch::feed::StreamReport& report = itch::feed::replay(reader, recorder);

  ASSERT_EQ(recorder.calls.size(), 3U);
  EXPECT_EQ(std::get<itch::OrderDelete>(recorder.calls[0]).order_reference_number, 7U);
  EXPECT_EQ(std::get<Refused>(recorder.calls[1]).type, 'z');
  EXPECT_FALSE(std::get<Refused>(recorder.calls[1]).known_type);
  EXPECT_EQ(std::get<Refused>(recorder.calls[1]).body, unknown);
  EXPECT_EQ(std::get<itch::OrderDelete>(recorder.calls[2]).order_reference_number, 9U);
  EXPECT_EQ(recorder.sequences, (std::vector<std::uint64_t>{1, 2, 3}));
  EXPECT_EQ(report.messages, 3U);
  EXPECT_EQ(report.end, itch::feed::StreamEnd::kComplete);
}

}  // namespace
