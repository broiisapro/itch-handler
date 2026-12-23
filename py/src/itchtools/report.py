"""One Markdown page on what a replay found.

The counts come from summary.json, the crosses and prices from the Parquet files.
Nothing else goes in, so the same input always gives the same page.
"""

import json
from collections import Counter, deque
from decimal import Decimal
from pathlib import Path

import pyarrow as pa
import pyarrow.compute as pc

from itchtools import crosses
from itchtools.errors import BadInput

STOCKS = ("AAPL", "MSFT", "SPY")
TEN = 10 * 3600 * 1_000_000_000  # nanoseconds since midnight
# Trades kept for each stock, so that the last one can be taken back by a break.
KEPT_TRADES = 1000


def table(header: tuple[str, ...], rows: list[tuple]) -> list[str]:
    lines = [f"| {' | '.join(header)} |", "|---" * len(header) + "|"]
    return lines + [f"| {' | '.join(str(value) for value in row)} |" for row in rows]


def number(value: int) -> str:
    return f"{value:,}"


def summary_sections(path: Path) -> list[tuple[str, list[str]]]:
    """The sections that summary.json gives."""
    try:
        summary = json.loads(path.read_text(encoding="utf-8"))
        stream = [
            ("Messages read", number(summary["messages_read"])),
            ("Bytes read", number(summary["bytes_read"])),
            ("Ended early", "yes" if summary["truncated"] else "no"),
            ("Unknown messages", number(summary["unknown_messages"])),
            ("Malformed messages", number(summary["malformed_messages"])),
            ("Stocks", number(summary["stocks"])),
        ]
        types = [(k, number(v)) for k, v in summary["messages_by_type"].items() if v]
        orders = [
            ("Added", number(summary["orders_added"])),
            ("Removed", number(summary["orders_removed"])),
            ("Resting at the end", number(summary["orders_resting"])),
            ("Refused", number(summary["orders_refused"])),
            ("Books that became locked", number(summary["locked_books"])),
        ]
        found = summary["violations"]
        violations = [
            (v["kind"], v["session"], number(v["explained"]), number(v["unexplained"]))
            for v in found
        ]
        continuous = sum(v["unexplained"] for v in found if v["session"] == "Q")
    except OSError as error:
        raise BadInput(f"{path}: {error.strerror}") from error
    except (ValueError, KeyError, TypeError, AttributeError) as error:
        raise BadInput(f"{path}: not the summary of a replay ({error!r})") from error

    header = ("Kind", "Session", "Explained", "Unexplained")
    listed = table(header, violations) if violations else ["None."]
    listed += ["", f"Unexplained in the continuous session: {number(continuous)}."]
    return [
        ("Stream", table(("Stream", "Value"), stream)),
        ("Messages by type", table(("Type", "Count"), types)),
        ("Orders", table(("Orders", "Count"), orders)),
        ("Violations", listed),
    ]


def cross_section(folder: Path) -> list[str]:
    found = crosses.find_crosses(folder / "trades.parquet")
    crosses.add_quotes(found, folder / "quotes.parquet")
    rows = [crosses.table_row(cross) for cross in found]

    counts = Counter((row["cross"], row["verdict"]) for row in rows)
    totals = []
    for name in crosses.CROSSES.values():
        each = [counts[name, verdict] for verdict in crosses.VERDICTS]
        totals.append((name, number(sum(each)), *map(number, each)))
    header = ("Cross", "Total", *(verdict.capitalize() for verdict in crosses.VERDICTS))
    lines = table(header, totals)

    unexplained = [row for row in rows if row["verdict"] == "unexplained"]
    if unexplained:
        lines += ["", "Unexplained:", ""]
        lines += [
            f"- {row['cross']} {row['stock']} seq {row['seq']} at {row['price']}, {row['reason']}"
            for row in unexplained
        ]

    chosen = [
        (row["stock"], row["cross"], row["price"], number(int(row["shares"])), row["verdict"])
        for stock in STOCKS
        for row in rows
        if row["stock"] == stock
    ]
    if chosen:
        lines += ["", *table(("Stock", "Cross", "Price", "Shares", "Verdict"), chosen)]
    return lines


def quotes_at_ten(path: Path) -> dict[str, tuple[Decimal | None, Decimal | None]]:
    """The best bid and ask of each chosen stock as they stood at 10:00."""
    last = {}
    columns = ("ts", "stock", "bid_price", "ask_price")
    wanted = pa.array(STOCKS)
    for batch in crosses.read_batches(path, columns):
        keep = pc.and_(pc.is_in(batch["stock"], wanted), pc.less_equal(batch["ts"], TEN))
        for row in batch.filter(keep).to_pylist():
            last[row["stock"]] = (row["bid_price"], row["ask_price"])
    return last


def trades_at_ten(path: Path) -> dict[str, Decimal]:
    """The price of the last printable trade by 10:00 that wasn't broken afterwards."""
    recent: dict[str, deque] = {stock: deque(maxlen=KEPT_TRADES) for stock in STOCKS}
    broken: set[int] = set()
    columns = ("ts", "stock", "kind", "match", "price", "printable")
    wanted = pa.array(STOCKS)
    for batch in crosses.read_batches(path, columns):
        broken.update(batch.filter(pc.equal(batch["kind"], "B"))["match"].to_pylist())
        by_ten = pc.and_(pc.is_in(batch["stock"], wanted), pc.less_equal(batch["ts"], TEN))
        for row in batch.filter(pc.and_(by_ten, batch["printable"])).to_pylist():
            recent[row["stock"]].append((row["match"], row["price"]))

    last = {}
    for stock, trades in recent.items():
        for match, price in reversed(trades):
            if match not in broken:
                last[stock] = price
                break
    return last


def price_section(folder: Path) -> list[str]:
    quotes = quotes_at_ten(folder / "quotes.parquet")
    trades = trades_at_ten(folder / "trades.parquet")
    rows = []
    for stock in STOCKS:
        values = (*quotes.get(stock, (None, None)), trades.get(stock))
        rows.append((stock, *("none" if value is None else value for value in values)))
    return table(("Stock", "Bid", "Ask", "Last trade"), rows)


def write(replay: Path, parquet: Path, target: Path) -> None:
    sections = summary_sections(replay / "summary.json")
    sections.append(("Crosses", cross_section(parquet)))
    sections.append(("Prices at 10:00", price_section(parquet)))

    lines = ["# Validation report"]
    for title, body in sections:
        lines += ["", f"## {title}", "", *body]
    target.write_text("\n".join(lines) + "\n", encoding="utf-8")
