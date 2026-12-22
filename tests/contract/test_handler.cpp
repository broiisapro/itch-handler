#include <gtest/gtest.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>

#include "itch/handler.hpp"

namespace {

using itch::MessageContext;
using Body = std::span<const std::byte>;

template <class Message, class List>
inline constexpr bool kIsIn = false;
template <class Message, class... Messages>
inline constexpr bool kIsIn<Message, itch::MessageList<Messages...>> =
    (std::same_as<Message, Messages> || ...);

// Handles every message except `Missing`.
template <class Missing>
struct HandlerWithout {
  template <class Message>
    requires(kIsIn<Message, itch::AllMessages> && !std::same_as<Message, Missing>)
  void on(const Message&, const MessageContext&) {}
  void on_unknown(char, Body, const MessageContext&) {}
  void on_malformed(char, Body, const MessageContext&) {}
};

template <class... Messages>
constexpr bool every_message_is_needed(itch::MessageList<Messages...>) {
  return (!itch::Handler<HandlerWithout<Messages>> && ...);
}

static_assert(itch::Handler<HandlerWithout<void>>);
static_assert(every_message_is_needed(itch::AllMessages{}));

struct NoUnknown {
  template <class Message>
  void on(const Message&, const MessageContext&) {}
  void on_malformed(char, Body, const MessageContext&) {}
};
struct NoMalformed {
  template <class Message>
  void on(const Message&, const MessageContext&) {}
  void on_unknown(char, Body, const MessageContext&) {}
};
static_assert(!itch::Handler<NoUnknown>);
static_assert(!itch::Handler<NoMalformed>);

struct CountAdds : itch::NullHandler {
  using NullHandler::on;
  void on(const itch::AddOrder& add, const MessageContext& context) {
    shares += add.shares;
    last_sequence = context.sequence;
  }
  std::uint64_t shares = 0;
  std::uint64_t last_sequence = 0;
};
static_assert(itch::Handler<CountAdds>);

// The mistake the comment on NullHandler warns about.
struct ForgotUsing : itch::NullHandler {
  void on(const itch::AddOrder&, const MessageContext&) {}
};
static_assert(!itch::Handler<ForgotUsing>);

template <itch::Handler H>
void send_two_messages(H& handler) {
  handler.on(itch::SystemEvent{.event_code = 'O'}, MessageContext{1});
  handler.on(itch::AddOrder{.shares = 300}, MessageContext{2});
}

TEST(Handler, OwnOverloadIsCalledAndTheRestAreIgnored) {
  CountAdds handler;
  send_two_messages(handler);
  EXPECT_EQ(handler.shares, 300U);
  EXPECT_EQ(handler.last_sequence, 2U);
}

}  // namespace
