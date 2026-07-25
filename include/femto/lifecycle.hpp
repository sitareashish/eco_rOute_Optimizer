#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <utility>

#include <femto/exec_report.hpp>

namespace femto {

enum class OrderState : std::uint8_t {
    kNew,              // resting, nothing filled
    kPartiallyFilled,  // partially filled, still working
    kFilled,           // terminal
    kCanceled,         // terminal
    kReplaced,         // terminal: superseded by a new order id
};

inline bool is_terminal(OrderState s) noexcept {
    return s == OrderState::kFilled || s == OrderState::kCanceled ||
           s == OrderState::kReplaced;
}

enum class LcStatus : std::uint8_t {
    kOk,
    kRejUnknownOrder,   // no such order
    kRejDuplicateId,    // id already used (open or replace target)
    kRejTerminal,       // action on an already-terminal order
    kRejOverfill,       // fill qty exceeds leaves
    kRejReplaceQty,     // replacement qty <= already-filled qty
};

struct LcStats {
    std::uint64_t opened       = 0;  // New acks emitted (incl. replacements)
    std::uint64_t fills        = 0;  // fill events (partial or full)
    std::uint64_t filled       = 0;  // orders that reached kFilled
    std::uint64_t canceled     = 0;
    std::uint64_t replaced     = 0;
    std::uint64_t rej_unknown  = 0;
    std::uint64_t rej_dup      = 0;
    std::uint64_t rej_terminal = 0;
    std::uint64_t rej_overfill = 0;
    std::uint64_t rej_repqty   = 0;
};

// Per-order working state and the state machine that guards every transition.
// Emits an ExecReport on each legal transition; rejects illegal ones with a
// specific reason and leaves state untouched.
class OrderLifecycle {
public:
    using ReportEmit = std::function<void(const ExecReport&)>;

    explicit OrderLifecycle(ReportEmit emit = {}) : emit_(std::move(emit)) {}

    struct Order {
        std::uint32_t client_id     = 0;
        std::uint64_t client_seq    = 0;
        std::uint32_t instrument_id = 0;
        std::int64_t  price_ticks   = 0;
        std::uint8_t  side          = 0;
        std::uint32_t original_qty  = 0;
        std::uint32_t cum_qty       = 0;
        std::uint32_t leaves_qty    = 0;
        OrderState    state         = OrderState::kNew;
    };

    // New order -> opens a working order and emits a New ack.
    LcStatus open(std::uint64_t oid, std::uint32_t client_id, std::uint64_t client_seq,
                  std::uint32_t instrument, std::int64_t px, std::uint8_t side,
                  std::uint32_t qty, std::uint64_t ts) {
        if (orders_.count(oid)) { ++stats_.rej_dup; return LcStatus::kRejDuplicateId; }
        Order o;
        o.client_id = client_id; o.client_seq = client_seq;
        o.instrument_id = instrument; o.price_ticks = px; o.side = side;
        o.original_qty = qty; o.cum_qty = 0; o.leaves_qty = qty;
        o.state = OrderState::kNew;
        orders_[oid] = o;
        ++stats_.opened;
        emit(make(o, oid, ExecType::kNew, 0, 0, ts));
        return LcStatus::kOk;
    }

    // Fill (partial or full). Rejects unknown, terminal, or overfilling orders.
    LcStatus fill(std::uint64_t oid, std::int64_t px, std::uint32_t qty, std::uint64_t ts) {
        auto it = orders_.find(oid);
        if (it == orders_.end()) { ++stats_.rej_unknown; return LcStatus::kRejUnknownOrder; }
        Order& o = it->second;
        if (is_terminal(o.state)) { ++stats_.rej_terminal; return LcStatus::kRejTerminal; }
        if (qty == 0 || qty > o.leaves_qty) { ++stats_.rej_overfill; return LcStatus::kRejOverfill; }
        o.cum_qty += qty;
        o.leaves_qty -= qty;
        ++stats_.fills;
        ExecType t;
        if (o.leaves_qty == 0) { o.state = OrderState::kFilled; ++stats_.filled; t = ExecType::kFill; }
        else                   { o.state = OrderState::kPartiallyFilled;       t = ExecType::kPartialFill; }
        emit(make(o, oid, t, px, qty, ts));
        return LcStatus::kOk;
    }

