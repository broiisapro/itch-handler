#include "itchgen/scenario.hpp"

#include <yaml-cpp/yaml.h>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <type_traits>
#include <utility>

#include "itch/messages.hpp"

namespace itchgen {

ScenarioError::ScenarioError(std::string_view name, int line, const std::string& what)
    : std::runtime_error(std::string(name) + ":" + std::to_string(line) + ": " + what),
      line_(line) {}

namespace {

constexpr std::uint64_t kSecond = 1'000'000'000;

int line_of(const YAML::Mark& mark) { return mark.line < 0 ? 1 : mark.line + 1; }

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// The fields a message can't do without, by the names of its struct. The others can be left out:
// numbers are then 0 and text is blank.
std::string_view required_fields(char type) {
  switch (type) {
    case 'S':
      return "event_code";
    case 'R':
      return "stock";
    case 'H':
      return "stock trading_state";
    case 'Y':
      return "stock reg_sho_action";
    case 'L':
      return "mpid stock";
    case 'V':
      return "level_1 level_2 level_3";
    case 'W':
      return "breached_level";
    case 'K':
      return "stock ipo_quotation_release_time ipo_quotation_release_qualifier ipo_price";
    case 'J':
      return "stock auction_collar_reference_price upper_auction_collar_price "
             "lower_auction_collar_price";
    case 'h':
      return "stock market_code operational_halt_action";
    case 'A':
      return "order_reference_number buy_sell_indicator shares stock price";
    case 'F':
      return "order_reference_number buy_sell_indicator shares stock price attribution";
    case 'E':
      return "order_reference_number executed_shares match_number";
    case 'C':
      return "order_reference_number executed_shares match_number printable execution_price";
    case 'X':
      return "order_reference_number cancelled_shares";
    case 'D':
      return "order_reference_number";
    case 'U':
      return "original_order_reference_number new_order_reference_number shares price";
    case 'P':
      return "shares stock price match_number";
    case 'Q':
      return "shares stock cross_price match_number cross_type";
    case 'B':
      return "match_number";
    case 'I':
      return "stock paired_shares imbalance_shares imbalance_direction far_price near_price "
             "current_reference_price cross_type";
    case 'N':
      return "stock interest_flag";
    case 'O':
      return "stock open_eligibility_status minimum_allowable_price maximum_allowable_price "
             "near_execution_price near_execution_time lower_price_range_collar "
             "upper_price_range_collar";
    default:
      return "";
  }
}

// Messages about one stock's orders or trades that don't carry its name.
bool needs_locate(char type) {
  return std::string_view("ECXDUB").find(type) != std::string_view::npos;
}

template <class Message>
bool has_field(std::string_view name) {
  return std::apply([&](const auto&... field) { return ((field.name == name) || ...); },
                    Message::kFields);
}

// The struct's name for what a scenario calls `key`.
template <class Message>
std::string canonical(const std::string& key) {
  const auto first_of = [&](std::initializer_list<const char*> names) -> std::string {
    for (const char* name : names) {
      if (has_field<Message>(name)) {
        return name;
      }
    }
    return key;
  };
  if (key == "time") return "timestamp";
  if (key == "locate") return "stock_locate";
  if (key == "ref") {
    return first_of({"order_reference_number", "original_order_reference_number"});
  }
  if (key == "new_ref") return first_of({"new_order_reference_number"});
  if (key == "side") return first_of({"buy_sell_indicator"});
  if (key == "match") return first_of({"match_number"});
  if (key == "event") return first_of({"event_code"});
  if (key == "shares") return first_of({"shares", "executed_shares", "cancelled_shares"});
  if (key == "price") return first_of({"price", "execution_price", "cross_price"});
  return key;
}

class Reader {
 public:
  explicit Reader(std::string_view name) : name_(name) {}

  Bytes read(const YAML::Node& document) {
    if (!document.IsMap()) {
      fail(document, "a scenario is a mapping with a list called messages");
    }
    YAML::Node messages;
    bool found = false;
    std::set<std::string> seen;
    for (const auto& entry : document) {
      const std::string key = key_of(entry.first, seen);
      if (key == "stocks") {
        read_stocks(entry.second);
      } else if (key == "messages") {
        messages.reset(entry.second);
        found = true;
      } else {
        fail(entry.first, "unknown key " + key + ": a scenario has stocks and messages");
      }
    }
    if (!found) {
      fail(document, "a scenario needs a list called messages");
    }
    if (!messages.IsSequence()) {
      fail(messages, "messages is a list");
    }
    Bytes stream;
    for (const auto& message : messages) {
      read_message(message, stream);
    }
    return stream;
  }

