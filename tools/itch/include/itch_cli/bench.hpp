#pragma once

#include <cstdint>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "itch/feed/reader.hpp"

namespace CLI {
class App;
}

namespace itch::cli {

enum class BenchMode {
  kDecode,    // decoding, with the whole stream already unzipped in memory
  kBook,      // decoding and the order books, from memory
  kEndToEnd,  // reading and unzipping the file, decoding and the books
};

struct BenchOptions {
  std::string input;  // a file; it is read more than once
  std::vector<BenchMode> modes{BenchMode::kDecode, BenchMode::kBook, BenchMode::kEndToEnd};
  std::uint32_t repetitions = 5;
  // e2e is measured once for every pair of these. The other modes don't read the file.
  std::vector<std::uint32_t> threads{1};
  std::vector<feed::Inflate> inflate{feed::Inflate::kZlib};
  std::optional<std::uint64_t> max_messages{};
};

// The middle value, or the mean of the middle two. `values` must not be empty.
double median(std::vector<double> values);

// Adds `bench` and `stats` to the command line.
CLI::App* add_bench_command(CLI::App& app, BenchOptions& options);
CLI::App* add_stats_command(CLI::App& app, std::string& input);

// Both return the program's exit code. The figures of run_bench are only as good as the machine
// is quiet: it says what was measured, not that nothing else was running.
int run_bench(const BenchOptions& options, std::ostream& out, std::ostream& err);
int run_stats(const std::string& input, std::ostream& out, std::ostream& err);

}  // namespace itch::cli
