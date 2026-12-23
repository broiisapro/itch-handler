// Runs itch_parser.sv on a file, a byte every clock, and prints how many clocks each type of
// message took and how many messages a second that is at a given clock:
//
//   Vitch_parser <file> <clock in MHz>
//
// A message's clocks are counted in the simulation, from the one that takes the first byte of its
// length to the one that takes the last byte of its body. For A, E and D the result also has to be
// there on the clock that takes the last byte, or the program fails.

#include <verilated.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <string>

#include "harness.hpp"

namespace {

struct Count {
  std::uint64_t messages = 0;
  std::uint64_t clocks = 0;
};

// Whether the parser has to give a result for a message with this type and length.
bool has_result(char type, unsigned length) {
  return (type == 'A' && length == 36) || (type == 'E' && length == 31) ||
         (type == 'D' && length == 19);
}

std::string name_of(char type) {
  const auto byte = static_cast<unsigned char>(type);
  if (byte > ' ' && byte < 0x7F) {
    return {type};
  }
  char escaped[5];
  std::snprintf(escaped, sizeof escaped, "\\x%02x", byte);
  return escaped;
}

void print_row(const std::string& type, const Count& count, double mhz) {
  const double each = static_cast<double>(count.clocks) / static_cast<double>(count.messages);
  std::printf("%-4s  %8llu  %14.2f  %18.2f\n", type.c_str(),
              static_cast<unsigned long long>(count.messages), each, mhz / each);
}

// Follows the lengths in the stream by itself, to know where each message starts and ends, and
// holds the parser to that.
class Timer {
 public:
  explicit Timer(Vitch_parser& top) : top_(top) {}

  // False once the stream says it is over, with a length of 0.
  bool take(std::uint8_t byte) {
    harness::clock(top_, true, byte);
    ++clocks_;
    bool ended = false;
    if (taken_ == 0) {
      start_ = clocks_ - 1;
      length_ = byte * 256U;
    } else if (taken_ == 1) {
      length_ += byte;
    } else if (taken_ == 2) {
      type_ = static_cast<char>(byte);
    }
    ++taken_;
    if (taken_ == 2 && length_ == 0) {
      return false;
    }
    if (taken_ > 2 && taken_ == length_ + 2) {
      ended = true;
      taken_ = 0;
      Count& count = types_[type_];
      ++count.messages;
      count.clocks += clocks_ - start_;
    }
    const bool expected = ended && has_result(type_, length_);
    expected_ += expected ? 1 : 0;
    if (top_.out_valid != 0) {
      (expected ? on_time_ : unexpected_) += 1;
    }
    return true;
  }

  // Prints the table. False if there was nothing to time or the parser's results came at other
  // times.
  bool report(double mhz) const {
    if (types_.empty()) {
      std::cerr << "no whole message to time\n";
      return false;
    }
    std::printf(
        "Hardware parser, in simulation: one byte a clock, from a sender that never pauses.\n");
    std::printf(
        "Assumed clock: %g MHz. The design is not synthesized, so nothing shows a chip could run "
        "at "
        "it.\n\n",
        mhz);
    std::printf("%-4s  %8s  %14s  %18s\n", "type", "messages", "cycles/message",
                "million messages/s");
    Count all;
    for (const auto& [type, count] : types_) {
      print_row(name_of(type), count, mhz);
      all.messages += count.messages;
      all.clocks += count.clocks;
    }
    print_row("all", all, mhz);
    std::printf(
        "\nResults for A, E and D there on the clock that takes the last byte: %llu of %llu.\n",
        static_cast<unsigned long long>(on_time_), static_cast<unsigned long long>(expected_));
    if (on_time_ != expected_ || unexpected_ != 0) {
      std::fflush(stdout);
      std::cerr << "the parser's results don't fit the stream: " << expected_ - on_time_
                << " missing, " << unexpected_ << " at other times\n";
      return false;
    }
    return true;
  }

 private:
  Vitch_parser& top_;
  std::map<char, Count> types_;
  std::uint64_t clocks_ = 0;
  std::uint64_t start_ = 0;
  unsigned taken_ = 0;  // bytes of the message so far, its length included
  unsigned length_ = 0;
  char type_ = 0;
  std::uint64_t expected_ = 0;
  std::uint64_t on_time_ = 0;
  std::uint64_t unexpected_ = 0;
};

}  // namespace

int main(int argc, char** argv) {
  Verilated::commandArgs(argc, argv);
  char* rest = nullptr;
  const double mhz = argc == 3 ? std::strtod(argv[2], &rest) : 0;
  if (argc != 3 || *rest != '\0' || !(mhz > 0 && mhz < 1e6)) {
    std::cerr << "usage: " << argv[0] << " <file> <clock in MHz>\n";
    return 2;
  }
  auto top = std::make_unique<Vitch_parser>();
  harness::reset(*top);
  Timer timer(*top);
  const bool read =
      harness::for_each_byte(argv[1], [&](std::uint8_t byte) { return timer.take(byte); });
  top->final();
  if (!read) {
    return 2;
  }
  return timer.report(mhz) ? 0 : 1;
}
