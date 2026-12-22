"""Compares Parquet files with expected results written as CSV.

An expected folder holds tob.csv, trades.csv and violations.csv. Their columns are those of the
Parquet files, except that prices are whole numbers with four implied decimals, and an empty value
means there is none.
"""

import csv
from collections.abc import Iterator
from decimal import Decimal
from itertools import islice, zip_longest
from pathlib import Path

import pyarrow as pa
import pyarrow.parquet as pq

from itchtools.errors import BadInput

FILES = (
    ("tob.csv", "quotes.parquet"),
    ("trades.csv", "trades.parquet"),
    ("violations.csv", "violations.parquet"),
)


def text(value: object) -> str:
    """One value as the CSV files write it."""
    if value is None:
        return ""
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, Decimal):
        return str(int(value.scaleb(4)))  # exact: a price has four decimals
    return str(value)


def actual_rows(file: pq.ParquetFile) -> Iterator[list[str]]:
    for batch in file.iter_batches():
        columns = [column.to_pylist() for column in batch.columns]
        for row in zip(*columns, strict=True):
            yield [text(value) for value in row]


def file_differences(csv_path: Path, parquet_path: Path) -> Iterator[str]:
    try:
        parquet = pq.ParquetFile(parquet_path)
    except pa.ArrowException as error:
        raise BadInput(f"{parquet_path}: {error}") from error
    with parquet, csv_path.open(newline="", encoding="utf-8") as file:
        columns = parquet.schema_arrow.names
        rows = csv.reader(file)
        header = next(rows, [])
        if header != columns:
            raise BadInput(
                f"{csv_path}: the columns are {','.join(header)}, expected {','.join(columns)}"
            )
        # Line 1 is the header.
        for line, (wanted, got) in enumerate(zip_longest(rows, actual_rows(parquet)), start=2):
            where = f"{csv_path.name} line {line}"
            if wanted is None:
                yield f"{where}: not expected: {','.join(got)}"
            elif got is None:
                yield f"{where}: missing: {','.join(wanted)}"
            elif len(wanted) != len(columns):
                raise BadInput(f"{csv_path}: line {line} has {len(wanted)} values")
            else:
                for column, want, have in zip(columns, wanted, got, strict=True):
                    if want != have:
                        yield f"{where}, {column}: expected {want!r}, got {have!r}"


def differences(actual: Path, expected: Path) -> Iterator[str]:
    for csv_name, parquet_name in FILES:
        yield from file_differences(expected / csv_name, actual / parquet_name)


def compare(actual: Path, expected: Path, most: int = 10) -> list[str]:
    """The first `most` differences. Empty when everything is the same."""
    return list(islice(differences(actual, expected), most))
