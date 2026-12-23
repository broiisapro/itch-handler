# Reader and decoder

`include/itch/feed/` turns a file into calls to a `Handler`: one call for each message, in the order of the stream.

## What it does

- **`Reader`** reads a file, standard input or memory, unzips it if it's gzip, and cuts it into messages.
- **`decode`** turns the bytes of one message into the matching struct and passes it on.
- **`replay`** does both until the stream ends.

```cpp
#include <iostream>

#include "itch/feed/replay.hpp"

struct CountAdds : itch::NullHandler {
  using NullHandler::on;  // without this line, the function below hides all the others
  void on(const itch::AddOrder&, const itch::MessageContext&) { ++count; }
  std::uint64_t count = 0;
};

int main() {
  itch::feed::Reader reader("data/made-up.itch.gz");
  CountAdds adds;
  const itch::feed::StreamReport& report = itch::feed::replay(reader, adds);
  std::cout << adds.count << " adds in " << report.messages << " messages, " << report.end << '\n';
}
```

On the made-up day of the [README](../README.md) this prints `36101 adds in 90462 messages, complete`.

## How it works

1. A `ByteSource` gives out bytes. `FileSource` reads a file or standard input, and `MemorySource` reads a buffer.
2. The first two bytes say whether the input is gzip. If so, zlib or zlib-ng unzips it, up to 1 MiB at a time. A gzip file may have several parts, and the checksum of each is checked.
3. `Reader::next()` returns the next message as a view into its buffer. When a message continues in the next block, the piece that is there is copied in front of the next block, which has room for the longest possible message there. Nothing else is copied after unzipping.
4. `decode` looks at the type byte and checks that the message has the size the specification gives. It then fills the struct from `include/itch/messages.hpp`, field by field, from the list of offsets in that struct.

`MessageContext::sequence` is the place of the message in the stream, and the first one is 1. It isn't a sequence number from Nasdaq, because the files have none.

## Two threads

With `threads = 2`, reading and unzipping run on a second thread, a few blocks ahead, and everything else stays on the caller's thread:

```cpp
itch::feed::Reader reader("data/made-up.itch.gz", {.threads = 2});
```

The messages, the report and any exception are the same as with one thread. The blocks go from one thread to the other through `SpscRing`, a ring of a fixed number of slots for exactly one producer and one consumer. A block stays in its slot, so it isn't copied on the way, and its memory is used again. When one side has nothing to do, it sleeps.

`itch replay --threads 2` does the same for the command.

## Two libraries that unzip

zlib is the default. zlib-ng does the same work and is written for current processors:

```cpp
itch::feed::Reader reader("data/made-up.itch.gz", {.inflate = itch::feed::Inflate::kZlibNg});
```

The messages and the report are the same with both, and `itch replay --inflate zlib-ng` picks it for the command. libdeflate was tried too, but it needs a whole gzip file in memory at once. So it can't read a day in blocks, or a download that was cut off.

## How a stream ends

| `StreamEnd` | Meaning | `itch replay` exits with |
|---|---|---|
| `kComplete` | It ended after a whole message, and every checksum was right | 0 |
| `kTruncated` | The rest is missing, as after a partial download | 0, and `summary.json` says `"truncated": true`. 1 if there was no whole message at all |
| `kDamaged` | The compressed data or a checksum is wrong, or more data follows the end marker | 1, without a summary |
| `kReadError` | The operating system couldn't read the input | 1, without a summary |

Whole messages before the end are always given out, and half a message never is. A length of 0 also ends a stream, as long as nothing but zeros follows it.

Two things don't end a stream. A type that isn't in the specification goes to `on_unknown`, and a known type with the wrong size goes to `on_malformed`. The length in front of every message says where the next one starts.

## Why this way

- **Blocks, not the whole file.** A day is 8.3 GB unzipped. With blocks, memory depends on the number of open orders and not on the size of the file.
- **Broken input is a result, not an exception.** A cut-off download is normal here, so the caller gets a `StreamEnd` to look at. Only a file that can't be opened throws.
- **No allocation per message.** Messages are views into one buffer, and the structs live on the stack. A test counts the allocations.
- **Offsets come from one place.** `kFields` in `messages.hpp` lists the offset, size and member of every field. The decoder and the tests both use it, and the tests compare it with bytes typed by hand from the specification.

## Known limits

- It reads TotalView-ITCH 5.0 only, in the format of Nasdaq's files: a 2-byte length, then the message.
- A plain file without gzip has no checksum. If it was cut exactly between two messages, it looks complete.
- It can't always tell that a file isn't ITCH. The first two bytes are read as a length. `itch replay` refuses an input with no whole message, such as a short text file or an empty one, with exit code 1. A longer file that isn't ITCH can read as unknown or malformed messages and exit with 0, so look at the message counts.
- A message is only valid until the next call to `next()`.
- A `Reader` belongs to one thread. With `threads = 2` it starts and stops the second one by itself.
