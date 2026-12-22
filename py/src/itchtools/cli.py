"""The `itchtools` command."""

import argparse
import sys
from collections.abc import Sequence
from importlib.metadata import version
from pathlib import Path

from itchtools.errors import BadInput


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="itchtools",
        description="Tools for the files that itch replay writes.",
    )
    parser.add_argument("--version", action="version", version=f"itchtools {version('itchtools')}")
    commands = parser.add_subparsers(metavar="command")

    to_parquet = commands.add_parser(
        "to-parquet",
        help="turn the output folder of a replay into Parquet files",
        description="Writes quotes, trades, stocks and violations as Parquet files.",
    )
    to_parquet.add_argument("source", metavar="in", type=Path, help="the folder a replay wrote")
    to_parquet.add_argument("target", metavar="out", type=Path, help="the folder for the files")
    to_parquet.set_defaults(run=run_to_parquet)
    return parser


def run_to_parquet(args: argparse.Namespace) -> None:
    # Imported here so that --help and --version don't load PyArrow.
    from itchtools import parquet

    parquet.convert(args.source, args.target)


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if "run" not in args:
        parser.error("no command given")

    try:
        args.run(args)
    except (BadInput, OSError) as error:
        print(f"itchtools: {error}", file=sys.stderr)
        return 1
    return 0
