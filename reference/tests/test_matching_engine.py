"""Tests for the MatchingEngine."""

import pytest

from femto.order import Order, OrderType, Side
from femto.order_book import OrderBook
from femto.matching_engine import MatchingEngine, Trade


_ts_counter = [0]


def next_ts() -> int:
    _ts_counter[0] += 1
    return _ts_counter[0]


def mk(order_id, side, price, qty, order_type=OrderType.LIMIT):
    return Order(
        order_id=order_id, side=side, price=price, qty=qty,
        timestamp=next_ts(), order_type=order_type,
    )


# --- basic crossings ---------------------------------------------------

def test_no_cross_rests_in_book():
    book = OrderBook()
    eng = MatchingEngine(book)
    # Ask at 10010, buyer at 10000 — no cross
    eng.submit(mk(1, Side.SELL, 10010, 5))
    report = eng.submit(mk(2, Side.BUY, 10000, 5))

    assert report.trades == []
    assert report.rested is True
    assert book.best_bid_price() == 10000
    assert book.best_ask_price() == 10010


def test_exact_price_cross_full_fill():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))
    report = eng.submit(mk(2, Side.BUY, 10000, 5))

    assert len(report.trades) == 1
    t = report.trades[0]
    assert t.aggressor_order_id == 2
    assert t.resting_order_id == 1
    assert t.price == 10000
    assert t.qty == 5

    assert report.filled_qty == 5
    assert report.remaining_qty == 0
    assert report.rested is False
    assert book.best_bid_price() is None
    assert book.best_ask_price() is None


def test_aggressor_pays_resting_price():
    """Aggressor bidding 10050 into a resting ask at 10000 prints at 10000."""
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 10))
    report = eng.submit(mk(2, Side.BUY, 10050, 10))

    assert len(report.trades) == 1
    assert report.trades[0].price == 10000  # resting price wins


def test_partial_fill_aggressor_rests_residual():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))
    report = eng.submit(mk(2, Side.BUY, 10000, 10))

    assert len(report.trades) == 1
    assert report.trades[0].qty == 5
    assert report.filled_qty == 5
    assert report.remaining_qty == 5
    assert report.rested is True
    assert book.best_bid_price() == 10000  # residual now resting on the bid side
    assert book.best_ask_price() is None


def test_partial_fill_resting_side_survives():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 10))
    report = eng.submit(mk(2, Side.BUY, 10000, 4))

    assert len(report.trades) == 1
    assert report.trades[0].qty == 4
    assert report.rested is False
    # Resting ask still there with 6 left
    lvl = book.best_ask()
    assert lvl.order_count == 1
    assert lvl.peek_front().remaining_qty == 6


# --- price-time priority ----------------------------------------------

def test_fifo_within_level():
    """Two resting asks at 10000, an aggressive buy of 8 fills the older one first."""
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))   # older
    eng.submit(mk(2, Side.SELL, 10000, 10))  # newer
    report = eng.submit(mk(3, Side.BUY, 10000, 8))

    assert len(report.trades) == 2
    assert report.trades[0].resting_order_id == 1  # older filled first
    assert report.trades[0].qty == 5
    assert report.trades[1].resting_order_id == 2
    assert report.trades[1].qty == 3


def test_price_priority_across_levels():
    """Two ask levels; buyer sweeps best (lowest) first, then next."""
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10010, 5))   # higher ask
    eng.submit(mk(2, Side.SELL, 10000, 5))   # lower ask (best)
    report = eng.submit(mk(3, Side.BUY, 10020, 8))

    assert len(report.trades) == 2
    assert report.trades[0].price == 10000  # best ask first
    assert report.trades[0].qty == 5
    assert report.trades[1].price == 10010
    assert report.trades[1].qty == 3


# --- MARKET orders ----------------------------------------------------

def test_market_buy_sweeps_asks():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 3))
    eng.submit(mk(2, Side.SELL, 10010, 4))
    eng.submit(mk(3, Side.SELL, 10020, 5))

    report = eng.submit(mk(4, Side.BUY, 0, 10, order_type=OrderType.MARKET))

    assert len(report.trades) == 3
    assert report.filled_qty == 10
    assert report.remaining_qty == 0
    assert report.rested is False


def test_market_order_does_not_rest():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 3))
    # Buyer wants 10, only 3 available; residual 7 must be dropped
    report = eng.submit(mk(2, Side.BUY, 0, 10, order_type=OrderType.MARKET))

    assert report.filled_qty == 3
    assert report.remaining_qty == 7
    assert report.rested is False
    assert book.best_bid_price() is None  # no residual sat down


