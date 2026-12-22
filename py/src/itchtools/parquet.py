"""Turns the output folder of `itch replay` into Parquet files.

The layout of the .bin files is the one in include/itch/records.hpp.
"""

import struct
from collections.abc import Callable, Iterator
from dataclasses import dataclass
from pathlib import Path

import numpy as np
import pyarrow as pa
import pyarrow.parquet as pq

from itchtools.errors import BadInput

# Records converted at a time. It bounds the memory used, whatever the size of the input.
BLOCK_RECORDS = 1_000_000

HEADER = struct.Struct("<4sIII")  # magic, version, kind, record size
MAGIC = b"ITBR"
VERSION = 1

PRICE = pa.decimal128(10, 4)  # holds every 32-bit price with its four decimals

VIOLATION_KINDS = (
    None,
    "unknown_order",
    "too_many_shares",
    "wrong_stock",
    "crossed_book",
    "duplicate_order",
)
# One entry for every byte, to turn a one-character code into text. 0 means there is none.
CHARACTERS = pa.array([None, *(chr(code) for code in range(1, 256))])


def layout(*fields: tuple[str, str], size: int) -> np.dtype:
    dtype = np.dtype(list(fields))
    assert dtype.itemsize == size, f"{dtype.itemsize} != {size}"
    return dtype


TOB = layout(
    ("ts", "<u8"),
    ("seq", "<u8"),
    ("bid_size", "<u8"),
    ("ask_size", "<u8"),
    ("bid_px", "<u4"),
    ("ask_px", "<u4"),
    ("locate", "<u2"),
    ("flags", "<u2"),
    ("zero", "<u4"),
    size=48,
)
TRADE = layout(
    ("ts", "<u8"),
    ("seq", "<u8"),
    ("match", "<u8"),
    ("shares", "<u8"),
    ("price", "<u4"),
    ("locate", "<u2"),
    ("kind", "u1"),
    ("side", "u1"),
    ("printable", "u1"),
    ("cross_type", "u1"),
    ("zero", "V6"),
    size=48,
)
SYMBOL = layout(("locate", "<u2"), ("zero", "V6"), ("stock", "S8"), size=16)
VIOLATION = layout(
    ("ts", "<u8"),
    ("seq", "<u8"),
    ("order_ref", "<u8"),
    ("locate", "<u2"),
    ("kind", "u1"),
    ("session", "u1"),
    ("trading_state", "u1"),
    ("explained", "u1"),
    ("zero", "V2"),
    size=32,
)


def check_file(path: Path, kind: int, record: np.dtype) -> None:
    """Refuses a file that isn't a whole output file of this kind."""
    try:
        with path.open("rb") as file:
            header = file.read(HEADER.size)
        size = path.stat().st_size
    except OSError as error:
        raise BadInput(f"{path}: {error.strerror}") from error
    if len(header) < HEADER.size:
        raise BadInput(f"{path}: too short to be an output file")
    magic, version, found_kind, record_size = HEADER.unpack(header)
    if magic != MAGIC:
        raise BadInput(f"{path}: not an output file of itch replay")
    if version != VERSION:
        raise BadInput(f"{path}: version {version}, this reads version {VERSION}")
    if found_kind != kind:
        raise BadInput(f"{path}: holds records of kind {found_kind}, expected kind {kind}")
    if record_size != record.itemsize:
        raise BadInput(f"{path}: records of {record_size} bytes, expected {record.itemsize}")
    if (size - HEADER.size) % record.itemsize:
        raise BadInput(f"{path}: ends with half a record")


def read_blocks(path: Path, record: np.dtype) -> Iterator[np.ndarray]:
    with path.open("rb") as file:
        file.seek(HEADER.size)
        while data := file.read(BLOCK_RECORDS * record.itemsize):
            yield np.frombuffer(data, dtype=record)


def numbers(block: np.ndarray, name: str) -> pa.Array:
    return pa.array(np.ascontiguousarray(block[name]))


def booleans(block: np.ndarray, name: str) -> pa.Array:
    return pa.array(block[name] != 0)


def characters(block: np.ndarray, name: str) -> pa.Array:
    return CHARACTERS.take(numbers(block, name))


def prices(raw: np.ndarray, present: np.ndarray) -> pa.Array:
    """Whole numbers of 1/10,000 as decimals, without ever becoming floating point."""
    # A decimal128 is the whole number of units in 128 bits, low half first.
    words = np.zeros((len(raw), 2), dtype="<i8")
    words[:, 0] = raw
    validity = pa.array(present).buffers()[1]
    return pa.Array.from_buffers(PRICE, len(raw), [validity, pa.py_buffer(words)])


