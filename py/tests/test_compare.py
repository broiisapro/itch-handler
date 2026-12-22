"""The inputs are packed by hand, and so are the expected rows."""

from pathlib import Path

import pytest
from test_to_parquet import QUOTES, SYMBOLS, TRADES, VIOLATIONS, write_folder

from itchtools.cli import main

TOB_CSV = """ts,seq,locate,stock,bid_price,bid_size,ask_price,ask_size
34200000000001,10,7,SPY,3221600,300,,0
34200000000002,11,7,SPY,3221600,300,4294967295,5000000000
34200000000003,12,500,,,0,1,1
"""
TRADES_CSV = """ts,seq,locate,stock,kind,match,shares,price,side,printable,cross_type
1,2,7,SPY,E,3,100,3221601,S,true,
4,5,9,BRK.A,Q,6,8000000000,3396800000,,true,O
7,8,7,SPY,B,3,0,,,false,
"""
VIOLATIONS_CSV = """ts,seq,locate,stock,order_ref,kind,session,trading_state,explained
9,10,7,SPY,11,crossed_book,Q,H,true
12,13,9,BRK.A,14,unknown_order,,,false
"""


@pytest.fixture
def parquet_folder(tmp_path) -> Path:
    source = write_folder(
        tmp_path / "in", symbols=SYMBOLS, tob=QUOTES, trades=TRADES, violations=VIOLATIONS
    )
    assert main(["to-parquet", str(source), str(tmp_path / "parquet")]) == 0
    return tmp_path / "parquet"


def expected(folder: Path, **replaced: str) -> Path:
    folder.mkdir()
    files = {"tob": TOB_CSV, "trades": TRADES_CSV, "violations": VIOLATIONS_CSV} | replaced
    for name, text in files.items():
        (folder / f"{name}.csv").write_text(text)
    return folder


def compare(actual: Path, wanted: Path) -> int:
    return main(["compare", str(actual), str(wanted)])


def test_the_same_values_are_identical(parquet_folder, tmp_path, capsys):
    assert compare(parquet_folder, expected(tmp_path / "e")) == 0
    assert capsys.readouterr().out == "identical\n"


@pytest.mark.parametrize(
    ("name", "text", "old", "new", "said"),
    [
        ("tob", TOB_CSV, "3221600,300,,0", "3221601,300,,0", "tob.csv line 2, bid_price"),
        ("trades", TRADES_CSV, "8000000000", "8000000001", "trades.csv line 3, shares"),
        ("violations", VIOLATIONS_CSV, "Q,H,true", "Q,H,false", "violations.csv line 2, explained"),
        ("tob", TOB_CSV, "500,,,0", "500,XYZ,,0", "tob.csv line 4, stock"),
    ],
)
def test_one_changed_value_is_found(parquet_folder, tmp_path, capsys, name, text, old, new, said):
    wanted = expected(tmp_path / "e", **{name: text.replace(old, new, 1)})
    assert compare(parquet_folder, wanted) == 1
    out = capsys.readouterr().out
    assert said in out
    assert "identical" not in out
    assert len(out.splitlines()) == 1


def test_missing_and_extra_rows_are_found(parquet_folder, tmp_path, capsys):
    shorter = "\n".join(TOB_CSV.splitlines()[:-1]) + "\n"
    longer = TRADES_CSV + "9,9,7,SPY,E,9,9,9,B,true,\n"
    assert compare(parquet_folder, expected(tmp_path / "e", tob=shorter, trades=longer)) == 1
    out = capsys.readouterr().out
    assert "tob.csv line 4: not expected: 34200000000003,12,500,,,0,1,1" in out
    assert "trades.csv line 5: missing: 9,9,7,SPY,E,9,9,9,B,true," in out


def test_only_the_first_ten_differences_are_printed(parquet_folder, tmp_path, capsys):
    header = TOB_CSV.splitlines()[0]
    many = header + "\n" + "0,0,0,X,0,0,0,0\n" * 3
    assert compare(parquet_folder, expected(tmp_path / "e", tob=many)) == 1
    assert len(capsys.readouterr().out.splitlines()) == 10


def test_other_columns_are_refused(parquet_folder, tmp_path, capsys):
    wanted = expected(tmp_path / "e", trades="ts,price\n")
    assert compare(parquet_folder, wanted) == 1
    assert "trades.csv: the columns are ts,price" in capsys.readouterr().err


@pytest.mark.parametrize("gone", ["expected", "actual"])
def test_a_missing_file_is_an_error(parquet_folder, tmp_path, capsys, gone):
    wanted = expected(tmp_path / "e")
    name = wanted / "trades.csv" if gone == "expected" else parquet_folder / "trades.parquet"
    name.unlink()
    assert compare(parquet_folder, wanted) == 1
    assert name.name in capsys.readouterr().err
