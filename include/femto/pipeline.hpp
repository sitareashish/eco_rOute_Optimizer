#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <random>
#include <type_traits>
#include <vector>

#include <femto/matching_engine.hpp>
#include <femto/order.hpp>
#include <femto/order_book.hpp>
#include <femto/order_pool.hpp>
#include <femto/spsc_ring.hpp>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace femto {

// ---- messages that cross the thread boundary (trivially copyable) ----
struct OrderEvent {
    enum class Kind : std::uint8_t { New, Cancel };
    std::uint64_t id;
    std::uint64_t price_ticks;
    std::uint64_t seq;         // engine timestamp (time priority)
    std::uint64_t ts_submit;   // ns wall clock, stamped at receiver hand-off
    std::uint32_t qty;
    Kind          kind;
    Side          side;
    OrderType     type;
};

struct TradeReport {
    std::uint64_t aggressor_id;
    std::uint64_t resting_id;
    std::uint64_t price_ticks;
    std::uint64_t ts_submit;   // carried through for end-to-end latency
    std::uint32_t qty;
    Side          aggressor_side;
};

static_assert(std::is_trivially_copyable_v<OrderEvent>,
              "OrderEvent must be memcpy-able through the ring");
static_assert(std::is_trivially_copyable_v<TradeReport>,
              "TradeReport must be memcpy-able through the ring");

using OrderQueue = SpscRing<OrderEvent, 4096>;
using ExecQueue  = SpscRing<TradeReport, 8192>;

// ---- portable helpers --------------------------------------------
inline std::uint64_t now_ns() {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

// Pin the calling thread to a core. Real on Linux; a no-op elsewhere
// (macOS has no true affinity API). core < 0 means "do not pin".
inline void pin_this_thread(int core) {
#if defined(__linux__)
    if (core < 0) return;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    pthread_setaffinity_np(pthread_self(), sizeof(set), &set);
#else
    (void)core;
#endif
}

// ---- deterministic order-stream generator ------------------------
inline std::vector<OrderEvent> make_stream(std::size_t n, unsigned seed) {
    std::mt19937_64 rng(seed);
    std::vector<OrderEvent> s;
    s.reserve(n);
    std::vector<std::uint64_t> live;
    std::uint64_t next_id = 1, seq = 1;
    for (std::size_t i = 0; i < n; ++i) {
        if (!live.empty() && (rng() % 100) < 20) {
            OrderEvent ev{};
            ev.kind = OrderEvent::Kind::Cancel;
            ev.id   = live[rng() % live.size()];
            s.push_back(ev);
        } else {
            OrderEvent ev{};
            ev.kind = OrderEvent::Kind::New;
            ev.id   = next_id++;
            ev.side = (rng() % 2) ? Side::BUY : Side::SELL;
            const bool market = (rng() % 100) < 10;
            ev.type = market ? OrderType::MARKET : OrderType::LIMIT;
            ev.price_ticks =
                market ? 0
                       : static_cast<std::uint64_t>(
                             10000 + static_cast<int>(rng() % 41) - 20);
            ev.qty = 1 + static_cast<std::uint32_t>(rng() % 50);
            ev.seq = seq++;
            s.push_back(ev);
            live.push_back(ev.id);
        }
    }
    return s;
}

// ---- the one place matching happens (shared by app + tests) -------
inline void matcher_process(const OrderEvent& ev, OrderBook& book,
                            MatchingEngine& engine, ExecQueue& out) {
    if (ev.kind == OrderEvent::Kind::New) {
        engine.clear_trades();
        engine.submit(ev.id, ev.side, ev.price_ticks, ev.qty, ev.seq, ev.type);
        for (const auto& t : engine.trades()) {
            TradeReport r{t.aggressor_id, t.resting_id, t.price_ticks,
                         ev.ts_submit, t.qty, t.aggressor_side};
            while (!out.try_push(r)) { /* spin: logger will drain */ }
        }
    } else {
        book.cancel(ev.id);
    }
}

// ---- stage 1: receiver -------------------------------------------
inline void run_receiver(OrderQueue& in, const std::vector<OrderEvent>& stream,
                         std::atomic<bool>& rx_done, int core) {
    pin_this_thread(core);
    for (OrderEvent ev : stream) {
        ev.ts_submit = now_ns();               // stamp at the hand-off
        while (!in.try_push(ev)) { /* spin on backpressure */ }
    }
    rx_done.store(true, std::memory_order_release);
}

// ---- stage 2: matcher --------------------------------------------
inline void run_matcher(OrderQueue& in, ExecQueue& out, OrderBook& book,
                        MatchingEngine& engine, std::atomic<bool>& rx_done,
                        std::atomic<bool>& mt_done, int core) {
    pin_this_thread(core);
    OrderEvent ev;
    for (;;) {
        if (in.try_pop(ev)) {
            matcher_process(ev, book, engine, out);
            continue;
        }
        if (rx_done.load(std::memory_order_acquire)) {
            while (in.try_pop(ev)) matcher_process(ev, book, engine, out);
            break;                             // final drain complete
        }
    }
    mt_done.store(true, std::memory_order_release);
}

// ---- stage 3: exec logger ----------------------------------------
inline void run_logger(ExecQueue& out, std::atomic<bool>& mt_done,
                       std::vector<TradeReport>& sink,
                       std::vector<std::uint64_t>& latencies, int core) {
    pin_this_thread(core);
    TradeReport r;
    for (;;) {
        if (out.try_pop(r)) {
            latencies.push_back(now_ns() - r.ts_submit);
            sink.push_back(r);
            continue;
        }
        if (mt_done.load(std::memory_order_acquire)) {
            while (out.try_pop(r)) {
                latencies.push_back(now_ns() - r.ts_submit);
                sink.push_back(r);
            }
            break;
        }
    }
}

}  // namespace femto
