# Order books and checks

`include/itch/book/` rebuilds the order book of every stock and checks it after every message.

## What it does

`BookBuilder` is a `Handler`. It keeps every displayed order and tells a `Sink` about three things: each trade, each change of a stock's best bid or ask, and everything that is wrong.

```cpp
#include <iostream>

#include "itch/book/book_builder.hpp"
#include "itch/feed/replay.hpp"

struct CountQuotes {
  void on_trade(const itch::TradeRecord&) {}
  void on_quote(const itch::TopOfBookRecord&) { ++quotes; }
  void on_violation(const itch::ViolationRecord&) {}
  std::uint64_t quotes = 0;
};

int main() {
  itch::feed::Reader reader("data/made-up.itch.gz");
  CountQuotes sink;
  itch::book::BookBuilder books{sink};
  itch::feed::replay(reader, books);
  std::cout << sink.quotes << " quotes, " << books.counts().orders_resting << " orders left\n";
}
```

On the made-up day of the [README](../README.md) this prints `100509 quotes, 12783 orders left`.

## Which messages do what

| Message | Effect |
|---|---|
| `A`, `F` | Add an order |
| `E`, `C` | Take executed shares off an order, and report a trade |
| `X` | Takes cancelled shares off an order |
| `D` | Removes an order |
| `U` | Removes an order and adds a new one with a new number. It goes to the back of the queue at its price |
| `P`, `Q`, `B` | Are reported as trades. The book doesn't change: a `P` is a trade against a hidden order, a `Q` is the result of an auction, and a `B` takes back an earlier trade |
| `S`, `H` | Say which part of the day it is and whether a stock is trading. The checks use this |

An order that has no shares left is removed.

## The checks

| Violation | When | What happens then |
|---|---|---|
| `unknown_order` | The message names an order that isn't in the book | Nothing else. An `E` or `C` isn't reported as a trade, and a `U` doesn't add its new order |
| `too_many_shares` | It takes off more shares than the order has left | The order is removed. The trade is reported as the message says |
| `wrong_stock` | Its stock isn't the order's | The order number decides, so the order changes in the book it is in |
| `duplicate_order` | It adds an order number that is already there | The first order stays |
| `crossed_book` | The best bid is above the best ask | The book stays as it is |

A violation never stops the replay. Each is written with the part of the day, the state of the stock, and whether it is *explained*. Only a crossed book can be explained. A book whose best bid equals its best ask is *locked*; that is counted, but isn't a violation.

At the end, `find_problem()` checks that the orders added, minus those removed, are exactly the ones in the books, and that the totals of every price level are right. If they aren't, `itch replay` exits with 1 and writes no summary.

### When a crossed book is explained

1. **Outside market hours**, or while the stock isn't trading, such as during a halt. A stock that never got a trading message counts as halted, as the specification says.
2. **While a cross is being printed.** After an auction the feed sends one `Q`, and a `C` for each displayed order that was filled. Some of those `C` messages can come after the `Q`, mixed with other messages. Until the last one, the book still shows orders that have already traded.

The second excuse only holds if the crossing was explained when the `Q` came. It ends when the book is uncrossed, when a new order itself crosses the book, or with the first order message for that stock more than 10 ms after the `Q`.

The specification sets no such limit: **the 10 ms is this project's own choice.** On 30 December 2019 the slowest cross during market hours was printed 1.2 ms after its `Q`. The price of the rule is that a lost execution can be reported up to 10 ms late, or later if the stock is quiet.

## Why this way

- **One hash table for all orders.** Order numbers are unique within a day, so the stocks can share it. It is a flat array of the project's own, because nearly every message needs a lookup and removing an order from a general hash map touches several places in memory. The price is memory: at least half of the array stays free.
- **Sorted price levels for each stock,** with the best price at the end, because most changes happen there. [architecture.md](architecture.md) compares both choices with the alternatives.
- **Slots that are used again.** The place of a removed order goes to a later one. Memory only grows when there are more orders, or more price levels, than ever before, and a test checks that.
- **A template for the sink,** so the calls can be inlined.

## Known limits

- The feed only shows displayed orders. Hidden orders appear when they trade, as `P`, and orders meant only for an auction never do.
- A `BookBuilder` is for one day. Order numbers and stock numbers start again the next day.
- `volume()` doesn't take off trades that are broken later.
- Operational halts (`h`) and market-wide halts (`W`) are decoded, but the checks only look at the stock's trading state (`H`).
- The queue at each price is kept in order, but the output only has the best bid and ask.