def read_names(path: Path) -> pa.Array:
    """The stock name for every locate code, null where the stream never gave one."""
    names: list[str | None] = [None] * 65536
    for block in read_blocks(path, SYMBOL):
        for locate, stock in zip(block["locate"].tolist(), block["stock"].tolist(), strict=True):
            name = stock.decode("latin-1").rstrip(" ")
            if names[locate] not in (None, name):
                raise BadInput(f"{path}: locate {locate} is both {names[locate]} and {name}")
            names[locate] = name
    return pa.array(names, pa.string())


def quotes(block: np.ndarray, names: pa.Array) -> dict[str, pa.Array]:
    locate = numbers(block, "locate")
    return {
        "ts": numbers(block, "ts"),
        "seq": numbers(block, "seq"),
        "locate": locate,
        "stock": names.take(locate),
        "bid_price": prices(block["bid_px"], block["bid_size"] != 0),
        "bid_size": numbers(block, "bid_size"),
        "ask_price": prices(block["ask_px"], block["ask_size"] != 0),
        "ask_size": numbers(block, "ask_size"),
    }


def trades(block: np.ndarray, names: pa.Array) -> dict[str, pa.Array]:
    locate = numbers(block, "locate")
    return {
        "ts": numbers(block, "ts"),
        "seq": numbers(block, "seq"),
        "locate": locate,
        "stock": names.take(locate),
        "kind": characters(block, "kind"),
        "match": numbers(block, "match"),
        "shares": numbers(block, "shares"),
        "price": prices(block["price"], block["kind"] != ord("B")),
        "side": characters(block, "side"),
        "printable": booleans(block, "printable"),
        "cross_type": characters(block, "cross_type"),
    }


def stocks(block: np.ndarray, names: pa.Array) -> dict[str, pa.Array]:
    locate = numbers(block, "locate")
    return {"locate": locate, "stock": names.take(locate)}


def violations(block: np.ndarray, names: pa.Array) -> dict[str, pa.Array]:
    kind = block["kind"]
    unknown = kind[(kind == 0) | (kind >= len(VIOLATION_KINDS))]
    if len(unknown):
        raise BadInput(f"violations.bin: there is no violation kind {unknown[0]}")
    locate = numbers(block, "locate")
    return {
        "ts": numbers(block, "ts"),
        "seq": numbers(block, "seq"),
        "locate": locate,
        "stock": names.take(locate),
        "order_ref": numbers(block, "order_ref"),
        "kind": pa.array(VIOLATION_KINDS, pa.string()).take(numbers(block, "kind")),
        "session": characters(block, "session"),
        "trading_state": characters(block, "trading_state"),
        "explained": booleans(block, "explained"),
    }


@dataclass(frozen=True)
class Table:
    source: str
    kind: int
    record: np.dtype
    target: str
    columns: Callable[[np.ndarray, pa.Array], dict[str, pa.Array]]


TABLES = (
    Table("tob.bin", 1, TOB, "quotes.parquet", quotes),
    Table("trades.bin", 2, TRADE, "trades.parquet", trades),
    Table("symbols.bin", 3, SYMBOL, "stocks.parquet", stocks),
    Table("violations.bin", 4, VIOLATION, "violations.parquet", violations),
)


def write_table(table: Table, source: Path, target: Path, names: pa.Array) -> None:
    # The columns of an empty block give the schema, also when the file has no records.
    schema = pa.table(table.columns(np.empty(0, table.record), names)).schema
    with pq.ParquetWriter(target, schema, compression="zstd") as writer:
        for block in read_blocks(source, table.record):
            writer.write_table(pa.table(table.columns(block, names), schema=schema))


def convert(source: Path, target: Path) -> None:
    """Writes the four Parquet files. Either all of them appear or none does."""
    # A replay writes the summary last, so without one the other files may be cut short.
    if not (source / "summary.json").is_file():
        raise BadInput(f"{source}: no summary.json, so the replay did not finish")
    for table in TABLES:
        check_file(source / table.source, table.kind, table.record)
    names = read_names(source / "symbols.bin")

    target.mkdir(parents=True, exist_ok=True)
    parts = [target / (table.target + ".part") for table in TABLES]
    try:
        for table, part in zip(TABLES, parts, strict=True):
            write_table(table, source / table.source, part, names)
        for table, part in zip(TABLES, parts, strict=True):
            part.replace(target / table.target)
    finally:
        for part in parts:
            part.unlink(missing_ok=True)