def test_market_order_empty_book_does_nothing():
    book = OrderBook()
    eng = MatchingEngine(book)
    report = eng.submit(mk(1, Side.BUY, 0, 10, order_type=OrderType.MARKET))

    assert report.trades == []
    assert report.filled_qty == 0
    assert report.remaining_qty == 10
    assert report.rested is False


# --- IOC --------------------------------------------------------------

def test_ioc_fills_what_it_can_and_drops_rest():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 3))
    report = eng.submit(mk(2, Side.BUY, 10000, 10, order_type=OrderType.IOC))

    assert report.filled_qty == 3
    assert report.remaining_qty == 7
    assert report.rested is False
    assert book.best_bid_price() is None


def test_ioc_no_cross_does_nothing():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10010, 5))
    report = eng.submit(mk(2, Side.BUY, 10000, 5, order_type=OrderType.IOC))

    assert report.trades == []
    assert report.remaining_qty == 5
    assert report.rested is False
    assert book.best_bid_price() is None


# --- FOK --------------------------------------------------------------

def test_fok_fully_fillable_matches():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))
    eng.submit(mk(2, Side.SELL, 10005, 5))
    report = eng.submit(mk(3, Side.BUY, 10010, 10, order_type=OrderType.FOK))

    assert report.rejected is False
    assert report.filled_qty == 10
    assert len(report.trades) == 2


def test_fok_insufficient_liquidity_rejected():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))
    report = eng.submit(mk(2, Side.BUY, 10010, 10, order_type=OrderType.FOK))

    assert report.rejected is True
    assert report.filled_qty == 0
    assert report.trades == []
    # No side-effect: resting ask still there
    assert book.best_ask_price() == 10000
    assert book.best_ask().peek_front().remaining_qty == 5


def test_fok_price_limits_liquidity_rejected():
    """Enough total volume exists, but the FOK price limit excludes some — still reject."""
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))
    eng.submit(mk(2, Side.SELL, 10020, 10))
    # FOK BUY at 10010 can only reach the 5 at 10000; needs 10.
    report = eng.submit(mk(3, Side.BUY, 10010, 10, order_type=OrderType.FOK))

    assert report.rejected is True
    assert book.best_ask_price() == 10000  # untouched


# --- Cancel between orders --------------------------------------------

def test_cancel_removes_from_matching():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))
    eng.submit(mk(2, Side.SELL, 10000, 5))

    eng.cancel(1)  # cancel the older ask

    # Now a buy for 5 should fill against order 2 (which became the front)
    report = eng.submit(mk(3, Side.BUY, 10000, 5))
    assert len(report.trades) == 1
    assert report.trades[0].resting_order_id == 2


# --- Bookkeeping invariants ------------------------------------------

def test_order_index_stays_consistent_after_full_fill():
    book = OrderBook()
    eng = MatchingEngine(book)
    eng.submit(mk(1, Side.SELL, 10000, 5))
    eng.submit(mk(2, Side.BUY, 10000, 5))

    # After full match on both sides, nothing should remain
    assert book.total_orders() == 0
    assert len(book.bids) == 0
    assert len(book.asks) == 0


def test_full_market_scenario():
    """A realistic sequence: build a book, sweep it, cancel, rebuild."""
    book = OrderBook()
    eng = MatchingEngine(book)

    # Build initial book
    eng.submit(mk(1, Side.BUY,  9990,  100))
    eng.submit(mk(2, Side.BUY,  9995,   50))
    eng.submit(mk(3, Side.BUY, 10000,   75))
    eng.submit(mk(4, Side.SELL, 10005,  60))
    eng.submit(mk(5, Side.SELL, 10010,  40))

    assert book.top_of_book() == (10000, 10005)

    # Big aggressive buy sweeps both ask levels
    report = eng.submit(mk(6, Side.BUY, 10015, 90))
    assert report.filled_qty == 90       # 60 @10005 + 30 @10010
    assert report.remaining_qty == 0
    assert len(report.trades) == 2
    assert report.trades[0].price == 10005
    assert report.trades[1].price == 10010
    # Ask side now has just 10 left at 10010
    assert book.best_ask_price() == 10010
    assert book.best_ask().total_qty == 10

    # Cancel the top bid
    eng.cancel(3)
    assert book.best_bid_price() == 9995
