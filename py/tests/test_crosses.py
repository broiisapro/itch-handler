"""Crosses made by hand. Times are nanoseconds, prices are in 1/10,000 of a dollar."""

import csv
from pathlib import Path

import pytest
from test_to_parquet import SYMBOLS, write_folder

from itchtools import crosses
from itchtools.cli import main

OPEN = 34_200_000_000_000
SPY = 7


def quote(seq: int, bid: int | None, ask: int | None, locate: int = SPY) -> tuple:
    sizes = (0 if bid is None else 100, 0 if ask is None else 100)
    return (OPEN - 1000 + seq, seq, *sizes, bid or 0, ask or 0, locate, 0, 0)


def cross(seq: int, price: int, shares: int = 500, kind: str = "O", locate: int = SPY) -> tuple:
    return (OPEN, seq, seq, shares, price, locate, ord("Q"), 0, 1, ord(kind))


def fill(seq: int, price: int, side: str, locate: int = SPY, ts: int = OPEN) -> tuple:
    """An order that was on the screen, filled in a cross: a C that isn't printable."""
    return (ts, seq, seq, 100, price, locate, ord("C"), ord(side), 0, 0)


def table(tmp_path: Path, quotes: list, trades: list) -> list[dict]:
    source = write_folder(tmp_path / "in", symbols=SYMBOLS, tob=quotes, trades=trades)
    assert main(["to-parquet", str(source), str(tmp_path / "parquet")]) == 0
    assert main(["crosses", str(tmp_path / "parquet"), str(tmp_path / "crosses.csv")]) == 0
    with (tmp_path / "crosses.csv").open(newline="") as file:
        return list(csv.DictReader(file))


def judged(rows: list[dict]) -> list[tuple[str, str]]:
    return [(row["verdict"], row["reason"]) for row in rows]


def test_a_price_within_the_quotes_is_inside(tmp_path):
    rows = table(tmp_path, [quote(1, 100_000, 100_200)], [cross(5, 100_100)])
    assert rows == [
        {
            "cross": "opening",
            "stock": "SPY",
            "time": "09:30:00.000000000",
            "seq": "5",
            "shares": "500",
            "price": "10.0100",
            "bid_before": "10.0000",
            "ask_before": "10.0200",
            "bid_left": "10.0000",
            "ask_left": "10.0200",
            "verdict": "inside",
            "reason": "",
        }
    ]


@pytest.mark.parametrize("price", [100_000, 100_200])
def test_the_bid_and_the_ask_themselves_are_inside(tmp_path, price):
    rows = table(tmp_path, [quote(1, 100_000, 100_200)], [cross(5, price)])
    assert judged(rows) == [("inside", "")]


@pytest.mark.parametrize(
    ("price", "said"),
    [(100_300, "price above the ask"), (99_900, "price below the bid")],
)
def test_a_cross_at_a_wrong_price_is_unexplained(tmp_path, price, said):
    rows = table(tmp_path, [quote(1, 100_000, 100_200)], [cross(5, price)])
    assert judged(rows) == [("unexplained", said)]


@pytest.mark.parametrize(
    ("price", "side", "after"),
    [
        (99_900, "B", quote(3, 99_800, 100_200)),
        (100_300, "S", quote(3, 100_000, 100_400)),
    ],
)
def test_filled_orders_explain_a_price_outside_the_quotes(tmp_path, price, side, after):
    rows = table(
        tmp_path,
        [quote(1, 100_000, 100_200), after],
        [fill(3, price, side), cross(5, price)],
    )
    assert judged(rows) == [("explained", "filled orders priced better than the cross")]
    assert rows[0]["bid_before"] == "10.0000"  # from before the first fill
    assert rows[0]["ask_before"] == "10.0200"


def test_fills_on_the_other_side_do_not_explain_a_cross(tmp_path):
    rows = table(
        tmp_path,
        [quote(1, 100_000, 100_200), quote(3, 99_800, 100_200)],
        [fill(3, 99_900, "S"), cross(5, 99_900)],
    )
    assert judged(rows) == [("unexplained", "price below the bid")]


@pytest.mark.parametrize(
    "something_else",
    [
        fill(3, 99_800, "B"),  # at another price
        fill(3, 99_900, "B", locate=9),  # another stock
        fill(3, 99_900, "B", ts=OPEN - 1),  # not at the time of the cross
    ],
)
def test_other_executions_do_not_move_the_book_before_a_cross(tmp_path, something_else):
    rows = table(
        tmp_path,
        [quote(1, 100_000, 100_200), quote(4, 99_800, 100_200)],
        [something_else, cross(5, 99_900)],
    )
    assert (rows[0]["bid_before"], rows[0]["verdict"]) == ("9.9800", "inside")


def test_fills_that_leave_the_price_outside_do_not_explain_it(tmp_path):
    rows = table(
        tmp_path,
        [quote(1, 100_000, 100_200), quote(3, 99_950, 100_200)],
        [fill(3, 99_900, "B"), cross(5, 99_900)],
    )
    assert judged(rows) == [("unexplained", "price below the bid")]


def test_an_empty_side_bounds_nothing(tmp_path):
    rows = table(tmp_path, [quote(1, None, 100_200)], [cross(5, 1)])
    assert judged(rows) == [("inside", "")]
    assert rows[0]["bid_before"] == ""


def test_a_cross_without_earlier_quotes_cannot_be_checked(tmp_path):
    rows = table(tmp_path, [quote(9, 100_000, 100_200)], [cross(5, 100_100)])
    assert judged(rows) == [("unexplained", "no quotes before the cross")]


def test_zero_shares_is_no_cross(tmp_path):
    rows = table(tmp_path, [quote(1, 100_000, 100_200)], [cross(5, 0, shares=0, kind="C")])
    assert judged(rows) == [("no cross", "")]
    assert rows[0]["cross"] == "closing"


def test_only_opening_and_closing_crosses_are_listed(tmp_path):
    rows = table(
        tmp_path,
        [quote(1, 100_000, 100_200)],
        [cross(5, 100_100, kind="H"), cross(6, 100_100, kind="C")],
    )
    assert [row["seq"] for row in rows] == ["6"]


def test_quotes_are_found_across_batches(tmp_path, monkeypatch):
    monkeypatch.setattr(crosses, "BATCH_ROWS", 1)
    rows = table(
        tmp_path,
        [quote(1, 90_000, 90_200), quote(2, 100_000, 100_200), quote(8, 110_000, 110_200)],
        [cross(5, 100_100)],
    )
    assert (rows[0]["bid_before"], rows[0]["verdict"]) == ("10.0000", "inside")


def test_the_counts_and_the_unexplained_rows_are_printed(tmp_path, capsys):
    table(
        tmp_path,
        [quote(1, 100_000, 100_200)],
        [cross(5, 100_100), cross(6, 100_300, kind="C"), cross(7, 0, shares=0, kind="C")],
    )
    assert capsys.readouterr().out.splitlines() == [
        "opening: 1 crosses: 1 inside, 0 explained, 0 unexplained, 0 no cross",
        "closing: 2 crosses: 0 inside, 0 explained, 1 unexplained, 1 no cross",
        "unexplained: closing SPY seq 6 at 10.0300, price above the ask",
    ]


def test_a_folder_without_the_files_is_refused(tmp_path, capsys):
    assert main(["crosses", str(tmp_path), str(tmp_path / "crosses.csv")]) == 1
    assert "trades.parquet" in capsys.readouterr().err
    assert not (tmp_path / "crosses.csv").exists()
