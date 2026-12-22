#!/usr/bin/env python3
"""Downloads the first bytes of one of Nasdaq's public TotalView-ITCH sample files.

    uv run --project py python scripts/fetch_sample.py \
        --date 2019-12-30 --max-bytes 536870912 --out ./data/sample.part.gz

The date is looked up in the live listing. A dropped connection is continued, up to a limit.
The file under --out appears only when every byte asked for has arrived. Nasdaq's files are for
your own use: don't commit any part of one.
"""

import argparse
import datetime as dt
import http.client
import os
import re
import ssl
import ssl
import sys
import tempfile
import time
import urllib.error
import urllib.request
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import BinaryIO
from urllib.parse import unquote, urljoin

LISTING_URL = "https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/"
BLOCK_BYTES = 1 << 20
TIMEOUT_SECONDS = 60
MAX_ATTEMPTS = 10  # for one download, however far each attempt gets
RETRY_SECONDS = 2  # times the number of the attempt that just failed

# The listing is a web server's directory page: a size in bytes, then the link to the file.
ENTRY = re.compile(r'(\d+)\s+<A HREF="([^"]+)">', re.IGNORECASE)


class FetchError(Exception):
    pass


class NetworkError(Exception):
    """The connection failed partway. Worth another attempt."""


@dataclass(frozen=True)
class Sample:
    name: str
    url: str
    size: int
    month: int
    day: int
    year: int | None  # None when the file name doesn't say

    @property
    def date_text(self) -> str:
        if self.year is None:
            return f"{self.month:02}-{self.day:02} (no year in the name)"
        return f"{self.year}-{self.month:02}-{self.day:02}"


# MMDDYYYY.NASDAQ_ITCH50.gz, SMMDDYY-v50.txt.gz and itch50_MM_DD.gz
NAME_PATTERNS = (
    re.compile(r"(?P<month>\d\d)(?P<day>\d\d)(?P<year>\d{4})\.NASDAQ_ITCH50\.gz"),
    re.compile(r"S(?P<month>\d\d)(?P<day>\d\d)(?P<short_year>\d\d)-v50\.txt\.gz"),
    re.compile(r"itch50_(?P<month>\d\d)_(?P<day>\d\d)\.gz"),
)


def parse_listing(page: str, listing_url: str) -> list[Sample]:
    samples = []
    for size, href in ENTRY.findall(page):
        name = unquote(href.rsplit("/", 1)[-1])
        for pattern in NAME_PATTERNS:
            match = pattern.fullmatch(name)
            if not match:
                continue
            parts = match.groupdict()
            year = None
            if "year" in parts:
                year = int(parts["year"])
            elif "short_year" in parts:
                year = 2000 + int(parts["short_year"])
            url = urljoin(listing_url, href)
            month, day = int(parts["month"]), int(parts["day"])
            samples.append(Sample(name, url, int(size), month, day, year))
    return samples


def find_sample(samples: Sequence[Sample], date: dt.date) -> Sample:
    same_day = [s for s in samples if (s.month, s.day) == (date.month, date.day)]
    # A name that states the year beats one that doesn't.
    matches = [s for s in same_day if s.year == date.year] or [
        s for s in same_day if s.year is None
    ]
    if len(matches) == 1:
        return matches[0]
    if matches:
        names = ", ".join(s.name for s in matches)
        raise FetchError(f"more than one file for {date}: {names}")
    known = sorted(samples, key=lambda s: (s.year or 9999, s.month, s.day))
    dates = "\n".join(f"  {s.date_text}" for s in known) or "  (none: has the listing changed?)"
    raise FetchError(f"no file for {date}. The listing has:\n{dates}")


def fetch_listing(listing_url: str) -> str:
    with urllib.request.urlopen(listing_url, timeout=TIMEOUT_SECONDS) as response:
        return response.read().decode("utf-8", errors="replace")


def download(sample: Sample, max_bytes: int, out: Path) -> int:
    """Writes the first min(max_bytes, file size) bytes to `out` and returns how many.

    `out` appears only when all of them are there.
    """
    out.parent.mkdir(parents=True, exist_ok=True)
    handle, name = tempfile.mkstemp(dir=out.parent, prefix=out.name + ".", suffix=".part")
    part = Path(name)
    try:
        os.fchmod(handle, 0o644)  # mkstemp makes the file private; a download needn't be
        wanted = min(max_bytes, sample.size)
        with os.fdopen(handle, "wb") as file:
            fill(file, sample, wanted)
        part.replace(out)
    finally:
        part.unlink(missing_ok=True)
    return wanted


