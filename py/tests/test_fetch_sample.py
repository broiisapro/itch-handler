"""Tests for scripts/fetch_sample.py against a local server. Nothing here touches Nasdaq."""

import contextlib
import importlib.util
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import pytest

SCRIPT = Path(__file__).resolve().parents[2] / "scripts" / "fetch_sample.py"
spec = importlib.util.spec_from_file_location("fetch_sample", SCRIPT)
fetch_sample = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fetch_sample)

DATA = bytes(range(256)) * 40  # 10,240 bytes

# One name of each pattern the real listing uses, and some entries that must be ignored.
NAMES = [
    "12302019.NASDAQ_ITCH50.gz",
    "S120925-v50.txt.gz",
    "itch50_05_15.gz",
]
IGNORED = ["12302019.NASDAQ_ITCH50.gz.md5sum", "S120925-v50.txt.done", "S010303-v2.zip"]


class Server(ThreadingHTTPServer):
    honour_range = True
    cut_after: int | None = None  # send only this many bytes, whatever was promised

    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.requests: list[tuple[str, str | None]] = []

    @property
    def listing_url(self) -> str:
        return f"http://127.0.0.1:{self.server_address[1]}/ITCH/Nasdaq%20ITCH/"


class Handler(BaseHTTPRequestHandler):
    server: Server

    def log_message(self, *args):
        pass

    def do_GET(self):
        requested = self.headers.get("Range")
        self.server.requests.append((self.path, requested))
        if self.path.endswith("/"):
            rows = "<br>".join(
                f' 1/31/2020 12:18 AM {len(DATA):12} <A HREF="{self.path}{name}">{name}</A>'
                for name in NAMES + IGNORED
            )
            self.reply(200, f"<pre>{rows}<br></pre>".encode())
        elif requested and self.server.honour_range:
            first, last = requested.removeprefix("bytes=").split("-")
            part = DATA[int(first) : int(last) + 1]
            content_range = f"bytes {first}-{int(first) + len(part) - 1}/{len(DATA)}"
            self.reply(206, part, content_range)
        else:
            self.reply(200, DATA)

    def reply(self, status: int, body: bytes, content_range: str | None = None):
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        if content_range:
            self.send_header("Content-Range", content_range)
        self.end_headers()
        if self.server.cut_after is not None and not self.path.endswith("/"):
            body = body[: self.server.cut_after]
        # Without Range the client stops reading early, as it should.
        with contextlib.suppress(BrokenPipeError, ConnectionResetError):
            self.wfile.write(body)


@pytest.fixture
def server():
    srv = Server()
    thread = threading.Thread(target=srv.serve_forever, args=(0.05,), daemon=True)
    thread.start()
    yield srv
    srv.shutdown()
    srv.server_close()


def fetch(server: Server, out: Path, date: str = "2019-12-30", max_bytes: int = 1000) -> int:
    argv = ["--date", date, "--max-bytes", str(max_bytes), "--out", str(out)]
    return fetch_sample.main(argv, listing_url=server.listing_url)


@pytest.mark.parametrize(
    ("date", "name"),
    [("2019-12-30", NAMES[0]), ("2025-12-09", NAMES[1]), ("2026-05-15", NAMES[2])],
)
def test_each_name_pattern_is_found(server, tmp_path, date, name):
    assert fetch(server, tmp_path / "out.gz", date=date) == 0
    assert server.requests[-1][0].endswith("/" + name)


def test_a_name_without_a_year_is_pointed_out(server, tmp_path, capsys):
    assert fetch(server, tmp_path / "out.gz", date="2026-05-15") == 0
    assert "has no year" in capsys.readouterr().err


def test_unknown_date_lists_the_dates_there_are(server, tmp_path, capsys):
    assert fetch(server, tmp_path / "out.gz", date="2019-12-31") == 1
    err = capsys.readouterr().err
    assert "2019-12-30" in err
    assert "2025-12-09" in err
    assert "05-15" in err
    assert list(tmp_path.iterdir()) == []


@pytest.mark.parametrize("honour_range", [True, False])
def test_takes_exactly_the_first_bytes(server, tmp_path, honour_range):
    server.honour_range = honour_range
    out = tmp_path / "out.gz"
    assert fetch(server, out, max_bytes=1000) == 0
    assert out.read_bytes() == DATA[:1000]
    assert server.requests[-1][1] == "bytes=0-999"
    assert list(tmp_path.iterdir()) == [out]


@pytest.mark.parametrize("honour_range", [True, False])
def test_a_limit_past_the_end_gives_the_whole_file(server, tmp_path, honour_range):
    server.honour_range = honour_range
    out = tmp_path / "out.gz"
    assert fetch(server, out, max_bytes=10**9) == 0
    assert out.read_bytes() == DATA


@pytest.mark.parametrize("honour_range", [True, False])
def test_a_cut_off_download_leaves_nothing(server, tmp_path, capsys, honour_range):
    server.honour_range = honour_range
    server.cut_after = 500
    assert fetch(server, tmp_path / "out.gz", max_bytes=1000) == 1
    assert "500 of 1000 bytes" in capsys.readouterr().err
    assert list(tmp_path.iterdir()) == []


def test_an_existing_file_is_not_touched(server, tmp_path, capsys):
    out = tmp_path / "out.gz"
    out.write_bytes(b"keep me")
    assert fetch(server, out) == 1
    assert "already exists" in capsys.readouterr().err
    assert out.read_bytes() == b"keep me"
    assert server.requests == []


@pytest.mark.parametrize("max_bytes", ["0", "-1", "many"])
def test_a_bad_limit_is_wrong_usage(tmp_path, max_bytes):
    argv = ["--date", "2019-12-30", "--max-bytes", max_bytes, "--out", str(tmp_path / "o")]
    with pytest.raises(SystemExit) as stop:
        fetch_sample.main(argv)
    assert stop.value.code == 2
