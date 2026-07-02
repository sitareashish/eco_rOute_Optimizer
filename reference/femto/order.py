"""order.py — The atomic unit of Femto."""

from dataclasses import dataclass
from enum import Enum


class Side(Enum):
    BUY = "BUY"
    SELL = "SELL"

    @property
    def opposite(self):
        return Side.SELL if self is Side.BUY else Side.BUY


class OrderType(Enum):
    LIMIT = "LIMIT"
    MARKET = "MARKET"
    IOC = "IOC"
    FOK = "FOK"


@dataclass
class Order:
    order_id: int
    side: Side
    price: int
    qty: int
    timestamp: int
    order_type: OrderType = OrderType.LIMIT
    filled_qty: int = 0

    @property
    def remaining_qty(self):
        return self.qty - self.filled_qty

    @property
    def is_filled(self):
        return self.filled_qty >= self.qty

    def __repr__(self):
        return (
            f"Order(id={self.order_id}, {self.side.value} "
            f"{self.remaining_qty}@{self.price}, t={self.timestamp}, "
            f"type={self.order_type.value})"
        )