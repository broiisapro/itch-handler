// The made-up trading day of `itchgen --day`. The stream is read back here by hand, by the offsets
// of the specification: every message starts with its type, the stock locate (at 1) and, at 5,
// the time in 6 bytes.

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "itchgen/cli.hpp"
#include "itchgen/day.hpp"

namespace {

using itchgen::Bytes;

constexpr std::uint64_t kOpen = 34'200'000'000'000;   // 09:30
constexpr std::uint64_t kClose = 57'600'000'000'000;  // 16:00

std::filesystem::path temporary(const std::string& name) {
  return std::filesystem::path(testing::TempDir()) / ("itchgen_day_" + name);
}

Bytes read_file(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  EXPECT_TRUE(in) << path;
  Bytes bytes;
  for (std::istreambuf_iterator<char> it(in), end; it != end; ++it) {
    bytes.push_back(static_cast<std::byte>(*it));
  }
  return bytes;
}

struct Written {
  Bytes stream;
  itchgen::DayCounts counts;
};

Written day(std::uint64_t seed) {
  const auto path = temporary(std::to_string(seed) + "_" +
                              testing::UnitTest::GetInstance()->current_test_info()->name());
  Written written;
  {
    itchgen::StreamWriter out(path, itchgen::Compression::kNone);
    written.counts = itchgen::write_day(seed, out);
  }
  written.stream = read_file(path);
  std::filesystem::remove(path);
  return written;
}

struct Message {
  const std::byte* bytes;

