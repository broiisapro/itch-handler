#include "itch/net/publisher.hpp"

#include <algorithm>

namespace itch::net {
namespace {

using std::chrono::nanoseconds;

// How long a wait can be before stop() is looked at again.
constexpr std::chrono::milliseconds kLongestWait{50};

// How far behind its speed the sender may fall and still catch up. Waits end up to a millisecond
// late, but a long pause must not be followed by a flood.
constexpr std::chrono::milliseconds kMostToCatchUp{5};

nanoseconds time_per_packet(double packets_per_second) {
  return packets_per_second > 0 ? nanoseconds(static_cast<std::int64_t>(1e9 / packets_per_second))
                                : nanoseconds(0);
}

Disturbance with_seed(Disturbance disturbance, std::uint64_t seed) {
  disturbance.seed = seed;
  return disturbance;
}

}  // namespace

Publisher::Publisher(const PublisherOptions& options, feed::Reader& reader)
    : options_(options),
      reader_(reader),
      stream_(Address::resolve(options.host, options.stream_port)),
      requests_(Address::resolve(options.host, options.request_port)),
      history_(options.history_bytes),
      packet_(options.session),
      answer_(options.session),
      stream_disturber_(options.disturbance),
      answer_disturber_(with_seed(options.disturbance, ~options.disturbance.seed)),
      buffer_(0x10000) {}

Publisher::Outcome Publisher::run() {
  while (!listener_) {
    if (stopped_) {
      return Outcome::kStopped;
    }
    wait_for_packet({&stream_, &requests_}, kLongestWait);
    serve();
  }

  const nanoseconds interval = time_per_packet(options_.packets_per_second);
  Clock::time_point next_packet = Clock::now();
  Clock::time_point next_status = next_packet + options_.heartbeat;
  Clock::time_point last_asked = next_packet;
  while (!stopped_) {
    if (serve()) {
      last_asked = Clock::now();
    }
    const Clock::time_point now = Clock::now();
    if (!ended_ && now >= next_packet) {
      const Next next = fill_packet();
      if (packet_.messages() > 0) {
        send_packet();
        next_status = now + options_.heartbeat;
      }
      next_packet = std::max(next_packet + interval, now - kMostToCatchUp);
      if (next == Next::kTooLong) {
        return Outcome::kMessageTooLong;
      }
      if (next == Next::kEnd) {
        stream_disturber_.flush([&](auto packet) { stream_.send(packet, *listener_); });
        const feed::StreamEnd end = reader_.report().end;
        if (end == feed::StreamEnd::kDamaged || end == feed::StreamEnd::kReadError) {
          return Outcome::kBadInput;
        }
        ended_ = true;
        next_status = last_asked = now;
      }
      continue;
    }
    if (now >= next_status) {
      send_status(ended_ ? kEndOfSession : kHeartbeat);
      next_status = now + options_.heartbeat;
    }
    if (ended_ && now >= last_asked + options_.linger) {
      return Outcome::kFinished;
    }
    Clock::time_point next = std::min(next_status, now + kLongestWait);
    next = std::min(next, ended_ ? last_asked + options_.linger : next_packet);
    wait_for_packet({&stream_, &requests_}, next - now);
  }
  return Outcome::kStopped;
}

// Deals with what listeners have sent. Returns whether there was a greeting or a request. The
// limit is there so that a flood of them can't stop the stream.
bool Publisher::serve() {
  bool asked = false;
  for (int i = 0; i < 64; ++i) {
    const auto greeting = stream_.receive(buffer_);
    if (greeting) {
      const auto header = read_request(greeting->packet);
      if (header && header->count == 0) {
        listener_ = greeting->from;
        send_status(ended_ ? kEndOfSession : kHeartbeat);
        asked = true;
      }
    }
    const auto request = requests_.receive(buffer_);
    if (request) {
      if (const auto header = read_request(request->packet)) {
        ++counts_.requests;
        answer(*header, request->from);
        asked = true;
      }
    }
    if (!greeting && !request) {
      break;
    }
  }
  return asked;
}

void Publisher::answer(const Header& request, const Address& from) {
  answer_.start(request.sequence);
  if (request.session == options_.session) {
    while (answer_.messages() < request.count) {
      const auto message = history_.find(request.sequence + answer_.messages());
      if (!message || !answer_.add(*message)) {
        break;
      }
    }
  }
  if (answer_.messages() == 0) {
    ++counts_.requests_refused;
    return;
  }
  answer_disturber_.pass(++answers_, answer_.bytes(),
                         [&](auto packet) { requests_.send(packet, from); });
}

// A heartbeat or the mark of the end, which are never disturbed: how many there are depends on
// the time.
void Publisher::send_status(std::uint16_t count) {
  const std::uint64_t next = history_.next();
  stream_.send(to_bytes({options_.session, next, count}), *listener_);
}

// Puts as many messages in the packet as fit.
Publisher::Next Publisher::fill_packet() {
  packet_.start(history_.next());
  while (true) {
    if (waiting_.empty()) {
      waiting_ = reader_.next();
      if (waiting_.empty()) {
        return Next::kEnd;
      }
    }
    if (!packet_.add(waiting_)) {
      return packet_.messages() > 0 ? Next::kPacket : Next::kTooLong;
    }
    history_.add(waiting_);
    ++counts_.messages;
    waiting_ = {};
  }
}

void Publisher::send_packet() {
  ++counts_.packets;
  const std::uint64_t first = history_.next() - packet_.messages();
  stream_disturber_.pass(first, packet_.bytes(),
                         [&](auto packet) { stream_.send(packet, *listener_); });
}

}  // namespace itch::net
