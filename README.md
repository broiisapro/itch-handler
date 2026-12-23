# itch-handler

itch-handler decodes Nasdaq's real binary market-data feed, TotalView-ITCH 5.0, directly from the gzip sample files Nasdaq publishes. It rebuilds the order book of every stock and checks the books after every message.

It is built like a production feed handler: fixed-point prices, big-endian decoding, no memory allocated per message, and tests for every message type with bytes typed by hand from the specification. C++20, with Python tools for the results.

![A replay of the first 64 MB of a real trading day, run twice with identical results](docs/images/replay.gif)

## Does it get the books right?

A replay of Nasdaq's whole file for 30 December 2019:

| Check | Result |
|---|---|
| Messages decoded | 268,744,780, none unknown and none with a wrong length |
| Stocks | 8,906 |
| Orders | 140,270,523 added and as many removed, so every book is empty at the end |
| Messages that didn't fit the books, or books crossed without a reason | 0 |
| Opening and closing crosses with shares | 5,623, each at a price that fits the quotes around it |
| Closing cross of Apple and Microsoft | $291.52 and $157.59, the same as the published closing prices |
| The same input twice | Identical files |
| Sent over UDP, with 1 % of the packets lost on purpose on each side | Identical files, after filling 174,886 gaps |

Measured at commit `3801c8d`, and the UDP row at `a478550`, on an Apple M5 with 32 GB. The replay needed 307 MB of memory at most. The closing prices are Yahoo Finance's, with Apple's multiplied by four for its later split. [docs/testing.md](docs/testing.md) has the commands to repeat this and says what each check means.

## How fast is it?

Millions of messages a second, over the whole file for 30 December 2019 (268,744,780 messages):

| Mode | What it measures | Median | Range |
|---|---|---|---|
| `decode` | Decoding, from memory | 189.71 | 181.42 to 189.94 |
| `book` | Decoding and rebuilding the books, from memory | 12.54 | 12.03 to 12.57 |
| `e2e` | The same, with unzipping the file by zlib | 6.95 | 6.92 to 7.11 |
| `e2e`, 2 threads | Unzipping on a second thread | 11.96 | 11.94 to 12.01 |
| `e2e`, zlib-ng | Unzipping by zlib-ng | 7.75 | 7.72 to 7.82 |
| `e2e`, 2 threads and zlib-ng | Both | 11.99 | 11.80 to 12.06 |

The target was 10 million messages a second for `book` on one thread. It reaches that: the slowest of its five runs handled 12.03 million. With a second thread, unzipping the file costs little, and zlib-ng then makes no clear difference.

Measured on 23 December 2026 at commit `a97eb35`, with five runs of each mode, on an Apple M5 with 10 cores, with Apple clang 21.0.0 (`clang-2100.5.3.3`) and `-O3 -DNDEBUG`. The load average was 2.50 at the start, the highest that `scripts/run_benchmarks.sh` accepts. That script repeats the measurement, and refuses a machine that stays busy.

## How it works

```mermaid
flowchart LR
    file["gzip file<br>or stdin"] --> reader["Reader<br>unzips in blocks"]
    reader --> decoder["Decoder<br>bytes to structs"]
    decoder --> books["Books and checks<br>one book per stock"]
    books --> records["Binary records<br>and summary.json"]
    records --> python["itchtools (Python)<br>Parquet and reports"]
```

[docs/architecture.md](docs/architecture.md) is the overview. There is a page for the [reader and decoder](docs/feed.md), the [order books](docs/book.md), the [network part](docs/network.md), the [output files](docs/output.md), the [hardware parser](docs/hardware.md) and the [tests](docs/testing.md).

## Build

Needs a C++20 compiler (Xcode's command-line tools on macOS, clang on Linux), CMake 3.28 or newer, Ninja, pkg-config, and [uv](https://docs.astral.sh/uv/) for the Python tools and some of the tests. On Linux, run `export CC=clang CXX=clang++` first, because the default there is usually GCC, which this project isn't built with.

```bash
./scripts/bootstrap_vcpkg.sh
cmake --preset release && cmake --build --preset release
ctest --preset release
```

## Try it

This needs no download. `itchgen` makes up a trading day of 50 stocks with opening and closing crosses and a halt, and `itch replay` rebuilds its books:

```bash
mkdir -p data
./build/release/itchgen --day --seed 1 --out ./data/made-up.itch.gz
./build/release/itch replay ./data/made-up.itch.gz --out ./data/made-up --summary
```

The output folder holds the best bid and ask after every change, the trades, the stock names, anything that was wrong with a book, and a summary.

- `itch replay` can also write only some stocks (`--symbols AAPL,MSFT`) or part of the day (`--from 09:30 --until 10:00`). `--threads 2` unzips on a second thread, and `--inflate zlib-ng` uses another library for it. The files that come out are the same.
- `itch stats <file>` counts the messages by type.
- `itch dump <file>` prints every message with its fields, one a line. `--types A,E` prints only those types.
- `itch listen --mold udp://127.0.0.1:26400 --out <folder>` does what `replay` does with a stream from the network. `moldpub <file>` sends one, and [docs/network.md](docs/network.md) shows both together.
- `itch bench --input <file>` measures how many messages a second this machine handles.

Each command explains its options with `--help`.

## With real data

The first command downloads the first 64 MB of Nasdaq's file for 30 December 2019; the whole file is 3.5 GB. The second replays it, and says `truncated stream: stopped cleanly` because the file is only the start of a day. The third turns the result into Parquet files, with stock names and exact decimal prices.

```bash
uv run --project py python scripts/fetch_sample.py --date 2019-12-30 --max-bytes 67108864 --out ./data/sample.part.gz
./build/release/itch replay ./data/sample.part.gz --out ./data/sample --summary
uv run --project py itchtools to-parquet ./data/sample ./data/sample-parquet
```

[py/README.md](py/README.md) describes every column, and the commands that check the crosses and write a report.

## Limits

- It reads files, and network streams from its own sender. It can't join Nasdaq's live feed.
- The feed only shows displayed orders, so the books don't have hidden ones.
- A crossed book counts as normal while an auction's trades are still being printed, for at most 10 ms. The specification gives no limit, so that number is a choice.
- The [hardware parser](docs/hardware.md) in `hw` is only simulated, and reads three of the 23 message types.
- It is tested with clang on Apple Silicon and on x86-64 Linux. GCC isn't supported.

The page of each part lists its other limits.

## Checks

CI runs the tests on macOS, the tests with AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer on Linux, a short round of fuzzing, and these two:

```bash
bash scripts/ci/format.sh    # C++ formatting. Add --fix to correct it
bash scripts/ci/python.sh    # lint, formatting and tests of the Python code
```

`scripts/ci/verify.sh` runs everything on a new clone, with two replays of the first 512 MB of a real day that must give the same files. It leaves the clone, 2.9 GB, in the temporary folder. With `--skip-download` it uses a made-up day.

## Data and licence

The market data belongs to Nasdaq. [Its server](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/) has the sample files; this repo never includes any part of one, and git ignores the `data` folder. This project has no connection with Nasdaq.

The code is under the MIT licence, see [LICENSE](LICENSE). [SECURITY.md](SECURITY.md) says how to report a security problem.
