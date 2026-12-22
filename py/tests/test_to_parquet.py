"""Inputs are packed by hand from the layout in include/itch/records.hpp."""

import struct
import subprocess
import sys
from decimal import Decimal
from pathlib import Path

import pyarrow as pa
import pyarrow.parquet as pq
import pytest

from itchtools import parquet
from itchtools.cli import main

TOB = struct.Struct("<QQQQIIHHI")
TRADE = struct.Struct("<QQQQIHBBBB6x")
SYMBOL = struct.Struct("<H6x8s")
VIOLATION = struct.Struct("<QQQHBBBB2x")

KINDS = {
    "tob": (1, TOB),
    "trades": (2, TRADE),
    "symbols": (3, SYMBOL),
    "violations": (4, VIOLATION),
}


def header(kind: int, size: int, magic: bytes = b"ITBR", version: int = 1) -> bytes:
    return struct.pack("<4sIII", magic, version, kind, size)


def write_folder(folder: Path, **records: list[tuple]) -> Path:
    folder.mkdir()
    for name, (kind, layout) in KINDS.items():
        body = b"".join(layout.pack(*record) for record in records.get(name, []))
        (folder / f"{name}.bin").write_bytes(header(kind, layout.size) + body)
    (folder / "summary.json").write_text("{}\n")
    return folder


SYMBOLS = [(7, b"SPY     "), (9, b"BRK.A   ")]
QUOTES = [
    # ts, seq, bid_size, ask_size, bid_px, ask_px, locate, flags, zero
    (34_200_000_000_001, 10, 300, 0, 3_221_600, 0, 7, 0, 0),
    (34_200_000_000_002, 11, 300, 5_000_000_000, 3_221_600, 4_294_967_295, 7, 0, 0),
    (34_200_000_000_003, 12, 0, 1, 0, 1, 500, 0, 0),
]
TRADES = [
    # ts, seq, match, shares, price, locate, kind, side, printable, cross_type
    (1, 2, 3, 100, 3_221_601, 7, ord("E"), ord("S"), 1, 0),
    (4, 5, 6, 8_000_000_000, 3_396_800_000, 9, ord("Q"), 0, 1, ord("O")),
    (7, 8, 3, 0, 0, 7, ord("B"), 0, 0, 0),
]
VIOLATIONS = [
    # ts, seq, order_ref, locate, kind, session, trading_state, explained
    (9, 10, 11, 7, 4, ord("Q"), ord("H"), 1),
    (12, 13, 14, 9, 1, 0, 0, 0),
]


def convert(tmp_path: Path, **records) -> dict[str, list[dict]]:
    source = write_folder(tmp_path / "in", **records)
    out = tmp_path / "out"
    assert main(["to-parquet", str(source), str(out)]) == 0
    assert sorted(p.name for p in out.iterdir()) == [
        "quotes.parquet",
        "stocks.parquet",
        "trades.parquet",
        "violations.parquet",
    ]
    return {p.stem: pq.read_table(p).to_pylist() for p in out.iterdir()}


def price(text: str) -> Decimal:
    return Decimal(text)


def quote(*values) -> dict:
    names = ("ts", "seq", "locate", "stock", "bid_price", "bid_size", "ask_price", "ask_size")
    return dict(zip(names, values, strict=True))


def trade(*values) -> dict:
    names = ("ts", "seq", "locate", "stock", "kind", "match", "shares", "price", "side")
    return dict(zip((*names, "printable", "cross_type"), values, strict=True))


def test_every_value_arrives(tmp_path):
    tables = convert(tmp_path, symbols=SYMBOLS, tob=QUOTES, trades=TRADES, violations=VIOLATIONS)
    assert tables["stocks"] == [
        {"locate": 7, "stock": "SPY"},
        {"locate": 9, "stock": "BRK.A"},
    ]

    assert tables["quotes"] == [
        quote(34_200_000_000_001, 10, 7, "SPY", price("322.1600"), 300, None, 0),
        quote(
            34_200_000_000_002,
            11,
            7,
            "SPY",
            price("322.1600"),
            300,
            price("429496.7295"),
            5_000_000_000,
        ),
        # no directory message for this stock, so it has no name
        quote(34_200_000_000_003, 12, 500, None, None, 0, price("0.0001"), 1),
    ]

    assert tables["trades"] == [
        trade(1, 2, 7, "SPY", "E", 3, 100, price("322.1601"), "S", True, None),
        trade(4, 5, 9, "BRK.A", "Q", 6, 8_000_000_000, price("339680.0000"), None, True, "O"),
        trade(7, 8, 7, "SPY", "B", 3, 0, None, None, False, None),
    ]
    assert tables["violations"] == [
        {
            "ts": 9,
            "seq": 10,
            "locate": 7,
            "stock": "SPY",
            "order_ref": 11,
            "kind": "crossed_book",
            "session": "Q",
            "trading_state": "H",
            "explained": True,
        },
        {
            "ts": 12,
            "seq": 13,
            "locate": 9,
            "stock": "BRK.A",
            "order_ref": 14,
            "kind": "unknown_order",
            "session": None,
            "trading_state": None,
            "explained": False,
        },
    ]


