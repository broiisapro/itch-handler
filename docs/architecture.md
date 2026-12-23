# Architecture

itch-handler reads one of Nasdaq's TotalView-ITCH 5.0 files, decodes every message, rebuilds the order book of every stock and writes what happened to small binary files. Python tools turn those files into Parquet.

Three programs come out of the build. `itch` has the commands `replay`, `listen`, `stats`, `dump` and `bench`. `itchgen` makes up ITCH streams for tests, from a written scenario or at random. `moldpub` sends a file as network packets, to try the network part without a network.

This page is the overview. Each part has its own:

- [Reader and decoder](feed.md)
- [Order books and checks](book.md)
- [Network](network.md)
- [Output files](output.md)
- [Hardware parser](hardware.md), only simulated
- [Testing](testing.md)

## How data moves

```mermaid
flowchart LR
    file["gzip file<br>or stdin"] --> reader
    network["UDP packets"] --> listener
    subgraph cpp["C++ program"]
        listener["Listener<br>fills gaps"] --> reader["Reader<br>unzips in blocks,<br>cuts out messages"] --> decoder["Decoder<br>bytes to structs"]
        decoder -- "Handler calls" --> books["Books and checks<br>one book per stock"]
        books --> writer["Record writer"]
    end
    writer --> records["Binary records<br>and summary.json"]
    records --> python["itchtools<br>(Python)"]
    python --> parquet["Parquet"]
```

A stream from the network goes through the listener first, which gives out the same bytes that a file holds. The rest works the same for both.

1. **Reader.** Unzips the file in blocks and cuts it into messages. Each message has a 2-byte length in front of it, and can start in one block and end in the next. A file that was cut off, such as a partial download, ends cleanly at its last whole message.
2. **Decoder.** Looks at the first byte of a message, its type, and fills the matching struct from `include/itch/messages.hpp`. Types that aren't in the specification and messages with the wrong length are reported and skipped.
3. **Books and checks.** Keeps every resting order and the price levels of every stock. After each message it checks that the book still makes sense: the order exists, no more shares are taken than are left, and the best bid isn't above the best ask during continuous trading. A problem is recorded together with the state of the market at that moment. It never stops the program.
4. **Record writer.** Writes the best bid and ask, the trades, the stock names and the problems found, and last of all `summary.json`. A folder without a summary comes from a replay that didn't finish.
5. **Python tools.** Convert the records to Parquet and compare them with expected results. Parquet stays out of the C++ program, which keeps that build small.

A replay never unzips the file to disk and never holds the whole of it in memory. Prices are whole numbers in the feed's own units, and times are nanoseconds since midnight. The decoder and the books use no floating-point numbers.

## Where the parts meet

The headers directly in `include/itch/` are shared by every part:

| Header | What it holds |
|---|---|
| `include/itch/endian.hpp` | Reads of big-endian numbers: 2, 4, 6 and 8 bytes |
| `include/itch/price.hpp` | `Price4` and `Price8`, prices with four and eight implied decimals |
| `include/itch/types.hpp` | `TimestampNs`, and `Alpha` for text padded with spaces |
| `include/itch/messages.hpp` | One struct for each of the 23 messages. `kFields` says where each field sits in the message as sent |
| `include/itch/handler.hpp` | The `Handler` concept, and `NullHandler` to derive from |
| `include/itch/records.hpp` | The layout of the output files |
| `include/itch/version.hpp` | The version of the library |

Each part has its own folder:

| Header | What it holds |
|---|---|
| `include/itch/feed/source.hpp` | `ByteSource`, where bytes come from: a file, standard input or memory. `StreamEnd` says how a stream ended |
| `include/itch/feed/reader.hpp` | `Reader`, which unzips a stream and cuts it into messages |
| `include/itch/feed/decoder.hpp` | `decode`, which turns one message into a call to a `Handler` |
| `include/itch/feed/replay.hpp` | `replay`, which does both for a whole stream |
| `include/itch/feed/spsc_ring.hpp` | `SpscRing`, which hands blocks from one thread to another |
| `include/itch/book/book_builder.hpp` | `BookBuilder`, the `Handler` that rebuilds and checks the books |
| `include/itch/book/order_books.hpp` | `OrderBooks`, which stores the orders and price levels |
| `include/itch/book/order_table.hpp` | `OrderTable`, which finds an order by its number |
| `include/itch/book/sink.hpp` | `Sink`, the calls the books make for each trade, quote and violation |
| `include/itch/book/counts.hpp` | `BookCounts`, the totals of a stream |
| `include/itch/book/reconcile.hpp` | `find_problem`, which checks at the end that no order got lost |
| `include/itch/net/mold.hpp` | `Packet` and `PacketBuilder`, which read and build MoldUDP64 packets, the way the feed travels over a network |
| `include/itch/net/publisher.hpp` | `Publisher`, which sends a stream as packets, and again on request |
| `include/itch/net/listener.hpp` | `Listener`, the `ByteSource` that receives packets and fills gaps |
| `include/itch/net/history.hpp` | `History`, the latest messages, kept to be sent again |
| `include/itch/net/disturber.hpp` | `Disturber`, which loses, delays and repeats packets on purpose |
| `include/itch/net/udp_socket.hpp` | `UdpSocket`, and `Address` |
| `include/itch/output/writer.hpp` | `OutputWriter`, which writes the output folder |
| `include/itch/output/summary.hpp` | `Summary`, the counts in `summary.json` |

A `Handler` has one `on(...)` function for each message, plus `on_unknown` and `on_malformed`. The compiler refuses a handler that misses one. The books, the message counts and the tests are all handlers, so each can be tested without the others:

```cpp
#include "itch/handler.hpp"

struct CountAdds : itch::NullHandler {
  using NullHandler::on;  // without this line, the function below hides all the others
  void on(const itch::AddOrder&, const itch::MessageContext&) { ++count; }
  std::uint64_t count = 0;
};
static_assert(itch::Handler<CountAdds>);
```

## Two choices

### Decoded structs, not views over the raw bytes

A view reads a field from the raw bytes each time it's used. That can save work, but everyone who uses it has to think about byte order. Here the decoder fills a plain struct in the machine's own byte order. That is safer and easier to test, and once the decoder is inlined the compiler can drop the fields nobody uses. The choice sits behind `Handler`, so it can change if measurements say so.

### One table for all orders, and sorted price levels for each stock

Order numbers are unique within a day, so one flat hash table holds every order. A table for each stock would waste memory, because a day has thousands of stocks and most are quiet: 8,906 on 30 December 2019, and 12,110 on 9 December 2025.

The price levels of a stock sit in a sorted vector with the best price at the end, because most changes happen near the best price. An array indexed by price would be faster to look up, but prices run from under $1 up to $200,000, the most the feed allows.

## Output files

Each binary file starts with a 16-byte `FileHeader`: the letters `ITBR`, the format version, the kind of record and the size of one record. Records of one kind follow, in the order of the stream. Numbers are little-endian, and prices have four implied decimals.

| File | Record | Bytes | Written |
|---|---|---|---|
| `tob.bin` | `TopOfBookRecord` | 48 | When the best bid or ask of a stock changes, in price or size |
| `trades.bin` | `TradeRecord` | 48 | For every execution, trade, cross and broken trade |
| `symbols.bin` | `SymbolRecord` | 16 | For every stock in the directory. It links the feed's locate code to a name |
| `violations.bin` | `ViolationRecord` | 32 | When a check on the book fails |

`include/itch/records.hpp` explains every field. The records have no hidden padding, and nothing in them depends on the time of day, a path or the machine. The same input gives the same bytes every time.
