#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>

#include "itch/messages.hpp"
#include "itchgen/encode.hpp"

// The expected bytes are typed by hand from the field tables of the TotalView-ITCH 5.0
// specification of 28 April 2023. Each line is one field, in the order of the table, with the value
// it stands for. Every number is converted to hexadecimal by hand, and every letter is written as
// its ASCII code: space 20, 0 30, 1 31, 2 32, 3 33, A 41, B 42, C 43, D 44, E 45, H 48, I 49,
// L 4C, N 4E, O 4F, P 50, Q 51, S 53, T 54, W 57, X 58, Y 59, Z 5A, h 68.

namespace {

using itchgen::Bytes;
using itchgen::encode;

// "41 0b" -> {0x41, 0x0B}.
Bytes hex(std::initializer_list<std::string_view> lines) {
  Bytes bytes;
  int high = -1;
  for (const std::string_view line : lines) {
    for (const char c : line) {
      if (c == ' ') {
        continue;
      }
      const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
      if (digit < 0) {
        ADD_FAILURE() << "not a hexadecimal digit: " << c;
        return {};
      }
      if (high < 0) {
        high = digit;
      } else {
        bytes.push_back(static_cast<std::byte>(high * 16 + digit));
        high = -1;
      }
    }
  }
  EXPECT_EQ(high, -1) << "a byte is missing a digit";
  return bytes;
}

template <std::size_t N>
itch::Alpha<N> alpha(std::string_view text) {
  itch::Alpha<N> out;
  out.raw.fill(' ');
  EXPECT_LE(text.size(), N);
  text.copy(out.raw.data(), N);
  return out;
}

// The same locate, tracking number and time in every message, so each test reads the same way:
// locate 513 = 0x0201, tracking number 1027 = 0x0403, and
// 09:30:00 = 34,200,000,000,000 ns = 0x1F1ACED9F000.
template <class Message>
Message with_header() {
  Message message;
  message.stock_locate = 513;
  message.tracking_number = 1027;
  message.timestamp = 34'200'000'000'000;
  return message;
}

#define HEADER_BYTES "02 01", "04 03", "1F 1A CE D9 F0 00"

TEST(Encode, SystemEvent) {
  auto message = with_header<itch::SystemEvent>();
  message.event_code = 'Q';
  EXPECT_EQ(encode(message), hex({"53",                   // S
                                  HEADER_BYTES, "51"}));  // event code Q
}

TEST(Encode, StockDirectory) {
  auto message = with_header<itch::StockDirectory>();
  message.stock = alpha<8>("ABC");
  message.market_category = 'Q';
  message.financial_status_indicator = 'N';
  message.round_lot_size = 100;
  message.round_lots_only = 'N';
  message.issue_classification = 'C';
  message.issue_sub_type = alpha<2>("Z");
  message.authenticity = 'P';
  message.short_sale_threshold_indicator = 'N';
  message.ipo_flag = ' ';
  message.luld_reference_price_tier = '1';
  message.etp_flag = 'Y';
  message.etp_leverage_factor = 3;
  message.inverse_indicator = 'N';
  EXPECT_EQ(encode(message), hex({"52",  // R
                                  HEADER_BYTES,
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "51",                       // market category Q
                                  "4E",                       // financial status N
                                  "00 00 00 64",              // round lot size 100
                                  "4E",                       // round lots only N
                                  "43",                       // issue classification C
                                  "5A 20",                    // issue sub-type Z
                                  "50",                       // authenticity P
                                  "4E",                       // short sale threshold N
                                  "20",                       // IPO flag, not available
                                  "31",                       // LULD tier 1
                                  "59",                       // ETP flag Y
                                  "00 00 00 03",              // leverage factor 3
                                  "4E"}));                    // inverse N
}

TEST(Encode, StockTradingAction) {
  auto message = with_header<itch::StockTradingAction>();
  message.stock = alpha<8>("ABCDEFGH");
  message.trading_state = 'H';
  message.reserved = ' ';
  message.reason = alpha<4>("T1");
  EXPECT_EQ(encode(message), hex({"48",  // H
                                  HEADER_BYTES,
                                  "41 42 43 44 45 46 47 48",  // stock ABCDEFGH
                                  "48",                       // trading state H
                                  "20",                       // reserved
                                  "54 31 20 20"}));           // reason T1
}

TEST(Encode, RegShoRestriction) {
  auto message = with_header<itch::RegShoRestriction>();
  message.stock = alpha<8>("ABC");
  message.reg_sho_action = '2';
  EXPECT_EQ(encode(message), hex({"59",  // Y
                                  HEADER_BYTES,
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "32"}));                    // action 2
}

TEST(Encode, MarketParticipantPosition) {
  auto message = with_header<itch::MarketParticipantPosition>();
  message.mpid = alpha<4>("NSDQ");
  message.stock = alpha<8>("ABC");
  message.primary_market_maker = 'Y';
  message.market_maker_mode = 'P';
  message.market_participant_state = 'A';
  EXPECT_EQ(encode(message), hex({"4C",  // L
                                  HEADER_BYTES,
                                  "4E 53 44 51",              // MPID NSDQ
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "59",                       // primary market maker Y
                                  "50",                       // mode P
                                  "41"}));                    // state A
}

TEST(Encode, MwcbDeclineLevel) {
  auto message = with_header<itch::MwcbDeclineLevel>();
  // Price(8). 1.00000000 = 100,000,000 = 0x05F5E100. 2.00000000 = 0x0BEBC200.
  // The third is the eight bytes 1 to 8, to show their order.
  message.level_1 = {100'000'000};
  message.level_2 = {200'000'000};
  message.level_3 = {0x0102030405060708};
  EXPECT_EQ(encode(message), hex({"56",  // V
                                  HEADER_BYTES,
                                  "00 00 00 00 05 F5 E1 00",     // level 1
                                  "00 00 00 00 0B EB C2 00",     // level 2
                                  "01 02 03 04 05 06 07 08"}));  // level 3
}

TEST(Encode, MwcbStatus) {
  auto message = with_header<itch::MwcbStatus>();
  message.breached_level = '2';
  EXPECT_EQ(encode(message), hex({"57",                   // W
                                  HEADER_BYTES, "32"}));  // level 2
}

TEST(Encode, QuotingPeriodUpdate) {
  auto message = with_header<itch::QuotingPeriodUpdate>();
  message.stock = alpha<8>("NEWCO");
  message.ipo_quotation_release_time = 36'000;  // 10:00:00 = 0x8CA0
  message.ipo_quotation_release_qualifier = 'A';
  message.ipo_price = {250'000};         // 25.0000 = 0x0003D090
  EXPECT_EQ(encode(message), hex({"4B",  // K
                                  HEADER_BYTES,
                                  "4E 45 57 43 4F 20 20 20",  // stock NEWCO
                                  "00 00 8C A0",              // release time
                                  "41",                       // qualifier A
                                  "00 03 D0 90"}));           // IPO price
}

TEST(Encode, LuldAuctionCollar) {
  auto message = with_header<itch::LuldAuctionCollar>();
  message.stock = alpha<8>("ABC");
  message.auction_collar_reference_price = {100'000};  // 10.0000 = 0x000186A0
  message.upper_auction_collar_price = {110'000};      // 11.0000 = 0x0001ADB0
  message.lower_auction_collar_price = {90'000};       //  9.0000 = 0x00015F90
  message.auction_collar_extension = 2;
  EXPECT_EQ(encode(message), hex({"4A",  // J
                                  HEADER_BYTES,
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "00 01 86 A0",              // reference price
                                  "00 01 AD B0",              // upper collar
                                  "00 01 5F 90",              // lower collar
                                  "00 00 00 02"}));           // extensions
}

TEST(Encode, OperationalHalt) {
  auto message = with_header<itch::OperationalHalt>();
  message.stock = alpha<8>("ABC");
  message.market_code = 'B';
  message.operational_halt_action = 'H';
  EXPECT_EQ(encode(message), hex({"68",  // h, lower case
                                  HEADER_BYTES,
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "42",                       // market B
                                  "48"}));                    // halted H
}

TEST(Encode, AddOrder) {
  auto message = with_header<itch::AddOrder>();
  message.order_reference_number = 0x1112131415161718;
  message.buy_sell_indicator = 'B';
  message.shares = 100;
  message.stock = alpha<8>("ABC");
  message.price = {1'234'500};           // 123.4500 = 0x0012D644
  EXPECT_EQ(encode(message), hex({"41",  // A
                                  HEADER_BYTES,
                                  "11 12 13 14 15 16 17 18",  // order number
                                  "42",                       // buy
                                  "00 00 00 64",              // shares 100
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "00 12 D6 44"}));           // price
}

TEST(Encode, AddOrderWithMpid) {
  auto message = with_header<itch::AddOrderWithMpid>();
  message.order_reference_number = 0x1112131415161718;
  message.buy_sell_indicator = 'S';
  message.shares = 70'000;  // 0x00011170
  message.stock = alpha<8>("ABC");
  message.price = {1'234'500};
  message.attribution = alpha<4>("NSDQ");
  EXPECT_EQ(encode(message), hex({"46",  // F
                                  HEADER_BYTES,
                                  "11 12 13 14 15 16 17 18",  // order number
                                  "53",                       // sell
                                  "00 01 11 70",              // shares
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "00 12 D6 44",              // price
                                  "4E 53 44 51"}));           // attribution NSDQ
}

TEST(Encode, OrderExecuted) {
  auto message = with_header<itch::OrderExecuted>();
  message.order_reference_number = 0x1112131415161718;
  message.executed_shares = 25;
  message.match_number = 0x2122232425262728;
  EXPECT_EQ(encode(message), hex({"45",  // E
                                  HEADER_BYTES,
                                  "11 12 13 14 15 16 17 18",     // order number
                                  "00 00 00 19",                 // executed 25
                                  "21 22 23 24 25 26 27 28"}));  // match number
}

TEST(Encode, OrderExecutedWithPrice) {
  auto message = with_header<itch::OrderExecutedWithPrice>();
  message.order_reference_number = 0x1112131415161718;
  message.executed_shares = 25;
  message.match_number = 0x2122232425262728;
  message.printable = 'N';
  message.execution_price = {1'234'600};  // 123.4600 = 0x0012D6A8
  EXPECT_EQ(encode(message), hex({"43",   // C
                                  HEADER_BYTES,
                                  "11 12 13 14 15 16 17 18",  // order number
                                  "00 00 00 19",              // executed 25
                                  "21 22 23 24 25 26 27 28",  // match number
                                  "4E",                       // printable N
                                  "00 12 D6 A8"}));           // execution price
}

TEST(Encode, OrderCancel) {
  auto message = with_header<itch::OrderCancel>();
  message.order_reference_number = 0x1112131415161718;
  message.cancelled_shares = 40;
  EXPECT_EQ(encode(message), hex({"58",  // X
                                  HEADER_BYTES,
                                  "11 12 13 14 15 16 17 18",  // order number
                                  "00 00 00 28"}));           // cancelled 40
}

TEST(Encode, OrderDelete) {
  auto message = with_header<itch::OrderDelete>();
  message.order_reference_number = 0x1112131415161718;
  EXPECT_EQ(encode(message), hex({"44",                                        // D
                                  HEADER_BYTES, "11 12 13 14 15 16 17 18"}));  // order number
}

TEST(Encode, OrderReplace) {
  auto message = with_header<itch::OrderReplace>();
  message.original_order_reference_number = 0x1112131415161718;
  message.new_order_reference_number = 0x3132333435363738;
  message.shares = 300;                  // 0x012C
  message.price = {1'234'700};           // 123.4700 = 0x0012D70C
  EXPECT_EQ(encode(message), hex({"55",  // U
                                  HEADER_BYTES,
                                  "11 12 13 14 15 16 17 18",  // original order number
                                  "31 32 33 34 35 36 37 38",  // new order number
                                  "00 00 01 2C",              // shares 300
                                  "00 12 D7 0C"}));           // price
}

TEST(Encode, Trade) {
  auto message = with_header<itch::Trade>();
  message.order_reference_number = 0;
  message.buy_sell_indicator = 'B';
  message.shares = 500;  // 0x01F4
  message.stock = alpha<8>("ABC");
  message.price = {1'234'500};
  message.match_number = 0x2122232425262728;
  EXPECT_EQ(encode(message), hex({"50",  // P
                                  HEADER_BYTES,
                                  "00 00 00 00 00 00 00 00",     // order number, always 0
                                  "42",                          // B
                                  "00 00 01 F4",                 // shares 500
                                  "41 42 43 20 20 20 20 20",     // stock ABC
                                  "00 12 D6 44",                 // price
                                  "21 22 23 24 25 26 27 28"}));  // match number
}

TEST(Encode, CrossTrade) {
  auto message = with_header<itch::CrossTrade>();
  message.shares = 5'000'000'000;  // more than 4 bytes hold: 0x000000012A05F200
  message.stock = alpha<8>("ABC");
  message.cross_price = {1'234'500};
  message.match_number = 0x2122232425262728;
  message.cross_type = 'O';
  EXPECT_EQ(encode(message), hex({"51",  // Q
                                  HEADER_BYTES,
                                  "00 00 00 01 2A 05 F2 00",  // shares
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "00 12 D6 44",              // cross price
                                  "21 22 23 24 25 26 27 28",  // match number
                                  "4F"}));                    // opening cross O
}

TEST(Encode, BrokenTrade) {
  auto message = with_header<itch::BrokenTrade>();
  message.match_number = 0x2122232425262728;
  EXPECT_EQ(encode(message), hex({"42",                                        // B
                                  HEADER_BYTES, "21 22 23 24 25 26 27 28"}));  // match number
}

TEST(Encode, NetOrderImbalance) {
  auto message = with_header<itch::NetOrderImbalance>();
  message.paired_shares = 10'000;    // 0x2710
  message.imbalance_shares = 2'500;  // 0x09C4
  message.imbalance_direction = 'S';
  message.stock = alpha<8>("ABC");
  message.far_price = {100'000};               // 10.0000
  message.near_price = {110'000};              // 11.0000
  message.current_reference_price = {90'000};  //  9.0000
  message.cross_type = 'C';
  message.price_variation_indicator = 'L';
  EXPECT_EQ(encode(message), hex({"49",  // I
                                  HEADER_BYTES,
                                  "00 00 00 00 00 00 27 10",  // paired shares
                                  "00 00 00 00 00 00 09 C4",  // imbalance shares
                                  "53",                       // sell side
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "00 01 86 A0",              // far price
                                  "00 01 AD B0",              // near price
                                  "00 01 5F 90",              // reference price
                                  "43",                       // closing cross C
                                  "4C"}));                    // under 1%, L
}

TEST(Encode, RetailPriceImprovement) {
  auto message = with_header<itch::RetailPriceImprovement>();
  message.stock = alpha<8>("ABC");
  message.interest_flag = 'A';
  EXPECT_EQ(encode(message), hex({"4E",  // N
                                  HEADER_BYTES,
                                  "41 42 43 20 20 20 20 20",  // stock ABC
                                  "41"}));                    // both sides A
}

TEST(Encode, DirectListingPriceDiscovery) {
  auto message = with_header<itch::DirectListingPriceDiscovery>();
  message.stock = alpha<8>("NEWCO");
  message.open_eligibility_status = 'Y';
  message.minimum_allowable_price = {90'000};   //  9.0000
  message.maximum_allowable_price = {250'000};  // 25.0000
  message.near_execution_price = {100'000};     // 10.0000
  message.near_execution_time = 0x4142434445464748;
  message.lower_price_range_collar = {90'000};   //  9.0000
  message.upper_price_range_collar = {110'000};  // 11.0000
  EXPECT_EQ(encode(message), hex({"4F",          // O
                                  HEADER_BYTES,
                                  "4E 45 57 43 4F 20 20 20",  // stock NEWCO
                                  "59",                       // eligible Y
                                  "00 01 5F 90",              // minimum price
                                  "00 03 D0 90",              // maximum price
                                  "00 01 86 A0",              // near execution price
                                  "41 42 43 44 45 46 47 48",  // near execution time
                                  "00 01 5F 90",              // lower collar
                                  "00 01 AD B0"}));           // upper collar
}

// The timestamp has 6 bytes. 2^48 - 1 is the largest that fits.
TEST(Encode, RefusesATimestampThatDoesNotFit) {
  itch::OrderDelete message;
  message.timestamp = 0xFFFF'FFFF'FFFF;
  EXPECT_EQ(encode(message),
            hex({"44", "00 00", "00 00", "FF FF FF FF FF FF", "00 00 00 00 00 00 00 00"}));
  message.timestamp = 0x1'0000'0000'0000;
  EXPECT_THROW(encode(message), std::out_of_range);
}

TEST(Append, PutsTheLengthInFrontInTwoBytes) {
  auto event = with_header<itch::SystemEvent>();
  event.event_code = 'O';
  Bytes stream;
  itchgen::append(stream, event);
  itchgen::append_bytes(stream, hex({"7A 01 02"}));          // a type that doesn't exist
  itchgen::append_bytes(stream, {});                         // length 0
  EXPECT_EQ(stream, hex({"00 0C", "53", HEADER_BYTES, "4F",  // 12 bytes
                         "00 03", "7A 01 02",                // 3 bytes
                         "00 00"}));
}

TEST(Append, TheLongestMessageTheLengthCanSay) {
  Bytes stream;
  itchgen::append_bytes(stream, Bytes(65'535));
  ASSERT_EQ(stream.size(), 65'537U);
  EXPECT_EQ(stream[0], std::byte{0xFF});
  EXPECT_EQ(stream[1], std::byte{0xFF});
  EXPECT_THROW(itchgen::append_bytes(stream, Bytes(65'536)), std::length_error);
}

}  // namespace
