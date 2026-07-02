"""price_level.py — A FIFO queue of orders at a single price.

A PriceLevel is the *time* half of price-time priority:
  - Orders at the same price are matched in strict arrival order.
  - The oldest resting order (front of the queue) always matches first.
"""

from collections import deque
from typing import Deque, Iterator, Optional

from femto.order import Order


class PriceLevel:
    """
    All orders resting at a single price, in FIFO arrival order.

    Invariants:
      - _orders[0] is the oldest (matches first).
      - _orders[-1] is the newest (matches last).
      - total_qty always equals sum(o.remaining_qty for o in _orders).
    """

    def __init__(self, price: int):
        self.price: int = price
        self._orders: Deque[Order] = deque()
        self.total_qty: int = 0

    def append(self, order: Order) -> None:
        """Add a new order to the back of the queue (newest arrivals last)."""
        self._orders.append(order)
        self.total_qty += order.remaining_qty

    def peek_front(self) -> Optional[Order]:
        """Return the oldest resting order without removing it. None if empty."""
        return self._orders[0] if self._orders else None

    def pop_front(self) -> Order:
        """Remove and return the oldest resting order."""
        order = self._orders.popleft()
        self.total_qty -= order.remaining_qty
        return order

    def remove(self, order: Order) -> bool:
        """Cancel a specific order. Returns True if found and removed.

        O(n) in Python reference; the C++ version uses an intrusive linked
        list for O(1) removal via a back-pointer inside the Order struct.
        """
        try:
            self._orders.remove(order)
            self.total_qty -= order.remaining_qty
            return True
        except ValueError:
            return False

    def record_fill(self, fill_qty: int) -> None:
        """Called by the matcher after a partial fill on the front order.

        The Order object's filled_qty is mutated by the caller; this method
        only updates our running total.
        """
        self.total_qty -= fill_qty

    @property
    def is_empty(self) -> bool:
        return len(self._orders) == 0

    @property
    def order_count(self) -> int:
        return len(self._orders)

    def __iter__(self) -> Iterator[Order]:
        return iter(self._orders)

    def __len__(self) -> int:
        return len(self._orders)

    def __repr__(self) -> str:
        return (
            f"PriceLevel(price={self.price}, "
            f"orders={self.order_count}, total_qty={self.total_qty})"
        )
