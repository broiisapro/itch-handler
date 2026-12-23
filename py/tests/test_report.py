"""A day made by hand: a summary, quotes, trades and two crosses."""

import json
from pathlib import Path

import pytest
from test_to_parquet import write_folder

from itchtools.cli import main

TEN = 36_000_000_000_000  # 10:00:00 in nanoseconds since midnight
OPEN = 34_200_000_000_000
CLOSE = 57_600_000_000_000
AAPL, MSFT, SPY = 1, 2, 3
NAMES = [(AAPL, b"AAPL    "), (MSFT, b"MSFT    "), (SPY, b"SPY     ")]

SUMMARY = {
    "truncated": False,
    "bytes_read": 1234567,
    "messages_read": 1500,
    "messages_by_type": {"S": 6, "A": 1000, "D": 494, "B": 0},
    "unknown_messages": 0,
    "malformed_messages": 0,
    "stocks": 3,
    "orders_added": 1000,
    "orders_removed": 990,
    "orders_resting": 10,
    "orders_refused": 0,
    "locked_books": 4,
    "violations": [
        {"kind": "crossed_book", "session": "Q", "explained": 7, "unexplained": 2},
        {"kind": "unknown_order", "session": "S", "explained": 0, "unexplained": 1},
    ],
}


def quote(seq: int, ts: int, locate: int, bid: int | None, ask: int | None) -> tuple:
    sizes = (0 if bid is None else 100, 0 if ask is None else 100)
    return (ts, seq, *sizes, bid or 0, ask or 0, locate, 0, 0)


def trade(seq: int, ts: int, locate: int, price: int, kind: str = "E", **more) -> tuple:
    values = {"match": seq, "shares": 100, "side": "B", "printable": 1, "cross_type": ""} | more
    return (
        ts,
        seq,
        values["match"],
        values["shares"],
        price,
        locate,
        ord(kind),
        ord(values["side"] or "\0"),
        values["printable"],
        ord(values["cross_type"] or "\0"),
    )


QUOTES = [
    quote(1, OPEN - 10, AAPL, 2_900_000, 2_900_200),
    quote(2, OPEN - 9, MSFT, 1_500_000, 1_500_200),
    quote(20, TEN, AAPL, 2_910_000, 2_910_100),  # at 10:00 exactly: counts
    quote(30, TEN + 1, AAPL, 9_000_000, 9_000_100),  # later: doesn't
    quote(31, TEN + 2, SPY, 3_000_000, 3_000_100),  # SPY has no quote by 10:00
]
TRADES = [
    trade(3, OPEN, AAPL, 2_900_100, "Q", side="", cross_type="O"),
    trade(10, TEN - 5, AAPL, 2_905_000),
    trade(11, TEN - 4, AAPL, 1_000_000, "C", printable=0),  # not printable
    trade(12, TEN - 3, AAPL, 1_100_000, "P", match=77),  # broken later
    trade(40, TEN + 5, AAPL, 1_200_000),  # after 10:00
    trade(41, TEN + 6, AAPL, 0, "B", match=77, shares=0, side="", printable=0),
    trade(50, CLOSE, MSFT, 1_600_000, "Q", side="", cross_type="C"),
]


def make(tmp_path: Path, summary: object = SUMMARY) -> tuple[Path, Path]:
    replay = write_folder(tmp_path / "replay", symbols=NAMES, tob=QUOTES, trades=TRADES)
    (replay / "summary.json").write_text(json.dumps(summary))
    assert main(["to-parquet", str(replay), str(tmp_path / "parquet")]) == 0
    return replay, tmp_path / "parquet"


def report(tmp_path: Path, replay: Path, parquet: Path) -> int:
    return main(["report", str(replay), str(parquet), str(tmp_path / "report.md")])


def section(text: str, title: str) -> list[str]:
    body = text.split(f"## {title}\n", 1)[1].split("\n## ", 1)[0]
    return [line for line in body.splitlines() if line]


@pytest.fixture
def page(tmp_path) -> str:
    assert report(tmp_path, *make(tmp_path)) == 0
    return (tmp_path / "report.md").read_text()


def test_the_stream_and_the_orders(page):
    assert "| Messages read | 1,500 |" in section(page, "Stream")
    assert "| Bytes read | 1,234,567 |" in section(page, "Stream")
    assert "| Ended early | no |" in section(page, "Stream")
    assert section(page, "Orders")[2:] == [
        "| Added | 1,000 |",
        "| Removed | 990 |",
        "| Resting at the end | 10 |",
        "| Refused | 0 |",
        "| Books that became locked | 4 |",
    ]


def test_the_counts_by_type_leave_out_types_that_never_came(page):
    assert section(page, "Messages by type")[2:] == [
        "| S | 6 |",
        "| A | 1,000 |",
        "| D | 494 |",
    ]


def test_violations_by_kind_and_session(page):
    assert section(page, "Violations")[2:] == [
        "| crossed_book | Q | 7 | 2 |",
        "| unknown_order | S | 0 | 1 |",
        "Unexplained in the continuous session: 2.",
    ]


def test_no_violations_is_said(tmp_path):
    assert report(tmp_path, *make(tmp_path, SUMMARY | {"violations": []})) == 0
    text = (tmp_path / "report.md").read_text()
    assert section(text, "Violations") == ["None.", "Unexplained in the continuous session: 0."]


def test_crosses(page):
    assert section(page, "Crosses") == [
        "| Cross | Total | Inside | Explained | Unexplained | No cross |",
        "|---|---|---|---|---|---|",
        "| opening | 1 | 1 | 0 | 0 | 0 |",
        "| closing | 1 | 0 | 0 | 1 | 0 |",
        "Unexplained:",
        "- closing MSFT seq 50 at 160.0000, price above the ask",
        "| Stock | Cross | Price | Shares | Verdict |",
        "|---|---|---|---|---|",
        "| AAPL | opening | 290.0100 | 100 | inside |",
        "| MSFT | closing | 160.0000 | 100 | unexplained |",
    ]


def test_prices_at_ten(page):
    assert section(page, "Prices at 10:00")[2:] == [
        "| AAPL | 291.0000 | 291.0100 | 290.5000 |",
        "| MSFT | 150.0000 | 150.0200 | none |",
        "| SPY | none | none | none |",
    ]


def test_the_same_input_gives_the_same_page(tmp_path):
    folders = make(tmp_path)
    assert report(tmp_path, *folders) == 0
    first = (tmp_path / "report.md").read_bytes()
    assert report(tmp_path, *folders) == 0
    assert (tmp_path / "report.md").read_bytes() == first
    assert str(tmp_path).encode() not in first


@pytest.mark.parametrize("content", ["", "{", "[]", "{}"])
def test_a_damaged_summary_is_refused(tmp_path, capsys, content):
    replay, parquet = make(tmp_path)
    (replay / "summary.json").write_text(content)
    assert report(tmp_path, replay, parquet) == 1
    assert "summary.json" in capsys.readouterr().err
    assert not (tmp_path / "report.md").exists()


def test_a_missing_summary_is_refused(tmp_path, capsys):
    replay, parquet = make(tmp_path)
    (replay / "summary.json").unlink()
    assert report(tmp_path, replay, parquet) == 1
    assert "summary.json" in capsys.readouterr().err
