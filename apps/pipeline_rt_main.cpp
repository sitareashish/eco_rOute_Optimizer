#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

#include <femto/histogram.hpp>
#include <femto/pipeline.hpp>
#include <femto/rt.hpp>
#include <femto/timing.hpp>

using namespace femto;

// Receiver that stamps raw cycles (not ns) into ts_submit.
static void run_receiver_rt(OrderQueue& in,
                            const std::vector<OrderEvent>& stream,
                            std::atomic<bool>& rx_done, int core) {
    pin_this_thread(core);
    set_realtime_priority();
    for (OrderEvent ev : stream) {
        ev.ts_submit = read_cycles();          // cycle stamp at hand-off
        while (!in.try_push(ev)) { /* spin */ }
    }
    rx_done.store(true, std::memory_order_release);
}

// Logger that converts cycle deltas to ns and records into a histogram.
static void run_logger_rt(ExecQueue& out, std::atomic<bool>& mt_done,
                          const TscClock& clk, LatencyHistogram& hist,
                          std::uint64_t& fills, int core) {
    pin_this_thread(core);
    set_realtime_priority();
    TradeReport r;
    for (;;) {
        if (out.try_pop(r)) {
            hist.record(clk.to_ns(read_cycles() - r.ts_submit));
            ++fills;
            continue;
        }
        if (mt_done.load(std::memory_order_acquire)) {
            while (out.try_pop(r)) {
                hist.record(clk.to_ns(read_cycles() - r.ts_submit));
                ++fills;
            }
            break;
        }
    }
}

static void run_once(const std::vector<OrderEvent>& stream, const TscClock& clk,
                     LatencyHistogram& hist, std::uint64_t& fills) {
    auto in  = std::make_unique<OrderQueue>();
    auto out = std::make_unique<ExecQueue>();
    prefault(in.get(), sizeof(*in));
    prefault(out.get(), sizeof(*out));

    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};

    std::atomic<bool> rx_done{false}, mt_done{false};
    std::thread rx(run_receiver_rt, std::ref(*in), std::cref(stream),
                   std::ref(rx_done), 2);
    std::thread mt(run_matcher, std::ref(*in), std::ref(*out), std::ref(book),
                   std::ref(engine), std::ref(rx_done), std::ref(mt_done), 3);
    std::thread lg(run_logger_rt, std::ref(*out), std::ref(mt_done),
                   std::cref(clk), std::ref(hist), std::ref(fills), 4);
    rx.join();
    mt.join();
    lg.join();
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 2'000'000ULL;

    const bool     locked = lock_all_memory();
    const TscClock clk    = TscClock::calibrate();

    const std::vector<OrderEvent> stream = make_stream(N, 42);

    // Warmup pass (discarded) to warm caches / branch predictors / faults.
    {
        LatencyHistogram warm{1'000'000, 16};
        std::uint64_t    wf = 0;
        const std::vector<OrderEvent> small = make_stream(N / 10 + 1, 42);
        run_once(small, clk, warm, wf);
    }

    LatencyHistogram hist{1'000'000, 16};  // allocated before the timed run
    std::uint64_t    fills = 0;

    const std::uint64_t c0 = read_cycles();
    run_once(stream, clk, hist, fills);
    const std::uint64_t c1 = read_cycles();

    const double secs = clk.to_ns(c1 - c0) / 1e9;

    std::printf("memory locked    : %s\n", locked ? "yes" : "no (non-Linux/perm)");
    std::printf("cycles/ns        : %.4f\n", clk.cycles_per_ns);
    std::printf("events submitted : %zu\n", N);
    std::printf("fills logged     : %llu\n", (unsigned long long)fills);
    std::printf("wall time        : %.3f s\n", secs);
    std::printf("throughput       : %.2f M events/s\n", N / secs / 1e6);
    std::printf("end-to-end latency (ns):  p50=%llu  p99=%llu  p99.9=%llu  "
                "p99.99=%llu  max=%llu\n",
                (unsigned long long)hist.percentile(50.0),
                (unsigned long long)hist.percentile(99.0),
                (unsigned long long)hist.percentile(99.9),
                (unsigned long long)hist.percentile(99.99),
                (unsigned long long)hist.max());
    return 0;
}