def fill(file: BinaryIO, sample: Sample, wanted: int) -> None:
    """Fills `file` with `wanted` bytes. A dropped connection is continued, not forgiven."""
    etag = None
    for attempt in range(1, MAX_ATTEMPTS + 1):
        start = file.tell()
        request = urllib.request.Request(
            sample.url, headers={"Range": f"bytes={start}-{wanted - 1}"}
        )
        try:
            with urllib.request.urlopen(request, timeout=TIMEOUT_SECONDS) as response:
                first = check_response(response, sample, start)
                if first != start:
                    print(
                        "the server ignored the Range request: starting again from the "
                        "first byte and stopping by count",
                        file=sys.stderr,
                    )
                    file.seek(0)
                    file.truncate()
                tag = response.headers.get("ETag")
                if etag and tag != etag:
                    raise FetchError("the file changed on the server during the download")
                etag = tag
                copy(response, file, wanted)
        except NetworkError as error:
            problem = str(error)
        except urllib.error.HTTPError as error:
            if error.code < 500:
                raise
            problem = str(error)
        except (
            urllib.error.URLError,
            ssl.SSLError,
            ConnectionError,
            TimeoutError,
            http.client.HTTPException,
        ) as error:
            problem = str(error)
        else:
            return
        if attempt == MAX_ATTEMPTS:
            break
        print(
            f"{problem}; attempt {attempt + 1} of {MAX_ATTEMPTS} follows, "
            f"with {file.tell()} of {wanted} bytes so far",
            file=sys.stderr,
        )
        time.sleep(RETRY_SECONDS * attempt)
    raise FetchError(
        f"gave up after {MAX_ATTEMPTS} attempts with {file.tell()} of {wanted} bytes: {problem}"
    )


def check_response(response: http.client.HTTPResponse, sample: Sample, start: int) -> int:
    """Refuses a reply that isn't the part asked for. Returns where its body begins."""
    if response.status == 206:
        content_range = response.headers.get("Content-Range", "")
        match = re.fullmatch(r"bytes (\d+)-\d+/(\d+)", content_range)
        if not match or int(match[1]) != start:
            raise FetchError(f"asked for bytes from {start}, got {content_range!r}")
        first, total = start, int(match[2])
    else:
        first, total = 0, int(response.headers.get("Content-Length", sample.size))
    if total != sample.size:
        raise FetchError(f"the listing says {sample.size} bytes, the server says {total}")
    return first


def copy(response: http.client.HTTPResponse, file: BinaryIO, wanted: int) -> None:
    """Appends the reply to `file` until it holds `wanted` bytes.

    Only trouble with the connection becomes a NetworkError. A full disk must not be retried.
    """
    while file.tell() < wanted:
        try:
            block = response.read(min(BLOCK_BYTES, wanted - file.tell()))
        except (OSError, http.client.HTTPException) as error:
            raise NetworkError(f"the connection broke: {error}") from error
        if not block:
            raise NetworkError("the connection closed early")
        file.write(block)


def positive(text: str) -> int:
    value = int(text)
    if value <= 0:
        raise argparse.ArgumentTypeError("must be more than 0")
    return value


def main(argv: Sequence[str] | None = None, listing_url: str = LISTING_URL) -> int:
    parser = argparse.ArgumentParser(description=__doc__.partition("\n")[0])
    parser.add_argument("--date", required=True, type=dt.date.fromisoformat, help="YYYY-MM-DD")
    parser.add_argument("--max-bytes", required=True, type=positive, help="stop after this many")
    parser.add_argument("--out", required=True, type=Path, help="the file to create")
    args = parser.parse_args(argv)

    try:
        if args.out.exists():
            raise FetchError(f"{args.out} already exists. Nothing is added to or replaced")
        sample = find_sample(parse_listing(fetch_listing(listing_url), listing_url), args.date)
        if sample.year is None:
            print(f"note: {sample.name} has no year, so it isn't checked", file=sys.stderr)
        print(f"{sample.name}: {sample.size} bytes in all", file=sys.stderr)
        written = download(sample, args.max_bytes, args.out)
    except (FetchError, OSError, http.client.HTTPException) as error:
        print(f"fetch_sample: {error}", file=sys.stderr)
        return 1
    print(f"wrote {written} bytes to {args.out}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
