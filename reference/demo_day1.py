"""Day 1 finale demo — watch a mini market play out."""

from femto.order import Order, OrderType, Side
from femto.order_book import OrderBook
from femto.matching_engine import MatchingEngine

book = OrderBook()
eng = MatchingEngine(book)


def submit(oid, side, price, qty, otype=OrderType.LIMIT):
    r = eng.submit(Order(oid, side, price, qty, oid, otype))
    for t in r.trades:
        print(f"  TRADE  #{t.aggressor_order_id} ↔ #{t.resting_order_id}  "
              f"{t.qty}@{t.price/100:.2f}")
    if r.rejected:
        print(f"  REJECTED  reason={r.reject_reason}")
    print(f"  BOOK   bid={book.best_bid_price()}  "
          f"ask={book.best_ask_price()}  spread={book.spread()}")
    print()
    return r


print("--- market opens ---\n")

print("[1] Market maker posts a bid at 100.00 x 50")
submit(1, Side.BUY, 10000, 50)

print("[2] Market maker posts an ask at 100.05 x 40")
submit(2, Side.SELL, 10005, 40)

print("[3] Retail trader lifts the ask (buys 25 at 100.05)")
submit(3, Side.BUY, 10005, 25)

print("[4] Aggressive seller crosses — sells 60 at market")
submit(4, Side.SELL, 0, 60, otype=OrderType.MARKET)

print("[5] New bid steps up to 99.95 x 30")
submit(5, Side.BUY, 9995, 30)

print("[6] Someone tries a FOK to buy 100 at 100.10 (too big — will be rejected)")
submit(6, Side.BUY, 10010, 100, otype=OrderType.FOK)

print("--- final book ---")
print(f"Bids: {book.depth(Side.BUY)}")
print(f"Asks: {book.depth(Side.SELL)}")
