#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include <femto/journal.hpp>
#include <femto/sequencer.hpp>
#include <femto/snapshot.hpp>
#include <femto/snapshot_book.hpp>

using namespace femto;

// Deterministic command stream: mostly inserts, cancel ~1/3 of live ids.
static std::vector<BookCmd> make_cmds(std::size_t n, std::uint64_t seed) {
    std::vector<BookCmd> cmds;
    cmds.reserve(n);
    std::uint64_t rng = seed ? seed : 1;
    auto next = [&] {
        rng ^= rng << 13;
        rng ^= rng >> 7;
        rng ^= rng << 17;  // xorshift64
        return rng;
    };
    std::uint64_t              next_id = 1;
    std::vector<std::uint64_t> live;
    for (std::size_t i = 0; i < n; ++i) {
        BookCmd c{};
        if (!live.empty() && (next() % 3 == 0)) {
            const std::size_t k = static_cast<std::size_t>(next() % live.size());
            c.op    = BookCmd::kCancel;
            c.id    = live[k];
            live[k] = live.back();
            live.pop_back();
        } else {
            c.op    = BookCmd::kNew;
            c.id    = next_id++;
            c.side  = static_cast<std::uint32_t>(next() & 1u);
            c.price = 10000 + (next() % 200);
            c.qty   = 1 + (next() % 100);
            live.push_back(c.id);
        }
        cmds.push_back(c);
    }
    return cmds;
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000ULL;
    const std::string wal  = (argc > 2) ? argv[2] : "/tmp/femto_cmds.wal";
    const std::string snap = (argc > 3) ? argv[3] : "/tmp/femto_book.snap";

    const std::vector<BookCmd> cmds = make_cmds(N, 2025);

    // ---- Live run: sequence + journal every command, snapshot at 80% ----
    Journal<BookCmd>    journal{wal, N};
    Sequencer<BookCmd>  seq{journal};
    SnapshotBook        live_book;
    const std::uint64_t snapshot_at = static_cast<std::uint64_t>(N * 4 / 5);

    for (const BookCmd& c : cmds) {
        const std::uint64_t s = seq.accept(c);  // seq + journal (Day 11)
        live_book.apply(c);
        if (s == snapshot_at)                    // checkpoint state AS OF s
            SnapshotStore<RestingOrder>::save(snap, s, live_book.image());
    }
    journal.sync();

    // ---- Baseline: full replay from seq 1 (Day 11 recovery) ------------
    JournalReader<BookCmd> reader{wal};
    const std::size_t      total = reader.recover_count();
    SnapshotBook           full_book;
    for (std::size_t i = 0; i < total; ++i) full_book.apply(reader[i].payload);

    // ---- Bounded recovery: load snapshot + replay only the tail --------
    SnapshotBook              recovered;
    std::uint64_t             snap_seq = 0;
    std::vector<RestingOrder> image;
    const bool have_snap =
        SnapshotStore<RestingOrder>::load(snap, snap_seq, image);

    std::uint64_t replayed = 0;
    if (have_snap) recovered.restore(std::move(image));
    for (std::size_t i = 0; i < total; ++i) {
        const auto& rec = reader[i];
        if (have_snap && rec.seq <= snap_seq) continue;  // already in the image
        recovered.apply(rec.payload);
        ++replayed;
    }

    const bool ok = (recovered == full_book);
    std::printf("commands sequenced : %llu\n", (unsigned long long)seq.sequenced());
    std::printf("journal records    : %zu\n", total);
    std::printf("snapshot seq       : %llu\n", (unsigned long long)snap_seq);
    std::printf("final book orders  : %zu\n", full_book.size());
    std::printf("full-replay applied: %zu\n", total);
    std::printf("bounded replay     : %llu (tail only)\n", (unsigned long long)replayed);
    std::printf("recovered == full  : %s\n", ok ? "YES (identical)" : "NO (MISMATCH!)");
    std::printf("recovery speedup   : %.1fx fewer records\n",
                replayed ? (double)total / (double)replayed : 0.0);
    return ok ? 0 : 1;
}
