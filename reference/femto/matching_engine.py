"""matching_engine.py — Price-time priority matching for one OrderBook.

The MatchingEngine is intentionally separate from the OrderBook:
  - OrderBook is a pure state container (bids, asks, order index).
  - MatchingEngine is pure logic (walk opposite side, generate trades, rest
    residual).
Keeping them separate lets us test each independently and swap the matcher's
implementation later without touching the book.
"""

from dataclasses import dataclass, field
from typing import List, Optional

from femto.order import Order, OrderType, Side
from femto.order_book import OrderBook


@dataclass
class Trade:
    """A single match between an aggressor and a resting order."""
    aggressor_order_id: int
    resting_order_id: int
    price: int         # Aggressor pays the RESTING price
    qty: int
    timestamp: int     # When the match happened


@dataclass
class ExecutionReport:
    """Outcome of processing one incoming order."""
    order_id: int
    trades: List[Trade] = field(default_factory=list)
    filled_qty: int = 0
    remaining_qty: int = 0
    rested: bool = False               # residual placed in the book?
    rejected: bool = False             # order was rejected outright?
    reject_reason: Optional[str] = None


def _crosses(side: Side, incoming_price: int, resting_price: int, is_market: bool) -> bool:
    """Does an incoming order at incoming_price cross a resting order at resting_price?"""
    if is_market:
        return True
    if side is Side.BUY:
        return incoming_price >= resting_price
    return incoming_price <= resting_price


class MatchingEngine:
    """Price-time priority matcher for a single OrderBook."""

    def __init__(self, book: OrderBook):
        self.book = book

    # ---- public API --------------------------------------------------

    def submit(self, order: Order) -> ExecutionReport:
        """Process an incoming order. Returns an ExecutionReport.

        Mutates the book: matches consume resting liquidity, and residuals
        for LIMIT orders are added to the book as new resting orders.
        """
        opposite = self.book.asks if order.side is Side.BUY else self.book.bids
        is_market = order.order_type is OrderType.MARKET

        # FOK: check up front that we can fully fill; if not, reject.
        if order.order_type is OrderType.FOK:
            if not self._can_fully_fill(order, opposite, is_market):
                return ExecutionReport(
                    order_id=order.order_id,
                    trades=[],
                    filled_qty=0,
                    remaining_qty=order.qty,
                    rested=False,
                    rejected=True,
                    reject_reason="FOK: insufficient opposite liquidity",
                )

        trades: List[Trade] = []

        # Walk best-price-first on the opposite side.
        while order.remaining_qty > 0 and opposite:
            if order.side is Side.BUY:
                best_price, best_level = opposite.peekitem(0)      # lowest ask
            else:
                best_price, best_level = opposite.peekitem(-1)     # highest bid

            if not _crosses(order.side, order.price, best_price, is_market):
                break

            # FIFO consume within this level.
            while order.remaining_qty > 0 and not best_level.is_empty:
                resting = best_level.peek_front()
                fill_qty = min(order.remaining_qty, resting.remaining_qty)

                trades.append(Trade(
                    aggressor_order_id=order.order_id,
                    resting_order_id=resting.order_id,
                    price=resting.price,          # aggressor pays resting price
                    qty=fill_qty,
                    timestamp=order.timestamp,
                ))

                order.filled_qty += fill_qty
                resting.filled_qty += fill_qty
                best_level.record_fill(fill_qty)

                if resting.is_filled:
                    best_level.pop_front()
                    self.book.order_index.pop(resting.order_id, None)

            if best_level.is_empty:
                del opposite[best_price]

        # Handle residual based on order type.
        rested = False
        if order.remaining_qty > 0:
            if order.order_type is OrderType.LIMIT:
                self.book.add_resting_order(order)
                rested = True
            # MARKET, IOC, FOK: drop the leftover, don't rest.

        return ExecutionReport(
            order_id=order.order_id,
            trades=trades,
            filled_qty=order.filled_qty,
            remaining_qty=order.remaining_qty,
            rested=rested,
            rejected=False,
        )

    def cancel(self, order_id: int) -> Optional[Order]:
        """Cancel a resting order. Thin passthrough to the book."""
        return self.book.cancel(order_id)

    # ---- internal ----------------------------------------------------

    def _can_fully_fill(self, order: Order, opposite, is_market: bool) -> bool:
        """Simulate: could `order` be fully filled against the opposite side right now?

        Used only for FOK. Does not mutate anything.
        """
        remaining = order.qty

        if order.side is Side.BUY:
            price_iter = opposite.keys()                     # ascending: lowest ask first
        else:
            price_iter = reversed(opposite.keys())           # descending: highest bid first

        for price in price_iter:
            if not _crosses(order.side, order.price, price, is_market):
                break
            remaining -= opposite[price].total_qty
            if remaining <= 0:
                return True
        return remaining <= 0
