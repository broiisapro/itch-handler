# Expected results

Scenarios for `itchgen`, with what a replay of each must find. Everything expected was worked out
by hand from the specification and the rules of the books, never copied from a program's output.

## Field values

`every_message.yaml` has all 23 message types with unusual values.
`every_message.fields.yaml` gives the value of every field of each message, so a decoder can be
compared with it.

## Books

Each other scenario `<name>.yaml` explains itself in its comments and has a folder
`<name>.expected` with three files:

| File | Columns |
|---|---|
| `tob.csv` | `ts,seq,locate,stock,bid_price,bid_size,ask_price,ask_size` |
| `trades.csv` | `ts,seq,locate,stock,kind,match,shares,price,side,printable,cross_type` |
| `violations.csv` | `ts,seq,locate,stock,order_ref,kind,session,trading_state,explained` |

The columns mean what the columns of the same name in `py/README.md` mean, for `quotes.parquet`,
`trades.parquet` and `violations.parquet`. In these files:

- Prices are whole numbers with four implied decimals: `100500` is $10.05.
- An empty value means there is none, such as the bid price when nobody is buying.
- `printable` and `explained` are `true` or `false`.
- `seq` counts the messages of the scenario from 1.
- Rows are in the order of the stream. A file with nothing to report has only its first line.

The tests in this folder check these files against a very simple book of their own. They use
neither the reader, the decoder nor the books of the library.

## Crosses

Some folders also have `crosses.csv`: what `itchtools crosses` must say about the scenario, without
its last column, the sentence that gives the reason. These are the columns `py/README.md` describes,
with prices as that tool writes them, in dollars with four decimals. The test runs `itchgen`,
`itch` and `itchtools` as programs.

## The made-up day

`itchgen --day --seed <n>` writes a whole day of 50 stocks. It has no folder of expected files:
`test_day.cpp` replays it with the `itch` program and compares the counts in `summary.json` with
what the generator says it wrote.