  std::uint64_t number(std::size_t offset, std::size_t size) const {
    std::uint64_t value = 0;
    for (std::size_t i = offset; i < offset + size; ++i) {
      value = value * 256 + std::to_integer<std::uint64_t>(bytes[i]);
    }
    return value;
  }
  char letter(std::size_t offset) const { return std::to_integer<char>(bytes[offset]); }
  char type() const { return letter(0); }
  std::uint64_t locate() const { return number(1, 2); }
  std::uint64_t time() const { return number(5, 6); }
};

std::vector<Message> messages_of(const Bytes& stream) {
  std::vector<Message> messages;
  std::size_t at = 0;
  while (at + 2 <= stream.size()) {
    const std::size_t size = std::to_integer<std::size_t>(stream[at]) * 256 +
                             std::to_integer<std::size_t>(stream[at + 1]);
    at += 2;
    if (size == 0 || at + size > stream.size()) {
      ADD_FAILURE() << "a length that isn't a whole message";
      break;
    }
    messages.push_back({stream.data() + at});
    at += size;
  }
  EXPECT_EQ(at, stream.size());
  return messages;
}

TEST(Day, TheSameSeedGivesTheSameDayAndAnotherSeedAnotherOne) {
  const Bytes first = day(7).stream;
  EXPECT_EQ(first, day(7).stream);
  EXPECT_NE(first, day(8).stream);
}

TEST(Day, SaysWhatItWrote) {
  const Written written = day(1);
  std::array<std::uint64_t, 256> by_type{};
  const std::vector<Message> messages = messages_of(written.stream);
  for (const Message& message : messages) {
    ++by_type[static_cast<unsigned char>(message.type())];
  }
  EXPECT_EQ(written.counts.messages, messages.size());
  EXPECT_EQ(written.counts.by_type, by_type);
  EXPECT_EQ(written.counts.stocks, by_type['R']);
}

TEST(Day, GoesFromTheFirstMessageOfADayToTheLast) {
  const Written written = day(1);
  const std::vector<Message> messages = messages_of(written.stream);
  ASSERT_GT(messages.size(), 50'000U);
  std::string events;
  std::uint64_t time = 0;
  for (const Message& message : messages) {
    ASSERT_GE(message.time(), time) << "time went backwards";
    time = message.time();
    if (message.type() == 'S') {
      events += message.letter(11);
    }
  }
  EXPECT_EQ(events, "OSQMEC");
  EXPECT_EQ(messages.front().type(), 'S');
  EXPECT_EQ(messages.back().type(), 'S');
  EXPECT_EQ(written.counts.stocks, 50U);
}

TEST(Day, HasEveryTypeOfMessage) {
  const Written written = day(1);
  for (const char type : std::string("SRHYLVWKJhAFECXDUPQBINO")) {
    EXPECT_GT(written.counts.by_type[static_cast<unsigned char>(type)], 0U) << type;
  }
}

TEST(Day, HasQuietStocks) {
  const Written written = day(1);
  std::map<std::uint64_t, std::uint64_t> of_stock;
  for (const Message& message : messages_of(written.stream)) {
    ++of_stock[message.locate()];
  }
  for (std::uint64_t locate = 1; locate <= 40; ++locate) {
    EXPECT_GT(of_stock[locate], 500U) << locate;
  }
  for (std::uint64_t locate = 41; locate <= 50; ++locate) {
    EXPECT_LT(of_stock[locate], 10U) << locate;
  }
}

TEST(Day, HaltsOneStockAndReopensItWithACross) {
  const Written written = day(1);
  std::map<std::uint64_t, std::string> states;
  std::vector<std::uint64_t> reopened;
  for (const Message& message : messages_of(written.stream)) {
    if (message.type() == 'H') {
      states[message.locate()] += message.letter(19);
    } else if (message.type() == 'Q' && message.letter(39) == 'H') {
      reopened.push_back(message.locate());
    }
  }
  ASSERT_EQ(reopened.size(), 1U);
  for (const auto& [locate, seen] : states) {
    EXPECT_EQ(seen, locate == reopened.front() ? "THQT" : "T") << locate;
  }
}

// The orders on the screen, kept only well enough to see where each cross price falls.
struct Screen {
  struct Order {
    std::uint64_t locate;
    char side;
    std::uint64_t price;
    std::uint64_t shares;
  };
  std::map<std::uint64_t, Order> orders;
  std::map<std::uint64_t, std::multiset<std::uint64_t>> bids;
  std::map<std::uint64_t, std::multiset<std::uint64_t>> asks;

  std::multiset<std::uint64_t>& side_of(const Order& order) {
    return order.side == 'B' ? bids[order.locate] : asks[order.locate];
  }
  void add(std::uint64_t reference, const Order& order) {
    ASSERT_TRUE(orders.emplace(reference, order).second) << "order " << reference << " twice";
    side_of(order).insert(order.price);
  }
  // Follows any message.
  void see(const Message& m) {
    switch (m.type()) {
      case 'A':
      case 'F':
        add(m.number(11, 8), {m.locate(), m.letter(19), m.number(32, 4), m.number(20, 4)});
        break;
      case 'E':
      case 'C':
      case 'X':
        take(m.number(11, 8), m.number(19, 4));
        break;
      case 'D':
        ASSERT_TRUE(orders.contains(m.number(11, 8)));
        take(m.number(11, 8), orders.at(m.number(11, 8)).shares);
        break;
      case 'U': {
        ASSERT_TRUE(orders.contains(m.number(11, 8)));
        Order order = orders.at(m.number(11, 8));
        take(m.number(11, 8), order.shares);
        order.shares = m.number(27, 4);
        order.price = m.number(31, 4);
        add(m.number(19, 8), order);
        break;
      }
      default:
        break;
    }
  }
  void take(std::uint64_t reference, std::uint64_t shares) {
    const auto found = orders.find(reference);
    ASSERT_NE(found, orders.end()) << "no order " << reference;
    ASSERT_LE(shares, found->second.shares) << "order " << reference;
    found->second.shares -= shares;
    if (found->second.shares == 0) {
      std::multiset<std::uint64_t>& side = side_of(found->second);
      side.erase(side.find(found->second.price));
      orders.erase(found);
    }
  }
};

TEST(Day, EveryBusyStockHasBuyersAndSellersAtTheOpenAndTheClose) {
  const Written written = day(1);
  Screen screen;
  std::uint64_t looked = 0;
  for (const Message& m : messages_of(written.stream)) {
    screen.see(m);
    if (testing::Test::HasFatalFailure()) {
      return;
    }
    // The Q of the market hours, and the M.
    if (m.type() == 'S' && (m.letter(11) == 'Q' || m.letter(11) == 'M')) {
      for (std::uint64_t locate = 1; locate <= 40; ++locate) {
        EXPECT_GE(screen.bids[locate].size(), 3U) << locate << " at " << m.letter(11);
        EXPECT_GE(screen.asks[locate].size(), 3U) << locate << " at " << m.letter(11);
      }
      ++looked;
    }
  }
  EXPECT_EQ(looked, 2U);
}

// An opening or closing cross fills orders on the screen with C messages of its own time, before
// the Q. Its price lies within the best bid and ask from before them.
TEST(Day, OpeningAndClosingCrossesAreAtPricesTheQuotesAllow) {
  const Written written = day(1);
  Screen screen;
  std::map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> before;  // by stock
  std::map<std::uint64_t, std::uint64_t> filled;
  std::map<std::pair<std::uint64_t, char>, std::uint64_t> crossed;  // shares
  for (const Message& m : messages_of(written.stream)) {
    const bool auction = m.time() < kOpen + 1'000'000'000
                             ? m.time() >= kOpen
                             : m.time() / 1'000'000'000 == kClose / 1'000'000'000;
    const std::uint64_t locate = m.locate();
    if (m.type() == 'C' && auction) {
      if (!before.contains(locate)) {
        const auto& bids = screen.bids[locate];
        const auto& asks = screen.asks[locate];
        before[locate] = {bids.empty() ? 0 : *bids.rbegin(), asks.empty() ? ~0ULL : *asks.begin()};
      }
      EXPECT_EQ(m.letter(31), 'N') << "a fill of a cross counts in the Q";
      filled[locate] += m.number(19, 4);
    }
    screen.see(m);
    if (m.type() == 'Q' && m.letter(39) != 'H') {
      const char cross = m.letter(39);
      const std::uint64_t shares = m.number(11, 8);
      const std::uint64_t price = m.number(27, 4);
      crossed[{locate, cross}] = shares;
      if (shares != 0) {
        ASSERT_TRUE(before.contains(locate)) << "no fills for stock " << locate;
        EXPECT_GE(price, before[locate].first) << locate << " " << cross;
        EXPECT_LE(price, before[locate].second) << locate << " " << cross;
        EXPECT_LE(filled[locate], shares) << locate << " " << cross;
      }
      before.erase(locate);
      filled.erase(locate);
    }
    if (testing::Test::HasFatalFailure()) {
      return;
    }
  }
  for (std::uint64_t locate = 1; locate <= 50; ++locate) {
    for (const char cross : {'O', 'C'}) {
      ASSERT_TRUE((crossed.contains({locate, cross}))) << locate << " " << cross;
      EXPECT_EQ((crossed[{locate, cross}]) > 0, locate <= 40) << locate << " " << cross;
    }
  }
  EXPECT_EQ(screen.orders.size(), written.counts.orders_resting);
}

int run(std::vector<std::string> arguments, std::string& out, std::string& err) {
  std::vector<const char*> argv = {"itchgen"};
  for (const std::string& argument : arguments) {
    argv.push_back(argument.c_str());
  }
  std::ostringstream said;
  std::ostringstream complained;
  const int code = itchgen::run_cli(static_cast<int>(argv.size()), argv.data(), said, complained);
  out = said.str();
  err = complained.str();
  return code;
}

TEST(DayCommand, WritesTheDayAndSaysWhatIsInIt) {
  const auto path = temporary("command.itch");
  std::string out;
  std::string err;
  ASSERT_EQ(run({"--day", "--seed", "1", "--out", path.string()}, out, err), 0) << err;
  const Written written = day(1);
  EXPECT_EQ(read_file(path), written.stream);

  const itchgen::DayCounts& counts = written.counts;
  const auto says = [&](const std::string& line) {
    EXPECT_NE(out.find(line + "\n"), std::string::npos) << line << " not in:\n" << out;
  };
  says(std::to_string(counts.messages) + " messages, " + std::to_string(written.stream.size()) +
       " bytes");
  says("stocks: 50");
  says("  A  " + std::to_string(counts.by_type['A']));
  says("  Q  " + std::to_string(counts.by_type['Q']));
  says("orders added: " + std::to_string(counts.orders_added) +
       ", removed: " + std::to_string(counts.orders_removed) +
       ", resting: " + std::to_string(counts.orders_resting));
  says("explained crossed books: " + std::to_string(counts.explained_crossed_books));
  std::filesystem::remove(path);
}

TEST(DayCommand, NeedsASeedAndTakesNoOtherSource) {
  const std::string path = temporary("refused").string();
  std::string out;
  std::string err;
  EXPECT_NE(run({"--day", "--out", path}, out, err), 0);
  EXPECT_NE(run({"--day", "--seed", "1", "--random", "1000", "--out", path}, out, err), 0);
  EXPECT_NE(run({"--day", "--seed", "1", "--scenario", "x.yaml", "--out", path}, out, err), 0);
  EXPECT_NE(run({"--day", "--seed", "1", "--stocks", "3", "--out", path}, out, err), 0);
  EXPECT_NE(run({"--seed", "1", "--out", path}, out, err), 0);
  EXPECT_FALSE(std::filesystem::exists(path));
}

}  // namespace
