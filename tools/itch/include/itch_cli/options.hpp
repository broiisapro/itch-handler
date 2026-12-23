#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "itch/feed/reader.hpp"
#include "itch/types.hpp"

namespace CLI {
class App;
}

namespace itch::cli {

struct ReplayOptions {
  std::string input{};          // a file, or - for standard input
  std::filesystem::path out{};  // the folder for the output files
  // Only these stocks are written. Empty means all. The books always see every message.
  std::vector<std::string> symbols{};
  std::optional<TimestampNs> from{};   // nothing earlier is written
  std::optional<TimestampNs> until{};  // the replay stops at the first message from this time on
  std::optional<std::uint64_t> max_messages{};
  bool summary = false;  // print the counts at the end
  // How the input is read: --threads and --inflate. The output is the same with any of them.
  feed::ReaderOptions reader{};
};

// The names --inflate takes, and back.
std::optional<feed::Inflate> inflate_named(std::string_view name);
std::string_view name_of(feed::Inflate inflate);

// Adds what says where the output goes and what of it: --out, --symbols, --from, --until,
// --max-messages and --summary.
void add_output_options(CLI::App& command, ReplayOptions& options);

// Adds `replay` to the command line. Parsing fills `options` and throws CLI::ParseError when the
// command is used wrongly.
CLI::App* add_replay_command(CLI::App& app, ReplayOptions& options);

}  // namespace itch::cli