 private:
  [[noreturn]] void fail(const YAML::Node& node, const std::string& what) const {
    throw ScenarioError(name_, line_of(node.Mark()), what);
  }

  std::string key_of(const YAML::Node& key, std::set<std::string>& seen) const {
    if (!key.IsScalar()) {
      fail(key, "a key is a single word");
    }
    if (!seen.insert(key.Scalar()).second) {
      fail(key, key.Scalar() + " is there twice");
    }
    return key.Scalar();
  }

  const std::string& text_of(const YAML::Node& value) const {
    if (!value.IsScalar()) {
      fail(value, "expected a single value");
    }
    return value.Scalar();
  }

  // Digits only, no more than `most`.
  std::uint64_t whole_number(const YAML::Node& node, std::string_view text,
                             std::uint64_t most) const {
    std::uint64_t number = 0;
    if (text.empty()) {
      fail(node, "expected a whole number");
    }
    for (const char c : text) {
      if (!is_digit(c)) {
        fail(node, std::string(text) + " is not a whole number");
      }
      const auto digit = static_cast<std::uint64_t>(c - '0');
      if (number > (most - digit) / 10) {
        fail(node, std::string(text) + " is too large, the most is " + std::to_string(most));
      }
      number = number * 10 + digit;
    }
    return number;
  }

  // A price as a whole number of the last decimal place: "1.5" with 4 decimals is 15000.
  std::uint64_t fixed_point(const YAML::Node& node, std::size_t decimals,
                            std::uint64_t most) const {
    const std::string& text = text_of(node);
    const std::size_t point = text.find('.');
    const std::string whole = text.substr(0, point);
    std::string fraction = point == std::string::npos ? "" : text.substr(point + 1);
    const auto all_digits = [](const std::string& part) {
      return !part.empty() && part.find_first_not_of("0123456789") == std::string::npos;
    };
    if (!all_digits(whole) || (point != std::string::npos && !all_digits(fraction))) {
      fail(node, text + " is not a price: write digits, such as 123.45");
    }
    if (fraction.size() > decimals) {
      fail(node, "price " + text + ": at most " + std::to_string(decimals) + " decimals");
    }
    fraction.resize(decimals, '0');
    const std::string digits = whole + fraction;
    std::uint64_t number = 0;
    for (const char c : digits) {
      const auto digit = static_cast<std::uint64_t>(c - '0');
      if (number > (most - digit) / 10) {
        fail(node, "price " + text + " is too large for its field");
      }
      number = number * 10 + digit;
    }
    return number;
  }

  // HH:MM:SS with up to 9 decimals, as nanoseconds since midnight.
  std::uint64_t time_of_day(const YAML::Node& node) const {
    const std::string& text = text_of(node);
    const auto wrong = [&]() {
      fail(node, text + " is not a time: write HH:MM:SS, with up to 9 decimals");
    };
    if (text.size() < 8 || text[2] != ':' || text[5] != ':') {
      wrong();
    }
    const auto two = [&](std::size_t at, std::uint64_t below) {
      if (!is_digit(text[at]) || !is_digit(text[at + 1])) {
        wrong();
      }
      const auto value = static_cast<std::uint64_t>((text[at] - '0') * 10 + (text[at + 1] - '0'));
      if (value >= below) {
        wrong();
      }
      return value;
    };
    const std::uint64_t seconds = two(0, 24) * 3600 + two(3, 60) * 60 + two(6, 60);
    std::uint64_t nanoseconds = 0;
    if (text.size() > 8) {
      const std::size_t decimals = text.size() - 9;
      if (text[8] != '.' || decimals < 1 || decimals > 9) {
        wrong();
      }
      std::uint64_t place = kSecond;
      for (std::size_t i = 9; i < text.size(); ++i) {
        if (!is_digit(text[i])) {
          wrong();
        }
        place /= 10;
        nanoseconds += static_cast<std::uint64_t>(text[i] - '0') * place;
      }
    }
    return seconds * kSecond + nanoseconds;
  }

