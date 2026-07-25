#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

#include <femto/journal.hpp>
#include <femto/pipeline.hpp>
#include <femto/sequencer.hpp>

using namespace femto;

// Receiver that assigns a total order + journals every event BEFORE it enters
// the pipeline. This is the single sequencing point.
static void run_receiver_seq(OrderQueue& in,
                             const std::vector<OrderEvent>& stream,
                             Sequencer<OrderEvent>& seq,
                             std::atomic<bool>& rx_done, int core) {
    pin_this_thread(core);
    for (OrderEvent ev : stream) {
        seq.accept(ev);                        // stamp seq + append to journal
        while (!in.try_push(ev)) { /* spin */ }
    }
    rx_done.store(true, std::memory_order_release);
}

// Logger that just counts fills (determinism is checked by fill count).
static void run_logger_count(ExecQueue& out, std::atomic<bool>& mt_done,
                             std::uint64_t& fills, int core) {
    pin_this_thread(core);
    TradeReport r;
    for (;;) {
        if (out.try_pop(r)) { ++fills; continue; }
        if (mt_done.load(std::memory_order_acquire)) {
            while (out.try_pop(r)) ++fills;
            break;
        }
    }
}

// Run a plain (already-ordered) stream through a fresh engine; return fills.
static std::uint64_t run_replay(const std::vector<OrderEvent>& stream) {
    auto in  = std::make_unique<OrderQueue>();
    auto out = std::make_unique<ExecQueue>();
    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};
    std::atomic<bool> rx_done{false}, mt_done{false};
    std::uint64_t     fills = 0;

    std::thread rx([&] {
        pin_this_thread(2);
        for (OrderEvent ev : stream)
            while (!in->try_push(ev)) { /* spin */ }
        rx_done.store(true, std::memory_order_release);
    });
    std::thread mt(run_matcher, std::ref(*in), std::ref(*out), std::ref(book),
                   std::ref(engine), std::ref(rx_done), std::ref(mt_done), 3);
    std::thread lg(run_logger_count, std::ref(*out), std::ref(mt_done),
                   std::ref(fills), 4);
    rx.join();
    mt.join();
    lg.join();
    return fills;
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000ULL;
    const char* path = (argc > 2) ? argv[2] : "/tmp/femto.wal";

    const std::vector<OrderEvent> stream = make_stream(N, 42);

    // ---- Leg 1: live run — sequence + journal + match ------------
    Journal<OrderEvent>   journal{path, N};
    Sequencer<OrderEvent> seq{journal};

    auto in  = std::make_unique<OrderQueue>();
    auto out = std::make_unique<ExecQueue>();
    OrderPool      pool{1u << 20};
    OrderBook      book{pool};
    MatchingEngine engine{book};
    std::atomic<bool> rx_done{false}, mt_done{false};
    std::uint64_t     live_fills = 0;

    std::thread rx(run_receiver_seq, std::ref(*in), std::cref(stream),
                   std::ref(seq), std::ref(rx_done), 2);
    std::thread mt(run_matcher, std::ref(*in), std::ref(*out), std::ref(book),
                   std::ref(engine), std::ref(rx_done), std::ref(mt_done), 3);
    std::thread lg(run_logger_count, std::ref(*out), std::ref(mt_done),
                   std::ref(live_fills), 4);
    rx.join();
    mt.join();
    lg.join();
    journal.sync();  // durability checkpoint

    // ---- Leg 2: 'crash' -> reopen read-only -> validate + replay -
    JournalReader<OrderEvent> reader{path};
    const std::size_t         recovered = reader.recover_count();

    std::vector<OrderEvent> replay;
    replay.reserve(recovered);
    std::uint64_t bad_crc = 0, gaps = 0, expected = 1;
    for (std::size_t i = 0; i < recovered; ++i) {
        const auto&         rec = reader[i];
        const std::uint64_t crc =
            fnv1a(&rec.seq, sizeof(rec.seq) + sizeof(rec.payload));
        if (crc != rec.checksum) { ++bad_crc; continue; }  // torn/corrupt
        if (rec.seq != expected) ++gaps;                   // discontinuity
        expected = rec.seq + 1;
        replay.push_back(rec.payload);
    }
    const std::uint64_t replay_fills = run_replay(replay);

    const bool ok = (live_fills == replay_fills);
    std::printf("events sequenced : %llu\n", (unsigned long long)seq.sequenced());
    std::printf("journal records  : %zu\n", journal.count());
    std::printf("recovered records: %zu\n", recovered);
    std::printf("bad checksums    : %llu\n", (unsigned long long)bad_crc);
    std::printf("sequence gaps    : %llu\n", (unsigned long long)gaps);
    std::printf("live fills       : %llu\n", (unsigned long long)live_fills);
    std::printf("replay fills     : %llu\n", (unsigned long long)replay_fills);
    std::printf("deterministic    : %s\n", ok ? "YES (identical)" : "NO (MISMATCH!)");
    return ok ? 0 : 1;
}
