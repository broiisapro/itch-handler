#pragma once

#include <cstddef>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

#include "itchgen/encode.hpp"

// Scenarios: a list of messages written in YAML, with readable times and prices.
//
//   stocks: {ABC: 1, XYZ: 2}          # name: stock locate
//   messages:
//     - {type: S, time: "03:00:00", event: O}
//     - type: A                       # the message type as in the specification
//       time: "09:30:00.000000001"    # up to 9 decimals. Left out: the time of the message before
//       stock: ABC                    # also gives the stock locate
//       ref: 1
//       side: B
//       shares: 100
//       price: "123.45"               # up to 4 decimals
//     - {type: X, stock: ABC, ref: 1, shares: 40, length: 30}   # sent with the wrong length
//     - {raw: "7A 00 01"}             # any bytes, such as a type that doesn't exist
//
// Fields have the names of the message structs. These are shorter ways to write some of them:
//   ref      order_reference_number, or original_order_reference_number for U
//   new_ref  new_order_reference_number
//   side     buy_sell_indicator
//   match    match_number
//   shares   executed_shares for E and C, cancelled_shares for X
//   price    execution_price for C, cross_price for Q
//   event    event_code
// `locate` sets the stock locate by number, whatever `stock` says, and `tracking_number` is 0
// unless given.

namespace itchgen {

// A mistake in a scenario. what() reads "name:line: what is wrong".
class ScenarioError : public std::runtime_error {
 public:
  ScenarioError(std::string_view name, int line, const std::string& what);
  // The line of the file the mistake is on, starting at 1.
  int line() const noexcept { return line_; }

 private:
  int line_;
};

// The whole scenario as a stream: every message behind its 2-byte length.
// `name` is what error messages call the text.
Bytes parse_scenario(std::string_view yaml, std::string_view name = "scenario");

// The same from a file. Throws std::runtime_error when it can't be read.
Bytes read_scenario(const std::filesystem::path& path);

}  // namespace itchgen
