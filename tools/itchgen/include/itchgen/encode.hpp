#pragma once

#include <cstddef>
#include <span>
#include <vector>

#include "itch/messages.hpp"

// Turns message structs back into the bytes Nasdaq sends, to make test streams.
//
// The field order here is written out from the specification's tables, on purpose without the
// offsets in kFields: a decoder that reads through kFields is then checked against a second,
// separate reading of the specification.

namespace itchgen {

using Bytes = std::vector<std::byte>;

// One message as sent, starting with its type, without the length in front.
// Throws std::out_of_range when the timestamp doesn't fit in its 6 bytes.
Bytes encode(const itch::SystemEvent& message);
Bytes encode(const itch::StockDirectory& message);
Bytes encode(const itch::StockTradingAction& message);
Bytes encode(const itch::RegShoRestriction& message);
Bytes encode(const itch::MarketParticipantPosition& message);
Bytes encode(const itch::MwcbDeclineLevel& message);
Bytes encode(const itch::MwcbStatus& message);
Bytes encode(const itch::QuotingPeriodUpdate& message);
Bytes encode(const itch::LuldAuctionCollar& message);
Bytes encode(const itch::OperationalHalt& message);
Bytes encode(const itch::AddOrder& message);
Bytes encode(const itch::AddOrderWithMpid& message);
Bytes encode(const itch::OrderExecuted& message);
Bytes encode(const itch::OrderExecutedWithPrice& message);
Bytes encode(const itch::OrderCancel& message);
Bytes encode(const itch::OrderDelete& message);
Bytes encode(const itch::OrderReplace& message);
Bytes encode(const itch::Trade& message);
Bytes encode(const itch::CrossTrade& message);
Bytes encode(const itch::BrokenTrade& message);
Bytes encode(const itch::NetOrderImbalance& message);
Bytes encode(const itch::RetailPriceImprovement& message);
Bytes encode(const itch::DirectListingPriceDiscovery& message);

// Adds one message to a stream: its length in 2 bytes, then the message. The bytes aren't looked
// at, so this also writes unknown types, wrong lengths and the empty message that marks an end.
// Throws std::length_error for more than 65,535 bytes.
void append_bytes(Bytes& stream, std::span<const std::byte> message);

template <class Message>
void append(Bytes& stream, const Message& message) {
  append_bytes(stream, encode(message));
}

}  // namespace itchgen
