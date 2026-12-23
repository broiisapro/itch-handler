"""A made-up day against a local server with made-up answers. Nothing here touches Tiingo."""

import json
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

import pytest
from test_to_parquet import write_folder

from itchtools import eod
from itchtools.cli import main

KEY = "made-up-key"
CLOSE = 57_600_000_000_000
NAMES = [(1, b"AAPL    "), (2, b"MSFT    "), (3, b"BRK.B   "), (4, b"SPY     ")]


def cross(seq: int, locate: int, price: int, shares: int, kind: str = "C") -> tuple:
    return (CLOSE, seq, seq, shares, price, locate, ord("Q"), 0, 1, ord(kind))


TRADES = [
    cross(1, 2, 1_575_900, 2000),  # MSFT: 315,180 dollars
    cross(2, 1, 2_915_200, 3000),  # AAPL: 874,560 dollars, the largest
    cross(3, 3, 2_250_000, 100),  # BRK.B: the smallest
    cross(4, 4, 0, 0),  # SPY: no shares, so no price
    cross(5, 4, 3_200_000, 9000, kind="O"),  # an opening cross is no close
]


def answer(close: str, date: str = "2019-12-30") -> tuple[int, str]:
    return 200, f'[{{"date": "{date}T00:00:00.000Z", "close": {close}, "adjClose": 1.5}}]'


class Server(ThreadingHTTPServer):
    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.answers = {
            "AAPL": answer("291.52"),
            "MSFT": answer("157.59"),
            "BRK-B": answer("225"),
        }
        self.requests: list[tuple[str, dict, str | None]] = []


class Handler(BaseHTTPRequestHandler):
    server: Server

    def do_GET(self):
        url = urlsplit(self.path)
        ticker = url.path.split("/")[-2]
        key = self.headers.get("Authorization")
        self.server.requests.append((url.path, parse_qs(url.query), key))
        if key != f"Token {KEY}":
            status, body = 403, json.dumps({"detail": "Invalid token."})
        else:
            status, body = self.server.answers.get(ticker, (404, '{"detail": "Not found."}'))
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body.encode())

    def log_message(self, *args):
        pass


@pytest.fixture
def server(monkeypatch):
    running = Server()
    thread = threading.Thread(target=running.serve_forever, daemon=True)
    thread.start()
    monkeypatch.setattr(eod, "BASE_URL", f"http://127.0.0.1:{running.server_address[1]}")
    monkeypatch.setenv("TIINGO_API_KEY", KEY)
    monkeypatch.setenv("no_proxy", "127.0.0.1")
    yield running
    running.shutdown()
    running.server_close()


@pytest.fixture
def day(tmp_path) -> Path:
    source = write_folder(tmp_path / "in", symbols=NAMES, trades=TRADES)
    assert main(["to-parquet", str(source), str(tmp_path / "parquet")]) == 0
    return tmp_path / "parquet"


def check(day: Path, tmp_path: Path) -> int:
    cache = str(tmp_path / "cache")
    return main(["check-eod", str(day), "--date", "2019-12-30", "--cache", cache])


def lines(capsys) -> list[str]:
    return capsys.readouterr().out.splitlines()


def test_matching_closes(server, day, tmp_path, capsys):
    assert check(day, tmp_path) == 0
    assert lines(capsys) == [
        "| Stock | Closing cross | Tiingo close | Result |",
        "|---|---|---|---|",
        "| AAPL | 291.5200 | 291.52 | match |",
        "| MSFT | 157.5900 | 157.59 | match |",
        "| BRK.B | 225.0000 | 225 | match |",
        "3 checked for 2019-12-30: 3 match, 0 mismatch, 0 missing",
    ]
    # Largest first, the share class as Tiingo writes it, and the key only in the header.
    assert [path for path, _, _ in server.requests] == [
        "/tiingo/daily/AAPL/prices",
        "/tiingo/daily/MSFT/prices",
        "/tiingo/daily/BRK-B/prices",
    ]
    _, query, key = server.requests[0]
    assert query == {"startDate": ["2019-12-30"], "endDate": ["2019-12-30"]}
    assert key == f"Token {KEY}"


def test_only_the_largest_are_asked_about(server, day, tmp_path, monkeypatch):
    monkeypatch.setattr(eod, "MOST_STOCKS", 2)
    assert check(day, tmp_path) == 0
    assert len(server.requests) == 2


