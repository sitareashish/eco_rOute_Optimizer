#pragma once

#include <cassert>
#include <cstddef>
#include <memory>

#include "femto/order.hpp"

namespace femto {

// A pre-allocated pool of Orders with an O(1) free-list.
//
// Why it exists:
//   Calling new/malloc on the matching hot path is ~200ns of latency AND
//   variance (locks, page faults). This pool allocates once at startup, then
//   acquire/release is just pointer arithmetic (~5ns). All pages are also
//   pre-touched so the OS never surprises us with a page fault mid-match.
//
// Threading:
//   Not thread-safe. Designed for the single matcher thread.
class OrderPool {
public:
    explicit OrderPool(std::size_t capacity)
        : capacity_(capacity),
          storage_(new Order[capacity]) {
        // 1) Build the free-list: each slot's `next` points to the following slot.
        for (std::size_t i = 0; i + 1 < capacity_; ++i) {
            storage_[i].next = &storage_[i + 1];
        }
        storage_[capacity_ - 1].next = nullptr;
        free_head_ = &storage_[0];
        free_count_ = capacity_;

        // 2) Pre-touch every slot so the OS backs pages with physical RAM NOW,
        //    eliminating first-touch page faults from the hot path.
        for (std::size_t i = 0; i < capacity_; ++i) {
            storage_[i].order_id = 0;
        }
    }

    // Non-copyable, non-movable: the pool owns its storage.
    OrderPool(const OrderPool&)            = delete;
    OrderPool& operator=(const OrderPool&) = delete;

    // Grab one Order slot. Returns nullptr if the pool is exhausted.
    [[nodiscard]] Order* acquire() noexcept {
        if (free_head_ == nullptr) return nullptr;
        Order* o   = free_head_;
        free_head_ = o->next;
        --free_count_;

        // Zero-init the slot for the caller's convenience.
        o->order_id     = 0;
        o->price_ticks  = 0;
        o->ts_received  = 0;
        o->prev         = nullptr;
        o->next         = nullptr;
        o->parent_level = nullptr;
        o->qty          = 0;
        o->filled_qty   = 0;
        return o;
    }

    // Return a slot to the pool. UB if `o` did not come from this pool.
    void release(Order* o) noexcept {
        assert(o != nullptr);
        o->next    = free_head_;
        free_head_ = o;
        ++free_count_;
    }

    std::size_t capacity()   const noexcept { return capacity_; }
    std::size_t free_count() const noexcept { return free_count_; }
    std::size_t in_use()     const noexcept { return capacity_ - free_count_; }

private:
    std::size_t              capacity_;
    std::size_t              free_count_ = 0;
    std::unique_ptr<Order[]> storage_;
    Order*                   free_head_  = nullptr;
};

}  // namespace femto
