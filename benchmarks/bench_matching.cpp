#include <cstdint>

#include <benchmark/benchmark.h>

#include <femto/matching_engine.hpp>
#include <femto/order_book.hpp>
#include <femto/order_pool.hpp>

using namespace femto;

// Add a resting LIMIT that never crosses (book has no asks). Setup/cleanup are
// excluded from the timed region so we measure the insert path only.
static void BM_AddLimitNoCross(benchmark::State& state) {
    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};
    std::uint64_t  id = 1, ts = 1;
    for (auto _ : state) {
        auto r = engine.submit(id, Side::BUY, 10000, 10, ts++);
        benchmark::DoNotOptimize(r);
        state.PauseTiming();
        book.cancel(id);        // keep the book/pool bounded (not timed)
        ++id;
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_AddLimitNoCross);

// O(1) cancel-by-id. The resting order is created in the paused region.
static void BM_CancelById(benchmark::State& state) {
    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};
    std::uint64_t  id = 1, ts = 1;
    for (auto _ : state) {
        state.PauseTiming();
        engine.submit(id, Side::BUY, 10000, 10, ts++);
        state.ResumeTiming();
        bool ok = book.cancel(id);
        benchmark::DoNotOptimize(ok);
        ++id;
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_CancelById);

// Single-fill cross: a resting ask is set up (paused), then a crossing buy of
// equal size fully consumes it (timed).
static void BM_MatchSingleFill(benchmark::State& state) {
    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};
    std::uint64_t  id = 1, ts = 1;
    for (auto _ : state) {
        state.PauseTiming();
        engine.submit(id++, Side::SELL, 10000, 10, ts++);   // resting ask
        engine.clear_trades();
        state.ResumeTiming();
        auto r = engine.submit(id++, Side::BUY, 10000, 10, ts++);
        benchmark::DoNotOptimize(r);
        state.PauseTiming();
        engine.clear_trades();
        state.ResumeTiming();
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_MatchSingleFill);
