// The test bench of itch_parser.sv. The bytes are typed by hand from the tables of Nasdaq's
// TotalView-ITCH 5.0 specification, and so are the values the parser has to find in them.

#include <verilated.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "Vitch_parser.h"

namespace {

using Bytes = std::vector<std::uint8_t>;

// What the parser gives for one message. Fields that the type doesn't have stay empty.
struct Fields {
  std::uint64_t seq = 0;
  char type = 0;
  std::uint64_t stock_locate = 0;
  std::uint64_t tracking_number = 0;
  std::uint64_t timestamp = 0;
  std::uint64_t order_reference_number = 0;
  std::uint64_t buy_sell_indicator = 0;
  std::uint64_t shares = 0;
  std::uint64_t stock = 0;  // the 8 characters, the first one in the top byte
  std::uint64_t price = 0;
  std::uint64_t executed_shares = 0;
  std::uint64_t match_number = 0;

  bool operator==(const Fields&) const = default;
};

std::string text(const Fields& f) {
  char line[400];
  std::snprintf(line, sizeof line,
                "seq=%llu type=%c locate=%llx tracking=%llx time=%llx ref=%llx side=%llx "
                "shares=%llx stock=%llx price=%llx executed=%llx match=%llx",
                static_cast<unsigned long long>(f.seq), f.type ? f.type : '?',
                static_cast<unsigned long long>(f.stock_locate),
                static_cast<unsigned long long>(f.tracking_number),
                static_cast<unsigned long long>(f.timestamp),
                static_cast<unsigned long long>(f.order_reference_number),
                static_cast<unsigned long long>(f.buy_sell_indicator),
                static_cast<unsigned long long>(f.shares), static_cast<unsigned long long>(f.stock),
                static_cast<unsigned long long>(f.price),
                static_cast<unsigned long long>(f.executed_shares),
                static_cast<unsigned long long>(f.match_number));
  return line;
}

Bytes hex(const char* digits) {
  Bytes bytes;
  int high = -1;
  for (const char* c = digits; *c != '\0'; ++c) {
    if (*c == ' ') {
      continue;
    }
    const int value = *c <= '9' ? *c - '0' : *c - 'A' + 10;
    if (high < 0) {
      high = value;
    } else {
      bytes.push_back(static_cast<std::uint8_t>(high * 16 + value));
      high = -1;
    }
  }
  return bytes;
}

// A message as a file holds it: its length in 2 bytes, then the message.
void append(Bytes& stream, const Bytes& message) {
  stream.push_back(static_cast<std::uint8_t>(message.size() >> 8));
  stream.push_back(static_cast<std::uint8_t>(message.size() & 0xFF));
  stream.insert(stream.end(), message.begin(), message.end());
}

// Add order: type, locate, tracking number, time, order number, side, shares, stock, price.
const Bytes kAdd =
    hex("41 1234 5678 0A0B0C0D0E0F 0102030405060708 42 11223344 41424344 20202020 55667788");
// Order executed: type, locate, tracking number, time, order number, shares, match number.
const Bytes kExecuted = hex("45 FFFE 8001 FFFFFFFFFFFE FFFFFFFFFFFFFFFF 80000001 F0E0D0C0B0A09080");
// Order delete: type, locate, tracking number, time, order number.
const Bytes kDelete = hex("44 0001 0000 000000000001 00000000000000A5");
// A second add with every number different, to show that nothing is left over from the first.
const Bytes kSell =
    hex("41 0002 0003 000000000004 0000000000000005 53 00000006 5A5A2020 20202020 00000007");

Fields add_fields(std::uint64_t seq) {
  return {.seq = seq,
          .type = 'A',
          .stock_locate = 0x1234,
          .tracking_number = 0x5678,
          .timestamp = 0x0A0B0C0D0E0F,
          .order_reference_number = 0x0102030405060708,
          .buy_sell_indicator = 'B',
          .shares = 0x11223344,
          .stock = 0x4142434420202020,
          .price = 0x55667788};
}
Fields executed_fields(std::uint64_t seq) {
  return {.seq = seq,
          .type = 'E',
          .stock_locate = 0xFFFE,
          .tracking_number = 0x8001,
          .timestamp = 0xFFFFFFFFFFFE,
          .order_reference_number = 0xFFFFFFFFFFFFFFFF,
          .executed_shares = 0x80000001,
          .match_number = 0xF0E0D0C0B0A09080};
}
Fields delete_fields(std::uint64_t seq) {
  return {
      .seq = seq, .type = 'D', .stock_locate = 1, .timestamp = 1, .order_reference_number = 0xA5};
}
Fields sell_fields(std::uint64_t seq) {
  return {.seq = seq,
          .type = 'A',
          .stock_locate = 2,
          .tracking_number = 3,
          .timestamp = 4,
          .order_reference_number = 5,
          .buy_sell_indicator = 'S',
          .shares = 6,
          .stock = 0x5A5A202020202020,
          .price = 7};
}

// The parser under simulation. tick() gives it one clock and notes what comes out.
class Parser {
 public:
  Parser() : top_(std::make_unique<Vitch_parser>()) { reset(); }
  ~Parser() { top_->final(); }