  static bool printable(char c) { return c >= ' ' && c <= '~'; }

  template <class Integer>
    requires std::is_unsigned_v<Integer>
  void assign(Integer& member, const YAML::Node& value) const {
    member = static_cast<Integer>(
        whole_number(value, text_of(value), std::numeric_limits<Integer>::max()));
  }

  void assign(char& member, const YAML::Node& value) const {
    const std::string& text = text_of(value);
    if (text.size() != 1 || !printable(text[0])) {
      fail(value, "\"" + text + "\" should be one character");
    }
    member = text[0];
  }

  template <std::size_t N>
  void assign(itch::Alpha<N>& member, const YAML::Node& value) const {
    const std::string& text = text_of(value);
    if (text.size() > N) {
      fail(value, text + " is too long: at most " + std::to_string(N) + " characters");
    }
    member.raw.fill(' ');
    for (std::size_t i = 0; i < text.size(); ++i) {
      if (!printable(text[i])) {
        fail(value, "only plain ASCII characters can be sent");
      }
      member.raw[i] = text[i];
    }
  }

  void assign(itch::Price4& member, const YAML::Node& value) const {
    member.raw = static_cast<std::uint32_t>(
        fixed_point(value, itch::Price4::kDecimals, std::numeric_limits<std::uint32_t>::max()));
  }

  void assign(itch::Price8& member, const YAML::Node& value) const {
    member.raw =
        fixed_point(value, itch::Price8::kDecimals, std::numeric_limits<std::uint64_t>::max());
  }

  template <class Message>
  void set_field(Message& message, const std::string& field, const YAML::Node& value) const {
    const auto set = [&](const auto& one) {
      if (one.name != field) {
        return false;
      }
      assign(message.*one.member, value);
      return true;
    };
    std::apply([&](const auto&... each) { return (set(each) || ...); }, Message::kFields);
  }

  // Text left out is sent as spaces.
  template <class Message>
  static void blank_text(Message& message) {
    const auto blank = [&](const auto& field) {
      if constexpr (requires { (message.*field.member).raw.fill(' '); }) {
        (message.*field.member).raw.fill(' ');
      }
    };
    std::apply([&](const auto&... each) { (blank(each), ...); }, Message::kFields);
  }

  std::uint16_t locate_of(const YAML::Node& stock) const {
    const auto found = stocks_.find(text_of(stock));
    if (found == stocks_.end()) {
      fail(stock, "unknown stock " + stock.Scalar() + ": add it under stocks, or give locate");
    }
    return found->second;
  }

  template <class Message>
  Bytes build(const YAML::Node& node) {
    Message message;
    blank_text(message);
    if constexpr (std::is_same_v<Message, itch::Trade>) {
      message.buy_sell_indicator = 'B';  // what the feed always sends
    }
    std::set<std::string> given;
    std::set<std::string> keys;
    YAML::Node stock;
    bool has_stock = false;
    std::uint64_t length = Message::kWireSize;

    for (const auto& entry : node) {
      const std::string key = key_of(entry.first, keys);
      const YAML::Node& value = entry.second;
      if (key == "type") {
        continue;
      }
      if (key == "length") {
        length = whole_number(value, text_of(value), 0xFFFF);
        continue;
      }
      const std::string field = canonical<Message>(key);
      if (field == "stock") {
        stock.reset(value);
        has_stock = true;
        given.insert(field);
        if constexpr (requires { message.stock; }) {
          assign(message.stock, value);
        }
        continue;
      }
      if (!has_field<Message>(field)) {
        fail(entry.first, std::string("message ") + Message::kType + " has no field " + key);
      }
      if (!given.insert(field).second) {
        fail(entry.first, field + " is given twice");
      }
      if (field == "timestamp") {
        time_ = time_of_day(value);
      } else if (field == "ipo_quotation_release_time" &&
                 text_of(value).find(':') != std::string::npos) {
        // Seconds since midnight, and only whole ones.
        const std::uint64_t time = time_of_day(value);
        if (time % kSecond != 0) {
          fail(value, "the release time is in whole seconds");
        }
        set_release_time(message, time / kSecond);
      } else {
        set_field(message, field, value);
      }
    }

    std::istringstream required{std::string(required_fields(Message::kType))};
    for (std::string field; required >> field;) {
      if (!given.contains(field)) {
        fail(node, std::string("message ") + Message::kType + " needs " + field);
      }
    }

    // The IPO quoting message always has locate 0, whatever stock it names.
    if (!given.contains("stock_locate")) {
      if (has_stock && Message::kType != 'K') {
        message.stock_locate = locate_of(stock);
      } else if (!has_stock && needs_locate(Message::kType)) {
        fail(node, std::string("message ") + Message::kType + " needs stock or locate");
      }
    }
    message.timestamp = time_;

    Bytes bytes = encode(message);
    bytes.resize(length);
    return bytes;
  }

