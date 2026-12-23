"""Checks every opening and closing cross against the quotes around it.

A cross fills the orders that were on the screen and also orders meant only for the
auction, which the feed never shows. The fills of the first sort arrive as `C` messages
that aren't printable, at the cross price, with the time of the `Q` message and before
it. So two books matter: the one before the first of those fills, and the one they
leave behind.
"""

import csv
from collections import Counter
from collections.abc import Iterator
from dataclasses import dataclass
from decimal import Decimal
from pathlib import Path

import numpy as np
import pyarrow as pa
import pyarrow.compute as pc
import pyarrow.parquet as pq

from itchtools.errors import BadInput

# Rows read at a time, to bound the memory used.
BATCH_ROWS = 1_000_000

CROSSES = {"O": "opening", "C": "closing"}
VERDICTS = ("inside", "explained", "unexplained", "no cross")
TRADE_COLUMNS = (
    "ts",
    "seq",
    "locate",
    "stock",
    "kind",
    "shares",
    "price",
    "side",
    "printable",
    "cross_type",
)
COLUMNS = (
    "cross",
    "stock",
    "time",
    "seq",
    "shares",
    "price",
    "bid_before",
    "ask_before",
    "bid_left",
    "ask_left",
    "verdict",
    "reason",
)


@dataclass(frozen=True)
class Quote:
    bid: Decimal | None  # None for a side with no orders
    ask: Decimal | None

    def holds(self, price: Decimal) -> bool:
        return (self.bid is None or price >= self.bid) and (self.ask is None or price <= self.ask)


@dataclass
class Cross:
    row: dict  # the Q message
    fills: list[dict]  # the orders on the screen that it filled
    before: Quote | None = None  # ahead of the first fill
    left: Quote | None = None  # at the Q message


def read_batches(path: Path, columns: tuple[str, ...]) -> Iterator[pa.RecordBatch]:
    try:
        # Read ahead is off: with it, the columns of the whole file are loaded at once.
        with pq.ParquetFile(path, pre_buffer=False, buffer_size=1 << 20) as file:
            yield from file.iter_batches(batch_size=BATCH_ROWS, columns=list(columns))
    except (OSError, pa.ArrowException) as error:
        raise BadInput(f"{path}: {error}") from error


def find_crosses(trades: Path) -> list[Cross]:
    """The opening and closing crosses in the order of the stream, each with its fills."""
    fills: dict[tuple[int, int], list[dict]] = {}  # by stock and time
    crosses: list[Cross] = []
    for batch in read_batches(trades, TRADE_COLUMNS):
        is_cross = pc.equal(batch["kind"], "Q")
        is_fill = pc.and_(pc.equal(batch["kind"], "C"), pc.invert(batch["printable"]))
        for row in batch.filter(pc.or_(is_cross, is_fill)).to_pylist():
            key = (row["locate"], row["ts"])
            if row["kind"] == "C":
                fills.setdefault(key, []).append(row)
            elif row["cross_type"] in CROSSES:
                mine = [f for f in fills.get(key, []) if f["price"] == row["price"]]
                crosses.append(Cross(row, mine))
    return crosses


def add_quotes(crosses: list[Cross], quotes: Path) -> None:
    """Gives each cross the last quote of its stock before two points of the stream."""
    wanted = []  # (cross, which quote, the message it must come before)
    for cross in crosses:
        if cross.row["shares"]:
            first = cross.fills[0] if cross.fills else cross.row
            wanted.append((cross, "before", first["seq"]))
            wanted.append((cross, "left", cross.row["seq"]))
    if not wanted:
        return

    # One number that sorts by stock first and by message second.
    stocks = np.array([cross.row["locate"] for cross, _, _ in wanted], dtype=np.int64) << 40
    targets = stocks + np.array([seq for _, _, seq in wanted], dtype=np.int64)
    columns = ("seq", "locate", "bid_price", "ask_price")
    # The quotes are in stream order, so a later batch always has the later quote.
    for batch in read_batches(quotes, columns):
        keys = (batch["locate"].to_numpy().astype(np.int64) << 40) + batch["seq"].to_numpy().astype(
            np.int64
        )
        order = np.argsort(keys)
        keys = keys[order]
        last = np.searchsorted(keys, targets) - 1
        found = np.flatnonzero((last >= 0) & (keys[np.maximum(last, 0)] >= stocks))
        rows = batch.take(order[last[found]]).to_pylist()
        for index, row in zip(found.tolist(), rows, strict=True):
            cross, which, _ = wanted[index]
            setattr(cross, which, Quote(row["bid_price"], row["ask_price"]))


def judge(cross: Cross) -> tuple[str, str]:
    """The verdict on one cross and the reason for it."""
    price = cross.row["price"]
    if not cross.row["shares"]:
        return "no cross", ""
    if cross.before is None:
        return "unexplained", "no quotes before the cross"
    if cross.before.holds(price):
        return "inside", ""
    below = cross.before.bid is not None and price < cross.before.bid
    # Below the bid, only bids can have been priced better. Above the ask, only asks.
    better = "B" if below else "S"
    filled = any(fill["side"] == better for fill in cross.fills)
    if filled and cross.left is not None and cross.left.holds(price):
        return "explained", "filled orders priced better than the cross"
    return "unexplained", "price below the bid" if below else "price above the ask"


def clock(ns: int) -> str:
    seconds, ns = divmod(ns, 1_000_000_000)
    return f"{seconds // 3600:02}:{seconds // 60 % 60:02}:{seconds % 60:02}.{ns:09}"


def text(value: object) -> str:
    return "" if value is None else str(value)


def table_row(cross: Cross) -> dict[str, str]:
    verdict, reason = judge(cross)
    before = cross.before or Quote(None, None)
    left = cross.left or Quote(None, None)
    values = (
        CROSSES[cross.row["cross_type"]],
        cross.row["stock"],
        clock(cross.row["ts"]),
        cross.row["seq"],
        cross.row["shares"],
        cross.row["price"],
        before.bid,
        before.ask,
        left.bid,
        left.ask,
        verdict,
        reason,
    )
    return dict(zip(COLUMNS, map(text, values), strict=True))


def check(folder: Path, target: Path) -> list[str]:
    """Writes one line per cross to `target` and returns a short account of them."""
    found = find_crosses(folder / "trades.parquet")
    add_quotes(found, folder / "quotes.parquet")
    rows = [table_row(cross) for cross in found]

    with target.open("w", newline="") as file:
        writer = csv.DictWriter(file, COLUMNS, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)

    counts = Counter((row["cross"], row["verdict"]) for row in rows)
    lines = []
    for name in CROSSES.values():
        total = sum(counts[name, verdict] for verdict in VERDICTS)
        parts = ", ".join(f"{counts[name, verdict]} {verdict}" for verdict in VERDICTS)
        lines.append(f"{name}: {total} crosses: {parts}")
    lines += [
        f"unexplained: {row['cross']} {row['stock']} seq {row['seq']} at {row['price']}, "
        f"{row['reason']}"
        for row in rows
        if row["verdict"] == "unexplained"
    ]
    return lines
