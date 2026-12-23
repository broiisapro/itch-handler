# Testing

A mistake in a feed handler rarely crashes. It gives a book that looks fine and is wrong. So the same thing is checked in several ways that don't share code.

## The layers

| What is checked | Against what | Where |
|---|---|---|
| Each field of each message | Bytes typed by hand from the tables in Nasdaq's specification | `tests/contract`, `tests/feed` |
| Reading a stream | The same messages cut at every byte, sent in small pieces, damaged, and cut off | `tests/feed` |
| The books | Small cases with a known answer, and a second, deliberately simple book | `tests/book`, `tests/golden` |
| Whole streams | Expected quotes, trades and violations worked out by hand | `tests/golden` |
| The programs | Their output, messages and exit codes | `tests/cli`, `tests/itchgen`, `tests/output` |
| The Python tools | Small files made in the tests | `py/tests` |
| Any input at all | Rules that must always hold, with fuzzing | `fuzz` |
| A real day | The checks on the books, and the prices of the opening and closing crosses | `itch replay`, `itchtools crosses` |

## Running them

```bash
ctest --preset release
bash scripts/ci/python.sh
```

The same tests with AddressSanitizer and UndefinedBehaviorSanitizer, which find reads outside a buffer and undefined behaviour:

```bash
cmake --preset asan && cmake --build --preset asan
ctest --preset asan
```

And with ThreadSanitizer, which finds two threads using the same data without agreeing on an order:

```bash
cmake --preset tsan && cmake --build --preset tsan
ctest --preset tsan
```

`scripts/ci/verify.sh` runs everything in one go on a new clone, with a replay of the first 512 MB of a real day.

## Scenarios

A scenario is a short list of messages in YAML, with a folder of the quotes, trades and violations it must give. The expected files are worked out by hand and never copied from the program. [tests/golden/README.md](../tests/golden/README.md) describes them.

`ctest` takes each one through the whole chain. By hand it looks like this, and prints `identical`:

```bash
mkdir -p data
./build/release/itchgen --scenario tests/golden/replace_and_execute.yaml --out ./data/scenario.itch.gz
./build/release/itch replay ./data/scenario.itch.gz --out ./data/scenario
uv run --project py itchtools to-parquet ./data/scenario ./data/scenario-parquet
uv run --project py itchtools compare ./data/scenario-parquet tests/golden/replace_and_execute.expected
```

`itchgen --random <messages> --seed <n>` makes up a stream of any length, and `itchgen --day --seed <n>` a trading day of 50 stocks with a halt and crosses. The same seed always gives the same file.

## Fuzzing

Fuzzing feeds the reader and the decoder changed input for as long as it is given, and looks for crashes and broken rules. For example, a decoded message must encode to the same bytes again, and the reader must find the same messages as a much simpler one, whatever the block size.

```bash
CC=clang CXX=clang++ ./fuzz/run.sh 60
```

This needs Linux, because the compiler that comes with Xcode has no libFuzzer. CI runs it for a minute per target on every pull request and for ten minutes per target every night. An input that fails is kept. On other machines `ctest` runs the same rules on a fixed set of damaged inputs.

## A whole real day

The file for 30 December 2019 is 3.5 GB.

```bash
uv run --project py python scripts/fetch_sample.py --date 2019-12-30 --max-bytes 4000000000 --out ./data/20191230.gz
./build/release/itch replay ./data/20191230.gz --out ./data/20191230 --summary
uv run --project py itchtools to-parquet ./data/20191230 ./data/20191230-parquet
uv run --project py itchtools crosses ./data/20191230-parquet ./data/20191230-crosses.csv
```

What commit `3801c8d` found on it, on an Apple M5:

| | |
|---|---|
| Messages | 268,744,780 in 8,251,407,909 bytes. None unknown, none with a wrong length |
| Orders | 140,270,523 added and as many removed. No book has an order left at the end |
| Unexplained violations | 0 |
| Explained violations | 30 crossed books, all in stocks that weren't trading at that moment |
| Opening crosses with shares | 3,086: 2,673 inside the quotes, 413 explained, 0 unexplained |
| Closing crosses with shares | 2,537: 2,285 inside the quotes, 252 explained, 0 unexplained |
| Memory at most | 307 MB |

A cross is *inside* when its price is within the best bid and ask from before it, and *explained* when it is outside them only because it filled displayed orders with a better price.

## In CI

Every pull request must pass a release build with all tests on macOS, the three sanitizers on Linux, fuzzing, the formatting check and the Python checks.

## Known limits

- CI never downloads one of Nasdaq's files, so the real day is only checked by hand.
- The order books are checked against rules, hand-made results and the prices of crosses. There is no second source for the full book of a real day.
- Leaks are only looked for on Linux, because Apple's sanitizer can't.
- Only clang is tested.
