#include "itch_cli/dump.hpp"

#include <CLI/CLI.hpp>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>

#include "itch/feed/decoder.hpp"
#include "itch/feed/reader.hpp"
#include "itch/handler.hpp"
#include "itch/messages.hpp"
#include "itch_cli/exit_codes.hpp"

namespace itch::cli {
namespace {

// The type characters of every message there is.
template <class... Messages>
std::string types_of(MessageList<Messages...> /*all*/) {
  return {Messages::kType...};
}

// Adds text that may hold anything, so that it can't break a line or a field apart.
void add_text(std::string& line, std::string_view text) {
  constexpr std::string_view kDigits = "0123456789abcdef";
  for (const char character : text) {
    const auto byte = static_cast<unsigned char>(character);
    if (byte > ' ' && byte < 0x7F && byte != '\\') {
      line += character;
    } else {
      line += "\\x";
      line += kDigits[byte >> 4U];
      line += kDigits[byte & 0xFU];
    }
  }
}

template <class Value>
void add_value(std::string& line, const Value& value) {
  if constexpr (std::same_as<Value, char>) {
    // A blank character field is empty, like the padding of a text field.
    add_text(line, value == ' ' ? std::string_view{} : std::string_view(&value, 1));
  } else if constexpr (std::unsigned_integral<Value>) {
    line += std::to_string(value);
  } else if constexpr (requires { value.raw.data(); }) {
    add_text(line, value.view());
  } else {
    line += std::to_string(value.raw);  // a price
  }
}

class Lines {
 public:
  Lines(std::ostream& out, std::string_view types) : out_(out), types_(types) {}

  template <class Message>
  void on(const Message& message, const MessageContext& context) {
    if (!start(Message::kType, context)) {
      return;
    }
    std::apply(
        [&](const auto&... field) {
          ((line_.append(1, ' ').append(field.name).append(1, '='),
            add_value(line_, message.*field.member)),
           ...);
        },
        Message::kFields);
    finish();
  }

  void on_unknown(char type, std::span<const std::byte> body, const MessageContext& context) {
    sized(type, " unknown_bytes=", body.size(), context);
  }
  void on_malformed(char type, std::span<const std::byte> body, const MessageContext& context) {
    sized(type, " malformed_bytes=", body.size(), context);
  }

 private:
  bool start(char type, const MessageContext& context) {
    if (!types_.empty() && types_.find(type) == std::string_view::npos) {
      return false;
    }
    line_ = "seq=" + std::to_string(context.sequence) + " type=";
    add_text(line_, {&type, 1});
    return true;
  }

  void sized(char type, std::string_view label, std::size_t size, const MessageContext& context) {
    if (start(type, context)) {
      line_.append(label).append(std::to_string(size));
      finish();
    }
  }

  void finish() {
    line_ += '\n';
    out_ << line_;
  }

  std::ostream& out_;
  std::string_view types_;
  std::string line_;
};

// The characters in "A,E,D", each one a type that exists.
std::string types_in(const std::string& list) {
  const std::string known = types_of(AllMessages{});
  std::string types;
  for (std::size_t start = 0;;) {
    const std::size_t comma = list.find(',', start);
    const std::string word = list.substr(start, comma - start);
    if (word.size() != 1 || known.find(word.front()) == std::string::npos) {
      throw CLI::ValidationError("--types", "not a message type: '" + word + "'");
    }
    types += word;
    if (comma == std::string::npos) {
      return types;
    }
    start = comma + 1;
  }
}

}  // namespace

CLI::App* add_dump_command(CLI::App& app, DumpOptions& options) {
  CLI::App* dump = app.add_subcommand("dump", "Print every message with its fields, one a line");
  dump->add_option("input", options.input, "An ITCH file, gzipped or not; - for standard input")
      ->required()
      ->type_name("FILE");
  dump->add_option_function<std::string>(
          "--types", [&options](const std::string& list) { options.types = types_in(list); },
          "Print only these message types")
      ->type_name("A,E,D");
  return dump;
}

int run_dump(const DumpOptions& options, std::ostream& out, std::ostream& err) {
  Lines lines(out, options.types);
  const std::string name = options.input == "-" ? "standard input" : options.input;
  try {
    feed::Reader reader(options.input);
    std::uint64_t sequence = 0;
    while (out) {
      const auto body = reader.next();
      if (body.empty()) {
        break;
      }
      feed::decode(body, MessageContext{++sequence}, lines);
    }
    if (!out.flush()) {
      err << "itch: cannot write the output\n";
      return kFailed;
    }
    const feed::StreamReport& report = reader.report();
    if (report.end == feed::StreamEnd::kDamaged || report.end == feed::StreamEnd::kReadError) {
      err << "itch: the input is damaged or unreadable after " << report.messages << " messages\n";
      return kFailed;
    }
    if (report.messages == 0) {
      err << "itch: no whole message in " << name
          << ": not an ITCH file, or cut off at the very start\n";
      return kFailed;
    }
    if (report.end == feed::StreamEnd::kTruncated) {
      err << "truncated stream: stopped cleanly\n";
    }
  } catch (const std::system_error& error) {
    err << "itch: cannot open " << options.input << ": " << error.code().message() << '\n';
    return kFailed;
  }
  return kSucceeded;
}

}  // namespace itch::cli
