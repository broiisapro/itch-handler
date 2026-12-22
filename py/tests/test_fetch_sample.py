"""Tests for scripts/fetch_sample.py against a local server. Nothing here touches Nasdaq."""

import contextlib
import errno
import importlib.util
import io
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
    cuts = 10**9  # how many downloads are cut, counting from the first
    total = len(DATA)  # the size the download reports, which the listing may disagree with
    content_range: str | None = None  # sent in place of the right Content-Range
    etags: tuple[str, ...] = ()  # one per download, the last one repeating

    def __init__(self):
        super().__init__(("127.0.0.1", 0), Handler)
        self.requests: list[tuple[str, str | None]] = []
        self.downloads = 0

    @property
    def asked_for(self) -> list[str | None]:
        return [requested for path, requested in self.requests if not path.endswith("/")]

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
            return
        self.server.downloads += 1
        cut = self.server.cut_after if self.server.downloads <= self.server.cuts else None
        if requested and self.server.honour_range:
            first, last = requested.removeprefix("bytes=").split("-")
            part = DATA[int(first) : int(last) + 1]
            right = f"bytes {first}-{int(first) + len(part) - 1}/{self.server.total}"
            self.reply(206, part, self.server.content_range or right, cut)
        else:
            self.reply(200, DATA, cut=cut, length=self.server.total)

    def reply(
        self,
        status: int,
        body: bytes,
        content_range: str | None = None,
        cut: int | None = None,
        length: int | None = None,
    ):
        self.send_response(status)
        download = not self.path.endswith("/")
        self.send_header("Content-Length", str(length if download and length else len(body)))
        if content_range:
            self.send_header("Content-Range", content_range)
        if download and self.server.etags:
            tags = self.server.etags
            self.send_header("ETag", tags[min(self.server.downloads, len(tags)) - 1])
        self.end_headers()
        # Without Range the client stops reading early, as it should.
        with contextlib.suppress(BrokenPipeError, ConnectionResetError):
            self.wfile.write(body[:cut])


@pytest.fixture
def server():
    srv = Server()
    thread = threading.Thread(target=srv.serve_forever, args=(0.05,), daemon=True)
    thread.start()
    yield srv
    srv.shutdown()
    srv.server_close()


@pytest.fixture(autouse=True)
def no_waiting(monkeypatch):
    monkeypatch.setattr(fetch_sample, "RETRY_SECONDS", 0, raising=False)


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


def test_one_dropped_connection_is_continued(server, tmp_path, capsys):
    server.cut_after, server.cuts = 500, 1
    out = tmp_path / "out.gz"
    assert fetch(server, out, max_bytes=1000) == 0
    assert out.read_bytes() == DATA[:1000]
    assert server.asked_for == ["bytes=0-999", "bytes=500-999"]
    assert "attempt 2 of 10" in capsys.readouterr().err
    assert list(tmp_path.iterdir()) == [out]


def test_without_range_a_dropped_download_starts_again(server, tmp_path, capsys):
    server.honour_range = False
    server.cut_after, server.cuts = 500, 1
    out = tmp_path / "out.gz"
    assert fetch(server, out, max_bytes=1000) == 0
    assert out.read_bytes() == DATA[:1000]
    assert "starting again from the first byte" in capsys.readouterr().err


@pytest.mark.parametrize(("honour_range", "got"), [(True, 500), (False, 50)])
def test_a_connection_that_keeps_dropping_leaves_nothing(
    server, tmp_path, capsys, honour_range, got
):
    server.honour_range = honour_range
    server.cut_after = 50
    assert fetch(server, tmp_path / "out.gz", max_bytes=1000) == 1
    assert f"gave up after 10 attempts with {got} of 1000 bytes" in capsys.readouterr().err
    assert len(server.asked_for) == 10
    assert list(tmp_path.iterdir()) == []


def test_a_file_that_changes_between_attempts_is_refused(server, tmp_path, capsys):
    server.cut_after, server.cuts = 500, 1
    server.etags = ('"old"', '"new"')
    assert fetch(server, tmp_path / "out.gz", max_bytes=1000) == 1
    assert "changed on the server" in capsys.readouterr().err
    assert list(tmp_path.iterdir()) == []


@pytest.mark.parametrize("honour_range", [True, False])
def test_a_size_that_differs_from_the_listing_is_refused(server, tmp_path, capsys, honour_range):
    server.honour_range = honour_range
    server.total = len(DATA) + 1
    assert fetch(server, tmp_path / "out.gz") == 1
    assert "the listing says 10240 bytes, the server says 10241" in capsys.readouterr().err
    assert list(tmp_path.iterdir()) == []


@pytest.mark.parametrize(
    "content_range", ["bytes 5-1004/10240", "bytes 0-999/*", "items 0-999/10240", ""]
)
def test_a_wrong_content_range_is_refused(server, tmp_path, capsys, content_range):
    server.content_range = content_range or "none"
    assert fetch(server, tmp_path / "out.gz") == 1
    assert "asked for bytes from 0" in capsys.readouterr().err
    assert list(tmp_path.iterdir()) == []


def test_a_missing_file_is_not_retried(server, tmp_path, monkeypatch):
    monkeypatch.setattr(Handler, "do_GET", missing_download(Handler.do_GET))
    assert fetch(server, tmp_path / "out.gz") == 1
    assert len(server.asked_for) == 1
    assert list(tmp_path.iterdir()) == []


def test_a_full_disk_is_not_retried(server):
    class FullDisk(io.BytesIO):
        def write(self, block):
            raise OSError(errno.ENOSPC, "No space left on device")

    sample = fetch_sample.parse_listing(
        fetch_sample.fetch_listing(server.listing_url), server.listing_url
    )[0]
    with pytest.raises(OSError, match="No space left"):
        fetch_sample.fill(FullDisk(), sample, 1000)
    assert len(server.asked_for) == 1


def missing_download(serve_listing):
    def do_get(handler):
        if handler.path.endswith("/"):
            serve_listing(handler)
        else:
            handler.server.requests.append((handler.path, handler.headers.get("Range")))
            handler.send_error(404)

    return do_get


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
