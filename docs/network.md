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

The stream uses UDP port 26400, and requests go to 26401. It also runs in a container, with a file from `./data`:

```bash
MOLDPUB_OPTIONS="--loss 0.01 --seed 1" docker compose up moldpub
```

- **The listener speaks first.** Nasdaq sends to a multicast group, which a container on a Mac can't do. So a listener sends a request for 0 messages to the stream port as a greeting, and the stream goes to whoever greeted last. This greeting isn't in Nasdaq's document.
- **Losses can be repeated.** Which packets of the stream are lost, late or sent twice depends only on the seed and the number of the packet's first message. Heartbeats and the end mark are never touched. The answers to requests can get lost too.
- **Old messages run out.** The latest 256 MB can be asked for again, or as much as `--history-mb` says. A request for older ones gets no answer.
- **It has a speed limit,** 20,000 packets a second unless `--rate` says otherwise, because UDP doesn't tell a sender that it is too fast.
- **Damaged input has no end mark,** so no listener takes it for a complete day.