def test_prices_are_exact_decimals(tmp_path):
    convert(tmp_path, symbols=SYMBOLS, tob=QUOTES, trades=TRADES)
    for name, column in [("quotes", "bid_price"), ("quotes", "ask_price"), ("trades", "price")]:
        schema = pq.read_schema(tmp_path / "out" / f"{name}.parquet")
        assert schema.field(column).type == pa.decimal128(10, 4)


def test_empty_files_give_empty_tables_with_columns(tmp_path):
    tables = convert(tmp_path)
    assert all(rows == [] for rows in tables.values())
    assert "bid_price" in pq.read_schema(tmp_path / "out" / "quotes.parquet").names


def test_rows_keep_their_order_across_blocks(tmp_path, monkeypatch):
    monkeypatch.setattr(parquet, "BLOCK_RECORDS", 3)
    quotes = [(n, n, 1, 1, 100, 101, 7, 0, 0) for n in range(10)]
    tables = convert(tmp_path, symbols=SYMBOLS, tob=quotes)
    assert [row["seq"] for row in tables["quotes"]] == list(range(10))
    assert pq.ParquetFile(tmp_path / "out" / "quotes.parquet").num_row_groups == 4


def test_two_runs_give_the_same_bytes(tmp_path):
    source = write_folder(tmp_path / "in", symbols=SYMBOLS, tob=QUOTES, trades=TRADES)
    for run in ("one", "two"):
        assert main(["to-parquet", str(source), str(tmp_path / run)]) == 0
    for path in (tmp_path / "one").iterdir():
        assert path.read_bytes() == (tmp_path / "two" / path.name).read_bytes()


@pytest.mark.parametrize(
    ("content", "message"),
    [
        (header(2, 48, magic=b"NOPE"), "not an output file"),
        (header(2, 48, version=2), "version 2"),
        (header(1, 48), "kind 1"),
        (header(2, 40), "records of 40 bytes"),
        (header(2, 48)[:10], "too short"),
        (header(2, 48) + bytes(47), "half a record"),
        (header(2, 48) + bytes(48 + 1), "half a record"),
    ],
)
def test_a_damaged_file_is_refused(tmp_path, capsys, content, message):
    source = write_folder(tmp_path / "in", symbols=SYMBOLS, tob=QUOTES)
    (source / "trades.bin").write_bytes(content)
    assert main(["to-parquet", str(source), str(tmp_path / "out")]) == 1
    err = capsys.readouterr().err
    assert "trades.bin" in err
    assert message in err
    assert not (tmp_path / "out").exists()


@pytest.mark.parametrize("missing", ["tob.bin", "symbols.bin", "summary.json"])
def test_an_incomplete_folder_is_refused(tmp_path, capsys, missing):
    source = write_folder(tmp_path / "in")
    (source / missing).unlink()
    assert main(["to-parquet", str(source), str(tmp_path / "out")]) == 1
    assert missing in capsys.readouterr().err
    assert not (tmp_path / "out").exists()


def test_a_failure_partway_leaves_no_files(tmp_path, capsys):
    bad_kind = [(1, 2, 3, 7, 99, 0, 0, 0)]
    source = write_folder(tmp_path / "in", symbols=SYMBOLS, tob=QUOTES, violations=bad_kind)
    assert main(["to-parquet", str(source), str(tmp_path / "out")]) == 1
    assert "violation kind 99" in capsys.readouterr().err
    assert list((tmp_path / "out").iterdir()) == []


def test_one_locate_with_two_names_is_refused(tmp_path, capsys):
    source = write_folder(tmp_path / "in", symbols=[(7, b"SPY     "), (7, b"QQQ     ")])
    assert main(["to-parquet", str(source), str(tmp_path / "out")]) == 1
    assert "locate 7" in capsys.readouterr().err


# Converts and reports the most memory the process ever held, in bytes.
MEASURE = """
import resource, sys
from itchtools.cli import main
code = main(["to-parquet", sys.argv[1], sys.argv[2]])
if sys.platform == "linux":
    status = open("/proc/self/status").read()
    peak = int(status.split("VmHWM:")[1].split()[0]) * 1024
else:
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
print(peak)
sys.exit(code)
"""


def test_ten_million_rows_are_not_held_at_once(tmp_path):
    rows, block = 10_000_000, 100_000
    source = write_folder(tmp_path / "in", symbols=SYMBOLS)
    with (source / "tob.bin").open("ab") as file:
        for start in range(0, rows, block):
            file.write(
                b"".join(
                    TOB.pack(n, n, 100, 200, 1_000_000, 1_000_100, 7, 0, 0)
                    for n in range(start, start + block)
                )
            )
    size = (source / "tob.bin").stat().st_size
    out = tmp_path / "out"
    result = subprocess.run(
        [sys.executable, "-c", MEASURE, str(source), str(out)],
        capture_output=True,
        text=True,
        check=True,
    )
    assert pq.ParquetFile(out / "quotes.parquet").metadata.num_rows == rows
    assert int(result.stdout) < size, f"peak {result.stdout.strip()} bytes for {size} of input"
