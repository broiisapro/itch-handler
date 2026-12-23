# The hardware parser

`itch_parser.sv` reads a TotalView-ITCH 5.0 stream one byte per clock and gives the fields of add
order (`A`), order executed (`E`) and order delete (`D`). It finds where each message ends from the
2-byte length in front of it and steps over all other types. The top of the file says how its ports
behave.

It is only simulated. Nothing here has been on a real chip.

```
brew install verilator     # or your system's package
make -C hw sim
```

`sim` lints the design, where any warning fails, and runs `tb_parser.cpp`: bytes typed by hand from
the specification, wrong lengths and unknown types, a pause before every byte position in turn, a
reset in the middle of a message and a length of 0.
