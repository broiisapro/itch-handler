#!/usr/bin/env bash
#
# Checks the formatting of every C++ file. `--fix` rewrites the files instead.

set -euo pipefail

CLANG_FORMAT="clang-format==23.1.8"

cd "$(dirname "${BASH_SOURCE[0]}")/../.."

mode=(--dry-run --Werror)
case "${1:-}" in
  "") ;;
  --fix) mode=(-i) ;;
  *)
    echo "usage: $0 [--fix]" >&2
    exit 2
    ;;
esac

# New files count too, before they are added to git.
files=()
while IFS= read -r -d '' file; do
  [[ -f "$file" ]] && files+=("$file")
done < <(git ls-files -z --cached --others --exclude-standard -- '*.cpp' '*.hpp')

if ((${#files[@]} == 0)); then
  echo "format: no C++ files found" >&2
  exit 1
fi

uvx "$CLANG_FORMAT" "${mode[@]}" "${files[@]}"
echo "format: ${#files[@]} files are fine"
