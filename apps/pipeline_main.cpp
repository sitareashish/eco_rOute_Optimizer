#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

#include <femto/pipeline.hpp>

using namespace femto;

static std::uint64_t pct(const std::vector<std::uint64_t>& sorted, double p) {
    if (sorted.empty()) return 0;
    std::size_t idx = static_cast<std::size_t>(p / 100.0 * sorted.size());
    if (idx >= sorted.size()) idx = sorted.size() - 1;
    return sorted[idx];
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 2'000'000ULL;

    const std::vector<OrderEvent> stream = make_stream(N, 42);

    auto in  = std::make_unique<OrderQueue>();
    auto out = std::make_unique<ExecQueue>();

    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};

    std::atomic<bool> rx_done{false}, mt_done{false};
    std::vector<TradeReport>    sink;      sink.reserve(N);
    std::vector<std::uint64_t> latencies; latencies.reserve(N);

    const std::uint64_t t0 = now_ns();
    std::thread rx(run_receiver, std::ref(*in), std::cref(stream),
                   std::ref(rx_done), 1);
    std::thread mt(run_matcher, std::ref(*in), std::ref(*out), std::ref(book),
                   std::ref(engine), std::ref(rx_done), std::ref(mt_done), 2);
    std::thread lg(run_logger, std::ref(*out), std::ref(mt_done),
                   std::ref(sink), std::ref(latencies), 3);
    rx.join();
    mt.join();
    lg.join();
    const std::uint64_t t1 = now_ns();

    std::sort(latencies.begin(), latencies.end());
    const double secs = (t1 - t0) / 1e9;

    std::printf("events submitted : %zu\n", N);
    std::printf("fills logged     : %zu\n", sink.size());
    std::printf("wall time        : %.3f s\n", secs);
    std::printf("throughput       : %.2f M events/s\n", N / secs / 1e6);
    std::printf("end-to-end latency (ns):  p50=%llu  p99=%llu  p99.99=%llu\n",
                (unsigned long long)pct(latencies, 50.0),
                (unsigned long long)pct(latencies, 99.0),
                (unsigned long long)pct(latencies, 99.99));
    return 0;
}
