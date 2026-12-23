#!/usr/bin/env bash
# Runs everything the project promises, on a new clone of the current commit: build, tests, a
# scenario with a known result, and a replay of the start of a real trading day.
#
#   scripts/ci/verify.sh                   downloads 512 MB of one of Nasdaq's files
#   scripts/ci/verify.sh --skip-download   uses a made-up day in place of it
#
# Stops at the first thing that fails and says what it was. Needs git, CMake, Ninja, a C++ compiler
# and uv. Changes that aren't committed are not part of the clone.
# The clone stays in the temporary folder: 2.9 GB with the download, 0.8 GB without. Delete it when
# you are done with it.
set -euo pipefail

readonly date=2019-12-30
readonly bytes=536870912
download=true
case "${1-}" in
  "") ;;
  --skip-download) download=false ;;
  *)
    echo "usage: $0 [--skip-download]" >&2
    exit 2
    ;;
esac

root=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
work=$(mktemp -d "${TMPDIR:-/tmp}/itch-verify.XXXXXX")
fetching=

finish() {
  if [[ -n $fetching ]]; then
    kill "$fetching" 2>/dev/null || true
  fi
  echo "verify: the clone and its logs are still in $work"
}
trap finish EXIT

# fail <what> <log>
fail() {
  tail -n 30 "$2" >&2
  echo "verify: FAILED: $1" >&2
  exit 1
}

# check <what> <text the output must have, or ""> <command...>
check() {
  local what=$1 expected=$2 log=$work/step.log start=$SECONDS
  shift 2
  "$@" >"$log" 2>&1 || fail "$what (exit $?)" "$log"
  if [[ -n $expected ]] && ! grep -qF -- "$expected" "$log"; then
    fail "$what: the output doesn't say \"$expected\"" "$log"
  fi
  echo "ok    $what ($((SECONDS - start)) s)"
}

in_py() { (cd py && "$@"); }

echo "verify: $(git -C "$root" log -1 --format='%h %s')"
git clone --quiet "$root" "$work/repo"
cd "$work/repo"

if $download; then
  uv run --project py python scripts/fetch_sample.py --date "$date" --max-bytes "$bytes" \
    --out data/sample.part.gz >"$work/fetch.log" 2>&1 &
  fetching=$!
fi

check "get vcpkg" "" ./scripts/bootstrap_vcpkg.sh
check "configure, release" "" cmake --preset release
check "build, release" "" cmake --build --preset release
check "tests, release" "100% tests passed" ctest --preset release
check "configure, sanitizers" "" cmake --preset asan
check "build, sanitizers" "" cmake --build --preset asan
check "tests, sanitizers" "100% tests passed" ctest --preset asan
check "configure, thread sanitizer" "" cmake --preset tsan
check "build, thread sanitizer" "" cmake --build --preset tsan
check "tests, thread sanitizer" "100% tests passed" ctest --preset tsan
check "install the Python packages" "" in_py uv sync --frozen
check "tests, Python" "passed" in_py uv run pytest -q

itch=./build/release/itch
itchgen=./build/release/itchgen
scenario=replace_and_execute
check "make a scenario" "" "$itchgen" --scenario "tests/golden/$scenario.yaml" --out "$work/s.itch.gz"
check "replay it" "" "$itch" replay "$work/s.itch.gz" --out "$work/s_out"
check "convert it to Parquet" "" in_py uv run itchtools to-parquet "$work/s_out" "$work/s_pq"
check "compare it with the expected result" "identical" \
  in_py uv run itchtools compare "$work/s_pq" "../tests/golden/$scenario.expected"

if $download; then
  start=$SECONDS
  status=0
  wait "$fetching" || status=$?
  fetching=
  ((status == 0)) || fail "download $date (exit $status)" "$work/fetch.log"
  echo "ok    download $date (waited $((SECONDS - start)) s more)"
else
  mkdir -p data
  check "make up a day" "" "$itchgen" --random 1000000 --seed 1 --cut 1000 --out data/sample.part.gz
fi

sample=data/sample.part.gz
check "replay the day" "truncated stream: stopped cleanly" \
  "$itch" replay "$sample" --out data/out --summary
cp "$work/step.log" "$work/replay.log"
check "messages counted by type" "messages by type:" cat "$work/replay.log"
check "nothing unexplained in the books" \
  "unexplained invariant violations (continuous session): 0" cat "$work/replay.log"
check "measure the speed" "median M msg/s" \
  "$itch" bench --input "$sample" --mode decode,book,e2e --repetitions 5
check "replay it again" "" "$itch" replay "$sample" --out data/out2 --summary
check "both replays are the same" "" diff -r data/out data/out2

echo "verify: everything passed in $SECONDS s"
