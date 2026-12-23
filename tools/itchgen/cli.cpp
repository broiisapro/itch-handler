#include "itchgen/cli.hpp"

#include <CLI/CLI.hpp>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <ostream>
#include <stdexcept>
#include <string>
#include <system_error>

#include "itchgen/day.hpp"
#include "itchgen/random.hpp"
#include "itchgen/scenario.hpp"
#include "itchgen/writer.hpp"

namespace itchgen {
namespace {

Compression compression_for(const std::filesystem::path& path) {
  return path.extension() == ".gz" ? Compression::kGzip : Compression::kNone;
}

// Takes `bytes` off the end of the file, as if a download had stopped there.
void cut_off(const std::filesystem::path& path, std::uint64_t bytes) {
  const std::uint64_t size = std::filesystem::file_size(path);
  if (bytes > size) {
    throw std::runtime_error("can't cut " + std::to_string(bytes) + " bytes off a file of " +
                             std::to_string(size));
  }
  std::filesystem::resize_file(path, size - bytes);
}

void create_folder_of(const std::filesystem::path& file) {
  const std::filesystem::path folder = file.parent_path();
  if (folder.empty()) {
    return;
  }
  std::error_code error;
  std::filesystem::create_directories(folder, error);
  if (error) {
    throw std::runtime_error("can't create the folder " + folder.string() + ": " + error.message());
  }
}

// What is in a made-up day, for comparing with what a replay of it finds.
void report_day(std::ostream& out, const DayCounts& day) {
  out << "stocks: " << day.stocks << "\nmessages by type:\n";
  for (std::size_t type = 0; type < day.by_type.size(); ++type) {
    if (day.by_type[type] != 0) {
      out << "  " << static_cast<char>(type) << "  " << day.by_type[type] << '\n';
    }
  }
  out << "orders added: " << day.orders_added << ", removed: " << day.orders_removed
      << ", resting: " << day.orders_resting << '\n'
      << "explained crossed books: " << day.explained_crossed_books << '\n';
}

// Half a file is worse than none.
void remove_partial(const std::filesystem::path& path) {
  std::error_code ignored;
  if (std::filesystem::is_regular_file(path, ignored)) {
    std::filesystem::remove(path, ignored);
  }
}

}  // namespace

int run_cli(int argc, const char* const* argv, std::ostream& out, std::ostream& err) {
  CLI::App app{
      "Writes ITCH 5.0 test streams: each message behind its 2-byte length.\n"
      "An output name that ends in .gz is gzipped.",
      "itchgen"};
  std::string scenario;
  std::string output;
  RandomOptions random;
  std::uint64_t cut = 0;
  bool made_up_day = false;
  auto* from_file = app.add_option("--scenario", scenario, "A list of messages in YAML");
  auto* from_seed = app.add_option("--random", random.messages,
                                   "A made-up trading day with this many valid messages");
  auto* from_day = app.add_flag(
      "--day", made_up_day, "A whole made-up trading day of 50 stocks, with a halt and crosses");
  auto* seed = app.add_option("--seed", random.seed, "The same seed gives the same stream");
  app.add_option("--out", output, "The file to write")->required();
  app.add_option("--cut", cut, "Leave this many bytes off the end of the file");
  app.add_option("--stocks", random.stocks, "Stocks in the random day")
      ->needs(from_seed)
      ->capture_default_str();
  app.add_option("--unknown-every", random.unknown_every,
                 "Add a message of an unknown type after every so many valid ones")
      ->needs(from_seed);
  app.add_option("--wrong-length-every", random.wrong_length_every,
                 "Add a message with the wrong length after every so many valid ones")
      ->needs(from_seed);
  from_file->excludes(from_seed);
  from_day->excludes(from_file)->excludes(from_seed);
  from_seed->needs(seed);
  from_day->needs(seed);

  try {
    app.parse(argc, argv);
    if (from_file->count() == 0 && from_seed->count() == 0 && !made_up_day) {
      throw CLI::RequiredError("--scenario, --random or --day");
    }
    if (seed->count() != 0 && from_seed->count() == 0 && !made_up_day) {
      throw CLI::RequiresError("--seed", "--random or --day");
    }
  } catch (const CLI::ParseError& error) {
    return app.exit(error, out, err);
  }

  try {
    // Everything that can be wrong is found before the output file is touched.
    Bytes stream;
    if (from_file->count() != 0) {
      stream = read_scenario(scenario);
    } else if (from_seed->count() != 0) {
      check_options(random);
    }
    create_folder_of(output);
    StreamWriter writer(output, compression_for(output));
    DayCounts day;
    try {
      if (from_file->count() != 0) {
        writer.write_raw(stream);
      } else if (made_up_day) {
        day = write_day(random.seed, writer);
      } else {
        write_random(random, writer);
      }
      writer.close();
      cut_off(output, cut);
    } catch (const std::exception&) {
      remove_partial(output);
      throw;
    }
    out << "wrote " << output << ": ";
    if (from_seed->count() != 0) {
      out << random.messages << " messages, ";
    } else if (made_up_day) {
      out << day.messages << " messages, ";
    }
    out << std::filesystem::file_size(output) << " bytes\n";
    if (made_up_day) {
      report_day(out, day);
    }
  } catch (const std::exception& error) {
    err << "itchgen: " << error.what() << '\n';
    return 1;
  }
  return 0;
}

}  // namespace itchgen
