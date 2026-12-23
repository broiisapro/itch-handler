# Output files

`include/itch/output/` writes what a replay found, and `itchtools` reads it.

## What it does

`itch replay <input> --out <folder>` writes five files:

| File | Holds | Record |
|---|---|---|
| `tob.bin` | The best bid and ask of a stock, each time one changes in price or size | 48 bytes |
| `trades.bin` | Every execution, trade, cross and broken trade | 48 bytes |
| `symbols.bin` | The name of each stock number, for that day | 16 bytes |
| `violations.bin` | Everything that was wrong with a book or a message about it | 32 bytes |
| `summary.json` | Counts: messages by type, stocks, orders, violations | |

Each binary file starts with a header of 16 bytes: the letters `ITBR`, the format version (1), the kind of file (1 to 4, in the order above) and the size of one record. The records follow in the order of the stream. `include/itch/records.hpp` explains every field.

## Reading the files

These examples use the made-up day from the [README](../README.md).

The usual way is through Parquet, which has stock names, exact decimal prices and real empty values. [py/README.md](../py/README.md) describes every column.

```bash
uv run --project py itchtools to-parquet ./data/made-up ./data/made-up-parquet
uv run --project py itchtools crosses ./data/made-up-parquet ./data/crosses.csv
uv run --project py itchtools report ./data/made-up ./data/made-up-parquet ./data/report.md
```

`crosses` checks the price of every opening and closing cross against the quotes. `report` puts the counts, violations, crosses and a few prices on one page.

The binary files are just as easy to read directly, because a record is on disk as it is in memory. This prints how many trades there were and the price of the last one with shares. Broken trades and the crosses of quiet stocks have none:

```python
import numpy as np

trade = np.dtype([
    ("ts", "<u8"), ("seq", "<u8"), ("match", "<u8"), ("shares", "<u8"),
    ("price", "<u4"), ("locate", "<u2"), ("kind", "S1"), ("side", "S1"),
    ("printable", "u1"), ("cross_type", "S1"), ("zero", "V6"),
])
trades = np.fromfile("data/made-up/trades.bin", dtype=trade, offset=16)
last = trades[trades["shares"] > 0][-1]
print(len(trades), "trades, the last at", last["price"] / 10_000)
```

It prints `8631 trades, the last at 240.03`.

## How it works

The books call a sink for each trade, quote and violation. `itch replay` passes these on to `OutputWriter`, which has a buffer of 1 MiB for each file. At the end the four files are closed, and only then is `summary.json` written. So a folder with a summary comes from a replay that finished.

An error while writing, such as a full disk, stops the replay. It exits with 1, says what happened and leaves no summary.

| Exit code | Meaning |
|---|---|
| 0 | The replay finished. The input may have been cut off, and then the summary says `"truncated": true` |
| 1 | The input can't be opened, is damaged or holds no whole message, the books don't add up, or the output can't be written |
| 2 | The command was used wrongly |

Violations don't change the exit code. Their number is in the summary.

### Writing only a part

- `--symbols` and `--from` leave records out of the binary files. The books still see every message, so what is written is the same as in a full replay, and `summary.json` still counts everything.
- `--until` and `--max-messages` stop the replay, so the summary counts only what came before.
- A name in `--symbols` that isn't in the stream is mentioned on the screen. It isn't an error.

## Why this way

- **Fixed binary records, not CSV.** They are small, exact and quick to write, and a record can be copied to the file as it is.
- **Parquet comes from Python,** so the C++ program doesn't need a large library to build.
- **The same input gives the same bytes.** Nothing in the files depends on the time, a path or the machine. Two replays can be compared with `diff -r`, which is how a change to the code is checked against a real day.

## Known limits

- Only the best bid and ask are written, not the prices behind them.
- The files aren't compressed. For the whole of 30 December 2019, `tob.bin` is 6.0 GB with 124,767,189 quotes and `trades.bin` is 0.3 GB. The same data takes 1.8 GB as Parquet.
- They can only be written and read directly on little-endian machines, which includes every current Mac and PC.
- Replaying into a folder that has an earlier replay replaces its files.
