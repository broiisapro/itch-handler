#pragma once

#include <CLI/CLI.hpp>
#include <optional>
#include <ostream>
#include <system_error>

#include "itch/feed/reader.hpp"
#include "itch/feed/replay.hpp"
#include "itch/output/writer.hpp"
#include "itch_cli/options.hpp"
#include "itch_cli/replay.hpp"
#include "itch_cli/report.hpp"

namespace itch::cli {

// The exit codes of the program.
inline constexpr int kSucceeded = 0;
inline constexpr int kFailed = 1;
inline constexpr int kWrongUsage = 2;

// Runs one replay. A cut-off input is not a failure; damaged input and output that can't be
// written are, and then there is no summary.json.
template <template <book::Sink> class Books>
int run_replay(const ReplayOptions& options, std::ostream& out, std::ostream& err) {
  std::optional<feed::Reader> reader;
  try {
    reader.emplace(options.input);
  } catch (const std::system_error& error) {
    err << "itch: cannot open " << options.input << ": " << error.code().message() << '\n';
    return kFailed;
  }

  output::OutputWriter writer(options.out);
  Replay<Books> replay(options, writer);
  while (writer.error().empty() && !replay.done() && feed::replay_one(*reader, replay)) {
  }

  const feed::StreamReport& stream = reader->report();
  if (stream.end == feed::StreamEnd::kDamaged || stream.end == feed::StreamEnd::kReadError) {
    err << "itch: the input is "
        << (stream.end == feed::StreamEnd::kDamaged ? "damaged" : "unreadable") << " after "
        << stream.messages << " messages";
    if (stream.error) {
      err << ": " << stream.error.message();
    }
    err << '\n';
    return kFailed;
  }

  const output::Summary summary = replay.summary(stream.end == feed::StreamEnd::kTruncated);
  if (!writer.finish(summary)) {
    err << "itch: " << writer.error() << '\n';
    return kFailed;
  }
  report(out, summary, replay.book_counts().violations.unexplained_in_continuous_session(),
         options.summary);
  return kSucceeded;
}

// The whole program: reads the command line and runs what it asks for.
template <template <book::Sink> class Books>
int run(int argc, const char* const* argv, std::ostream& out, std::ostream& err) {
  CLI::App app{"Reads Nasdaq TotalView-ITCH 5.0 and rebuilds the order books", "itch"};
  ReplayOptions options;
  add_replay_command(app, options);
  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError& error) {
    // --help arrives here too, with exit code 0.
    return app.exit(error, out, err) == 0 ? kSucceeded : kWrongUsage;
  }
  return run_replay<Books>(options, out, err);
}

}  // namespace itch::cli