    // Cancel a working order. Rejects unknown or already-terminal orders.
    LcStatus cancel(std::uint64_t oid, std::uint64_t ts) {
        auto it = orders_.find(oid);
        if (it == orders_.end()) { ++stats_.rej_unknown; return LcStatus::kRejUnknownOrder; }
        Order& o = it->second;
        if (is_terminal(o.state)) { ++stats_.rej_terminal; return LcStatus::kRejTerminal; }
        o.leaves_qty = 0;
        o.state = OrderState::kCanceled;
        ++stats_.canceled;
        emit(make(o, oid, ExecType::kCanceled, 0, 0, ts));
        return LcStatus::kOk;
    }

    // Cancel/replace: supersede a working order with a new id, carrying the
    // cumulative filled qty. Rejects unknown/terminal old orders, a colliding
    // new id, or a replacement qty that can't cover what's already filled.
    LcStatus replace(std::uint64_t oid, std::uint64_t new_oid, std::int64_t new_px,
                     std::uint32_t new_qty, std::uint64_t ts) {
        auto it = orders_.find(oid);
        if (it == orders_.end()) { ++stats_.rej_unknown; return LcStatus::kRejUnknownOrder; }
        if (orders_.count(new_oid)) { ++stats_.rej_dup; return LcStatus::kRejDuplicateId; }
        Order& o = it->second;
        if (is_terminal(o.state)) { ++stats_.rej_terminal; return LcStatus::kRejTerminal; }
        if (new_qty <= o.cum_qty) { ++stats_.rej_repqty; return LcStatus::kRejReplaceQty; }
        const std::uint32_t carried = o.cum_qty;
        // Old id becomes terminal (Replaced).
        o.leaves_qty = 0;
        o.state = OrderState::kReplaced;
        ++stats_.replaced;
        emit(make(o, oid, ExecType::kReplaced, 0, 0, ts));
        // New id inherits the cumulative fills; leaves = new_qty - carried.
        Order n;
        n.client_id = o.client_id; n.client_seq = o.client_seq;
        n.instrument_id = o.instrument_id; n.price_ticks = new_px; n.side = o.side;
        n.original_qty = new_qty; n.cum_qty = carried; n.leaves_qty = new_qty - carried;
        n.state = (carried > 0) ? OrderState::kPartiallyFilled : OrderState::kNew;
        orders_[new_oid] = n;
        ++stats_.opened;
        emit(make(n, new_oid, ExecType::kNew, 0, 0, ts));
        return LcStatus::kOk;
    }

    const Order* find(std::uint64_t oid) const {
        auto it = orders_.find(oid);
        return it == orders_.end() ? nullptr : &it->second;
    }
    std::size_t working_count() const {
        std::size_t n = 0;
        for (const auto& kv : orders_) if (!is_terminal(kv.second.state)) ++n;
        return n;
    }
    const LcStats& stats() const noexcept { return stats_; }

private:
    static ExecReport make(const Order& o, std::uint64_t oid, ExecType t,
                           std::int64_t last_px, std::uint32_t last_qty,
                           std::uint64_t ts) noexcept {
        ExecReport r{};
        r.client_id = o.client_id;
        r.client_seq = o.client_seq;
        r.exchange_order_id = oid;
        r.instrument_id = o.instrument_id;
        r.type = t;
        r.last_px_ticks = last_px;
        r.last_qty = last_qty;
        r.leaves_qty = o.leaves_qty;
        r.cum_qty = o.cum_qty;
        r.ts_ns = ts;
        return r;
    }
    void emit(const ExecReport& r) { if (emit_) emit_(r); }

    ReportEmit emit_;
    std::map<std::uint64_t, Order> orders_;
    LcStats stats_;
};

}  // namespace femto
