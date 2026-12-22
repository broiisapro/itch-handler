#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

#include "itch/messages.hpp"

namespace {

// The field tables of the TotalView-ITCH 5.0 specification of 28 April 2023, taken from its text
// and not from the header under test. Offsets count from the message type at 0.
enum Kind { kInteger, kAlpha, kPrice4, kPrice8 };

struct SpecField {
  std::string name;
  std::size_t offset;
  std::size_t length;
  Kind kind;
  bool operator==(const SpecField&) const = default;
};

struct SpecMessage {
  char type;
  std::size_t size;
  std::vector<SpecField> fields;  // the ones after the timestamp
};

// Every message starts with its type and these three.
const std::vector<SpecField> kCommonFields = {{"stock_locate", 1, 2, kInteger},
                                              {"tracking_number", 3, 2, kInteger},
                                              {"timestamp", 5, 6, kInteger}};

const std::vector<SpecMessage> kSpecification = {
    {'S', 12, {{"event_code", 11, 1, kAlpha}}},
    {'R',
     39,
     {{"stock", 11, 8, kAlpha},
      {"market_category", 19, 1, kAlpha},
      {"financial_status_indicator", 20, 1, kAlpha},
      {"round_lot_size", 21, 4, kInteger},
      {"round_lots_only", 25, 1, kAlpha},
      {"issue_classification", 26, 1, kAlpha},
      {"issue_sub_type", 27, 2, kAlpha},
      {"authenticity", 29, 1, kAlpha},
      {"short_sale_threshold_indicator", 30, 1, kAlpha},
      {"ipo_flag", 31, 1, kAlpha},
      {"luld_reference_price_tier", 32, 1, kAlpha},
      {"etp_flag", 33, 1, kAlpha},
      {"etp_leverage_factor", 34, 4, kInteger},
      {"inverse_indicator", 38, 1, kAlpha}}},
    {'H',
     25,
     {{"stock", 11, 8, kAlpha},
      {"trading_state", 19, 1, kAlpha},
      {"reserved", 20, 1, kAlpha},
      {"reason", 21, 4, kAlpha}}},
    {'Y', 20, {{"stock", 11, 8, kAlpha}, {"reg_sho_action", 19, 1, kAlpha}}},
    {'L',
     26,
     {{"mpid", 11, 4, kAlpha},
      {"stock", 15, 8, kAlpha},
      {"primary_market_maker", 23, 1, kAlpha},
      {"market_maker_mode", 24, 1, kAlpha},
      {"market_participant_state", 25, 1, kAlpha}}},
    {'V',
     35,
     {{"level_1", 11, 8, kPrice8}, {"level_2", 19, 8, kPrice8}, {"level_3", 27, 8, kPrice8}}},
    {'W', 12, {{"breached_level", 11, 1, kAlpha}}},
    {'K',
     28,
     {{"stock", 11, 8, kAlpha},
      {"ipo_quotation_release_time", 19, 4, kInteger},
      {"ipo_quotation_release_qualifier", 23, 1, kAlpha},
      {"ipo_price", 24, 4, kPrice4}}},
    {'J',
     35,
     {{"stock", 11, 8, kAlpha},
      {"auction_collar_reference_price", 19, 4, kPrice4},
      {"upper_auction_collar_price", 23, 4, kPrice4},
      {"lower_auction_collar_price", 27, 4, kPrice4},
      {"auction_collar_extension", 31, 4, kInteger}}},
    {'h',
     21,
     {{"stock", 11, 8, kAlpha},
      {"market_code", 19, 1, kAlpha},
      {"operational_halt_action", 20, 1, kAlpha}}},
    {'A',
     36,
     {{"order_reference_number", 11, 8, kInteger},
      {"buy_sell_indicator", 19, 1, kAlpha},
      {"shares", 20, 4, kInteger},
      {"stock", 24, 8, kAlpha},
      {"price", 32, 4, kPrice4}}},
    {'F',
     40,
     {{"order_reference_number", 11, 8, kInteger},
      {"buy_sell_indicator", 19, 1, kAlpha},
      {"shares", 20, 4, kInteger},
      {"stock", 24, 8, kAlpha},
      {"price", 32, 4, kPrice4},
      {"attribution", 36, 4, kAlpha}}},
    {'E',
     31,
     {{"order_reference_number", 11, 8, kInteger},
      {"executed_shares", 19, 4, kInteger},
      {"match_number", 23, 8, kInteger}}},
    {'C',
     36,
     {{"order_reference_number", 11, 8, kInteger},
      {"executed_shares", 19, 4, kInteger},
      {"match_number", 23, 8, kInteger},
      {"printable", 31, 1, kAlpha},
      {"execution_price", 32, 4, kPrice4}}},
    {'X', 23, {{"order_reference_number", 11, 8, kInteger}, {"cancelled_shares", 19, 4, kInteger}}},
    {'D', 19, {{"order_reference_number", 11, 8, kInteger}}},
    {'U',
     35,
     {{"original_order_reference_number", 11, 8, kInteger},
      {"new_order_reference_number", 19, 8, kInteger},
      {"shares", 27, 4, kInteger},
      {"price", 31, 4, kPrice4}}},
    {'P',
     44,
     {{"order_reference_number", 11, 8, kInteger},
      {"buy_sell_indicator", 19, 1, kAlpha},
      {"shares", 20, 4, kInteger},
      {"stock", 24, 8, kAlpha},
      {"price", 32, 4, kPrice4},
      {"match_number", 36, 8, kInteger}}},
    {'Q',
     40,
     {{"shares", 11, 8, kInteger},
      {"stock", 19, 8, kAlpha},
      {"cross_price", 27, 4, kPrice4},
      {"match_number", 31, 8, kInteger},
      {"cross_type", 39, 1, kAlpha}}},
    {'B', 19, {{"match_number", 11, 8, kInteger}}},
    {'I',
     50,
     {{"paired_shares", 11, 8, kInteger},
      {"imbalance_shares", 19, 8, kInteger},
      {"imbalance_direction", 27, 1, kAlpha},
      {"stock", 28, 8, kAlpha},
      {"far_price", 36, 4, kPrice4},
      {"near_price", 40, 4, kPrice4},
      {"current_reference_price", 44, 4, kPrice4},
      {"cross_type", 48, 1, kAlpha},
      {"price_variation_indicator", 49, 1, kAlpha}}},
    {'N', 20, {{"stock", 11, 8, kAlpha}, {"interest_flag", 19, 1, kAlpha}}},
    {'O',
     48,
     {{"stock", 11, 8, kAlpha},
      {"open_eligibility_status", 19, 1, kAlpha},
      {"minimum_allowable_price", 20, 4, kPrice4},
      {"maximum_allowable_price", 24, 4, kPrice4},
      {"near_execution_price", 28, 4, kPrice4},
      {"near_execution_time", 32, 8, kInteger},
      {"lower_price_range_collar", 40, 4, kPrice4},
      {"upper_price_range_collar", 44, 4, kPrice4}}},
};

void PrintTo(const SpecField& field, std::ostream* out) {
  *out << field.name << " at " << field.offset << ", " << field.length << " bytes, kind "
       << field.kind;
}

template <class Member>
constexpr Kind kind_of() {
  if constexpr (std::is_same_v<Member, itch::Price4>) {
    return kPrice4;
  } else if constexpr (std::is_same_v<Member, itch::Price8>) {
    return kPrice8;
  } else if constexpr (std::is_integral_v<Member> && !std::is_same_v<Member, char>) {
    return kInteger;
  } else {
    return kAlpha;
  }
}

// The header's own description of a message, in the same form as the specification's.
template <class Message>
SpecMessage described_by_header() {
  SpecMessage message{Message::kType, Message::kWireSize, {}};
  std::apply(
      [&]<class... Members>(const itch::Field<Message, Members>&... field) {
        (message.fields.push_back(
             {std::string(field.name), field.offset, field.size, kind_of<Members>()}),
         ...);
      },
      Message::kFields);
  return message;
}

template <class... Messages>
std::vector<SpecMessage> described_by_header(itch::MessageList<Messages...>) {
  return {described_by_header<Messages>()...};
}

TEST(Messages, SizesTypesAndOffsetsMatchTheSpecification) {
  const std::vector<SpecMessage> header = described_by_header(itch::AllMessages{});
  ASSERT_EQ(kSpecification.size(), 23U);
  ASSERT_EQ(header.size(), kSpecification.size());
  for (std::size_t i = 0; i < header.size(); ++i) {
    SCOPED_TRACE(std::string("message ") + kSpecification[i].type);
    EXPECT_EQ(header[i].type, kSpecification[i].type);
    EXPECT_EQ(header[i].size, kSpecification[i].size);

    std::vector<SpecField> expected = kCommonFields;
    expected.insert(expected.end(), kSpecification[i].fields.begin(),
                    kSpecification[i].fields.end());
    EXPECT_EQ(header[i].fields, expected);
  }
}

// A name in kFields could point at the wrong member of the same type. Give every member its own
// value through kFields, then read a few back by name.
template <class Message>
void number_the_integers(Message& message) {
  std::apply(
      [&]<class... Members>(const itch::Field<Message, Members>&... field) {
        const auto set = [&]<class Member>(const itch::Field<Message, Member>& one) {
          if constexpr (kind_of<Member>() == kInteger) {
            message.*one.member = static_cast<Member>(one.offset);
          } else if constexpr (kind_of<Member>() != kAlpha) {
            (message.*one.member).raw = static_cast<decltype(Member::raw)>(one.offset);
          }
        };
        (set(field), ...);
      },
      Message::kFields);
}

TEST(Messages, FieldsPointAtTheMembersTheyName) {
  itch::OrderReplace replace;
  number_the_integers(replace);
  EXPECT_EQ(replace.stock_locate, 1);
  EXPECT_EQ(replace.tracking_number, 3);
  EXPECT_EQ(replace.timestamp, 5U);
  EXPECT_EQ(replace.original_order_reference_number, 11U);
  EXPECT_EQ(replace.new_order_reference_number, 19U);
  EXPECT_EQ(replace.shares, 27U);
  EXPECT_EQ(replace.price.raw, 31U);

  itch::NetOrderImbalance noii;
  number_the_integers(noii);
  EXPECT_EQ(noii.paired_shares, 11U);
  EXPECT_EQ(noii.imbalance_shares, 19U);
  EXPECT_EQ(noii.far_price.raw, 36U);
  EXPECT_EQ(noii.near_price.raw, 40U);
  EXPECT_EQ(noii.current_reference_price.raw, 44U);
}

}  // namespace
