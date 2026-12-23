# itch-handler

A C++20 feed handler for Nasdaq TotalView-ITCH 5.0. It reads the gzip sample files Nasdaq publishes, decodes every message type, rebuilds the order book of every stock and checks it after every message.

The commands below work today. Checks against a whole trading day and speed measurements are still to come. [docs/architecture.md](docs/architecture.md) explains how the parts fit together.

## Build

Needs a C++20 compiler (Xcode's command-line tools on macOS, clang on Linux), CMake 3.28 or newer, Ninja and pkg-config. On Linux, run `export CC=clang CXX=clang++` first, because the default there is usually GCC, which this project isn't built with.

```bash
./scripts/bootstrap_vcpkg.sh
cmake --preset release && cmake --build --preset release
ctest --preset release
```

The `asan` preset builds and tests with AddressSanitizer and UndefinedBehaviorSanitizer.

## Try it

This needs no download. `itchgen` makes up a trading day with a million messages, and `itch replay` rebuilds its books:

```bash
mkdir -p data
./build/release/itchgen --random 1000000 --seed 1 --out ./data/made-up.itch.gz
./build/release/itch replay ./data/made-up.itch.gz --out ./data/made-up --summary
```

The output folder holds the best bid and ask after every change, the trades, the stock names, anything that was wrong with a book, and a summary. The same input always gives the same files.

- `itch replay` can also write only some stocks (`--symbols AAPL,MSFT`) or part of the day (`--from 09:30 --until 10:00`).
- `itch stats <file>` counts the messages by type.
- `itch bench --input <file>` measures how many messages a second this machine handles.

Each command explains its options with `--help`.

## Real data

The scripts and the Python tools need [uv](https://docs.astral.sh/uv/), which installs the right Python version and packages by itself.

The first command downloads the first 64 MB of Nasdaq's file for 30 December 2019; the whole file is 3.5 GB. The second replays it, and says `truncated stream: stopped cleanly` because the file is only the start of a day.

```bash
uv run --project py python scripts/fetch_sample.py --date 2019-12-30 --max-bytes 67108864 --out ./data/sample.part.gz
./build/release/itch replay ./data/sample.part.gz --out ./data/sample --summary
```

The files belong to Nasdaq. This repo links to them and never includes any part of one, and git ignores the `data` folder.

## Parquet

`itchtools` turns the output of a replay into Parquet files, with stock names and exact decimal prices. [py/README.md](py/README.md) describes every column.

```bash
uv run --project py itchtools to-parquet ./data/sample ./data/sample-parquet
```

## Checks

CI runs these on every pull request, besides the build and its tests:

```bash
bash scripts/ci/format.sh    # C++ formatting. Add --fix to correct it
bash scripts/ci/python.sh    # lint, formatting and tests of the Python code
```

`scripts/ci/verify.sh` runs everything in one go on a new clone: the build, all tests with and without sanitizers, a scenario with a known result, and two replays of the first 512 MB of a real day that must give the same files. It leaves the clone, 2.6 GB, in the temporary folder. With `--skip-download` it uses a made-up day.

## Licence

MIT, see [LICENSE](LICENSE).
