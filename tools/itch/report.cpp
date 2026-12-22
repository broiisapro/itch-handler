#include "itch_cli/report.hpp"

#include <cstddef>
#include <ostream>

#include "itch/messages.hpp"

namespace itch::cli {
namespace {

template <class... Messages>
void types(std::ostream& out, const output::Summary& summary, MessageList<Messages...> /*all*/) {
  const auto one = [&](char type) {
    const auto count = summary.messages_by_type[static_cast<unsigned char>(type)];
    if (count != 0) {
      out << "  " << type << "  " << count << '\n';
    }
  };
  (one(Messages::kType), ...);
}

}  // namespace

void report_messages(std::ostream& out, const output::Summary& summary) {
  out << "messages by type:\n";
  types(out, summary, AllMessages{});
  out << "messages read: " << summary.messages_read << " (" << summary.bytes_read << " bytes)\n"
      << "unknown messages: " << summary.unknown_messages << '\n'
      << "malformed messages: " << summary.malformed_messages << '\n';
}

void report(std::ostream& out, const output::Summary& summary, std::uint64_t unexplained,
            bool full) {
  if (summary.truncated) {
    out << "truncated stream: stopped cleanly\n";
  }
  if (!full) {
    return;
  }
  report_messages(out, summary);
  out << "stocks: " << summary.stocks << '\n'
      << "orders added: " << summary.orders_added << ", removed: " << summary.orders_removed
      << ", resting: " << summary.orders_resting << ", refused: " << summary.orders_refused << '\n'
      << "locked books: " << summary.locked_books << '\n'
      << "unexplained invariant violations (continuous session): " << unexplained << '\n';
}

}  // namespace itch::cli
