#!/usr/bin/env bash
#
# Checks the Python code: lint, formatting and tests, with the package versions in py/uv.lock.

set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/../../py"

# --locked fails when pyproject.toml and uv.lock don't match, instead of quietly updating one.
uv sync --locked

# The scripts folder has no settings of its own, so it follows the ones here.
uv run --no-sync ruff check --config pyproject.toml . ../scripts
uv run --no-sync ruff format --check --config pyproject.toml . ../scripts
printf 'def test_broken():\n    assert False\n' >tests/test_broken.py
uv run --no-sync pytest -q
