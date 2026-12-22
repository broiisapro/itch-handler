#include <gtest/gtest.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <string_view>

#include "itch/messages.hpp"
#include "itchgen/encode.hpp"
#include "itchgen/scenario.hpp"

// The expected streams are built from structs filled in by hand. test_encode.cpp checks what
// those turn into byte by byte.

namespace {

using itchgen::Bytes;
using itchgen::parse_scenario;
using itchgen::ScenarioError;

template <std::size_t N>
itch::Alpha<N> alpha(std::string_view text) {
  itch::Alpha<N> out;
  out.raw.fill(' ');
  text.copy(out.raw.data(), N);
  return out;
}

// One message of a scenario with the stock ABC at locate 7.
Bytes one(const std::string& message) {
  return parse_scenario("stocks: {ABC: 7}\nmessages:\n  - " + message + "\n");
}

template <class Message>
Bytes framed(const Message& message) {
  Bytes stream;
  itchgen::append(stream, message);
  return stream;
}

// 09:30:00 in nanoseconds since midnight.
constexpr itch::TimestampNs kOpen = 34'200'000'000'000;

TEST(Scenario, AnOrderWithReadableTimeAndPrice) {
  itch::AddOrder expected;
  expected.stock_locate = 7;
  expected.timestamp = kOpen + 1;
  expected.order_reference_number = 42;
  expected.buy_sell_indicator = 'B';
  expected.shares = 100;
  expected.stock = alpha<8>("ABC");
  expected.price = {1'234'500};
  EXPECT_EQ(one("{type: A, time: \"09:30:00.000000001\", stock: ABC, ref: 42, side: B, "
                "shares: 100, price: \"123.45\"}"),
            framed(expected));
}

TEST(Scenario, TimesAndPricesNeedNoQuotes) {
  itch::AddOrder expected;
  expected.stock_locate = 7;
  expected.timestamp = kOpen + 500'000'000;
  expected.order_reference_number = 1;
  expected.buy_sell_indicator = 'S';
  expected.shares = 5;
  expected.stock = alpha<8>("ABC");
  expected.price = {100'000};
  EXPECT_EQ(one("{type: A, time: 09:30:00.5, stock: ABC, ref: 1, side: S, shares: 5, price: 10}"),
            framed(expected));
}

TEST(Scenario, ShortAndLongNamesMeanTheSameField) {
  EXPECT_EQ(one("{type: E, stock: ABC, ref: 3, shares: 9, match: 4}"),
            one("{type: E, stock: ABC, order_reference_number: 3, executed_shares: 9, "
                "match_number: 4}"));
  itch::OrderCancel cancel;
  cancel.stock_locate = 7;
  cancel.order_reference_number = 3;
  cancel.cancelled_shares = 9;
  EXPECT_EQ(one("{type: X, stock: ABC, ref: 3, shares: 9}"), framed(cancel));

  itch::OrderReplace replace;
  replace.stock_locate = 7;
  replace.original_order_reference_number = 3;
  replace.new_order_reference_number = 8;
  replace.shares = 50;
  replace.price = {1};
  EXPECT_EQ(one("{type: U, stock: ABC, ref: 3, new_ref: 8, shares: 50, price: 0.0001}"),
            framed(replace));

  itch::OrderExecutedWithPrice executed;
  executed.stock_locate = 7;
  executed.order_reference_number = 3;
  executed.executed_shares = 2;
  executed.match_number = 4;
  executed.printable = 'N';
  executed.execution_price = {99'999};
  EXPECT_EQ(one("{type: C, stock: ABC, ref: 3, shares: 2, match: 4, printable: N, "
                "price: 9.9999}"),
            framed(executed));
}

TEST(Scenario, ATimeLeftOutStaysTheSame) {
  const Bytes stream = parse_scenario(
      "messages:\n"
      "  - {type: S, time: 09:30:00, event: Q}\n"
      "  - {type: S, event: M}\n");
  itch::SystemEvent event;
  event.timestamp = kOpen;
  event.event_code = 'Q';
  Bytes expected = framed(event);
  event.event_code = 'M';
  itchgen::append(expected, event);
  EXPECT_EQ(stream, expected);
}

// The stock directory has many fields that rarely matter. Letters left out are spaces.
TEST(Scenario, WhatIsLeftOutOfAStockDirectoryIsBlank) {
  itch::StockDirectory expected;
  expected.stock_locate = 7;
  expected.stock = alpha<8>("ABC");
  expected.issue_sub_type = alpha<2>("");
  EXPECT_EQ(one("{type: R, stock: ABC}"), framed(expected));
}

TEST(Scenario, EveryTypeCanBeWritten) {
  const std::string yaml = R"(
stocks: {ABC: 7}
messages:
  - {type: S, event: O}
  - {type: R, stock: ABC, market_category: Q, round_lot_size: 100, issue_sub_type: Z}
  - {type: H, stock: ABC, trading_state: T}
  - {type: "Y", stock: ABC, reg_sho_action: "0"}
  - {type: L, stock: ABC, mpid: NSDQ}
  - {type: V, level_1: 1.00000001, level_2: 2, level_3: 3}
  - {type: W, breached_level: 1}
  - {type: K, stock: ABC, ipo_quotation_release_time: "10:00:00",
     ipo_quotation_release_qualifier: A, ipo_price: 25}
  - {type: J, stock: ABC, auction_collar_reference_price: 10, upper_auction_collar_price: 11,
     lower_auction_collar_price: 9}
  - {type: h, stock: ABC, market_code: Q, operational_halt_action: H}
  - {type: A, stock: ABC, ref: 1, side: B, shares: 1, price: 1}
  - {type: F, stock: ABC, ref: 2, side: B, shares: 1, price: 1, attribution: NSDQ}
  - {type: E, stock: ABC, ref: 1, shares: 1, match: 1}
  - {type: C, stock: ABC, ref: 2, shares: 1, match: 2, printable: Y, price: 1}
  - {type: X, stock: ABC, ref: 1, shares: 1}
  - {type: D, stock: ABC, ref: 1}
  - {type: U, stock: ABC, ref: 1, new_ref: 3, shares: 1, price: 1}
  - {type: P, stock: ABC, shares: 1, price: 1, match: 3}
  - {type: Q, stock: ABC, shares: 5000000000, price: 1, match: 4, cross_type: O}
  - {type: B, stock: ABC, match: 4}
  - {type: I, stock: ABC, paired_shares: 1, imbalance_shares: 2, imbalance_direction: B,
     far_price: 1, near_price: 1, current_reference_price: 1, cross_type: O}
  - {type: "N", stock: ABC, interest_flag: A}
  - {type: O, stock: ABC, open_eligibility_status: Y, minimum_allowable_price: 1,
     maximum_allowable_price: 2, near_execution_price: 1, near_execution_time: 5,
     lower_price_range_collar: 1, upper_price_range_collar: 2}
)";
  const Bytes stream = parse_scenario(yaml);
  // The types in order, each behind its length. Sizes from the specification.
  const std::string types = "SRHYLVWKJhAFECXDUPQBINO";
  const std::initializer_list<std::size_t> sizes = {12, 39, 25, 20, 26, 35, 12, 28, 35, 21, 36, 40,
                                                    31, 36, 23, 19, 35, 44, 40, 19, 50, 20, 48};
  std::size_t at = 0;
  std::size_t index = 0;
  for (const std::size_t size : sizes) {
    ASSERT_GE(stream.size(), at + 2 + size);
    EXPECT_EQ(std::to_integer<std::size_t>(stream[at + 1]), size) << types[index];
    EXPECT_EQ(std::to_integer<char>(stream[at + 2]), types[index]);
    at += 2 + size;
    ++index;
  }
  EXPECT_EQ(at, stream.size());
}

TEST(Scenario, AStockNameDoesNotGiveIpoQuotingALocate) {
  itch::QuotingPeriodUpdate expected;
  expected.stock = alpha<8>("ABC");
  expected.ipo_quotation_release_qualifier = 'C';
  EXPECT_EQ(one("{type: K, stock: ABC, ipo_quotation_release_time: 0, "
                "ipo_quotation_release_qualifier: C, ipo_price: 0}"),
            framed(expected));
}

TEST(Scenario, LocateByNumberWins) {
  itch::OrderDelete expected;
  expected.stock_locate = 9;
  expected.order_reference_number = 1;
  EXPECT_EQ(one("{type: D, stock: ABC, locate: 9, ref: 1}"), framed(expected));
  EXPECT_EQ(one("{type: D, locate: 9, ref: 1}"), framed(expected));
}

TEST(Scenario, AWrongLengthCutsOrPadsWithZeros) {
  Bytes whole = itchgen::encode([] {
    itch::OrderDelete message;
    message.stock_locate = 7;
    message.order_reference_number = 5;
    return message;
  }());

  Bytes shorter(whole.begin(), whole.end() - 1);
  Bytes expected;
  itchgen::append_bytes(expected, shorter);
  EXPECT_EQ(one("{type: D, stock: ABC, ref: 5, length: 18}"), expected);

  Bytes longer = whole;
  longer.push_back(std::byte{0});
  longer.push_back(std::byte{0});
  expected.clear();
  itchgen::append_bytes(expected, longer);
  EXPECT_EQ(one("{type: D, stock: ABC, ref: 5, length: 21}"), expected);
}

TEST(Scenario, RawBytes) {
  const Bytes expected = {std::byte{0},    std::byte{3}, std::byte{'z'}, std::byte{0x0A},
                          std::byte{0xFF}, std::byte{0}, std::byte{0}};
  EXPECT_EQ(parse_scenario("messages:\n  - raw: \"7A 0a FF\"\n  - raw: \"\"\n"), expected);
}

TEST(Scenario, AnEmptyListIsAnEmptyStream) {
  EXPECT_TRUE(parse_scenario("messages: []\n").empty());
}

TEST(Scenario, TheLargestValuesFit) {
  EXPECT_NO_THROW(
      one("{type: A, time: 23:59:59.999999999, stock: ABC, "
          "ref: 18446744073709551615, side: B, shares: 4294967295, "
          "price: 429496.7295}"));
  EXPECT_NO_THROW(one("{type: V, level_1: 184467440737.09551615, level_2: 0, level_3: 0}"));
}

struct Mistake {
  const char* name;
  const char* message;  // goes on line 4 of the scenario
  const char* says;     // part of the error text
};

class ScenarioMistake : public testing::TestWithParam<Mistake> {};

TEST_P(ScenarioMistake, IsReportedWithItsLine) {
  const std::string yaml = std::string("stocks: {ABC: 7}\nmessages:\n  - {type: S, event: O}\n") +
                           "  - " + GetParam().message + "\n";
  try {
    parse_scenario(yaml, "day.yaml");
    FAIL() << "accepted: " << GetParam().message;
  } catch (const ScenarioError& error) {
    EXPECT_EQ(error.line(), 4) << error.what();
    const std::string what = error.what();
    EXPECT_EQ(what.rfind("day.yaml:4: ", 0), 0U) << what;
    EXPECT_NE(what.find(GetParam().says), std::string::npos) << what;
  }
}

#define ORDER "{type: A, stock: ABC, ref: 1, side: B, shares: 1, "

INSTANTIATE_TEST_SUITE_P(
    All, ScenarioMistake,
    testing::Values(
        Mistake{"FiveDecimals", ORDER "price: 1.00001}", "at most 4 decimals"},
        Mistake{"FiveZeroDecimals", ORDER "price: 1.00000}", "at most 4 decimals"},
        Mistake{"NegativePrice", ORDER "price: -1}", "price"},
        Mistake{"PriceTooLarge", ORDER "price: 429496.7296}", "too large"},
        Mistake{"PriceWithoutWholePart", ORDER "price: .5}", "price"},
        Mistake{"PriceWithoutDecimals", ORDER "price: 5.}", "price"},
        Mistake{"MissingPrice", "{type: A, stock: ABC, ref: 1, side: B, shares: 1}", "needs price"},
        Mistake{"UnknownField", "{type: D, stock: ABC, ref: 1, shares: 2}", "no field shares"},
        Mistake{"SameFieldTwice", "{type: D, stock: ABC, ref: 1, order_reference_number: 1}",
                "twice"},
        Mistake{"SameKeyTwice", "{type: D, stock: ABC, ref: 1, ref: 2}", "twice"},
        Mistake{"UnknownType", "{type: z}", "unknown message type"},
        Mistake{"NoType", "{stock: ABC}", "type"}, Mistake{"NotAMapping", "hello", "mapping"},
        Mistake{"UnknownStock", "{type: D, stock: XYZ, ref: 1}", "stock XYZ"},
        Mistake{"NoStockOrLocate", "{type: D, ref: 1}", "stock or locate"},
        Mistake{"NameTooLong", "{type: R, stock: ABCDEFGHI, locate: 1}", "8 characters"},
        Mistake{"TwoLettersForOne", "{type: S, event: OQ}", "one character"},
        Mistake{"SharesTooLarge", "{type: X, stock: ABC, ref: 1, shares: 4294967296}", "too large"},
        Mistake{"NumberOverflows", "{type: D, stock: ABC, ref: 18446744073709551616}", "too large"},
        Mistake{"NotANumber", "{type: D, stock: ABC, ref: one}", "whole number"},
        Mistake{"LocateTooLarge", "{type: D, locate: 65536, ref: 1}", "too large"},
        Mistake{"BadTime", "{type: S, time: 9:30, event: Q}", "HH:MM:SS"},
        Mistake{"HourTooLarge", "{type: S, time: 24:00:00, event: Q}", "HH:MM:SS"},
        Mistake{"TenDecimalsOfASecond", "{type: S, time: 09:30:00.0000000001, event: Q}",
                "HH:MM:SS"},
        Mistake{"ListAsValue", "{type: D, stock: ABC, ref: [1]}", "single value"},
        Mistake{"OddNumberOfHexDigits", "{raw: \"7A 0\"}", "hexadecimal"},
        Mistake{"NotHex", "{raw: \"zz\"}", "hexadecimal"},
        Mistake{"RawWithMore", "{raw: \"7A\", stock: ABC}", "raw"},
        Mistake{"BrokenYaml", "{type: D, ref: 1]", ""}),
    [](const testing::TestParamInfo<Mistake>& info) { return std::string(info.param.name); });

TEST(Scenario, MistakesAroundTheMessagesHaveALineToo) {
  const auto line_of = [](const char* yaml) {
    try {
      parse_scenario(yaml);
    } catch (const ScenarioError& error) {
      return error.line();
    }
    return -1;
  };
  EXPECT_EQ(line_of(""), 1);
  EXPECT_EQ(line_of("stocks: {}\n"), 1);  // no messages
  EXPECT_EQ(line_of("messages: []\nextra: 1\n"), 2);
  EXPECT_EQ(line_of("messages: 5\n"), 1);
  EXPECT_EQ(line_of("stocks:\n  ABC: x\nmessages: []\n"), 2);
  EXPECT_EQ(line_of("stocks:\n  ABC: 1\n  ABC: 2\nmessages: []\n"), 3);
}

// The YAML reader can only say where it noticed: an unclosed brace is noticed on the next line.
TEST(Scenario, AnUnclosedBraceIsReportedWhereItIsNoticed) {
  try {
    parse_scenario("messages:\n  - {type: S, event: O\n  - {type: S, event: C}\n");
    FAIL();
  } catch (const ScenarioError& error) {
    EXPECT_EQ(error.line(), 3) << error.what();
  }
}

// A message written over several lines: the mistake is on the line of the value.
TEST(Scenario, PointsAtTheLineOfTheValue) {
  try {
    parse_scenario("messages:\n  - type: S\n    time: 09:30:00\n    event: QQ\n");
    FAIL();
  } catch (const ScenarioError& error) {
    EXPECT_EQ(error.line(), 4) << error.what();
  }
}

TEST(Scenario, ReadsAFileAndNamesItInErrors) {
  const std::filesystem::path path =
      std::filesystem::path(testing::TempDir()) / "itchgen_scenario_test.yaml";
  std::ofstream(path) << "messages:\n  - {type: S, event: O}\n";
  itch::SystemEvent event;
  event.event_code = 'O';
  EXPECT_EQ(itchgen::read_scenario(path), framed(event));

  std::ofstream(path) << "messages:\n  - {type: S}\n";
  try {
    itchgen::read_scenario(path);
    FAIL();
  } catch (const ScenarioError& error) {
    EXPECT_NE(std::string(error.what()).find("itchgen_scenario_test.yaml:2: "), std::string::npos)
        << error.what();
  }
  std::filesystem::remove(path);
  EXPECT_THROW(itchgen::read_scenario(path), std::runtime_error);
}

}  // namespace
