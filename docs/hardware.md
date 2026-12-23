# Hardware parser

**This is a simulation. Nothing on this page has run on a chip, and the speeds are calculated.**

Trading firms often decode market data in an FPGA, a chip whose circuits can be programmed. `hw/itch_parser.sv` is a small parser of that kind, written in SystemVerilog and simulated with [Verilator](https://www.veripool.org/verilator/). It shows how the same feed is read by a circuit instead of a program.

## What it reads

The input is the stream as a file holds it, unzipped: each message behind its length in 2 bytes. The parser takes one byte on every clock and never makes its input wait. It gives the fields of three messages:

| Type | Message | Fields besides stock, tracking number, time and order number |
|---|---|---|
| `A` | Order added | Side, shares, stock name, price |
| `E` | Order executed | Shares executed, match number |
| `D` | Order deleted | None |

The result is there on the clock that takes the last byte of the message. The parser steps over every other type by its length, and over an `A`, `E` or `D` with a wrong length. A length of 0 ends the stream.

It has four states: the first byte of the length, the second, the message itself, and the end. While a message comes in, its first 36 bytes are kept. The fields are simply those bytes joined together, because the feed sends numbers with the highest byte first.

## How it is checked

With Verilator installed (`brew install verilator`, or the packages `verilator` and `zlib1g-dev` on Ubuntu) and the C++ programs built:

```bash
make -C hw sim
make -C hw compare-check INPUT=tests/data/slice.itch
```

- **`sim`** runs a test bench with bytes typed by hand from the specification. It covers wrong lengths, unknown types, a pause before every byte position in turn, and a reset in the middle of a message.
- **`compare-check`** reads the same file with the parser and with `itch dump`, and compares every field of every `A`, `E` and `D`. It must end with `hw/sw field match: 100%`. Then it does the same with a parser that has one wrong bit in the price, and fails unless the comparison notices.

`make -C hw compare INPUT=<file>` compares any other file. On the made-up day of the [README](../README.md), all 76,517 messages of the three types match.

CI runs all of this on Linux when the parser, the decoder or the tools change.

## How fast it would be

`make -C hw report` counts the clocks in the simulation, on the made-up day, and calculates the rest for a clock of 125 MHz:

| Type | Clocks for a message | Million messages a second at 125 MHz, calculated |
|---|---|---|
| `A` | 38 | 3.29 |
| `E` | 33 | 3.79 |
| `D` | 21 | 5.95 |
| All types of the made-up day, on average | 30.67 | 4.08 |

`make -C hw report-check` compares such a report, on a short stream, with a table worked out by hand. A message costs its length and the 2 bytes in front of it. So the parser is exactly as fast as its input: one byte a clock.

**The clock is an assumption.** 125 MHz is the rate at which gigabit Ethernet delivers bytes. The design was never synthesized, which means turned into a real circuit, so nothing shows that a chip could run it at that rate. `CLOCK_MHZ=156.25` calculates with another one.

These figures can't be compared with the speeds of the C++ program. The parser only takes messages apart, while `itch replay` also unzips and rebuilds the books.

## Known limits

- It reads 3 of the 23 types, and it doesn't rebuild books.
- One byte a clock is simple but slow. Designs for faster networks take 8 or more bytes a clock, and must then handle messages that start in the middle of a word.
- The input is the bare stream. On a network, UDP and MoldUDP64 headers come around it, and lost packets have to be asked for again. That part exists only in C++, see [network.md](network.md).
