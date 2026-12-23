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

    compare = commands.add_parser(
        "compare",
        help="compare Parquet files with expected results",
        description="Prints identical, or the first ten differences and exits with 1.",
    )
    compare.add_argument("actual", metavar="parquet", type=Path, help="what to-parquet wrote")
    compare.add_argument("expected", type=Path, help="a folder of expected CSV files")
    compare.set_defaults(run=run_compare)

    crosses = commands.add_parser(
        "crosses",
        help="check every opening and closing cross against the quotes",
        description="Writes one line per cross as CSV and prints a count of the verdicts.",
    )
    crosses.add_argument("source", metavar="parquet", type=Path, help="what to-parquet wrote")
    crosses.add_argument("target", metavar="out.csv", type=Path, help="the table to write")
    crosses.set_defaults(run=run_crosses)

    report = commands.add_parser(
        "report",
        help="write one page on what a replay found",
        description="Writes counts, violations, crosses and prices at 10:00 as Markdown.",
    )
    report.add_argument("replay", metavar="replay", type=Path, help="the folder a replay wrote")
    report.add_argument("source", metavar="parquet", type=Path, help="what to-parquet wrote")
    report.add_argument("target", metavar="out.md", type=Path, help="the page to write")
    report.set_defaults(run=run_report)
    return parser


def run_compare(args: argparse.Namespace) -> int:
    from itchtools.compare import compare

    found = compare(args.actual, args.expected)
    print("\n".join(found) if found else "identical")
    return 1 if found else 0


def run_crosses(args: argparse.Namespace) -> int:
    from itchtools import crosses

    print("\n".join(crosses.check(args.source, args.target)))
    return 0


def run_report(args: argparse.Namespace) -> int:
    from itchtools import report

    report.write(args.replay, args.source, args.target)
    return 0


def run_to_parquet(args: argparse.Namespace) -> int:
    # Imported here so that --help and --version don't load PyArrow.
    from itchtools import parquet

    parquet.convert(args.source, args.target)
    return 0


def main(argv: Sequence[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if "run" not in args:
        parser.error("no command given")

    try:
        return args.run(args)
    except (BadInput, OSError) as error:
        print(f"itchtools: {error}", file=sys.stderr)
        return 1
