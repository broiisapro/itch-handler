# The hardware parser

`itch_parser.sv` reads a TotalView-ITCH 5.0 stream one byte per clock and gives the fields of add
order (`A`), order executed (`E`) and order delete (`D`). It finds where each message ends from the
2-byte length in front of it and steps over all other types. The top of the file says how its ports
behave.

It is only simulated. Nothing here has been on a real chip.

```
brew install verilator     # or your system's package, and zlib's headers on Linux
make -C hw sim
make -C hw compare INPUT=tests/data/slice.itch
make -C hw report
```

`sim` lints the design, where any warning fails, and runs `tb_parser.cpp`: bytes typed by hand from
the specification, wrong lengths and unknown types, a pause before every byte position in turn, a
reset in the middle of a message and a length of 0.

## Against the C++ decoder

`compare` runs the parser and `itch dump` on the same file, gzipped or not, and compares every field
of every `A`, `E` and `D` by message number. It needs the C++ programs built first, as the top
README says. It ends with `hw/sw field match: 100%` only when nothing differs, is missing or is
extra. `compare-check` also builds a parser with one bit of the price turned over, and fails unless
the comparison notices.

A made-up day works too:

```
./build/release/itchgen --day --seed 1 --out data/day.itch.gz
make -C hw compare INPUT=data/day.itch.gz
```

## How fast it would be

```
make -C hw report                                # a made-up day, at 125 MHz
make -C hw report INPUT=<file> CLOCK_MHZ=156.25  # another file, at another clock
```

The table gives the clocks each type of message took in the simulation and how many messages a second
that is at the stated clock. The parser takes a byte on every clock, so a message costs its length
and the two bytes that give the length. 125 MHz is the byte clock of gigabit Ethernet. It is an
assumption: the design has not been synthesized, so nothing shows that a chip could run at it. The
input is the stream of messages alone, without the UDP and MoldUDP64 headers around it on a network.

`report-check` runs the report on a short stream and compares the table with one worked out by hand.
It also damages a made-up day, which the report has to refuse.
