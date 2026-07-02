"""Tests for the Order dataclass."""

from femto.order import Order, Side, OrderType


def test_order_creation():
    o = Order(order_id=1, side=Side.BUY, price=10025, qty=100, timestamp=1000)
    assert o.order_id == 1
    assert o.side == Side.BUY
    assert o.price == 10025
    assert o.qty == 100
    assert o.filled_qty == 0
    assert o.remaining_qty == 100
    assert not o.is_filled
    assert o.order_type == OrderType.LIMIT


def test_partial_fill():
    o = Order(order_id=2, side=Side.SELL, price=10050, qty=100, timestamp=2000)
    o.filled_qty = 30
    assert o.remaining_qty == 70
    assert not o.is_filled

    o.filled_qty = 100
    assert o.remaining_qty == 0
    assert o.is_filled


def test_side_opposite():
    assert Side.BUY.opposite == Side.SELL
    assert Side.SELL.opposite == Side.BUY


def test_order_repr():
    o = Order(order_id=99, side=Side.BUY, price=10025, qty=50, timestamp=5000)
    s = repr(o)
    assert "99" in s
    assert "BUY" in s
    assert "50" in s