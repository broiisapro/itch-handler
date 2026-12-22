#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>

#include "itch/messages.hpp"

namespace itch {

// What the decoder knows about a message besides its fields.
struct MessageContext {
  // The place of the message in the stream: 1 for the first one. Unknown and malformed messages
  // count too, so this is also how many messages were read so far.
  std::uint64_t sequence = 0;
};

namespace detail {

template <class H, class Message>
concept Handles = requires(H& handler, const Message& message, const MessageContext& context) {
  { handler.on(message, context) } -> std::same_as<void>;
};

template <class H, class Messages>
inline constexpr bool kHandlesAll = false;
template <class H, class... Messages>
inline constexpr bool kHandlesAll<H, MessageList<Messages...>> = (Handles<H, Messages> && ...);

}  // namespace detail

// Something the decoder can hand messages to. It is called once for every message, in the order of
// the stream, with one of:
//
//   void on(const AddOrder&, const MessageContext&)    and the same for the other 22 structs
//   void on_unknown(char type, std::span<const std::byte> body, const MessageContext&)
//       the type isn't in the specification
//   void on_malformed(char type, std::span<const std::byte> body, const MessageContext&)
//       the type is known, but the message is longer or shorter than its kWireSize
//
// `body` is the whole message without its length prefix. It starts with the type, so the offsets
// in kFields apply to it, and it is never empty. Both the struct and the body are only valid
// during the call: copy what you want to keep.
template <class H>
concept Handler = detail::kHandlesAll<H, AllMessages> &&
                  requires(H& handler, char type, std::span<const std::byte> body,
                           const MessageContext& context) {
                    { handler.on_unknown(type, body, context) } -> std::same_as<void>;
                    { handler.on_malformed(type, body, context) } -> std::same_as<void>;
                  };

// Ignores every message. Derive from it to handle only some of them, and bring its overloads
// along. Without the using line, one overload of your own hides all the others:
//
//   struct CountAdds : itch::NullHandler {
//     using NullHandler::on;
//     void on(const itch::AddOrder&, const itch::MessageContext&) { ++count; }
//     std::uint64_t count = 0;
//   };
//   static_assert(itch::Handler<CountAdds>);
struct NullHandler {
  void on(const SystemEvent&, const MessageContext&) {}
  void on(const StockDirectory&, const MessageContext&) {}
  void on(const StockTradingAction&, const MessageContext&) {}
  void on(const RegShoRestriction&, const MessageContext&) {}
  void on(const MarketParticipantPosition&, const MessageContext&) {}
  void on(const MwcbDeclineLevel&, const MessageContext&) {}
  void on(const MwcbStatus&, const MessageContext&) {}
  void on(const QuotingPeriodUpdate&, const MessageContext&) {}
  void on(const LuldAuctionCollar&, const MessageContext&) {}
  void on(const OperationalHalt&, const MessageContext&) {}
  void on(const AddOrder&, const MessageContext&) {}
  void on(const AddOrderWithMpid&, const MessageContext&) {}
  void on(const OrderExecuted&, const MessageContext&) {}
  void on(const OrderExecutedWithPrice&, const MessageContext&) {}
  void on(const OrderCancel&, const MessageContext&) {}
  void on(const OrderDelete&, const MessageContext&) {}
  void on(const OrderReplace&, const MessageContext&) {}
  void on(const Trade&, const MessageContext&) {}
  void on(const CrossTrade&, const MessageContext&) {}
  void on(const BrokenTrade&, const MessageContext&) {}
  void on(const NetOrderImbalance&, const MessageContext&) {}
  void on(const RetailPriceImprovement&, const MessageContext&) {}
  void on(const DirectListingPriceDiscovery&, const MessageContext&) {}
  void on_unknown(char, std::span<const std::byte>, const MessageContext&) {}
  void on_malformed(char, std::span<const std::byte>, const MessageContext&) {}
};

static_assert(Handler<NullHandler>);

}  // namespace itch
