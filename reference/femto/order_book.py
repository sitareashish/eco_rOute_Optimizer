"""order_book.py — Bids and asks side-by-side, plus O(1) cancel by order ID.

The OrderBook holds the *state* of the market for one instrument. It does not
do matching — that lives in matching_engine.py. Keeping state and matching
separate makes both easier to reason about and test.
"""

from typing import Dict, Optional, Tuple

from sortedcontainers import SortedDict

from femto.order import Order, Side
from femto.price_level import PriceLevel


class OrderBook:
    """
    Two-sided limit order book for a single instrument.

    Data structures:
      bids:        SortedDict[price -> PriceLevel]
                   Best bid = HIGHEST price = last key.
      asks:        SortedDict[price -> PriceLevel]
                   Best ask = LOWEST price = first key.
      order_index: dict[order_id -> Order] for O(1) cancel lookup.

    Invariants:
      - Every Order in a PriceLevel is also in order_index.
      - Every Order in order_index sits in exactly one PriceLevel.
      - A PriceLevel exists in bids/asks only if it holds >=1 order.
    """

    def __init__(self, instrument_id: int = 0):
        self.instrument_id: int = instrument_id
        self.bids: SortedDict[int, PriceLevel] = SortedDict()
        self.asks: SortedDict[int, PriceLevel] = SortedDict()
        self.order_index: Dict[int, Order] = {}

    # ---- side helpers ------------------------------------------------

    def _levels_for(self, side: Side) -> SortedDict:
        return self.bids if side is Side.BUY else self.asks

    # ---- mutations ---------------------------------------------------

    def add_resting_order(self, order: Order) -> None:
        """Insert an order into the book as resting liquidity.

        Assumes the matcher (Part 4) has already exhausted any crossing
        against the opposite side.
        """
        if order.order_id in self.order_index:
            raise ValueError(f"Duplicate order_id: {order.order_id}")

        levels = self._levels_for(order.side)
        level = levels.get(order.price)
        if level is None:
            level = PriceLevel(order.price)
            levels[order.price] = level
        level.append(order)
        self.order_index[order.order_id] = order

    def cancel(self, order_id: int) -> Optional[Order]:
        """Remove an order from the book by ID. Returns the canceled Order or None.

        This is the O(1) fast path that dominates real-world traffic (~95%
        of orders are cancelled before they fill).
        """
        order = self.order_index.pop(order_id, None)
        if order is None:
            return None

        levels = self._levels_for(order.side)
        level = levels.get(order.price)
        if level is not None:
            level.remove(order)
            if level.is_empty:
                del levels[order.price]
        return order

    # ---- best-price accessors ---------------------------------------

    def best_bid(self) -> Optional[PriceLevel]:
        if not self.bids:
            return None
        _, lvl = self.bids.peekitem(-1)   # highest key
        return lvl

    def best_ask(self) -> Optional[PriceLevel]:
        if not self.asks:
            return None
        _, lvl = self.asks.peekitem(0)    # lowest key
        return lvl

    def best_bid_price(self) -> Optional[int]:
        lvl = self.best_bid()
        return lvl.price if lvl else None

    def best_ask_price(self) -> Optional[int]:
        lvl = self.best_ask()
        return lvl.price if lvl else None

    def spread(self) -> Optional[int]:
        bid = self.best_bid_price()
        ask = self.best_ask_price()
        if bid is None or ask is None:
            return None
        return ask - bid

    # ---- introspection ----------------------------------------------

    def top_of_book(self) -> Tuple[Optional[int], Optional[int]]:
        """(best_bid_price, best_ask_price). Either or both may be None."""
        return self.best_bid_price(), self.best_ask_price()

    def total_orders(self) -> int:
        return len(self.order_index)

    def depth(self, side: Side, n_levels: int = 10):
        """Return the top N levels on one side as [(price, total_qty), ...].

        Bids are returned high-to-low, asks low-to-high.
        """
        levels = self._levels_for(side)
        if side is Side.BUY:
            keys = list(reversed(levels.keys()))[:n_levels]
        else:
            keys = list(levels.keys())[:n_levels]
        return [(p, levels[p].total_qty) for p in keys]

    def __repr__(self) -> str:
        return (
            f"OrderBook(instrument={self.instrument_id}, "
            f"orders={self.total_orders()}, "
            f"best_bid={self.best_bid_price()}, "
            f"best_ask={self.best_ask_price()})"
        )
