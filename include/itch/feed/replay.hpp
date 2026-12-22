#pragma once

#include "itch/feed/decoder.hpp"
#include "itch/feed/reader.hpp"
#include "itch/handler.hpp"

namespace itch::feed {

// Reads and decodes one message. Returns false, without a call, at the end of the stream.
template <Handler H>
bool replay_one(Reader& reader, H& handler) {
  const auto body = reader.next();
  if (body.empty()) {
    return false;
  }
  decode(body, MessageContext{reader.report().messages}, handler);
  return true;
}

// Reads and decodes the rest of the stream. The report says how it ended and belongs to the reader.
template <Handler H>
const StreamReport& replay(Reader& reader, H& handler) {
  while (replay_one(reader, handler)) {
  }
  return reader.report();
}

}  // namespace itch::feed
