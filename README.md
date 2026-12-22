# itch-handler

A C++20 feed handler for Nasdaq TotalView-ITCH 5.0. It will read the gzip sample files Nasdaq publishes, decode every message type and rebuild the order book of every stock.

This is early work: the build, its checks, the message layouts and the sample download are in place, the feed handler is not. [docs/architecture.md](docs/architecture.md) describes the design.

## Build

Needs a C++20 compiler (Xcode's command-line tools on macOS, clang on Linux), CMake 3.28 or newer, Ninja and pkg-config.

```bash
./scripts/bootstrap_vcpkg.sh
cmake --preset release && cmake --build --preset release
ctest --preset release
```

The `asan` preset builds and tests with AddressSanitizer and UndefinedBehaviorSanitizer.

## Python tools and sample data

The Python part in [py/](py/README.md) and the scripts below need [uv](https://docs.astral.sh/uv/), which installs the right Python version and packages by itself.

This downloads the first 64 MB of Nasdaq's file for 30 December 2019. The whole file is 3.5 GB.

```bash
uv run --project py python scripts/fetch_sample.py --date 2019-12-30 --max-bytes 67108864 --out ./data/sample.part.gz
```

The files belong to Nasdaq. This repo links to them and never includes any part of one, and git ignores the `data` folder.

## Checks

CI runs these on every pull request, besides the build and its tests:

```bash
bash scripts/ci/format.sh    # C++ formatting. Add --fix to correct it
bash scripts/ci/python.sh    # lint, formatting and tests of the Python code
```

## Licence

MIT, see [LICENSE](LICENSE).