  template <class Message>
  static void set_release_time(Message& message, std::uint64_t seconds) {
    if constexpr (requires { message.ipo_quotation_release_time; }) {
      message.ipo_quotation_release_time = static_cast<std::uint32_t>(seconds);
    }
  }

  template <class... Messages>
  bool build_type(char type, const YAML::Node& node, Bytes& stream,
                  itch::MessageList<Messages...>) {
    return ((type == Messages::kType && (append_bytes(stream, build<Messages>(node)), true)) ||
            ...);
  }

  void read_raw(const YAML::Node& node, const YAML::Node& raw, Bytes& stream) const {
    if (node.size() != 1) {
      fail(node, "raw stands alone: it is the whole message");
    }
    Bytes bytes;
    int high = -1;
    for (const char c : text_of(raw)) {
      if (c == ' ') {
        continue;
      }
      const int digit = is_digit(c)              ? c - '0'
                        : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                        : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                                                 : -1;
      if (digit < 0) {
        fail(raw, "raw is written in hexadecimal, such as \"7A 00 01\"");
      }
      if (high < 0) {
        high = digit;
      } else {
        bytes.push_back(static_cast<std::byte>(high * 16 + digit));
        high = -1;
      }
    }
    if (high >= 0) {
      fail(raw, "raw has an odd number of hexadecimal digits");
    }
    if (bytes.size() > 0xFFFF) {
      fail(raw, "a message has at most 65535 bytes");
    }
    append_bytes(stream, bytes);
  }

  void read_message(const YAML::Node& node, Bytes& stream) {
    if (!node.IsMap()) {
      fail(node, "a message is a mapping, such as {type: S, event: O}");
    }
    YAML::Node type;
    for (const auto& entry : node) {
      if (entry.first.IsScalar() && entry.first.Scalar() == "raw") {
        read_raw(node, entry.second, stream);
        return;
      }
      if (entry.first.IsScalar() && entry.first.Scalar() == "type") {
        type.reset(entry.second);
      }
    }
    if (!type.IsScalar()) {
      fail(node, "a message needs a type, or raw");
    }
    const std::string& letter = type.Scalar();
    if (letter.size() != 1 || !build_type(letter[0], node, stream, itch::AllMessages{})) {
      fail(type, "unknown message type " + letter + ": use raw to send other bytes");
    }
  }

  void read_stocks(const YAML::Node& stocks) {
    if (!stocks.IsMap()) {
      fail(stocks, "stocks maps each name to its locate, such as {ABC: 1}");
    }
    std::set<std::string> seen;
    for (const auto& entry : stocks) {
      const std::string name = key_of(entry.first, seen);
      assign(stocks_[name], entry.second);
    }
  }

  std::string_view name_;
  std::map<std::string, std::uint16_t> stocks_;
  itch::TimestampNs time_ = 0;
};

}  // namespace

Bytes parse_scenario(std::string_view yaml, std::string_view name) {
  try {
    return Reader(name).read(YAML::Load(std::string(yaml)));
  } catch (const YAML::Exception& error) {
    throw ScenarioError(name, line_of(error.mark), error.msg);
  }
}

Bytes read_scenario(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  std::ostringstream text;
  if (!file || !(text << file.rdbuf())) {
    throw std::runtime_error("can't read " + path.string());
  }
  return parse_scenario(text.str(), path.string());
}

}  // namespace itchgen
