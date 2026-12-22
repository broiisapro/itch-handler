#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <tuple>
#include <type_traits>
#include <vector>

#include "itch/messages.hpp"
#include "itchgen/encode.hpp"

// A message of the given kind in which every byte of every field has a value of its own. `next` is
// the last value used.
template <class Message>
Message filled(std::uint8_t& next) {
  Message message;
  const auto fill = [&]<class Member>(const itch::Field<Message, Member>& field) {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < std::min<std::size_t>(field.size, 8); ++i) {
      value = value << 8 | ++next;
    }
    Member& member = message.*field.member;
    if constexpr (std::is_integral_v<Member>) {
      member = static_cast<Member>(value);
    } else if constexpr (requires { member.view(); }) {
      std::ranges::generate(member.raw, [&] { return static_cast<char>(++next); });
    } else {
      member.raw = static_cast<decltype(member.raw)>(value);
    }
  };
  std::apply([&](const auto&... fields) { (fill(fields), ...); }, Message::kFields);
  return message;
}

namespace detail {

template <class... Messages>
std::vector<itchgen::Bytes> encode_filled(std::uint8_t& next, itch::MessageList<Messages...>) {
  return {itchgen::encode(filled<Messages>(next))...};
}

}  // namespace detail

// One of each of the 23 messages, as sent but without the length.
inline std::vector<itchgen::Bytes> one_of_each(std::uint8_t& next) {
  return detail::encode_filled(next, itch::AllMessages{});
}
