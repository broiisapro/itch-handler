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

## Crosses

```
uv run itchtools crosses <folder of Parquet files> <out.csv>
```

Writes one line for every opening and closing cross and prints how many got each verdict,
with a line for every unexplained one. An unexplained cross doesn't change the exit code.

How a cross looks in the feed, seen on 2019-12-30:

- The `Q` message reports the price and the shares. All 8,906 stocks have one for the
  opening and one for the closing. 5,820 and 6,369 of them are for 0 shares at price 0.
- Orders that were on the screen and filled in the cross get a `C` message that isn't
  printable, at the cross price, with the same time as the `Q`, just before it. None came
  after an opening or closing `Q`. After a halt they can, and those crosses aren't listed.
- Orders meant only for the auction aren't in the feed. So a cross can fill displayed
  orders that were priced better than it, and then its price is outside the quotes from
  before those fills.

| Verdict | Meaning |
|---|---|
| `inside` | the price is within the best bid and ask from before the first fill |
| `explained` | it is outside them, but the cross filled displayed orders priced better than it, and the price is within the best bid and ask they leave behind |
| `unexplained` | neither, or there are no quotes before the cross |
| `no cross` | 0 shares, so there is no price to check |

The columns are `cross` (`opening` or `closing`), `stock`, `time`, `seq`, `shares`,
`price`, `bid_before`, `ask_before` (before the first fill), `bid_left`, `ask_left` (at the
`Q` message), `verdict` and `reason`. An empty quote means that side had no orders.

The indicative prices of the `I` messages aren't used: the output of `itch replay` doesn't
carry them.

The quotes must cover the whole stream. On output written with `--from`, crosses can show
as unexplained for lack of earlier quotes.

## Report

```
uv run itchtools report <replay output folder> <folder of Parquet files> <out.md>
```

Writes one Markdown page. The counts of messages, orders and violations come from
`summary.json`; the crosses and the prices of AAPL, MSFT and SPY at 10:00 come from the
Parquet files, so give both folders from the same replay. A price at 10:00 is the best
bid, the best ask and the last printable trade that wasn't broken, up to 10:00:00.

## Checking closing prices against Tiingo

```
TIINGO_API_KEY=... uv run itchtools check-eod <folder of Parquet files> --date 2019-12-30
```

Compares the closing cross of up to 40 stocks, those with the most money traded in it,
with [Tiingo](https://www.tiingo.com)'s unadjusted close for that day, and prints a table of
matches, mismatches and missing stocks. It exits with 0 only when every one matches. Give
the date of the data: the Parquet files don't carry it.

A free Tiingo key is enough (50 requests an hour). The key is read from `TIINGO_API_KEY`,
sent only to Tiingo, and neither printed nor saved. Answers are kept in
`~/.cache/itch-handler/tiingo/`, so running it again asks only for what is missing.

## Comparing with expected results

```
uv run itchtools compare <folder of Parquet files> <folder of expected CSV files>
```

Prints `identical`, or the first ten differences and exits with 1. The expected folder holds
`tob.csv`, `trades.csv` and `violations.csv`, with the columns of `quotes.parquet`,
`trades.parquet` and `violations.parquet`. In them prices are whole numbers with four implied
decimals (`100500` is $10.05) and an empty value means there is none.

`ctest` takes every scenario in `tests/golden/` from `itchgen` to `compare`. Those tests need uv.
