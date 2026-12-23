#pragma once

#include <ostream>
#include <string>

namespace CLI {
class App;
}

namespace itch::cli {

struct DumpOptions {
  std::string input;  // a file, or - for standard input
  std::string types;  // the message types to print, one character each; empty means all
};

// Adds `dump` to the command line.
CLI::App* add_dump_command(CLI::App& app, DumpOptions& options);

// Prints one line for every message:
//
//   seq=3 type=D stock_locate=7 tracking_number=0 timestamp=34200000000002
//   order_reference_number=10
//
// seq counts every message of the stream from 1, also those --types leaves out. The fields are the
// ones in itch/messages.hpp, in the order they are sent. Numbers and prices are the whole numbers
// of the feed, so a price has four implied decimals (eight in a MWCB decline level). Text has its
// padding removed, and a byte that isn't a printable character, a space or a backslash is written
// as \xNN. A message of an unknown type, or of the wrong length, gives only unknown_bytes= or
// malformed_bytes=. Returns the program's exit code.
int run_dump(const DumpOptions& options, std::ostream& out, std::ostream& err);

}  // namespace itch::cli
