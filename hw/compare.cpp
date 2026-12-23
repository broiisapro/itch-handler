// Runs itch_parser.sv on a file and compares every field it finds with what the C++ decoder found
// in the same bytes:
//
//   Vitch_parser <file> <decoder lines>
//
// <file> is a stream as Nasdaq writes it, gzipped or not. <decoder lines> is the output of
// `itch dump <file> --types A,E,D`. The parser's messages are written in the same form, by the
// rules in tools/itch/include/itch_cli/dump.hpp, and the two are matched by message number.

#include <verilated.h>
#include <zlib.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>

#include "Vitch_parser.h"

namespace {

// Text as `itch dump` writes it: without the spaces that pad it, and with anything that could break
// a line or a field apart as \xNN.
std::string text(std::uint64_t bytes, int size) {
  std::string raw;
  for (int i = size - 1; i >= 0; --i) {
    raw += static_cast<char>((bytes >> (8 * i)) & 0xFF);
  }
  raw.erase(raw.find_last_not_of(' ') + 1);
  std::string out;
  for (const char character : raw) {
    const auto byte = static_cast<unsigned char>(character);
    if (byte > ' ' && byte < 0x7F && byte != '\\') {
      out += character;
    } else {
      std::array<char, 5> escaped{};
      std::snprintf(escaped.data(), escaped.size(), "\\x%02x", byte);
      out += escaped.data();
    }
  }
  return out;
}

std::string line_of(const Vitch_parser& top) {
  const char type = static_cast<char>(top.out_type);
  const auto number = [](std::uint64_t value) { return std::to_string(value); };
  std::string line = "seq=" + number(top.out_seq) + " type=" + text(top.out_type, 1) +
                     " stock_locate=" + number(top.out_stock_locate) +
                     " tracking_number=" + number(top.out_tracking_number) +
                     " timestamp=" + number(top.out_timestamp) +
                     " order_reference_number=" + number(top.out_order_reference_number);
  if (type == 'A') {
    line += " buy_sell_indicator=" + text(top.out_buy_sell_indicator, 1) +
            " shares=" + number(top.out_shares) + " stock=" + text(top.out_stock, 8) +
            " price=" + number(top.out_price);
  } else if (type == 'E') {
    line += " executed_shares=" + number(top.out_executed_shares) +
            " match_number=" + number(top.out_match_number);
  }
  return line;
}

std::uint64_t sequence_of(const std::string& line) {
  return std::strtoull(line.c_str() + 4, nullptr, 10);  // after "seq="
}

// The decoder's lines, one at a time. A message of the wrong length has no fields to compare, and
// the parser has to say nothing about it, so those lines are left out.
class DecoderLines {
 public:
  explicit DecoderLines(const char* path) : in_(path) { advance(); }

  bool open() const { return in_.is_open(); }
  bool done() const { return done_; }
  const std::string& line() const { return line_; }

  void advance() {
    while (std::getline(in_, line_)) {
      if (line_.find(" malformed_bytes=") == std::string::npos) {
        return;
      }
    }
    done_ = true;
  }

 private:
  std::ifstream in_;
  std::string line_;
  bool done_ = false;
};

struct Tally {
  std::uint64_t matched = 0;
  std::uint64_t different = 0;  // the same message with other fields
  std::uint64_t missed = 0;     // only the decoder has it
  std::uint64_t extra = 0;      // only the parser has it

  std::uint64_t wrong() const { return different + missed + extra; }
  std::uint64_t total() const { return matched + wrong(); }
};

void show(const Tally& tally, const std::string& hardware, const std::string& decoder) {
  if (tally.wrong() <= 5) {
    std::cout << "hw: " << hardware << "\nsw: " << decoder << '\n';
  }
}

// One message from the parser, against the decoder's lines up to the same message number.
void compare(const std::string& hardware, DecoderLines& decoder, Tally& tally) {
  const std::uint64_t sequence = sequence_of(hardware);
  while (!decoder.done() && sequence_of(decoder.line()) < sequence) {
    ++tally.missed;
    show(tally, "(nothing)", decoder.line());
    decoder.advance();
  }
  if (decoder.done() || sequence_of(decoder.line()) != sequence) {
    ++tally.extra;
    show(tally, hardware, "(nothing)");
    return;
  }
  if (decoder.line() == hardware) {
    ++tally.matched;
  } else {
    ++tally.different;
    show(tally, hardware, decoder.line());
  }
  decoder.advance();
}

void clock(Vitch_parser& top, bool valid, std::uint8_t data) {
  top.in_valid = valid;
  top.in_data = data;
  top.clk = 0;
  top.eval();
  top.clk = 1;
  top.eval();
}

}  // namespace

int main(int argc, char** argv) {
  Verilated::commandArgs(argc, argv);
  if (argc != 3) {
    std::cerr << "usage: " << argv[0] << " <file> <decoder lines>\n";
    return 2;
  }
  // gzopen reads a file that isn't gzipped as it is.
  const gzFile in = gzopen(argv[1], "rb");
  DecoderLines decoder(argv[2]);
  if (in == nullptr || !decoder.open()) {
    std::cerr << "cannot open " << (in == nullptr ? argv[1] : argv[2]) << '\n';
    return 2;
  }

  auto top = std::make_unique<Vitch_parser>();
  top->rst = 1;
  clock(*top, false, 0);
  top->rst = 0;

  Tally tally;
  std::array<std::uint8_t, 1 << 16> block{};
  int size = 0;
  while ((size = gzread(in, block.data(), block.size())) > 0) {
    for (int i = 0; i < size; ++i) {
      clock(*top, true, block[static_cast<std::size_t>(i)]);
      if (top->out_valid) {
        compare(line_of(*top), decoder, tally);
      }
    }
  }
  // A gzip file that was cut off ends here too, like for the C++ reader. Damaged data doesn't.
  int error = Z_OK;
  gzerror(in, &error);
  gzclose(in);
  top->final();
  if (error != Z_OK && error != Z_BUF_ERROR) {
    std::cerr << argv[1] << " is damaged or unreadable\n";
    return 2;
  }
  while (!decoder.done()) {
    ++tally.missed;
    show(tally, "(nothing)", decoder.line());
    decoder.advance();
  }

  if (tally.total() == 0) {
    std::cout << "no A, E or D messages to compare\n";
    return 1;
  }
  std::cout << "compared " << tally.total() << " messages (simulation): " << tally.matched
            << " match, " << tally.different << " differ, " << tally.missed << " missed, "
            << tally.extra << " extra\n";
  if (tally.wrong() == 0) {
    std::cout << "hw/sw field match: 100%\n";
    return 0;
  }
  // Rounded down, so that a single wrong message never reads as 100%.
  const std::uint64_t hundredths = tally.matched * 10'000 / tally.total();
  std::array<char, 32> percent{};
  std::snprintf(percent.data(), percent.size(), "%llu.%02llu",
                static_cast<unsigned long long>(hundredths / 100),
                static_cast<unsigned long long>(hundredths % 100));
  std::cout << "hw/sw field match: " << percent.data() << "%\n";
  return 1;
}
