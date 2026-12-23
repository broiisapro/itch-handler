# Network

Nasdaq sends its live feed over UDP, which can lose packets, deliver them late or deliver them twice. This part reads such a stream and repairs it. It also has the other side, a sender with losses on purpose, so all of it can be tried on one machine.

## The packets

The packets are MoldUDP64, as Nasdaq's "MoldUDP64 Protocol Specification" 1.00 describes them. Each one starts with the same 20 bytes, big-endian:

| Offset | Bytes | Field |
|---|---|---|
| 0 | 10 | The name of the session, padded with spaces |
| 10 | 8 | The sequence number of the first message in the packet |
| 18 | 2 | How many messages follow |

Then come the messages, each with its length in 2 bytes in front, as in Nasdaq's files. The first message of a session has number 1.

Two counts mean something else, and those packets have no messages:

- **0 is a heartbeat.** It says which number comes next, so a listener notices a loss even when nothing follows it.
- **65535 marks the end of the session.** Its number is one more than that of the last message.

A request to send messages again is the header alone: the first number that is missing, and how many messages are wanted.

`Packet::read` accepts the bytes only when they are exactly one packet. `PacketBuilder` fills packets of at most 1,399 bytes, so that each fits in one Ethernet frame.

## The sender

`moldpub` sends a file, and sends messages again when a listener asks:

```bash
./build/release/moldpub ./data/made-up.itch.gz --loss 0.01 --reorder 0.01 --duplicate 0.01 --seed 1
```

The stream uses UDP port 26400, and requests go to 26401. It also runs in a container, with a file from `./data`. `--build` makes the image again when the code has changed:

```bash
MOLDPUB_OPTIONS="--loss 0.01 --seed 1" docker compose up --build moldpub
```

- **The listener speaks first.** Nasdaq sends to a multicast group, which a container on a Mac can't do. So a listener sends a request for 0 messages to the stream port as a greeting, and the stream goes to whoever greeted last. This greeting isn't in Nasdaq's document.
- **Losses can be repeated.** Which packets of the stream are lost, late or sent twice depends only on the seed and the number of the packet's first message. Heartbeats and the end mark are never touched. The answers to requests can get lost too.
- **Old messages run out.** The latest 256 MB can be asked for again, or as much as `--history-mb` says. A request for older ones gets no answer.
- **It has a speed limit,** 20,000 packets a second unless `--rate` says otherwise, because UDP doesn't tell a sender that it is too fast.
- **Damaged input has no end mark,** so no listener takes it for a complete day.

## Try it

This replays the made-up day of the [README](../README.md) from the file and over the network, with 1 % of the packets thrown away. `diff` prints nothing, because both write the same files:

```bash
./build/release/itch replay ./data/made-up.itch.gz --out ./data/from_file
docker compose up -d --build moldpub
./build/release/itch listen --mold udp://127.0.0.1:26400 --loss 0.01 --out ./data/from_network
docker compose down
diff -r ./data/from_file ./data/from_network
```

`itch listen` has the output options of `itch replay`. At the end it says how many gaps it filled. It exits with 1 when messages stay missing or no sender answers, and then writes no `summary.json`.

Without Docker, start `./build/release/moldpub ./data/made-up.itch.gz` in a second terminal instead.

The whole of 30 December 2019, 268,744,780 messages, gave the same files too, at commit `a478550` on an Apple M5. `moldpub` lost, delayed and repeated 1 % of the packets each, the listener threw away another 1 %, and 174,886 gaps were filled.

With a file that was cut off, one line is different: `summary.json` says `"truncated": false` over the network, because the protocol can't say so.

## The listener

`Listener` gives out what a file would hold: every message once, in order. It is a `ByteSource`, so the reader and the books work on it as they do on a file.

```cpp
#include <iostream>
#include <memory>

#include "itch/feed/replay.hpp"
#include "itch/net/listener.hpp"

int main() {
  itch::net::ListenerOptions options;
  options.disturbance.loss = 0.01;  // loses packets on purpose

  auto source = std::make_unique<itch::net::Listener>(options);
  const itch::net::Listener& listener = *source;
  itch::feed::Reader reader(std::move(source));
  itch::NullHandler handler;
  const auto& report = itch::feed::replay(reader, handler);

  std::cout << report.messages << " messages, " << report.end << ", " << listener.counts().gaps
            << " gaps\n";
  if (report.error) {
    std::cout << report.error.message() << '\n';
  }
}
```

With `moldpub` sending the made-up day of the [README](../README.md), without losses of its own, this prints `90462 messages, complete, 20 gaps`. On a busy machine there can be more, because UDP then loses packets by itself.

## How a gap is found and filled

1. The listener knows which number comes next. A packet that starts later leaves a gap. So do a heartbeat and the end mark, when they name a later number.
2. It waits 2 ms, because often a packet is only late.
3. It asks for what is missing, at most 200 messages in one request and 64 requests at the same time. When an answer holds only a part, it asks for the rest at once.
4. Without an answer it asks again after 20 ms, and then waits twice as long each time, up to half a second.
5. What came after the gap is held, up to 64 MB, and given out once the gap is filled. Messages that come twice are given out once.
6. After 15 requests for the same messages, which takes about 6 seconds, it gives up. Everything before the gap has been given out by then. The stream ends with `kReadError`, and the counts say which messages are missing.

**There is never a silent hole.** The end is only `kComplete` when every message up to the end mark has been given out. The listener also stops with an error when nothing comes for 5 seconds, when another session starts, when a message is empty, and when the end is marked before a message that exists. Each error has a message for people.

The protocol only gives the packets and the sequence numbers. The times and limits above are choices of this project, and `ListenerOptions` has most of them.

## What the tests prove

`tests/net` connects the sender and the listener over real sockets on one machine. The listener must give out the same messages as the file, in the same order:

- without disturbance, with losses of 1 % and 10 %, and with losses of up to 40 % together with as many late and repeated packets. The answers to requests are lost at the same rates.
- after a pause of the listener, with a sender at full speed, so that the system throws packets away by itself.
- with room for only about four packets behind a gap.

When the sender doesn't have the missing messages any more, the listener must give out everything before them and then end with an error.

This doesn't prove how it does on a real network. The losses are spread at random, while real ones often come many at a time, and nothing here ever ran against Nasdaq's servers.

## Known limits

- It can't join Nasdaq's live feed, because it doesn't do multicast and starts with a greeting that only `moldpub` knows.
- `moldpub` sends to one listener at a time.
- UDP can't slow a sender down. A listener that stays too slow falls behind until the sender has thrown away what is missing, and then ends with an error.
- When the sender's file was cut off, the session still ends normally. `moldpub` says so on its side, but the protocol can't pass it on, so `summary.json` says `"truncated": false`.
