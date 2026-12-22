#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iomanip>
#include <sstream>
#include <string>

#include "itch/records.hpp"

namespace {

// The bytes of a record as they go to disk, in hex.
// Other programs read these files, so the tests compare bytes and not members.
template <class Record>
std::string hex(const Record& record) {
  std::ostringstream out;
  for (const std::byte b : std::bit_cast<std::array<std::byte, sizeof(Record)>>(record)) {
    out << std::hex << std::setw(2) << std::setfill('0') << std::to_integer<int>(b);
  }
  return out.str();
}

std::string join(std::initializer_list<std::string> fields) {
  std::string all;
  for (const std::string& field : fields) {
    all += field;
  }
  return all;
}

TEST(Records, FileHeaderBytes) {
  const itch::FileHeader header{.kind = itch::FileKind::kViolations, .record_size = 32};
  EXPECT_EQ(hex(header), join({"49544252", "01000000", "04000000", "20000000"}));
}

TEST(Records, TopOfBookBytes) {
  const itch::TopOfBookRecord record{.ts = 0x0102030405060708,
                                     .seq = 2,
                                     .bid_size = 3,
                                     .ask_size = 4,
                                     .bid_px = 5,
                                     .ask_px = 6,
                                     .locate = 0x0708};
  EXPECT_EQ(hex(record),
            join({"0807060504030201", "0200000000000000", "0300000000000000", "0400000000000000",
                  "05000000", "06000000", "0807", "0000", "00000000"}));
}

TEST(Records, TradeBytes) {
  const itch::TradeRecord record{.ts = 1,
                                 .seq = 2,
                                 .match = 3,
                                 .shares = 4,
                                 .price = 5,
                                 .locate = 6,
                                 .kind = 'Q',
                                 .side = 'B',
                                 .printable = 1,
                                 .cross_type = 'O'};
  EXPECT_EQ(hex(record),
            join({"0100000000000000", "0200000000000000", "0300000000000000", "0400000000000000",
                  "05000000", "0600", "51", "42", "01", "4f", "000000000000"}));
}

TEST(Records, SymbolBytes) {
  const itch::SymbolRecord record{.locate = 13,
                                  .stock = {{'A', 'A', 'P', 'L', ' ', ' ', ' ', ' '}}};
  EXPECT_EQ(hex(record), join({"0d00", "000000000000", "4141504c20202020"}));
}

TEST(Records, ViolationBytes) {
  const itch::ViolationRecord record{.ts = 1,
                                     .seq = 2,
                                     .order_ref = 3,
                                     .locate = 4,
                                     .kind = itch::ViolationKind::kCrossedBook,
                                     .session = 'Q',
                                     .trading_state = 'H',
                                     .explained = 1};
  EXPECT_EQ(hex(record), join({"0100000000000000", "0200000000000000", "0300000000000000", "0400",
                               "04", "51", "48", "01", "0000"}));
}

// A file says which kind of record it holds, and these numbers are part of the format.
static_assert(static_cast<std::uint32_t>(itch::TopOfBookRecord::kKind) == 1);
static_assert(static_cast<std::uint32_t>(itch::TradeRecord::kKind) == 2);
static_assert(static_cast<std::uint32_t>(itch::SymbolRecord::kKind) == 3);
static_assert(static_cast<std::uint32_t>(itch::ViolationRecord::kKind) == 4);

// The same goes for the kinds of violation.
static_assert(static_cast<int>(itch::ViolationKind::kUnknownOrder) == 1);
static_assert(static_cast<int>(itch::ViolationKind::kTooManyShares) == 2);
static_assert(static_cast<int>(itch::ViolationKind::kWrongStock) == 3);
static_assert(static_cast<int>(itch::ViolationKind::kCrossedBook) == 4);
static_assert(static_cast<int>(itch::ViolationKind::kDuplicateOrder) == 5);

}  // namespace
