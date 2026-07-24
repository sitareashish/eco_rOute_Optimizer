#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include <femto/gateway.hpp>
#include <femto/wire.hpp>

using namespace femto;

static ClientOrder make_order(std::uint32_t client_id, std::uint64_t client_seq) {
    ClientOrder c{};
    c.client_id     = client_id;
    c.client_seq    = client_seq;
    c.instrument_id = static_cast<std::uint32_t>(client_seq % 8);
    c.price_ticks   = 10000 + static_cast<std::int64_t>(client_seq % 200) - 100;
    c.qty           = static_cast<std::uint32_t>(1 + (client_seq % 100));
    c.side          = static_cast<std::uint8_t>(client_seq & 1u);
    c.order_type    = 0;  // limit
    c.tif           = static_cast<std::uint8_t>(client_seq % 3);
    c.client_ts_ns  = 1'000'000'000ULL + client_seq;
    return c;
}

int main(int argc, char** argv) {
    const std::size_t N =
        (argc > 1) ? std::strtoull(argv[1], nullptr, 10) : 1'000'000ULL;
    constexpr std::uint32_t C = 4;
    const std::uint64_t K = N / C;  // orders per client

    // ---- main gateway: generous limits so the happy path flows -----
    std::uint64_t forwarded1 = 0, lastId1 = 0, badId1 = 0;
    RiskLimits big;
    big.max_order_qty   = 1'000'000;
    big.max_notional_ticks = (std::int64_t)1 << 60;
    big.max_open_orders = 0xFFFFFFFFu;
    OrderGateway gw(
        [&](const WireOrder& w) { ++forwarded1; if (w.order_id <= lastId1) ++badId1; lastId1 = w.order_id; },
        big, static_cast<std::uint32_t>(K));

    for (std::uint32_t c = 0; c < C; ++c) gw.logon(c);

    // Phase 1: K valid, in-order orders per client -> all forwarded.
    for (std::uint64_t j = 1; j <= K; ++j)
        for (std::uint32_t c = 0; c < C; ++c)
            gw.submit(make_order(c, j));

    // Phase 2: resend every 8th request -> duplicates, zero re-books.
    for (std::uint64_t j = 8; j <= K; j += 8)
        for (std::uint32_t c = 0; c < C; ++c)
            gw.submit(make_order(c, j));

    // ---- edge-case gateway: tight limits to exercise every reject ---
    std::uint64_t forwarded2 = 0, lastId2 = 0, badId2 = 0;
    RiskLimits tight;
    tight.max_order_qty   = 1'000;
    tight.max_notional_ticks = 100'000'000;
    tight.max_open_orders = 1'000;
    OrderGateway gw2(
        [&](const WireOrder& w) { ++forwarded2; if (w.order_id <= lastId2) ++badId2; lastId2 = w.order_id; },
        tight, /*rate_capacity=*/3);

    // client 9: auth, dedup, gap, validation, risk
    gw2.submit(make_order(9, 1));               // (a) not logged on -> auth reject
    gw2.logon(9);
    gw2.submit(make_order(9, 1));               // (b) accepted
    gw2.submit(make_order(9, 1));               // (c) duplicate -> idempotent
    gw2.submit(make_order(9, 3));               // (d) gap (expected 2) -> reject
    gw2.submit(make_order(9, 2));               // (e) accepted
    ClientOrder bad = make_order(9, 3); bad.qty = 0;
    gw2.submit(bad);                            // (f) validation reject (seq 3 consumed)
    ClientOrder huge = make_order(9, 4); huge.qty = 2'000'000;
    gw2.submit(huge);                           // (g) risk reject (qty > max)

    // client 10: rate-limit burst (capacity 3)
    gw2.logon(10);
    for (std::uint64_t j = 1; j <= 5; ++j) gw2.submit(make_order(10, j));  // 3 accepted, 2 throttled

    // ---- tally -----------------------------------------------------
    const GwStats& a = gw.stats();
    const GwStats& b = gw2.stats();
    const std::uint64_t received   = a.received + b.received;
    const std::uint64_t forwarded  = a.forwarded + b.forwarded;
    const std::uint64_t duplicates = a.duplicates + b.duplicates;
    const std::uint64_t seq_gaps   = a.seq_gaps + b.seq_gaps;
    const std::uint64_t rej_auth   = a.rej_auth + b.rej_auth;
    const std::uint64_t rej_val    = a.rej_validation + b.rej_validation;
    const std::uint64_t rej_risk   = a.rej_risk + b.rej_risk;
    const std::uint64_t rej_thr    = a.rej_throttle + b.rej_throttle;

    const std::uint64_t sink_total = forwarded1 + forwarded2;
    const std::int64_t  double_booked = (std::int64_t)sink_total - (std::int64_t)forwarded;
    const bool ok = (double_booked == 0) && (badId1 == 0) && (badId2 == 0) &&
                    (forwarded == received - duplicates - seq_gaps - rej_auth - rej_val - rej_risk - rej_thr);

    std::printf("requests received       : %llu\n", (unsigned long long)received);
    std::printf("forwarded to sequencer  : %llu\n", (unsigned long long)forwarded);
    std::printf("duplicates (idempotent) : %llu\n", (unsigned long long)duplicates);
    std::printf("rejected (auth)         : %llu\n", (unsigned long long)rej_auth);
    std::printf("rejected (seq gap)      : %llu\n", (unsigned long long)seq_gaps);
    std::printf("rejected (validation)   : %llu\n", (unsigned long long)rej_val);
    std::printf("rejected (risk)         : %llu\n", (unsigned long long)rej_risk);
    std::printf("rejected (throttle)     : %llu\n", (unsigned long long)rej_thr);
    std::printf("double-booked           : %lld\n", (long long)double_booked);
    std::printf("exchange-id monotonic   : %s\n", (badId1 == 0 && badId2 == 0) ? "YES" : "NO");
    std::printf("result                  : %s\n", ok ? "YES (every accepted order booked exactly once)" : "NO (INVARIANT BROKEN!)");
    return ok ? 0 : 1;
}
