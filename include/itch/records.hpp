#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "itch/types.hpp"

// The layout of the binary files that a replay writes. Each file is one FileHeader followed by
// records of one kind, in the order of the stream. Numbers are little-endian, and prices are whole
// numbers with four implied decimals. The records can be written and read as they are in memory.
//
// The same input always gives the same bytes, so nothing here holds a time of day, a path or the
// name of a machine.

namespace itch {

enum class FileKind : std::uint32_t {
  kTopOfBook = 1,   // tob.bin
  kTrades = 2,      // trades.bin
  kSymbols = 3,     // symbols.bin
  kViolations = 4,  // violations.bin
};

struct FileHeader {
  static constexpr std::array<char, 4> kMagic = {'I', 'T', 'B', 'R'};
  static constexpr std::uint32_t kVersion = 1;

  std::array<char, 4> magic = kMagic;
  std::uint32_t version = kVersion;
  FileKind kind{};
  std::uint32_t record_size = 0;  // bytes in each record that follows
};

// Written when the best bid or the best ask of a stock changes, in price or in size.
struct TopOfBookRecord {
  static constexpr FileKind kKind = FileKind::kTopOfBook;

  TimestampNs ts = 0;          // of the message that caused the change
  std::uint64_t seq = 0;       // MessageContext::sequence of that message
  std::uint64_t bid_size = 0;  // all shares at the best bid. 0: nobody is buying
  std::uint64_t ask_size = 0;  // all shares at the best ask. 0: nobody is selling
  std::uint32_t bid_px = 0;    // 0 when bid_size is 0
  std::uint32_t ask_px = 0;    // 0 when ask_size is 0
  std::uint16_t locate = 0;    // the stock. SymbolRecord has its name
  std::uint16_t flags = 0;     // no flags exist in version 1, always 0
  std::uint32_t zero = 0;
};

// Written for every execution, trade, cross and broken trade.
struct TradeRecord {
  static constexpr FileKind kKind = FileKind::kTrades;

  TimestampNs ts = 0;
  std::uint64_t seq = 0;
  std::uint64_t match = 0;   // match number. For kind B, the one of the broken trade
  std::uint64_t shares = 0;  // 0 for kind B
  std::uint32_t price = 0;   // the price it traded at. 0 for kind B
  std::uint16_t locate = 0;
  char kind = 0;               // type of the message: E, C, P, Q or B
  char side = 0;               // B or S, the side of the order in the book. 0 for kinds Q and B
  std::uint8_t printable = 0;  // 1 when it counts towards volume. 0 for C with printable N, and B
  char cross_type = 0;         // O, C or H for kind Q, otherwise 0
  std::array<std::uint8_t, 6> zero{};
};

// Written for every stock directory message. It links a locate code to a name for this day.
struct SymbolRecord {
  static constexpr FileKind kKind = FileKind::kSymbols;

  std::uint16_t locate = 0;
  std::array<std::uint8_t, 6> zero{};
  Alpha<8> stock{};  // padded with spaces
};

// What was wrong with the book or with a message about it.
enum class ViolationKind : std::uint8_t {
  kUnknownOrder = 1,    // the message names an order that isn't in the book
  kTooManyShares = 2,   // it takes off more shares than the order has left
  kWrongStock = 3,      // its stock locate differs from the order's
  kCrossedBook = 4,     // after it, the best bid is above the best ask
  kDuplicateOrder = 5,  // it adds an order number that is already in the book
};

struct ViolationRecord {
  static constexpr FileKind kKind = FileKind::kViolations;

  TimestampNs ts = 0;
  std::uint64_t seq = 0;
  std::uint64_t order_ref = 0;  // the order in the message
  std::uint16_t locate = 0;     // the stock in the message
  ViolationKind kind{};
  char session = 0;            // code of the last system event: O, S, Q, M, E or C. 0 before any
  char trading_state = 0;      // of the stock: T, H, P or Q. 0 when none was sent yet
  std::uint8_t explained = 0;  // 1 when it's expected at this moment, such as during a halt
  std::array<std::uint8_t, 2> zero{};
};

namespace detail {

// A record goes to disk as it is, so its size is fixed and every byte belongs to a field.
template <class Record>
constexpr bool is_plain_record(std::size_t size) {
  return sizeof(Record) == size && std::is_trivially_copyable_v<Record> &&
         std::is_standard_layout_v<Record> && std::has_unique_object_representations_v<Record>;
}

}  // namespace detail

static_assert(std::endian::native == std::endian::little);
static_assert(detail::is_plain_record<FileHeader>(16));
static_assert(detail::is_plain_record<TopOfBookRecord>(48));
static_assert(detail::is_plain_record<TradeRecord>(48));
static_assert(detail::is_plain_record<SymbolRecord>(16));
static_assert(detail::is_plain_record<ViolationRecord>(32));

}  // namespace itch
