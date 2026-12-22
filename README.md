# itch-handler

A C++20 feed handler for Nasdaq TotalView-ITCH 5.0. It will read the gzip sample files Nasdaq publishes, decode every message type and rebuild the order book of every stock.

This is early work: the build and its checks are in place, the feed handler is not.

## Build

Needs a C++20 compiler (Xcode's command-line tools on macOS, clang on Linux), CMake 3.28 or newer, Ninja and pkg-config.

```bash
./scripts/bootstrap_vcpkg.sh
cmake --preset release && cmake --build --preset release
ctest --preset release
```

The `asan` preset builds and tests with AddressSanitizer and UndefinedBehaviorSanitizer.

## Licence

MIT, see [LICENSE](LICENSE).
