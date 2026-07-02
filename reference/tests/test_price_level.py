"""Tests for the PriceLevel FIFO queue."""

import pytest

from femto.order import Order, Side
from femto.price_level import PriceLevel


def make_order(order_id: int, qty: int, timestamp: int, side: Side = Side.BUY) -> Order:
    return Order(order_id=order_id, side=side, price=10000, qty=qty, timestamp=timestamp)


def test_empty_level():
    lvl = PriceLevel(price=10000)
    assert lvl.is_empty
    assert lvl.order_count == 0
    assert lvl.total_qty == 0
    assert lvl.peek_front() is None


def test_append_preserves_order():
    lvl = PriceLevel(price=10000)
    a = make_order(1, 10, 1000)
    b = make_order(2, 5, 2000)
    c = make_order(3, 20, 3000)

    lvl.append(a)
    lvl.append(b)
    lvl.append(c)

    assert lvl.order_count == 3
    assert lvl.total_qty == 35
    assert list(lvl) == [a, b, c]
    assert lvl.peek_front() is a  # oldest is front


def test_pop_front_is_fifo():
    lvl = PriceLevel(price=10000)
    a = make_order(1, 10, 1000)
    b = make_order(2, 5, 2000)
    lvl.append(a)
    lvl.append(b)

    first = lvl.pop_front()
    assert first is a  # oldest came out first
    assert lvl.total_qty == 5
    assert lvl.order_count == 1

    second = lvl.pop_front()
    assert second is b
    assert lvl.is_empty


def test_remove_by_identity():
    lvl = PriceLevel(price=10000)
    a = make_order(1, 10, 1000)
    b = make_order(2, 5, 2000)
    c = make_order(3, 20, 3000)
    lvl.append(a)
    lvl.append(b)
    lvl.append(c)

    # Cancel the middle one
    assert lvl.remove(b) is True
    assert lvl.order_count == 2
    assert lvl.total_qty == 30  # 10 + 20, b's 5 is gone
    assert list(lvl) == [a, c]  # order preserved for the rest


def test_remove_missing_returns_false():
    lvl = PriceLevel(price=10000)
    a = make_order(1, 10, 1000)
    ghost = make_order(999, 5, 5000)
    lvl.append(a)

    assert lvl.remove(ghost) is False
    assert lvl.order_count == 1
    assert lvl.total_qty == 10


def test_record_fill_updates_total():
    lvl = PriceLevel(price=10000)
    a = make_order(1, 10, 1000)
    lvl.append(a)

    # Simulate matcher: partial fill of 3 units on order a
    a.filled_qty = 3
    lvl.record_fill(3)

    assert lvl.total_qty == 7
    assert a.remaining_qty == 7
    # a is still at the front until fully filled
    assert lvl.peek_front() is a


def test_total_qty_stays_consistent_across_operations():
    lvl = PriceLevel(price=10000)
    orders = [make_order(i, i * 10, i * 1000) for i in range(1, 6)]
    for o in orders:
        lvl.append(o)

    expected_total = sum(o.qty for o in orders)
    assert lvl.total_qty == expected_total

    # Cancel one, fill part of another, pop one
    lvl.remove(orders[2])              # remove qty=30
    orders[0].filled_qty = 5
    lvl.record_fill(5)                  # partial fill qty=5
    popped = lvl.pop_front()            # pop qty=(10-5)=5 remaining

    # Manually recompute what total_qty should be
    manual_total = sum(o.remaining_qty for o in lvl)
    assert lvl.total_qty == manual_total


def test_repr_is_informative():
    lvl = PriceLevel(price=10025)
    lvl.append(make_order(1, 10, 1000))
    s = repr(lvl)
    assert "10025" in s
    assert "1" in s  # order count
    assert "10" in s  # total qty
