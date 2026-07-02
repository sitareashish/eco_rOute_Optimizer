"""Tests for the OrderBook."""

import pytest

from femto.order import Order, Side
from femto.order_book import OrderBook


def mk(order_id, side, price, qty, ts):
    return Order(order_id=order_id, side=side, price=price, qty=qty, timestamp=ts)


def test_empty_book():
    book = OrderBook()
    assert book.best_bid() is None
    assert book.best_ask() is None
    assert book.best_bid_price() is None
    assert book.best_ask_price() is None
    assert book.spread() is None
    assert book.total_orders() == 0


def test_single_bid():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY, 10000, 10, 1000))
    assert book.best_bid_price() == 10000
    assert book.best_ask_price() is None
    assert book.total_orders() == 1


def test_single_ask():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.SELL, 10050, 10, 1000))
    assert book.best_ask_price() == 10050
    assert book.best_bid_price() is None


def test_multiple_bids_best_is_highest():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY, 9990, 10, 1000))
    book.add_resting_order(mk(2, Side.BUY, 10005, 5, 2000))   # highest
    book.add_resting_order(mk(3, Side.BUY, 10000, 20, 3000))
    assert book.best_bid_price() == 10005


def test_multiple_asks_best_is_lowest():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.SELL, 10060, 10, 1000))
    book.add_resting_order(mk(2, Side.SELL, 10050, 5, 2000))  # lowest
    book.add_resting_order(mk(3, Side.SELL, 10070, 20, 3000))
    assert book.best_ask_price() == 10050


def test_same_price_orders_fifo_at_level():
    book = OrderBook()
    a = mk(1, Side.BUY, 10000, 10, 1000)
    b = mk(2, Side.BUY, 10000, 5, 2000)
    c = mk(3, Side.BUY, 10000, 20, 3000)
    book.add_resting_order(a)
    book.add_resting_order(b)
    book.add_resting_order(c)

    lvl = book.best_bid()
    assert lvl.order_count == 3
    assert lvl.total_qty == 35
    assert lvl.peek_front() is a  # oldest first


def test_spread():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY, 9995, 10, 1000))
    book.add_resting_order(mk(2, Side.SELL, 10005, 5, 2000))
    assert book.spread() == 10


def test_top_of_book():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY, 9995, 10, 1000))
    book.add_resting_order(mk(2, Side.SELL, 10005, 5, 2000))
    assert book.top_of_book() == (9995, 10005)


def test_cancel_removes_from_index_and_level():
    book = OrderBook()
    a = mk(1, Side.BUY, 10000, 10, 1000)
    book.add_resting_order(a)
    assert book.total_orders() == 1

    canceled = book.cancel(1)
    assert canceled is a
    assert book.total_orders() == 0
    assert book.best_bid_price() is None


def test_cancel_removes_empty_level():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY, 10000, 10, 1000))
    book.cancel(1)
    assert 10000 not in book.bids  # empty level pruned


def test_cancel_keeps_level_if_orders_remain():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY, 10000, 10, 1000))
    book.add_resting_order(mk(2, Side.BUY, 10000, 5, 2000))
    book.cancel(1)

    lvl = book.best_bid()
    assert lvl.order_count == 1
    assert lvl.peek_front().order_id == 2


def test_cancel_nonexistent_returns_none():
    book = OrderBook()
    assert book.cancel(999) is None


def test_duplicate_order_id_raises():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY, 10000, 10, 1000))
    with pytest.raises(ValueError):
        book.add_resting_order(mk(1, Side.SELL, 10050, 5, 2000))


def test_depth_bids_high_to_low():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.BUY,  9990, 10, 1000))
    book.add_resting_order(mk(2, Side.BUY, 10000, 20, 2000))
    book.add_resting_order(mk(3, Side.BUY, 10005,  5, 3000))
    book.add_resting_order(mk(4, Side.BUY, 10000, 15, 4000))

    depth = book.depth(Side.BUY, n_levels=3)
    assert depth == [(10005, 5), (10000, 35), (9990, 10)]


def test_depth_asks_low_to_high():
    book = OrderBook()
    book.add_resting_order(mk(1, Side.SELL, 10020, 10, 1000))
    book.add_resting_order(mk(2, Side.SELL, 10010, 20, 2000))
    book.add_resting_order(mk(3, Side.SELL, 10030,  5, 3000))

    depth = book.depth(Side.SELL, n_levels=3)
    assert depth == [(10010, 20), (10020, 10), (10030, 5)]


def test_two_sided_book_full_scenario():
    book = OrderBook()
    # Build a realistic-looking book
    book.add_resting_order(mk(1, Side.BUY,  9990, 100, 1000))
    book.add_resting_order(mk(2, Side.BUY,  9995,  50, 2000))
    book.add_resting_order(mk(3, Side.BUY, 10000,  75, 3000))
    book.add_resting_order(mk(4, Side.SELL, 10005, 60, 4000))
    book.add_resting_order(mk(5, Side.SELL, 10010, 40, 5000))
    book.add_resting_order(mk(6, Side.SELL, 10020, 30, 6000))

    assert book.top_of_book() == (10000, 10005)
    assert book.spread() == 5
    assert book.total_orders() == 6

    # Cancel the best bid
    book.cancel(3)
    assert book.top_of_book() == (9995, 10005)
    assert book.spread() == 10
