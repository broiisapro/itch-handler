#include "itchgen/random.hpp"

#include <cstddef>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "itch/messages.hpp"

namespace itchgen {
namespace {

constexpr itch::TimestampNs kHour = 3'600'000'000'000;
constexpr itch::TimestampNs kOpen = 9 * kHour + kHour / 2;
constexpr itch::TimestampNs kClose = 16 * kHour;

constexpr std::uint16_t kMostStocks = 9999;  // their names are S and four digits
constexpr std::size_t kMostResting = 200'000;
constexpr std::uint32_t kTick = 100;  // one cent

struct Resting {
  std::uint64_t reference;
  std::uint16_t locate;
  char side;
  std::uint32_t shares;
};

template <std::size_t N>
itch::Alpha<N> alpha(std::string_view text) {
  itch::Alpha<N> out;
  out.raw.fill(' ');
  text.copy(out.raw.data(), N);
  return out;
}

class Day {
 public:
  Day(const RandomOptions& options, StreamWriter& out)
      : options_(options), out_(out), random_(options.seed) {
    // One price per stock for the whole day. Buyers stay below it and sellers above it, so no
    // book can cross.
    middle_.push_back(0);
    for (std::uint32_t i = 0; i < options_.stocks; ++i) {
      middle_.push_back(static_cast<std::uint32_t>(20 + below(480)) * 10'000);
    }
  }

  void write() {
    time_ = 3 * kHour;
    system_event('O');
    for (std::uint16_t locate = 1; locate <= options_.stocks; ++locate) {
      directory(locate);
    }
    for (std::uint16_t locate = 1; locate <= options_.stocks; ++locate) {
      trading(locate);
    }
    time_ = 4 * kHour;
    system_event('S');
    decline_levels();
    time_ = kOpen;
    system_event('Q');
    crosses('O');

    const std::uint64_t middle = options_.messages - fewest_messages(options_.stocks);
    const itch::TimestampNs step = (kClose - kOpen) / (middle + 1);
    for (std::uint64_t i = 1; i <= middle; ++i) {
      time_ = kOpen + step * i;
      one_of_the_day();
    }

    time_ = kClose;
    system_event('M');
    crosses('C');
    time_ = 20 * kHour;
    system_event('E');
    time_ += kHour / 12;
    system_event('C');
  }

 private:
  // A number from 0 to n - 1. The standard distributions differ between libraries, so this
  // doesn't use them.
  std::uint64_t below(std::uint64_t n) { return random_() % n; }

  template <class Message>
  Message about(std::uint16_t locate) {
    Message message;
    message.stock_locate = locate;
    message.timestamp = time_;
    return message;
  }

  std::uint16_t any_stock() { return static_cast<std::uint16_t>(1 + below(options_.stocks)); }

  static itch::Alpha<8> name(std::uint16_t locate) {
    std::string digits = std::to_string(locate);
    digits.insert(0, 4 - digits.size(), '0');
    return alpha<8>("S" + digits);
  }

  // Writes a valid message, and then whatever broken ones are due.
  template <class Message>
  void send(const Message& message) {
    out_.write(message);
    ++sent_;
    if (options_.unknown_every != 0 && sent_ % options_.unknown_every == 0) {
      const Bytes unknown(12, std::byte{'z'});
      out_.write_message(unknown);
    }
    if (options_.wrong_length_every != 0 && sent_ % options_.wrong_length_every == 0) {
      Bytes short_delete = encode(about<itch::OrderDelete>(1));
      short_delete.pop_back();
      out_.write_message(short_delete);
    }
  }

  void system_event(char code) {
    auto message = about<itch::SystemEvent>(0);
    message.event_code = code;
    send(message);
  }

  void directory(std::uint16_t locate) {
    auto message = about<itch::StockDirectory>(locate);
    message.stock = name(locate);
    message.market_category = 'Q';
    message.financial_status_indicator = 'N';
    message.round_lot_size = 100;
    message.round_lots_only = 'N';
    message.issue_classification = 'C';
    message.issue_sub_type = alpha<2>("Z");
    message.authenticity = 'P';
    message.short_sale_threshold_indicator = 'N';
    message.ipo_flag = 'N';
    message.luld_reference_price_tier = '1';
    message.etp_flag = 'N';
    message.inverse_indicator = 'N';
    send(message);
  }

  void trading(std::uint16_t locate) {
    auto message = about<itch::StockTradingAction>(locate);
    message.stock = name(locate);
    message.trading_state = 'T';
    message.reason = alpha<4>("");
    send(message);
  }

  void decline_levels() {
    auto message = about<itch::MwcbDeclineLevel>(0);
    message.level_1 = {500'000'000'000};  // 5000.00000000
    message.level_2 = {450'000'000'000};
    message.level_3 = {400'000'000'000};
    send(message);
  }

  // The auction of every stock. Nothing was traded in these.
  void crosses(char type) {
    for (std::uint16_t locate = 1; locate <= options_.stocks; ++locate) {
      auto message = about<itch::CrossTrade>(locate);
      message.stock = name(locate);
      message.cross_price = {middle_[locate]};
      message.match_number = ++matches_;
      message.cross_type = type;
      send(message);
    }
  }

  std::uint32_t price_for(std::uint16_t locate, char side) {
    const auto away = static_cast<std::uint32_t>(1 + below(50)) * kTick;
    return side == 'B' ? middle_[locate] - away : middle_[locate] + away;
  }

  std::uint32_t lots() { return static_cast<std::uint32_t>(1 + below(10)) * 100; }

  template <class Message>
  Message new_order() {
    const std::uint16_t locate = any_stock();
    auto message = about<Message>(locate);
    message.order_reference_number = ++references_;
    message.buy_sell_indicator = below(2) == 0 ? 'B' : 'S';
    message.shares = lots();
    message.stock = name(locate);
    message.price = {price_for(locate, message.buy_sell_indicator)};
    resting_.push_back(
        {message.order_reference_number, locate, message.buy_sell_indicator, message.shares});
    return message;
  }

  void remove(std::size_t at) {
    resting_[at] = resting_.back();
    resting_.pop_back();
  }

  void delete_order(std::size_t at) {
    auto message = about<itch::OrderDelete>(resting_[at].locate);
    message.order_reference_number = resting_[at].reference;
    remove(at);
    send(message);
  }

  // Takes some or all of an order's shares, as an execution does.
  std::uint32_t execute(std::size_t at) {
    Resting& order = resting_[at];
    const std::uint32_t shares =
        below(2) == 0 ? order.shares : static_cast<std::uint32_t>(1 + below(order.shares));
    order.shares -= shares;
    if (order.shares == 0) {
      remove(at);
    }
    return shares;
  }

  // One message from the busy part of the day. The shares are roughly those of a real day.
  void one_of_the_day() {
    const std::uint64_t pick = below(1000);
    if (resting_.empty() || (pick < 400 && resting_.size() < kMostResting)) {
      send(new_order<itch::AddOrder>());
      return;
    }
    const std::size_t at = below(resting_.size());
    const Resting order = resting_[at];
    if (pick < 420 && resting_.size() < kMostResting) {
      auto message = new_order<itch::AddOrderWithMpid>();
      message.attribution = alpha<4>("NSDQ");
      send(message);
    } else if (pick < 500) {
      auto message = about<itch::OrderExecuted>(order.locate);
      message.order_reference_number = order.reference;
      message.executed_shares = execute(at);
      message.match_number = ++matches_;
      send(message);
    } else if (pick < 510) {
      auto message = about<itch::OrderExecutedWithPrice>(order.locate);
      message.order_reference_number = order.reference;
      message.executed_shares = execute(at);
      message.match_number = ++matches_;
      message.printable = below(4) == 0 ? 'N' : 'Y';
      message.execution_price = {price_for(order.locate, order.side)};
      send(message);
    } else if (pick < 560 && order.shares > 1) {
      auto message = about<itch::OrderCancel>(order.locate);
      message.order_reference_number = order.reference;
      message.cancelled_shares = static_cast<std::uint32_t>(1 + below(order.shares - 1));
      resting_[at].shares -= message.cancelled_shares;
      send(message);
    } else if (pick < 920) {
      delete_order(at);
    } else if (pick < 975) {
      auto message = about<itch::OrderReplace>(order.locate);
      message.original_order_reference_number = order.reference;
      message.new_order_reference_number = ++references_;
      message.shares = lots();
      message.price = {price_for(order.locate, order.side)};
      resting_[at].reference = message.new_order_reference_number;
      resting_[at].shares = message.shares;
      send(message);
    } else if (pick < 985) {
      hidden_trade();
    } else {
      something_rare();
    }
  }

  void hidden_trade() {
    const std::uint16_t locate = any_stock();
    auto message = about<itch::Trade>(locate);
    message.buy_sell_indicator = 'B';
    message.shares = lots();
    message.stock = name(locate);
    message.price = {middle_[locate]};
    message.match_number = ++matches_;
    send(message);
  }

  // Everything that never touches the book.
  void something_rare() {
    const std::uint16_t locate = any_stock();
    const std::uint32_t price = middle_[locate];
    switch (below(10)) {
      case 0: {
        auto message = about<itch::NetOrderImbalance>(locate);
        message.paired_shares = lots();
        message.imbalance_shares = lots();
        message.imbalance_direction = 'B';
        message.stock = name(locate);
        message.far_price = {price};
        message.near_price = {price};
        message.current_reference_price = {price};
        message.cross_type = 'C';
        message.price_variation_indicator = 'L';
        send(message);
        break;
      }
      case 1: {
        auto message = about<itch::RetailPriceImprovement>(locate);
        message.stock = name(locate);
        message.interest_flag = 'A';
        send(message);
        break;
      }
      case 2: {
        auto message = about<itch::RegShoRestriction>(locate);
        message.stock = name(locate);
        message.reg_sho_action = '0';
        send(message);
        break;
      }
      case 3: {
        auto message = about<itch::MarketParticipantPosition>(locate);
        message.mpid = alpha<4>("NSDQ");
        message.stock = name(locate);
        message.primary_market_maker = 'N';
        message.market_maker_mode = 'N';
        message.market_participant_state = 'A';
        send(message);
        break;
      }
      case 4: {
        auto message = about<itch::LuldAuctionCollar>(locate);
        message.stock = name(locate);
        message.auction_collar_reference_price = {price};
        message.upper_auction_collar_price = {price + 10'000};
        message.lower_auction_collar_price = {price - 10'000};
        send(message);
        break;
      }
      case 5: {
        auto message = about<itch::OperationalHalt>(locate);
        message.stock = name(locate);
        message.market_code = 'Q';
        message.operational_halt_action = 'T';
        send(message);
        break;
      }
      case 6: {
        auto message = about<itch::DirectListingPriceDiscovery>(locate);
        message.stock = name(locate);
        message.open_eligibility_status = 'N';
        message.minimum_allowable_price = {price - 10'000};
        message.maximum_allowable_price = {price + 10'000};
        message.near_execution_price = {price};
        message.near_execution_time = time_;
        message.lower_price_range_collar = {price - 10'000};
        message.upper_price_range_collar = {price + 10'000};
        send(message);
        break;
      }
      case 7: {
        auto message = about<itch::BrokenTrade>(locate);
        message.match_number = 1 + below(matches_);
        send(message);
        break;
      }
      case 8: {
        auto message = about<itch::QuotingPeriodUpdate>(0);
        message.stock = name(locate);
        message.ipo_quotation_release_time = 36'000;  // 10:00:00
        message.ipo_quotation_release_qualifier = 'A';
        message.ipo_price = {price};
        send(message);
        break;
      }
      default: {
        auto message = about<itch::MwcbStatus>(0);
        message.breached_level = '1';
        send(message);
        break;
      }
    }
  }

  const RandomOptions& options_;
  StreamWriter& out_;
  std::mt19937_64 random_;  // the standard fixes its output, so every machine gets the same
  std::vector<std::uint32_t> middle_;  // by stock locate
  std::vector<Resting> resting_;
  itch::TimestampNs time_ = 0;
  std::uint64_t sent_ = 0;
  std::uint64_t references_ = 0;
  std::uint64_t matches_ = 0;
};

}  // namespace

std::uint64_t fewest_messages(std::uint16_t stocks) {
  // O, S, the decline levels, Q, M, E and C, and for each stock its directory entry, its trading
  // state and two crosses.
  return 7 + 4 * std::uint64_t{stocks};
}

void check_options(const RandomOptions& options) {
  if (options.stocks == 0 || options.stocks > kMostStocks) {
    throw std::invalid_argument("the number of stocks is 1 to " + std::to_string(kMostStocks));
  }
  if (options.messages < fewest_messages(options.stocks)) {
    throw std::invalid_argument("a day with " + std::to_string(options.stocks) +
                                " stocks has at least " +
                                std::to_string(fewest_messages(options.stocks)) + " messages");
  }
}

void write_random(const RandomOptions& options, StreamWriter& out) {
  check_options(options);
  Day(options, out).write();
}

}  // namespace itchgen