  void reset() {
    top_->rst = 1;
    clock(false, 0);
    top_->rst = 0;
    seen_.clear();
  }

  // One clock, with a byte or without one.
  void tick(bool valid, std::uint8_t data) {
    clock(valid, data);
    if (top_->out_valid) {
      collect();
    }
  }

  void send(const Bytes& stream) {
    for (const std::uint8_t byte : stream) {
      tick(true, byte);
    }
  }

  // A few clocks with nothing to read, in which whatever is left must come out.
  void drain() {
    for (int i = 0; i < 4; ++i) {
      tick(false, 0xA5);
    }
  }

  const std::vector<Fields>& seen() const { return seen_; }
  bool ended() const { return top_->out_ended; }
  bool out_valid() const { return top_->out_valid; }

 private:
  void clock(bool valid, std::uint8_t data) {
    top_->in_valid = valid;
    top_->in_data = data;
    top_->clk = 0;
    top_->eval();
    top_->clk = 1;
    top_->eval();
  }

  void collect() {
    Fields f;
    f.seq = top_->out_seq;
    f.type = static_cast<char>(top_->out_type);
    f.stock_locate = top_->out_stock_locate;
    f.tracking_number = top_->out_tracking_number;
    f.timestamp = top_->out_timestamp;
    f.order_reference_number = top_->out_order_reference_number;
    if (f.type == 'A') {
      f.buy_sell_indicator = top_->out_buy_sell_indicator;
      f.shares = top_->out_shares;
      f.stock = top_->out_stock;
      f.price = top_->out_price;
    } else if (f.type == 'E') {
      f.executed_shares = top_->out_executed_shares;
      f.match_number = top_->out_match_number;
    }
    seen_.push_back(f);
  }

