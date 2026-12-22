#!/usr/bin/env bash
#
# Fetches the pinned vcpkg release and builds the vcpkg program.
#
#   ./scripts/bootstrap_vcpkg.sh
#       puts vcpkg in <repo>/vcpkg
#   ITCH_VCPKG_ROOT=~/.cache/itch-handler/vcpkg ./scripts/bootstrap_vcpkg.sh
#       puts it there and links <repo>/vcpkg to it, so several checkouts share one copy
#
# Running it again only checks that everything is in place. Two runs at once wait for each other.
# VCPKG_ROOT is ignored on purpose: this script checks out a fixed commit, and it must never do
# that to a vcpkg you use for other projects.

set -euo pipefail

VCPKG_REPO="https://github.com/microsoft/vcpkg"
# Release 2026.10.16. The same commit is the "builtin-baseline" in vcpkg.json.
VCPKG_COMMIT="9eec002df1cd109f8f104cd966a763daf9751489"
LOCK_TIMEOUT_SECONDS=900

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
link="$repo_root/vcpkg"
root="${ITCH_VCPKG_ROOT:-$link}"

log() { printf 'bootstrap_vcpkg: %s\n' "$*"; }
die() {
  log "error: $*" >&2
  exit 1
}

if ! grep -q "\"builtin-baseline\": \"$VCPKG_COMMIT\"" "$repo_root/vcpkg.json"; then
  die "the commit in this script and the builtin-baseline in vcpkg.json differ"
fi

missing=()
for tool in git curl zip unzip tar pkg-config; do
  command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
done
if ((${#missing[@]} > 0)); then
  die "install these first: ${missing[*]}"
fi

# Without ITCH_VCPKG_ROOT, an existing link from an earlier run keeps being used.
if [[ -z "${ITCH_VCPKG_ROOT:-}" && -L "$link" ]]; then
  root="$(readlink "$link")"
fi
mkdir -p "$(dirname "$root")"

lock="$root.lock"
waited=0
while ! mkdir "$lock" 2>/dev/null; do
  if ((waited % 20 == 0)); then
    log "waiting for another run to finish ($lock)"
  fi
  if ((waited >= LOCK_TIMEOUT_SECONDS)); then
    die "gave up after ${LOCK_TIMEOUT_SECONDS}s. If no other run is active, remove $lock"
  fi
  sleep 1
  waited=$((waited + 1))
done
trap 'rmdir "$lock" 2>/dev/null || true' EXIT

if [[ -e "$root" && ! -d "$root/.git" ]]; then
  die "$root exists but isn't a git checkout of vcpkg. Move it away and run this again"
fi
if [[ ! -d "$root/.git" ]]; then
  git init --quiet "$root"
  git -C "$root" remote add origin "$VCPKG_REPO"
fi

if [[ "$(git -C "$root" rev-parse --verify --quiet HEAD || true)" != "$VCPKG_COMMIT" ]]; then
  log "fetching vcpkg $VCPKG_COMMIT"
  # One commit is enough: the baseline is this commit, so no older version is ever looked up.
  git -C "$root" fetch --quiet --depth 1 origin "$VCPKG_COMMIT"
  git -C "$root" checkout --quiet --detach "$VCPKG_COMMIT"
  rm -f "$root/vcpkg" # built for the commit that was here before
fi

if [[ ! -x "$root/vcpkg" ]]; then
  log "building the vcpkg program"
  "$root/bootstrap-vcpkg.sh" -disableMetrics
fi

if [[ "$root" != "$link" ]]; then
  if [[ -e "$link" && ! -L "$link" ]]; then
    die "$link exists and isn't a link. Move it away, or unset ITCH_VCPKG_ROOT"
  fi
  ln -sfn "$root" "$link"
fi

log "ready: $root"
