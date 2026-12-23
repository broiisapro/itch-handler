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
