#include "itch/output/summary.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include "itch/messages.hpp"

namespace itch::output {
namespace {

std::string_view name(ViolationKind kind) {
  switch (kind) {
    case ViolationKind::kUnknownOrder:
      return "unknown_order";
    case ViolationKind::kTooManyShares:
      return "too_many_shares";
    case ViolationKind::kWrongStock:
      return "wrong_stock";
    case ViolationKind::kCrossedBook:
      return "crossed_book";
    case ViolationKind::kDuplicateOrder:
      return "duplicate_order";
  }
  return "other";
}

void field(std::string& json, std::string_view key, std::uint64_t value) {
  json.append("  \"").append(key).append("\": ").append(std::to_string(value)).append(",\n");
}

template <class... Messages>
void types(std::string& json, const Summary& summary, MessageList<Messages...> /*all*/) {
  json += "  \"messages_by_type\": {";
  const char* separator = "";
  const auto one = [&](char type) {
    json.append(separator).append("\n    \"").append(1, type).append("\": ");
    json += std::to_string(summary.messages_by_type[static_cast<unsigned char>(type)]);
    separator = ",";
  };
  (one(Messages::kType), ...);
  json += "\n  },\n";
}

void violations(std::string& json, const Summary& summary) {
  json += "  \"violations\": [";
  const char* separator = "";
  for (const auto& [key, counts] : summary.violations) {
    const auto [kind, session] = key;
    json.append(separator).append("\n    {\"kind\": \"").append(name(kind));
    json += "\", \"session\": \"";
    if (session == 0) {
      json += "none";  // before the first system event
    } else {
      json += session;
    }
    json.append("\", \"explained\": ").append(std::to_string(counts.explained));
    json.append(", \"unexplained\": ").append(std::to_string(counts.unexplained)).append("}");
    separator = ",";
  }
  json += summary.violations.empty() ? "]\n" : "\n  ]\n";
}

}  // namespace

std::string to_json(const Summary& summary) {
  std::string json = "{\n";
  json.append("  \"truncated\": ").append(summary.truncated ? "true" : "false").append(",\n");
  field(json, "bytes_read", summary.bytes_read);
  field(json, "messages_read", summary.messages_read);
  types(json, summary, AllMessages{});
  field(json, "unknown_messages", summary.unknown_messages);
  field(json, "malformed_messages", summary.malformed_messages);
  field(json, "stocks", summary.stocks);
  field(json, "orders_added", summary.orders_added);
  field(json, "orders_removed", summary.orders_removed);
  field(json, "orders_resting", summary.orders_resting);
  field(json, "orders_refused", summary.orders_refused);
  field(json, "locked_books", summary.locked_books);
  violations(json, summary);
  json += "}\n";
  return json;
}

}  // namespace itch::output
