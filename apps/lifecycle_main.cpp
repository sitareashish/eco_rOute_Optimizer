#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <femto/exec_report.hpp>
#include <femto/lifecycle.hpp>

using namespace femto;

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000ULL;
    constexpr std::uint32_t C = 4;

    // Lifecycle reports flow to Day 17's per-client feeds + a drop-copy tap.
    std::uint64_t dropcopy = 0;
    ReportRouter router([&](const ExecReport&) { ++dropcopy; }, /*replay_capacity=*/1024);
    std::vector<std::uint64_t> perClient(C, 0);
    for (std::uint32_t c = 0; c < C; ++c)
        router.attach(c, [&perClient, c](const ExecReport&) { ++perClient[c]; });

    OrderLifecycle lc([&](const ExecReport& r) { router.publish(r); });

    std::vector<std::uint64_t> clientSeq(C, 0);
    std::uint64_t next_repl_oid = N + 1;  // replacement ids live above the primary range

    for (std::uint64_t i = 0; i < N; ++i) {
        const std::uint32_t c = static_cast<std::uint32_t>(i % C);
        const std::uint64_t oid = i + 1;
        const std::uint64_t cseq = ++clientSeq[c];
        const std::uint32_t instrument = static_cast<std::uint32_t>(i % 8);
        const std::int64_t  px = 10000 + static_cast<std::int64_t>(i % 200) - 100;
        const std::uint8_t  side = static_cast<std::uint8_t>(i & 1u);
        const std::uint32_t qty = 100;
        const std::uint64_t ts = 3'000'000'000ULL + i;

        lc.open(oid, c, cseq, instrument, px, side, qty, ts);
        switch (i % 4) {
            case 0:  // full fill
                lc.fill(oid, px, qty, ts);
                break;
            case 1:  // partial fill, then cancel the rest
                lc.fill(oid, px, qty / 2, ts);
                lc.cancel(oid, ts);
                break;
            case 2: {  // partial fill, replace larger, fill the remainder
                lc.fill(oid, px, qty / 2, ts);
                const std::uint64_t noid = next_repl_oid++;
                lc.replace(oid, noid, px + 1, qty * 2, ts);          // cum 50 carried, leaves 150
                lc.fill(noid, px + 1, qty * 2 - qty / 2, ts);        // fill 150 -> Filled
                break;
            }
            default:  // i % 4 == 3: immediate cancel
                lc.cancel(oid, ts);
                break;
        }
    }

    const LcStats& s = lc.stats();

    // ---- edge harness: exercise every illegal-transition rejection ----
    OrderLifecycle lc2;  // no emit sink; we only inspect the reject counters
    lc2.open(1, 9, 1, 0, 100, 0, 100, 0);
    lc2.fill(1, 100, 100, 0);      // -> Filled
    lc2.fill(1, 100, 10, 0);       // (a) fill after filled  -> terminal reject
    lc2.cancel(1, 0);              // (b) cancel after filled -> terminal reject
    lc2.cancel(999, 0);            // (c) cancel unknown      -> unknown reject
    lc2.fill(999, 100, 1, 0);      // (d) fill unknown        -> unknown reject
    lc2.open(2, 9, 2, 0, 100, 0, 100, 0);
    lc2.fill(2, 100, 200, 0);      // (e) overfill            -> overfill reject
    lc2.open(2, 9, 3, 0, 100, 0, 100, 0);  // (f) duplicate id -> dup reject
    lc2.fill(2, 100, 60, 0);       // partial: cum 60
    lc2.replace(2, 3, 100, 50, 0); // (g) new qty 50 <= cum 60 -> replace-qty reject
    const LcStats& e = lc2.stats();

    const std::uint64_t rejects =
        e.rej_unknown + e.rej_terminal + e.rej_overfill + e.rej_dup + e.rej_repqty;
    const std::uint64_t reports  = router.published();
    const std::uint64_t terminal = s.filled + s.canceled + s.replaced;
    std::uint64_t clientTotal = 0;
    for (std::uint32_t c = 0; c < C; ++c) clientTotal += perClient[c];

    const bool ok =
        (lc.working_count() == 0) &&
        (terminal == s.opened) &&
        (reports == dropcopy) &&
        (reports == clientTotal) &&
        (e.rej_unknown == 2 && e.rej_terminal == 2 && e.rej_overfill == 1 &&
         e.rej_dup == 1 && e.rej_repqty == 1);

    std::printf("primary orders opened    : %llu\n", (unsigned long long)N);
    std::printf("+ replacement orders     : %llu\n", (unsigned long long)(s.opened - N));
    std::printf("total orders tracked     : %llu\n", (unsigned long long)s.opened);
    std::printf("exec reports published   : %llu\n", (unsigned long long)reports);
    std::printf("  New acks               : %llu\n", (unsigned long long)s.opened);
    std::printf("  fills (partial/full)   : %llu\n", (unsigned long long)s.fills);
    std::printf("  cancels                : %llu\n", (unsigned long long)s.canceled);
    std::printf("  replaces               : %llu\n", (unsigned long long)s.replaced);
    std::printf("terminal: filled         : %llu\n", (unsigned long long)s.filled);
    std::printf("terminal: canceled       : %llu\n", (unsigned long long)s.canceled);
    std::printf("terminal: replaced       : %llu\n", (unsigned long long)s.replaced);
    std::printf("working orders remaining : %zu\n", lc.working_count());
    std::printf("illegal transitions rej. : %llu  (unknown %llu, terminal %llu, overfill %llu, dup %llu, replace-qty %llu)\n",
                (unsigned long long)rejects,
                (unsigned long long)e.rej_unknown, (unsigned long long)e.rej_terminal,
                (unsigned long long)e.rej_overfill, (unsigned long long)e.rej_dup,
                (unsigned long long)e.rej_repqty);
    std::printf("drop-copy reports seen   : %llu\n", (unsigned long long)dropcopy);
    std::printf("result                   : %s\n",
                ok ? "YES (every order reached a legal terminal state; all illegal transitions rejected)"
                   : "NO (INVARIANT BROKEN!)");
    return ok ? 0 : 1;
}
