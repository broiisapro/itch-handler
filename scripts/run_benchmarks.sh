#!/usr/bin/env bash
#
# Measures the decode, book and e2e speed on a quiet machine, and keeps the table and the
# raw runs in a file. e2e is measured with 1 and 2 threads, each with zlib and zlib-ng.
#
# A busy machine or one on battery gives numbers that mean nothing. It refuses one on battery
# at once, and waits up to 10 minutes for a busy one to go quiet before refusing it too. The whole day is held in memory, about 8 GB, so a run during which the Mac swapped is
# marked as unusable.
#
#   ./scripts/run_benchmarks.sh
#       builds the release program and measures the whole day of 2019-12-30
#   ./scripts/run_benchmarks.sh --trial
#       checks that everything works, on a short piece of the file and on any machine
#
#   --input FILE       the ITCH file (~/.cache/itch-handler/12302019.NASDAQ_ITCH50.gz)
#   --out DIR          where the results go (~/.cache/itch-handler/benchmarks)
#   --repetitions N    runs of each mode, at least 5 except in a trial (5)
#   --max-load L       the highest 1-minute load average to start at (2.5)
#   --itch FILE        use this program instead of building the release one
#
# A first build needs ./scripts/bootstrap_vcpkg.sh, see README.md.

set -euo pipefail
export LC_ALL=C

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
input="$HOME/.cache/itch-handler/12302019.NASDAQ_ITCH50.gz"
out="$HOME/.cache/itch-handler/benchmarks"
repetitions=5
max_load=2.5
itch=""
trial=0
TRIAL_MESSAGES=2000000
# Swapping more than this during a run means memory ran short.
SWAP_LIMIT_MB=100
# The load average stays high for a while after apps are closed, and after the build. This is
# how long to wait for that to pass.
settle_seconds="${ITCH_SETTLE_SECONDS:-600}"

die() {
  printf 'run_benchmarks: %s\n' "$*" >&2
  exit 1
}

usage_error() {
  printf 'run_benchmarks: %s\n' "$*" >&2
  exit 2
}

while (($# > 0)); do
  case "$1" in
    --trial)
      trial=1
      shift
      continue
      ;;
    --input | --out | --repetitions | --max-load | --itch) ;;
    *) usage_error "unknown option: $1" ;;
  esac
  (($# > 1)) || usage_error "$1 needs a value"
  case "$1" in
    --input) input="$2" ;;
    --out) out="$2" ;;
    --repetitions) repetitions="$2" ;;
    --max-load) max_load="$2" ;;
    --itch) itch="$2" ;;
  esac
  shift 2
done

[[ "$repetitions" =~ ^[1-9][0-9]{0,2}$ ]] || usage_error "--repetitions takes a number"
[[ "$max_load" =~ ^[0-9]+(\.[0-9]+)?$ ]] || usage_error "--max-load takes a number"
if ((!trial && repetitions < 5)); then
  usage_error "a measurement needs at least 5 repetitions"
fi
[[ -f "$input" ]] ||
  die "there is no $input. Fetch it with scripts/fetch_sample.py, or give --input"

# The 1-minute load average.
load_now() {
  local text
  if text="$(sysctl -n vm.loadavg 2>/dev/null)"; then
    awk '{print $2}' <<<"$text"
  else
    awk '{print $1}' /proc/loadavg
  fi
}

# Only a clear "quiet" passes, so that a comparison that fails counts as busy.
# (The names avoid "load", which gawk keeps for itself.)
too_busy() {
  local answer
  answer="$(awk -v now="$1" -v limit="$max_load" \
    'BEGIN { print (now + 0 > limit + 0 ? "busy" : "quiet") }')" || return 0
  [[ "$answer" != quiet ]]
}

# Megabytes swapped out since the machine started. 0 where there is no vm_stat.
swapped_mb() {
  command -v vm_stat >/dev/null 2>&1 || {
    echo 0
    return
  }
  vm_stat | awk '
    /page size of/ { for (i = 1; i < NF; i++) if ($i == "of") size = $(i + 1) }
    /^Swapouts:/ { pages = $2 }
    END { printf "%d\n", pages * (size ? size : 16384) / 1048576 }'
}

check_power() {
  command -v pmset >/dev/null 2>&1 || return 0 # not a Mac
  local source settings
  source="$(pmset -g batt)"
  [[ "$source" != *"Battery Power"* ]] || die "the machine is on battery. Plug it in"
  settings="$(pmset -g)"
  if [[ "$settings" =~ lowpowermode[[:space:]]+1 ]]; then
    die "Low Power Mode is on. Turn it off"
  fi
}

check_load() {
  local load
  load="$(load_now)"
  [[ "$load" =~ ^[0-9] ]] || die "can't read the load average"
  if too_busy "$load"; then
    die "the machine is busy: load average $load, the limit is $max_load. Close what is running"
  fi
}

# Waits for the load to pass, then insists on a machine that is ready.
wait_until_quiet() {
  local waited=0 load
  while load="$(load_now)" && too_busy "$load" && ((waited < settle_seconds)); do
    echo "waiting for the machine to be quiet: load average $load, the limit is $max_load"
    sleep 10
    waited=$((waited + 10))
  done
  check_power
  check_load
}

# What waiting can't change is refused first.
if ((!trial)); then
  check_power
  if [[ -z "$itch" ]]; then
    changes="$(git -C "$repo_root" status --porcelain --untracked-files=no 2>/dev/null || true)"
    [[ -z "$changes" ]] || die "there are uncommitted changes, so no commit describes this build"
  fi
  wait_until_quiet
fi

if [[ -z "$itch" ]]; then
  (cd "$repo_root" && cmake --preset release && cmake --build --preset release)
  itch="$repo_root/build/release/itch"
  if ((!trial)); then
    wait_until_quiet
  fi
fi
[[ -x "$itch" ]] || die "there is no program at $itch"

# e2e is measured with one and two threads and with both unzip libraries, side by side.
bench=("$itch" bench --input "$input" --mode "decode,book,e2e" --repetitions "$repetitions"
  --threads "1,2" --inflate "zlib,zlib-ng")
kind=benchmark
if ((trial)); then
  bench+=(--max-messages "$TRIAL_MESSAGES")
  kind=trial
fi
# Keeps a Mac from going to sleep in the middle of a run.
if command -v caffeinate >/dev/null 2>&1; then
  bench=(caffeinate -i "${bench[@]}")
fi

mkdir -p "$out"
result="$out/$kind-$(date +%Y%m%d-%H%M%S).txt"
part="$result.part"
trap 'rm -f "$part"' EXIT

{
  if ((trial)); then
    echo "TRIAL RUN: not a measurement"
  fi
  echo "date: $(date '+%Y-%m-%d %H:%M %z')"
  if ((!trial)) && command -v pmset >/dev/null 2>&1; then
    echo "power: AC, Low Power Mode off"
  fi
  echo "load before: $(load_now) (limit $max_load)"
  echo
} >"$part"

swapped_before="$(swapped_mb)"
"${bench[@]}" | tee -a "$part" || die "the benchmark failed"
swapped=$(($(swapped_mb) - swapped_before))

{
  echo
  echo "load after: $(load_now)"
  echo "swapped out during the run: $swapped MB"
  if ((!trial && swapped > SWAP_LIMIT_MB)); then
    echo "DO NOT USE: the machine ran short of memory during the run"
  fi
} >>"$part"
mv "$part" "$result"
echo
echo "saved: $result"
if ((!trial && swapped > SWAP_LIMIT_MB)); then
  die "the machine ran short of memory, so these numbers are too low. Close more and run again"
fi
