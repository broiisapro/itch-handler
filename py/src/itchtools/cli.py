"""The `itchtools` command."""

import argparse
from collections.abc import Sequence
from importlib.metadata import version


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="itchtools",
        description="Tools for the files that itch replay writes.",
    )
    parser.add_argument("--version", action="version", version=f"itchtools {version('itchtools')}")
    return parser


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    parser.parse_args(argv)
    parser.error("no command given")
