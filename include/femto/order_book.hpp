#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>

#include "femto/order.hpp"
#include "femto/order_pool.hpp"
#include "femto/price_level.hpp"

namespace femto {

// The limit order book. Two sorted structures for bid/ask levels plus a
// hash index from order_id -> Order* for O(1) cancel.
//
// This class ONLY manages the book: add, cancel, modify, query. It does NOT
// match -- Day 6 adds the MatchingEngine that consumes/produces from here.
//
// Invariants:
//   1. Every Order* reachable from bids_/asks_ is also in order_index_.
//   2. Every Order in order_index_ has non-null parent_level, and belongs to
//      the level whose price_ticks equals order->price_ticks.
//   3. bids_/asks_ never contain empty PriceLevels.
//   4. total_order_count() == order_index_.size().
class OrderBook {
public:
    // Bids: descending, so begin() is the highest (best) bid.
    using BidMap = std::map<std::uint64_t, std::unique_ptr<PriceLevel>,
                            std::greater<std::uint64_t>>;
    // Asks: ascending, so begin() is the lowest (best) ask.
    using AskMap = std::map<std::uint64_t, std::unique_ptr<PriceLevel>>;

    explicit OrderBook(OrderPool& pool) noexcept : pool_(&pool) {}

    OrderBook(const OrderBook&)            = delete;
    OrderBook& operator=(const OrderBook&) = delete;

    // Add a resting limit order. Does NOT match. Returns the Order* on
    // success, nullptr if the pool is exhausted.
    Order* add_limit_order(std::uint64_t order_id, Side side,
                           std::uint64_t price_ticks, std::uint32_t qty,
                           std::uint64_t ts_received) {
        assert(order_index_.find(order_id) == order_index_.end());
        Order* o = pool_->acquire();
        if (o == nullptr) return nullptr;
        o->order_id     = order_id;
        o->side         = side;
        o->price_ticks  = price_ticks;
        o->qty          = qty;
        o->filled_qty   = 0;
        o->ts_received  = ts_received;
        o->order_type   = OrderType::LIMIT;
        // prev/next/parent_level are already null (pool zeroes the slot).

        PriceLevel* lvl = find_or_create_level(side, price_ticks);
        lvl->push_back(o);
        order_index_.emplace(order_id, o);
        return o;
    }

    // Cancel by ID. Returns true if found and removed.
    bool cancel(std::uint64_t order_id) {
        auto it = order_index_.find(order_id);
        if (it == order_index_.end()) return false;
        Order*        o    = it->second;
        PriceLevel*   lvl  = o->parent_level;
        Side          side = o->side;
        std::uint64_t p    = lvl->price_ticks();
        lvl->remove(o);
        order_index_.erase(it);
        pool_->release(o);
        if (lvl->empty()) erase_level(side, p);
        return true;
    }

    // Modify: decrease-only preserves time priority. Increase (or dropping
    // below filled_qty) is rejected.
    bool modify_qty(std::uint64_t order_id, std::uint32_t new_qty) {
        auto it = order_index_.find(order_id);
        if (it == order_index_.end()) return false;
        Order* o = it->second;
        if (new_qty <= o->filled_qty) return false;
        const std::uint32_t rem_before = o->remaining_qty();
        const std::uint32_t rem_after  = new_qty - o->filled_qty;
        if (rem_after >= rem_before) return false;
        o->qty = new_qty;
        // The level's total_qty shrinks by the same delta -- reuse notify_fill.
        o->parent_level->notify_fill(rem_before - rem_after);
        return true;
    }

    // Best-price queries.
    std::optional<std::uint64_t> best_bid_price() const noexcept {
        if (bids_.empty()) return std::nullopt;
        return bids_.begin()->first;
    }
    std::optional<std::uint64_t> best_ask_price() const noexcept {
        if (asks_.empty()) return std::nullopt;
        return asks_.begin()->first;
    }
    const PriceLevel* best_bid_level() const noexcept {
        return bids_.empty() ? nullptr : bids_.begin()->second.get();
    }
    const PriceLevel* best_ask_level() const noexcept {
        return asks_.empty() ? nullptr : asks_.begin()->second.get();
    }

    // Depth in shares at a specific price. 0 if the level doesn't exist.
    std::uint64_t depth_at(Side side, std::uint64_t price_ticks) const noexcept {
        if (side == Side::BUY) {
            auto it = bids_.find(price_ticks);
            return it == bids_.end() ? 0 : it->second->total_qty();
        }
        auto it = asks_.find(price_ticks);
        return it == asks_.end() ? 0 : it->second->total_qty();
    }

    // Spread in ticks; nullopt if either side is empty.
    std::optional<std::uint64_t> spread_ticks() const noexcept {
        auto b = best_bid_price();
        auto a = best_ask_price();
        if (!b || !a) return std::nullopt;
        return *a - *b;
    }

    // Read-only lookup of an order by ID.
    const Order* find_order(std::uint64_t order_id) const noexcept {
        auto it = order_index_.find(order_id);
        return it == order_index_.end() ? nullptr : it->second;
    }

    std::size_t bid_level_count()   const noexcept { return bids_.size(); }
    std::size_t ask_level_count()   const noexcept { return asks_.size(); }
    std::size_t total_order_count() const noexcept { return order_index_.size(); }

private:
    PriceLevel* find_or_create_level(Side side, std::uint64_t price_ticks) {
        if (side == Side::BUY) {
            auto it = bids_.find(price_ticks);
            if (it != bids_.end()) return it->second.get();
            auto [ins, ok] = bids_.emplace(
                price_ticks, std::make_unique<PriceLevel>(price_ticks));
            return ins->second.get();
        }
        auto it = asks_.find(price_ticks);
        if (it != asks_.end()) return it->second.get();
        auto [ins, ok] = asks_.emplace(
            price_ticks, std::make_unique<PriceLevel>(price_ticks));
        return ins->second.get();
    }

    void erase_level(Side side, std::uint64_t price_ticks) noexcept {
        if (side == Side::BUY) bids_.erase(price_ticks);
        else                   asks_.erase(price_ticks);
    }

    OrderPool*                                pool_;
    BidMap                                    bids_;
    AskMap                                    asks_;
    std::unordered_map<std::uint64_t, Order*> order_index_;
};

}  // namespace femto
