#pragma once

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "itch/book/counts.hpp"
#include "itch/book/sink.hpp"
#include "itch/handler.hpp"
#include "itch/output/summary.hpp"
#include "itch/output/writer.hpp"
#include "itch_cli/options.hpp"

namespace itch::cli {

// Takes what the books send and writes the part that --symbols and --from ask for.
class FilteredOutput {
 public:
  // `options` and `writer` must outlive this.
  FilteredOutput(const ReplayOptions& options, output::OutputWriter& writer)
      : options_(options), writer_(writer) {}

  // Links a locate code to a stock name, and decides whether that stock is wanted.
  void on_directory(const StockDirectory& message) {
    const auto& names = options_.symbols;
    const auto name = std::ranges::find(names, message.stock.view());
    if (name != names.end()) {
      found_.insert(*name);
    }
    if (names.empty() || name != names.end()) {
      wanted_.set(message.stock_locate);
      writer_.write(SymbolRecord{.locate = message.stock_locate, .stock = message.stock});
    }
  }

  // The names of --symbols that no directory message has given so far, each once.
  std::vector<std::string> missing_symbols() const {
    std::vector<std::string> missing;
    std::set<std::string> listed = found_;
    for (const std::string& name : options_.symbols) {
      if (listed.insert(name).second) {
        missing.push_back(name);
      }
    }
    return missing;
  }

  void on_trade(const TradeRecord& record) { write(record); }
  void on_quote(const TopOfBookRecord& record) { write(record); }
  void on_violation(const ViolationRecord& record) { write(record); }

 private:
  template <class Record>
  void write(const Record& record) {
    const bool early = options_.from && record.ts < *options_.from;
    const bool other = !options_.symbols.empty() && !wanted_.test(record.locate);
    if (!early && !other) {
      writer_.write(record);
    }
  }

  const ReplayOptions& options_;
  output::OutputWriter& writer_;
  std::bitset<65536> wanted_;
  std::set<std::string> found_;  // names of --symbols that are in the stream
};

static_assert(book::Sink<FilteredOutput>);

// A handler for one replay. It counts the messages, hands each to the books and stops where
// --until or --max-messages say. `Books` is a handler built on a book::Sink, with counts().
//
// Whoever feeds it stops once done() is true. `writer` must outlive it.
template <template <book::Sink> class Books>
class Replay {
 public:
  Replay(const ReplayOptions& options, output::OutputWriter& writer)
      : options_(options), output_(options_, writer), books_(output_) {}
  Replay(const Replay&) = delete;
  Replay& operator=(const Replay&) = delete;

  template <class Message>
  void on(const Message& message, const MessageContext& context) {
    if (done_) {
      return;
    }
    if (options_.until && message.timestamp >= *options_.until) {
      done_ = true;
      return;
    }
    tally_.count(Message::kType);
    if constexpr (std::is_same_v<Message, StockDirectory>) {
      stocks_.set(message.stock_locate);
      output_.on_directory(message);
    }
    books_.on(message, context);
    taken(Message::kWireSize);
  }

  void on_unknown(char type, std::span<const std::byte> body, const MessageContext& context) {
    if (!done_) {
      ++tally_.unknown_messages;
      books_.on_unknown(type, body, context);
      taken(body.size());
    }
  }

  void on_malformed(char type, std::span<const std::byte> body, const MessageContext& context) {
    if (!done_) {
      ++tally_.malformed_messages;
      books_.on_malformed(type, body, context);
      taken(body.size());
    }
  }

  bool done() const { return done_; }

  std::vector<std::string> missing_symbols() const { return output_.missing_symbols(); }

  book::BookCounts book_counts() const { return books_.counts(); }
  // For the end of the stream: empty when the books' counts and contents agree.
  std::string book_problem() const { return books_.find_problem(); }

  // The counts of everything replayed so far. `truncated` says that the input was cut off.
  output::Summary summary(bool truncated) const {
    output::Summary summary = tally_;
    summary.truncated = truncated;
    summary.stocks = stocks_.count();
    const book::BookCounts counts = books_.counts();
    summary.orders_added = counts.orders_added;
    summary.orders_removed = counts.orders_removed;
    summary.orders_resting = counts.orders_resting;
    summary.orders_refused = counts.orders_refused;
    summary.locked_books = counts.locked_books;
    for (const ViolationKind kind : book::ViolationCounts::kKinds) {
      for (const char session : book::ViolationCounts::kSessions) {
        const std::uint64_t explained = counts.violations.explained(kind, session);
        const std::uint64_t unexplained = counts.violations.unexplained(kind, session);
        if (explained + unexplained != 0) {
          summary.violations[{kind, session}] = {explained, unexplained};
        }
      }
    }
    return summary;
  }

 private:
  void taken(std::size_t body_size) {
    ++tally_.messages_read;
    tally_.bytes_read += body_size + 2;  // the length in front
    done_ = options_.max_messages && tally_.messages_read >= *options_.max_messages;
  }

  const ReplayOptions options_;  // a copy, so the caller's may be a temporary
  FilteredOutput output_;
  Books<FilteredOutput> books_;
  output::Summary tally_;
  std::bitset<65536> stocks_;
  bool done_ = false;
};

}  // namespace itch::cli