  std::unique_ptr<Vitch_parser> top_;
  std::vector<Fields> seen_;
};

int failures = 0;

void check(bool ok, const std::string& what) {
  if (!ok) {
    ++failures;
    if (failures <= 20) {
      std::printf("FAIL: %s\n", what.c_str());
    }
  }
}

void check_same(const std::vector<Fields>& seen, const std::vector<Fields>& expected,
                const std::string& what) {
  check(seen.size() == expected.size(), what + ": " + std::to_string(seen.size()) +
                                            " messages came out, expected " +
                                            std::to_string(expected.size()));
  for (std::size_t i = 0; i < seen.size() && i < expected.size(); ++i) {
    check(seen[i] == expected[i],
          what + ":\n  got      " + text(seen[i]) + "\n  expected " + text(expected[i]));
  }
}

struct Case {
  Bytes stream;
  std::vector<Fields> expected;
};

// A, E and D among everything the parser has to step over.
Case mixed_stream() {
  Case c;
  std::uint64_t seq = 0;
  const auto other = [&](const Bytes& message) {
    append(c.stream, message);
    ++seq;
  };
  const auto wanted = [&](const Bytes& message, Fields (*fields)(std::uint64_t)) {
    append(c.stream, message);
    c.expected.push_back(fields(++seq));
  };

  other(hex("53 0000 0000 000000000001 4F"));  // system event
  wanted(kAdd, add_fields);
  wanted(kExecuted, executed_fields);
  wanted(kDelete, delete_fields);
  // Add with attribution (F) and executed with price (C) look much like A and E. Not wanted.
  Bytes with_mpid = kAdd;
  with_mpid[0] = 'F';
  with_mpid.insert(with_mpid.end(), {'N', 'S', 'D', 'Q'});
  other(with_mpid);
  Bytes with_price = kExecuted;
  with_price[0] = 'C';
  with_price.insert(with_price.end(), {'Y', 0, 0, 0, 1});
  other(with_price);
  // The wrong length, one byte too few and one too many.
  for (const Bytes& good : {kAdd, kExecuted, kDelete}) {
    Bytes shorter = good;
    shorter.pop_back();
    other(shorter);
    Bytes longer = good;
    longer.push_back(0x99);
    other(longer);
  }
  other(hex("41"));           // an A of one byte
  other(hex("7A 01 02 03"));  // a type that doesn't exist
  // 292 bytes is 0x0124: its low byte alone says 36, the length of an A.
  Bytes long_add = kAdd;
  long_add.resize(0x0124, 0x44);
  other(long_add);
  // 256 bytes more than a delete: 0x0113.
  Bytes long_delete = kDelete;
  long_delete.resize(0x0113, 0x41);
  other(long_delete);
  wanted(kSell, sell_fields);
  wanted(kDelete, delete_fields);
  wanted(kDelete, delete_fields);
  wanted(kAdd, add_fields);
  return c;
}

void the_fields_come_out() {
  const Case c = mixed_stream();
  Parser parser;
  parser.send(c.stream);
  parser.drain();
  check_same(parser.seen(), c.expected, "without pauses");
  check(!parser.ended(), "no length of 0, but it says the stream ended");
}

// A message comes out in the clock that takes its last byte, and only for that one clock.
void a_message_comes_out_at_its_last_byte() {
  Bytes stream;
  append(stream, kDelete);
  Parser parser;
  for (std::size_t i = 0; i < stream.size(); ++i) {
    parser.tick(true, stream[i]);
    check(parser.out_valid() == (i + 1 == stream.size()),
          "out_valid is wrong after byte " + std::to_string(i));
  }
  parser.tick(false, 0);
  check(!parser.out_valid(), "out_valid stays up");
}

// The input may stop for any time between any two bytes, with anything on the data lines.
void pauses_change_nothing() {
  const Case c = mixed_stream();
  Parser parser;
  for (std::size_t at = 0; at <= c.stream.size(); ++at) {
    parser.reset();
    for (std::size_t i = 0; i < c.stream.size(); ++i) {
      if (i == at) {
        for (int pause = 0; pause < 3; ++pause) {
          parser.tick(false, static_cast<std::uint8_t>(c.stream[i] ^ (0xFF >> pause)));
        }
      }
      parser.tick(true, c.stream[i]);
    }
    parser.drain();
    check_same(parser.seen(), c.expected, "a pause before byte " + std::to_string(at));
  }

  // A pause before every byte, and then pauses of random lengths.
  std::mt19937 random(1);  // the same pauses every run
  for (int run = 0; run < 20; ++run) {
    parser.reset();
    for (const std::uint8_t byte : c.stream) {
      const unsigned pauses = run == 0 ? 1 : random() % 4;
      for (unsigned pause = 0; pause < pauses; ++pause) {
        parser.tick(false, static_cast<std::uint8_t>(random()));
      }
      parser.tick(true, byte);
    }
    parser.drain();
    check_same(parser.seen(), c.expected, "pauses everywhere, run " + std::to_string(run));
  }
}

// A length of 0 ends the stream, as it does for the C++ reader.
void nothing_is_read_after_a_length_of_0() {
  Bytes stream;
  append(stream, kDelete);
  append(stream, {});
  append(stream, kAdd);
  Parser parser;
  parser.send(stream);
  parser.drain();
  check_same(parser.seen(), {delete_fields(1)}, "after a length of 0");
  check(parser.ended(), "a length of 0 and it doesn't say that the stream ended");
}

// A stream that stops in the middle gives nothing for the half message, and a reset starts over.
void a_reset_starts_a_new_stream() {
  Bytes half;
  append(half, kAdd);
  half.resize(half.size() - 1);
  Parser parser;
  for (std::size_t cut = 0; cut <= half.size(); ++cut) {
    parser.reset();
    parser.send(Bytes(half.begin(), half.begin() + static_cast<std::ptrdiff_t>(cut)));
    parser.drain();
    check(parser.seen().empty(), "half a message came out, cut at " + std::to_string(cut));
    parser.reset();
    Bytes stream;
    append(stream, kSell);
    parser.send(stream);
    parser.drain();
    check_same(parser.seen(), {sell_fields(1)}, "after a reset at byte " + std::to_string(cut));
  }

  // Also after the end of a stream.
  Bytes ended;
  append(ended, {});
  parser.reset();
  parser.send(ended);
  parser.reset();
  check(!parser.ended(), "still ended after a reset");
  Bytes stream;
  append(stream, kExecuted);
  parser.send(stream);
  parser.drain();
  check_same(parser.seen(), {executed_fields(1)}, "a new stream after an ended one");
}

}  // namespace

int main(int argc, char** argv) {
  Verilated::commandArgs(argc, argv);
  the_fields_come_out();
  a_message_comes_out_at_its_last_byte();
  pauses_change_nothing();
  nothing_is_read_after_a_length_of_0();
  a_reset_starts_a_new_stream();
  if (failures != 0) {
    std::printf("%d checks failed\n", failures);
    return EXIT_FAILURE;
  }
  std::printf("parser test bench: all checks passed\n");
  return EXIT_SUCCESS;
}
