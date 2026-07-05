#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>

#include "femto/order.hpp"

namespace femto {

// A FIFO queue of Orders sharing the same price.
//
// Implementation: an INTRUSIVE doubly-linked list. The prev/next pointers
// live inside each Order (see order.hpp). This buys us:
//   1. Zero extra allocation per order (no list-node wrapper).
//   2. The list linkage sits in the same cache line as the Order itself.
//   3. O(1) unlink from anywhere given only an Order* -- no search.
//
// Invariants (checked in tests):
//   - order_count_ == number of nodes reachable from head_ via next.
//   - total_qty_   == sum of o->remaining_qty() for every o in the list.
//   - Every Order in the list has parent_level == this.
struct PriceLevel {
public:
    explicit PriceLevel(std::uint64_t price_ticks) noexcept
        : price_ticks_(price_ticks) {}

    // Non-copyable, non-movable: outside pointers reference our head/tail.
    PriceLevel(const PriceLevel&)            = delete;
    PriceLevel& operator=(const PriceLevel&) = delete;

    // Enqueue an Order at the back (FIFO tail).
    void push_back(Order* o) noexcept {
        assert(o != nullptr);
        assert(o->parent_level == nullptr);   // must not already be in a level
        o->prev         = tail_;
        o->next         = nullptr;
        o->parent_level = this;
        if (tail_ != nullptr) tail_->next = o;
        else                  head_       = o;
        tail_ = o;
        total_qty_ += o->remaining_qty();
        ++order_count_;
    }

    // Unlink an Order from anywhere in the list in O(1).
    void remove(Order* o) noexcept {
        assert(o != nullptr);
        assert(o->parent_level == this);
        if (o->prev != nullptr) o->prev->next = o->next;
        else                    head_         = o->next;
        if (o->next != nullptr) o->next->prev = o->prev;
        else                    tail_         = o->prev;
        total_qty_ -= o->remaining_qty();
        --order_count_;
        o->prev         = nullptr;
        o->next         = nullptr;
        o->parent_level = nullptr;
    }

    // Called by the matcher when the head order is partially filled.
    // The order stays in place; only the level's aggregate qty shrinks.
    void notify_fill(std::uint32_t qty_filled) noexcept {
        assert(qty_filled <= total_qty_);
        total_qty_ -= qty_filled;
    }

    Order*        head()        const noexcept { return head_; }
    Order*        tail()        const noexcept { return tail_; }
    bool          empty()       const noexcept { return head_ == nullptr; }
    std::size_t   order_count() const noexcept { return order_count_; }
    std::uint64_t total_qty()   const noexcept { return total_qty_; }
    std::uint64_t price_ticks() const noexcept { return price_ticks_; }

private:
    std::uint64_t price_ticks_;
    std::uint64_t total_qty_   = 0;
    std::size_t   order_count_ = 0;
    Order*        head_        = nullptr;
    Order*        tail_        = nullptr;
};

}  // namespace femto
