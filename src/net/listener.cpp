#include "itch/net/listener.hpp"

#include <algorithm>
#include <iterator>
#include <string>

namespace itch::net {
namespace {

using std::chrono::milliseconds;

constexpr milliseconds kGreetEvery{200};
constexpr milliseconds kLongestRetry{500};
constexpr milliseconds kLongestWait{50};

// Requests on the way at the same time, and messages in each. The sender answers with one packet,
// so asking for many more at once would only fetch them one packet after the other.
constexpr int kMostGapsAtOnce = 64;
constexpr std::uint64_t kMostAskedFor = 200;

constexpr int kMostPacketsInARound = 256;

class ListenerCategory final : public std::error_category {
 public:
  const char* name() const noexcept override { return "itch listener"; }
  std::string message(int value) const override {
    switch (static_cast<ListenerError>(value)) {
      case ListenerError::kNoAnswer:
        return "nobody answered at the sender's address";
      case ListenerError::kSilent:
        return "the sender went silent before the end of the session";
      case ListenerError::kMissing:
        return "messages were lost, and the sender didn't send them again";
      case ListenerError::kSessionChanged:
        return "the sender started another session";
      case ListenerError::kEmptyMessage:
        return "the sender sent a message without content";
      case ListenerError::kWrongEnd:
        return "the sender marked the end of the session before its last message";
    }
    return "unknown error";
  }
};

Disturbance with_seed(Disturbance disturbance, std::uint64_t seed) {
  disturbance.seed = seed;
  return disturbance;
}

}  // namespace

const std::error_category& listener_category() noexcept {
  static const ListenerCategory category;
  return category;
}

Listener::Listener(const ListenerOptions& options)
    : options_(options),
      sender_(Address::resolve(options.host, options.stream_port)),
      resender_(Address::resolve(options.host, options.request_port)),
      socket_(Address::resolve("0.0.0.0", 0)),
      buffer_(0x10000),
      stream_disturber_(options.disturbance),
      answer_disturber_(with_seed(options.disturbance, ~options.disturbance.seed)) {}

std::size_t Listener::do_read(std::span<std::byte> out) {
  if (last_heard_ == Clock::time_point{}) {
    last_heard_ = Clock::now();
  }
  while (given_ == ready_.size()) {
    ready_.clear();
    given_ = 0;
    if (error_ || complete()) {
      return 0;
    }
    if (cancelled_.load(std::memory_order_relaxed)) {
      error_ = std::make_error_code(std::errc::operation_canceled);
      return 0;
    }
    now_ = Clock::now();
    const bool heard = receive(out.size());
    if (error_) {
      continue;
    }
    ask();
    if (!session_) {
      greet();
    }
    if (!heard && ready_.empty()) {
      if (now_ - last_heard_ > options_.patience) {
        error_ = session_ ? ListenerError::kSilent : ListenerError::kNoAnswer;
      } else {
        wait();
      }
    }
  }
  const std::size_t size = std::min(out.size(), ready_.size() - given_);
  std::copy_n(ready_.begin() + static_cast<std::ptrdiff_t>(given_), size, out.begin());
  given_ += size;
  return size;
}

// Takes the packets that have arrived, until about `enough` bytes can be given out. Returns
// whether there were any. It stops after a while, so that requests are never forgotten.
bool Listener::receive(std::size_t enough) {
  bool heard = false;
  for (int i = 0; i < kMostPacketsInARound && ready_.size() < enough; ++i) {
    const auto received = socket_.receive(buffer_);
    if (!received || error_ || complete()) {
      break;
    }
    const bool is_answer = received->from == resender_;
    if (is_answer || received->from == sender_) {
      heard = true;
      take(received->packet, is_answer);
    }
  }
  return heard;
}

void Listener::take(std::span<const std::byte> bytes, bool is_answer) {
  const auto packet = Packet::read(bytes);
  if (!packet) {
    return;
  }
  last_heard_ = now_;
  if (!session_) {
    session_ = packet->session();
  } else if (*session_ != packet->session()) {
    error_ = ListenerError::kSessionChanged;
    return;
  }
  if (packet->messages() > 0) {
    Disturber& disturber = is_answer ? answer_disturber_ : stream_disturber_;
    const std::uint64_t number = is_answer ? ++answers_ : packet->sequence();
    disturber.pass(number, bytes, [this](auto arrived) { take_messages(arrived); });
    return;
  }
  if (packet->is_end_of_session()) {
    if (packet->sequence() < known_) {
      error_ = ListenerError::kWrongEnd;
      return;
    }
    if (!end_) {
      end_ = packet->sequence();
    }
  }
  if (is_beyond_end(packet->sequence())) {
    error_ = ListenerError::kWrongEnd;
    return;
  }
  expect(packet->sequence());
}

void Listener::take_messages(std::span<const std::byte> bytes) {
  const Packet packet = *Packet::read(bytes);
  const std::uint64_t begin = packet.sequence();
  const std::uint64_t end = begin + packet.messages();
  ++counts_.packets;
  if (is_beyond_end(end)) {
    error_ = ListenerError::kWrongEnd;
    return;
  }
  if (begin > next_ && held_size_ >= options_.held_bytes) {
    expect(end);  // no room, so it counts as lost
    forget_requests(begin, end);
    return;
  }
  expect(begin);
  const bool is_next = end > known_;
  known_ = std::max(known_, end);
  if (!fill(begin, end) && !is_next) {
    ++counts_.duplicates;
    return;
  }
  if (begin > next_) {
    // A packet that is held with the same first message is shorter, or this one had nothing new.
    std::vector<std::byte>& held = held_[begin];
    held_size_ += bytes.size() - held.size();
    held.assign(bytes.begin(), bytes.end());
    return;
  }
  give_out(packet);
  while (!held_.empty() && held_.begin()->first <= next_) {
    const auto first = held_.begin();
    give_out(*Packet::read(first->second));
    held_size_ -= first->second.size();
    held_.erase(first);
  }
}

// Every message before `next` exists, so those beyond known_ are missing.
void Listener::expect(std::uint64_t next) {
  if (next > known_) {
    ++counts_.gaps;
    gaps_[known_] = {.end = next, .due = now_ + options_.reorder_wait};
    known_ = next;
  }
}

// The sender has these messages, so requests for them were not in vain.
void Listener::forget_requests(std::uint64_t begin, std::uint64_t end) {
  auto it = gaps_.upper_bound(begin);
  if (it != gaps_.begin()) {
    --it;
  }
  for (; it != gaps_.end() && it->first < end; ++it) {
    if (it->second.end > begin) {
      it->second.requests = 0;
      it->second.due = now_;
    }
  }
}

// Takes messages out of the gaps. Returns whether any of them was missing.
bool Listener::fill(std::uint64_t begin, std::uint64_t end) {
  auto next = gaps_.upper_bound(begin);
  if (next != gaps_.begin() && std::prev(next)->second.end > begin) {
    --next;
  }
  bool any = false;
  while (next != gaps_.end() && next->first < end) {
    any = true;
    const std::uint64_t first = next->first;
    const Gap gap = next->second;
    next = gaps_.erase(next);
    if (first < begin) {
      gaps_[first] = {.end = begin, .due = gap.due, .requests = gap.requests};
    }
    if (gap.end > end) {
      // An answer that didn't hold everything, so the rest can be asked for at once.
      gaps_[end] = {.end = gap.end, .due = gap.requests > 0 ? now_ : gap.due};
      break;
    }
  }
  return any;
}

void Listener::give_out(const Packet& packet) {
  packet.for_each_message([this](std::uint64_t sequence, std::span<const std::byte> message) {
    if (sequence < next_ || error_) {
      return;
    }
    if (message.empty()) {
      error_ = ListenerError::kEmptyMessage;
      return;
    }
    ready_.push_back(static_cast<std::byte>(message.size() >> 8U));
    ready_.push_back(static_cast<std::byte>(message.size() & 0xFFU));
    ready_.insert(ready_.end(), message.begin(), message.end());
    next_ = sequence + 1;
  });
}

// Asks for what is missing, as far as it is time to. It only gives up on the first gap, so that
// everything before the messages that are missing for good has been given out.
void Listener::ask() {
  int looked_at = 0;
  std::size_t expected = held_size_;  // with the answers
  for (auto it = gaps_.begin(); it != gaps_.end() && looked_at < kMostGapsAtOnce;
       ++it, ++looked_at) {
    const std::uint64_t begin = it->first;
    Gap& gap = it->second;
    const bool is_first = begin == next_;
    if (!is_first) {  // the first answer is given out at once and needs no room
      expected += kMaxPacketBytes;
      if (expected > options_.held_bytes) {
        break;
      }
    }
    if (gap.due > now_) {
      continue;
    }
    if (gap.requests >= options_.most_requests) {
      if (is_first) {
        error_ = ListenerError::kMissing;
        counts_.first_missing = begin;
        std::uint64_t end = gap.end;
        for (auto next = std::next(it); next != gaps_.end() && next->first == end; ++next) {
          end = next->second.end;
        }
        counts_.last_missing = end - 1;
        return;
      }
      continue;
    }
    if (gap.end - begin > kMostAskedFor) {
      gaps_[begin + kMostAskedFor] = {.end = gap.end, .due = gap.due, .requests = gap.requests};
      gap.end = begin + kMostAskedFor;
    }
    const auto count = static_cast<std::uint16_t>(gap.end - begin);
    socket_.send(to_bytes({*session_, begin, count}), resender_);
    ++counts_.requests;
    const milliseconds retry = options_.first_retry * (1 << std::min(gap.requests, 10));
    gap.due = now_ + std::min(retry, kLongestRetry);
    ++gap.requests;
  }
}

void Listener::greet() {
  if (now_ >= next_greeting_) {
    socket_.send(to_bytes({make_session(""), 0, 0}), sender_);
    next_greeting_ = now_ + kGreetEvery;
  }
}

// Until a packet comes or a request is due.
void Listener::wait() {
  Clock::duration longest = kLongestWait;
  int looked_at = 0;
  for (auto it = gaps_.begin(); it != gaps_.end() && looked_at < kMostGapsAtOnce;
       ++it, ++looked_at) {
    if (it->second.due > now_) {
      longest = std::min(longest, it->second.due - now_);
    }
  }
  wait_for_packet({&socket_}, longest);
}

}  // namespace itch::net
