#include <sys/utsname.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

#include <CLI/CLI.hpp>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include "build_info.hpp"
#include "itch/book/book_builder.hpp"
#include "itch/endian.hpp"
#include "itch/feed/decoder.hpp"
#include "itch/feed/reader.hpp"
#include "itch/handler.hpp"
#include "itch_cli/bench.hpp"
#include "itch_cli/exit_codes.hpp"
#include "itch_cli/options.hpp"
#include "itch_cli/report.hpp"

namespace itch::cli {
namespace {

// Tells the compiler that the object is used, so the work that filled it can't be left out.
inline void keep(const void* object) { asm volatile("" : : "r"(object) : "memory"); }

struct KeepMessages {
  template <class Message>
  void on(const Message& message, const MessageContext& /*context*/) {
    keep(&message);
  }
  void on_unknown(char type, std::span<const std::byte> /*body*/, const MessageContext& /*c*/) {
    keep(&type);
  }
  void on_malformed(char type, std::span<const std::byte> /*body*/, const MessageContext& /*c*/) {
    keep(&type);
  }
};

struct KeepRecords {
  void on_trade(const TradeRecord& record) { keep(&record); }
  void on_quote(const TopOfBookRecord& record) { keep(&record); }
  void on_violation(const ViolationRecord& record) { keep(&record); }
};

using Books = book::BookBuilder<KeepRecords>;

// The whole stream, unzipped. It is kept in pieces so that it never has to be copied to grow.
struct Unzipped {
  static constexpr std::size_t kPieceBytes = std::size_t{64} << 20U;
  std::vector<std::vector<std::byte>> pieces;  // whole messages, each with its length in front
};

// Reads up to `limit` messages, handing each to `use`.
template <class Use>
feed::StreamReport read(const std::string& input, std::optional<std::uint64_t> limit, Use use,
                        const feed::ReaderOptions& how = {}) {
  feed::Reader reader(input, how);
  std::uint64_t taken = 0;
  while (!limit || taken < *limit) {
    const auto body = reader.next();
    if (body.empty()) {
      break;
    }
    use(body, ++taken);
  }
  return reader.report();
}

bool failed(const feed::StreamReport& report) {
  return report.end == feed::StreamEnd::kDamaged || report.end == feed::StreamEnd::kReadError;
}

Unzipped unzip(const std::string& input, std::optional<std::uint64_t> limit) {
  Unzipped all;
  read(input, limit, [&](std::span<const std::byte> body, std::uint64_t /*sequence*/) {
    if (all.pieces.empty() || all.pieces.back().size() + 2 + body.size() > Unzipped::kPieceBytes) {
      all.pieces.emplace_back().reserve(Unzipped::kPieceBytes);
    }
    std::vector<std::byte>& piece = all.pieces.back();
    piece.push_back(static_cast<std::byte>(body.size() >> 8U));
    piece.push_back(static_cast<std::byte>(body.size() & 0xFFU));
    piece.insert(piece.end(), body.begin(), body.end());
  });
  return all;
}

template <Handler H>
std::uint64_t decode_all(const Unzipped& stream, H& handler) {
  std::uint64_t sequence = 0;
  for (const std::vector<std::byte>& piece : stream.pieces) {
    for (std::size_t at = 0; at < piece.size();) {
      const std::size_t size = load_be16(piece.data() + at);
      feed::decode(std::span(piece).subspan(at + 2, size), MessageContext{++sequence}, handler);
      at += 2 + size;
    }
  }
  return sequence;
}

struct Measurement {
  BenchMode mode{};
  feed::ReaderOptions reader{};  // used by e2e only
  std::uint64_t messages = 0;
  std::vector<double> seconds;
};

template <class Work>
double timed(Work work) {
  const auto start = std::chrono::steady_clock::now();
  work();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// One run. Books are made before the clock starts and freed after it stops.
double run_once(Measurement& m, const BenchOptions& options, const Unzipped& stream) {
  std::uint64_t& messages = m.messages;
  KeepRecords sink;
  const auto books = std::make_unique<Books>(sink);
  switch (m.mode) {
    case BenchMode::kDecode: {
      KeepMessages handler;
      return timed([&] { messages = decode_all(stream, handler); });
    }
    case BenchMode::kBook:
      return timed([&] { messages = decode_all(stream, *books); });
    case BenchMode::kEndToEnd:
      return timed([&] {
        read(
            options.input, options.max_messages,
            [&](std::span<const std::byte> body, std::uint64_t sequence) {
              feed::decode(body, MessageContext{sequence}, *books);
              messages = sequence;
            },
            m.reader);
      });
  }
  return 0;
}

std::string_view name(BenchMode mode) {
  switch (mode) {
    case BenchMode::kDecode:
      return "decode";
    case BenchMode::kBook:
      return "book";
    case BenchMode::kEndToEnd:
      return "e2e";
  }
  return "";
}

std::string processor() {
#ifdef __APPLE__
  char text[256] = {};
  std::size_t size = sizeof text - 1;
  if (sysctlbyname("machdep.cpu.brand_string", text, &size, nullptr, 0) == 0) {
    return text;
  }
#else
  std::ifstream info("/proc/cpuinfo");
  for (std::string line; std::getline(info, line);) {
    if (line.starts_with("model name")) {
      return line.substr(line.find(':') + 2);
    }
  }
#endif
  return "unknown processor";
}

void print(std::ostream& out, const BenchOptions& options,
           const std::vector<Measurement>& measurements) {
  utsname system{};
  uname(&system);
  out << "machine: " << processor() << ", " << std::thread::hardware_concurrency() << " CPUs, "
      << system.sysname << ' ' << system.release << ' ' << system.machine << '\n'
      << "compiler: " << __VERSION__ << '\n'
      << "flags: " << ITCH_BUILD_FLAGS << '\n'
      << "commit: " << ITCH_COMMIT << '\n'
      << "input: " << options.input << '\n'
      << "repetitions: " << options.repetitions << "\n\n"
      << "mode    threads  inflate     messages    median M msg/s   min   max   median ns/msg\n";
  out << std::fixed;
  for (const Measurement& m : measurements) {
    const auto [fastest, slowest] = std::ranges::minmax(m.seconds);
    const double middle = median(m.seconds);
    const auto messages = static_cast<double>(m.messages);
    const bool reads = m.mode == BenchMode::kEndToEnd;
    out << std::left << std::setw(6) << name(m.mode) << std::right << std::setw(9)
        << (reads ? std::to_string(m.reader.threads) : "-") << "  " << std::left << std::setw(7)
        << (reads ? name_of(m.reader.inflate) : "-") << std::right << std::setw(13) << m.messages
        << std::setprecision(2) << std::setw(18) << messages / middle / 1e6 << std::setw(8)
        << messages / slowest / 1e6 << std::setw(8) << messages / fastest / 1e6 << std::setw(16)
        << middle * 1e9 / messages << '\n';
  }
  out << "\nruns (seconds):\n" << std::setprecision(6);
  for (const Measurement& m : measurements) {
    out << name(m.mode);
    if (m.mode == BenchMode::kEndToEnd) {
      out << " threads=" << m.reader.threads << " inflate=" << name_of(m.reader.inflate);
    }
    out << ':';
    for (const double seconds : m.seconds) {
      out << ' ' << seconds;
    }
    out << '\n';
  }
}

std::optional<BenchMode> mode_named(std::string_view text) {
  for (const BenchMode mode : {BenchMode::kDecode, BenchMode::kBook, BenchMode::kEndToEnd}) {
    if (text == name(mode)) {
      return mode;
    }
  }
  return std::nullopt;
}

// The values of a comma-separated list, each read by `named`.
template <class Value, class Named>
std::vector<Value> list_in(const std::string& option, const std::string& list, Named named,
                           const std::string& wanted) {
  std::vector<Value> values;
  for (std::size_t start = 0;;) {
    const std::size_t comma = list.find(',', start);
    const std::string word = list.substr(start, comma - start);
    const std::optional<Value> value = named(word);
    if (!value) {
      throw CLI::ValidationError(option, "not " + wanted + ": '" + word + "'");
    }
    values.push_back(*value);
    if (comma == std::string::npos) {
      return values;
    }
    start = comma + 1;
  }
}

std::optional<std::uint32_t> threads_named(std::string_view text) {
  if (text == "1") {
    return 1;
  }
  if (text == "2") {
    return 2;
  }
  return std::nullopt;
}

// Every mode asked for, run as often as asked. The kinds of e2e take turns, so that a busy
// moment doesn't fall on one of them alone.
std::vector<Measurement> measure(const BenchOptions& options, const Unzipped& stream) {
  std::vector<Measurement> measurements;
  for (const BenchMode mode : options.modes) {
    const std::size_t first = measurements.size();
    if (mode == BenchMode::kEndToEnd) {
      for (const std::uint32_t threads : options.threads) {
        for (const feed::Inflate inflate : options.inflate) {
          measurements.push_back(
              {.mode = mode, .reader = {.threads = threads, .inflate = inflate}, .seconds = {}});
        }
      }
    } else {
      measurements.push_back({.mode = mode, .seconds = {}});
    }
    for (std::uint32_t i = 0; i < options.repetitions; ++i) {
      for (std::size_t at = first; at < measurements.size(); ++at) {
        measurements[at].seconds.push_back(run_once(measurements[at], options, stream));
      }
    }
  }
  return measurements;
}

int cannot_open(const std::string& input, const std::system_error& error, std::ostream& err) {
  err << "itch: cannot open " << input << ": " << error.code().message() << '\n';
  return kFailed;
}

// Counts the messages of a stream by type.
struct Tally {
  output::Summary counts;

  template <class Message>
  void on(const Message& /*message*/, const MessageContext& /*context*/) {
    counts.count(Message::kType);
  }
  void on_unknown(char /*type*/, std::span<const std::byte> /*body*/, const MessageContext& /*c*/) {
    ++counts.unknown_messages;
  }
  void on_malformed(char /*type*/, std::span<const std::byte> /*body*/,
                    const MessageContext& /*c*/) {
    ++counts.malformed_messages;
  }
};

}  // namespace

double median(std::vector<double> values) {
  std::ranges::sort(values);
  const std::size_t half = values.size() / 2;
  return values.size() % 2 != 0 ? values[half] : (values[half - 1] + values[half]) / 2;
}

CLI::App* add_bench_command(CLI::App& app, BenchOptions& options) {
  CLI::App* bench = app.add_subcommand("bench", "Measure how many messages a second are handled");
  bench->add_option("--input", options.input, "An ITCH file, gzipped or not")
      ->required()
      ->type_name("FILE")
      ->check([](const std::string& input) {
        return input == "-" ? std::string("standard input can't be read more than once")
                            : std::string();
      });
  bench
      ->add_option_function<std::string>(
          "--mode",
          [&options](const std::string& list) {
            options.modes = list_in<BenchMode>("--mode", list, mode_named, "decode, book or e2e");
          },
          "What to measure, from decode, book and e2e (all three)")
      ->type_name("A,B");
  bench->add_option("--repetitions", options.repetitions, "Runs of each mode (5)")
      ->check(CLI::Range(1, 1000));
  bench->add_option("--max-messages", options.max_messages, "Only use this many messages")
      ->check(CLI::PositiveNumber);
  bench
      ->add_option_function<std::string>(
          "--threads",
          [&options](const std::string& list) {
            options.threads = list_in<std::uint32_t>("--threads", list, threads_named, "1 or 2");
          },
          "Thread counts to measure e2e with, from 1 and 2 (1)")
      ->type_name("1,2");
  bench
      ->add_option_function<std::string>(
          "--inflate",
          [&options](const std::string& list) {
            options.inflate =
                list_in<feed::Inflate>("--inflate", list, inflate_named, "zlib or zlib-ng");
          },
          "Libraries to measure e2e with, from zlib and zlib-ng (zlib)")
      ->type_name("A,B");
  return bench;
}

CLI::App* add_stats_command(CLI::App& app, std::string& input) {
  CLI::App* stats = app.add_subcommand("stats", "Count the messages of a stream by type");
  stats->add_option("input", input, "An ITCH file, gzipped or not; - for standard input")
      ->required()
      ->type_name("FILE");
  return stats;
}

int run_bench(const BenchOptions& options, std::ostream& out, std::ostream& err) {
  try {
    // One pass first: it finds a bad file before anything is measured, counts what there is and
    // leaves the file in the system's cache.
    const feed::StreamReport report =
        read(options.input, options.max_messages, [](auto /*body*/, auto /*sequence*/) {});
    if (failed(report) || report.messages == 0) {
      err << "itch: nothing to measure: the input is "
          << (failed(report) ? "damaged or unreadable" : "empty") << '\n';
      return kFailed;
    }
    const bool from_memory = std::ranges::any_of(
        options.modes, [](BenchMode mode) { return mode != BenchMode::kEndToEnd; });
    const Unzipped stream = from_memory ? unzip(options.input, options.max_messages) : Unzipped{};

    const std::vector<Measurement> measurements = measure(options, stream);
    if (report.end == feed::StreamEnd::kTruncated) {
      out << "truncated stream: stopped cleanly\n";
    }
    print(out, options, measurements);
  } catch (const std::system_error& error) {
    return cannot_open(options.input, error, err);
  }
  return kSucceeded;
}

int run_stats(const std::string& input, std::ostream& out, std::ostream& err) {
  Tally tally;
  try {
    const feed::StreamReport report =
        read(input, std::nullopt, [&](std::span<const std::byte> body, std::uint64_t sequence) {
          feed::decode(body, MessageContext{sequence}, tally);
        });
    if (failed(report)) {
      err << "itch: the input is damaged or unreadable after " << report.messages << " messages\n";
      return kFailed;
    }
    tally.counts.truncated = report.end == feed::StreamEnd::kTruncated;
    tally.counts.messages_read = report.messages;
    tally.counts.bytes_read = report.bytes;
  } catch (const std::system_error& error) {
    return cannot_open(input, error, err);
  }
  if (tally.counts.truncated) {
    out << "truncated stream: stopped cleanly\n";
  }
  report_messages(out, tally.counts);
  return kSucceeded;
}

}  // namespace itch::cli
