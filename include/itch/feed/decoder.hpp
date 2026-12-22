#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <tuple>
#include <type_traits>

#include "itch/endian.hpp"
#include "itch/handler.hpp"
#include "itch/messages.hpp"

namespace itch::feed {

namespace detail {

template <class Member>
Member load_field(const std::byte* p, std::size_t size) noexcept {
  if constexpr (std::is_same_v<Member, char>) {
    return std::to_integer<char>(*p);
  } else if constexpr (std::is_same_v<Member, std::uint16_t>) {
    return load_be16(p);
  } else if constexpr (std::is_same_v<Member, std::uint32_t>) {
    return load_be32(p);
  } else if constexpr (std::is_same_v<Member, std::uint64_t>) {
    return size == 6 ? load_be48(p) : load_be64(p);
  } else if constexpr (std::is_same_v<Member, Price4>) {
    return Price4{load_be32(p)};
  } else if constexpr (std::is_same_v<Member, Price8>) {
    return Price8{load_be64(p)};
  } else {
    Member text;  // Alpha<N>
    static_assert(sizeof(text.raw) == sizeof(Member));
    std::memcpy(text.raw.data(), p, sizeof(text.raw));
    return text;
  }
}

// `p` must have Message::kWireSize bytes.
template <class Message>
Message load_message(const std::byte* p) noexcept {
  Message message;
  std::apply(
      [&]<class... Members>(const Field<Message, Members>&... fields) {
        ((message.*fields.member = load_field<Members>(p + fields.offset, fields.size)), ...);
      },
      Message::kFields);
  return message;
}

template <class Message, Handler H>
void decode_as(std::span<const std::byte> body, const MessageContext& context, H& handler) {
  if (body.size() != Message::kWireSize) {
    handler.on_malformed(Message::kType, body, context);
    return;
  }
  handler.on(load_message<Message>(body.data()), context);
}

}  // namespace detail

// Decodes one message and calls the handler once. `body` is the message without its length, as
// Reader::next() returns it, and must not be empty.
template <Handler H>
void decode(std::span<const std::byte> body, const MessageContext& context, H& handler) {
  const char type = std::to_integer<char>(body.front());
  switch (type) {
    case SystemEvent::kType:
      return detail::decode_as<SystemEvent>(body, context, handler);
    case StockDirectory::kType:
      return detail::decode_as<StockDirectory>(body, context, handler);
    case StockTradingAction::kType:
      return detail::decode_as<StockTradingAction>(body, context, handler);
    case RegShoRestriction::kType:
      return detail::decode_as<RegShoRestriction>(body, context, handler);
    case MarketParticipantPosition::kType:
      return detail::decode_as<MarketParticipantPosition>(body, context, handler);
    case MwcbDeclineLevel::kType:
      return detail::decode_as<MwcbDeclineLevel>(body, context, handler);
    case MwcbStatus::kType:
      return detail::decode_as<MwcbStatus>(body, context, handler);
    case QuotingPeriodUpdate::kType:
      return detail::decode_as<QuotingPeriodUpdate>(body, context, handler);
    case LuldAuctionCollar::kType:
      return detail::decode_as<LuldAuctionCollar>(body, context, handler);
    case OperationalHalt::kType:
      return detail::decode_as<OperationalHalt>(body, context, handler);
    case AddOrder::kType:
      return detail::decode_as<AddOrder>(body, context, handler);
    case AddOrderWithMpid::kType:
      return detail::decode_as<AddOrderWithMpid>(body, context, handler);
    case OrderExecuted::kType:
      return detail::decode_as<OrderExecuted>(body, context, handler);
    case OrderExecutedWithPrice::kType:
      return detail::decode_as<OrderExecutedWithPrice>(body, context, handler);
    case OrderCancel::kType:
      return detail::decode_as<OrderCancel>(body, context, handler);
    case OrderDelete::kType:
      return detail::decode_as<OrderDelete>(body, context, handler);
    case OrderReplace::kType:
      return detail::decode_as<OrderReplace>(body, context, handler);
    case Trade::kType:
      return detail::decode_as<Trade>(body, context, handler);
    case CrossTrade::kType:
      return detail::decode_as<CrossTrade>(body, context, handler);
    case BrokenTrade::kType:
      return detail::decode_as<BrokenTrade>(body, context, handler);
    case NetOrderImbalance::kType:
      return detail::decode_as<NetOrderImbalance>(body, context, handler);
    case RetailPriceImprovement::kType:
      return detail::decode_as<RetailPriceImprovement>(body, context, handler);
    case DirectListingPriceDiscovery::kType:
      return detail::decode_as<DirectListingPriceDiscovery>(body, context, handler);
    default:
      return handler.on_unknown(type, body, context);
  }
}

}  // namespace itch::feed
