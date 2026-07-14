#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "femto/order.hpp"
#include "femto/order_book.hpp"
#include "femto/price_level.hpp"

namespace femto {

// A single execution between an incoming aggressor and a resting maker.
// The execution price is ALWAYS the resting order's price (price improvement
// accrues to the aggressor).
struct Trade {
    std::uint64_t aggressor_id;
    std::uint64_t resting_id;
    std::uint64_t price_ticks;
    std::uint32_t qty;
    Side          aggressor_side;
    std::uint64_t ts;
};

// Drives execution against an OrderBook using price-time priority.
//
// It does NOT own the book; it orchestrates the primitives built on Days 3-5:
//   best_*_level() (price priority), head() (time priority), cancel()
//   (full fill + pool release), notify_fill() (partial fill), and
//   add_limit_order() (rest the residual).
class MatchingEngine {
public:
    struct Result {
        std::uint32_t filled_qty    = 0;
        std::uint32_t trade_count   = 0;
        bool          rested        = false;
        Order*        resting_order = nullptr;
    };

    explicit MatchingEngine(OrderBook& book) noexcept : book_(&book) {}

    Result submit(std::uint64_t order_id, Side side, std::uint64_t price_ticks,
                  std::uint32_t qty, std::uint64_t ts_received,
                  OrderType type = OrderType::LIMIT) {
        Result res;
        std::uint32_t remaining = qty;

        // ---- Match against the opposite side, best level first ----
        while (remaining > 0) {
            PriceLevel* opp = (side == Side::BUY) ? book_->best_ask_level()
                                                  : book_->best_bid_level();
            if (opp == nullptr) break;                    // opposite side empty
            const std::uint64_t book_price = opp->price_ticks();

            // LIMIT/IOC must cross; MARKET ignores price.
            if (type != OrderType::MARKET &&
                !crosses(side, price_ticks, book_price)) {
                break;
            }

            Order* resting = opp->head();                 // oldest at best price
            const std::uint32_t resting_rem = resting->remaining_qty();
            const std::uint32_t fill = std::min(remaining, resting_rem);

            trades_.push_back(Trade{
                order_id, resting->order_id, book_price, fill, side, ts_received});
            ++res.trade_count;
            res.filled_qty += fill;
            remaining      -= fill;

            if (fill == resting_rem) {
                // Fully consumed: cancel() unlinks it, releases the pool slot,
                // and erases the level if it just became empty.
                book_->cancel(resting->order_id);
            } else {
                // Partial: the resting order keeps its FIFO position.
                resting->filled_qty += fill;
                opp->notify_fill(fill);
            }
        }

        // ---- Residual handling ----
        if (remaining > 0 && type == OrderType::LIMIT) {
            Order* o = book_->add_limit_order(order_id, side, price_ticks,
                                              remaining, ts_received);
            if (o != nullptr) {
                res.rested        = true;
                res.resting_order = o;
            }
        }
        // MARKET / IOC discard any unfilled remainder (no rest).
        return res;
    }

    const std::vector<Trade>& trades() const noexcept { return trades_; }
    void clear_trades() noexcept { trades_.clear(); }

private:
    static bool crosses(Side side, std::uint64_t taker_px,
                        std::uint64_t book_px) noexcept {
        return side == Side::BUY ? taker_px >= book_px : taker_px <= book_px;
    }

    OrderBook*         book_;
    std::vector<Trade> trades_;
};

}  // namespace femto
