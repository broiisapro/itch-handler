#!/usr/bin/env bash
#
# Builds the fuzz targets with AddressSanitizer and runs each for some seconds, both at once.
#
#   CC=clang CXX=clang++ ./fuzz/run.sh 60
#
# Needs Linux and clang. An input that fails is kept in build/fuzz/failures, and running the target
# with that file as its argument repeats the failure.

set -euo pipefail

seconds="${1:-60}"
if [[ $# -gt 1 || ! "$seconds" =~ ^[1-9][0-9]*$ ]]; then
  echo "usage: $0 [seconds]" >&2
  exit 2
fi

cd "$(dirname "${BASH_SOURCE[0]}")/.."
cmake --preset asan
cmake --build --preset asan --target fuzz_seeds fuzz_decoder fuzz_reader

work=build/fuzz
mkdir -p "$work/failures" "$work/found/decoder" "$work/found/reader"
./build/asan/fuzz_seeds "$work/seeds"

# New inputs go to the first folder, so a later run goes on where this one stopped.
fuzz() {
  "./build/asan/fuzz_$1" -max_total_time="$seconds" -max_len=4096 -timeout=10 \
    -rss_limit_mb=2048 -print_final_stats=1 -artifact_prefix="$work/failures/$1-" \
    "$work/found/$1" "$work/seeds/$1" >"$work/$1.log" 2>&1
}
fuzz decoder &
decoder=$!
fuzz reader &
reader=$!

failed=0
wait "$decoder" || failed=1
wait "$reader" || failed=1
for target in decoder reader; do
  echo "== $target"
  tail -n 12 "$work/$target.log"
done
if ((failed)); then
  echo "fuzz: a target failed, see $work/failures and the logs in $work" >&2
  exit 1
fi
echo "fuzz: nothing found"
