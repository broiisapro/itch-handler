#pragma once

#include <CLI/CLI.hpp>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <system_error>

#include "itch/feed/reader.hpp"
#include "itch/feed/replay.hpp"
#include "itch/net/listener.hpp"
#include "itch/output/writer.hpp"
#include "itch_cli/bench.hpp"
#include "itch_cli/dump.hpp"
#include "itch_cli/exit_codes.hpp"
#include "itch_cli/listen.hpp"
#include "itch_cli/options.hpp"
#include "itch_cli/replay.hpp"
#include "itch_cli/report.hpp"

namespace itch::cli {

// Reads a stream to its end and writes the output folder. A cut-off input is not a failure. Damaged
// input, input without a single whole message, books that don't add up at the end and output that
// can't be written are, and then there is no summary.json.
template <template <book::Sink> class Books>
int run_stream(feed::Reader& reader, const ReplayOptions& options, std::ostream& out,
               std::ostream& err) {
  output::OutputWriter writer(options.out);
  Replay<Books> replay(options, writer);
  while (writer.error().empty() && !replay.done() && feed::replay_one(reader, replay)) {
  }

  const feed::StreamReport& stream = reader.report();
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

  // Anything that isn't ITCH would otherwise pass as a stream cut off before its first message.
  // When the output can't be written nothing is read, and that is the error to report.
  if (stream.messages == 0 && writer.error().empty()) {
    err << "itch: no whole message in " << (options.input == "-" ? "standard input" : options.input)
        << ": not an ITCH file, or cut off at the very start\n";
    return kFailed;
  }

  if (const std::string problem = replay.book_problem(); !problem.empty()) {
    err << "itch: the books don't add up: " << problem << '\n';
    return kFailed;
  }

  const output::Summary summary = replay.summary(stream.end == feed::StreamEnd::kTruncated);
  if (!writer.finish(summary)) {
    err << "itch: " << writer.error() << '\n';
    return kFailed;
  }
  // A mistyped name would otherwise look like a stock that never traded.
  if (const auto missing = replay.missing_symbols(); !missing.empty()) {
    const char* separator = "itch: no directory message for: ";
    for (const std::string& name : missing) {
      err << separator << name;
      separator = ", ";
    }
    err << '\n';
  }
  report(out, summary, replay.book_counts().violations.unexplained_in_continuous_session(),
         options.summary);
  return kSucceeded;
}

// Replays a file or standard input.
template <template <book::Sink> class Books>
int run_replay(const ReplayOptions& options, std::ostream& out, std::ostream& err) {
  std::optional<feed::Reader> reader;
  try {
    reader.emplace(options.input, options.reader);
  } catch (const std::system_error& error) {
    err << "itch: cannot open " << options.input << ": " << error.code().message() << '\n';
    return kFailed;
  }
  return run_stream<Books>(*reader, options, out, err);
}

// The same from the network, then says what it took to get everything.
template <template <book::Sink> class Books>
int run_listen(const ListenOptions& options, std::ostream& out, std::ostream& err) {
  std::unique_ptr<net::Listener> listener;
  try {
    listener = std::make_unique<net::Listener>(options.network);
  } catch (const std::system_error& error) {
    err << "itch: cannot listen on " << options.replay.input << ": " << error.code().message()
        << '\n';
    return kFailed;
  }
  // The reader owns the listener from here on, so the counts live as long as the reader.
  const net::ListenerCounts& counts = listener->counts();
  feed::Reader reader(std::move(listener));
  const int code = run_stream<Books>(reader, options.replay, out, err);
  if (counts.first_missing != 0) {
    err << "itch: messages " << counts.first_missing << " to " << counts.last_missing
        << " never came\n";
  }
  // Gaps are only known to be filled when the stream was followed to the end of the session.
  if (code == kSucceeded && !options.replay.max_messages && !options.replay.until) {
    out << "received " << counts.packets << " packets: " << counts.gaps << " gaps filled by "
        << counts.requests << " requests, ";
  } else {
    out << "received " << counts.packets << " packets: " << counts.gaps << " gaps found, "
        << counts.requests << " requests, ";
  }
  out << counts.duplicates << " duplicates\n";
  return code;
}

// The whole program: reads the command line and runs what it asks for.
template <template <book::Sink> class Books>
int run(int argc, const char* const* argv, std::ostream& out, std::ostream& err) {
  CLI::App app{"Reads Nasdaq TotalView-ITCH 5.0 and rebuilds the order books", "itch"};
  ReplayOptions options;
  add_replay_command(app, options);
  BenchOptions bench_options;
  const CLI::App* bench = add_bench_command(app, bench_options);
  std::string stats_input;
  const CLI::App* stats = add_stats_command(app, stats_input);
  DumpOptions dump_options;
  const CLI::App* dump = add_dump_command(app, dump_options);
  ListenOptions listen_options;
  const CLI::App* listen = add_listen_command(app, listen_options);
  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError& error) {
    // --help arrives here too, with exit code 0.
    return app.exit(error, out, err) == 0 ? kSucceeded : kWrongUsage;
  }
  if (bench->parsed()) {
    return run_bench(bench_options, out, err);
  }
  if (stats->parsed()) {
    return run_stats(stats_input, out, err);
  }
  if (dump->parsed()) {
    return run_dump(dump_options, out, err);
  }
  if (listen->parsed()) {
    return run_listen<Books>(listen_options, out, err);
  }
  return run_replay<Books>(options, out, err);
}

}  // namespace itch::cli
