"""Compares the closing cross prices with Tiingo's end-of-day close.

The close asked for is the unadjusted one: the adjusted figure changes with every later
split and dividend. Only Nasdaq-listed stocks have a closing cross, and for those the
cross price is the official close.

The key is read from TIINGO_API_KEY. It is only sent to Tiingo, in a header, and it is
neither printed nor kept.
"""

import http.client
import json
import os
import re
import urllib.error
import urllib.request
from decimal import Decimal
from pathlib import Path
from urllib.parse import quote, urlencode

from itchtools import crosses
from itchtools.errors import BadInput

BASE_URL = "https://api.tiingo.com"
# The free plan allows 50 requests an hour.
MOST_STOCKS = 40
TIMEOUT_SECONDS = 30
DEFAULT_CACHE = Path.home() / ".cache" / "itch-handler" / "tiingo"


def largest_closes(folder: Path) -> list[tuple[str, Decimal]]:
    """Stocks and closing cross prices, the most money traded in the cross first."""
    found = [
        cross.row
        for cross in crosses.find_crosses(folder / "trades.parquet")
        if cross.row["cross_type"] == "C" and cross.row["shares"] and cross.row["stock"]
    ]
    found.sort(key=lambda row: (-row["price"] * row["shares"], row["stock"]))
    return [(row["stock"], row["price"]) for row in found[:MOST_STOCKS]]


def close_in(body: str, date: str) -> Decimal | None:
    """The close for `date` in an answer, or None when the answer has no price for that day."""
    days = json.loads(body, parse_float=Decimal, parse_int=Decimal)
    if not isinstance(days, list):
        raise ValueError("not a list of days")
    for day in days:
        if str(day["date"]).startswith(date):
            return Decimal(day["close"])
    return None


class Tiingo:
    def __init__(self, cache: Path, date: str):
        self.folder = cache / date
        self.date = date
        self.kept = 0

    def fetch(self, ticker: str) -> str | None:
        """The answer of the server, or None when it doesn't know the ticker."""
        key = os.environ.get("TIINGO_API_KEY", "").strip()
        if not key:
            raise BadInput("set TIINGO_API_KEY to your Tiingo key")
        # Anything else would make urllib fail with the whole key in its message.
        if not re.fullmatch(r"[!-~]+", key):
            raise BadInput("TIINGO_API_KEY has characters a key can't have")
        query = urlencode({"startDate": self.date, "endDate": self.date})
        request = urllib.request.Request(f"{BASE_URL}/tiingo/daily/{ticker}/prices?{query}")
        # Not passed on if the server redirects to another address.
        request.add_unredirected_header("Authorization", f"Token {key}")
        request.add_header("Content-Type", "application/json")
        try:
            with urllib.request.urlopen(request, timeout=TIMEOUT_SECONDS) as response:
                return response.read().decode("utf-8", errors="replace")
        except urllib.error.HTTPError as error:
            if error.code == 404:
                return None
            if error.code in (401, 403):
                raise BadInput("Tiingo refused the key in TIINGO_API_KEY") from None
            if error.code == 429:
                raise self.limit_reached() from None
            raise BadInput(f"Tiingo answered {error.code} for {ticker}") from None
        except (OSError, http.client.HTTPException) as error:
            raise BadInput(f"can't reach Tiingo: {getattr(error, 'reason', error)}") from None

    def limit_reached(self) -> BadInput:
        answers = "1 answer is" if self.kept == 1 else f"{self.kept} answers are"
        return BadInput(
            f"Tiingo's request limit is reached. {answers} kept, run this again in an hour"
        )

    def close(self, stock: str) -> Decimal | None:
        # Tiingo writes a share class as BRK-B, Nasdaq as BRK.B.
        ticker = quote(stock.replace(".", "-"), safe="")
        path = self.folder / f"{ticker}.json"
        if path.is_file():
            body = path.read_text(encoding="utf-8")
            fresh = False
        else:
            body = self.fetch(ticker)
            fresh = True
            if body is None:
                return None
        try:
            close = close_in(body, self.date)
        except (ValueError, KeyError, TypeError, ArithmeticError):
            # Over the limit, Tiingo can answer with a sentence in place of the prices.
            if "request allocation" in body:
                raise self.limit_reached() from None
            raise BadInput(f"the answer for {ticker} is not a list of prices") from None
        if fresh:
            self.folder.mkdir(parents=True, exist_ok=True)
            part = path.with_suffix(".part")
            part.write_text(body, encoding="utf-8")
            part.replace(path)
        self.kept += 1
        return close


def check(folder: Path, date: str, cache: Path) -> tuple[list[str], bool]:
    """A table of the comparison, and whether every stock matched."""
    stocks = largest_closes(folder)
    if not stocks:
        raise BadInput(f"{folder}: no closing cross with shares to check")

    tiingo = Tiingo(cache, date)
    lines = ["| Stock | Closing cross | Tiingo close | Result |", "|---|---|---|---|"]
    results = []
    for stock, ours in stocks:
        theirs = tiingo.close(stock)
        result = "missing" if theirs is None else "match" if theirs == ours else "mismatch"
        results.append(result)
        lines.append(f"| {stock} | {ours} | {'' if theirs is None else theirs} | {result} |")

    counts = ", ".join(f"{results.count(name)} {name}" for name in ("match", "mismatch", "missing"))
    lines.append(f"{len(results)} checked for {date}: {counts}")
    return lines, results.count("match") == len(results)
