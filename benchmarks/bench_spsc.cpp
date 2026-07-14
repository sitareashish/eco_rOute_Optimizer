#include <cstdint>

#include <benchmark/benchmark.h>

#include <femto/spsc_ring.hpp>

using namespace femto;

// Single-threaded push+pop pair. This is the *uncontended* lower bound (no
// cross-core cache traffic); real two-thread throughput is measured later with
// a CPU-pinned harness.
static void BM_SpscPushPop(benchmark::State& state) {
    SpscRing<std::uint64_t, 1024> ring;
    std::uint64_t v = 0, out = 0;
    for (auto _ : state) {
        ring.try_push(v++);
        ring.try_pop(out);
        benchmark::DoNotOptimize(out);
        benchmark::ClobberMemory();
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_SpscPushPop);
