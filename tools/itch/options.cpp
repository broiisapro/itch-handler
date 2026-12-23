#include "itch_cli/options.hpp"

#include <CLI/CLI.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace itch::cli {
namespace {

// "HH:MM" as nanoseconds since midnight.
std::optional<TimestampNs> time_of_day(std::string_view text) {
  const auto digit = [&](std::size_t at) { return text[at] >= '0' && text[at] <= '9'; };
  if (text.size() != 5 || text[2] != ':' || !digit(0) || !digit(1) || !digit(3) || !digit(4)) {
    return std::nullopt;
  }
  const auto two = [&](std::size_t at) {
    return static_cast<TimestampNs>((text[at] - '0') * 10 + (text[at + 1] - '0'));
  };
  const TimestampNs hours = two(0);
  const TimestampNs minutes = two(3);
  if (hours > 23 || minutes > 59) {
    return std::nullopt;
  }
  return (hours * 60 + minutes) * 60 * 1'000'000'000;
}

// The names in "AAPL,MSFT". CLI11's own splitting drops an empty one without a word.
std::vector<std::string> names(const std::string& list) {
  std::vector<std::string> names;
  for (std::size_t start = 0;;) {
    const std::size_t comma = list.find(',', start);
    const std::string name = list.substr(start, comma - start);
    if (name.empty() || name.size() > 8) {
      throw CLI::ValidationError("--symbols", "a stock name has 1 to 8 characters: '" + name + "'");
    }
    names.push_back(name);
    if (comma == std::string::npos) {
      return names;
    }
    start = comma + 1;
  }
}

void add_time(CLI::App& app, const std::string& name, std::optional<TimestampNs>& into,
              const std::string& help) {
  app.add_option_function<std::string>(
         name,
         [&into, name](const std::string& text) {
           into = time_of_day(text);
           if (!into) {
             throw CLI::ValidationError(name, "not a time as HH:MM: " + text);
           }
         },
         help)
      ->type_name("HH:MM");
}

}  // namespace

std::optional<feed::Inflate> inflate_named(std::string_view name) {
  for (const feed::Inflate inflate : {feed::Inflate::kZlib, feed::Inflate::kZlibNg}) {
    if (name == name_of(inflate)) {
      return inflate;
    }
  }
  return std::nullopt;
}

std::string_view name_of(feed::Inflate inflate) {
  return inflate == feed::Inflate::kZlibNg ? "zlib-ng" : "zlib";
}

void add_output_options(CLI::App& command, ReplayOptions& options) {
  command.add_option("--out", options.out, "Folder for the output files")
      ->required()
      ->type_name("DIR");
  command
      .add_option_function<std::string>(
          "--symbols", [&options](const std::string& text) { options.symbols = names(text); },
          "Write only these stocks")
      ->type_name("A,B");
  add_time(command, "--from", options.from, "Write nothing earlier than this market time");
  add_time(command, "--until", options.until, "Stop at this market time");
  command
      .add_option_function<std::string>(
          "--max-messages",
          [&options](const std::string& text) {
            std::uint64_t count = 0;
            if (text.starts_with('-') || !CLI::detail::lexical_cast(text, count) || count == 0) {
              throw CLI::ValidationError("--max-messages", "not a number above 0: " + text);
            }
            options.max_messages = count;
          },
          "Stop after this many messages")
      ->type_name("N");
  command.add_flag("--summary", options.summary, "Print the counts at the end");
  command.callback([&options] {
    if (options.from && options.until && *options.from >= *options.until) {
      throw CLI::ValidationError("--from", "must be earlier than --until");
    }
  });
}

CLI::App* add_replay_command(CLI::App& app, ReplayOptions& options) {
  CLI::App* replay = app.add_subcommand(
      "replay", "Read a stream, rebuild the books and write quotes, trades and a summary");
  app.require_subcommand(1);

  replay->add_option("input", options.input, "An ITCH file, gzipped or not; - for standard input")
      ->required()
      ->type_name("FILE");
  add_output_options(*replay, options);
  replay->add_option("--threads", options.reader.threads, "2 unzips on a second thread (1)")
      ->check(CLI::Range(1, 2))
      ->type_name("N");
  replay
      ->add_option_function<std::string>(
          "--inflate",
          [&options](const std::string& text) {
            const std::optional<feed::Inflate> inflate = inflate_named(text);
            if (!inflate) {
              throw CLI::ValidationError("--inflate", "not zlib or zlib-ng: " + text);
            }
            options.reader.inflate = *inflate;
          },
          "The library that unzips (zlib)")
      ->type_name("NAME");

  return replay;
}

}  // namespace itch::cli