def test_a_mismatch(server, day, tmp_path, capsys):
    server.answers["MSFT"] = answer("157.60")
    assert check(day, tmp_path) == 1
    printed = lines(capsys)
    assert "| MSFT | 157.5900 | 157.60 | mismatch |" in printed
    assert printed[-1] == "3 checked for 2019-12-30: 2 match, 1 mismatch, 0 missing"


@pytest.mark.parametrize(
    "reply",
    [
        (404, '{"detail": "Not found."}'),
        (200, "[]"),
        answer("157.59", date="2019-12-27"),  # an answer for another day
    ],
)
def test_a_missing_stock(server, day, tmp_path, capsys, reply):
    server.answers["MSFT"] = reply
    assert check(day, tmp_path) == 1
    printed = lines(capsys)
    assert "| MSFT | 157.5900 |  | missing |" in printed
    assert printed[-1] == "3 checked for 2019-12-30: 2 match, 0 mismatch, 1 missing"


def test_a_refused_key_stops_at_once_and_is_not_shown(server, day, tmp_path, capsys, monkeypatch):
    monkeypatch.setenv("TIINGO_API_KEY", "not-the-key")
    assert check(day, tmp_path) == 1
    captured = capsys.readouterr()
    assert "refused the key" in captured.err
    assert "not-the-key" not in captured.out + captured.err
    assert len(server.requests) == 1
    assert list((tmp_path / "cache").rglob("*.json")) == []


@pytest.mark.parametrize("key", ["secret\nsecond-line", "secret key", "secr\u00e9t"])
def test_a_key_that_cannot_be_sent_is_refused_without_showing_it(
    server, day, tmp_path, capsys, monkeypatch, key
):
    monkeypatch.setenv("TIINGO_API_KEY", key)
    assert check(day, tmp_path) == 1
    captured = capsys.readouterr()
    assert "TIINGO_API_KEY" in captured.err
    assert "secr" not in captured.out + captured.err
    assert server.requests == []


def test_an_answer_that_stops_half_way_is_an_error(server, day, tmp_path, capsys):
    class Short(Handler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Length", "100")
            self.end_headers()
            self.wfile.write(b"[")
            self.close_connection = True

    server.RequestHandlerClass = Short
    assert check(day, tmp_path) == 1
    assert "can't reach Tiingo" in capsys.readouterr().err
    assert list((tmp_path / "cache").rglob("*.json")) == []


def test_no_key(server, day, tmp_path, capsys, monkeypatch):
    monkeypatch.delenv("TIINGO_API_KEY")
    assert check(day, tmp_path) == 1
    assert "TIINGO_API_KEY" in capsys.readouterr().err
    assert server.requests == []


@pytest.mark.parametrize(
    "reply",
    [(429, ""), (200, "You have run over your hourly request allocation.")],
)
def test_the_request_limit_stops_the_run_and_keeps_what_came(server, day, tmp_path, capsys, reply):
    server.answers["MSFT"] = reply
    assert check(day, tmp_path) == 1
    assert "1 answer is kept" in capsys.readouterr().err
    assert len(server.requests) == 2

    server.answers["MSFT"] = answer("157.59")
    assert check(day, tmp_path) == 0
    # AAPL came from the cache the second time.
    assert [path.split("/")[-2] for path, _, _ in server.requests[2:]] == ["MSFT", "BRK-B"]


def test_kept_answers_need_no_key_and_hold_none(server, day, tmp_path, monkeypatch):
    assert check(day, tmp_path) == 0
    kept = list((tmp_path / "cache").rglob("*.json"))
    assert len(kept) == 3
    assert not any(KEY in path.read_text() for path in kept)
    monkeypatch.delenv("TIINGO_API_KEY")
    assert check(day, tmp_path) == 0
    assert len(server.requests) == 3


def test_the_key_is_not_sent_on_to_another_address(server, day, tmp_path):
    other = Server()
    threading.Thread(target=other.serve_forever, daemon=True).start()
    target = f"http://127.0.0.1:{other.server_address[1]}/tiingo/daily/AAPL/prices"

    class Redirect(Handler):
        def do_GET(self):
            self.send_response(302)
            self.send_header("Location", target)
            self.end_headers()

    server.RequestHandlerClass = Redirect
    try:
        assert check(day, tmp_path) == 1
        assert [key for _, _, key in other.requests] in ([], [None])
    finally:
        other.shutdown()
        other.server_close()


@pytest.mark.parametrize("date", ["2019-13-01", "yesterday", "../x"])
def test_a_date_that_is_no_date_is_wrong_usage(day, tmp_path, date):
    with pytest.raises(SystemExit) as stop:
        main(["check-eod", str(day), "--date", date])
    assert stop.value.code == 2
