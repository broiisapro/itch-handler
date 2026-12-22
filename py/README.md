# itchtools

Python tools for the files that `itch replay` writes. Needs [uv](https://docs.astral.sh/uv/).

```
cd py
uv sync --frozen
uv run itchtools --help
uv run pytest -q
```

## Parquet

```
uv run itchtools to-parquet <replay output folder> <folder for the Parquet files>
```

Writes `quotes.parquet`, `trades.parquet`, `stocks.parquet` and `violations.parquet`. It reads the
input a million records at a time, so memory stays flat however long the day is. Rows are in the
order of the stream.

The command exits with 1 and writes nothing when the folder has no `summary.json` (the replay did
not finish), or a file has the wrong header or ends in half a record.

In every file:

- `ts` is nanoseconds since midnight, New York time.
- `seq` is the place of the message in the stream, 1 for the first one.
- `locate` is Nasdaq's number for the stock on that day, and `stock` is its name. `stock` is null
  when the stream had no directory message for that number.
- Prices are `decimal(10, 4)`, exact to the ten-thousandth. They are never floating point.

### quotes.parquet

A row for every change of a stock's best bid or ask, in price or size.

| Column | Type | Meaning |
|---|---|---|
| `ts` | uint64 | time of the message that caused the change |
| `seq` | uint64 | that message |
| `locate` | uint16 | stock number |
| `stock` | string | stock name |
| `bid_price` | decimal(10, 4) | best bid, null when nobody is buying |
| `bid_size` | uint64 | all shares at the best bid, 0 when nobody is buying |
| `ask_price` | decimal(10, 4) | best ask, null when nobody is selling |
| `ask_size` | uint64 | all shares at the best ask, 0 when nobody is selling |

### trades.parquet

A row for every execution, trade, cross and broken trade.

| Column | Type | Meaning |
|---|---|---|
| `ts` | uint64 | time |
| `seq` | uint64 | message |
| `locate` | uint16 | stock number |
| `stock` | string | stock name |
| `kind` | string | message type: `E` and `C` executions, `P` trade off the book, `Q` cross, `B` broken trade |
| `match` | uint64 | Nasdaq's match number. For `B`, the trade that was broken |
| `shares` | uint64 | shares traded, 0 for `B` |
| `price` | decimal(10, 4) | price it traded at, null for `B` |
| `side` | string | `B` or `S`, the side of the resting order. `P` always says `B`. Null for `Q` and `B` |
| `printable` | bool | true when it counts towards volume |
| `cross_type` | string | for `Q`: `O` opening, `C` closing, `H` halted or new listing. Null otherwise |

### stocks.parquet

| Column | Type | Meaning |
|---|---|---|
| `locate` | uint16 | stock number |
| `stock` | string | stock name |

### violations.parquet

A row for everything that was wrong with a book, or with a message about it.

| Column | Type | Meaning |
|---|---|---|
| `ts` | uint64 | time |
| `seq` | uint64 | message |
| `locate` | uint16 | stock number of the message |
| `stock` | string | stock name |
| `order_ref` | uint64 | the order number that is wrong |
| `kind` | string | `unknown_order`, `too_many_shares`, `wrong_stock`, `crossed_book` or `duplicate_order` |
| `session` | string | last system event: `O`, `S`, `Q`, `M`, `E` or `C`. Null before the first |
| `trading_state` | string | state of the stock: `T`, `H`, `P` or `Q`. Null when none was sent yet |
| `explained` | bool | true when it is expected at that moment, such as during a halt |

## Comparing with expected results

```
uv run itchtools compare <folder of Parquet files> <folder of expected CSV files>
```

Prints `identical`, or the first ten differences and exits with 1. The expected folder holds
`tob.csv`, `trades.csv` and `violations.csv`, with the columns of `quotes.parquet`,
`trades.parquet` and `violations.parquet`. In them prices are whole numbers with four implied
decimals (`100500` is $10.05) and an empty value means there is none.

`ctest` takes every scenario in `tests/golden/` from `itchgen` to `compare`. Those tests need uv.
